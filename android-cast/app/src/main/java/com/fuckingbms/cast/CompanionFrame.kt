package com.fuckingbms.cast

import android.graphics.Bitmap
import android.graphics.Color
import android.text.Layout
import android.text.StaticLayout
import android.text.TextDirectionHeuristics
import android.text.TextPaint
import android.text.TextUtils
import org.json.JSONObject
import java.io.ByteArrayOutputStream
import java.text.BreakIterator
import java.util.Locale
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

    private val musicLineSeparators = Regex("[\\u0009-\\u000d\\u0085\\u2028\\u2029]+")

    private fun musicLine(value: String, paint: TextPaint, width: Int): StaticLayout {
        fun layout(text: String): StaticLayout = StaticLayout.Builder.obtain(text, 0, text.length, paint, width)
            .setAlignment(Layout.Alignment.ALIGN_CENTER)
            .setTextDirection(TextDirectionHeuristics.FIRSTSTRONG_LTR)
            .setUseLineSpacingFromFallbacks(true)
            .setMaxLines(1)
            .setEllipsize(TextUtils.TruncateAt.END)
            .build()

        val initial = layout(value)
        if (initial.getEllipsisCount(0) == 0) return initial

        // ?????????????????????????????????
        val boundaries = BreakIterator.getCharacterInstance(Locale.ROOT).apply { setText(value) }
        val end = initial.getEllipsisStart(0)
        var cut = if (boundaries.isBoundary(end)) end else boundaries.preceding(end)
        while (cut > 0) {
            val candidate = layout(value.substring(0, cut).trimEnd() + "?")
            if (candidate.getEllipsisCount(0) == 0) return candidate
            cut = boundaries.previous()
        }
        return layout("?")
    }
}
