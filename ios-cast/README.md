# 两轮智控 iOS

原生 SwiftUI 首版 `0.1.0 (1)`，适用于 iOS 16 及以上的 iPhone，可用 Xcode 16 或更新版本打开 `ESPCast.xcodeproj`。应用和测试共用 `ESPCast` scheme。

## 构建和测试

从仓库根目录运行以下命令。模拟器构建无需开发者账号或签名凭据。

```sh
xcodebuild -project ios-cast/ESPCast.xcodeproj -scheme ESPCast \
  -configuration Debug -destination 'generic/platform=iOS Simulator' \
  CODE_SIGNING_ALLOWED=NO build
```

在 Xcode 选择已安装的 iPhone 模拟器并按 `⌘U` 运行 `ESPCastTests`。命令行也可运行，将 `<SIMULATOR_ID>` 换成 `xcrun simctl list devices available` 中的 iPhone 模拟器标识。

```sh
xcodebuild -project ios-cast/ESPCast.xcodeproj -scheme ESPCast \
  -destination 'platform=iOS Simulator,id=<SIMULATOR_ID>' \
  CODE_SIGNING_ALLOWED=NO test
```

## 连接和应用主题

1. 打开「两轮智控」，在「车辆设置」列表点「仪表主题」进入市场。
2. 如果要连 ESP 自己的热点，可先在有网时打开市场，下载需要的主题。主题下载后保留在本次 App 运行期间。
3. 在 iOS 设置中接入 ESP 热点，或接入 ESP 所在的 Wi-Fi。输入 ESP 的局域网 IPv4 地址，默认填 `192.168.4.1`，也可带端口。
4. 允许 iOS 的本地网络权限，点「连接设备」。显示当前主题后可应用已下载的主题，或将设备恢复到默认仪表。

应用通过固件的 `GET /api/instrument-theme` 读取状态。`POST` 使用 `application/octet-stream`，主题包为 32 字节，恢复默认发送空请求体。下载和应用前校验 BMST 格式、目录主题 ID 及 SHA-256。市场经 HTTPS 读取，主题包随目录来源下载。设备连接仅支持私有或链路本地 IPv4，且拒绝 HTTP 重定向。

本地网络权限和真实设备联调应在 iPhone 验证。使用自己的开发团队对真机构建签名即可，工程未配置团队或凭据。
