package com.fuckingbms.cast

import android.app.Notification
import android.app.NotificationManager
import android.content.ComponentName
import android.content.Context
import android.media.MediaMetadata
import android.media.session.MediaController
import android.media.session.MediaSession
import android.media.session.MediaSessionManager
import android.media.session.PlaybackState
import android.os.Build
import android.os.Bundle
import android.os.SystemClock
import android.service.notification.NotificationListenerService
import android.service.notification.StatusBarNotification

internal object CompanionMusic {
    enum class Playback { UNKNOWN, PLAYING, PAUSED, BUFFERING, STOPPED }
    data class State(
        val title: String = "",
        val artist: String = "",
        val line: String = "",
        val playback: Playback = Playback.UNKNOWN,
        val packageName: String = "",
        val positionMs: Long = 0
    )

    private data class Notice(
        val packageName: String,
        val token: MediaSession.Token?,
        val title: String,
        val artist: String,
        val lyrics: String
    )

    private data class Session(
        val controller: MediaController,
        val metadata: MediaMetadata?,
        val playback: PlaybackState?,
        val title: String,
        val artist: String
    )

    private val lyricKeys = listOf("android.media.metadata.LYRICS", "android.media.metadata.LYRIC", "android.lyrics", "lyrics", "lyric")
    private val notices = linkedMapOf<String, Notice>()
    @Volatile private var controller: MediaController? = null
    private var localTrack = State()
    private var cachedRaw = ""
    private var cachedLines = emptyList<Lyrics.Line>()
    private var localLines = emptyList<Lyrics.Line>()
    @Volatile var state = State(); private set

    fun hasAccess(context: Context): Boolean = context.getSystemService(NotificationManager::class.java)
        .isNotificationListenerAccessGranted(ComponentName(context, CompanionNotificationListener::class.java))

    fun importLyrics(title: String, text: String) {
        val track = state
        if (track.title.isBlank() || track.title != title) return
        localTrack = track
        localLines = Lyrics.parse(text)
    }

    fun refresh(context: Context): State {
        val listener = ComponentName(context, CompanionNotificationListener::class.java)
        val sessions = try {
            context.getSystemService(MediaSessionManager::class.java).getActiveSessions(listener)
        } catch (_: SecurityException) {
            if (!hasAccess(context)) {
                controller = null
                replaceNotices(emptyArray())
                return State().also { state = it }
            }
            emptyList()
        }
        val snapshot = synchronized(notices) { notices.values.toList().asReversed() }
        val activeTokens = sessions.mapTo(mutableSetOf()) { it.sessionToken }
        // 有些播放器的通知包含会话令牌，但会话尚未出现在系统的活跃列表中。
        val notified = snapshot.mapNotNull { notice ->
            val token = notice.token ?: return@mapNotNull null
            if (!activeTokens.add(token)) return@mapNotNull null
            runCatching { MediaController(context, token).takeIf { it.packageName == notice.packageName } }.getOrNull()
        }
        val candidates = (sessions + notified).mapNotNull { media ->
            runCatching {
                val metadata = media.metadata
                val notice = snapshot.firstOrNull { it.token == media.sessionToken && it.packageName == media.packageName }
                val title = metadata?.text(MediaMetadata.METADATA_KEY_TITLE, MediaMetadata.METADATA_KEY_DISPLAY_TITLE)
                val matchingNotice = notice?.takeIf { title == null || it.title == title }
                val artist = metadata?.text(MediaMetadata.METADATA_KEY_ARTIST, MediaMetadata.METADATA_KEY_DISPLAY_SUBTITLE)
                Session(media, metadata, media.playbackState, title ?: notice?.title.orEmpty(), artist ?: matchingNotice?.artist.orEmpty())
            }.getOrNull()
        }
        val previous = controller?.sessionToken
        val playing = candidates.filter { it.playback?.state == PlaybackState.STATE_PLAYING }
        val chosen = playing.firstOrNull { it.title.isNotBlank() } ?: playing.firstOrNull()
            ?: candidates.firstOrNull { it.title.isNotBlank() && it.playback?.state == PlaybackState.STATE_BUFFERING }
            ?: candidates.firstOrNull { it.title.isNotBlank() && it.controller.sessionToken == previous }
            ?: candidates.firstOrNull { it.title.isNotBlank() } ?: candidates.firstOrNull()
        controller = chosen?.controller
        if (chosen == null) return State().also { state = it }

        val title = chosen.title.take(200)
        val artist = chosen.artist.take(200)
        val packageName = chosen.controller.packageName
        val playback = when (chosen.playback?.state) {
            PlaybackState.STATE_PLAYING, PlaybackState.STATE_FAST_FORWARDING, PlaybackState.STATE_REWINDING -> Playback.PLAYING
            PlaybackState.STATE_PAUSED -> Playback.PAUSED
            PlaybackState.STATE_BUFFERING, PlaybackState.STATE_CONNECTING -> Playback.BUFFERING
            PlaybackState.STATE_STOPPED -> Playback.STOPPED
            else -> Playback.UNKNOWN
        }
        val basePosition = chosen.playback?.position ?: PlaybackState.PLAYBACK_POSITION_UNKNOWN
        val elapsed = if (basePosition >= 0 && playback == Playback.PLAYING && chosen.playback != null && chosen.playback.lastPositionUpdateTime > 0) {
            ((SystemClock.elapsedRealtime() - chosen.playback.lastPositionUpdateTime).coerceAtLeast(0) * chosen.playback.playbackSpeed).toLong()
        } else 0L
        val position = (basePosition + elapsed).coerceAtLeast(0)
        val raw = (chosen.metadata?.text(*lyricKeys.toTypedArray()) ?: snapshot.firstOrNull {
            it.packageName == packageName && (it.token == null || it.token == chosen.controller.sessionToken) &&
                it.title == chosen.title && it.lyrics.isNotBlank()
        }?.lyrics).orEmpty().take(200000)
        if (raw != cachedRaw) {
            cachedRaw = raw
            cachedLines = Lyrics.parse(raw)
        }
        val hasLocalLyrics = title.isNotBlank() && title == localTrack.title && artist == localTrack.artist && packageName == localTrack.packageName
        val line = when {
            title.isBlank() -> ""
            hasLocalLyrics -> Lyrics.current(localLines, position)
            cachedLines.isNotEmpty() -> Lyrics.current(cachedLines, position)
            else -> raw.lineSequence().firstOrNull { it.isNotBlank() }.orEmpty().trim().take(200)
        }
        return State(title, artist, line, playback, packageName, position).also { state = it }
    }

