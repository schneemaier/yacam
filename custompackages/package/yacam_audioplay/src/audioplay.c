/*
 * audioplay - Lightweight speaker playback utility for YaCAM (Ingenic T20)
 *
 * Plays WAV files, raw PCM streams (file or stdin), and synthesized chimes/tones
 * through Ingenic OSS /dev/dsp locked at 16000 Hz mono 16-bit LE so concurrent
 * videocapture (IMP_AI) microphone capture is never disturbed.
 */

#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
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

static int sink_open(audio_sink_t *s, const char *output_path, int volume) {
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
        s->fd = open(output_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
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

static void print_usage(void) {
    fprintf(stderr,
        "Usage: audioplay [options] <file.wav | ->\n"
        "       audioplay [options] --raw [-r rate] [-c ch] [-f fmt] <file.pcm | ->\n"
        "       audioplay [options] --chime <boot|wifi|ap|ok|ding|alert|beep>\n"
        "       audioplay [options] --tone <freq_hz> <duration_ms>\n"
        "       audioplay --stop\n"
        "\n"
        "Options:\n"
        "  -v, --volume <0-100>  Playback volume (default: SPEAKER_VOLUME in /etc/yacam.conf)\n"
        "  -i, --interrupt       Stop any currently playing sound before playing\n"
        "  -r, --rate <Hz>       Input sample rate for --raw (default: 16000)\n"
        "  -c, --channels <1-8>  Input channels for --raw (default: 1)\n"
        "  -f, --format <fmt>    Input format for --raw: s16le, u8, s24le, s32le, f32le, ulaw, alaw\n"
        "  -o, --output <path>   Write 16kHz s16le mono output to file or '-' instead of /dev/dsp\n"
        "  --stop                Stop any active audioplay instance and exit\n"
        "  -h, --help            Show this help\n");
}

int main(int argc, char **argv) {
    int volume = -1;
    int interrupt = 0;
    int raw_mode = 0;
    int stop_only = 0;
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

    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);
    signal(SIGPIPE, SIG_IGN);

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
    int rc = sink_open(&sink, output_path, volume);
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
