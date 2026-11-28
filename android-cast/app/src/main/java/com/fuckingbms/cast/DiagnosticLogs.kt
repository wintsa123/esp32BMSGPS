package com.fuckingbms.cast

import android.app.Activity
import android.bluetooth.BluetoothManager
import android.content.ClipData
import android.content.Context
import android.content.Intent
import android.os.Build
import org.json.JSONObject
import java.io.File
import java.time.Instant
import java.time.ZoneOffset
import java.time.format.DateTimeFormatter

internal object DiagnosticLogs {
    private val timestamp = DateTimeFormatter.ofPattern("uuuuMMdd-HHmmss-SSS").withZone(ZoneOffset.UTC)
    private val fileName = Regex("bms-diagnostics-[0-9]{8}-[0-9]{6}-[0-9]{3}\\.txt")
    private val secret = Regex("(?i)(password|passphrase|token|authorization|api[_-]?key|securityJsCode|ssid|psk)\\s*[:=]")
    private val safeVersion = Regex("[A-Za-z0-9._+-]{1,64}")
    private val ownLogTags = listOf("CastService:I", "CompanionSync:I", "CompanionRiding:W", "AndroidRuntime:E")

    fun directory(activity: android.content.Context) = File(activity.cacheDir, "diagnostics")

    fun resolve(context: android.content.Context, name: String): File? {
        if (!fileName.matches(name)) return null
        val root = directory(context).canonicalFile
        return File(root, name).canonicalFile.takeIf { it.parentFile == root && it.isFile }
    }

    fun create(activity: Activity, panel: JSONObject, bleState: DeviceBleState): File {
        val now = Instant.now()
        val root = directory(activity).apply { mkdirs() }
        val file = File(root, "bms-diagnostics-${timestamp.format(now)}.txt")
        file.bufferedWriter().use { report ->
            report.appendLine("ESP32 BMS diagnostics")
            report.appendLine("UTC: $now")
            report.appendLine("Android: API ${Build.VERSION.SDK_INT}")
            val app = activity.packageManager.getPackageInfo(activity.packageName, 0)
            report.appendLine("APK: ${app.versionName} (${app.longVersionCode})")
            report.appendLine("Web: ${panel.optString("web").takeIf(safeVersion::matches) ?: "unavailable"}")
            report.appendLine("Firmware: ${panel.optString("firmware").takeIf(safeVersion::matches) ?: "unavailable"}")
            report.appendLine("Panel transport: ${panel.optString("transport").takeIf { it in listOf("http", "ble") } ?: "unavailable"}")
            report.appendLine("Panel connected: ${panel.optBoolean("connected")}")
            if (panel.opt("hotspot") is Boolean) report.appendLine("Panel hotspot: ${panel.optBoolean("hotspot")}")
            val blePermission = DeviceBleSession.hasPermissions(activity)
            val adapterEnabled = if (blePermission) runCatching {
                activity.getSystemService(BluetoothManager::class.java)?.adapter?.isEnabled
            }.getOrNull() else null
            val savedPanel = !activity.getSharedPreferences("ble", Context.MODE_PRIVATE)
                .getString("last_mac", null).isNullOrBlank()
            report.appendLine("Native panel Bluetooth: ${bleState.name}")
            report.appendLine("Bluetooth permission granted: $blePermission")
            report.appendLine("Bluetooth adapter enabled: ${adapterEnabled ?: "unavailable"}")
            report.appendLine("Saved panel Bluetooth: $savedPanel")
            report.appendLine("Cast state: ${CastService.currentState}")
            val bleEvents = DiagnosticBleTrace.snapshot()
            if (bleEvents.isNotEmpty()) {
                report.appendLine()
                report.appendLine("Recent native panel Bluetooth states (UTC)")
                for ((time, state) in bleEvents) report.appendLine("$time ${state.name}")
            }
            report.appendLine()
            report.appendLine("Recent app logs")
            val count = runCatching {
                val process = ProcessBuilder(listOf("logcat", "-d", "-t", "300", "-v", "threadtime", "-s") + ownLogTags)
                    .redirectErrorStream(true)
                    .start()
                try {
                    process.inputStream.bufferedReader().useLines { lines ->
                        lines.filter { it.length <= 4096 && !secret.containsMatchIn(it) }
                            .filter { line -> ownLogTags.any { line.contains(" ${it.substringBefore(':')}: ") } }
                            .take(250)
                            .onEach { report.appendLine(it) }
                            .count()
                    }
                } finally {
                    process.destroy()
                }
            }.getOrDefault(0)
            if (count == 0) report.appendLine("No recent app logs available.")
        }
        return file
    }

    fun share(activity: Activity, file: File, chinese: Boolean) {
        val uri = android.net.Uri.Builder().scheme("content").authority("${activity.packageName}.diagnostics")
            .appendPath(file.name).build()
        val send = Intent(Intent.ACTION_SEND).apply {
            type = "text/plain"
            putExtra(Intent.EXTRA_STREAM, uri)
            clipData = ClipData.newUri(activity.contentResolver, file.name, uri)
            addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
        }
        activity.startActivity(Intent.createChooser(send, if (chinese) "导出诊断日志" else "Export diagnostic logs"))
    }
}
