package com.fuckingbms.cast

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Typeface
import android.text.Layout
import android.text.StaticLayout
import android.text.TextPaint
import android.text.TextUtils
import org.json.JSONObject
import java.io.ByteArrayOutputStream
import java.util.concurrent.atomic.AtomicInteger

internal object CompanionFrame {
    const val DEFAULT_CHUNK_BYTES = 128
    private const val MAX_HTTP_CHUNK_BYTES = 1024

    fun httpChunkBytes(info: JSONObject): Int =
        info.optInt("http_chunk_bytes", DEFAULT_CHUNK_BYTES).coerceIn(DEFAULT_CHUNK_BYTES, MAX_HTTP_CHUNK_BYTES)

    val palette = intArrayOf(0xff080a0e.toInt(), 0xff162029.toInt(), 0xff303c49.toInt(), 0xff556578.toInt(),
        0xff8091a5.toInt(), 0xffa9b4c8.toInt(), 0xffd5e0ee.toInt(), Color.WHITE, 0xff00e5ff.toInt(),
        0xff0066ff.toInt(), 0xff74d6b5.toInt(), 0xff20e87b.toInt(), 0xffffc857.toInt(),
        0xffff6b6b.toInt(), 0xff4a90d9.toInt(), 0xff5bbf5b.toInt())
    private val ids = AtomicInteger(1)

    private fun nextId(): Int = (ids.getAndIncrement() and Int.MAX_VALUE).let { if (it == 0) nextId() else it }

    fun encode(pixels: IntArray): ByteArray {
        val result = ByteArrayOutputStream()
        val cache = HashMap<Int, Int>()
        var previous = -1
        var run = 0
        fun flush() {
            if (run >= 16) { result.write(0xf0 or previous); result.write(run and 255); result.write(run shr 8) }
            else if (run > 0) result.write(((run - 1) shl 4) or previous)
        }
        for (color in pixels) {
            val index = cache.getOrPut(color) {
                palette.indices.minBy { k ->
                    val c = palette[k]
                    val r = ((color shr 16) and 255) - ((c shr 16) and 255)
                    val g = ((color shr 8) and 255) - ((c shr 8) and 255)
                    val b = (color and 255) - (c and 255)
                    r * r * 2 + g * g * 4 + b * b * 3
                }
            }
            if (index != previous || run == 65535) {
                flush()
                previous = index
                run = 0
            }
            run++
        }
        flush()
        return result.toByteArray()
    }

    class Cancelled : java.util.concurrent.CancellationException("frame replaced")

    fun send(
        transport: DeviceTransport,
        slot: Int,
        bitmap: Bitmap,
        cancelled: () -> Boolean,
        betweenChunks: () -> Unit = {},
        chunkBytes: Int = DEFAULT_CHUNK_BYTES,
    ): Int {
        if (cancelled()) throw Cancelled()
        val pixels = IntArray(bitmap.width * bitmap.height)
        bitmap.getPixels(pixels, 0, bitmap.width, 0, 0, bitmap.width, bitmap.height)
        val encoded = encode(pixels)
        return sendEncoded(transport, slot, bitmap.width, bitmap.height, encoded, cancelled,
            betweenChunks, chunkBytes)
    }

    internal fun sendEncoded(
        transport: DeviceTransport,
        slot: Int,
        width: Int,
        height: Int,
        encoded: ByteArray,
        cancelled: () -> Boolean,
        betweenChunks: () -> Unit = {},
        chunkBytes: Int = DEFAULT_CHUNK_BYTES,
    ): Int {
        require(slot == 1 && chunkBytes in DEFAULT_CHUNK_BYTES..MAX_HTTP_CHUNK_BYTES)
        val id = nextId()
        fun post(operation: String, body: JSONObject = JSONObject()) {
            if (cancelled()) throw Cancelled()
            transport.request("POST", "/api/companion", body.put("op", operation).put("slot", slot).put("frame", id))
        }
        post("begin", JSONObject().put("width", width).put("height", height))
        val hex = "0123456789abcdef"
        for (offset in encoded.indices step chunkBytes) {
            val end = (offset + chunkBytes).coerceAtMost(encoded.size)
            val text = buildString((end - offset) * 2) {
                for (index in offset until end) {
                    val value = encoded[index].toInt() and 255
                    append(hex[value shr 4])
                    append(hex[value and 15])
                }
            }
            post("chunk", JSONObject().put("offset", offset).put("data", text))
            betweenChunks()
        }
        post("commit")
        return encoded.size
    }

