package com.fuckingbms.cast

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.Typeface
import android.text.TextPaint
import android.text.TextUtils
import java.util.Locale
import kotlin.math.atan2
import kotlin.math.floor

internal object CompanionNavigationFrame {
    fun render(
        context: Context,
        width: Int,
        height: Int,
        navigator: LocalNavigator,
        progress: NavProgress,
        theme: CompanionNavigationTheme = CompanionNavigationTheme.GOOGLE,
        zoom: Int = 15,
        onTileLoaded: () -> Unit = {},
    ): Bitmap {
        val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(bitmap)
        val paint = Paint(Paint.ANTI_ALIAS_FLAG)
        canvas.drawColor(theme.panel)
        val top = if (height > width) 100 else 78
        val bottom = 56
        val mapBottom = height - bottom
        val mapHeight = mapBottom - top
        val mapZoom = zoom.coerceIn(13, 17)
        val center = CompanionMaps.pixel(progress.position, mapZoom)
        val cx = width / 2f
        val cy = top + mapHeight * .65f
        val originX = center.first - cx
        val originY = center.second - (cy - top)

        canvas.save()
        canvas.clipRect(0, top, width, mapBottom)
        canvas.drawColor(theme.mapBackground)
        paint.colorFilter = theme.mapFilter
        val basemaps = linkedSetOf<String>()
        for (x in floor(originX / 256).toInt()..floor((originX + width) / 256).toInt()) {
            for (y in floor(originY / 256).toInt()..floor((originY + mapHeight) / 256).toInt()) {
                CompanionMaps.tile(context, x, y, mapZoom, onTileLoaded)?.let { tile ->
                    basemaps.add(tile.attribution)
                    try {
                        canvas.drawBitmap(tile.bitmap, (x * 256 - originX).toFloat(), (y * 256 - originY + top).toFloat(), paint)
                    } finally {
                        tile.bitmap.recycle()
                    }
                }
            }
        }
        paint.colorFilter = null
        if (theme == CompanionNavigationTheme.DRAGON_BALL) {
            drawRadarGrid(canvas, paint, width, top, mapBottom, cx, cy)
        }

        val points = navigator.route.points
        val path = Path()
        points.forEachIndexed { index, point ->
            val (pixelX, pixelY) = CompanionMaps.pixel(point, mapZoom)
            val x = (pixelX - originX).toFloat()
            val y = (pixelY - originY + top).toFloat()
            if (index == 0) path.moveTo(x, y) else path.lineTo(x, y)
        }
        paint.style = Paint.Style.STROKE
        paint.strokeWidth = 10f
        paint.strokeJoin = Paint.Join.ROUND
        paint.strokeCap = Paint.Cap.ROUND
        paint.color = theme.routeBorder
        canvas.drawPath(path, paint)
        paint.strokeWidth = 6f
        paint.color = theme.route
        canvas.drawPath(path, paint)
        paint.style = Paint.Style.FILL

        if (theme == CompanionNavigationTheme.DRAGON_BALL) {
            val (goalX, goalY) = CompanionMaps.pixel(points.last(), mapZoom)
            paint.color = theme.panel
            canvas.drawCircle((goalX - originX).toFloat(), (goalY - originY + top).toFloat(), 9f, paint)
            paint.color = theme.accent
            canvas.drawCircle((goalX - originX).toFloat(), (goalY - originY + top).toFloat(), 6f, paint)
        }
        val segment = progress.segment.coerceIn(0, points.lastIndex - 1)
        val (fromX, fromY) = CompanionMaps.pixel(points[segment], mapZoom)
        val (toX, toY) = CompanionMaps.pixel(points[segment + 1], mapZoom)
        val angle = Math.toDegrees(atan2(toX - fromX, fromY - toY)).toFloat()
        drawPosition(canvas, paint, theme, cx, cy, angle)
        canvas.restore()

        fun text(value: String, x: Float, y: Float, size: Float, color: Int, maxWidth: Float = width - 32f) {
            paint.textSize = size
            paint.color = color
            paint.typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
            val fitted = TextUtils.ellipsize(value, TextPaint(paint), maxWidth, TextUtils.TruncateAt.END)
            canvas.drawText(fitted.toString(), x, y, paint)
        }
        val instruction = when {
            progress.arrived -> "已到达目的地"
            progress.offRoute -> "已偏航 · 正在确认路线"
            else -> progress.instruction
        }
        text(if (progress.arrived) "到达" else distance(progress.turnDistance), 16f, 35f, 28f, theme.accent)
        text(instruction, 16f, top - 15f, 17f, Color.WHITE)
        text("剩余 ${distance(progress.remaining)}", 16f, height - 29f, 18f, Color.WHITE)
        text(navigator.route.destination, 16f, height - 9f, 12f, CompanionFrame.palette[5])
        if (basemaps.isNotEmpty()) {
            val attribution = basemaps.joinToString(" / ")
            paint.textSize = 10f
            val x = width - paint.measureText(attribution) - 12f
            paint.color = theme.panel
            canvas.drawRoundRect(x - 4f, mapBottom - 20f, width - 8f, mapBottom - 4f, 3f, 3f, paint)
            text(attribution, x, mapBottom - 8f, 10f, Color.WHITE)
        }
        return bitmap
    }

    private fun drawRadarGrid(canvas: Canvas, paint: Paint, width: Int, top: Int, bottom: Int, cx: Float, cy: Float) {
        paint.color = 0xff418365.toInt()
        paint.strokeWidth = 1f
        val step = 32
        for (x in cx.toInt() % step until width step step) canvas.drawLine(x.toFloat(), top.toFloat(), x.toFloat(), bottom.toFloat(), paint)
        for (y in (cy.toInt() - top) % step + top until bottom step step) canvas.drawLine(0f, y.toFloat(), width.toFloat(), y.toFloat(), paint)
        paint.color = 0xff64b890.toInt()
        paint.strokeWidth = 2f
        canvas.drawLine(cx, top.toFloat(), cx, bottom.toFloat(), paint)
        canvas.drawLine(0f, cy, width.toFloat(), cy, paint)
    }

    private fun drawPosition(canvas: Canvas, paint: Paint, theme: CompanionNavigationTheme, x: Float, y: Float, angle: Float) {
        if (theme == CompanionNavigationTheme.DRAGON_BALL) {
            paint.color = theme.routeBorder
            canvas.drawCircle(x, y, 9f, paint)
            paint.color = theme.route
            canvas.drawCircle(x, y, 6f, paint)
            return
        }
        val arrow = Path().apply {
            moveTo(0f, -14f)
            lineTo(10f, 11f)
            lineTo(0f, 6f)
            lineTo(-10f, 11f)
            close()
        }
        canvas.save()
        canvas.translate(x, y)
        canvas.rotate(angle)
        paint.color = theme.accent
        canvas.drawPath(arrow, paint)
        paint.color = theme.panel
        paint.style = Paint.Style.STROKE
        paint.strokeWidth = 2.5f
        canvas.drawPath(arrow, paint)
        paint.style = Paint.Style.FILL
        canvas.restore()
    }

    fun distance(meters: Double) = if (meters >= 1000) "%.1f km".format(Locale.ROOT, meters / 1000)
        else "${meters.toInt().coerceAtLeast(0)} m"
}
