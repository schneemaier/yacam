/*
 * audioplay - Lightweight speaker playback & live talkback utility for YaCAM (Ingenic T20)
 *
 * Plays WAV files, raw PCM streams (file or stdin), synthesized chimes/tones,
 * and live two-way audio / talkback streams (Raw TCP, HTTP POST, RFC 6455 WebSocket)
 * through Ingenic OSS /dev/dsp locked at 16000 Hz mono 16-bit LE so concurrent
 * videocapture (IMP_AI) microphone capture is never disturbed.
 */

#define _GNU_SOURCE
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/soundcard.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* Ingenic jzsnd.h extended replay volume ioctl on /dev/dsp */
#ifndef SNDCTL_EXT_SET_REPLAY_VOLUME
#define SNDCTL_EXT_SET_REPLAY_VOLUME _IOR('P', 90, int)
#endif

#define OUT_RATE        16000
#define OUT_CHANNELS    1
#define OUT_CHUNK_SAMP  320  /* 20 ms at 16 kHz */
#define LEAD_PAD_SAMP   640  /* 40 ms lead-in for speaker amp wake-up */
#define TRAIL_PAD_SAMP  1280 /* 80 ms tail before DSP sync/close */

#define DEFAULT_DSP_DEV   "/dev/dsp"
#define DEFAULT_MIXER_DEV "/dev/mixer"
#define DEFAULT_CONF_PATH "/etc/yacam.conf"
#define LOCK_PATH_PRIMARY "/var/run/audioplay.lock"
#define LOCK_PATH_FALLBACK "/tmp/audioplay.lock"
#define PID_PATH_PRIMARY  "/var/run/audioplay.pid"
#define PID_PATH_FALLBACK "/tmp/audioplay.pid"
#define ACTIVE_FLAG_PATH  "/tmp/audioplay.active"

static volatile sig_atomic_t g_stop = 0;

static void handle_signal(int sig) {
    (void)sig;
    g_stop = 1;
}

typedef enum {
    FMT_S16LE = 0,
    FMT_U8,
    FMT_S24LE,
    FMT_S32LE,
    FMT_F32LE,
    FMT_ULAW,
    FMT_ALAW
} sample_fmt_t;

typedef struct {
    int fd;
    int is_dsp;
    int volume;        /* 0..100 */
    float sw_scale;    /* extra smooth software taper for low volumes */
    int16_t out_buf[OUT_CHUNK_SAMP];
    size_t out_pos;
} audio_sink_t;

typedef struct {
    uint32_t in_rate;
    double step;       /* in_rate / OUT_RATE */
    double phase;      /* fractional position in input samples */
    int has_prev;
    float prev_sample;
} resampler_t;

static int16_t ulaw_to_linear(uint8_t uval) {
    uval = (uint8_t)~uval;
    int t = ((uval & 0x0F) << 3) + 0x84;
    t <<= ((unsigned)uval & 0x70) >> 4;
    return (int16_t)((uval & 0x80) ? (0x84 - t) : (t - 0x84));
}

static int16_t alaw_to_linear(uint8_t aval) {
    aval ^= 0x55;
    int t = (aval & 0x0F) << 4;
    int seg = ((unsigned)aval & 0x70) >> 4;
    switch (seg) {
        case 0:
            t += 8;
            break;
        case 1:
            t += 0x108;
            break;
        default:
            t += 0x108;
            t <<= seg - 1;
            break;
    }
    return (int16_t)((aval & 0x80) ? t : -t);
}

