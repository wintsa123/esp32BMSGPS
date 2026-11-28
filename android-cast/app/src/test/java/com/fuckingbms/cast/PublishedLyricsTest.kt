package com.fuckingbms.cast

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class PublishedLyricsTest {
    @Test fun publishedTimelineUsesPlaybackPositionAndClearsAtAnEmptyCue() {
        val source = Lyrics.PublishedText("[ti:曲名]\n[00:01.00]走在风里\n[00:02]\n[00:03.25]已经到家")
        val lyrics = checkNotNull(Lyrics.published(source, "曲名", "歌手"))

        assertEquals("", lyrics.at(999))
        assertEquals("走在风里", lyrics.at(1000))
        assertEquals("", lyrics.at(2000))
        assertEquals("已经到家", lyrics.at(3250))
        assertEquals("走在风里", lyrics.at(1500))
    }

    @Test fun publishedTextDoesNotEchoTrackLabelsOrTreatUntimedBlocksAsCurrent() {
        for (text in listOf(" 标题 ", " ARTIST ", "标题 — Artist", "[ar:Artist]", "第一行\n第二行", "[00:85]无效时间", "[00:01]标题\n[00:02]Artist")) {
            assertNull(text, Lyrics.published(Lyrics.PublishedText(text), "标题", "Artist"))
        }
        assertEquals("空中飘起了雪", Lyrics.published(Lyrics.PublishedText("空中飘起了雪"), "标题", "Artist")?.at(10_000))
    }

    @Test fun separateLyricNoticeRequiresAValidLrcCue() {
        assertNull(Lyrics.published(Lyrics.PublishedText("未标时的通知文本", allowCurrentLine = false), "曲名", "歌手"))
        val timed = Lyrics.PublishedText("[00:01.2]这一句按时间显示", allowCurrentLine = false)
        assertEquals("这一句按时间显示", Lyrics.published(timed, "曲名", "歌手")?.at(1200))
    }

    @Test fun flymeTickerRequiresBothDocumentedFlagsAndAMediaSession() {
        val alwaysShow = 0x1000000
        val onlyUpdate = 0x2000000
        assertNull(CompanionMusic.flymeLyric(true, 0, "普通 ticker"))
        assertNull(CompanionMusic.flymeLyric(true, alwaysShow, "只有一个标志"))
        assertNull(CompanionMusic.flymeLyric(true, onlyUpdate, "只有一个标志"))
        assertNull(CompanionMusic.flymeLyric(false, alwaysShow or onlyUpdate, "没有媒体令牌"))
        assertNull(CompanionMusic.flymeLyric(true, alwaysShow or onlyUpdate, "  "))
        assertEquals("播放器给出的歌词", CompanionMusic.flymeLyric(true, alwaysShow or onlyUpdate or 2, "  播放器给出的歌词  "))
    }

    @Test fun importedLrcPreservesExistingParsing() {
        val local = Lyrics.parse("[offset:-100]\n[00:01.1][00:03]曲名\n[00:02]第二句")
        assertEquals("曲名", Lyrics.current(local, 1000))
        assertEquals("第二句", Lyrics.current(local, 2700))
        assertEquals("曲名", Lyrics.current(local, 2900))
    }
}
