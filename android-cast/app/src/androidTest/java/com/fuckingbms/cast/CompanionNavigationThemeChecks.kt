package com.fuckingbms.cast

import android.content.Context
import android.content.ContextWrapper
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import java.io.ByteArrayOutputStream
import java.io.File
import java.nio.file.Files

internal object CompanionNavigationThemeChecks {
    fun run(context: Context) {
        val temporary = Files.createTempDirectory(context.cacheDir.toPath(), "navigation-themes-").toFile()
        val output = File(context.filesDir, "companion-checks").apply { mkdirs() }
        val points = listOf(
            NavPoint(31.2304, 121.4737),
            NavPoint(31.232, 121.4737),
            NavPoint(31.232, 121.477),
        )
        val steps = listOf(NavStep(1, "右转进入人民路", "人民路"), NavStep(2, "到达目的地", "人民路"))
        val navigator = LocalNavigator(NavRoute(points, steps, 150, "演示终点"))
        val progress = navigator.update(points.first(), 5f, 1000)
        val prefName = temporary.name
        try {
            val prefs = context.getSharedPreferences(prefName, Context.MODE_PRIVATE)
            check(CompanionNavigationTheme.read(prefs) == CompanionNavigationTheme.GOOGLE)
            check(prefs.edit().putString(CompanionNavigationTheme.PREF_KEY, "unknown-theme").commit())
            check(CompanionNavigationTheme.read(prefs) == CompanionNavigationTheme.GOOGLE)

            val withMap = tileContext(context, File(temporary, "with-map"), progress.position, visible = true)
            val withoutMap = tileContext(context, File(temporary, "without-map"), progress.position, visible = false)
            for ((width, height) in listOf(320 to 480, 480 to 320)) {
                val frames = mutableMapOf<CompanionNavigationTheme, ByteArray>()
                for (theme in CompanionNavigationTheme.entries) {
                    check(prefs.edit().putString(CompanionNavigationTheme.PREF_KEY, theme.id).commit())
                    check(CompanionNavigationTheme.read(context.getSharedPreferences(prefName, Context.MODE_PRIVATE)) == theme)
                    val name = "navigation-${theme.id}-${width}x$height.png"
                    val frame = CompanionNavigationFrame.render(withMap, width, height, navigator, progress, theme)
                    val empty = CompanionNavigationFrame.render(withoutMap, width, height, navigator, progress, theme)
                    try {
                        check(frame.width == width && frame.height == height)
                        val encoded = encode(frame)
                        check(!encoded.contentEquals(encode(empty))) { "$name lost its basemap in panel encoding" }
                        for ((other, previous) in frames) {
                            check(!encoded.contentEquals(previous)) { "$name matches ${other.id} after panel encoding" }
                        }
                        frames[theme] = encoded
                        File(output, name).outputStream().use { check(frame.compress(Bitmap.CompressFormat.PNG, 100, it)) }
                    } finally {
                        frame.recycle()
                        empty.recycle()
                    }
                }
            }
        } finally {
            context.deleteSharedPreferences(prefName)
            temporary.deleteRecursively()
        }
    }

    private fun encode(image: Bitmap): ByteArray {
        val pixels = IntArray(image.width * image.height)
        image.getPixels(pixels, 0, image.width, 0, 0, image.width, image.height)
        return CompanionFrame.encode(pixels)
    }

    private fun tileContext(context: Context, cache: File, point: NavPoint, visible: Boolean): Context {
        // 仅提供渲染区域所需的离线瓦片，避免依赖线上地图和已有缓存。
        val directory = File(cache, "companion-tiles").apply { check(mkdirs()) }
        val tile = Bitmap.createBitmap(256, 256, Bitmap.Config.ARGB_8888)
        val bytes = try {
            if (visible) {
                val canvas = Canvas(tile)
                val paint = Paint()
                canvas.drawColor(Color.rgb(226, 232, 222))
                paint.color = Color.rgb(167, 187, 217)
                canvas.drawRect(185f, 0f, 219f, 256f, paint)
                paint.color = Color.rgb(153, 163, 165)
                canvas.drawRect(25f, 22f, 75f, 84f, paint)
                canvas.drawRect(108f, 142f, 153f, 199f, paint)
                paint.color = Color.WHITE
                canvas.drawRect(0f, 110f, 256f, 127f, paint)
                canvas.drawRect(80f, 0f, 99f, 256f, paint)
            }
            ByteArrayOutputStream().apply { check(tile.compress(Bitmap.CompressFormat.PNG, 100, this)) }.toByteArray()
        } finally {
            tile.recycle()
        }
        val zoom = 16
        val (pixelX, pixelY) = CompanionMaps.pixel(point, zoom)
        val x = (pixelX / 256).toInt()
        val y = (pixelY / 256).toInt()
        for (tileX in x - 2..x + 2) {
            for (tileY in y - 2..y + 2) File(directory, "$zoom-$tileX-$tileY.png").writeBytes(bytes)
        }
        return object : ContextWrapper(context) {
            override fun getCacheDir(): File = cache
            override fun getApplicationContext(): Context = error("Unexpected cache miss during offline navigation check")
        }
    }
}
