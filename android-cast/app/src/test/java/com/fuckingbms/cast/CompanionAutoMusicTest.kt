package com.fuckingbms.cast

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class CompanionAutoMusicTest {
    private val playing = CompanionMusic.State(title = "测试歌曲", playback = CompanionMusic.Playback.PLAYING)

    @Test fun onlyValidPlaybackOpensMusicAndNeverReplacesNavigation() {
        val auto = CompanionAutoMusic()
        assertFalse(auto.shouldSelect(playing.copy(title = ""), -1))
        assertFalse(auto.shouldSelect(playing.copy(playback = CompanionMusic.Playback.PAUSED), -1))
        assertFalse(auto.shouldSelect(playing.copy(playback = CompanionMusic.Playback.BUFFERING), -1))
        assertFalse(auto.shouldSelect(playing, 1))
        assertTrue(auto.shouldSelect(playing, -1))
    }

    @Test fun aUserCanLeaveTheMusicPageUntilPlaybackRestarts() {
        val auto = CompanionAutoMusic()
        assertFalse(auto.shouldSelect(playing, 0))
        assertFalse(auto.shouldSelect(playing.copy(line = "另一句歌词"), -1))
        auto.observe(playing.copy(playback = CompanionMusic.Playback.BUFFERING))
        assertFalse(auto.shouldSelect(playing, -1))
        auto.observe(playing.copy(playback = CompanionMusic.Playback.PAUSED))
        assertTrue(auto.shouldSelect(playing, -1))
        auto.selected()
        assertFalse(auto.shouldSelect(playing, -1))
    }

    @Test fun permissionGuideRespectsExistingDisabledSettingAndSkip() {
        assertFalse(CompanionPermissionGuide.alreadyHandled(shown = false, enabled = true))
        assertTrue(CompanionPermissionGuide.alreadyHandled(shown = true, enabled = true))
        assertTrue(CompanionPermissionGuide.alreadyHandled(shown = false, enabled = false))
    }

    @Test fun connectionRecoveryAndPermissionRevocationClearPriorPlayback() {
        val auto = CompanionAutoMusic()
        auto.selected()
        auto.reset()
        assertTrue(auto.shouldSelect(playing, -1))
        auto.selected()
        auto.observe(CompanionMusic.State())
        assertTrue(auto.shouldSelect(playing, -1))
    }
}
