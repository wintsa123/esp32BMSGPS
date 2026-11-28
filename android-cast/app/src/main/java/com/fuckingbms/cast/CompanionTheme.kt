package com.fuckingbms.cast

import org.json.JSONObject

/** 将首页计算后的 CSS 令牌映射成 Android 颜色。旧网页和通知入口使用首页默认配色。 */
internal data class CompanionTheme(
    val dark: Boolean,
    val page: Int,
    val surface: Int,
    val inset: Int,
    val text: Int,
    val muted: Int,
    val primary: Int,
    val onPrimary: Int,
    val secondaryContainer: Int,
    val onSecondaryContainer: Int,
    val outline: Int,
) {
    companion object {
        const val EXTRA_DARK = "companion_theme_dark"
        const val EXTRA_COLORS = "companion_theme_colors"
        const val MAX_COLORS_LENGTH = 2_048
        private val hexColor = Regex("^#(?:[0-9a-f]{3}|[0-9a-f]{6})$", RegexOption.IGNORE_CASE)

        fun fromDashboard(dark: Boolean, colorsJson: String?): CompanionTheme {
            val defaults = if (dark) {
                CompanionTheme(true, 0xff141218.toInt(), 0xff1d1b20.toInt(), 0xff36343b.toInt(),
                    0xffe6e0e9.toInt(), 0xffcac4d0.toInt(), 0xffcfbdf7.toInt(), 0xff3a2a63.toInt(),
                    0xff4a4458.toInt(), 0xffe8def8.toInt(), 0xff49454f.toInt())
            } else {
                CompanionTheme(false, 0xfff3edf7.toInt(), 0xffffffff.toInt(), 0xffece6f0.toInt(),
                    0xff1d1b20.toInt(), 0xff49454f.toInt(), 0xff7457b8.toInt(), 0xffffffff.toInt(),
                    0xffe8def8.toInt(), 0xff1d192b.toInt(), 0xffcac4d0.toInt())
            }
            if (colorsJson.isNullOrEmpty() || colorsJson.length > MAX_COLORS_LENGTH) return defaults
            val tokens = runCatching { JSONObject(colorsJson) }.getOrNull() ?: return defaults
            fun color(key: String, fallback: Int): Int {
                val value = tokens.optString(key).trim()
                if (!hexColor.matches(value)) return fallback
                val rgb = value.substring(1)
                val full = if (rgb.length == 3) rgb.map { "$it$it" }.joinToString("") else rgb
                return 0xff000000.toInt() or full.toInt(16)
            }
            return defaults.copy(
                page = color("bg-page", defaults.page),
                surface = color("bg-surface", defaults.surface),
                inset = color("bg-inset", defaults.inset),
                text = color("on-surface", defaults.text),
                muted = color("on-surface-variant", defaults.muted),
                primary = color("primary", defaults.primary),
                onPrimary = color("on-primary", defaults.onPrimary),
                secondaryContainer = color("secondary-container", defaults.secondaryContainer),
                onSecondaryContainer = color("on-secondary-container", defaults.onSecondaryContainer),
                outline = color("outline-variant", defaults.outline),
            )
        }
    }
}
