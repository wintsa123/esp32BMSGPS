package com.fuckingbms.cast

import android.app.Instrumentation
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.content.Context
import android.content.Intent
import android.media.MediaMetadata
import android.media.session.MediaController
import android.media.session.MediaSession
import android.media.session.PlaybackState
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.view.KeyEvent
import org.json.JSONObject
import java.io.ByteArrayOutputStream
import java.io.DataInputStream
import java.net.InetAddress
import java.net.ServerSocket
import java.net.SocketException
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicInteger
import kotlin.concurrent.thread

internal object CompanionMusicFrameChecks {
    private const val WIDTH = 480
    private const val HEIGHT = 200
    private val rows = CompanionMusicRows
    private val fields = CompanionMusicRows.Field.entries

    fun run(instrumentation: Instrumentation, useHid: Boolean) {
        checkLayout()
        checkReplacement(instrumentation, useHid)
    }

    fun checkMediaRows(playing: CompanionMusic.State, paused: CompanionMusic.State) {
        for ((width, height) in listOf(320 to 360, WIDTH to HEIGHT)) {
            val track = rows.nextTrack()
            val playingCode = rows.playbackCode(playing.playback)
            val pausedCode = rows.playbackCode(paused.playback)
            check(MusicPacket.parse(rows.start(track, playingCode)).let { it.op == 0 && it.field == 2 && it.track == track })
            check(MusicPacket.parse(rows.commit(track)).let { it.op == 2 && it.field == 0 && it.track == track })
            val title = row(track, fields[0], playing.title, width, height)
            val artist = row(track, fields[1], playing.artist, width, height)
            val lyric = row(track, fields[2], playing.line, width, height)
            val later = row(track, fields[2], paused.line, width, height)
            check(!lyric.pixels.contentEquals(later.pixels)) { "Seeking must produce a different lyric row" }
            check(title.packets + artist.packets + lyric.packets + 2 > later.packets) { "A lyric update sends fewer packets than a track" }
            check(MusicPacket.parse(rows.playback(track, pausedCode)).let { it.op == 3 && it.field == 1 && it.track == track })
            check(row(track, fields[2], "", width, height).let { it.packets == 1 && it.pixels.isEmpty() })
        }
    }

    private fun checkLayout() {
        val viewport = 420
        val title = "这是用于验证往返滚动的完整中文歌名".repeat(3) + "尾音"
        val short = row(1, fields[0], "长路依然")
        val marquee = row(1, fields[0], title)
        check(short.width == viewport && short.height == 38 && 7.toByte() in short.pixels)
        check(marquee.width in (viewport + 1)..2048 && marquee.width % 2 == 0 && marquee.height == 38)
        check(marquee.packets > 1) { "The long title must exercise binary fragmentation" }
        check((marquee.width - 60 until marquee.width).any { x ->
            (0 until marquee.height).any { y -> marquee.pixels[y * marquee.width + x] != 0.toByte() }
        }) { "Long title strip omitted its final glyphs" }
        val artist = row(1, fields[1], "演示歌手")
        check(artist.width == viewport && artist.height == 38 && 5.toByte() in artist.pixels)
        val lyric = row(1, fields[2], "江水向东流，山川有回声。".repeat(2))
        check(lyric.width == viewport && lyric.height == 68 && 8.toByte() in lyric.pixels)
        val twoLines = row(1, fields[2], "江水向东流\n山川有回声")
        check(twoLines.pixels.copyOfRange(0, viewport * 28).any { it == 8.toByte() } &&
            twoLines.pixels.copyOfRange(viewport * 40, twoLines.pixels.size).any { it == 8.toByte() }) {
            "Both lyric lines must fit the viewport"
        }
        val missing = String(Character.toChars(0x10ffff))
        check(row(1, fields[2], "歌词$missing").pixels.contentEquals(row(1, fields[2], "歌词\uFFFD").pixels)) {
            "A missing character must rasterize as the replacement glyph"
        }
        check(!lyric.pixels.contentEquals(row(1, fields[2], "海阔天空，听另一段旋律").pixels)) {
            "Different Chinese lyrics must produce different row bitmaps"
        }
        val preview = CompanionFrame.music(WIDTH, HEIGHT, CompanionMusic.State("长路依然", "演示歌手", "山川有回声"))
        try {
            check((0 until WIDTH).any { preview.getPixel(it, 108) == CompanionFrame.palette[2] }) { "Music preview divider missing" }
            check((102 until 108).none { y -> (0 until WIDTH).any { x -> preview.getPixel(x, y) == CompanionFrame.palette[5] } }) {
                "Preview artist overlaps divider"
            }
        } finally {
            preview.recycle()
        }
    }