    fun music(width: Int, height: Int, music: CompanionMusic.State, overBle: Boolean = false): Bitmap {
        // 面板会缩放到音乐区。蓝牙发送较小的图，文字仍按面板尺寸布局。
        val rasterWidth = if (overBle) (width * 3 / 8 * 2).coerceAtLeast(2) else width
        val rasterHeight = if (overBle) (height * 3 / 4).coerceAtLeast(1) else height
        val bitmap = Bitmap.createBitmap(rasterWidth, rasterHeight, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(bitmap)
        canvas.drawColor(palette[0])
        canvas.scale(rasterWidth.toFloat() / width, rasterHeight.toFloat() / height)
        val paint = TextPaint(Paint.ANTI_ALIAS_FLAG).apply {
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
        }
        val contentWidth = (width * .875f).toInt().coerceAtLeast(1)
        fun text(value: String, from: Float, to: Float, size: Float, color: Int, maxLines: Int = 1) {
            if (value.isBlank()) return
            val top = height * from
            val available = height * (to - from)
            if (available < 1f) return
            paint.color = color
            paint.textSize = size.coerceAtMost(available * .8f)
            val supported = withMissingGlyphFallback(value, paint)
            fun layout(lines: Int) = StaticLayout.Builder.obtain(supported, 0, supported.length, paint, contentWidth)
                .setAlignment(Layout.Alignment.ALIGN_CENTER)
                .setIncludePad(true)
                .setUseLineSpacingFromFallbacks(true)
                .setEllipsize(TextUtils.TruncateAt.END)
                .setMaxLines(lines)
                .build()
            var layout = layout(maxLines)
            if (layout.height > available && layout.lineCount > 1) layout = layout(1)
            if (layout.height > available) {
                paint.textSize *= available / layout.height
                layout = layout(1)
            }
            canvas.save()
            canvas.clipRect(0f, top, width.toFloat(), top + available)
            canvas.translate((width - contentWidth) / 2f, top + (available - layout.height) / 2f)
            layout.draw(canvas)
            canvas.restore()
        }
        text("MUSIC", .02f, .16f, 15f, palette[8])
        text(music.title.ifBlank { "等待手机播放" }, .17f, .36f, if (width >= 400) 26f else 23f, palette[7])
        text(music.artist, .37f, .51f, 16f, palette[5])
        paint.color = palette[2]
        canvas.drawRoundRect(width * .09f, height * .54f, width * .91f, height * .54f + 2, 1f, 1f, paint)
        text(music.line.ifBlank { if (music.title.isBlank()) "打开播放器，音乐会自动同步" else "纯粹聆听" },
            .57f, .87f, 19f, palette[8], maxLines = 2)
        val playbackText = when (music.playback) {
            CompanionMusic.Playback.PLAYING -> "正在播放"
            CompanionMusic.Playback.PAUSED -> "已暂停"
            CompanionMusic.Playback.BUFFERING -> "缓冲中"
            CompanionMusic.Playback.STOPPED -> "已停止"
            CompanionMusic.Playback.UNKNOWN -> "播放状态未知"
        }
        text(playbackText, .88f, .99f, 12f, palette[4])
        return bitmap
    }

    fun withMissingGlyphFallback(value: String, paint: TextPaint): String = buildString(value.length) {
        // 保留组合字、变体选择符和连接符，交给 Android 按原始字序塑形。
        var offset = 0
        while (offset < value.length) {
            val codePoint = value.codePointAt(offset)
            val end = offset + Character.charCount(codePoint)
            val type = Character.getType(codePoint)
            val character = value.substring(offset, end)
            when {
                Character.isWhitespace(codePoint) || type == Character.FORMAT.toInt() ||
                    type == Character.NON_SPACING_MARK.toInt() || type == Character.COMBINING_SPACING_MARK.toInt() ||
                    type == Character.ENCLOSING_MARK.toInt() || type == Character.MODIFIER_SYMBOL.toInt() -> append(character)
                paint.hasGlyph(character) -> append(character)
                else -> append('\uFFFD')
            }
            offset = end
        }
    }
}
