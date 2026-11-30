# iOS IPA 自签分发

`.github/workflows/ios-self-sign.yml` 由存放 iOS 源码的 GitHub 仓库调用。调用仓须已提交 `.xcodeproj` 或 `.xcworkspace`、共享的应用 scheme 和构建所需依赖。该 scheme 的标准 `Release-iphoneos` 产物目录应只含一个顶层 `.app`。

## 在 iOS 源码仓接入

将以下示例保存到调用仓的 `.github/workflows/ios-release.yml`。把 `WORKFLOW_COMMIT_SHA` 换成 ESP 仓里包含该可复用工作流的完整提交 SHA，并将路径和 scheme 换成实际值。

```yaml
name: iOS self-sign distribution
on:
  push:
    tags: ['ios-v*']

jobs:
  ipa:
    permissions:
      contents: write
    uses: wintsa123/esp32BMSGPS/.github/workflows/ios-self-sign.yml@WORKFLOW_COMMIT_SHA
    with:
      project_path: 'iOS/Two Wheel Control.xcodeproj'
      scheme: 'Two Wheel Control'
```

设置应用的 `CFBundleShortVersionString` 后，在调用仓推送对应的 `ios-vX.Y.Z` 标签。例如应用版本为 `1.2.3` 时使用 `ios-v1.2.3`。应用还须设置合法的 `CFBundleVersion`，例如 `42`。两项版本均从构建完成的 IPA 校验。

默认只运行构建作业。它使用只读权限，在 GitHub 托管的 macOS runner 上编译 iOS 设备版 Release，再生成 `Payload/<应用名>.app` 格式的 IPA。CI 无需 Apple 证书、账号或描述文件。从调用仓的 Actions 运行页下载 `ios-self-sign-*` artifact 并解压取出 IPA。调用作业按示例声明 `contents: write`，为同一工作流中的发布作业提供权限上限。只有启用发布时才会执行该写权限作业。

要开放 Release 下载，在示例的 `with` 下显式加入 `publish: true`。发布作业使用调用仓的 `GITHUB_TOKEN`，无需传递 `secrets`。它会重新核对标签指向的提交，再把 `ios-vX.Y.Z-unsigned.ipa` 附加到调用仓同名标签的 GitHub Release。工作流会创建缺失的 Release。已有 Release 保留其状态和说明，已有同名资产时上传会失败并保留原文件。

## 车友自签

将 Actions 或 GitHub Release 下载的 .ipa 存入 iPhone 的「文件」，然后在 **AltStore Classic → My Apps → +** 选择该文件，使用自己的 Apple 账号签名安装。这个 IPA 需要先由 AltStore Classic 签名才能安装。

## 真机验收

1. 首次用真实工程推送测试标签，保持默认构建模式。从 Actions 下载 IPA，核对版本和目标应用。
2. 在已配置 AltStore Classic 与 AltServer 的目标 iPhone 上，用车友自己的 Apple 账号导入签名。确认安装成功、冷启动正常，并实际执行应用所需的权限和功能，例如局域网连接或蓝牙配对。
3. 验收通过后，可在调用仓启用 `publish: true`，用正式标签验证调用仓 Release 上的资产可下载，并用该资产复验安装。
