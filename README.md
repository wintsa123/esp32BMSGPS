<h1 align="center">⚡ ESP32 BMS GPS 🛰️</h1>

<p align="center">
  <a href="./README.md">简体中文</a>
  ·
  <a href="./README.en.md">English</a>
</p>

面向电摩、电动车与轻型车辆的 ESP32 智能仪表固件：在一块设备上整合 BMS、控制器、GPS、触摸屏、设备热点、Web 控制和手机投屏。

> 当前项目处于持续开发与实机联调阶段。核心固件和主要交互链路已经可用，OTA、轨迹存储及部分硬件兼容性仍未完成。

## 致谢与硬件文件

感谢初版作者 **luose** 在立创开源硬件平台分享的 [ESP32 BMS GPS 初版项目](https://oshwhub.com/luose/project_dffyscoz)，为本项目后续开发和硬件迭代提供了基础。

[硬件设计目录](./hardware/README.md)提供带可切断连接桥的 Mini 两拼及长板的嘉立创工程、Gerber 与预览。长板 R5 为 **2.2 Ω**；R4 为 **453 kΩ / 0805**（`0805W8F4533T5E` / `C17702`），R9 不装，详情见 [BOM 说明](./hardware/2026-11-14-fpc2-wider-opening/BOM.md)。[屏幕淘宝购买地址](./hardware/README.md#外接屏幕采购地址)。

<h2 align="center">🖼️ 界面预览</h2>


<table align="center">
  <tr>
    <th>设备设置首页</th>
    <th>实时 BMS 数据</th>
  </tr>
  <tr>
    <td align="center">
      <img src="./img/readme-settings-home.png" alt="设备设置首页预览" width="320"><br>
      <sub>系统设置、亮度、音量、调节条位置与屏幕校准</sub>
    </td>
    <td align="center">
      <img src="./img/readme-bms-dashboard.png" alt="实时 BMS 数据页面预览" width="320"><br>
      <sub>76% SOC、72.8 V、-12.6 A、剩余里程与单体电压</sub>
    </td>
  </tr>
  <tr>
    <th>旧版 BMW S1000RR 风格仪表</th>
    <th>控制器数据</th>
  </tr>
  <tr>
    <td align="center">
      <img src="./img/readme-s1000rr-dashboard.png" alt="BMW S1000RR 风格仪表预览" width="320"><br>
      <sub>88 km/h、24 Wh/km、3 挡、控制器与电机温度</sub>
    </td>
    <td align="center">
      <img src="./img/readme-controller-dashboard.png" alt="控制器数据显示页面预览" width="320"><br>
      <sub>86 km/h、3 挡、3.8 kW、4280 RPM 与温度</sub>
    </td>
  </tr>
  <tr>
    <th colspan="2">旧版本田 Fireblade 风格仪表</th>
  </tr>
  <tr>
    <td align="center" colspan="2">
      <img src="./img/readme-fireblade-dashboard.png" alt="本田 Fireblade 风格仪表预览" width="320"><br>
      <sub>88 km/h、76% SOC、3 挡、功率、温度与续航信息</sub>
    </td>
  </tr>
</table>

## 🌐 在线控制网站

<p align="center">
  <strong>🌐 <a href="https://esp-bms-setting.vercel.app/">打开 Vercel 控制站</a></strong>
</p>

使用热点 API 控制设备：

1. 在 TFT 设置中打开设备热点并查看二维码、SSID 和密码。
2. 手机或电脑连接该热点。
3. 打开上面的控制网站，允许浏览器访问本地网络，然后连接 `http://192.168.4.1`。

控制站默认中文，可切换英文。目前热点 HTTP API 是主要可用链路；页面也包含 Web Bluetooth 入口，但需要固件侧 BLE 控制服务配合。`/cast` 路径用于唤起 Android 投屏应用。

## 🎯 项目目标与开发进度

| 目标 | 开发进度 | 状态 |
| --- | --- | :---: |
| 🖥️ 用 TFT 提供适合骑行的速度、BMS、控制器和 GPS 仪表 | 配置档可选择 ST7789/XPT2046、ILI9488/FT6336U 或 ST7796U/GT1151；LVGL 仪表、旋转、亮度、触摸校准和快捷面板均已接入 | 🚧 持续优化 |
| 🔋 通过 BLE 接入各两轮平台的电池保护板，所有遥测均来自真实设备 | 已接入 11 种保护板及电量模块协议：ANT（已实测）、JK、JBD、Daly、彦阳、蓝宝、明唐、鹿行 EM02、电岭 DL-BMS、小哈 HBB、天邦达 TianPower；其余型号待实机验证 | 🚧 ANT 已实测，其他待测 |
| 🛞 通过 BLE 接入各控制器平台并准确换算车辆参数 | 已接入 18 个控制器型号（远驱、蓝石、凌博、大泰、速牛、雁鑫、APT、顿恩、智科、晶汇、AUSI、甲胄、昕达、好盈等），含真实遥测、轮胎参数与传动比换算；型号在设置里选择，其余待实机验证 | 🚧 待实测 |
| 🛰️ 提供 GPS 定位、速度、授时、轨迹记录和地图能力 | 已接入 336H UART NMEA、RMC 速度/定位/UTC 和按 profile 配置的 PPS 诊断，轨迹与地图尚未完成 | 🚧 基础链路可用 |
| 📡 通过 Setup AP、本地 Web UI 和公网 HTTPS 控制站完成配置、诊断与维护 | 随机热点凭据、二维码、`192.168.4.1`、配置 API 和 BMS 扫描/绑定入口已接入；Vercel 控制站已上线 | ✅ 已实现 |
| 🔊 为连接状态和设备操作提供清晰的音频反馈 | 经典 ESP32 可用 DAC，ESP32-S3 可用 I2S；功放与音频引脚由 profile 配置 | ✅ 已实现 |
| 📱 通过 Android 低延迟投屏扩展地图、导航与复杂信息展示 | 独立 Kotlin 应用和投屏协议已建立，正在优化延迟、稳定性与机型兼容 | 🚧 开发中 |
| 🌏 默认使用中文，并在设备设置中提供英文切换 | 中文默认界面与设置内语言切换策略已经确定，TFT 语言状态使用 ASCII `ZH` / `EN` 标记 | 🚧 持续完善 |
| 🔄 建立 OTA、TF 卡记录、历史轨迹和地图的完整闭环 | OTA API 尚未形成完整升级闭环，TF 卡记录、历史轨迹和地图属于后续阶段 | ⏳ 待实现 |

“已实现”表示代码路径已经接入，不等同于所有目标硬件组合都已完成长期验证。

## 🔌 支持的设备清单

设备型号在 TFT 设置里选择：保护板 →「保护板类型」，控制器 →「控制器 → 控制器型号」；热点 Web UI（`192.168.4.1`）的设备页里有同样的选项，保存后立即生效。控制器的「自动识别」保留原有远驱探测链路，未指定型号时使用。

### 保护板 / 电量模块（11 种）

| 品牌 / 型号 | 状态 |
| --- | :---: |
| 蚂蚁 ANT | ✅ 已实测 |
| 极空 JK（JK04、JK02 24S、JK02 32S） | 🚧 待实测 |
| 嘉佰达 JBD | 🚧 待实测 |
| 达锂 Daly | 🚧 待实测 |
| 彦阳 BMS | 🚧 待实测 |
| 蓝宝电量模块 | 🚧 待实测 |
| 明唐保护板 | 🚧 待实测 |
| 鹿行 EM02 | 🚧 待实测 |
| 电岭 DL-BMS | 🚧 只读遥测，待实测 |
| 小哈 HBB | 🚧 广播 SOC，待实测 |
| 天邦达 TianPower | 🚧 待实测 |

可读取的数据随协议能力变化：总电压、电流、SOC、容量、单体电压（最高/最低/平均/压差）、温度、保护与告警状态、均衡状态、循环容量与运行时间。蓝宝需要六位配对码，在 Web UI 设备页填写。

电岭支持总压、电流、SOC、容量、单体压差统计与温度，部分报文提供循环容量。小哈选择「小哈 HBB 广播」后绑定广播名称带有 SOC 的设备，电量在超过 30 秒未收到有效广播后清空。协议参考 [CarWithin](https://github.com/xmz28/CarWithin/) 和 [NinebotEnhance](https://github.com/wx9614-cell/NinebotEnhance/tree/2eb54bbd47f8edd89c9b7d7423487d520b01b04f)。

### 控制器（18 种）

| 品牌 / 型号 | 状态 |
| --- | :---: |
| 远驱 FarDriver | 🚧 待实测 |
| 远驱 YuanQu FOC | 🚧 待实测 |
| 蓝石 BlueStone 300 | 🚧 待实测 |
| 凌博 Lingbo | 🚧 待实测 |
| 大泰 Datai | 🚧 待实测 |
| 速牛 Suniu | 🚧 待实测 |
| 雁鑫 Yanxin VITMC | 🚧 待实测 |
| APT A8 | 🚧 待实测 |
| APT 安培旧版 | 🚧 待实测 |
| APT 自动识别 | 🚧 待实测 |
| APT AUSI 定制版 | 🚧 待实测 |
| 顿恩 DN | 🚧 待实测 |
| 智科 GEKOO Zhike | 🚧 待实测 |
| 晶汇 JH | 🚧 待实测 |
| AUSI 玉铖 | 🚧 待实测 |
| 甲胄动力 DS11/DS15 | 🚧 待实测 |
| 昕达动能 Xinda | 🚧 待实测 |
| 好盈 Hobbywing SPD | 🚧 待实测 |

控制器可读取速度、转速、挡位、母线电压/电流、功率、控制器与电机温度、油门开度、故障码。车速来源分三类：控制器直接上报车速（大泰）、控制器给出轮胎周长/传动比参数后换算（远驱、速牛、雁鑫；顿恩用内置默认周长换算），以及只上报转速、需要用设置里的轮胎规格与传动比换算的其余型号。

> 控制器协议的帧结构来自对 Motexa 2.7.0 与 [NinebotDash](https://github.com/zyfzsi/NinebotDash) 的静态分析，**尚未完成实车 HCI 抓包验证**。上机时请优先核对量级异常（电压/电流/温度差 10 倍或 100 倍）。各型号的帧格式、字段偏移与置信度记录在 [协议基线文档](./docs/protocols/motexa-baseline.md)，与既有实现的逐帧差异记录在[交叉验证报告](./docs/protocols/cross-verification.md)。

## 🛠️ 开发栈

| 层 | 技术 |
| --- | --- |
| 固件 | C、ESP-IDF 6.0.2、FreeRTOS、CMake / `idf.py` |
| 显示 | LVGL 9.5、`esp_lvgl_adapter`、`esp_lcd`、ST7789/XPT2046、ILI9488/FT6336U、ST7796U/GT1151 |
| 设备能力 | NimBLE、Wi-Fi SoftAP、`esp_http_server`、NVS、UART NMEA、ADC、LEDC、DAC、I2S |
| 嵌入式 Web | 单页 HTML / CSS / Vanilla JavaScript，编译进固件镜像 |
| Vercel 控制站 | React 19、TypeScript、Vite 6、Vercel |
| Android 投屏 | Kotlin、Android SDK 35、Java 17、Gradle 8.14.2 |
| 质量与协作 | GitNexus、主机协议自测、ESP-IDF 构建与实机日志 |

依赖版本、分区、诊断构建和各平台构建命令以[项目构建规范](./docs/hardware-build-flash.md)为准。

## 🚀 配置、构建与烧录

`start.sh`（Linux/macOS）和 `start.cmd`（Windows）是统一固件配置器。先用 `doctor` 检查环境；无参数运行进入交互式配置。`--dashboards controller` 选择内置控制器仪表，`--modules` 只编入所需模块。宝马 S1000RR 风格和本田 Fireblade 风格主题可在 App 的「车辆设置 → 仪表」下载。连接 ESP32 的 Wi-Fi 后应用主题，实时仪表和下次开机动画共用该主题，重启后继续使用。

Linux/macOS：

```bash
# 检查公共 ESP-IDF 环境；首次安装 ESP-IDF 6.0.2 时使用 install-idf
./start.sh doctor
./start.sh install-idf --dir /vol1/1000/toolchains/esp-idf-v6.0.2

# 交互式配置，或校验或保存控制器仪表与 BMS 的配置档
./start.sh
./start.sh validate --profile controller-bms --modules bms,controller --dashboards controller
./start.sh configure --profile controller-bms --modules bms,controller --dashboards controller

# 写入配置并在隔离目录中本地构建；云构建只触发工作流，不会推送
./start.sh build-local --profile controller-bms --modules bms,controller --dashboards controller
./start.sh build-cloud --profile controller-bms --modules bms,controller --dashboards controller
```

Windows 使用相同参数，将命令替换为 `.\start.cmd`，例如 `.\start.cmd doctor`、`.\start.cmd` 或 `.\start.cmd build-local --profile controller-bms --modules bms,controller --dashboards controller`。Windows 首次安装可运行 `.\start.cmd install-idf --dir C:\esp\esp-idf-v6.0.2`；当前 Linux 主机的公共 ESP-IDF 位于 `/vol1/1000/toolchains/esp-idf-v6.0.2`，工具缓存位于 `/vol1/1000/toolchains/.espressif-v6.0.2`。

Linux 本地串口：

```bash
./scripts/esp-idf-env.sh -p /dev/ttyUSB0 flash monitor
```

Windows 本地串口：

```powershell
.\scripts\flash.ps1 -Port COM3 -Monitor
```

编译后的交互烧录默认选择本地串口；远程 RFC2217 仅在明确选择后才输入地址。

本地编译会在 `output/<配置名>/` 生成完整烧录包。在线烧录请选择
`<配置名>-flash.bin` 并写入 `0x0`；单独的 `<配置名>.bin` 是 OTA/应用镜像，
只能按同目录 `flash-manifest.json` 的应用地址烧录（旧 ESP32 为 `0x10000`），不能写入 `0x1000`。

如果设备此前使用其他分区表，首次切换时需要先擦除 Flash。详细的构建、擦除、诊断镜像、分区布局和故障排查见[固件硬件、构建与烧录规范](./docs/hardware-build-flash.md)。

## 🖥️ 桌面模拟器

Debian 安装 `cmake`、`pkg-config`、编译器和 `libsdl2-dev` 后运行：

```bash
./scripts/run-lvgl-simulator.sh --headless
./scripts/run-lvgl-simulator.sh --headless --portrait
./scripts/run-lvgl-simulator.sh
```

Windows 原生环境不需要 WSL。下载并解压 SDL2 开发包后，通过 PowerShell 指定目录：

```powershell
.\scripts\run-lvgl-simulator.ps1 -SDL2Root C:\SDK\SDL2 --headless
.\scripts\run-lvgl-simulator.ps1 -SDL2Root C:\SDK\SDL2 --headless --portrait
.\scripts\run-lvgl-simulator.ps1 -SDL2Root C:\SDK\SDL2
```

也可以设置当前终端的 `SDL2_ROOT`，之后省略 `-SDL2Root`。脚本只配置、构建并启动模拟器，不安装全局依赖或修改系统环境变量。

Windows 模拟器默认启用本机蓝牙桥，以便扫描并连接真实 BMS 或远驱控制器。
首次使用前安装宿主蓝牙桥依赖：

```powershell
py -3 -m pip install -r .\simulator\requirements-ble.txt
.\scripts\run-lvgl-simulator.ps1 -SDL2Root C:\SDK\SDL2
```

模拟器使用 Windows 本机 BLE 适配器作为 Central。BMS 页面中先选择正确的
保护板类型，再进入“蓝牙连接”扫描绑定；控制器页面使用相同的扫描绑定流程。
需要只运行纯 UI 模拟数据时，显式传入 `-NoHostBle`。保留 `-HostBle` 参数以兼容
已有启动命令，但本机蓝牙现在无需额外开关即可启用。

## 📁 目录结构

```text
main/                         启动入口与嵌入式 Web UI
components/                   运行时、显示桥接、LVGL UI、协议与音频组件
config/                       ESP-IDF sdkconfig 模板与构建配置
firmware/                     固件配置档与分区表
android-cast/                 Android 低延迟投屏应用
vercel/                       独立的 Vercel 控制站前端
simulator/                    可在主机运行的 LVGL 模拟器
scripts/                      构建、烧录、串口桥接与诊断脚本
tests/                        可在主机运行的协议/逻辑自测
docs/protocols/               设备协议基线、字段映射与交叉验证报告
preview/                      本地 UI 预览脚本与未纳入版本控制的预览素材
img/                          README 图片资源
.github/                      GitHub Actions 云构建工作流
```

`main/idf_main.c` 只负责启动编排；硬件、协议、状态和 UI 逻辑应放在对应 ESP-IDF 组件中。
`build/`、`firmware-builds/`、`output/` 等目录是本地构建或生成产物，不纳入源码目录结构。

## 📄 许可

本项目采用 [PolyForm Noncommercial License 1.0.0](./LICENSE)。仅允许用于非商业目的；任何商业使用均需事先获得版权持有人的单独书面授权。
