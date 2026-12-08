package com.fuckingbms.cast

import android.content.SharedPreferences
import android.graphics.Color
import android.graphics.ColorMatrixColorFilter

internal enum class CompanionNavigationTheme(
    val id: String,
    val chineseName: String,
    val englishName: String,
    val panel: Int,
    val mapBackground: Int,
    val route: Int,
    val routeBorder: Int,
    val accent: Int,
    val mapFilter: ColorMatrixColorFilter? = null,
) {
    GOOGLE(
        "google", "Google", "Google", 0xff162029.toInt(), 0xffd5e0ee.toInt(),
        0xff0066ff.toInt(), Color.WHITE, 0xff00e5ff.toInt(),
    ),
    DRAGON_BALL(
        "dragon_ball", "龙珠雷达", "Dragon Radar", 0xff080a0e.toInt(), 0xff162029.toInt(),
        0xff20e87b.toInt(), 0xff080a0e.toInt(), 0xffffc857.toInt(),
        ColorMatrixColorFilter(floatArrayOf(
            .04f, .09f, .02f, 0f, 8f,
            .09f, .31f, .04f, 0f, 16f,
            .03f, .11f, .01f, 0f, 14f,
            0f, 0f, 0f, 1f, 0f,
        )),
    ),
    GTA(
        "gta", "GTA", "GTA", 0xff27162c.toInt(), 0xffdcc2a5.toInt(),
        0xffdc4cb9.toInt(), 0xff392332.toInt(), 0xffff8cbe.toInt(),
        ColorMatrixColorFilter(floatArrayOf(
            .23f, .55f, .10f, 0f, 32f,
            .21f, .49f, .09f, 0f, 21f,
            .17f, .38f, .07f, 0f, 26f,
            0f, 0f, 0f, 1f, 0f,
        )),
    );

    companion object {
        const val PREF_KEY = "navigation_theme"

        fun read(prefs: SharedPreferences): CompanionNavigationTheme {
            val id = prefs.getString(PREF_KEY, null)
            return entries.firstOrNull { it.id == id } ?: GOOGLE
        }
    }
}
