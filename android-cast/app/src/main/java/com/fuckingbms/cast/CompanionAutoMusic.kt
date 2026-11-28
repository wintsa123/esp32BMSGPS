package com.fuckingbms.cast

/** 一轮播放只主动切页一次，设备重连后可以恢复显示。 */
internal class CompanionAutoMusic {
    private var shown = false

    fun reset() { shown = false }

    fun observe(media: CompanionMusic.State) {
        if (media.title.isBlank() || media.playback == CompanionMusic.Playback.PAUSED ||
            media.playback == CompanionMusic.Playback.STOPPED) reset()
    }

    fun shouldSelect(media: CompanionMusic.State, slot: Int): Boolean {
        if (shown || media.title.isBlank() || media.playback != CompanionMusic.Playback.PLAYING) return false
        if (slot == 0) selected()
        return slot == -1
    }

    fun selected() { shown = true }
}
