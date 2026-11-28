package com.fuckingbms.cast

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class CompanionThemeTest {
    @Test fun usesDashboardBackgroundAliasesAndActivityColors() {
        val theme = CompanionTheme.fromDashboard(false, """{
            "bg-page":"#123", "bg-surface":"#234567", "bg-inset":"#345678",
            "on-surface":"#456789", "on-surface-variant":"#56789A", "primary":"#6789AB",
            "on-primary":"#789ABC", "secondary-container":"#89ABCD", "on-secondary-container":"#9ABCDE",
            "outline-variant":"#ABCDEF"
        }""")
        assertFalse(theme.dark)
        assertEquals(0xff112233.toInt(), theme.page)
        assertEquals(0xff234567.toInt(), theme.surface)
        assertEquals(0xff345678.toInt(), theme.inset)
        assertEquals(0xff456789.toInt(), theme.text)
        assertEquals(0xff56789a.toInt(), theme.muted)
        assertEquals(0xff6789ab.toInt(), theme.primary)
        assertEquals(0xff789abc.toInt(), theme.onPrimary)
        assertEquals(0xff89abcd.toInt(), theme.secondaryContainer)
        assertEquals(0xff9abcde.toInt(), theme.onSecondaryContainer)
        assertEquals(0xffabcdef.toInt(), theme.outline)
    }

    @Test fun missingAndInvalidTokensUseTheMatchingDashboardDefaults() {
        val fallback = CompanionTheme.fromDashboard(true, null)
        assertTrue(fallback.dark)
        assertEquals(0xff141218.toInt(), fallback.page)
        assertEquals(0xff1d1b20.toInt(), fallback.surface)
        assertEquals(0xff36343b.toInt(), fallback.inset)
        assertEquals(fallback, CompanionTheme.fromDashboard(true, "{broken"))
        assertEquals(fallback, CompanionTheme.fromDashboard(true, "{}".padEnd(CompanionTheme.MAX_COLORS_LENGTH + 1)))
        assertEquals(fallback.copy(primary = 0xffaabbcc.toInt()), CompanionTheme.fromDashboard(true,
            """{"bg-page":"var(--surface)","bg-inset":"#00000000","outline-variant":4,"primary":"  #ABC "}"""))
        val light = CompanionTheme.fromDashboard(false, null)
        assertEquals(0xfff3edf7.toInt(), light.page)
        assertEquals(0xffffffff.toInt(), light.surface)
    }
}
