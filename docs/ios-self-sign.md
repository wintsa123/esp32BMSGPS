# iOS IPA 自签分发

本仓的 iPhone 工程位于 `ios-cast/ESPCast.xcodeproj`，共享 scheme 为 `ESPCast`。首版支持从局域网读取 ESP 仪表主题、下载主题并应用到 ESP，以及恢复默认主题。连接 ESP 的 Wi-Fi 后，在 App 中输入设备的 IPv4 地址和可选端口。

## CI 与发布

对 iOS 工程的 PR 和 `main` 推送会在 GitHub 的 macOS runner 上构建 iPhone 版。可以在 Actions 手动运行 `iOS CI and IPA release` 构建包。构建成功后，从 `ios-self-sign-*` artifact 下载未签名 IPA。

将项目的 `MARKETING_VERSION` 改为 `X.Y.Z`，并增加 `CURRENT_PROJECT_VERSION`。合并到 `main` 后，将 `ios-vX.Y.Z` 标签指向对应的提交。工作流校验 IPA 的版本和 arm64 iPhoneOS 可执行文件，再把 `ios-vX.Y.Z-unsigned.ipa` 上传到 GitHub Release。CI 无需 Apple 账号、证书或描述文件。

```sh
git tag ios-v0.1.0 <main-commit>
git push origin refs/tags/ios-v0.1.0
```

## 车友安装

1. 把 `ios-vX.Y.Z-unsigned.ipa` 下载到 iPhone 的「文件」。
2. 打开 **AltStore Classic → My Apps → +**，选择 IPA，使用自己的 Apple 账号签名安装。
3. 首次连接 ESP 时允许局域网访问。在 App 内切换主题，重启 ESP 后确认主题仍生效。

GitHub Releases 上的 IPA 需要自签后安装。后续由 AltStore Classic 管理签名刷新。
