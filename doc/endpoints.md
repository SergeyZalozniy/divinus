# API Endpoints Reference

This document describes the REST API endpoints available in Divinus' web server.

## General Response Format

All APIs return responses in JSON format with appropriate HTTP status codes.

## Authentication

If authentication is enabled, all requests must include a basic authentication header:

```
Authorization: Basic [ENCODED_CREDENTIALS]
```

where \[ENCODED_CREDENTIALS\] is a string representing a Base64-encoded string formatted this way: `username:password`. For example, if your username was "admin", and your password "secret", the header's value would be encoded from "admin:secret" to "YWRtaW46c2VjcmV0".

## Endpoints

### System Management

#### `/api/cmd`

Calls various integrated commands.

| Method | Parameters | Description                     |
|--------|------------|---------------------------------|
| GET    | `save`     | Saves the current configuration |
| GET    | `restart`  | Restarts the streaming service  |

**Response**
```json
{
  "code": 0  // 0 = success, !0 = error code
}
```

#### `/api/isp`

Configures ISP (image signal processor) parameters.

| Method | Parameters   | Description                |
|--------|--------------|----------------------------|
| GET    | `mirror`     | Enable/disable mirroring   |
| GET    | `flip`       | Enable/disable flipping    |
| GET    | `antiflicker`| Antiflicker in Hz (-1=off) |

**Response**
```json
{
  "mirror": false,
  "flip": false,
  "antiflicker": 60
}
```

#### `/api/status`

Gets live system status information.

| Method | Parameters | Description                |
|--------|------------|----------------------------|
| GET    | none       | Returns system information |

**Response**
```json
{
  "chip": "GK7205V300",
  "loadavg": [0.05, 0.07, 0.06],
  "memory": "62/121MB",
  "sensor": "imx335",
  "uptime": "7 days, 14:08:57"
}
```

#### `/api/time`

Configures or reads the real-time clock.

| Method | Parameters | Description                                |
|--------|------------|--------------------------------------------|
| GET    | `fmt`      | Time display format (used by dynamic OSDs) |
| GET    | `ts`       | Unix timestamp to set (assuming local TZ)  |

**Response**
```json
{
  "fmt": "%Y-%m-%d %H:%M:%S",
  "ts": 1716633815
}
```

### Network

#### `/api/network`

Reads or sets the IPv4 configuration of the primary interface (`eth0`). Behind the same
authentication as every other endpoint. Plain Linux, no HAL involved, and not part of
`divinus.yaml` (no `/api/cmd?save` needed).

