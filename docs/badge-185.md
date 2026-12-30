# 谷仓电子徽章 1.85"（SDGOODS Badge）— Muse 固件说明

本仓库同时维护两台设备，**不要混刷**：

| | 微雪 1.75" | 谷仓徽章 1.85" |
|---|---|---|
| 硬件 | Waveshare ESP32-S3-Touch-AMOLED-1.75 | 谷仓电子徽章（SDGOODS） |
| 主控 | ESP32-S3，8 MB PSRAM，16 MB Flash | ESP32-S3-R8，8 MB Octal PSRAM，32 MB Flash（quad/DIO） |
| 屏幕 | 466×466 CO5300 AMOLED | 360×360 ST77916 QSPI LCD |
| 触摸 | CST9217 | CST816 |
| 音频 | ES8311/ES7210 codec | 原始 I2S，无 codec 芯片 |
| 传感器 | QMI8658 IMU | QMI8658 IMU（I2C：SDA GPIO11 / SCL GPIO10） |
| 按键 | 电源键 + BOOT 键 | **只有一颗电源键（GPIO6），没有 BOOT 键**；电源键在右下 4–5 点之间、更靠近 5 点 |
| 电池 | 板载电池 + AXP2101 | 500 mAh，电池自锁 GPIO7 |
| 固件版本线 | 1.24（见仓库 README） | 重制版 0.23 + WB 修复（真机确认连划不卡死） |
| 分区表 | `partitions_muse_175.csv` | `partitions_muse_32mb.csv` |
| 配置 overlay | `sdkconfig.muse-waveshare-s3-175` | `sdkconfig.muse-sdgoods-badge` + `sdkconfig.muse-badge-185`（后加载） |
| 升级方式 | USB 首刷，之后双槽 OTA / 局域网无线升级 | USB 刷机（无 OTA 入口） |

两台都是 ESP32-S3、硬件约八成相同，共用同一套 Muse UI / 语音代码
（`muse/`），差别只在板级驱动、分辨率适配（466 → 360）和配置 overlay。

## 1. 硬件简介（徽章 1.85）

- ESP32-S3-R8，8 MB Octal PSRAM，32 MB Flash（quad，DIO 模式）。
- 1.85" 圆屏 ST77916，360×360，QSPI 接口；CST816 电容触摸。
- 原始 I2S 音频，无 codec 芯片（扬声器功放为无寄存器 I2S 器件，
  固件用 dummy codec 驱动）。
- QMI8658 六轴 IMU（I2C SDA GPIO11、SCL GPIO10），用于 360° 重力
  旋转与甩动检测。
- 单按键 GPIO6（电源键，右下 4–5 点间靠 5 点），电池自锁 GPIO7，
  500 mAh 电池。**没有 BOOT 键**，进下载模式靠 USB 串口自动复位。
- 引脚红线：GPIO 0/3/19/20/43/44/45/46 不要占用。

## 2. 固件

徽章固件 = 微雪 1.75 项目功能不变、只做徽章硬件与 466→360 适配：
实时语音通话（点屏出绿色通话钮、再点拨打，通话中变红挂断）、
长按屏幕语音留言（时长 1.5/2/3 秒可选，默认 1.5 秒）、本地中文
TTS（LingTTS）、推送卡片、控制中心（下拉打开，滚轮列表带刻度音，
含显示/旋转、语言二级菜单、WiFi 强度数值）、360° 重力旋转
（另有固定 90/180/关）、息屏点阵表盘、电源键长按 3 秒弹
关机/重启/取消对话框、小人物睡觉/抚摸/甩晕、点按开关通话图标。
蓝牙只用于配对配网。打印机页、SD、OTA、节日屏保在徽章上关闭。

**本仓库不含固件二进制（.bin），也不含 LingTTS 模型/前端分区
二进制。**原因与微雪 1.75 相同：作者私人构建的固件内含受限字体
（MiSans / soRound，仅个人使用、不可公开分发），LingTTS 核心为
社区许可的预编译组件。仓库只提供源码与配置；公开构建默认中文字体
为 Noto Sans SC（SIL OFL 1.1）。刷机用的 .bin 请自行按下面教程
编译，或向作者私下索取个人构建包。

源码位置：

- 板级驱动：`muse/boards/board_sdgoods_badge.c`、
  `muse/boards/sdgoods_badge/st77916_init_badge.h`
- 分区表：`partitions_muse_32mb.csv`
- 配置：`sdkconfig.muse-sdgoods-badge`（硬件）+
  `sdkconfig.muse-badge-185`（体验，后加载）

