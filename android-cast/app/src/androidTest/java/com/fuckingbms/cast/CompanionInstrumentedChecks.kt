package com.fuckingbms.cast

import android.app.Activity
import android.app.Instrumentation
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.content.Context
import android.content.Intent
import android.graphics.Bitmap
import android.media.MediaMetadata
import android.media.session.MediaSession
import android.media.session.PlaybackState
import android.os.Bundle
import android.os.SystemClock
import org.json.JSONObject
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder

/** No provider key or network calls: exercise Android fonts, media sessions, and the actual wire encoder. */
class CompanionInstrumentedChecks : Instrumentation() {
    private var checkName: String? = null
    override fun onCreate(arguments: Bundle?) { super.onCreate(arguments); checkName=arguments?.getString("check"); start() }
    override fun onStart() {
        if (checkName == "ble-restore") {
            try {
                checkDashboardBleRestore()
                finish(Activity.RESULT_OK, Bundle().apply { putString("stream", "Dashboard BLE restoration and redacted state export passed with companion sync disabled\n") })
            } catch (error: Throwable) {
                finish(Activity.RESULT_CANCELED, Bundle().apply { putString("stream", error.stackTraceToString()) })
            }
            return
        }
        if (checkName == "themed-pages") {
            try {
                CompanionPageChecks.run(this)
                finish(Activity.RESULT_OK, Bundle().apply { putString("stream", "Dashboard light, dark and legacy companion entry points passed\n") })
            } catch (error: Throwable) {
                finish(Activity.RESULT_CANCELED, Bundle().apply { putString("stream", error.stackTraceToString()) })
            }
            return
        }
        if (checkName == "connected-media") {
            try {
                checkConnectedMedia()
                finish(Activity.RESULT_OK,Bundle().apply { putString("stream","APK automatically opened the real device music page, with live Wi-Fi playback and pause\n") })
            } catch (error: Throwable) {
                finish(Activity.RESULT_CANCELED,Bundle().apply { putString("stream",error.stackTraceToString()) })
            }
            return
        }
        if (checkName == "riding" || checkName == "riding-tiles") {
            try {
                CompanionRidingChecks.run(this, requireBasemap = checkName == "riding-tiles")
                finish(Activity.RESULT_OK,Bundle().apply { putString("stream","Default Amap riding, geocoding, route conversion, and cancellation checks passed\n") })
            } catch (error: Throwable) {
                finish(Activity.RESULT_CANCELED,Bundle().apply { putString("stream",error.stackTraceToString()) })
            }
            return
        }
        var session: MediaSession? = null
        try {
            val output=File(targetContext.filesDir,"companion-checks").apply { mkdirs() }
            runOnMainSync {
                session=MediaSession(targetContext,"companion-check").apply {
                    setMetadata(MediaMetadata.Builder().putString(MediaMetadata.METADATA_KEY_TITLE,"测试歌曲 · 向前")
                        .putString(MediaMetadata.METADATA_KEY_ARTIST,"演示歌手")
                        .putString("android.media.metadata.LYRICS","[00:00]一路向前\n[00:01]下一段路，也有新的风景").build())
                    setPlaybackState(PlaybackState.Builder().setState(PlaybackState.STATE_PLAYING,1500,0f).build())
                    isActive=true
                }
            }
            var music=CompanionMusic.State()
            repeat(30) {
                if (music.title.isBlank()) { SystemClock.sleep(100); music=CompanionMusic.refresh(targetContext) }
            }
            check(music.artist == "演示歌手" && music.line == "下一段路，也有新的风景") { "MediaSession / lyrics unavailable; enable notification access for the test app" }
            fun save(name: String,slot: Int,bitmap: Bitmap) {
                File(output,"$name.png").outputStream().use { bitmap.compress(Bitmap.CompressFormat.PNG,100,it) }
                val pixels=IntArray(bitmap.width*bitmap.height)
                bitmap.getPixels(pixels,0,bitmap.width,0,0,bitmap.width,bitmap.height)
                val encoded=CompanionFrame.encode(pixels)
                val header=ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN).putShort(bitmap.width.toShort())
                    .putShort(bitmap.height.toShort()).put(slot.toByte()).array()
                File(output,"$name.frame").writeBytes(header+encoded)
                check(encoded.size < pixels.size) { "Frame compression ineffective" }
                bitmap.recycle()
            }
            save("music-320x480",0,CompanionFrame.music(320,360,music))
            save("music-480x320",0,CompanionFrame.music(480,200,music))
            val points=listOf(NavPoint(31.2304,121.4737),NavPoint(31.232,121.4737),NavPoint(31.232,121.477))
            val nav=LocalNavigator(NavRoute(points,listOf(NavStep(1,"右转进入测试路","测试路"),NavStep(2,"到达演示终点","测试路")),150,"演示终点"))
            val progress=nav.update(points[0],5f,1000)
            save("navigation-320x480",1,CompanionNavigationFrame.render(targetContext,320,480,nav,progress))
            save("navigation-480x320",1,CompanionNavigationFrame.render(targetContext,480,320,nav,progress))
            verifyMusicNotification(checkNotNull(session))
            startActivitySync(Intent(targetContext,CompanionActivity::class.java).putExtra("page","music").addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
            SystemClock.sleep(1000)
            check(CompanionService.isRunning()) { "Background sync did not start" }
            uiAutomation.takeScreenshot()?.let { shot -> File(output,"android-music-demo.png").outputStream().use { shot.compress(Bitmap.CompressFormat.PNG,100,it) }; shot.recycle() }
            targetContext.startActivity(Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_HOME).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
            SystemClock.sleep(1200)
            check(CompanionService.isRunning()) { "Background sync stopped on Home" }
            finish(Activity.RESULT_OK,Bundle().apply { putString("stream","MediaSession, media notifications, playback transitions, timed lyrics, RLE4, and background sync passed\n") })
        } catch (e: Throwable) {
            finish(Activity.RESULT_CANCELED,Bundle().apply { putString("stream",e.stackTraceToString()) })
        } finally { runOnMainSync { session?.release() } }
    }