static uint16_t read_u16le(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t read_u32le(const uint8_t *p) {
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static int read_exact(FILE *fp, void *buf, size_t n) {
    uint8_t *p = (uint8_t *)buf;
    size_t got = 0;
    while (got < n) {
        size_t r = fread(p + got, 1, n - got, fp);
        if (r == 0) {
            return -1;
        }
        got += r;
    }
    return 0;
}

static int skip_bytes(FILE *fp, uint32_t n) {
    uint8_t tmp[512];
    while (n > 0) {
        size_t chunk = n > sizeof(tmp) ? sizeof(tmp) : n;
        if (read_exact(fp, tmp, chunk) != 0) {
            return -1;
        }
        n -= (uint32_t)chunk;
    }
    return 0;
}

static int write_all(int fd, const void *buf, size_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    size_t sent = 0;
    while (sent < len) {
        if (g_stop) {
            return -1;
        }
        ssize_t w = write(fd, p + sent, len - sent);
        if (w < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (w == 0) {
            return -1;
        }
        sent += (size_t)w;
    }
    return 0;
}

static int read_default_volume(const char *conf_path) {
    FILE *fp = fopen(conf_path, "r");
    if (!fp) {
        return 70;
    }
    char line[256];
    int vol = 70;
    while (fgets(line, sizeof(line), fp)) {
        if (strncmp(line, "SPEAKER_VOLUME=", 15) == 0) {
            char *val = line + 15;
            while (*val == '"' || *val == '\'' || *val == ' ') {
                val++;
            }
            char *end = NULL;
            long v = strtol(val, &end, 10);
            if (end != val) {
                if (v < 0) v = 0;
                if (v > 100) v = 100;
                vol = (int)v;
            }
        }
    }
    fclose(fp);
    return vol;
}

static const char *get_pid_path(void) {
    if (access("/var/run", W_OK) == 0) {
        return PID_PATH_PRIMARY;
    }
    return PID_PATH_FALLBACK;
}

static int stop_running_instance(void) {
    const char *paths[2] = { PID_PATH_PRIMARY, PID_PATH_FALLBACK };
    int stopped = 0;
    for (int i = 0; i < 2; i++) {
        FILE *fp = fopen(paths[i], "r");
        if (!fp) continue;
        long pid = 0;
        if (fscanf(fp, "%ld", &pid) == 1 && pid > 1 && pid != (long)getpid()) {
            if (kill((pid_t)pid, SIGTERM) == 0) {
                stopped = 1;
                for (int w = 0; w < 25; w++) {
                    if (kill((pid_t)pid, 0) != 0 && errno == ESRCH) {
                        break;
                    }
                    usleep(20000);
                }
            }
        }
        fclose(fp);
    }
    return stopped;
}

static int acquire_lock(void) {
    int fd = open(LOCK_PATH_PRIMARY, O_CREAT | O_RDWR, 0644);
    if (fd < 0) {
        fd = open(LOCK_PATH_FALLBACK, O_CREAT | O_RDWR, 0644);
    }
    if (fd < 0) {
        return -1;
    }
    if (flock(fd, LOCK_EX) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void write_pid_file(void) {
    const char *p = get_pid_path();
    FILE *fp = fopen(p, "w");
    if (fp) {
        fprintf(fp, "%ld\n", (long)getpid());
        fclose(fp);
    }
}

static void remove_pid_file(void) {
    unlink(PID_PATH_PRIMARY);
    unlink(PID_PATH_FALLBACK);
}

static int sink_flush(audio_sink_t *s) {
    if (s->out_pos == 0) {
        return 0;
    }
    int rc = write_all(s->fd, s->out_buf, s->out_pos * sizeof(int16_t));
    s->out_pos = 0;
    return rc;
}

static int sink_push_sample(audio_sink_t *s, float sample) {
    float v = sample * s->sw_scale;
    /* Gentle soft-knee peak limiting above +/- 28000 to prevent harsh speaker clipping */
    if (v > 28000.0f) {
        v = 28000.0f + (v - 28000.0f) / (1.0f + (v - 28000.0f) / 4767.0f);
    } else if (v < -28000.0f) {
        v = -28000.0f + (v + 28000.0f) / (1.0f - (v + 28000.0f) / 4767.0f);
    }
    if (v > 32767.0f) v = 32767.0f;
    if (v < -32768.0f) v = -32768.0f;

    s->out_buf[s->out_pos++] = (int16_t)lrintf(v);
    if (s->out_pos >= OUT_CHUNK_SAMP) {
        return sink_flush(s);
    }
    return 0;
}

static int sink_write_silence(audio_sink_t *s, size_t samples) {
    int16_t zeros[OUT_CHUNK_SAMP];
    memset(zeros, 0, sizeof(zeros));
    if (sink_flush(s) != 0) {
        return -1;
    }
    while (samples > 0) {
        size_t n = samples > OUT_CHUNK_SAMP ? OUT_CHUNK_SAMP : samples;
        if (write_all(s->fd, zeros, n * sizeof(int16_t)) != 0) {
            return -1;
        }
        samples -= n;
    }
    return 0;
}

static int sink_open(audio_sink_t *s, const char *output_path, int volume, int append) {
    memset(s, 0, sizeof(*s));
    s->fd = -1;
    s->volume = volume;

    if (volume <= 0) {
        s->sw_scale = 0.0f;
    } else {
        /*
         * Perceptual logarithmic volume curve (-30 dB at 1% to 0 dB at 100%).
         * On Wyze T20 boards the speaker amp is fed from fixed-gain LineOut,
         * so hardware HP gain (GOL/GOR) has little/no effect above mid levels;
         * scaling PCM in dB gives distinct, even steps across 1..100%.
         */
        double db = -30.0 * (1.0 - ((double)volume / 100.0));
        s->sw_scale = (float)pow(10.0, db / 20.0);
    }

    if (output_path && strcmp(output_path, "-") == 0) {
        s->fd = STDOUT_FILENO;
        s->is_dsp = 0;
        return 0;
    }

    if (output_path) {
        int flags = O_WRONLY | O_CREAT | (append ? O_APPEND : O_TRUNC);
        s->fd = open(output_path, flags, 0644);
        if (s->fd < 0) {
            fprintf(stderr, "audioplay: failed to open output '%s': %s\n",
                    output_path, strerror(errno));
            return -1;
        }
        s->is_dsp = 0;
        return 0;
    }

    s->fd = open(DEFAULT_DSP_DEV, O_WRONLY);
    if (s->fd < 0) {
        fprintf(stderr, "audioplay: failed to open %s: %s\n",
                DEFAULT_DSP_DEV, strerror(errno));
        return -1;
    }
    s->is_dsp = 1;

    int fmt = AFMT_S16_LE;
    int ch = OUT_CHANNELS;
    int rate = OUT_RATE;

    if (ioctl(s->fd, SNDCTL_DSP_SETFMT, &fmt) < 0) {
        fprintf(stderr, "audioplay: SNDCTL_DSP_SETFMT failed: %s\n", strerror(errno));
        close(s->fd);
        s->fd = -1;
        return -1;
    }
    if (ioctl(s->fd, SNDCTL_DSP_CHANNELS, &ch) < 0) {
        fprintf(stderr, "audioplay: SNDCTL_DSP_CHANNELS failed: %s\n", strerror(errno));
        close(s->fd);
        s->fd = -1;
        return -1;
    }
    if (ioctl(s->fd, SNDCTL_DSP_SPEED, &rate) < 0) {
        fprintf(stderr, "audioplay: SNDCTL_DSP_SPEED (%d Hz) failed: %s\n",
                OUT_RATE, strerror(errno));
        close(s->fd);
        s->fd = -1;
        return -1;
    }

    /* Keep hardware DAC/HP analog stage at full headroom (100); sw_scale controls volume */
    int hw_vol = 100;
    if (ioctl(s->fd, SNDCTL_EXT_SET_REPLAY_VOLUME, &hw_vol) < 0) {
        int mfd = open(DEFAULT_MIXER_DEV, O_RDWR);
        if (mfd >= 0) {
            int mvol = (hw_vol << 8) | hw_vol;
            if (ioctl(mfd, SOUND_MIXER_WRITE_SPEAKER, &mvol) < 0) {
                ioctl(mfd, SOUND_MIXER_WRITE_VOLUME, &mvol);
            }
            close(mfd);
        }
    }

    /* Lead-in silence gives GPIO_SPEAKER_EN (GPIO 63) time to settle */
    if (sink_write_silence(s, LEAD_PAD_SAMP) != 0) {
        close(s->fd);
        s->fd = -1;
        return -1;
    }
    return 0;
}

static void sink_close(audio_sink_t *s) {
    if (s->fd < 0) {
        return;
    }
    if (!g_stop) {
        sink_flush(s);
        if (s->is_dsp) {
            sink_write_silence(s, TRAIL_PAD_SAMP);
            ioctl(s->fd, SNDCTL_DSP_SYNC, 0);
        }
    }
    if (s->fd != STDOUT_FILENO) {
        close(s->fd);
    }
    s->fd = -1;
}

static void resampler_init(resampler_t *r, uint32_t in_rate) {
    r->in_rate = in_rate ? in_rate : OUT_RATE;
    r->step = (double)r->in_rate / (double)OUT_RATE;
    r->phase = 0.0;
    r->has_prev = 0;
    r->prev_sample = 0.0f;
}

static int resampler_push(resampler_t *r, audio_sink_t *sink, float cur_sample) {
    if (r->in_rate == OUT_RATE) {
        return sink_push_sample(sink, cur_sample);
    }

    if (!r->has_prev) {
        r->prev_sample = cur_sample;
        r->has_prev = 1;
        r->phase = 0.0;
        return 0;
    }

    /* Emit interpolated output samples falling within [0, 1) between prev and cur */
    while (r->phase < 1.0) {
        float frac = (float)r->phase;
        float out = r->prev_sample + (cur_sample - r->prev_sample) * frac;
        if (sink_push_sample(sink, out) != 0) {
            return -1;
        }
        r->phase += r->step;
    }
    r->phase -= 1.0;
    r->prev_sample = cur_sample;
    return 0;
}

static size_t bytes_per_sample(sample_fmt_t fmt) {
    switch (fmt) {
        case FMT_U8:
        case FMT_ULAW:
        case FMT_ALAW:
            return 1;
        case FMT_S16LE:
            return 2;
        case FMT_S24LE:
            return 3;
        case FMT_S32LE:
        case FMT_F32LE:
            return 4;
    }
    return 2;
}

static float decode_sample(const uint8_t *p, sample_fmt_t fmt) {
    switch (fmt) {
        case FMT_U8:
            return ((float)((int)p[0] - 128)) * 256.0f;
        case FMT_S16LE: {
            int16_t v = (int16_t)read_u16le(p);
            return (float)v;
        }
        case FMT_S24LE: {
            int32_t v = (int32_t)p[0] | ((int32_t)p[1] << 8) | ((int32_t)p[2] << 16);
            if (v & 0x800000) v |= ~0xFFFFFF;
            return (float)(v >> 8);
        }
        case FMT_S32LE: {
            int32_t v = (int32_t)read_u32le(p);
            return (float)(v >> 16);
        }
        case FMT_F32LE: {
            uint32_t u = read_u32le(p);
            float f = 0.0f;
            memcpy(&f, &u, sizeof(f));
            if (f > 1.0f) f = 1.0f;
            if (f < -1.0f) f = -1.0f;
            return f * 32767.0f;
        }
        case FMT_ULAW:
            return (float)ulaw_to_linear(p[0]);
        case FMT_ALAW:
            return (float)alaw_to_linear(p[0]);
    }
    return 0.0f;
}

static int stream_pcm(FILE *fp, audio_sink_t *sink, sample_fmt_t fmt,
                      uint32_t rate, uint16_t channels, uint64_t max_bytes) {
    if (channels == 0 || channels > 8 || rate < 1000 || rate > 192000) {
        fprintf(stderr, "audioplay: unsupported PCM parameters (rate=%u, ch=%u)\n",
                rate, channels);
        return -1;
    }

    size_t bps = bytes_per_sample(fmt);
    size_t frame_bytes = bps * channels;
    uint8_t buf[4096];
    size_t frames_per_read = sizeof(buf) / frame_bytes;
    if (frames_per_read == 0) {
        return -1;
    }
    size_t read_chunk = frames_per_read * frame_bytes;

    resampler_t resampler;
    resampler_init(&resampler, rate);

    uint64_t remaining = max_bytes;
    size_t leftover = 0;

    while (!g_stop) {
        size_t to_read = read_chunk - leftover;
        if (max_bytes != UINT64_MAX && remaining < to_read) {
            to_read = (size_t)remaining;
        }
        if (to_read == 0) {
            break;
        }

        size_t r = fread(buf + leftover, 1, to_read, fp);
        if (r == 0) {
            break;
        }
        if (max_bytes != UINT64_MAX) {
            remaining -= r;
        }

        size_t total = leftover + r;
        size_t nframes = total / frame_bytes;
        size_t consumed = nframes * frame_bytes;

        for (size_t i = 0; i < nframes; i++) {
            const uint8_t *fp_ptr = buf + i * frame_bytes;
            float mono = 0.0f;
            for (uint16_t c = 0; c < channels; c++) {
                mono += decode_sample(fp_ptr + c * bps, fmt);
            }
            mono /= (float)channels;
            if (resampler_push(&resampler, sink, mono) != 0) {
                return g_stop ? 0 : -1;
            }
        }

        leftover = total - consumed;
        if (leftover > 0) {
            memmove(buf, buf + consumed, leftover);
        }
    }

    return 0;
}

static int play_wav_stream(FILE *fp, audio_sink_t *sink) {
    uint8_t hdr[12];
    if (read_exact(fp, hdr, sizeof(hdr)) != 0) {
        fprintf(stderr, "audioplay: failed to read WAV header\n");
        return -1;
    }
    if (memcmp(hdr, "RIFF", 4) != 0 || memcmp(hdr + 8, "WAVE", 4) != 0) {
        fprintf(stderr, "audioplay: not a RIFF/WAVE stream\n");
        return -1;
    }

    int have_fmt = 0;
    sample_fmt_t fmt = FMT_S16LE;
    uint32_t rate = 16000;
    uint16_t channels = 1;

    while (!g_stop) {
        uint8_t chdr[8];
        if (read_exact(fp, chdr, sizeof(chdr)) != 0) {
            fprintf(stderr, "audioplay: unexpected EOF before WAV data chunk\n");
            return -1;
        }
        uint32_t csize = read_u32le(chdr + 4);

        if (memcmp(chdr, "fmt ", 4) == 0) {
            if (csize < 16 || csize > 4096) {
                fprintf(stderr, "audioplay: invalid WAV fmt chunk size %u\n", csize);
                return -1;
            }
            uint8_t fbuf[4096];
            if (read_exact(fp, fbuf, csize) != 0) {
                return -1;
            }
            if (csize & 1) {
                skip_bytes(fp, 1);
            }

            uint16_t audio_fmt = read_u16le(fbuf + 0);
            channels = read_u16le(fbuf + 2);
            rate = read_u32le(fbuf + 4);
            uint16_t bits = read_u16le(fbuf + 14);

            if (audio_fmt == 0xFFFE && csize >= 40) {
                /* WAVE_FORMAT_EXTENSIBLE: first 2 bytes of SubFormat GUID */
                audio_fmt = read_u16le(fbuf + 24);
            }

            if (audio_fmt == 1) {
                if (bits == 8) fmt = FMT_U8;
                else if (bits == 16) fmt = FMT_S16LE;
                else if (bits == 24) fmt = FMT_S24LE;
                else if (bits == 32) fmt = FMT_S32LE;
                else {
                    fprintf(stderr, "audioplay: unsupported PCM bit depth %u\n", bits);
                    return -1;
                }
            } else if (audio_fmt == 3 && bits == 32) {
                fmt = FMT_F32LE;
            } else if (audio_fmt == 6) {
                fmt = FMT_ALAW;
            } else if (audio_fmt == 7) {
                fmt = FMT_ULAW;
            } else {
                fprintf(stderr, "audioplay: unsupported WAV format tag 0x%04x (%u bits)\n",
                        audio_fmt, bits);
                return -1;
            }
            have_fmt = 1;
        } else if (memcmp(chdr, "data", 4) == 0) {
            if (!have_fmt) {
                fprintf(stderr, "audioplay: WAV data chunk appeared before fmt chunk\n");
                return -1;
            }
            /* Streamed WAVs sometimes specify 0 or 0xFFFFFFFF as unknown data length */
            uint64_t limit = (csize == 0 || csize == 0xFFFFFFFFu) ? UINT64_MAX : (uint64_t)csize;
            return stream_pcm(fp, sink, fmt, rate, channels, limit);
        } else {
            uint32_t skip = csize + (csize & 1);
            if (skip_bytes(fp, skip) != 0) {
                return -1;
            }
        }
    }
    return 0;
}

typedef struct {
    double freq_hz;     /* 0 = silence/gap */
    int duration_ms;
    double decay;       /* 0 = flat tone with fade, >0 = bell-like exponential decay */
    double amplitude;   /* 0..1 */
} note_t;

static int play_notes(audio_sink_t *sink, const note_t *notes, size_t count) {
    for (size_t i = 0; i < count && !g_stop; i++) {
        int total_samples = (notes[i].duration_ms * OUT_RATE) / 1000;
        int ramp = (8 * OUT_RATE) / 1000; /* 8 ms smooth attack/release */
        if (ramp * 2 > total_samples) {
            ramp = total_samples / 2;
        }

        for (int n = 0; n < total_samples && !g_stop; n++) {
            float sample = 0.0f;
            if (notes[i].freq_hz > 0.0) {
                double t = (double)n / (double)OUT_RATE;
                double env = 1.0;
                if (ramp > 0 && n < ramp) {
                    env *= 0.5 * (1.0 - cos(M_PI * (double)n / (double)ramp));
                }
                if (ramp > 0 && n >= total_samples - ramp) {
                    double rel = (double)(total_samples - 1 - n) / (double)ramp;
                    env *= 0.5 * (1.0 - cos(M_PI * rel));
                }
                if (notes[i].decay > 0.0) {
                    env *= exp(-notes[i].decay * t);
                }
                double w = 2.0 * M_PI * notes[i].freq_hz * t;
                /* Fundamental + subtle 2nd harmonic for warm clarity on small speakers */
                double wave = 0.87 * sin(w) + 0.13 * sin(2.0 * w);
                sample = (float)(wave * env * notes[i].amplitude * 24000.0);
            }
            if (sink_push_sample(sink, sample) != 0) {
                return g_stop ? 0 : -1;
            }
        }
    }
    return 0;
}

static int play_chime(audio_sink_t *sink, const char *name) {
    static const note_t chime_boot[] = {
        { 523.25, 110, 4.0, 0.85 }, /* C5 */
        { 659.25, 110, 4.0, 0.85 }, /* E5 */
        { 783.99, 120, 4.0, 0.90 }, /* G5 */
        { 1046.50, 280, 4.5, 0.95 } /* C6 */
    };
    static const note_t chime_wifi[] = {
        { 783.99, 130, 4.0, 0.85 }, /* G5 */
        { 0.0,     30, 0.0, 0.00 },
        { 1046.50, 260, 4.5, 0.95 } /* C6 */
    };
    static const note_t chime_ap[] = {
        { 659.25, 160, 3.5, 0.85 }, /* E5 */
        { 0.0,     40, 0.0, 0.00 },
        { 523.25, 240, 4.0, 0.85 }  /* C5 */
    };
    static const note_t chime_ok[] = {
        { 880.00, 100, 3.0, 0.85 }, /* A5 */
        { 1108.73, 180, 4.5, 0.90 } /* C#6 */
    };
    static const note_t chime_ding[] = {
        { 659.25, 260, 4.5, 0.95 }, /* E5 */
        { 523.25, 480, 3.5, 0.95 }  /* C5 */
    };
    static const note_t chime_alert[] = {
        { 880.00, 120, 1.5, 0.95 },
        { 0.0,     40, 0.0, 0.00 },
        { 1046.50, 120, 1.5, 0.95 },
        { 0.0,     40, 0.0, 0.00 },
        { 880.00, 180, 2.0, 0.95 }
    };
    static const note_t chime_beep[] = {
        { 880.00, 150, 0.0, 0.85 }
    };

    if (strcmp(name, "boot") == 0) {
        return play_notes(sink, chime_boot, sizeof(chime_boot) / sizeof(chime_boot[0]));
    } else if (strcmp(name, "wifi") == 0) {
        return play_notes(sink, chime_wifi, sizeof(chime_wifi) / sizeof(chime_wifi[0]));
    } else if (strcmp(name, "ap") == 0) {
        return play_notes(sink, chime_ap, sizeof(chime_ap) / sizeof(chime_ap[0]));
    } else if (strcmp(name, "ok") == 0) {
        return play_notes(sink, chime_ok, sizeof(chime_ok) / sizeof(chime_ok[0]));
    } else if (strcmp(name, "ding") == 0) {
        return play_notes(sink, chime_ding, sizeof(chime_ding) / sizeof(chime_ding[0]));
    } else if (strcmp(name, "alert") == 0) {
        return play_notes(sink, chime_alert, sizeof(chime_alert) / sizeof(chime_alert[0]));
    } else if (strcmp(name, "beep") == 0) {
        return play_notes(sink, chime_beep, sizeof(chime_beep) / sizeof(chime_beep[0]));
    }

    fprintf(stderr, "audioplay: unknown chime '%s' (valid: boot, wifi, ap, ok, ding, alert, beep)\n",
            name);
    return -1;
}

static int parse_fmt_arg(const char *s, sample_fmt_t *out) {
    if (strcmp(s, "s16le") == 0) { *out = FMT_S16LE; return 0; }
    if (strcmp(s, "u8") == 0)    { *out = FMT_U8;    return 0; }
    if (strcmp(s, "s24le") == 0) { *out = FMT_S24LE; return 0; }
    if (strcmp(s, "s32le") == 0) { *out = FMT_S32LE; return 0; }
    if (strcmp(s, "f32le") == 0) { *out = FMT_F32LE; return 0; }
    if (strcmp(s, "ulaw") == 0)  { *out = FMT_ULAW;  return 0; }
    if (strcmp(s, "alaw") == 0)  { *out = FMT_ALAW;  return 0; }
    return -1;
}

/* ============================================================================
 * Multi-Protocol Live Talkback Server (Raw TCP / HTTP POST / RFC 6455 WebSocket)
 * ============================================================================ */

#define TALKBACK_HDR_MAX        8192
#define TALKBACK_WS_FRAME_MAX   262144
#define TALKBACK_TCP_TIMEOUT_MS 5000
#define TALKBACK_WS_IDLE_DSP_MS 600
#define TALKBACK_WS_IDLE_CON_MS 60000

/* Compact RFC 3174 SHA-1 for RFC 6455 WebSocket handshake (no OpenSSL needed) */
static uint32_t sha1_rol32(uint32_t v, unsigned bits) {
    return (v << bits) | (v >> (32U - bits));
}

static void sha1_process_block(uint32_t h[5], const uint8_t block[64]) {
    uint32_t w[80];
    for (int i = 0; i < 16; i++) {
        w[i] = ((uint32_t)block[i * 4] << 24) |
               ((uint32_t)block[i * 4 + 1] << 16) |
               ((uint32_t)block[i * 4 + 2] << 8) |
               ((uint32_t)block[i * 4 + 3]);
    }
    for (int i = 16; i < 80; i++) {
        w[i] = sha1_rol32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    }

    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 80; i++) {
        uint32_t f, k;
        if (i < 20) {
            f = (b & c) | ((~b) & d);
            k = 0x5A827999U;
        } else if (i < 40) {
            f = b ^ c ^ d;
            k = 0x6ED9EBA1U;
        } else if (i < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8F1BBCDCU;
        } else {
            f = b ^ c ^ d;
            k = 0xCA62C1D6U;
        }
        uint32_t temp = sha1_rol32(a, 5) + f + e + k + w[i];
        e = d;
        d = c;
        c = sha1_rol32(b, 30);
        b = a;
        a = temp;
    }

    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
    h[4] += e;
}

static void sha1_hash(const uint8_t *msg, size_t len, uint8_t digest[20]) {
    uint32_t h[5] = {
        0x67452301U, 0xEFCDAB89U, 0x98BADCFEU, 0x10325476U, 0xC3D2E1F0U
    };
    uint8_t block[64];
    size_t pos = 0;

    while (len - pos >= 64) {
        sha1_process_block(h, msg + pos);
        pos += 64;
    }

    size_t rem = len - pos;
    memset(block, 0, sizeof(block));
    if (rem > 0) {
        memcpy(block, msg + pos, rem);
    }
    block[rem] = 0x80;

    if (rem >= 56) {
        sha1_process_block(h, block);
        memset(block, 0, sizeof(block));
    }

    uint64_t bit_len = (uint64_t)len * 8ULL;
    for (int i = 0; i < 8; i++) {
        block[56 + i] = (uint8_t)((bit_len >> (56 - i * 8)) & 0xFFU);
    }
    sha1_process_block(h, block);

    for (int i = 0; i < 5; i++) {
        digest[i * 4]     = (uint8_t)((h[i] >> 24) & 0xFFU);
        digest[i * 4 + 1] = (uint8_t)((h[i] >> 16) & 0xFFU);
        digest[i * 4 + 2] = (uint8_t)((h[i] >> 8) & 0xFFU);
        digest[i * 4 + 3] = (uint8_t)(h[i] & 0xFFU);
    }
}

static void base64_encode(const uint8_t *in, size_t len, char *out) {
    static const char tbl[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t o = 0;
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = ((uint32_t)in[i] << 16);
        if (i + 1 < len) v |= ((uint32_t)in[i + 1] << 8);
        if (i + 2 < len) v |= (uint32_t)in[i + 2];

        out[o++] = tbl[(v >> 18) & 0x3F];
        out[o++] = tbl[(v >> 12) & 0x3F];
        out[o++] = (i + 1 < len) ? tbl[(v >> 6) & 0x3F] : '=';
        out[o++] = (i + 2 < len) ? tbl[v & 0x3F] : '=';
    }
    out[o] = '\0';
}

/* Managed DSP playback session with half-duplex mic mute signaling */
typedef struct {
    int active;
    int lock_fd;
    audio_sink_t sink;
    const char *output_path;
} dsp_session_t;

static void dsp_session_init(dsp_session_t *sess, const char *output_path) {
    memset(sess, 0, sizeof(*sess));
    sess->lock_fd = -1;
    sess->sink.fd = -1;
    sess->output_path = output_path;
}

/* Returns 0 on open, 1 if muted (vol==0), -1 on error */
static int dsp_session_open(dsp_session_t *sess, int vol_override) {
    if (sess->active) {
        return 0;
    }
    int vol = (vol_override >= 0) ? vol_override : read_default_volume(DEFAULT_CONF_PATH);
    if (vol < 0) vol = 0;
    if (vol > 100) vol = 100;

    if (vol == 0 && !sess->output_path) {
        return 1; /* muted: do not power on speaker amp or mute mic */
    }

    if (!sess->output_path) {
        sess->lock_fd = acquire_lock();
        int afd = open(ACTIVE_FLAG_PATH, O_CREAT | O_WRONLY | O_TRUNC, 0644);
        if (afd >= 0) {
            close(afd);
            usleep(45000); /* 45 ms allows videocapture to fade mic to 0 before speaker wakes */
        }
    }

    if (sink_open(&sess->sink, sess->output_path, vol, 1) != 0) {
        if (!sess->output_path) {
            unlink(ACTIVE_FLAG_PATH);
            if (sess->lock_fd >= 0) {
                flock(sess->lock_fd, LOCK_UN);
                close(sess->lock_fd);
                sess->lock_fd = -1;
            }
        }
        return -1;
    }

    sess->active = 1;
    return 0;
}

static void dsp_session_close(dsp_session_t *sess) {
    if (!sess->active) {
        return;
    }
    sink_close(&sess->sink);
    if (!sess->output_path) {
        if (!g_stop) {
            usleep(120000); /* let speaker amp/room tail decay before unmuting mic */
        }
        unlink(ACTIVE_FLAG_PATH);
        if (sess->lock_fd >= 0) {
            flock(sess->lock_fd, LOCK_UN);
            close(sess->lock_fd);
            sess->lock_fd = -1;
        }
    }
    sess->active = 0;
}

/* Incremental PCM decoder + resampler for arbitrary network chunk boundaries */
typedef struct {
    sample_fmt_t fmt;
    uint32_t rate;
    uint16_t channels;
    size_t bps;
    size_t frame_bytes;
    resampler_t resampler;
    uint8_t leftover[32];
    size_t leftover_len;
} pcm_feeder_t;

static int pcm_feeder_init(pcm_feeder_t *f, sample_fmt_t fmt, uint32_t rate, uint16_t channels) {
    if (channels == 0 || channels > 8 || rate < 1000 || rate > 192000) {
        return -1;
    }
    memset(f, 0, sizeof(*f));
    f->fmt = fmt;
    f->rate = rate;
    f->channels = channels;
    f->bps = bytes_per_sample(fmt);
    f->frame_bytes = f->bps * channels;
    if (f->frame_bytes == 0 || f->frame_bytes > sizeof(f->leftover)) {
        return -1;
    }
    resampler_init(&f->resampler, rate);
    return 0;
}

static int pcm_feeder_feed_frame(pcm_feeder_t *f, audio_sink_t *sink, const uint8_t *fp_ptr) {
    float mono = 0.0f;
    for (uint16_t c = 0; c < f->channels; c++) {
        mono += decode_sample(fp_ptr + c * f->bps, f->fmt);
    }
    mono /= (float)f->channels;
    return resampler_push(&f->resampler, sink, mono);
}

static int pcm_feeder_write(pcm_feeder_t *f, audio_sink_t *sink, const uint8_t *data, size_t len) {
    size_t pos = 0;
    if (f->leftover_len > 0) {
        size_t need = f->frame_bytes - f->leftover_len;
        size_t take = len < need ? len : need;
        memcpy(f->leftover + f->leftover_len, data, take);
        f->leftover_len += take;
        pos += take;
        if (f->leftover_len == f->frame_bytes) {
            if (pcm_feeder_feed_frame(f, sink, f->leftover) != 0) {
                return -1;
            }
            f->leftover_len = 0;
        }
    }

    while (pos + f->frame_bytes <= len) {
        if (pcm_feeder_feed_frame(f, sink, data + pos) != 0) {
            return -1;
        }
        pos += f->frame_bytes;
    }

    if (pos < len) {
        size_t rem = len - pos;
        memcpy(f->leftover, data + pos, rem);
        f->leftover_len = rem;
    }
    return 0;
}

/* Buffered socket reader with poll() timeouts and stop-signal awareness */
typedef struct {
    int fd;
    const uint8_t *prebuf;
    size_t prelen;
    size_t prepos;
} net_buf_t;

static int sock_write_all(int fd, const void *buf, size_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    size_t sent = 0;
    while (sent < len) {
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLOUT;
        pfd.revents = 0;
        int pr = poll(&pfd, 1, 2000);
        if (pr <= 0) {
            if (pr < 0 && errno == EINTR && !g_stop) continue;
            return -1;
        }
        ssize_t w = send(fd, p + sent, len - sent, MSG_NOSIGNAL);
        if (w < 0) {
            if (errno == EINTR && !g_stop) continue;
            return -1;
        }
        if (w == 0) {
            return -1;
        }
        sent += (size_t)w;
    }
    return 0;
}

/* Wait until data is buffered or socket is readable. Returns 1=ready, 0=timeout, -1=stop/err */
static int nb_wait_readable(net_buf_t *nb, int timeout_ms) {
    if (nb->prepos < nb->prelen) {
        return 1;
    }
    int elapsed = 0;
    while (!g_stop) {
        int slice = timeout_ms - elapsed;
        if (slice <= 0) {
            return 0;
        }
        if (slice > 250) {
            slice = 250;
        }
        struct pollfd pfd;
        pfd.fd = nb->fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int pr = poll(&pfd, 1, slice);
        if (pr > 0) {
            return 1;
        }
        if (pr < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        elapsed += slice;
    }
    return -1;
}

/* Returns >0 bytes read, 0 on EOF, -1 on error/stop, -2 on timeout */
static ssize_t nb_read(net_buf_t *nb, uint8_t *dst, size_t max_len, int timeout_ms) {
    if (max_len == 0) {
        return 0;
    }
    if (nb->prepos < nb->prelen) {
        size_t avail = nb->prelen - nb->prepos;
        size_t take = avail < max_len ? avail : max_len;
        memcpy(dst, nb->prebuf + nb->prepos, take);
        nb->prepos += take;
        return (ssize_t)take;
    }
    int wr = nb_wait_readable(nb, timeout_ms);
    if (wr == 0) return -2;
    if (wr < 0) return -1;

    while (!g_stop) {
        ssize_t r = read(nb->fd, dst, max_len);
        if (r < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        return r;
    }
    return -1;
}

static int nb_read_exact(net_buf_t *nb, uint8_t *dst, size_t n, int timeout_ms) {
    size_t got = 0;
    while (got < n) {
        ssize_t r = nb_read(nb, dst + got, n - got, timeout_ms);
        if (r <= 0) {
            return (r == -2) ? -2 : -1;
        }
        got += (size_t)r;
    }
    return 0;
}

static int nb_read_line(net_buf_t *nb, char *line, size_t max_len, int timeout_ms) {
    size_t pos = 0;
    while (pos + 1 < max_len) {
        uint8_t c = 0;
        ssize_t r = nb_read(nb, &c, 1, timeout_ms);
        if (r <= 0) {
            return -1;
        }
        if (c == '\n') {
            if (pos > 0 && line[pos - 1] == '\r') {
                pos--;
            }
            line[pos] = '\0';
            return (int)pos;
        }
        line[pos++] = (char)c;
    }
    line[pos] = '\0';
    return -1;
}

/* Unified stream source for Raw TCP, HTTP Content-Length, and HTTP Chunked */
typedef struct {
    net_buf_t *nb;
    int chunked;
    int64_t remaining; /* -1 = unbounded until EOF */
    size_t chunk_left;
    int eof;
    int timeout_ms;
} byte_source_t;

static ssize_t bs_read(byte_source_t *bs, uint8_t *dst, size_t max_len) {
    if (bs->eof || max_len == 0) {
        return 0;
    }
    if (bs->chunked) {
        while (bs->chunk_left == 0) {
            char line[64];
            if (nb_read_line(bs->nb, line, sizeof(line), bs->timeout_ms) < 0) {
                bs->eof = 1;
                return -1;
            }
            char *semi = strchr(line, ';');
            if (semi) *semi = '\0';
            char *end = NULL;
            unsigned long clen = strtoul(line, &end, 16);
            if (end == line) {
                bs->eof = 1;
                return -1;
            }
            if (clen == 0) {
                /* Drain optional trailer lines up to blank line */
                while (nb_read_line(bs->nb, line, sizeof(line), 500) > 0) {
                }
                bs->eof = 1;
                return 0;
            }
            bs->chunk_left = (size_t)clen;
        }
        size_t to_read = max_len < bs->chunk_left ? max_len : bs->chunk_left;
        ssize_t r = nb_read(bs->nb, dst, to_read, bs->timeout_ms);
        if (r <= 0) {
            bs->eof = 1;
            return r == 0 ? 0 : -1;
        }
        bs->chunk_left -= (size_t)r;
        if (bs->chunk_left == 0) {
            /* Consume trailing CRLF after chunk payload */
            char crlf[8];
            nb_read_line(bs->nb, crlf, sizeof(crlf), bs->timeout_ms);
        }
        return r;
    }

    size_t to_read = max_len;
    if (bs->remaining >= 0) {
        if (bs->remaining == 0) {
            bs->eof = 1;
            return 0;
        }
        if ((uint64_t)bs->remaining < to_read) {
            to_read = (size_t)bs->remaining;
        }
    }
    ssize_t r = nb_read(bs->nb, dst, to_read, bs->timeout_ms);
    if (r <= 0) {
        bs->eof = 1;
        return r == 0 ? 0 : -1;
    }
    if (bs->remaining >= 0) {
        bs->remaining -= r;
    }
    return r;
}

static int bs_read_exact(byte_source_t *bs, uint8_t *dst, size_t n) {
    size_t got = 0;
    while (got < n) {
        ssize_t r = bs_read(bs, dst + got, n - got);
        if (r <= 0) {
            return -1;
        }
        got += (size_t)r;
    }
    return 0;
}

static int bs_skip(byte_source_t *bs, uint32_t n) {
    uint8_t tmp[512];
    while (n > 0) {
        size_t chunk = n > sizeof(tmp) ? sizeof(tmp) : n;
        if (bs_read_exact(bs, tmp, chunk) != 0) {
            return -1;
        }
        n -= (uint32_t)chunk;
    }
    return 0;
}

/* Stream PCM or auto-detected RIFF/WAVE from any byte_source_t */
static int stream_from_source(byte_source_t *bs, dsp_session_t *sess, int vol_override,
                              sample_fmt_t fmt, uint32_t rate, uint16_t channels) {
    uint8_t head[12];
    size_t head_len = 0;
    while (head_len < sizeof(head)) {
        ssize_t r = bs_read(bs, head + head_len, sizeof(head) - head_len);
        if (r <= 0) {
            break;
        }
        head_len += (size_t)r;
    }
    if (head_len == 0) {
        return 0;
    }

    int is_wav = (head_len == 12 &&
                  memcmp(head, "RIFF", 4) == 0 &&
                  memcmp(head + 8, "WAVE", 4) == 0);
    uint64_t data_limit = UINT64_MAX;

    if (is_wav) {
        int have_fmt = 0;
        while (!g_stop) {
            uint8_t chdr[8];
            if (bs_read_exact(bs, chdr, sizeof(chdr)) != 0) {
                return -1;
            }
            uint32_t csize = read_u32le(chdr + 4);
            if (memcmp(chdr, "fmt ", 4) == 0) {
                if (csize < 16 || csize > 4096) {
                    return -1;
                }
                uint8_t fbuf[4096];
                if (bs_read_exact(bs, fbuf, csize) != 0) {
                    return -1;
                }
                if (csize & 1) {
                    bs_skip(bs, 1);
                }
                uint16_t audio_fmt = read_u16le(fbuf + 0);
                channels = read_u16le(fbuf + 2);
                rate = read_u32le(fbuf + 4);
                uint16_t bits = read_u16le(fbuf + 14);
                if (audio_fmt == 0xFFFE && csize >= 40) {
                    audio_fmt = read_u16le(fbuf + 24);
                }
                if (audio_fmt == 1) {
                    if (bits == 8) fmt = FMT_U8;
                    else if (bits == 16) fmt = FMT_S16LE;
                    else if (bits == 24) fmt = FMT_S24LE;
                    else if (bits == 32) fmt = FMT_S32LE;
                    else return -1;
                } else if (audio_fmt == 3 && bits == 32) {
                    fmt = FMT_F32LE;
                } else if (audio_fmt == 6) {
                    fmt = FMT_ALAW;
                } else if (audio_fmt == 7) {
                    fmt = FMT_ULAW;
                } else {
                    return -1;
                }
                have_fmt = 1;
            } else if (memcmp(chdr, "data", 4) == 0) {
                if (!have_fmt) {
                    return -1;
                }
                data_limit = (csize == 0 || csize == 0xFFFFFFFFu) ? UINT64_MAX : (uint64_t)csize;
                break;
            } else {
                if (bs_skip(bs, csize + (csize & 1)) != 0) {
                    return -1;
                }
            }
        }
    }

    pcm_feeder_t feeder;
    if (pcm_feeder_init(&feeder, fmt, rate, channels) != 0) {
        return -1;
    }

    int drc = dsp_session_open(sess, vol_override);
    if (drc < 0) {
        return -1;
    }
    int muted = (drc == 1);

    if (!is_wav && !muted) {
        if (pcm_feeder_write(&feeder, &sess->sink, head, head_len) != 0) {
            dsp_session_close(sess);
            return -1;
        }
    }

    uint8_t buf[4096];
    uint64_t rem = data_limit;
    while (!g_stop && rem > 0) {
        size_t want = sizeof(buf);
        if (rem != UINT64_MAX && rem < want) {
            want = (size_t)rem;
        }
        ssize_t r = bs_read(bs, buf, want);
        if (r <= 0) {
            break;
        }
        if (rem != UINT64_MAX) {
            rem -= (uint64_t)r;
        }
        if (!muted) {
            if (pcm_feeder_write(&feeder, &sess->sink, buf, (size_t)r) != 0) {
                break;
            }
        }
    }

    dsp_session_close(sess);
    return 0;
}

/* Query string helper for /talkback?vol=80&rate=16000&ch=1&fmt=s16le */
typedef struct {
    int vol;
    uint32_t rate;
    uint16_t channels;
    sample_fmt_t fmt;
} stream_params_t;

static void parse_query_params(const char *query, stream_params_t *p) {
    if (!query || !*query) {
        return;
    }
    const char *cur = query;
    while (*cur) {
        const char *amp = strchr(cur, '&');
        size_t plen = amp ? (size_t)(amp - cur) : strlen(cur);
        const char *eq = memchr(cur, '=', plen);
        if (eq) {
            size_t klen = (size_t)(eq - cur);
            size_t vlen = plen - klen - 1;
            char val[32];
            if (vlen >= sizeof(val)) vlen = sizeof(val) - 1;
            memcpy(val, eq + 1, vlen);
            val[vlen] = '\0';

            if (klen == 3 && strncmp(cur, "vol", 3) == 0 && vlen > 0) {
                int v = atoi(val);
                if (v < 0) v = 0;
                if (v > 100) v = 100;
                p->vol = v;
            } else if (klen == 4 && strncmp(cur, "rate", 4) == 0 && vlen > 0) {
                uint32_t r = (uint32_t)strtoul(val, NULL, 10);
                if (r >= 1000 && r <= 192000) p->rate = r;
            } else if (klen == 2 && strncmp(cur, "ch", 2) == 0 && vlen > 0) {
                uint16_t c = (uint16_t)strtoul(val, NULL, 10);
                if (c >= 1 && c <= 8) p->channels = c;
            } else if (klen == 3 && strncmp(cur, "fmt", 3) == 0 && vlen > 0) {
                sample_fmt_t f;
                if (parse_fmt_arg(val, &f) == 0) p->fmt = f;
            }
        }
        if (!amp) break;
        cur = amp + 1;
    }
}

static int ws_send_control(int fd, uint8_t opcode, const uint8_t *payload, size_t len) {
    if (len > 125) len = 125;
    uint8_t frame[2 + 125];
    frame[0] = (uint8_t)(0x80U | (opcode & 0x0FU));
    frame[1] = (uint8_t)len;
    if (len > 0 && payload) {
        memcpy(frame + 2, payload, len);
    }
    return sock_write_all(fd, frame, 2 + len);
}

static void handle_websocket(net_buf_t *nb, const char *output_path, stream_params_t params) {
    dsp_session_t sess;
    dsp_session_init(&sess, output_path);

    pcm_feeder_t feeder;
    if (pcm_feeder_init(&feeder, params.fmt, params.rate, params.channels) != 0) {
        return;
    }

    int muted = 0;

    while (!g_stop) {
        int wait_ms = sess.active ? TALKBACK_WS_IDLE_DSP_MS : TALKBACK_WS_IDLE_CON_MS;
        int wr = nb_wait_readable(nb, wait_ms);
        if (wr == 0) {
            if (sess.active) {
                /* Auto-release speaker & unmute mic after brief pause between talk bursts */
                dsp_session_close(&sess);
                muted = 0;
                continue;
            }
            /* Idle WebSocket keepalive timeout */
            break;
        }
        if (wr < 0) {
            break;
        }

        uint8_t hdr[2];
        if (nb_read_exact(nb, hdr, 2, 2000) != 0) {
            break;
        }

        uint8_t opcode = hdr[0] & 0x0FU;
        int masked = (hdr[1] & 0x80U) != 0;
        uint64_t plen = hdr[1] & 0x7FU;

        if (plen == 126) {
            uint8_t ext[2];
            if (nb_read_exact(nb, ext, 2, 2000) != 0) break;
            plen = ((uint64_t)ext[0] << 8) | (uint64_t)ext[1];
        } else if (plen == 127) {
            uint8_t ext[8];
            if (nb_read_exact(nb, ext, 8, 2000) != 0) break;
            plen = 0;
            for (int i = 0; i < 8; i++) {
                plen = (plen << 8) | (uint64_t)ext[i];
            }
        }

        if (plen > TALKBACK_WS_FRAME_MAX) {
            ws_send_control(nb->fd, 0x8, NULL, 0);
            break;
        }

        uint8_t mask[4] = { 0, 0, 0, 0 };
        if (masked) {
            if (nb_read_exact(nb, mask, 4, 2000) != 0) break;
        }

        if (opcode == 0x8) {
            /* CLOSE frame */
            uint8_t drain[128];
            uint64_t rem = plen;
            while (rem > 0) {
                size_t chunk = rem > sizeof(drain) ? sizeof(drain) : (size_t)rem;
                if (nb_read_exact(nb, drain, chunk, 1000) != 0) break;
                rem -= chunk;
            }
            ws_send_control(nb->fd, 0x8, NULL, 0);
            break;
        } else if (opcode == 0x9) {
            /* PING -> PONG */
            uint8_t pbuf[125];
            size_t to_read = plen > sizeof(pbuf) ? sizeof(pbuf) : (size_t)plen;
            if (to_read > 0 && nb_read_exact(nb, pbuf, to_read, 2000) != 0) break;
            if (masked) {
                for (size_t i = 0; i < to_read; i++) pbuf[i] ^= mask[i & 3];
            }
            uint64_t extra = plen - to_read;
            while (extra > 0) {
                uint8_t d[64];
                size_t c = extra > sizeof(d) ? sizeof(d) : (size_t)extra;
                if (nb_read_exact(nb, d, c, 1000) != 0) break;
                extra -= c;
            }
            ws_send_control(nb->fd, 0xA, pbuf, to_read);
        } else if (opcode == 0xA) {
            /* PONG: drain */
            uint8_t d[128];
            uint64_t rem = plen;
            while (rem > 0) {
                size_t c = rem > sizeof(d) ? sizeof(d) : (size_t)rem;
                if (nb_read_exact(nb, d, c, 1000) != 0) break;
                rem -= c;
            }
        } else if (opcode == 0x1) {
            /* TEXT control commands: "end"/"stop" releases speaker immediately, "vol=N" updates gain */
            char tbuf[257];
            size_t to_read = plen < 256 ? (size_t)plen : 256;
            if (to_read > 0 && nb_read_exact(nb, (uint8_t *)tbuf, to_read, 2000) != 0) break;
            if (masked) {
                for (size_t i = 0; i < to_read; i++) tbuf[i] = (char)((uint8_t)tbuf[i] ^ mask[i & 3]);
            }
            tbuf[to_read] = '\0';
            uint64_t extra = plen - to_read;
            while (extra > 0) {
                uint8_t d[128];
                size_t c = extra > sizeof(d) ? sizeof(d) : (size_t)extra;
                if (nb_read_exact(nb, d, c, 1000) != 0) break;
                extra -= c;
            }

            if (strcmp(tbuf, "end") == 0 || strcmp(tbuf, "stop") == 0) {
                dsp_session_close(&sess);
                muted = 0;
            } else if (strncmp(tbuf, "vol=", 4) == 0) {
                int v = atoi(tbuf + 4);
                if (v < 0) v = 0;
                if (v > 100) v = 100;
                params.vol = v;
            }
        } else if (opcode == 0x2 || opcode == 0x0) {
            /* BINARY audio frame: lazily open DSP on first audio frame */
            if (!sess.active && !muted && plen > 0) {
                int drc = dsp_session_open(&sess, params.vol);
                if (drc < 0) {
                    break;
                }
                if (drc == 1) {
                    muted = 1;
                } else {
                    pcm_feeder_init(&feeder, params.fmt, params.rate, params.channels);
                }
            }

            uint8_t buf[4096];
            uint64_t offset = 0;
            int io_err = 0;
            while (offset < plen) {
                size_t chunk = (plen - offset) > sizeof(buf) ? sizeof(buf) : (size_t)(plen - offset);
                if (nb_read_exact(nb, buf, chunk, 2000) != 0) {
                    io_err = 1;
                    break;
                }
                if (masked) {
                    for (size_t i = 0; i < chunk; i++) {
                        buf[i] ^= mask[(offset + i) & 3];
                    }
                }
                if (!muted && sess.active) {
                    if (pcm_feeder_write(&feeder, &sess.sink, buf, chunk) != 0) {
                        io_err = 1;
                        break;
                    }
                }
                offset += chunk;
            }
            if (io_err) {
                break;
            }
        } else {
            /* Unknown opcode: close cleanly */
            ws_send_control(nb->fd, 0x8, NULL, 0);
            break;
        }
    }

    dsp_session_close(&sess);
}

static int is_http_prefix(const uint8_t *buf, size_t len) {
    static const char *methods[] = { "GET ", "POST ", "PUT ", "OPTIONS ", "HEAD " };
    for (size_t i = 0; i < sizeof(methods) / sizeof(methods[0]); i++) {
        size_t mlen = strlen(methods[i]);
        size_t cmp = len < mlen ? len : mlen;
        if (memcmp(buf, methods[i], cmp) == 0) {
            return 1;
        }
    }
    return 0;
}

static int is_http_method(const uint8_t *buf, size_t len) {
    static const char *methods[] = { "GET ", "POST ", "PUT ", "OPTIONS ", "HEAD " };
    for (size_t i = 0; i < sizeof(methods) / sizeof(methods[0]); i++) {
        size_t mlen = strlen(methods[i]);
        if (len >= mlen && memcmp(buf, methods[i], mlen) == 0) {
            return 1;
        }
    }
    return 0;
}

static void send_http_response(int fd, const char *status, const char *ctype, const char *body) {
    char resp[512];
    size_t blen = body ? strlen(body) : 0;
    int n = snprintf(resp, sizeof(resp),
        "HTTP/1.1 %s\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %zu\r\n"
        "Access-Control-Allow-Origin: *\r\n"
        "Access-Control-Allow-Methods: GET, POST, PUT, OPTIONS\r\n"
        "Access-Control-Allow-Headers: Content-Type\r\n"
        "Connection: close\r\n"
        "\r\n",
        status, ctype, blen);
    if (n > 0) {
        sock_write_all(fd, resp, (size_t)n);
        if (blen > 0) {
            sock_write_all(fd, body, blen);
        }
    }
}

static void handle_client(int cfd, const char *output_path, int default_vol,
                          sample_fmt_t default_fmt, uint32_t default_rate, uint16_t default_ch) {
    int one = 1;
    setsockopt(cfd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));

    uint8_t hdr_buf[TALKBACK_HDR_MAX + 1];
    size_t got = 0;

    net_buf_t init_nb = { cfd, NULL, 0, 0 };
    ssize_t r = nb_read(&init_nb, hdr_buf, 4096, 3000);
    if (r <= 0) {
        return;
    }
    got = (size_t)r;

    /* If initial packet was tiny and could be an HTTP method prefix, read a bit more */
    while (got < 8 && is_http_prefix(hdr_buf, got) && !is_http_method(hdr_buf, got)) {
        r = nb_read(&init_nb, hdr_buf + got, 4096 - got, 1000);
        if (r <= 0) break;
        got += (size_t)r;
    }

    /* Raw TCP mode (ffmpeg / go2rtc backchannel / nc) */
    if (!is_http_method(hdr_buf, got)) {
        net_buf_t nb = { cfd, hdr_buf, got, 0 };
        byte_source_t bs = { &nb, 0, -1, 0, 0, TALKBACK_TCP_TIMEOUT_MS };
        dsp_session_t sess;
        dsp_session_init(&sess, output_path);
        stream_from_source(&bs, &sess, default_vol, default_fmt, default_rate, default_ch);
        return;
    }

    /* HTTP / WebSocket mode: accumulate headers up to \r\n\r\n */
    hdr_buf[got] = '\0';
    char *hdr_end = strstr((char *)hdr_buf, "\r\n\r\n");
    while (!hdr_end && got < TALKBACK_HDR_MAX) {
        r = nb_read(&init_nb, hdr_buf + got, TALKBACK_HDR_MAX - got, 3000);
        if (r <= 0) break;
        got += (size_t)r;
        hdr_buf[got] = '\0';
        hdr_end = strstr((char *)hdr_buf, "\r\n\r\n");
    }
    if (!hdr_end) {
        send_http_response(cfd, "400 Bad Request", "application/json",
                           "{\"status\":\"error\",\"message\":\"incomplete headers\"}\n");
        return;
    }

    size_t hdr_len = (size_t)(hdr_end - (char *)hdr_buf) + 4;
    const uint8_t *body_init = hdr_buf + hdr_len;
    size_t body_init_len = got - hdr_len;

    /* Parse request line: METHOD TARGET HTTP/1.x */
    char *line_end = strstr((char *)hdr_buf, "\r\n");
    if (!line_end) {
        send_http_response(cfd, "400 Bad Request", "application/json",
                           "{\"status\":\"error\",\"message\":\"malformed request\"}\n");
        return;
    }
    *line_end = '\0';

    char method[16] = { 0 };
    char target[512] = { 0 };
    if (sscanf((char *)hdr_buf, "%15s %511s", method, target) != 2) {
        send_http_response(cfd, "400 Bad Request", "application/json",
                           "{\"status\":\"error\",\"message\":\"invalid request line\"}\n");
        return;
    }

    char *qmark = strchr(target, '?');
    const char *query = "";
    if (qmark) {
        *qmark = '\0';
        query = qmark + 1;
    }

    stream_params_t params;
    params.vol = default_vol;
    params.rate = default_rate;
    params.channels = default_ch;
    params.fmt = default_fmt;
    parse_query_params(query, &params);

    /* Parse HTTP headers */
    int is_ws = 0;
    int is_chunked = 0;
    int expect_continue = 0;
    int64_t content_len = -1;
    char ws_key[128] = { 0 };

    char *hcur = line_end + 2;
    while (hcur < hdr_end) {
        char *hnext = strstr(hcur, "\r\n");
        if (!hnext || hnext == hcur) break;
        *hnext = '\0';

        char *colon = strchr(hcur, ':');
        if (colon) {
            *colon = '\0';
            char *val = colon + 1;
            while (*val == ' ' || *val == '\t') val++;
            /* Trim trailing spaces */
            size_t vl = strlen(val);
            while (vl > 0 && (val[vl - 1] == ' ' || val[vl - 1] == '\t')) {
                val[--vl] = '\0';
            }

            if (strcasecmp(hcur, "Upgrade") == 0) {
                if (strcasecmp(val, "websocket") == 0) is_ws = 1;
            } else if (strcasecmp(hcur, "Sec-WebSocket-Key") == 0) {
                snprintf(ws_key, sizeof(ws_key), "%s", val);
            } else if (strcasecmp(hcur, "Transfer-Encoding") == 0) {
                if (strcasestr(val, "chunked") != NULL) is_chunked = 1;
            } else if (strcasecmp(hcur, "Content-Length") == 0) {
                content_len = strtoll(val, NULL, 10);
                if (content_len < 0) content_len = -1;
            } else if (strcasecmp(hcur, "Expect") == 0) {
                if (strcasestr(val, "100-continue") != NULL) expect_continue = 1;
            }
        }
        hcur = hnext + 2;
    }

    if (strcmp(method, "OPTIONS") == 0) {
        send_http_response(cfd, "204 No Content", "text/plain", "");
        return;
    }

    if (strcmp(method, "GET") == 0 && is_ws && ws_key[0] != '\0') {
        char concat[256];
        int clen = snprintf(concat, sizeof(concat), "%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11", ws_key);
        if (clen <= 0 || (size_t)clen >= sizeof(concat)) {
            send_http_response(cfd, "400 Bad Request", "text/plain", "invalid key\n");
            return;
        }
        uint8_t digest[20];
        char accept_key[32];
        sha1_hash((const uint8_t *)concat, (size_t)clen, digest);
        base64_encode(digest, sizeof(digest), accept_key);

        char ws_resp[256];
        int rn = snprintf(ws_resp, sizeof(ws_resp),
            "HTTP/1.1 101 Switching Protocols\r\n"
            "Upgrade: websocket\r\n"
            "Connection: Upgrade\r\n"
            "Sec-WebSocket-Accept: %s\r\n"
            "\r\n",
            accept_key);
        if (rn > 0 && sock_write_all(cfd, ws_resp, (size_t)rn) == 0) {
            net_buf_t nb = { cfd, body_init, body_init_len, 0 };
            handle_websocket(&nb, output_path, params);
        }
        return;
    }

    if (strcmp(method, "GET") == 0 || strcmp(method, "HEAD") == 0) {
        if (strcmp(target, "/") == 0 || strcmp(target, "/health") == 0) {
            send_http_response(cfd, "200 OK", "application/json",
                "{\"status\":\"ok\",\"service\":\"yacam-talkback\",\"rate\":16000,\"channels\":1,\"format\":\"s16le\"}\n");
        } else {
            send_http_response(cfd, "404 Not Found", "application/json",
                "{\"status\":\"error\",\"message\":\"not found\"}\n");
        }
        return;
    }

    if (strcmp(method, "POST") == 0 || strcmp(method, "PUT") == 0) {
        if (expect_continue) {
            const char *cont = "HTTP/1.1 100 Continue\r\n\r\n";
            sock_write_all(cfd, cont, strlen(cont));
        }
        net_buf_t nb = { cfd, body_init, body_init_len, 0 };
        byte_source_t bs = { &nb, is_chunked, is_chunked ? -1 : content_len, 0, 0, TALKBACK_TCP_TIMEOUT_MS };
        dsp_session_t sess;
        dsp_session_init(&sess, output_path);
        int rc = stream_from_source(&bs, &sess, params.vol, params.fmt, params.rate, params.channels);
        if (rc == 0) {
            send_http_response(cfd, "200 OK", "application/json", "{\"status\":\"ok\"}\n");
        } else {
            send_http_response(cfd, "500 Internal Server Error", "application/json",
                               "{\"status\":\"error\",\"message\":\"playback failed\"}\n");
        }
        return;
    }

    send_http_response(cfd, "405 Method Not Allowed", "application/json",
                       "{\"status\":\"error\",\"message\":\"method not allowed\"}\n");
}

static int run_talkback_server(int port, const char *output_path, int default_vol,
                               sample_fmt_t default_fmt, uint32_t default_rate, uint16_t default_ch) {
    if (port < 1 || port > 65535) {
        fprintf(stderr, "audioplay: invalid server port %d\n", port);
        return 1;
    }

    int sfd = socket(AF_INET, SOCK_STREAM, 0);
    if (sfd < 0) {
        fprintf(stderr, "audioplay: socket failed: %s\n", strerror(errno));
        return 1;
    }

    int opt = 1;
    setsockopt(sfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((uint16_t)port);

    if (bind(sfd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        fprintf(stderr, "audioplay: bind port %d failed: %s\n", port, strerror(errno));
        close(sfd);
        return 1;
    }

    if (listen(sfd, 4) < 0) {
        fprintf(stderr, "audioplay: listen failed: %s\n", strerror(errno));
        close(sfd);
        return 1;
    }

    fprintf(stderr, "audioplay: talkback server listening on port %d (TCP / HTTP / WebSocket)\n", port);

    while (!g_stop) {
        struct pollfd pfd;
        pfd.fd = sfd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int pr = poll(&pfd, 1, 500);
        if (pr <= 0) {
            if (pr < 0 && errno != EINTR) {
                break;
            }
            continue;
        }
        int cfd = accept(sfd, NULL, NULL);
        if (cfd < 0) {
            if (errno == EINTR) continue;
            continue;
        }
        handle_client(cfd, output_path, default_vol, default_fmt, default_rate, default_ch);
        close(cfd);
    }

    close(sfd);
    return 0;
}

static void print_usage(void) {
    fprintf(stderr,
        "Usage: audioplay [options] <file.wav | ->\n"
        "       audioplay [options] --raw [-r rate] [-c ch] [-f fmt] <file.pcm | ->\n"
        "       audioplay [options] --chime <boot|wifi|ap|ok|ding|alert|beep>\n"
        "       audioplay [options] --tone <freq_hz> <duration_ms>\n"
        "       audioplay [options] --server <port>\n"
        "       audioplay --stop\n"
        "\n"
        "Options:\n"
        "  -v, --volume <0-100>  Playback volume (default: SPEAKER_VOLUME in /etc/yacam.conf)\n"
        "  -i, --interrupt       Stop any currently playing sound before playing\n"
        "  -r, --rate <Hz>       Input sample rate for --raw/--server (default: 16000)\n"
        "  -c, --channels <1-8>  Input channels for --raw/--server (default: 1)\n"
        "  -f, --format <fmt>    Input format: s16le, u8, s24le, s32le, f32le, ulaw, alaw\n"
        "  -s, --server <port>   Run live talkback daemon (Raw TCP, HTTP POST, WebSocket)\n"
        "  -o, --output <path>   Write 16kHz s16le mono output to file or '-' instead of /dev/dsp\n"
        "  --stop                Stop any active audioplay instance and exit\n"
        "  -h, --help            Show this help\n");
}

int main(int argc, char **argv) {
    int volume = -1;
    int interrupt = 0;
    int raw_mode = 0;
    int stop_only = 0;
    int server_port = 0;
    uint32_t raw_rate = OUT_RATE;
    uint16_t raw_ch = 1;
    sample_fmt_t raw_fmt = FMT_S16LE;
    const char *chime_name = NULL;
    int tone_mode = 0;
    double tone_freq = 880.0;
    int tone_ms = 200;
    const char *output_path = NULL;
    const char *input_path = NULL;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            print_usage();
            return 0;
        } else if (strcmp(argv[i], "--stop") == 0) {
            stop_only = 1;
        } else if (strcmp(argv[i], "-i") == 0 || strcmp(argv[i], "--interrupt") == 0) {
            interrupt = 1;
        } else if (strcmp(argv[i], "--raw") == 0) {
            raw_mode = 1;
        } else if ((strcmp(argv[i], "-s") == 0 || strcmp(argv[i], "--server") == 0) && i + 1 < argc) {
            server_port = atoi(argv[++i]);
        } else if ((strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--volume") == 0) && i + 1 < argc) {
            volume = atoi(argv[++i]);
            if (volume < 0) volume = 0;
            if (volume > 100) volume = 100;
        } else if ((strcmp(argv[i], "-r") == 0 || strcmp(argv[i], "--rate") == 0) && i + 1 < argc) {
            raw_rate = (uint32_t)strtoul(argv[++i], NULL, 10);
        } else if ((strcmp(argv[i], "-c") == 0 || strcmp(argv[i], "--channels") == 0) && i + 1 < argc) {
            raw_ch = (uint16_t)strtoul(argv[++i], NULL, 10);
        } else if ((strcmp(argv[i], "-f") == 0 || strcmp(argv[i], "--format") == 0) && i + 1 < argc) {
            if (parse_fmt_arg(argv[++i], &raw_fmt) != 0) {
                fprintf(stderr, "audioplay: invalid format '%s'\n", argv[i]);
                return 1;
            }
        } else if (strcmp(argv[i], "--chime") == 0 && i + 1 < argc) {
            chime_name = argv[++i];
        } else if (strcmp(argv[i], "--tone") == 0 && i + 2 < argc) {
            tone_mode = 1;
            tone_freq = atof(argv[++i]);
            tone_ms = atoi(argv[++i]);
            if (tone_freq < 100.0 || tone_freq > 7500.0 || tone_ms < 20 || tone_ms > 10000) {
                fprintf(stderr, "audioplay: tone out of range (100..7500 Hz, 20..10000 ms)\n");
                return 1;
            }
        } else if ((strcmp(argv[i], "-o") == 0 || strcmp(argv[i], "--output") == 0) && i + 1 < argc) {
            output_path = argv[++i];
        } else if (argv[i][0] == '-' && argv[i][1] != '\0') {
            fprintf(stderr, "audioplay: unknown option '%s'\n", argv[i]);
            print_usage();
            return 1;
        } else {
            input_path = argv[i];
        }
    }

    if (stop_only) {
        stop_running_instance();
        unlink(ACTIVE_FLAG_PATH);
        return 0;
    }

    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);
    signal(SIGPIPE, SIG_IGN);

    if (server_port > 0) {
        return run_talkback_server(server_port, output_path, volume, raw_fmt, raw_rate, raw_ch);
    }

    if (!chime_name && !tone_mode && !input_path) {
        print_usage();
        return 1;
    }

    if (volume < 0) {
        volume = read_default_volume(DEFAULT_CONF_PATH);
    }

    /* Muted: exit cleanly without powering on speaker amp */
    if (volume == 0 && !output_path) {
        return 0;
    }

    int lock_fd = -1;
    if (!output_path) {
        if (interrupt) {
            stop_running_instance();
        }
        lock_fd = acquire_lock();
        write_pid_file();
        /* Signal videocapture to mute mic (half-duplex) before speaker amp wakes up */
        int afd = open(ACTIVE_FLAG_PATH, O_CREAT | O_WRONLY | O_TRUNC, 0644);
        if (afd >= 0) {
            close(afd);
            usleep(45000); /* 45 ms allows one 40 ms AI frame to ramp mic smoothly to 0 */
        }
    }

    audio_sink_t sink;
    int rc = sink_open(&sink, output_path, volume, 0);
    if (rc == 0) {
        if (chime_name) {
            rc = play_chime(&sink, chime_name);
        } else if (tone_mode) {
            note_t n = { tone_freq, tone_ms, 0.0, 0.85 };
            rc = play_notes(&sink, &n, 1);
        } else {
            FILE *fp = (strcmp(input_path, "-") == 0) ? stdin : fopen(input_path, "rb");
            if (!fp) {
                fprintf(stderr, "audioplay: failed to open '%s': %s\n",
                        input_path, strerror(errno));
                rc = -1;
            } else {
                if (raw_mode) {
                    rc = stream_pcm(fp, &sink, raw_fmt, raw_rate, raw_ch, UINT64_MAX);
                } else {
                    rc = play_wav_stream(fp, &sink);
                }
                if (fp != stdin) {
                    fclose(fp);
                }
            }
        }
        sink_close(&sink);
    }

    if (!output_path) {
        if (!g_stop) {
            usleep(120000); /* let speaker amp/room tail decay before unmuting mic */
        }
        unlink(ACTIVE_FLAG_PATH);
        remove_pid_file();
        if (lock_fd >= 0) {
            flock(lock_fd, LOCK_UN);
            close(lock_fd);
        }
    }

    return rc == 0 ? 0 : 1;
}