## 3. 教程

### 编译

需要 ESP-IDF v6.0.3 与上游 Muse gadget SDK 脚手架（本仓库是
ESP32 应用/组件部分，见 README「Building」）。徽章 overlay
加载顺序：`sdkconfig.muse` → `sdkconfig.muse-sdgoods-badge` →
`sdkconfig.muse-badge-185`。内存/字体配置照微雪 1.75 真机口径
（SPIRAM_FETCH + RODATA + XIP 全开）；唯一偏离是关闭
`LV_USE_TJPGD`（LVGL 的 JDEC 布局与 ROM 头文件 ABI 错配，
徽章上必须关，见 overlay 注释）。唤醒词默认关（佩戴设备防误触
与省电），长按说话是入口。

### 刷机（USB，不擦除）

刷前先做全 Flash 备份。**不要 erase_flash、不要擦 NVS/appdata**
（配对与 token 在里面，擦了要重新配对）。地址表：

```bash
python -m esptool --chip esp32s3 -b 460800 --before default-reset --after hard-reset write-flash --flash-mode dio --flash-size keep --flash-freq 80m \
  0x0 bootloader.bin \
  0x10000 partition-table.bin \
  0x1d000 ota_data_initial.bin \
  0x20000 MUSEBADGE.bin \
  0x6d0000 lingtts_model.bin \
  0x8a0000 lingtts_fe.bin
```

- `lingtts_model.bin` / `lingtts_fe.bin` 从 LingTTS 原始分发取得，
  刷到上表地址；缺失时回复退化为纯字幕。
- 微雪 1.75 的刷法不同（USB 首刷 + OTA），见 README，不要套用
  本表；徽章固件也不要刷到微雪上。

### 配对与 token

Muse Gadget SDK 底座：蓝牙广播 `MuseGadget`，App 开
「Allow community devices」点加号添加。token 必须从设备主人
自己的账号生成、经串口写入（`>sdk_token=<token>`，115200），
**token 永不进聊天、永不提交进仓库**。刷机保 NVS 时配对保留，
无需重绑。

## 4. 注意事项

- **控制中心卡死已修复（0.23 + WB，2026-12-30）**：真根因在
  LVGL 9.6.0 库层，不在滚轮逻辑——多线程软件绘制下标签绘制
  任务直接引用控件文本缓冲区（`text_local=0`），滑动中文本被
  改写后逐字循环遇 NUL 不前进，绘制线程死循环、界面任务永远
  等它（与微雪 1.75 同根因）。两处补丁见
  `patches/lvgl-9.6.0-label-draw-fix.patch`：`lv_label.c` 绘制
  任务自带文本拷贝（`text_local=1`）且 `hint=NULL`；
  `lv_draw_label.c` 逐字循环加不前进护栏（遇 NUL 退出、否则
  +1）。补丁要打到托管 LVGL 组件或走 cmake 补丁机制，干净
  编译会重拉组件、只改 `managed_components` 会丢。真机确认：
  控制中心连划不再卡死，240 秒日志零 `UI stall`；600 秒
  长时间连划门槛待补测。看门狗自动重启兜底保留。
- **上推关闭手感（WB）**：圆盘判定加 12px 边缘余量（贴底边
  起手可用）；快速上甩认领关闭（速度 ≥0.55 px/ms 且上移
  ≥48px，慢拖仍只滚列表）；认领后再上移 10px 松手即关；
  底部区阈值 120→72px、甩动关闭 90→24px。补丁见
  `patches/badge-close-feel.patch`（相对 0.23 的 `muse_ui.c`）。
  真机确认上推关闭手感正常。
- **耗电**：500 mAh 电池。息屏表盘电池供电时降到 1/4 亮度、
  最长 60 秒后真黑，息屏停 IMU 采样（所以屏保不跟随旋转）；
  WiFi 息屏保持关联省电模式以保证推送到达。目标一夜掉电
  约 8–16%（待真机一夜对比验证）。
- **电量显示**：电压平滑 + 充电抬升补偿，插拔电不应跳变。
- **字体许可**：仓库默认 Noto Sans SC（OFL）。MiSans / soRound
  仅个人使用，含它们的固件不要公开分发。
- **版本状态**：徽章 0.23 + WB 修复为当前基线，真机确认连划不卡死、上推关闭正常；
  微雪 1.24 状态见 README。两条版本线独立编号，不要按版本号
  跨设备比较新旧。
- 个人项目，无担保；刷机有变砖风险，备份与 NVS 先保住。