    private fun checkDashboardBleRestore() {
        check(DeviceBleSession.hasPermissions(targetContext)) { "Grant runtime BLE permissions before this check" }
        val companion = targetContext.getSharedPreferences("companion", Context.MODE_PRIVATE)
        val ble = targetContext.getSharedPreferences("ble", Context.MODE_PRIVATE)
        val previousEnabled = companion.getBoolean("enabled", true).takeIf { companion.contains("enabled") }
        val previousAddress = ble.getString("last_mac", null)
        val testAddress = "02:1A:3B:4C:5D:GG"
        companion.edit().putBoolean("enabled", false).commit()
        try {
            fun assertDashboardState(expected: DeviceBleState, inspect: (Activity) -> Unit = {}) {
                val dashboard = startActivitySync(Intent(targetContext, DashboardActivity::class.java)
                    .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
                try {
                    waitForIdleSync()
                    lateinit var state: DeviceBleState
                    runOnMainSync { state = CompanionLink.session(targetContext).state }
                    check(!CompanionService.isRunning()) { "Companion sync should remain stopped" }
                    check(state == expected) { "Expected dashboard BLE $expected, got $state" }
                    inspect(dashboard)
                } finally {
                    runOnMainSync { dashboard.finish() }
                    waitForIdleSync()
                }
            }
            ble.edit().remove("last_mac").commit()
            assertDashboardState(DeviceBleState.DISCONNECTED)
            // A malformed saved address fails synchronously without any radio scan or GATT request.
            ble.edit().putString("last_mac", testAddress).commit()
            assertDashboardState(DeviceBleState.ERROR) { dashboard ->
                val panel = JSONObject().put("transport", "http").put("connected", false)
                val report = DiagnosticLogs.create(dashboard, panel, DeviceBleState.ERROR)
                check(DiagnosticLogs.resolve(dashboard, report.name) == report.canonicalFile) { "Report is outside the diagnostic cache" }
                val lines = report.readLines()
                check("Native panel Bluetooth: ERROR" in lines) { "Native BLE state missing from report" }
                check("Saved panel Bluetooth: true" in lines) { "Saved BLE state missing from report" }
                val history = lines.dropWhile { it != "Recent native panel Bluetooth states (UTC)" }.drop(1)
                    .takeWhile { it.isNotBlank() }
                check(history.any { it.endsWith(" ERROR") }) { "BLE transition history missing from report" }
                check(lines.none { it.contains(testAddress, ignoreCase = true) }) { "Report exposed the test address" }
            }
        } finally {
            ble.edit().putString("last_mac", previousAddress).commit()
            companion.edit().apply {
                if (previousEnabled == null) remove("enabled") else putBoolean("enabled", previousEnabled)
            }.commit()
        }
    }

    private fun checkConnectedMedia() {
        val activity = startActivitySync(Intent(targetContext,CompanionActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
        var fixture: MediaSession? = null
        try {
            val host = checkNotNull(targetContext.getSharedPreferences("companion", android.content.Context.MODE_PRIVATE)
                .getString("wifi_host",null)) { "Connect to the board over Wi-Fi before this check" }
            val transport = DeviceApi.httpTransport(host)
            fun displayPage() = JSONObject(transport.request("GET","/api/companion",null)).getInt("page")
            check(displayPage() == -1) { "Start the board on its dashboard before this check" }
            runOnMainSync {
                fixture = MediaSession(targetContext,"companion-wifi-e2e").apply {
                    setMetadata(MediaMetadata.Builder().putString(MediaMetadata.METADATA_KEY_TITLE,"长路 · 实板测试")
                        .putString(MediaMetadata.METADATA_KEY_ARTIST,"测试歌手")
                        .putString("android.media.metadata.LYRICS","[00:00]第一句歌词\n[00:03]暂停时的歌词").build())
                    setPlaybackState(PlaybackState.Builder().setState(PlaybackState.STATE_PLAYING,1000,0f).build())
                    isActive=true
                }
            }
            awaitMusic("Live playback and first lyric",18000) {
                it.title == "长路 · 实板测试" && it.line == "第一句歌词" && it.playback == CompanionMusic.Playback.PLAYING
            }
            val deadline = SystemClock.elapsedRealtime() + 15_000
            while (displayPage() != 0) {
                check(SystemClock.elapsedRealtime() < deadline) { "Automatic playback did not select the board music page" }
                SystemClock.sleep(250)
            }
            check(CompanionService.linkStatus.startsWith("Wi-Fi")) { CompanionService.linkStatus }
            SystemClock.sleep(4000)
            runOnMainSync { fixture?.setPlaybackState(PlaybackState.Builder().setState(PlaybackState.STATE_PAUSED,3100,0f).build()) }
            awaitMusic("Live pause and later lyric") { it.line == "暂停时的歌词" && it.playback == CompanionMusic.Playback.PAUSED }
            SystemClock.sleep(4000)
            check(CompanionService.linkStatus.startsWith("Wi-Fi")) { CompanionService.linkStatus }
        } finally {
            runOnMainSync { fixture?.release(); activity.finish() }
        }
    }

    private fun awaitMusic(description: String, timeoutMs: Long = 5000, expected: (CompanionMusic.State) -> Boolean): CompanionMusic.State {
        var state = CompanionMusic.State()
        val deadline = SystemClock.elapsedRealtime() + timeoutMs
        while (SystemClock.elapsedRealtime() < deadline) {
            runOnMainSync { state = CompanionMusic.refresh(targetContext) }
            if (expected(state)) return state
            SystemClock.sleep(100)
        }
        error("$description. Last state: $state")
    }

    private fun verifyMusicNotification(session: MediaSession) {
        val manager = targetContext.getSystemService(NotificationManager::class.java)
        val channel = "companion-music-test"
        manager.createNotificationChannel(NotificationChannel(channel,"Companion music test",NotificationManager.IMPORTANCE_LOW))
        fun media(title: String, artist: String) = Notification.Builder(targetContext,channel)
            .setSmallIcon(android.R.drawable.ic_media_play).setContentTitle(title).setContentText(artist)
            .setStyle(Notification.MediaStyle().setMediaSession(session.sessionToken)).build()
        fun lyric(title: String, text: String) = Notification.Builder(targetContext,channel)
            .setSmallIcon(android.R.drawable.ic_media_play).setContentTitle(title)
            .addExtras(Bundle().apply { putCharSequence("lyrics",text) }).build()

        try {
            runOnMainSync {
                session.setMetadata(MediaMetadata.Builder().build())
                session.setPlaybackState(PlaybackState.Builder().setState(PlaybackState.STATE_PLAYING,1600,0f).build())
                manager.notify(501,media("通知歌名","通知歌手"))
                manager.notify(502,lyric("通知歌名","[00:01]来自媒体通知的歌词\n[00:03]跳转后显示这一句"))
            }
            // Instrumentation restarts the target process. Android can defer rebinding its listener.
            val playing = awaitMusic("MediaStyle title, artist and separate timed lyrics must sync",18000) {
                it.title == "通知歌名" && it.artist == "通知歌手" && it.line == "来自媒体通知的歌词" && it.playback == CompanionMusic.Playback.PLAYING
            }
            runOnMainSync {
                manager.notify(503,Notification.Builder(targetContext,channel).setSmallIcon(android.R.drawable.ic_media_play)
                    .setContentTitle("同应用的普通通知").setContentText("这段正文不是歌词").build())
                session.setPlaybackState(PlaybackState.Builder().setState(PlaybackState.STATE_PAUSED,3400,0f).build())
            }
            val paused = awaitMusic("Pause and seek must update while an unrelated notification stays posted") {
                it.title == playing.title && it.line == "跳转后显示这一句" && it.playback == CompanionMusic.Playback.PAUSED && it.positionMs == 3400L
            }
            runOnMainSync {
                manager.cancel(503)
                session.setPlaybackState(PlaybackState.Builder().setState(PlaybackState.STATE_PAUSED,3900,0f).build())
            }
            awaitMusic("Removing an unrelated notification must preserve lyric and media entries") { it == paused.copy(positionMs=3900) }
            val playingFrame = musicFrame(playing)
            val compactFrame = musicFrame(playing, overBle = true)
            check((compactFrame.size + 127) / 128 < (playingFrame.size + 127) / 128) {
                "A representative music frame must use fewer BLE requests"
            }
            android.util.Log.i("CompanionFrameCheck", "Portrait RLE4 full=${playingFrame.size}, BLE=${compactFrame.size}")
            val fullLandscape = musicFrame(playing, width = 480, height = 200)
            val compactLandscape = musicFrame(playing, overBle = true, width = 480, height = 200)
            check((compactLandscape.size + 127) / 128 < (fullLandscape.size + 127) / 128)
            android.util.Log.i("CompanionFrameCheck", "Landscape RLE4 full=${fullLandscape.size}, BLE=${compactLandscape.size}")
            val pausedFrame = musicFrame(paused)
            check(!playingFrame.contentEquals(pausedFrame)) { "New lyric and playback status must redraw the wire frame" }
            val statusOnlyFrame = musicFrame(playing.copy(playback=CompanionMusic.Playback.PAUSED))
            check(!playingFrame.contentEquals(statusOnlyFrame)) { "A playback-only change must redraw the wire frame" }

            runOnMainSync {
                session.setMetadata(MediaMetadata.Builder().putString(MediaMetadata.METADATA_KEY_DISPLAY_TITLE,"新歌曲")
                    .putString(MediaMetadata.METADATA_KEY_DISPLAY_SUBTITLE,"新歌手").build())
                session.setPlaybackState(PlaybackState.Builder().setState(PlaybackState.STATE_BUFFERING,0,0f).build())
            }
            awaitMusic("Display metadata must supersede the previous notification and discard its lyrics") {
                it.title == "新歌曲" && it.artist == "新歌手" && it.line.isEmpty() && it.playback == CompanionMusic.Playback.BUFFERING
            }
            fun flyme(title: String, flags: Int) = Notification.Builder(targetContext, channel)
                .setSmallIcon(android.R.drawable.ic_media_play).setContentTitle(title).setContentText("新歌手")
                .setStyle(Notification.MediaStyle().setMediaSession(session.sessionToken))
                .setTicker("播放器自动提供的歌词").build().apply { this.flags = this.flags or flags }
            runOnMainSync { manager.notify(504, flyme("上一首歌", 0x3000000)) }
            SystemClock.sleep(300)
            awaitMusic("A lyric notification for the previous track must be ignored") { it.title == "新歌曲" && it.line.isEmpty() }
            runOnMainSync { manager.notify(504, flyme("新歌曲", 0x1000000)) }
            SystemClock.sleep(300)
            awaitMusic("A notification without both lyric flags must be ignored") { it.title == "新歌曲" && it.line.isEmpty() }
            runOnMainSync { manager.notify(504, flyme("新歌曲", 0x3000000)) }
            awaitMusic("A matching tagged media notification must supply the live lyric") { it.line == "播放器自动提供的歌词" }
            runOnMainSync { session.setPlaybackState(PlaybackState.Builder().setState(PlaybackState.STATE_STOPPED,0,0f).build()) }
            awaitMusic("Stopped must not be shown as paused") { it.title == "新歌曲" && it.playback == CompanionMusic.Playback.STOPPED }
        } finally {
            manager.cancel(501)
            manager.cancel(502)
            manager.cancel(503)
            manager.cancel(504)
        }
    }

    private fun musicFrame(state: CompanionMusic.State, overBle: Boolean = false, width: Int = 320, height: Int = 360): ByteArray {
        val operations = mutableListOf<JSONObject>()
        val device = DeviceTransport { method, uri, body ->
            check(method == "POST" && uri == "/api/companion" && body != null && body.getInt("slot") == 0)
            operations += body
            ""
        }
        val bitmap = CompanionFrame.music(width, height, state, overBle)
        val bytes = try {
            CompanionFrame.send(device, 0, bitmap, { false }, musicPlayback = state.playback)
        } finally { bitmap.recycle() }
        val begin = operations.first()
        val expectedWidth = if (overBle) width * 3 / 4 else width
        val expectedHeight = if (overBle) height * 3 / 4 else height
        check(begin.getString("op") == "begin" && begin.getInt("width") == expectedWidth && begin.getInt("height") == expectedHeight)
        val commit = operations.last()
        check(commit.getString("op") == "commit" && commit.getInt("frame") == begin.getInt("frame"))
        when (state.playback) {
            CompanionMusic.Playback.PLAYING -> check(commit.getBoolean("playing"))
            CompanionMusic.Playback.PAUSED, CompanionMusic.Playback.STOPPED -> check(!commit.getBoolean("playing"))
            else -> check(!commit.has("playing"))
        }
        val hex = buildString {
            for (chunk in operations.drop(1).dropLast(1)) {
                check(chunk.getString("op") == "chunk" && chunk.getInt("frame") == begin.getInt("frame"))
                check(chunk.getInt("offset") * 2 == length)
                val data = chunk.getString("data")
                check(data.length in 2..256)
                append(data)
            }
        }
        check(bytes > 0 && hex.length == bytes * 2)
        return hex.chunked(2).map { it.toInt(16).toByte() }.toByteArray()
    }
}
