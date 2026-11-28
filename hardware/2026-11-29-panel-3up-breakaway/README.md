# BMS GPS 混合三拼

整拼尺寸为 **157.65 × 97.00 mm**。左侧上下各放一块 [78.75 × 47.50 mm Mini](../2026-11-27-panel-2up-fpc1-fit/README.md)，右侧放一块 [76.50 × 96.00 mm 长板](../2026-11-14-fpc2-wider-opening/README.md)。

两块 Mini 之间留 **2.00 mm** 槽缝，Mini 与长板之间的铣槽宽 **2.40 mm**。每块 Mini 通过两处窄处为 **4.00 mm** 的实心连接桥与长板相连。每块 Mini 靠下的连接桥各有一条 **0.25 mm** 顶层 GND 线，另外两处桥内无铜。板框层 `GKO` 包含闭合外轮廓与铣槽。机械层 `GME` 标出隔离沟和桥位边线，顶层丝印标出各桥中心。

沿四处桥位分板，修齐子板边缘，再确认任意两块板的 GND 均不导通后上电。工程内的器件位号唯一，各子板上的丝印保留原位号，可继续用原板的 BOM 对照装配。

嘉立创严格 DRC 和保存重开后的 DRC 均为 **0 项**。从导出的 Gerber 复核了 **591 个有网焊盘**：切断前只有 GND 跨板连通，模拟切断后每块子板的 **51 个网络** 完整且互相独立。实物分板、板厂审核和上电尚未验证。

[嘉立创可导入工程](BMS-GPS-V1.0-panel-3up-breakaway.epro2) · [三拼 Gerber](Gerber-BMS-GPS-3up-breakaway-20261129.zip) · [双面预览](../../preview/pcb-mixed-3up-breakaway-20261129.png) · [验证数据](verification.json)
