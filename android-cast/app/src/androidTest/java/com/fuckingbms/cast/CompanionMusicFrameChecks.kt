package com.fuckingbms.cast

import android.app.Instrumentation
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
import java.util.concurrent.CountDownLatch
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
        checkReplacement(instrumentation, useHid, supportsProgress = true)
        checkReplacement(instrumentation, useHid, supportsProgress = false)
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
            check(title.pixels.isNotEmpty() && artist.pixels.isNotEmpty())
            check(MusicPacket.parse(rows.playback(track, pausedCode)).let { it.op == 3 && it.field == 1 && it.track == track })
            check(MusicPacket.parse(rows.progress(track, playingCode, playing.positionMs, playing.durationMs)).let {
                it.op == 4 && it.field == playingCode && it.track == track && it.payload.size == 8
            })
            check(row(track, CompanionMusicRows.Field.ARTIST, "", width, height).let { it.packets == 1 && it.pixels.isEmpty() })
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
        val missing = String(Character.toChars(0x10ffff))
        check(row(1, fields[1], "歌手$missing").pixels.contentEquals(row(1, fields[1], "歌手\uFFFD").pixels)) {
            "A missing character must rasterize as the replacement glyph"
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

    private fun checkReplacement(instrumentation: Instrumentation, useHid: Boolean, supportsProgress: Boolean) {
        val context = instrumentation.targetContext
        val prefs = context.getSharedPreferences("companion", Context.MODE_PRIVATE)
        val oldHost = prefs.getString("wifi_host", null)
        val oldAction = prefs.getString("last_action", null)
        val handler = Handler(Looper.getMainLooper())
        val calls = AtomicInteger()
        val expected = CompanionMusic.State(
            title = "手机切歌", artist = "演示歌手", playback = CompanionMusic.Playback.PLAYING,
            durationMs = 120_000,
        )
        val stale = expected.copy(title = "面板切歌")
        val original = expected.copy(title = "这是用于验证往返滚动的完整中文歌名".repeat(3) + "尾音")
        val service = Intent(context, CompanionService::class.java)
        lateinit var session: MediaSession
        fun publish(state: CompanionMusic.State, id: String) {
            session.setMetadata(MediaMetadata.Builder().putString(MediaMetadata.METADATA_KEY_TITLE, state.title)
                .putString(MediaMetadata.METADATA_KEY_ARTIST, state.artist).putString(MediaMetadata.METADATA_KEY_MEDIA_ID, id)
                .putLong(MediaMetadata.METADATA_KEY_DURATION, state.durationMs)
                .putString("android.media.metadata.LYRICS", "[00:00]播放器提供的歌词").build())
        }
        instrumentation.runOnMainSync {
            session = MediaSession(context, "companion-replacement").apply {
                setCallback(object : MediaSession.Callback() {
                    override fun onSkipToNext() {
                        calls.incrementAndGet()
                        publish(stale, "panel")
                        handler.postDelayed({ publish(expected, "phone") }, 20L)
                    }
                }, handler)
                setPlaybackState(PlaybackState.Builder().setActions(PlaybackState.ACTION_SKIP_TO_NEXT)
                    .setState(PlaybackState.STATE_PLAYING, 10_000L, 1f).build())
                isActive = true
            }
            publish(original, "original")
        }
        try {
            check(CompanionMusic.hasAccess(context)) { "Grant the notification listener access before running this check" }
            TestPanel(useHid, supportsProgress) {
                // 模拟系统把 HID 媒体键交给当前播放器。
                val controller = MediaController(context, session.sessionToken)
                check(controller.dispatchMediaButtonEvent(KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_MEDIA_NEXT)))
                controller.dispatchMediaButtonEvent(KeyEvent(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_MEDIA_NEXT))
            }.use { panel ->
                check(prefs.edit().putString("wifi_host", "127.0.0.1:${panel.port}").remove("last_action").commit())
                instrumentation.runOnMainSync { context.startForegroundService(service) }
                panel.openMusicManually()
                val expectedRows = listOf(expected.title, expected.artist).mapIndexed { field, text ->
                    row(1, fields[field], text)
                }
                val final = panel.await("the final phone track") { snapshot ->
                    snapshot.playback == 2 &&
                        (if (supportsProgress) snapshot.durationMs == 120_000L &&
                            snapshot.positionMs in 10_000L..30_000L else snapshot.durationMs == 0L) &&
                        expectedRows.indices.all { field ->
                        snapshot.rows[field]?.pixels?.contentEquals(expectedRows[field].pixels) == true
                    }
                }
                check(calls.get() == 1) { "Expected one panel skip, saw ${calls.get()}" }
                check(panel.acked != useHid) { "Only the Companion action should receive an acknowledgement" }
                check(!panel.oldCommitted) { "The interrupted track must never commit" }
                check(panel.maxPayloadBytes == 494) { "Wi-Fi did not send a full binary payload" }
                val commits = panel.commits
                instrumentation.runOnMainSync {
                    session.setPlaybackState(PlaybackState.Builder().setActions(PlaybackState.ACTION_SKIP_TO_NEXT)
                        .setState(PlaybackState.STATE_PAUSED, 30_000L, 0f).build())
                }
                val paused = panel.await("a paused playback update") { snapshot ->
                    snapshot.id == final.id && snapshot.playback == 1 &&
                        (if (supportsProgress) snapshot.positionMs in 29_900L..30_100L else snapshot.durationMs == 0L)
                }
                if (supportsProgress) {
                    SystemClock.sleep(900)
                    check(panel.latestProgress.first == paused.positionMs) { "A paused playhead continued to advance" }
                    instrumentation.runOnMainSync {
                        session.setPlaybackState(PlaybackState.Builder().setActions(PlaybackState.ACTION_SKIP_TO_NEXT)
                            .setState(PlaybackState.STATE_PAUSED, 5_000L, 0f).build())
                    }
                    val seeked = panel.await("a backward seek update") { snapshot ->
                        snapshot.id == final.id && snapshot.playback == 1 && snapshot.positionMs in 4_900L..5_100L
                    }
                    check(panel.commits == commits && seeked.durationMs == 120_000L) {
                        "Progress and seek updates must reuse the committed track"
                    }
                } else {
                    check(panel.commits == commits && !panel.progressPacketReceived) {
                        "Old firmware must receive no progress packets"
                    }
                }

            }
        } finally {
            instrumentation.runOnMainSync {
                context.stopService(service)
                session.release()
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
                    check(packet.width == 0 && packet.height == 0 && packet.offset == 0)
                    when (packet.op) {
                        0, 3 -> check(packet.field in 0..2 && packet.payload.isEmpty())
                        2 -> check(packet.field == 0)
                        4 -> check(packet.field in 0..2 && packet.payload.size == 8)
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

    private class TestPanel(
        private val useHid: Boolean,
        private val supportsProgress: Boolean,
        private val sendMediaKey: () -> Unit,
    ) : AutoCloseable {
        data class Snapshot(
            val id: Int, val playback: Int, val rows: Map<Int, RenderedRow>,
            val positionMs: Long, val durationMs: Long,
        )
        private class Track(
            val id: Int, var playback: Int, var positionMs: Long = 0L, var durationMs: Long = 0L,
        ) {
            val pending = mutableMapOf<Int, IncomingRow>()
            val rows = mutableMapOf<Int, RenderedRow>()
        }

        private val server = ServerSocket(0, 8, InetAddress.getByName("127.0.0.1"))
        private var actionPending = false
        private var staged: Track? = null
        private var shown: Track? = null
        private var originalTrack = 0
        private var interrupted = false
        private val dashboardSync = CountDownLatch(1)
        @Volatile private var page = -1
        val port = server.localPort
        val updates = LinkedBlockingQueue<Snapshot>()
        @Volatile var acked = false; private set
        @Volatile var oldCommitted = false; private set
        @Volatile var maxPayloadBytes = 0; private set
        @Volatile var commits = 0; private set
        @Volatile var latestProgress: Pair<Long, Long> = 0L to 0L; private set
        @Volatile var progressPacketReceived = false; private set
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
            return """{"version":1,"encoding":"rle4","width":480,"height":320,"music_height":200,"page":$page,"boot_id":1,"music_rows":true,"music_progress":$supportsProgress,"chunk_bytes":128,"http_chunk_bytes":1024,"action_id":$action,"action":${action * 3}}"""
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
                "ping" -> if (body.getInt("slot") == 1) dashboardSync.countDown()
                "select" -> error("Playback requested panel slot ${body.getInt("slot")}")
                else -> error("Unexpected JSON operation ${body.getString("op")}")
            }
        }

        private fun handleMusic(packet: MusicPacket) {
            check(page == 0) { "Music data arrived before the panel was opened manually" }
            when (packet.op) {
                0 -> {
                    check(shown?.id != packet.track)
                    if (originalTrack == 0) originalTrack = packet.track
                    staged = Track(packet.track, packet.field)
                }
                1 -> {
                    check(packet.field in fields.indices) { "Unexpected music row ${packet.field}" }
                    val track = staged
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
                4 -> {
                    check(supportsProgress) { "Client sent a progress packet to firmware without progress support" }
                    val track = checkNotNull(shown)
                    check(track.id == packet.track)
                    val payload = ByteBuffer.wrap(packet.payload).order(ByteOrder.LITTLE_ENDIAN)
                    track.positionMs = payload.int.toLong() and 0xffff_ffffL
                    track.durationMs = payload.int.toLong() and 0xffff_ffffL
                    track.playback = packet.field
                    latestProgress = track.positionMs to track.durationMs
                    progressPacketReceived = true
                    emit(track)
                }
            }
        }

        private fun emit(track: Track) {
            updates.add(Snapshot(track.id, track.playback, track.rows.toMap(), track.positionMs, track.durationMs))
        }

        fun openMusicManually() {
            val deadline = SystemClock.elapsedRealtime() + 5000
            while (!dashboardSync.await(100, TimeUnit.MILLISECONDS)) {
                failure?.let { throw AssertionError("Mock panel rejected a request", it) }
                check(SystemClock.elapsedRealtime() < deadline) { "Panel did not complete a dashboard sync cycle" }
            }
            page = 0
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
