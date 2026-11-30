# Android 自动分发

日常 PR 和 `main` 的 Android 改动会运行测试和无签名 Release 构建。正式分发由 `android-vX.Y.Z` 标签触发，标签必须指向已进入 `main` 的提交。APK 从 Dashboard 仓库已发布的 `updates` 提交内置网页。

## 一次性配置

在本仓库建立 `android-production` GitHub Environment，为拥有发布权限的 `android-v*` 标签配置部署规则，并用标签规则集限制这些标签的创建、更新和删除。配置以下 Environment Secrets。

| Secret | 内容 |
| --- | --- |
| `ANDROID_KEYSTORE_BASE64` | 线上 APK 原有 keystore 的 Base64 |
| `ANDROID_KEYSTORE_PASSWORD` | keystore 密码 |
| `ANDROID_KEY_ALIAS` | 原有签名密钥的别名 |
| `ANDROID_KEY_PASSWORD` | 签名密钥密码 |
| `DASHBOARD_RELEASE_TOKEN` | 可向 `wintsa123/espBmsSetting` 发送仓库事件的最小权限凭据。细粒度 PAT 仅授权该仓库，仓库权限 `Contents: Read and write` |

流程固定校验线上 `0.4.12` APK 的签名证书。使用新生成的调试 keystore 会导致校验失败。Dashboard 仓库的生产环境也须按其 `DEPLOY.md` 配置，并先完成一次网页发布以记录 Worker 源码版本。

## 发布一个新版本

在 `android-cast/app/build.gradle.kts` 更新 `versionName`，并把 `versionCode` 提高到超过现有分发版本。合并 `main` 后打标签，以下为格式示例。

```sh
git tag android-v0.4.13 <main-commit>
git push origin refs/tags/android-v0.4.13
```

验证通过后，流程发布签名 APK 和更新清单到本仓库 GitHub Release，再通知 Dashboard 仓库发布到 Cloudflare 和 GitHub Raw。请在两个仓库的 Actions 页面核对结果。若分发失败，可重跑失败的发布工作流，已公开的 Release 资产会复用。正式网页版本和 Android APK 可独立发布。

## IPA

当前公开源码只有 Android 和网页工程。接入 IPA 需提供可归档的 Xcode 工程或仓库、归档 Scheme、Bundle ID、Apple Developer Team，以及分发方式。TestFlight 还需要 App Store Connect 应用记录和有权上传构建的凭据。
