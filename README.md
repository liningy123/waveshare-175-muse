# Waveshare 1.75" Round AMOLED — Muse Firmware

**Version 1.21** — hardware-verified on the author's device.
Supersedes v1.08.

Firmware for the **Waveshare ESP32-S3-Touch-AMOLED-1.75** (base TF-card
version, 16 MB flash, 8 MB PSRAM, 466×466 CO5300 AMOLED, QMI8658 IMU),
built on the Muse gadget SDK. It turns the round display into a voice
assistant terminal: realtime voice calls, push-to-talk voice notes,
"Hey Muse" wake word, local Chinese TTS replies, proactive push cards,
360° gravity-following rotation, a screen-off watch face, a settings UI,
dual-slot wireless (OTA) updates, and an optional Bambu Lab printer
status page via Home Assistant.

> 基于 Muse gadget SDK 的微雪 ESP32-S3-Touch-AMOLED-1.75 圆屏固件
> （v1.21，真机验证）：实时语音通话、按键语音、唤醒词、本地中文 TTS、
> 推送卡片、360° 重力旋转、息屏表盘、设置界面、双槽无线升级，
> 以及经 Home Assistant 的拓竹打印机状态页。

## Highlights (since v1.08)

- **Dual-slot OTA + LAN wireless update** — `partitions_muse_175.csv`
  now carries `ota_0` (0x580000) and `ota_1` (0x500000). Settings >
  About > Wireless update fetches `http://<HA host>/local/muse175/update.bin`
  (fixed name, overwritten per release) into the idle slot, verifies
  it, switches boot slot and restarts; rollback stays armed, so an
  image that never marks itself valid falls back to the previous
  slot. First flash of this table over the 1.08 single-slot layout is
  by USB; later updates can go over the air. The Home Assistant host
  and token live in NVS (Settings / SD-card `bambu.txt`), never in
  the firmware; the compiled-in default host is a placeholder.
- **Settings reorganised for the round screen** — Display page
  (rotation / screen clock / plugged always-on), 3D-printer options
  page, wireless update under About; list pages use a centre-band
  wheel (scale/fade, snap on release) that follows the held angle.
  Wi-Fi signal-strength rendering fixed; Chinese SSIDs and the
  password page draw in the CJK font.
- **Foreground-only memory** — background pages release what they
  hold: before local TTS allocates its arenas, the full-screen
  picture buffer is freed and image-cache entries dropped, so long
  replies keep speaking instead of falling back to captions only.
  TTS admission also checks the largest contiguous block.
- **Screen-off clock** — plugged always-on, battery double-tap wake
  as an opt-in (default off, touch keeps scanning while dark), and
  the original minimal watch face below with a weather text line
  (Open-Meteo, no key) alongside time, date and battery.
- **Cleaner speech/display text** — system/English work-status text
  is stripped before anything is shown or read aloud.
- Carried over from v1.08: TE present scheduler (never aborts
  mid-frame, no half-screen tearing) with render-once rotation,
  centred Wi-Fi / Hey Muse mic / battery group with Boot/power/
  speaker icons fixed to their keys, push cards that light the
  screen from true screen-off and clear card + caption + spinner +
  spoken alert together on tap, two-stage sleep timeout, and
  **Noto Sans SC** CJK captions (SIL OFL 1.1), the default in
  `sdkconfig.muse-waveshare-s3-175`.
- Original minimal watch face (`muse/muse_watch175_face.c`), written
  for this open-source release; no third-party watch-face code or
  artwork. The `watch175` data partition remains in the table only
  for layout compatibility with existing devices and is not read.
- Optional Bambu Lab printer page (Home Assistant), off by default
  in Settings, polling only while shown.

Note: compared with the author's private 1.21 build, this source tree
substitutes the original watch face above, defaults CJK captions to
Noto Sans SC, and uses a placeholder Home Assistant host. Everything
else is the 1.21 code.

## Layout

```
main/            app entry, BLE, boards
muse/            UI, voice, rotation, printer page, OTA, fonts
muse_wakeword/   "Hey Muse" wake-word runner
avatar/          avatar animation assets (generated C)
partitions_muse_175.csv   dual-slot OTA table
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

## Printer page / wireless update (optional)

Copy `docs/bambu.txt.example` to `bambu.txt` on the SD-card root:
line 1 is your Home Assistant `host:port`, line 2 a long-lived access
token. Or fill both in on the device Settings page. The default host
in code is a placeholder (`192.168.1.100:8123`). Wireless update uses
the same Home Assistant host: place the new app image at
`www/muse175/update.bin` in your Home Assistant config folder, then
tap Settings > About > Wireless update.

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

## 授权说明（中文）

- **字体**：本仓库默认中文字体为 **Noto Sans SC**（思源黑体简体中文，
  Medium 16px 子集），采用 **SIL Open Font License 1.1（OFL）**，
  免费公开、可自由使用与再分发；OFL 许可全文随仓库附在
  `muse/fonts/LICENSE-noto-cjk.txt`。其余字体（Montserrat / Unifont /
  Twemoji 子集）按各自许可，文本同在 `muse/fonts/LICENSE-*.txt`。
  仓库不含任何商业/专有字体（如 MiSans），也不含字体源文件（TTF/OTF）。
- **表盘**：本仓库的息屏表盘（`muse/muse_watch175_face.c`）为本项目
  原创的极简表盘，不含任何第三方表盘代码或美术素材；作者私人版本中
  使用的第三方表盘未随本仓库发布，也不在此授权范围内。
- **主源码**：Apache License 2.0（见 `LICENSE`），基于
  facebookincubator/muse-gadget-sdk，原版权声明保留。
- **LingTTS**：核心为预编译组件，**非开源**，按 LingTTS Community
  License 1.0 分发（见 `licenses/`），商用需向其厂商取得商业授权。
  因此本仓库整体为「Apache-2.0 主源码 + LingTTS 社区许可预编译
  组件」，并非完全开源。

## Disclaimer

Personal project, no warranty. Flashing custom firmware can brick the
device; keep a full flash backup and your pairing data (NVS) intact.
