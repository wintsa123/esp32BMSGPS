package com.fuckingbms.cast

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Typeface
import android.text.Layout
import android.text.StaticLayout
import android.text.TextPaint
import android.text.TextUtils
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.atomic.AtomicInteger
import kotlin.math.ceil
import kotlin.random.Random

internal object CompanionMusicRows {
    private const val START = 0
    private const val ROW = 1
    private const val COMMIT = 2
    private const val PLAYBACK = 3
    private const val PROGRESS = 4
    private const val HEADER_BYTES = 14
    private const val MAX_PAYLOAD = 494
    private const val MAX_TITLE_WIDTH = 2048
    private const val MAX_TITLE_PIXELS = 153600
    private val tracks = AtomicInteger(Random.nextInt())

    enum class Field(val wire: Int, private val from: Int, private val to: Int) {
        TITLE(0, 17, 36), ARTIST(1, 36, 55);

        fun height(musicHeight: Int): Int = (musicHeight * to + 99) / 100 - musicHeight * from / 100
    }

    fun viewportWidth(panelWidth: Int): Int = (panelWidth * 7 / 8 and -2).coerceAtLeast(2)

    fun nextTrack(): Int = tracks.getAndIncrement().let { if (it == 0) tracks.getAndIncrement() else it }

    fun sameTrack(first: CompanionMusic.State, second: CompanionMusic.State): Boolean =
        first.sameTrack(second) && first.sessionToken == second.sessionToken

    fun playbackCode(playback: CompanionMusic.Playback): Int = when (playback) {
        CompanionMusic.Playback.PAUSED, CompanionMusic.Playback.STOPPED -> 1
        CompanionMusic.Playback.PLAYING -> 2
        CompanionMusic.Playback.UNKNOWN, CompanionMusic.Playback.BUFFERING -> 0
    }

    fun start(track: Int, playback: Int): ByteArray = packet(START, playback, track)
    fun commit(track: Int): ByteArray = packet(COMMIT, 0, track)
    fun playback(track: Int, playback: Int): ByteArray = packet(PLAYBACK, playback, track)

    fun progress(track: Int, playback: Int, positionMs: Long, durationMs: Long): ByteArray {
        val duration = durationMs.coerceIn(0L, Int.MAX_VALUE.toLong())
        val position = positionMs.coerceIn(0L, duration)
        val payload = ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN)
            .putInt(position.toInt()).putInt(duration.toInt()).array()
        return packet(PROGRESS, playback, track, payload = payload, payloadBytes = payload.size)
    }

    fun writeRow(
        track: Int, field: Field, panelWidth: Int, musicHeight: Int, text: String, send: (ByteArray) -> Unit,
    ) {
        val bitmap = render(field, panelWidth, musicHeight, text)
        if (bitmap == null) {
            writeEncodedRow(track, field, 0, 0, byteArrayOf(), send)
            return
        }
        val width = bitmap.width
        val height = bitmap.height
        val pixels = IntArray(width * height)
        try {
            bitmap.getPixels(pixels, 0, width, 0, 0, width, height)
        } finally {
            bitmap.recycle()
        }
        writeEncodedRow(track, field, width, height, CompanionFrame.encode(pixels), send)
    }

    fun writeEncodedRow(
        track: Int, field: Field, width: Int, height: Int, encoded: ByteArray, send: (ByteArray) -> Unit,
    ) {
        var offset = 0
        do {
            val bytes = minOf(MAX_PAYLOAD, encoded.size - offset)
            send(packet(ROW, field.wire, track, width, height, offset, encoded, bytes))
            offset += bytes
        } while (offset < encoded.size)
    }

    private fun packet(
        op: Int, field: Int, track: Int, width: Int = 0, height: Int = 0, offset: Int = 0,
        payload: ByteArray = byteArrayOf(), payloadBytes: Int = 0,
    ): ByteArray = ByteBuffer.allocate(HEADER_BYTES + payloadBytes).order(ByteOrder.LITTLE_ENDIAN)
        .put(op.toByte()).put(field.toByte()).putInt(track).putShort(width.toShort()).putShort(height.toShort())
        .putInt(offset).put(payload, offset, payloadBytes).array()

    private fun render(field: Field, panelWidth: Int, musicHeight: Int, text: String): Bitmap? {
        if (text.isBlank()) return null
        val bandHeight = field.height(musicHeight)
        val viewport = viewportWidth(panelWidth)
        val paint = TextPaint(Paint.ANTI_ALIAS_FLAG).apply {
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
            val size = when (field) {
                Field.TITLE -> if (panelWidth >= 400) 26f else 23f
                Field.ARTIST -> 16f
            }
            textSize = size.coerceAtMost(bandHeight * .8f)
            color = CompanionFrame.palette[when (field) {
                Field.TITLE -> 7
                Field.ARTIST -> 5
            }]
        }
        val content = text.replace('\n', ' ').replace('\r', ' ')
        val supported = CompanionFrame.withMissingGlyphFallback(content, paint)
        val desiredWidth = if (field == Field.TITLE) Layout.getDesiredWidth(supported, paint) else 0f
        val maxWidth = minOf(MAX_TITLE_WIDTH, MAX_TITLE_PIXELS / bandHeight) and -2
        val scrolling = desiredWidth > viewport && maxWidth > viewport + 6
        val rowWidth = if (scrolling) {
            // 极长歌名横向压缩到面板缓存上限，保留全文供 ESP 滚动。
            val fitted = desiredWidth.coerceAtMost((maxWidth - 6).toFloat())
            paint.textScaleX = fitted / desiredWidth
            (ceil(fitted).toInt() + 7) and -2
        } else viewport
        val padding = if (scrolling) 2 else 0
        fun layout() = StaticLayout.Builder.obtain(supported, 0, supported.length, paint, rowWidth - padding * 2)
            .setAlignment(Layout.Alignment.ALIGN_CENTER)
            .setIncludePad(true)
            .setUseLineSpacingFromFallbacks(true)
            .setEllipsize(if (scrolling) null else TextUtils.TruncateAt.END)
            .setMaxLines(1)
            .build()
        var layout = layout()
        if (layout.height > bandHeight) {
            paint.textSize *= bandHeight.toFloat() / layout.height
            layout = layout()
        }
        return Bitmap.createBitmap(rowWidth, bandHeight, Bitmap.Config.ARGB_8888).also { bitmap ->
            Canvas(bitmap).apply {
                drawColor(CompanionFrame.palette[0])
                translate(padding.toFloat(), (bandHeight - layout.height) / 2f)
                layout.draw(this)
            }
        }
    }
}
