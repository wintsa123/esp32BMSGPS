package com.fuckingbms.cast

import android.Manifest
import android.app.Activity
import android.app.AlertDialog
import android.content.ActivityNotFoundException
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.os.Build
import android.provider.Settings
import android.widget.Toast

internal object CompanionPermissionGuide {
    private const val shownKey = "permission_guide_shown"
    private const val requestCode = 85

    internal fun alreadyHandled(shown: Boolean, enabled: Boolean) = shown || !enabled

    fun maybeShow(activity: Activity, language: String = "zh") {
        if (activity.isFinishing || activity.isDestroyed) return
        val prefs = activity.getSharedPreferences("companion", Context.MODE_PRIVATE)
        if (alreadyHandled(prefs.getBoolean(shownKey, false), prefs.getBoolean("enabled", true))) return

        fun runtimePermissions() = buildList {
            addAll(DeviceBleSession.permissions().filter { activity.checkSelfPermission(it) != PackageManager.PERMISSION_GRANTED })
            if (Build.VERSION.SDK_INT >= 33 &&
                activity.checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) {
                add(Manifest.permission.POST_NOTIFICATIONS)
            }
        }
        val mediaMissing = !CompanionMusic.hasAccess(activity)
        val runtimeMissing = runtimePermissions().isNotEmpty()
        if (!mediaMissing && !runtimeMissing) {
            prefs.edit().putBoolean(shownKey, true).apply()
            return
        }

        fun text(zh: String, en: String) = if (language == "en") en else zh
        val message = buildList {
            if (mediaMissing) add(text("允许通知访问，才能读取播放器分享的歌名、播放状态和可用歌词。", "Allow notification access to read the title, playback status, and available lyrics shared by your player."))
            if (runtimeMissing) add(text("蓝牙用于连接仪表。通知权限用于显示后台同步状态。", "Bluetooth connects the display. Notification permission shows background sync status."))
            add(text("也可以稍后在音乐页或同步设置授权。", "You can also grant access later from Music or Sync settings."))
        }.joinToString("\n\n")
        val builder = AlertDialog.Builder(activity)
            .setTitle(text("设置音乐自动同步", "Set up automatic music sync"))
            .setMessage(message)
            .setNegativeButton(text("关闭", "Close"), null)
        if (mediaMissing) builder.setPositiveButton(text("通知访问", "Notification access"), null)
        if (runtimeMissing) builder.setNeutralButton(text("连接权限", "Connection permissions"), null)
        val dialog = builder.show()
        prefs.edit().putBoolean(shownKey, true).apply()
        dialog.getButton(AlertDialog.BUTTON_POSITIVE)?.setOnClickListener {
            if (CompanionMusic.hasAccess(activity)) {
                it.isEnabled = false
            } else {
                try {
                    activity.startActivity(Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS))
                } catch (_: ActivityNotFoundException) {
                    Toast.makeText(activity, text("请在系统设置中开启通知访问", "Enable notification access in system settings"), Toast.LENGTH_LONG).show()
                }
            }
        }
        dialog.getButton(AlertDialog.BUTTON_NEUTRAL)?.setOnClickListener {
            val permissions = runtimePermissions()
            if (permissions.isEmpty()) it.isEnabled = false
            else activity.requestPermissions(permissions.toTypedArray(), requestCode)
        }
    }
}