    private fun row(track: Int, field: CompanionMusicRows.Field, text: String, width: Int = WIDTH, height: Int = HEIGHT): RenderedRow {
        val row = IncomingRow()
        rows.writeRow(track, field, width, height, text) { request ->
            val packet = MusicPacket.parse(request)
            check(packet.op == 1 && packet.track == track && packet.field == field.wire)
            row.add(packet)
        }
        val rendered = checkNotNull(row.result)
        if (text.isNotBlank()) {
            check(rendered.height == field.height(height))
            val viewport = rows.viewportWidth(width)
            check(if (field == CompanionMusicRows.Field.TITLE) rendered.width >= viewport else rendered.width == viewport)
        }
        return rendered
    }

    private fun checkReplacement(instrumentation: Instrumentation, useHid: Boolean) {
        val context = instrumentation.targetContext
        val prefs = context.getSharedPreferences("companion", Context.MODE_PRIVATE)
        val oldHost = prefs.getString("wifi_host", null)
        val oldAction = prefs.getString("last_action", null)
        val handler = Handler(Looper.getMainLooper())
        val calls = AtomicInteger()
        val expected = CompanionMusic.State("手机切歌", "演示歌手", "最终是一句中文歌词", CompanionMusic.Playback.PLAYING)
        val manager = context.getSystemService(NotificationManager::class.java)
        val channel = "companion-replacement-test"
        val currentNoticeId = 510
        val previousNoticeId = 511
        val service = Intent(context, CompanionService::class.java)
        lateinit var session: MediaSession
        fun publish(state: CompanionMusic.State, id: String, includeLyrics: Boolean = true) {
            val metadata = MediaMetadata.Builder().putString(MediaMetadata.METADATA_KEY_TITLE, state.title)
                .putString(MediaMetadata.METADATA_KEY_ARTIST, state.artist).putString(MediaMetadata.METADATA_KEY_MEDIA_ID, id)
            if (includeLyrics) metadata.putString("android.media.metadata.LYRICS", "[00:00]${state.line}")
            session.setMetadata(metadata.build())
        }
        fun notifyLyric(state: CompanionMusic.State, id: Int) {
            val notice = Notification.Builder(context, channel).setSmallIcon(android.R.drawable.ic_media_play)
                .setContentTitle(state.title).setStyle(Notification.MediaStyle().setMediaSession(session.sessionToken))
                .setTicker(state.line).build().apply { flags = flags or 0x3000000 }
            manager.notify(id, notice)
        }
        val stale = expected.copy(title = "面板切歌", line = "已经过时的歌词")
        instrumentation.runOnMainSync {
            manager.createNotificationChannel(NotificationChannel(channel, "Music frame check", NotificationManager.IMPORTANCE_LOW))
            session = MediaSession(context, "companion-replacement").apply {
                setCallback(object : MediaSession.Callback() {
                    override fun onSkipToNext() {
                        calls.incrementAndGet()
                        publish(stale, "panel")
                        handler.postDelayed({
                            publish(expected, "phone", includeLyrics = false)
                            notifyLyric(expected, currentNoticeId)
                            // 旧歌曲通知晚于手机切歌到达，仍必须匹配当前曲名。
                            notifyLyric(stale, previousNoticeId)
                        }, 20L)
                    }
                }, handler)
                setPlaybackState(PlaybackState.Builder().setActions(PlaybackState.ACTION_SKIP_TO_NEXT)
                    .setState(PlaybackState.STATE_PLAYING, 0L, 0f).build())
                isActive = true
            }
            publish(expected.copy(title = "这是用于验证往返滚动的完整中文歌名".repeat(3) + "尾音"), "original")
        }
        try {
            check(CompanionMusic.hasAccess(context)) { "Grant the notification listener access before running this check" }
            TestPanel(useHid) {
                // 模拟系统把 HID 媒体键交给当前播放器。
                val controller = MediaController(context, session.sessionToken)
                check(controller.dispatchMediaButtonEvent(KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_MEDIA_NEXT)))
                controller.dispatchMediaButtonEvent(KeyEvent(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_MEDIA_NEXT))
            }.use { panel ->
                check(prefs.edit().putString("wifi_host", "127.0.0.1:${panel.port}").remove("last_action").commit())
                instrumentation.runOnMainSync { context.startForegroundService(service) }
                val expectedRows = listOf(expected.title, expected.artist, expected.line).mapIndexed { field, text ->
                    row(1, fields[field], text)
                }
                val final = panel.await("the final phone track and lyric") { snapshot ->
                    snapshot.playback == 2 && expectedRows.indices.all { field ->
                        snapshot.rows[field]?.pixels?.contentEquals(expectedRows[field].pixels) == true
                    }
                }
                check(calls.get() == 1) { "Expected one panel skip, saw ${calls.get()}" }
                check(panel.acked != useHid) { "Only the Companion action should receive an acknowledgement" }
                check(!panel.oldCommitted) { "The interrupted track must never commit" }
                check(panel.maxPayloadBytes == 494) { "Wi-Fi did not send a full binary payload" }
                val commits = panel.commits
                val nextLine = "同一首歌的下一句歌词"
                instrumentation.runOnMainSync { notifyLyric(expected.copy(line = nextLine), currentNoticeId) }
                val next = row(1, fields[2], nextLine)
                panel.await("a lyric update for the committed track") { snapshot ->
                    snapshot.id == final.id && snapshot.rows[2]?.pixels?.contentEquals(next.pixels) == true
                }
                instrumentation.runOnMainSync {
                    session.setPlaybackState(PlaybackState.Builder().setActions(PlaybackState.ACTION_SKIP_TO_NEXT)
                        .setState(PlaybackState.STATE_PAUSED, 0L, 0f).build())
                }
                panel.await("a playback update for the committed track") { snapshot ->
                    snapshot.id == final.id && snapshot.playback == 1 && snapshot.rows[2]?.pixels?.contentEquals(next.pixels) == true
                }
                check(panel.commits == commits) { "Lyric and playback updates must reuse the committed track" }

            }
        } finally {
            instrumentation.runOnMainSync {
                context.stopService(service)
                session.release()
                manager.cancel(currentNoticeId)
                manager.cancel(previousNoticeId)
            }
            prefs.edit().putString("wifi_host", oldHost).putString("last_action", oldAction).commit()
        }
    }

    private data class MusicPacket(
        val op: Int, val field: Int, val track: Int, val width: Int, val height: Int, val offset: Int, val payload: ByteArray,
    ) {
        companion object {
            fun parse(bytes: ByteArray): MusicPacket {
                check(bytes.size in 14..508)
                val input = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN)
                val packet = MusicPacket(input.get().toInt(), input.get().toInt(), input.int,
                    input.short.toInt() and 0xffff, input.short.toInt() and 0xffff, input.int,
                    ByteArray(input.remaining()).also { input.get(it) })
                check(packet.track != 0)
                if (packet.op == 1) {
                    check(packet.field in 0..2 && packet.offset >= 0)
                    if (packet.payload.isEmpty()) check(packet.width == 0 && packet.height == 0 && packet.offset == 0)
                    else check(packet.width in 2..4096 && packet.width % 2 == 0 && packet.height > 0 &&
                        packet.width * packet.height <= 153600)
                } else {
                    check(packet.width == 0 && packet.height == 0 && packet.offset == 0 && packet.payload.isEmpty())
                    when (packet.op) {
                        0, 3 -> check(packet.field in 0..2)
                        2 -> check(packet.field == 0)
                        else -> error("Invalid music operation ${packet.op}")
                    }
                }
                return packet
            }
        }
    }

    private data class RenderedRow(val width: Int, val height: Int, val pixels: ByteArray, val packets: Int)

    private class IncomingRow {
        private val encoded = ByteArrayOutputStream()
        private var dimensions: Pair<Int, Int>? = null
        private var packets = 0
        var result: RenderedRow? = null; private set

        fun add(packet: MusicPacket) {
            check(result == null && packet.offset == encoded.size())
            val size = packet.width to packet.height
            if (dimensions == null) dimensions = size else check(dimensions == size)
            packets++
            encoded.write(packet.payload)
            val pixels = ByteArray(packet.width * packet.height)
            val bytes = encoded.toByteArray()
            var offset = 0
            var written = 0
            // An extended RLE4 run may straddle packet boundaries.
            while (offset < bytes.size) {
                val header = bytes[offset++].toInt() and 0xff
                val run = if (header shr 4 == 15) {
                    if (bytes.size - offset < 2) return
                    val count = (bytes[offset].toInt() and 0xff) or ((bytes[offset + 1].toInt() and 0xff) shl 8)
                    offset += 2
                    check(count >= 16)
                    count
                } else (header shr 4) + 1
                check(written + run <= pixels.size)
                pixels.fill((header and 15).toByte(), written, written + run)
                written += run
            }
            if (written == pixels.size) result = RenderedRow(packet.width, packet.height, pixels, packets)
        }
    }

    private class TestPanel(private val useHid: Boolean, private val sendMediaKey: () -> Unit) : AutoCloseable {
        data class Snapshot(val id: Int, val playback: Int, val rows: Map<Int, RenderedRow>)
        private class Track(val id: Int, var playback: Int) {
            val pending = mutableMapOf<Int, IncomingRow>()
            val rows = mutableMapOf<Int, RenderedRow>()
        }

        private val server = ServerSocket(0, 8, InetAddress.getByName("127.0.0.1"))
        private var actionPending = false
        private var staged: Track? = null
        private var shown: Track? = null
        private var originalTrack = 0
        private var interrupted = false
        val port = server.localPort
        val updates = LinkedBlockingQueue<Snapshot>()
        @Volatile var acked = false; private set
        @Volatile var oldCommitted = false; private set
        @Volatile var maxPayloadBytes = 0; private set
        @Volatile var commits = 0; private set
        @Volatile var failure: Throwable? = null; private set

        private val worker = thread(isDaemon = true, name = "companion-test-panel") {
            try {
                while (!server.isClosed) {
                    server.accept().use { connection ->
                        connection.soTimeout = 4000
                        val input = DataInputStream(connection.getInputStream().buffered())
                        val request = readLine(input).split(' ')
                        check(request.size == 3)
                        val headers = readHeaders(input)
                        val length = headers["content-length"]?.toInt() ?: 0
                        check(length in 0..2048)
                        val body = ByteArray(length).also { input.readFully(it) }
                        val response = when (request[0] to request[1]) {
                            "GET" to "/api/companion" -> info()
                            "POST" to "/api/companion/music" -> {
                                check(headers["content-type"] == "application/octet-stream")
                                handleMusic(MusicPacket.parse(body))
                                ""
                            }
                            "POST" to "/api/companion" -> {
                                handleControl(JSONObject(body.toString(Charsets.UTF_8)))
                                ""
                            }
                            else -> error("Unexpected request $request")
                        }
                        val status = if (response.isEmpty()) "204 No Content" else "200 OK"
                        val output = connection.getOutputStream()
                        output.write("HTTP/1.1 $status\r\nContent-Length: ${response.length}\r\nConnection: close\r\n\r\n$response".toByteArray(Charsets.US_ASCII))
                        output.flush()
                    }
                }
            } catch (error: Throwable) {
                if (error !is SocketException || !server.isClosed) failure = error
            }
        }

        private fun readLine(input: DataInputStream): String {
            val bytes = ByteArrayOutputStream()
            do {
                val value = input.readUnsignedByte()
                if (value == '\n'.code) return bytes.toString(Charsets.US_ASCII.name()).removeSuffix("\r")
                bytes.write(value)
            } while (bytes.size() < 2048)
            error("HTTP header line too long")
        }

        private fun readHeaders(input: DataInputStream): Map<String, String> = buildMap {
            while (true) {
                val line = readLine(input)
                if (line.isEmpty()) return@buildMap
                put(line.substringBefore(':').lowercase(), line.substringAfter(':').trim())
            }
        }

        private fun info(): String {
            val action = if (actionPending && !acked) 1 else 0
            return """{"version":1,"encoding":"rle4","width":480,"height":320,"music_height":200,"page":0,"boot_id":1,"music_rows":true,"chunk_bytes":128,"http_chunk_bytes":1024,"action_id":$action,"action":${action * 3}}"""
        }

        private fun handleControl(body: JSONObject) {
            when (body.getString("op")) {
                "ack" -> {
                    check(!useHid && actionPending && body.getInt("frame") == 1)
                    acked = true
                }
                "clear" -> if (body.getInt("slot") == 0) {
                    shown = null
                    staged = null
                }
                "ping", "select" -> Unit
                else -> error("Unexpected JSON operation ${body.getString("op")}")
            }
        }

        private fun handleMusic(packet: MusicPacket) {
            when (packet.op) {
                0 -> {
                    check(shown?.id != packet.track)
                    if (originalTrack == 0) originalTrack = packet.track
                    staged = Track(packet.track, packet.field)
                }
                1 -> {
                    val track = if (packet.field == 2) shown else staged
                    check(track != null && track.id == packet.track) { "Music field ${packet.field} sent for an unexpected track" }
                    val field = fields[packet.field]
                    if (packet.payload.isNotEmpty()) {
                        check(packet.height == field.height(HEIGHT))
                        val viewport = rows.viewportWidth(WIDTH)
                        check(if (packet.field == 0) packet.width >= viewport else packet.width == viewport)
                    }
                    if (packet.offset == 0) track.pending[packet.field] = IncomingRow()
                    val row = checkNotNull(track.pending[packet.field])
                    row.add(packet)
                    row.result?.let {
                        track.pending.remove(packet.field)
                        track.rows[packet.field] = it
                        if (track === shown) emit(track)
                    }
                    maxPayloadBytes = maxOf(maxPayloadBytes, packet.payload.size)
                    if (!interrupted) {
                        check(packet.track == originalTrack && packet.field == 0 && row.result == null)
                        interrupted = true
                        if (useHid) sendMediaKey() else actionPending = true
                        // Leave time for the service to poll the action or the OS to deliver the media key.
                        SystemClock.sleep(1300)
                    }
                }
                2 -> {
                    val track = checkNotNull(staged)
                    check(track.id == packet.track && track.rows.keys == setOf(0, 1) && track.pending.isEmpty())
                    if (packet.track == originalTrack) oldCommitted = true
                    staged = null
                    shown = track
                    commits++
                    emit(track)
                }
                3 -> {
                    val track = checkNotNull(shown)
                    check(track.id == packet.track)
                    track.playback = packet.field
                    emit(track)
                }
            }
        }

        private fun emit(track: Track) {
            updates.add(Snapshot(track.id, track.playback, track.rows.toMap()))
        }

        fun await(label: String, matches: (Snapshot) -> Boolean): Snapshot {
            val deadline = SystemClock.elapsedRealtime() + 15000
            while (SystemClock.elapsedRealtime() < deadline) {
                failure?.let { throw AssertionError("Mock panel rejected a request", it) }
                val snapshot = updates.poll(200, TimeUnit.MILLISECONDS)
                if (snapshot != null && matches(snapshot)) return snapshot
            }
            error("Panel did not receive $label")
        }

        override fun close() {
            server.close()
            worker.join(5000)
        }
    }
}