    fun control(action: String) {
        val current = controller ?: return
        val controls = current.transportControls
        when (action) {
            "previous" -> controls.skipToPrevious()
            "next" -> controls.skipToNext()
            "toggle" -> when (current.playbackState?.state) {
                PlaybackState.STATE_PLAYING, PlaybackState.STATE_BUFFERING, PlaybackState.STATE_CONNECTING,
                PlaybackState.STATE_FAST_FORWARDING, PlaybackState.STATE_REWINDING -> controls.pause()
                null, PlaybackState.STATE_NONE -> Unit
                else -> controls.play()
            }
        }
    }

    private fun MediaMetadata.text(vararg keys: String): String? = keys.firstNotNullOfOrNull { key ->
        runCatching { getText(key)?.toString()?.trim()?.takeIf(String::isNotBlank) }.getOrNull()
    }

    private fun Bundle.text(key: String): String? = getCharSequence(key)?.toString()?.trim()?.takeIf(String::isNotBlank)

    private fun readNotice(notification: StatusBarNotification): Notice? = runCatching {
        val extras = notification.notification.extras ?: return null
        @Suppress("DEPRECATION")
        val token = if (Build.VERSION.SDK_INT >= 33) extras.getParcelable(Notification.EXTRA_MEDIA_SESSION, MediaSession.Token::class.java)
            else extras.getParcelable<MediaSession.Token>(Notification.EXTRA_MEDIA_SESSION)
        // 普通通知正文不能当作歌词，只有媒体会话能提供标题与歌手的后备来源。
        val lyrics = lyricKeys.firstNotNullOfOrNull { key -> extras.text(key) }.orEmpty().take(200000)
        if (token == null && lyrics.isBlank()) return null
        val title = (extras.text(Notification.EXTRA_TITLE) ?: extras.text(Notification.EXTRA_TITLE_BIG)).orEmpty()
        val artist = if (token != null) extras.text(Notification.EXTRA_TEXT).orEmpty() else ""
        Notice(notification.packageName, token, title, artist, lyrics)
    }.getOrNull()

    fun notice(notification: StatusBarNotification, removed: Boolean = false) {
        val value = if (removed) null else readNotice(notification)
        synchronized(notices) {
            notices.remove(notification.key)
            if (value != null) notices[notification.key] = value
        }
    }

    fun replaceNotices(active: Array<out StatusBarNotification>) {
        val snapshot = active.sortedBy { it.postTime }.mapNotNull { notification ->
            readNotice(notification)?.let { notification.key to it }
        }
        synchronized(notices) {
            notices.clear()
            notices.putAll(snapshot)
        }
    }
}

class CompanionNotificationListener : NotificationListenerService() {
    override fun onListenerConnected() { CompanionMusic.replaceNotices(activeNotifications.orEmpty()) }
    override fun onListenerDisconnected() { CompanionMusic.replaceNotices(emptyArray()) }
    override fun onNotificationPosted(sbn: StatusBarNotification) { CompanionMusic.notice(sbn) }
    override fun onNotificationRemoved(sbn: StatusBarNotification) { CompanionMusic.notice(sbn, true) }
}
