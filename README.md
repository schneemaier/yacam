# YaCAM

YaCAM is a custom opensource firmware for Wyze cameras that use the Ingenic T20 chip. Currently it is tested with Wyze V2 and Wyze Pan cameras with 128MB memory. It may work on others, but it is untested. Use it at your own risk.
The firmeware is based mainly on [openmiko](https://github.com/openmiko/openmiko), but some ideas are from other places like DaFang Hacks / OpenFang / OpenIPC.

## Features

1. Can provide rtsp and mjpg streams
2. BusyBox http server for basic configuration
3. AP mode for initial configuration of the WIFI connection
4. Single config file
5. Uses the same install process as the stock firmware (demo.bin). The camera can be reflashed to stock as long the major partitions are not erase where the assigned mac address and the wyze secutiry kays are stored.
6. Provide OTA flash capabilities

## Differences from openmiko

The main difference that this project uses squashfs, overlayfs and jffs2. Things like micropython, lighthttpd etc are removed to save space and make it compatible with the original fimrware update metode. 

## For end users

This firmware is currenly tested on 10 Wyze V2 camerasrunning continously. It is still in development, daily use at your own risk!!!!

## Overview

TBD

## Installation and Usage

1. Put the demo.bin file on an SD card with FAT file system (Suggestion to use a partition <1GB)
2. Insert the SD card and power up the camera while holding the setup button (~30 seconds)
3. Flashing takes arouns 1-2 minutes
4. After 2 minutes search for the YACAM AP on your phone or tablet. The AP is YaCAM+MAC address of the WIFI chip. If nothing happens camera will autoreboot in ~5 minutes.
5. When WIFI is connected go to 192.168.4.1 with the browser on the phone. You can use any URL as it is internally resolved to 192.168.4.1 and should open the WIFI config page
6. Provide SSID and WPA password (None WPA PSK authetication is currently not supported, hidden SSID is uspported by the config but untested)
7. After save the camera will reboot and connect to the WIFI
8. Remove the SD Card before or during the reboot as otherwise it will be filled with log files.

## Usage

1. Connect to the camera at http://camera_IP:8080/?action=stream for the MJPEG stream
2. Connect to the camera at http://camera_IP:8080/?action=snapshot for a snapshot picture
3. Connect to the camera at rtsp://camera_IP:8554/main (main stream) or rtsp://camera_IP:8554/sub (sub stream) with VLC for the RTSP stream
Default username and password for the streams is yacam/yacam

### Audio Playback (Speaker) & Custom Scripts
- **Web UI**:
  - Open `http://camera_IP/cgi-bin/audio` to test built-in chimes, manage saved `WAV`/`MP3` clips in `/user/audio` (upload, play, delete), upload & play one-off clips, or play audio from a URL.
  - Open `http://camera_IP/cgi-bin/scripts` to upload, delete, and restart custom `.sh` scripts in `/user/scripts`.
- **Audio settings**: Configure `AUDIO_GAIN`, `SPEAKER_VOLUME` (`0` = muted, `1–100`), and `ENABLE_EVENT_SOUNDS` (`0`/`1`) under **Audio Settings** on the main setup page or in `/etc/yacam.conf`.
- **HTTP API** (uses Web UI Basic Auth when `HTTPPROT=1`):
  - Built-in chimes (`boot`, `wifi`, `ap`, `ok`, `ding`, `alert`, `beep`): `curl -u admin:admin "http://camera_IP/cgi-bin/audioplay?chime=ding&vol=80"`
  - Custom tone: `curl -u admin:admin "http://camera_IP/cgi-bin/audioplay?tone=880&ms=300&vol=70"`
  - Play from URL (e.g. Home Assistant TTS): `curl -u admin:admin "http://camera_IP/cgi-bin/audioplay?url=http://host/tts.mp3&vol=85"`
  - Play uploaded raw WAV/MP3 body: `curl -u admin:admin --data-binary @doorbell.wav "http://camera_IP/cgi-bin/audioplay?vol=80"`
  - Save WAV/MP3 to `/user/audio`: `curl -u admin:admin --data-binary @doorbell.mp3 "http://camera_IP/cgi-bin/audioplay?save=1&name=doorbell.mp3"`
  - Play saved file: `curl -u admin:admin "http://camera_IP/cgi-bin/audioplay?file=/user/audio/doorbell.mp3&vol=80"`
  - List / delete `/user/audio` files: `curl -u admin:admin "http://camera_IP/cgi-bin/audioplay?list=1"` / `?delete=doorbell.mp3`
  - Stop playback: `curl -u admin:admin "http://camera_IP/cgi-bin/audioplay?stop=1"`
- **CLI (SSH / custom scripts)**: `play_sound.sh chime ding 80`, `play_sound.sh file /user/audio/doorbell.mp3`, `play_sound.sh url http://host/tts.mp3`, or direct `audioplay --chime ding` / `audioplay --raw -r 16000 -c 1 -f s16le -`.

### Live Two-Way Audio / Talkback (Port 8081)
YaCAM includes a built-in multi-protocol talkback server (`audioplay --server 8081`, controlled by `ENABLE_TALKBACK=1` and `TALKBACK_PORT=8081` in `/etc/yacam.conf` or **Audio Settings**). It uses half-duplex echo suppression (automatically muting the camera microphone while the speaker is active and releasing the speaker immediately when speech stops):
- **go2rtc / Home Assistant / Frigate backchannel (Recommended for mobile & web)**:
  ```yaml
  streams:
    yacam:
      - rtsp://yacam:yacam@camera_IP:8554/main
      - exec:ffmpeg -hide_banner -loglevel error -i - -f s16le -ac 1 -ar 16000 tcp://camera_IP:8081#backchannel=1
  ```
- **Direct Raw TCP (`ffmpeg`)**: `ffmpeg -i input.mp3 -f s16le -ac 1 -ar 16000 tcp://camera_IP:8081` (auto-detects `RIFF/WAVE` headers or raw 16 kHz mono `s16le` PCM).
- **HTTP Streaming `POST` / `PUT`**: `curl -X POST --data-binary @clip.wav "http://camera_IP:8081/talkback?vol=80"` (supports `Transfer-Encoding: chunked`, `Content-Length`, and `?rate=&ch=&fmt=&vol=` query parameters; `GET /health` returns server status).
- **Web UI Push-to-Talk (RFC 6455 WebSocket)**: Open `http://camera_IP/cgi-bin/audio` and use **Hold to Talk** or **Start Talk** (streams 16 kHz mono PCM over `ws://camera_IP:8081/ws`). Note: browsers require HTTPS (or adding `http://camera_IP` to `chrome://flags/#unsafely-treat-insecure-origin-as-secure`) to grant microphone access.

## Settings

1. Connecting to the http (80) port of the camera to load the settings page
2. Edit the yacam.conf file via ssh (default user root password root) for more options which are currently not supported on the web interface
3. Change the default password via ssh. It will be saved and will survive firmware upgrades
4. Change username and password or disable authentication in the yacam.conf file for the streams

### Writing Config Files

TBD

### Resetting the configuration

#### Set to default values via ssh:
1. ssh into the camera
2. delete the /config/overlay/etc/yacam.conf config file
3. reboot

#### Add new yacam.conf file:
1. Copy the default yacam.conf file to and SD card
2. Insert the SD card to the camera and reboot it
3. After reboot, remove the SD card and reboot it again

#### Set the CLEAR_CONFIG_PARTITION to 1 in the yacam config file on the SD card. This will erase all files on the JFFS2 partition, including the root password if changed!:
1. Copy the default yacam.conf file to the SD card on your computer
2. Add CLEAR_CONFIG_PARTITION=1 to the end
3. Insert the SD card to the camera and reboot
4. After the camera is rebooted, remove the SD card edit the yacam.conf file to remove the CLEAR_CONFIG_PARTITION=1 command
5. Insert the SD card and reboot
6. Remove the SD card and reboot the camera one more time

## How to build

### One-command build (Docker)
Build firmware directly into the local `release/` directory (Buildroot downloads are cached in the `yacam_buildroot_dl` Docker volume):

- Wyze V2 (128MB): `make firmware-128`
- Wyze Pan V1 (128MB): `make firmware-pan`
- Xiaofang 1S (64MB): `make firmware-64`

### Interactive development container
1. Run `make shell` (or `docker compose up -d && docker compose exec builder bash`).
2. Inside the container, run `/src/buildscripts/build_buildroot.sh 128` (or pass `PAN` or `64`).
3. Firmware images (`demo.*.bin`, `demo_ota.*.tar`, `uImage.lzma`) will be written to `release/`.

### GitHub Actions
You can also build firmware in the cloud via **Actions → Build YaCAM Firmware (Docker) → Run workflow** and select target `128`, `PAN`, `64`, or `all`. Built firmware files are uploaded as workflow artifacts.

## Troubleshooting

TBD

## Issues and support

Please open github issues

## Contributing

Pull requests are welcome. For fixes of code and documentation, please go ahead and submit a pull request.
