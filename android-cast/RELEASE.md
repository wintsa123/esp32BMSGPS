# Android 自动分发

PR 和 `main` 的 Android 变更会运行单元测试和 Release 构建。`main` 上递增 Android `versionCode` 后会自动创建 `android-vX.Y.Z` 标签，并通过标签工作流签名发布 APK。也可用标签手动发布，标签须指向已进入 `main` 的提交。APK 固定使用 Dashboard 仓库 `updates` 当时已正式发布的网页快照。网页生产工作流会定时同步 APK 和网页更新清单。

所有可覆盖安装的 Android APK 必须保留 `com.fuckingbms.cast` 和原发行证书。更新检查使用 `/apk/latest.json`，工作流会校验 APK 证书、包名、版本和 SHA-256。

`android-production` 环境必须提供对应原发行证书的 `ANDROID_KEYSTORE_BASE64`、`ANDROID_KEYSTORE_PASSWORD`、`ANDROID_KEY_ALIAS` 和 `ANDROID_KEY_PASSWORD`。不得使用 V2 或调试证书替代，否则 Android 会拒绝覆盖安装。

## 发布新版本

更新 `app/build.gradle.kts` 中的 `versionName` 和递增的 `versionCode`。合并到 `main` 后工作流会自动发布 APK。若手动发布，标签版本必须与 Gradle 中的 `versionName` 一致。

```sh
git tag android-vX.Y.Z <main-commit>
git push origin refs/tags/android-vX.Y.Z
```

工作流将签名 APK 与更新清单上传到 GitHub Release。Dashboard 仓库定时获取最新的正式 Android Release，分别将同一快照发布到 Cloudflare 和 GitHub Raw。分发失败时可在对应仓库重跑发布工作流。

## iOS

[iOS 自签分发](../docs/ios-self-sign.md) 使用独立的 `ios-vX.Y.Z` 标签。
