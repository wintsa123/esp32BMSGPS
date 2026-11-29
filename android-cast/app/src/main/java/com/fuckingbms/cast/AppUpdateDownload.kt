package com.fuckingbms.cast

import android.app.Activity
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import org.json.JSONObject
import java.io.File
import kotlin.concurrent.thread

internal object AppUpdateDownload {
    enum class Phase { IDLE, DOWNLOADING, VERIFYING, READY, CURRENT, INSTALLING, ERROR }

    data class State(
        val phase: Phase,
        val percent: Int? = null,
        val apk: File? = null,
        val error: String? = null,
    ) {
        val active get() = phase == Phase.DOWNLOADING || phase == Phase.VERIFYING

        fun bridgeJson(): String {
            val status = when (phase) {
                Phase.VERIFYING, Phase.READY -> "downloading"
                else -> phase.name.lowercase()
            }
            return JSONObject().put("status", status).put("progress", percent).put("error", error).toString()
        }

        fun progressText(context: Context): String = when {
            phase == Phase.VERIFYING -> context.getString(R.string.app_update_verifying)
            percent != null -> context.getString(R.string.app_update_percent, percent)
            else -> context.getString(R.string.app_update_preparing)
        }
    }

    private const val CHANNEL = "app_update_download"
    private const val NOTIFICATION_ID = 104
    private val main = Handler(Looper.getMainLooper())
    @Volatile var state = State(Phase.IDLE)
        private set
    private var observer: ((State) -> Unit)? = null

    // 状态写入、界面订阅与安装操作都在主线程执行。
    fun observe(listener: (State) -> Unit) {
        observer = listener
        listener(state)
    }

    fun stopObserving(listener: (State) -> Unit) {
        if (observer === listener) observer = null
    }

    fun start(context: Context, source: UpdateApi.Source): Boolean {
        if (state.active || state.phase == Phase.READY) return false
        val app = context.applicationContext
        publish(app, State(Phase.DOWNLOADING))
        thread(name = "apk-update") {
            val result = runCatching { download(app, source) }
            main.post {
                publish(app, result.fold(
                    onSuccess = { if (it == null) State(Phase.CURRENT) else State(Phase.READY, 100, it) },
                    onFailure = { State(Phase.ERROR, error = it.message ?: app.getString(R.string.app_update_failed)) },
                ))
            }
        }
        return true
    }

    private fun download(context: Context, source: UpdateApi.Source): File? {
        val release = UpdateApi.checkApkUpdate(source) ?: error("无可用安装包")
        val packageManager = context.packageManager
        val packageName = context.packageName
        if (release.versionCode <= packageManager.getPackageInfo(packageName, 0).longVersionCode) return null
        val directory = File(context.cacheDir, "update").apply { mkdirs() }
        val apk = File(directory, "update-${release.versionCode}.apk")
        try {
            var lastPercent = -1
            var lastReport = 0L
            UpdateApi.downloadFile(release.url, apk, release.size) { percent ->
                val now = SystemClock.elapsedRealtime()
                if (percent < 100 && percent != lastPercent && (lastPercent < 0 || now - lastReport >= 250)) {
                    lastPercent = percent
                    lastReport = now
                    main.post { publish(context, State(Phase.DOWNLOADING, percent)) }
                }
            }
            main.post { publish(context, State(Phase.VERIFYING, 100)) }
            UpdateApi.verifyApkDownload(release, apk)
            val archive = packageManager.getPackageArchiveInfo(apk.absolutePath, 0)
            check(archive?.packageName == packageName &&
                archive.longVersionCode == release.versionCode.toLong() && archive.versionName == release.versionName) {
                "安装包版本与更新清单不一致，请重试或切换下载源"
            }
            return apk
        } catch (error: Exception) {
            apk.delete()
            throw error
        }
    }

    fun installReady(activity: Activity) {
        val apk = state.apk ?: return
        val next = runCatching {
            val uri = UpdateFileProvider.getUriForFile(activity, "${activity.packageName}.fileprovider", apk)
            activity.startActivity(Intent(Intent.ACTION_VIEW).apply {
                setDataAndType(uri, "application/vnd.android.package-archive")
                addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
            })
            State(Phase.INSTALLING)
        }.getOrElse { State(Phase.ERROR, error = it.message ?: activity.getString(R.string.app_update_install_failed)) }
        publish(activity, next)
    }

    private fun publish(context: Context, next: State) {
        state = next
        refreshNotification(context)
        observer?.invoke(next)
    }

    fun refreshNotification(context: Context) {
        val manager = context.getSystemService(NotificationManager::class.java)
        val current = state
        val ready = current.phase == Phase.READY
        val failed = current.phase == Phase.ERROR
        if (!current.active && !ready && !failed) {
            manager.cancel(NOTIFICATION_ID)
            return
        }
        if (!manager.areNotificationsEnabled()) return
        val title = context.getString(R.string.app_update_title)
        manager.createNotificationChannel(NotificationChannel(CHANNEL, title, NotificationManager.IMPORTANCE_LOW))
        val intent = Intent(context, DashboardActivity::class.java)
            .addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP or Intent.FLAG_ACTIVITY_SINGLE_TOP)
        val open = PendingIntent.getActivity(context, NOTIFICATION_ID, intent, PendingIntent.FLAG_IMMUTABLE)
        val message = when {
            ready -> context.getString(R.string.app_update_ready)
            failed -> context.getString(R.string.app_update_failed)
            else -> current.progressText(context)
        }
        val icon = when {
            ready -> android.R.drawable.stat_sys_download_done
            failed -> android.R.drawable.stat_notify_error
            else -> android.R.drawable.stat_sys_download
        }
        val notification = Notification.Builder(context, CHANNEL)
            .setSmallIcon(icon).setContentTitle(title).setContentText(message).setContentIntent(open)
            .setOnlyAlertOnce(true).setOngoing(current.active).setAutoCancel(!current.active)
            .setCategory(Notification.CATEGORY_PROGRESS)
        if (current.active) notification.setProgress(100, current.percent ?: 0, current.percent == null)
        // 系统可能在检查与发送之间撤销通知权限，安装流程仍应继续。
        try {
            manager.notify(NOTIFICATION_ID, notification.build())
        } catch (_: SecurityException) {
        }
    }
}
