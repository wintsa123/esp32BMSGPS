# BMS GPS Mini 两拼 · FPC1 装配微调

C4 向左移 0.25 mm。R5 向左移 0.30 mm、向板底移 0.20 mm。按封装外形和 FPC1 卡扣行程估算，C4 的余量从 0.65 mm 增至 0.90 mm，R5 从 2.95 mm 增至 3.11 mm。C4 到 ESP32 最近焊盘的铜边距为 0.575 mm，R5 到邻件 R9 的最近焊盘铜边距为 0.583 mm。

整拼外形为 **78.75 × 97.00 mm**。两块子板的背面用于贴屏，均有 `fuckBmsGps-mini1.0` 丝印。移动后的 C4、R5 丝印避开阻焊开窗和其他丝印。嘉立创严格 DRC 与导入后重开 DRC 均为 **0 项**。逐板核对 Gerber 的 51 个网络与 197 个有网焊盘，无开路、短路。卡扣和排线尚未实物试装。

[本地嘉立创工程](BMS-GPS-V1.0-panel-2up-fit.eprj2) · [嘉立创可导入工程](BMS-GPS-V1.0-panel-2up-fit.epro2) · [两拼 Gerber](Gerber-BMS-GPS-mini-2up-fpc1-fit-20261127.zip) · [双面预览](../../preview/pcb-mini-2up-fpc1-fit-20261127.png) · [验证数据](verification.json)
