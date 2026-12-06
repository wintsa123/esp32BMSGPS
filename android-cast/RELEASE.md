# Android 自动分发

PR 和 `main` 的 Android 变更会运行单元测试和 Release 构建。`main` 上递增 Android `versionCode` 后会自动创建 `android-vX.Y.Z` 标签，并通过标签工作流签名发布 APK。也可用标签手动发布，标签须指向已进入 `main` 的提交。APK 固定使用 Dashboard 仓库 `updates` 当时已正式发布的网页快照。网页生产工作流会定时同步 APK 和网页更新清单。

## 从 0.4.12 迁移

从 `0.4.14` 起，APK 使用 `com.fuckingbms.cast.v2` 和新发行证书。请从 GitHub Release 或网站下载 V2 APK 并独立安装。两个版本可以并存，V2 使用独立的应用数据。旧版仍使用原有清单和签名。V2 从 `/apk/v2/latest.json` 检查 APK 更新，从 `/web/v2/manifest-*.json` 检查网页更新。

`android-production` 环境提供 `ANDROID_KEYSTORE_BASE64`、`ANDROID_KEYSTORE_PASSWORD`、`ANDROID_KEY_ALIAS` 和 `ANDROID_KEY_PASSWORD`。正式签名必须使用同一份 V2 密钥，工作流会校验 APK 证书、包名、版本和 SHA-256。保管好 keystore 及其密码。

## 发布新版本

更新 `app/build.gradle.kts` 中的 `versionName` 和递增的 `versionCode`。合并到 `main` 后工作流会自动发布 APK。若手动发布，标签版本必须与 Gradle 中的 `versionName` 一致。

```sh
git tag android-vX.Y.Z <main-commit>
git push origin refs/tags/android-vX.Y.Z
```

工作流将签名 APK 与更新清单上传到 GitHub Release。Dashboard 仓库定时获取最新的正式 Android Release，分别将同一快照发布到 Cloudflare 和 GitHub Raw。首次启用 V2 时，先在 Dashboard 仓库发布一次网页，再打 Android 标签。分发失败时可在对应仓库重跑发布工作流。

## iOS

[iOS 自签分发](../docs/ios-self-sign.md) 使用独立的 `ios-vX.Y.Z` 标签。
