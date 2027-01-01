# 微雪 1.75 · 1.42 刷机资料

本仓库**不提供任何 .bin**：私人构建含受限字体与模型/美术资产，
只开源源码与配置（公开构建默认 Noto Sans SC，OFL）。下表是
1.42 私人刷机包的七文件构成与地址，供自备构建/资产时对照；
地址以 `partitions_muse_175.csv` 为准。

| 文件 | 地址 | 说明 |
|---|---|---|
| bootloader.bin | 0x0 | 二级引导 |
| partition-table.bin | 0x8000 | 分区表 |
| ota_data_initial.bin | 0x1D000 | otadata 初值（仅首刷/换表时） |
| muse-gadget.bin | 0x20000 | 主程序（ota_0） |
| lingtts_model.bin | 0x5A0000 | 本地 TTS 模型（社区许可，不在本仓） |
| lingtts_fe.bin | 0x770000 | 本地 TTS 前端（同上） |
| watch175.bin | 0xEC0000 | 表盘资产（私人美术，不在本仓） |

另：毛绒人物 `frames.bin`（492,128 B）刷到 `files` 分区
0xD30000，与主程序同版配套，不在本仓。

## 红线

- 不 `erase_flash`、不擦 NVS（保配对/token/设置）；token 经
  串口写入，永不进聊天或仓库。
- USB 首刷/换分区表；之后双槽 OTA，固定名 `update.bin` 经
  局域网放置并回读核大小/SHA，勿隧道直传截断包。
- 刷前整机备份；回滚刷回上一版同套文件。
- 两台设备别混刷：徽章 1.85 见 [badge-185.md](badge-185.md)。

## 1.42 实测（2027-01-01）

七文件整刷不 erase、NVS 保留、hash 全过；启动版本
`1.0.42+nogit`（统一版号 1.42）；plush home 60 帧
316×264；240 秒日志 panic/abort/看门狗/assert 为 0，
心跳 wifi/ws 正常。电池图标外观待肉眼确认项见
[release-1.42.md](release-1.42.md)。