On OpenIPC, `S40network` brings `eth0` up at boot with `ifup eth0`, from the stanza in
`/etc/network/interfaces.d/eth0` (the file OpenIPC's `setnetwork` writes). That file is what
a change persists to: the `iface` line and the `address`/`netmask`/`gateway` lines are
rewritten in `setnetwork`'s layout, every other line (`hwaddress`, `pre-up` nameserver, ...)
is kept as it was, and the file is replaced atomically (temporary file, `fsync`, `rename`).
Writing the same configuration again leaves the file untouched. For a static address the
U-Boot environment (`ipaddr`, `netmask`, `gatewayip`) is mirrored as well, after the live
change; only the bootloader reads it.

| Method | Parameters | Description |
|--------|------------|-------------|
| GET    | (none)     | Live address of `eth0`, plus what is persisted |
| GET    | `mode`     | `static` or `dhcp`; required to change anything |
| GET    | `ip`       | Static address (dotted quad), not the network or broadcast address of its subnet |
| GET    | `mask`     | Netmask (dotted quad, contiguous, /8 to /30) |
| GET    | `gateway`  | Optional default gateway, inside the subnet; omitted or empty = no default route |
| GET    | `apply`    | `false` (or `0`, `no`) = persist only, the change takes effect at the next boot |

**Response (read)**
```json
{
  "interface": "eth0",
  "mode": "static",          // "dhcp" while udhcpc runs on eth0
  "ip": "192.168.5.11",      // live values, null when eth0 has no IPv4 address
  "mask": "255.255.255.0",
  "gateway": "192.168.5.1",  // live default route via eth0, or null
  "mac": "00:12:33:ac:82:b1",
  "link_local": false,       // live address in 169.254.0.0/16
  "persisted": {"mode": "static", "ip": "192.168.5.11", "mask": "255.255.255.0", "gateway": "192.168.5.1"},
  "pending": null            // the persisted configuration when it differs from the live one
}
```

**Response (change)**
```json
{"ok": true, "applied_in_s": 1.5, "new_ip": "192.168.5.12", "persisted": {...}}
```

`applied_in_s` is `null` with `apply=false`, `new_ip` is `null` for `dhcp`. Invalid input
returns `400` with `{"ok":false,"error":"..."}` (for example `gateway is outside the subnet`),
a failed write `500`. Nothing is applied unless the file was written first.

> **Warning:** the response is sent before the address changes. The live change runs in a
> detached shell 1.5 s later (flush the IPv4 addresses of `eth0`, add the new one, replace
> the default route, unsolicited ARP); every step is logged to syslog with the tag `divinus`.
> The client must then re-discover the camera at the new address: the old one stops
> answering, and existing RTSP and HTTP connections to it are lost. `mode=dhcp` with `apply`
> runs `ifdown`/`ifup eth0`, which is what the camera does at boot: without a DHCP server
> on the link, `eth0` may end up with no IPv4 address (or only what the rootfs falls back to).

### Video Configuration

#### `/api/jpeg`

Configures JPEG capture parameters.

| Method | Parameters | Description             |
|--------|------------|-------------------------|
| GET    | `width`    | Image width (px)        |
| GET    | `height`   | Image height (px)       |
| GET    | `qfactor`  | Quality factor (1-100%) |

**Response**
```json
{
  "enable": true,
  "width": 1920,
  "height": 1080,
  "qfactor": 80
}
```

#### `/api/mjpeg`

Configures the MJPEG stream.

| Method | Parameters | Description                     |
|--------|------------|---------------------------------|
| GET    | `enable`   | Enable/disable MJPEG stream     |
| GET    | `width`    | Video width (px)                |
| GET    | `height`   | Video height (px)               |
| GET    | `fps`      | Frames per second               |
| GET    | `mode`     | Compression mode (CBR, VBR, QP) |

**Response**
```json
{
  "enable": true,
  "width": 640,
  "height": 480,
  "fps": 15,
  "mode": "CBR",
  "bitrate": 1000000
}
```

#### `/api/mp4`

Configures the H.26x MP4 stream.

| Method | Parameters | Description                                |
|--------|------------|--------------------------------------------|
| GET    | `enable`   | Enable/disable MP4 stream                  |
| GET    | `width`    | Video width (px)                           |
| GET    | `height`   | Video height (px)                          |
| GET    | `fps`      | Frames per second                          |
| GET    | `gop`      | Group of pictures length in frames         |
| GET    | `bitrate`  | Bits per second                            |
| GET    | `h265`     | Use H.265 instead of H.264                 |
| GET    | `mode`     | Compression mode (CBR, VBR, QP, ABR, AVBR) |
| GET    | `profile`  | Profile (BP/BASELINE, MP/MAIN, HP/HIGH)    |
| GET    | `intra_refresh` | Enable/disable intra refresh (GDR)    |
| GET    | `intra_refresh_mode` | Refresh sweep (row, column)      |
| GET    | `intra_refresh_num` | Rows or columns refreshed per frame |
| GET    | `intra_refresh_qp` | QP of requested I-frames (0-51)    |
| GET    | `ip_qp_delta` | I/P QP delta (-10 to 30, auto)          |
| GET    | `roi_enable` | Enable/disable the encoder ROI           |
| GET    | `roi_x`, `roi_y` | ROI origin, % of the encoded picture (0-99) |
| GET    | `roi_w`, `roi_h` | ROI size, % of the encoded picture (1-100) |
| GET    | `roi_qp_delta` | QP delta inside the ROI (-10 to 10)    |

**Response**
```json
{
  "enable": true,
  "width": 1280,
  "height": 720,
  "fps": 30,
  "gop": 30,
  "h265": false,
  "mode": "VBR",
  "profile": "MP",
  "bitrate": 2000000,
  "intra_refresh": false,
  "intra_refresh_mode": "row",
  "intra_refresh_num": 1,
  "intra_refresh_qp": 0,
  "ip_qp_delta": "auto",
  "intra_refresh_active": false,
  "intra_refresh_num_effective": 0,
  "crop": null,
  "roi": {"enable": false, "x": 25, "y": 25, "w": 50, "h": 50, "qp_delta": -4},
  "roi_px": null
}
```

The `intra_refresh*` fields above `ip_qp_delta` echo the configuration; the last two report the running encoder
(HiSilicon/Goke v4 only, `false`/`0` elsewhere or while the stream is off): `intra_refresh_active` says whether the
SDK accepted intra refresh on the live channel, `intra_refresh_num_effective` the rows (or columns) it refreshes per
frame.

**GOP vs. refresh sweep.** One refresh sweep must fit into one GOP: `gop * intra_refresh_num >= lines`, where
`lines = ceil(height / 32)` for H.265 (CTU rows; `width` for the column mode) and `ceil(height / 16)` for H.264
(macroblock rows). Otherwise the SDK rejects the setting and the encoder silently falls back to plain IDR GOPs. So
when the GOP is shorter than the sweep, divinus raises the per-frame count for that channel to
`ceil(lines / gop)` and logs a warning with the requested and the used value; the stored `intra_refresh_num` is
not changed. Example: 1280x960 H.265 = 30 rows, `gop=23` runs with 2 rows per frame (`intra_refresh_num_effective: 2`).

**Output aspect vs. capture aspect.** When `width`/`height` differ from the capture aspect by more than 1 %, the
stream is a centred crop of the capture with square pixels, not a squeezed full frame (HiSilicon/Goke v4 only;
JPEG/MJPEG are not cropped). A 16:9 stream from a 4:3 sensor loses the top and bottom, a narrower one the sides.
`crop` reports the used window in capture pixels, e.g. `{"w":1296,"h":728,"x":0,"y":122}` for 1280x720 from a
1296x972 capture, or `null` for a plain scale (e.g. 1280x960, 960x720, 640x480). The main stream is cropped by the
encoder (VENC channel crop); the sub stream's VPSS channel scales to the capture-aspect box around its size
(640x480 for 640x360) and crops that, so each stream has its own aspect.

**Encoder ROI.** One region of interest per H.264/H.265 stream (HiSilicon/Goke v4 only, `HI_MPI_VENC_SetRoiAttr`
index 0, relative QP): inside the rectangle the encoder uses the rate control's QP plus `roi_qp_delta`, so a
negative delta gives the region more of the same bitrate and the rest of the picture less. The rectangle is given
in percent of the encoded picture (after the crop above), so it survives size changes; it is snapped outwards to
the 16-pixel grid and clamped to the picture. `roi` echoes the configuration, `roi_px` reports the rectangle the
SDK accepted on the live channel in encoded pixels (`{"x":320,"y":176,"w":640,"h":368}` for the default centred
50 % x 50 % at 1280x720), or `null` when the ROI is off, refused (the log says why) or unsupported. A disabled ROI
is written as disabled on every channel (re)creation.

#### `/api/sub`

Configures the H.26x sub stream (RTSP only), same parameters and response as `/api/mp4`. Enabling it at runtime works, but its video buffer pool is only sized at startup, so save and restart after changing its size.

### Audio Configuration

#### `/api/audio`

Configures the audio parameters. Microphone keys restart the capture (and close the speaker output so it follows the
new rate); the speaker keys apply at once. Persist with `/api/cmd?save`.

| Method | Parameters       | Description                                                 |
|--------|------------------|-------------------------------------------------------------|
| GET    | `enable`         | Enable/disable audio (microphone)                           |
| GET    | `bitrate`        | Bits per second                                             |
| GET    | `gain`           | Audio gain (dB amplification)                               |
| GET    | `srate`          | Sample rate in Hz                                           |
| GET    | `out_enable`     | Speaker on/off (`audio.speaker_enable`), alias `outputEnabled` |
| GET    | `out_volume`     | Speaker volume 0-100 (50 = 0 dB), alias `outputVolume`      |
| GET    | `talk_mutes_mic` | Silence the microphone while talking                        |

**Response**
```json
{
  "enable": true,
  "bitrate": 32,
  "gain": 0,
  "srate": 8000,
  "out_enable": true,
  "out_volume": 50,
  "talk_mutes_mic": false,
  "speaker": {
    "supported": true, "enabled": true, "active": false, "output_open": false, "amp_on": false,
    "pins": [64,66], "hold_ms": 2000, "sessions": 3, "preempted": 1, "idle_ends": 2, "errors": 0,
    "samples_played": 48000, "samples_dropped": 0
  }
}
```

`speaker.supported`: the platform has an audio output; `enabled`: supported and switched on; `active`: a talker is
connected; `output_open` / `amp_on`: the output device and the amplifier pins are held (during a talk and
`speaker_hold_ms` after it).

#### `/api/talk`

Plays the request body on the speaker (two-way audio / talkback). `POST` only, same Basic auth as the rest of the
API; one talker at a time, **a new talker preempts the current one** (its connection is closed).

| Request | Description |
|---------|-------------|
| Body | Raw mono 8 kHz audio: G.711 A-law (default), G.711 mu-law, or s16le PCM. No container, no RTP. |
| Codec | `?codec=alaw\|ulaw\|pcm` (also `pcma`, `pcmu`, `s16le`), or `Content-Type: audio/pcma` / `audio/pcmu` / `audio/pcm` (also `audio/x-alaw-basic`, `audio/basic`). Anything else: 415. |
| Length | No `Content-Length` (or 0, or chunked): an open-ended live stream, as Hikvision's `audioData`. With a `Content-Length`: a clip, played in full and the connection closed at its end. |
| `?live=false` | Play an open-ended body in full at the speaker's pace instead of dropping late audio. |

The `200 OK` (headers only, `Connection: close`) is sent as soon as the headers are in; the server answers
`100 Continue` first when the client sent `Expect: 100-continue`. The session ends when the client closes, after
the `Content-Length`, after **1.5 s without data**, or when preempted. Live streams keep at most ~200 ms queued: what
the speaker cannot take in time is dropped, oldest first (so send in real time, e.g. 20-40 ms packets). A clip is
read only as fast as it plays (TCP backpressure).

Errors: 405 (not POST), 501 (no audio output on this platform), 409 (speaker disabled), 415 (codec).

```sh
# 2 s of tone as a clip (sox: -r 8000 -c 1 -e a-law -t raw)
curl -u root:pass -H 'Content-Type: audio/pcma' --data-binary @tone.alaw http://cam/api/talk
```

With `system.web_majestic_compat`, `POST /play_audio` takes raw s16le mono at `audio.srate` (as majestic) and
`/api/v1/set?audio.outputVolume=0..100` / `audio.outputEnabled=true|false` switch the speaker.

### Night Mode

#### `/api/night`

Configures the night mode parameters.

| Method | Parameters     | Description               |
|--------|----------------|---------------------------|
| GET    | `enable`       | Enable/disable night mode |
| GET    | `manual`       | Manual or automatic mode  |
| GET    | `grayscale`    | Switch to grayscale       |
| GET    | `ircut`        | Control IR-Cut filter     |
| GET    | `ircut_pin1`   | GPIO pin 1 for IR-Cut     |
| GET    | `ircut_pin2`   | GPIO pin 2 for IR-Cut     |
| GET    | `irled`        | Control IR LEDs (reads `false` without an `irled_pin`) |
| GET    | `irled_follow` | IR LEDs follow day/night (`false` = always off) |
| GET    | `irled_pin`    | GPIO pin for IR LEDs      |
| GET    | `irsense_pin`  | GPIO pin for IR sensor    |
| GET    | `irsense_invert` | Low sensor level = night |
| GET    | `night_delay_s`| Darkness hold before night|
| GET    | `day_delay_s`  | Daylight hold before day  |
| GET    | `day_min_lum`  | Min. picture luma for day |
| GET    | `day_max_gain` | Max. analog gain for day  |
| GET    | `adc_device`   | ADC device                |
| GET    | `adc_threshold`| Activation threshold      |

**Response**
```json
{
  "active": true,
  "manual": false,
  "grayscale": true,
  "ircut": true,
  "ircut_pin1": 17,
  "ircut_pin2": 18,
  "irled": true,
  "irled_follow": true,
  "irled_pin": 20,
  "irsense_pin": 21,
  "irsense_invert": false,
  "night_delay_s": 20,
  "day_delay_s": 60,
  "day_min_lum": 20,
  "day_max_gain": 0,
  "isp_lum": 54,
  "isp_again": 3313,
  "adc_device": "/dev/adc",
  "adc_threshold": 800
}
```

#### Majestic compatibility, for tools such as BlueOS Video Streams

With `system.web_majestic_compat: true` (off by default) the server also answers the day/night subset of the HTTP API of majestic, OpenIPC's stock streamer, so tools written for it detect the camera and switch day/night unchanged. These routes sit behind the same authentication as every other endpoint, all changes are RAM only (like `/api/night`), and `/api/night` keeps working alongside them.

| Request | Response (200) | Effect |
|---------|----------------|--------|
| `GET /api/v1/config.json` | JSON, see below | None |
| `GET /metrics/night` | Prometheus text, see below | None |
| `GET /night` | `1` (night) or `0` (day) | None |
| `GET /night/on` | `1` | Manual mode, then night: grayscale on, IR-cut filter out, IR LEDs on (if `backlight` is `auto`) |
| `GET /night/off` | `0` | Manual mode, then day: grayscale off, IR-cut filter in, IR LEDs off |
| `GET /night/toggle` | `1` or `0`, the new state | Manual mode, then the opposite of the current state |
| `GET /api/v1/set?nightMode.lightMonitor=true` | `true` (or `false` when night mode is disabled in the config) | Automatic mode: the night thread restarts and the light sensor decides, like `/api/night?manual=false` |
| `GET /api/v1/set?nightMode.lightMonitor=false` | `false` | Manual mode, keeping the current picture |
| `GET /api/v1/set?nightMode.backlight=auto` | `auto` | IR LEDs follow day/night (on at night, off by day), like `/api/night?irled_follow=true`; turns them on at once if it is night |
| `GET /api/v1/set?nightMode.backlight=off` | `off` | IR LEDs stay off, also at night; turns them off at once |
| `GET /api/v1/set?nightMode.backlight=<other>` | 400 `nightMode.backlight must be auto or off` | None (majestic's `manual` is not supported); keys before it in the same query are applied |
| `GET /api/v1/set?<any other key>=...` | `OK` | Ignored |

Bodies are `text/plain` without a trailing newline, except `config.json`. `/night/on` and `/night/off` only pulse the IR-cut coil when the state actually changes. `lightMonitor` is reported as `true` only while night mode is enabled and not in manual mode. `backlight` mirrors `night_mode.ir_led_follow` (`auto` = follow, `off` = never); it is accepted even without an `ir_led_pin` (nothing to drive then). `light` is the current IR LED output, `false` without an `ir_led_pin`.

`/api/v1/config.json` (pins at `999`, i.e. unused, read `null`):
```json
{
  "nightMode": {
    "enabled": true,
    "lightMonitor": true,
    "colorToGray": true,
    "irCutPin1": 11,
    "irCutPin2": 10,
    "backlightPin": null,
    "backlight": "auto",
    "light": false,
    "lightSensorPin": 65,
    "lightSensorInvert": true,
    "autoNightDelay": 20,
    "autoDayDelay": 180,
    "pinSwitchDelayUs": 150,
    "night": false,
    "manual": false
  },
  "system": { "webPort": 80, "streamer": "divinus" }
}
```

`/metrics/night` (`# HELP`/`# TYPE` lines omitted here):
```
night_enabled 0
night_mode_source 1
ircut_enabled 1
light_enabled 0
grayscale_enabled 0
```
`night_enabled` is the current state (night when grayscale and filter out, whatever the IR LEDs do), `light_enabled` is the IR LED output (`0` without an `ir_led_pin`), `night_mode_source` is `0` in manual mode and `1` while the light sensor decides.

### On-Screen Display (OSD)

#### `/api/osd/{id}`

Configures text or image overlays by their ID (0-9 at the moment).

| Method | Parameters | Description                                        |
|--------|------------|----------------------------------------------------|
| GET    | `text`     | Text to display (special specifiers supported)     |
| GET    | `img`      | Local image path to display (`text` must be empty) |
| GET    | `font`     | Font name to be used                               |
| GET    | `size`     | Font size (decimal in pt)                          |
| GET    | `color`    | Font color (hex format, RGB555 format)             |
| GET    | `opal`     | Opacity level (0-255)                              |
| GET    | `pos`      | Position on main stream \[x,y\]                    |
| GET    | `posx`     | X coordinate (write-only)                          |
| GET    | `posy`     | Y coordinate (write-only)                          |
| GET    | `outl`     | Outline color (hex format, RGB555 format)          |
| GET    | `thick`    | Outline thickness (0 to disable)                   |
| POST   | `file`     | Bitmap or PNG image to upload (replaces text)      |

**Response**
```json
{
  "id": 0,
  "color": "#ffff",
  "opal": 255,
  "pos": [16, 64],
  "font": "UbuntuMono-Regular",
  "size": 15.0,
  "text": "Backyard (%T)",
  "outl": "#8000",
  "thick": 0.0
}
```

### Recordings

#### `/api/record`

Manages video recording operations.

| Method | Parameters         | Description                                        |
|--------|--------------------|----------------------------------------------------|
| GET    | `continuous`       | Adjusts the operation mode to be uninterruptible   |
| GET    | `path`             | Specifies the location of the resulting files      |
| GET    | `filename`         | Sets the base output name (extension needed)       |
| GET    | `segment_duration` | Sets the maximum segment duration (seconds)        |
| GET    | `segment_size`     | Sets the maximum segment size (bytes)              |
| GET    | `start`            | Starts a new recording session                     |
| GET    | `stop`             | Stops the current recording session                |

**Response**
```json
{
  "recording": true,
  "start_time": "2025-05-08T14:30:00Z",
  "continuous": true,
  "path": "/mnt/sdcard/recordings",
  "filename": "Entrance.mp4",
  "segment_duration": 0,
  "segment_size": 10485760
}
```


## Content Streaming

### `/image.jpg`

Captures an instant JPEG image.

| Method | Parameters    | Description          |
|--------|---------------|----------------------|
| GET    | `width`       | Snapshot width (px)  |
| GET    | `height`      | Snapshot height (px) |
| GET    | `qfactor`     | Quality factor       |
| GET    | `color2gray`  | Convert to grayscale |

**Response**: JPEG file

### `/mjpeg`

Continuous MJPEG stream.

**Response**: multipart/x-mixed-replace stream

### `/video.mp4`

Continuous MP4 video stream.

**Response**: Segmented MP4 video stream

### `/video.264` or `/video.265`

Raw H.264/H.265 stream.

**Response**: Binary data stream

### `/audio.mp3`

Continuous MP3 audio stream.

**Response**: MP3 audio stream

### `/audio.pcm`

Raw PCM audio stream.

**Response**: Uncompressed PCM audio stream

## Special Commands

### `/exit`

Gracefully stops the server.

| Method | Parameters | Description      |
|--------|------------|------------------|
| GET    | none       | Stops the server |

**Response**: Message "Closing..."

### `/`, `/index.htm` or `/index.html`

WebUI homepage.

**Response**: HTML SPA with embedded resources