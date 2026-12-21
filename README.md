# Waveshare 1.75" Round AMOLED — Muse Firmware

**Version 1.08** — the final release in this series, hardware-verified
on the author's device. It supersedes v1.0 (internal build v60).

Firmware for the **Waveshare ESP32-S3-Touch-AMOLED-1.75** (base TF-card
version, 16 MB flash, 8 MB PSRAM, 466×466 CO5300 AMOLED, QMI8658 IMU),
built on the Muse gadget SDK. It turns the round display into a voice
assistant terminal: realtime voice calls, push-to-talk voice notes,
"Hey Muse" wake word, local Chinese TTS replies, proactive push cards,
360° gravity-following rotation, a screen-off watch face, a settings UI,
and an optional Bambu Lab printer status page via Home Assistant.

> 基于 Muse gadget SDK 的微雪 ESP32-S3-Touch-AMOLED-1.75 圆屏固件
> （v1.08，本系列收官版，真机验证）：
> 实时语音通话、按键语音、唤醒词、本地中文 TTS、推送卡片、360°
> 重力旋转、息屏表盘、设置界面，以及经 Home Assistant 的拓竹打印机
> 状态页。

## Highlights (v1.08)

- **TE present scheduler + render-once rotation** — frames are paced
  by the panel TE signal in measured 1/2/3-period gears and never
  aborted mid-frame (no half-screen tearing); angle changes re-sample
  the cached frame instead of re-rendering the whole LVGL scene
  (motion: nearest-neighbour, settled: bilinear edge smoothing).
  Settings opens and scrolls at whatever angle the device is held —
  it does not spring upright. Boot/power/speaker icons stay fixed to
  their physical keys; Wi-Fi (left), Hey Muse mic (centre, when on)
  and battery (right) stay centred as a group.
- **Local TTS** — LingTTS offline Mandarin synthesis for voice-note
  replies; the worker task is prestarted at boot on an internal-RAM
  stack (see licensing note below). Long replies use a larger ring
  buffer and a raised worker priority with duty-cycle yields, so
  speech does not stutter and the avatar animation keeps moving.
- **Push cards** — proactive messages light the screen with a card and
  a spoken alert, including from true screen-off on battery; tap to
  dismiss (card, caption, spinner and spoken alert clear together),
  or let the card expire back to Ready.
- **Noto Sans SC** CJK captions (SIL OFL 1.1), anti-aliased 4 bpp,
  the default in `sdkconfig.muse-waveshare-s3-175`.
- Original minimal watch face (`muse/muse_watch175_face.c`), written
  for this release; no third-party watch-face code or artwork.
- Optional Bambu Lab printer page (Home Assistant), off by default in
  Settings, polling only while shown.

- **Clock / sleep** — the screen-off face follows rotation, keeps
  time, re-syncs periodically, and the two-stage timeout (Muse UI →
  watch face → fully off) follows the Settings interval, so the
  panel does not stay lit on battery.

Note: compared with the author's private 1.08 build, this source tree
substitutes the original watch face above, defaults CJK captions to
Noto Sans SC, and uses a placeholder Home Assistant host. Everything
else is the 1.08 code.

## Layout

```
main/            app entry, BLE, boards
muse/            UI, voice, rotation, printer page, fonts
muse_wakeword/   "Hey Muse" wake-word runner
avatar/          avatar animation assets (generated C)
partitions_muse_175.csv
sdkconfig.muse-waveshare-s3-175   generic config overlay
licenses/        LingTTS community license + notices
docs/            SD-card config example
```

## Building

Requires **ESP-IDF v6.0.3** and the upstream Muse gadget SDK board
scaffolding (this tree is the ESP32 application/component part).
Managed components (LVGL, Waveshare board support, etc.) are fetched by
the ESP-IDF component manager from the `idf_component.yml` files.
Apply `sdkconfig.muse-waveshare-s3-175` as the config overlay for this
board (it selects `partitions_muse_175.csv`).

Binary assets are **not** in this repository: the LingTTS
model/frontend partitions (`lingtts_model` at 0x5A0000,
`lingtts_fe` at 0x770000), the wake-word model (`hey_muse.pte`), test
audio and the avatar GIF must be supplied from their original
distributions and flashed to the partitions in
`partitions_muse_175.csv`. Never commit signing keys, pairing tokens,
Wi-Fi credentials or a filled-in `bambu.txt` (see `.gitignore`).

Keep a full flash backup before flashing, and do not erase NVS —
pairing data and settings live there.

## Printer page (optional)

Copy `docs/bambu.txt.example` to `bambu.txt` on the SD-card root:
line 1 is your Home Assistant `host:port`, line 2 a long-lived access
token. Or fill both in on the device Settings page. The default host
in code is a placeholder (`192.168.1.100:8123`).

## Licensing

- Main source: **Apache License 2.0** (see `LICENSE`), based on
  facebookincubator/muse-gadget-sdk; original copyright headers retained.
- Fonts: Noto Sans SC / Montserrat / Unifont / Twemoji subsets under
  their SIL OFL / respective licenses (`muse/fonts/LICENSE-*.txt`).
  Font files themselves (TTF/OTF) are not included.
- **LingTTS core is precompiled and NOT open source.** Its engine
  library and model binaries are not in this repository; they are
  distributed under the LingTTS Community License 1.0 (`licenses/`,
  with third-party notices), and commercial use requires a commercial
  licence from its vendor. This repository as a whole is therefore
  "Apache-2.0 main source + LingTTS community-license precompiled
  component", not fully open source.
- No third-party watch-face artwork is included; the watch face in
  this tree is original.

## Disclaimer

Personal project, no warranty. Flashing custom firmware can brick the
device; keep a full flash backup and your pairing data (NVS) intact.
