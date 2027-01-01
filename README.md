# Waveshare 1.75" Round AMOLED — Muse Firmware

**Version 1.50** (unified numbering; the private build was stamped
1.0.50) — hardware-flashed and verified 2027-01-01. Adds a
read-only approval card (pending approvals shown on the round
screen; the device credential cannot submit decisions, so
allow/deny stays on phone/computer) with the dismissed approval
ID persisted in NVS so it does not re-pop after reboot. See
[docs/release-1.50.md](docs/release-1.50.md) and
[docs/flashing-1.50.md](docs/flashing-1.50.md).

Firmware for the **Waveshare ESP32-S3-Touch-AMOLED-1.75** (base TF-card
version, 16 MB flash, 8 MB PSRAM, 466×466 CO5300 AMOLED, QMI8658 IMU),
built on the Muse gadget SDK. It turns the round display into a voice
assistant terminal: realtime voice calls, push-to-talk voice notes,
"Hey Muse" wake word, local Chinese TTS replies, proactive push cards,
360° gravity-following rotation, a screen-off watch face, a settings UI,
dual-slot wireless (OTA) updates, and an optional Bambu Lab printer
status page via Home Assistant.

> 基于 Muse gadget SDK 的微雪 ESP32-S3-Touch-AMOLED-1.75 圆屏固件
> （1.50 统一版号，2027-01-01 真机刷入并验证）：
> 实时语音通话、按键语音、唤醒词、本地中文 TTS、
> 推送卡片、360° 重力旋转、息屏表盘、设置界面、双槽无线升级，
> 以及经 Home Assistant 的拓竹打印机状态页。

## 两台设备，别混刷（1.75 与 1.85 并行维护）

本仓库并行维护两台 ESP32-S3 圆屏，硬件约八成相同、共用同一套
Muse UI / 语音代码，但**固件、分区表、刷法各自独立，不要混刷**：

| | 微雪 1.75" | 谷仓徽章 1.85" |
|---|---|---|
| 硬件 | Waveshare ESP32-S3-Touch-AMOLED-1.75，466×466 AMOLED，16 MB Flash | 谷仓电子徽章（SDGOODS），360×360 ST77916 LCD，32 MB Flash |
| 按键 | 电源键 + BOOT 键 | 只有电源键（右下 4–5 点间靠 5 点），无 BOOT 键 |
| 固件版本线 | 1.50（本页下文） | 重制版 0.23 + WB 修复，真机确认连划不卡死 |
| 分区表 / 配置 | `partitions_muse_175.csv` / `sdkconfig.muse-waveshare-s3-175` | `partitions_muse_32mb.csv` / `sdkconfig.muse-sdgoods-badge` + `sdkconfig.muse-badge-185` |
| 刷法 | USB 首刷，之后双槽 OTA / 局域网无线升级 | USB 刷机（地址表见徽章文档），无 OTA 入口 |
| 文档 | 本 README | [docs/badge-185.md](docs/badge-185.md)：硬件简介、固件、教程、注意事项 |

两台都不在本仓库提供固件二进制（.bin）：私人构建含受限字体
组件；仓库只给源码与配置，公开构建默认 Noto Sans SC（OFL）。
刷机一律不 erase_flash、不擦 NVS（保配对）；token 经串口写入、
永不进聊天或仓库。

## Highlights (1.50)

- **Approval card (1.43–1.50)** — pending approvals appear as a
  read-only card at the front of the push stack (title/body from
  the server snapshot); submitting allow/deny from the device is
  rejected by the server (403), so the card only has 知道了，
  and the dismissed ID is stored in NVS (`appr_done`) so the
  same approval never re-pops after reboot.
- **Plush home** — whole-character frame animation (`frames.bin` in
  the `files` partition, not in this repo), Montserrat time, Ready
  state, copied-shape Wi-Fi/battery icons (solid white battery,
  black cut-out number, colour charging bolt outside the frame).
- **Push-card stack** — up to 5 cards, follow-finger left/right
  swipe with loop-around, 知道了/稍后， unread entry on home
  (drag it away to clear all), bottom subtitle hidden while a
  card shows.
- **Festival screensaver** — fully automatic on festival days
  (image relayed via Home Assistant `www/muse175/festivals/`),
  returns to the chosen face afterwards; New Year verified.
- **LVGL label-draw deadlock fix** — see `patches/`; keep it with
  the source, a component re-pull loses it. `LV_USE_TJPGD` stays off.
- Known unfixed: long push/reply text truncation by layered small
  buffers and stale bottom subtitle after card close ("回复不全");
  occasional stall releasing a ~30 s long-press voice note.

## Highlights (since v1.21, historical)

- **Dot-matrix watch face (style 2)** — Settings > Display > Clock
  style now offers 简约 (minimal, style 0) and 点阵 (dot-matrix,
  style 2): 5×7 dot digits with a red colon, a fixed-seed star
  field, and English battery/weather arc text along the bottom rim
  (Montserrat 20, radius 186). Picking a style previews it
  full-screen for 3 s. The dot-matrix / arc-text style is inspired
  by PopkaStudio's MIT-licensed watchface work (inspired by
  PopkaStudio, MIT); the implementation in
  `muse/muse_watch175_face.c` is original and copies no code or
  assets. It allocates and keeps nothing between draws, so leaving
  the face releases everything.
