package com.fuckingbms.cast

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Typeface
import android.icu.text.BreakIterator
import android.text.Layout
import android.text.StaticLayout
import android.text.TextDirectionHeuristics
import android.text.TextPaint
import android.text.TextUtils
import org.json.JSONObject
import java.io.ByteArrayOutputStream
import java.util.Locale
import java.util.concurrent.atomic.AtomicInteger
import kotlin.math.pow
import kotlin.math.roundToInt

internal object CompanionFrame {
    val palette = intArrayOf(0xff080a0e.toInt(), 0xff162029.toInt(), 0xff303c49.toInt(), 0xff556578.toInt(),
        0xff8091a5.toInt(), 0xffa9b4c8.toInt(), 0xffd5e0ee.toInt(), Color.WHITE, 0xff00e5ff.toInt(),
        0xff0066ff.toInt(), 0xff74d6b5.toInt(), 0xff20e87b.toInt(), 0xffffc857.toInt(),
        0xffff6b6b.toInt(), 0xff4a90d9.toInt(), 0xff5bbf5b.toInt())
    private val ids = AtomicInteger(1)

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
        musicPlayback: CompanionMusic.Playback? = null
    ): Int {
        if (cancelled()) throw Cancelled()
        val pixels = IntArray(bitmap.width * bitmap.height)
        bitmap.getPixels(pixels, 0, bitmap.width, 0, 0, bitmap.width, bitmap.height)
        val encoded = encode(pixels)
        val id = ids.getAndIncrement() and Int.MAX_VALUE
        fun post(operation: String, body: JSONObject = JSONObject()) {
            if (cancelled()) throw Cancelled()
            transport.request("POST", "/api/companion", body.put("op", operation).put("slot", slot).put("frame", id))
        }
        post("begin", JSONObject().put("width", bitmap.width).put("height", bitmap.height))
        val hex = "0123456789abcdef"
        encoded.asList().chunked(128).forEachIndexed { index, bytes ->
            val text = buildString(bytes.size * 2) { bytes.forEach { b -> val v = b.toInt() and 255; append(hex[v shr 4]); append(hex[v and 15]) } }
            post("chunk", JSONObject().put("offset", index * 128).put("data", text))
            betweenChunks()
        }
        val commit = JSONObject()
        if (slot == 0) {
            when (musicPlayback) {
                CompanionMusic.Playback.PLAYING -> commit.put("playing", true)
                CompanionMusic.Playback.PAUSED, CompanionMusic.Playback.STOPPED -> commit.put("playing", false)
                else -> Unit
            }
        }
        post("commit", commit)
        return encoded.size
    }

    fun music(width: Int, height: Int, music: CompanionMusic.State, overBle: Boolean = false): Bitmap {
        val rasterWidth = if (overBle) (width * 3 / 8 * 2).coerceAtLeast(2) else width
        val rasterHeight = if (overBle) (height * 3 / 4).coerceAtLeast(1) else height
        val bitmap = Bitmap.createBitmap(rasterWidth, rasterHeight, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(bitmap)
        canvas.drawColor(palette[0])

        // ????????????????????????? 16 ????
        val scale = minOf(rasterWidth / 320f, rasterHeight / 180f)
        val inset = (rasterWidth * .065f).roundToInt().coerceAtMost((rasterWidth - 1) / 2)
        val textWidth = rasterWidth - 2 * inset
        val typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
        fun text(value: String, from: Float, to: Float, size: Float, color: Int) {
            val line = value.replace(musicLineSeparators, " ").trim()
            val top = (rasterHeight * from).roundToInt()
            val bottom = (rasterHeight * to).roundToInt()
            val boxHeight = bottom - top
            if (line.isEmpty() || boxHeight < 2) return

            val paint = TextPaint(Paint.ANTI_ALIAS_FLAG).apply {
                this.typeface = typeface
                this.color = palette[color]
                textSize = (size * scale).coerceAtLeast(1f)
            }
            var layout = musicLine(line, paint, textWidth)
            while (layout.height > boxHeight && paint.textSize > 1f) {
                paint.textSize = minOf(paint.textSize - 1f, paint.textSize * boxHeight / layout.height)
                    .coerceAtLeast(1f)
                layout = musicLine(line, paint, textWidth)
            }
            val saved = canvas.save()
            canvas.clipRect(0, top, rasterWidth, bottom)
            canvas.translate(inset.toFloat(), (top + (boxHeight - layout.height) / 2).toFloat())
            layout.draw(canvas)
            canvas.restoreToCount(saved)
        }

        text("MUSIC", 0f, .16f, 16f, 8)
        text(music.title.ifBlank { "??????" }, .16f, .38f, 28f, 7)
        text(music.artist, .38f, .53f, 17f, 6)
        val dividerY = (rasterHeight * .56f).roundToInt().toFloat()
        canvas.drawRect(inset.toFloat(), dividerY, (rasterWidth - inset).toFloat(),
            dividerY + maxOf(1, scale.roundToInt()), Paint().apply { color = palette[2] })
        val lyric = music.line.ifBlank { if (music.title.isBlank()) "?????????????" else "????" }
        text(lyric, .60f, .85f, 22f, 7)
        val playbackText = when (music.playback) {
            CompanionMusic.Playback.PLAYING -> "????"
            CompanionMusic.Playback.PAUSED -> "???"
            CompanionMusic.Playback.BUFFERING -> "???"
            CompanionMusic.Playback.STOPPED -> "???"
            CompanionMusic.Playback.UNKNOWN -> "??????"
        }
        text(playbackText, .85f, 1f, 15f, 6)
        return bitmap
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