- **English work-status text never shown or read aloud (1.22)** —
  the state label translates known server activity phrases and
  falls back to a Chinese presence word for any other all-English
  text; firmware-generated captions, choice-card status lines and
  volume/photo captions go through the `muse_lang.c` Chinese table,
  and the long-turn notice is Chinese. English arc text on the
  dot-matrix face stays English by design.
- **Rotation tearing fix (1.24)** — in `muse/boards/muse_lcd_bands.c`,
  rotating presents never take gear 1, the fit margin is 2.5 ms
  (was 0.3 ms), a gear 4 whole-frame rate exists so an over-budget
  turn slows instead of tearing, and the moving flat cap is wider
  (fewer edge blends on big digits); settled frames stay exact and
  bilinear, so sharpness is unchanged.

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
  is stripped before anything is shown or read aloud (completed in
  1.22, see above).
- Carried over from v1.08: TE present scheduler (never aborts
  mid-frame, no half-screen tearing) with render-once rotation,
  centred Wi-Fi / Hey Muse mic / battery group with Boot/power/
  speaker icons fixed to their keys, push cards that light the
  screen from true screen-off and clear card + caption + spinner +
  spoken alert together on tap, two-stage sleep timeout, and
  **Noto Sans SC** CJK captions (SIL OFL 1.1), the default in
  `sdkconfig.muse-waveshare-s3-175`.
- Original watch faces (`muse/muse_watch175_face.c`): the minimal
  face written for this open-source release, plus the dot-matrix
  face above; no third-party watch-face code or artwork. The
  `watch175` data partition remains in the table only for layout
  compatibility with existing devices and is not read.
- Optional Bambu Lab printer page (Home Assistant), off by default
  in Settings, polling only while shown.

Note: compared with the author's private 1.24 build, this source tree
carries only the two original watch faces above (the private build's
other faces are not included; a stored style 1 migrates to the
minimal face), defaults CJK captions to Noto Sans SC, and uses a
placeholder Home Assistant host. Everything else is the 1.24 code.

## Layout

```
main/            app entry, BLE, boards
muse/            UI, voice, rotation, printer page, OTA, fonts
muse_wakeword/   "Hey Muse" wake-word runner
avatar/          avatar animation assets (generated C)
partitions_muse_175.csv   dual-slot OTA table (Waveshare 1.75)
partitions_muse_32mb.csv  SDGOODS badge 1.85 table (32 MB)
sdkconfig.muse-sdgoods-badge / sdkconfig.muse-badge-185   badge overlays
docs/badge-185.md         badge hardware / firmware / flashing / notes
version.txt               firmware version (1.24.0)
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
- No third-party watch-face artwork is included; both watch faces
  in this tree are original. The dot-matrix face's style is
  inspired by PopkaStudio's MIT-licensed watchface work (inspired
  by PopkaStudio, MIT) — attribution only, no code or assets copied.

## 授权说明（中文）

- **字体**：本仓库默认中文字体为 **Noto Sans SC**（思源黑体简体中文，
  Medium 16px 子集），采用 **SIL Open Font License 1.1（OFL）**，
  免费公开、可自由使用与再分发；OFL 许可全文随仓库附在
  `muse/fonts/LICENSE-noto-cjk.txt`。其余字体（Montserrat / Unifont /
  Twemoji 子集）按各自许可，文本同在 `muse/fonts/LICENSE-*.txt`。
  仓库不含任何商业/专有字体（如 CJK font），也不含字体源文件（TTF/OTF）。
- **表盘**：本仓库的息屏表盘（`muse/muse_watch175_face.c`）含两款
  本项目原创表盘——简约（style 0）与点阵（style 2，5×7 点阵数字、
  星空、底部弧形英文电量/天气文字，设置 → 显示 → 表盘模式切换，
  选中全屏预览 3 秒）。点阵/弧形文字的风格 inspired by
  PopkaStudio（MIT 授权的表盘作品），此处仅作署名致谢：实现为
  原创，未复制其任何代码或素材。本仓库不含任何第三方表盘代码或
  美术素材；作者私人版本中使用的其他表盘未随本仓库发布，也不在
  此授权范围内。
- **主源码**：Apache License 2.0（见 `LICENSE`），基于
  facebookincubator/muse-gadget-sdk，原版权声明保留。
- **LingTTS**：核心为预编译组件，**非开源**，按 LingTTS Community
  License 1.0 分发（见 `licenses/`），商用需向其厂商取得商业授权。
  因此本仓库整体为「Apache-2.0 主源码 + LingTTS 社区许可预编译
  组件」，并非完全开源。

## Disclaimer

Personal project, no warranty. Flashing custom firmware can brick the
device; keep a full flash backup and your pairing data (NVS) intact.
