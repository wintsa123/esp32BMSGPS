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
import android.os.Handler
import android.os.Looper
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
        val lyrics: List<Lyrics.PublishedText>
    )

    private data class Session(
        val controller: MediaController,
        val metadata: MediaMetadata?,
        val playback: PlaybackState?,
        val title: String,
        val artist: String
    )

    private data class PublishedTrack(val title: String, val artist: String, val sources: List<Lyrics.PublishedText>)

    // Android 未定义标准歌词键。仅兼容发布者明确写入歌词的现有扩展键。
    private val lyricKeys = listOf("android.media.metadata.LYRICS", "android.media.metadata.LYRIC", "android.lyrics", "lyrics", "lyric")
    private const val FLYME_LYRIC_FLAGS = 0x1000000 or 0x2000000
    private const val MEDIA_CHANGE_DELAY_MS = 75L
    private val notices = linkedMapOf<String, Notice>()
    @Volatile private var controller: MediaController? = null
    private var localTrack = State()
    private var publishedTrack: PublishedTrack? = null
    private var publishedLyrics: Lyrics.Published? = null
    private var localLines = emptyList<Lyrics.Line>()
    @Volatile var state = State(); private set

    private val mainHandler by lazy { Handler(Looper.getMainLooper()) }
    private val dispatchMediaChange = Runnable { onMediaChanged?.invoke() }
    private var observedController: MediaController? = null
    private var observedSessionManager: MediaSessionManager? = null
    private val activeSessionsListener = MediaSessionManager.OnActiveSessionsChangedListener { signalMediaChange() }
    private val controllerCallback by lazy {
        object : MediaController.Callback() {
            override fun onMetadataChanged(metadata: MediaMetadata?) = signalMediaChange()
            override fun onPlaybackStateChanged(state: PlaybackState?) = signalMediaChange()
            override fun onSessionDestroyed() = signalMediaChange()
        }
    }

    // 主线程注册及移除。仅通知外部重新读取，避免在系统回调中刷新或传输。
    var onMediaChanged: (() -> Unit)? = null
        set(listener) {
            field = listener
            if (listener == null) {
                mainHandler.removeCallbacks(dispatchMediaChange)
                observedSessionManager?.removeOnActiveSessionsChangedListener(activeSessionsListener)
                observedSessionManager = null
            }
            observeController(controller)
        }

    private fun observeController(current: MediaController?) {
        val target = current.takeIf { onMediaChanged != null }
        if (target?.sessionToken == observedController?.sessionToken) return
        observedController?.unregisterCallback(controllerCallback)
        observedController = target
        target?.registerCallback(controllerCallback, mainHandler)
    }

    private fun observeActiveSessions(context: Context, listener: ComponentName) {
        if (onMediaChanged == null) return
        val manager = context.getSystemService(MediaSessionManager::class.java)
        if (observedSessionManager === manager) return
        observedSessionManager?.removeOnActiveSessionsChangedListener(activeSessionsListener)
        observedSessionManager = manager
        manager.addOnActiveSessionsChangedListener(activeSessionsListener, listener, mainHandler)
    }

    private fun signalMediaChange() {
        if (onMediaChanged != null && !mainHandler.hasCallbacks(dispatchMediaChange)) {
            mainHandler.postDelayed(dispatchMediaChange, MEDIA_CHANGE_DELAY_MS)
        }
    }

    fun hasAccess(context: Context): Boolean = context.getSystemService(NotificationManager::class.java)
        .isNotificationListenerAccessGranted(ComponentName(context, CompanionNotificationListener::class.java))

    fun importLyrics(title: String, text: String) {
        val track = state
        if (track.title.isBlank() || track.title != title) return
        localTrack = track
        localLines = Lyrics.parse(text)
        signalMediaChange()
    }

    fun refresh(context: Context): State {
        val listener = ComponentName(context, CompanionNotificationListener::class.java)
        val sessions = try {
            context.getSystemService(MediaSessionManager::class.java).getActiveSessions(listener)
        } catch (_: SecurityException) {
            observedSessionManager?.removeOnActiveSessionsChangedListener(activeSessionsListener)
            observedSessionManager = null
            if (!hasAccess(context)) {
                controller = null
                observeController(null)
                replaceNotices(emptyArray())
                return State().also { state = it }
            }
            emptyList()
        }
        observeActiveSessions(context, listener)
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
                val mediaNotices = snapshot.filter { it.token == media.sessionToken && it.packageName == media.packageName }
                val title = metadata?.text(MediaMetadata.METADATA_KEY_TITLE, MediaMetadata.METADATA_KEY_DISPLAY_TITLE)
                    ?: mediaNotices.firstOrNull { it.title.isNotBlank() }?.title.orEmpty()
                val artist = metadata?.text(MediaMetadata.METADATA_KEY_ARTIST, MediaMetadata.METADATA_KEY_DISPLAY_SUBTITLE)
                    ?: mediaNotices.firstOrNull { it.title == title && it.artist.isNotBlank() }?.artist.orEmpty()
                Session(media, metadata, media.playbackState, title, artist)
            }.getOrNull()
        }
        val previous = controller?.sessionToken
        val playing = candidates.filter { it.playback?.state == PlaybackState.STATE_PLAYING }
        val chosen = playing.firstOrNull { it.title.isNotBlank() } ?: playing.firstOrNull()
            ?: candidates.firstOrNull { it.title.isNotBlank() && it.playback?.state == PlaybackState.STATE_BUFFERING }
            ?: candidates.firstOrNull { it.title.isNotBlank() && it.controller.sessionToken == previous }
            ?: candidates.firstOrNull { it.title.isNotBlank() } ?: candidates.firstOrNull()
        controller = chosen?.controller
        observeController(controller)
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
        val hasLocalLyrics = title.isNotBlank() && title == localTrack.title && artist == localTrack.artist && packageName == localTrack.packageName
        val line = when {
            title.isBlank() -> ""
            hasLocalLyrics -> Lyrics.current(localLines, position)
            else -> readPublishedLyrics(chosen, snapshot, candidates)?.at(position).orEmpty()
        }
        return State(title, artist, line, playback, packageName, position).also { state = it }
    }

    private fun readPublishedLyrics(chosen: Session, snapshot: List<Notice>, candidates: List<Session>): Lyrics.Published? {
        val token = chosen.controller.sessionToken
        val packageName = chosen.controller.packageName
        val sources = buildList {
            val metadata = chosen.metadata
            if (metadata != null) {
                for (key in lyricKeys) metadata.text(key)?.let { add(Lyrics.PublishedText(it.take(Lyrics.MAX_TEXT_LENGTH))) }
            }
            // 无令牌的独立 LRC 通知需要同播放器的媒体通知确认曲名，且独立通知必须同时或更晚发布。
            val relatedMedia = snapshot.indexOfFirst {
                it.packageName == packageName && it.token == token && it.title == chosen.title &&
                    (it.artist.isBlank() || chosen.artist.isBlank() || it.artist == chosen.artist)
            }
            val uniqueTrack = candidates.count { it.controller.packageName == packageName && it.title == chosen.title } == 1
            for ((index, notice) in snapshot.withIndex()) {
                if (notice.lyrics.isEmpty() || notice.packageName != packageName || notice.title != chosen.title) continue
                if (notice.artist.isNotBlank() && chosen.artist.isNotBlank() && notice.artist != chosen.artist) continue
                if (notice.token == token || (notice.token == null && uniqueTrack && relatedMedia >= index)) addAll(notice.lyrics)
            }
        }
        val track = PublishedTrack(chosen.title, chosen.artist, sources)
        if (track != publishedTrack) {
            publishedTrack = track
            publishedLyrics = sources.firstNotNullOfOrNull { Lyrics.published(it, track.title, track.artist) }
        }
        return publishedLyrics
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

    // Flyme 开放文档 239 定义 Ticker 歌词。只在媒体会话令牌和曲名同样匹配时使用。
    internal fun flymeLyric(hasMediaSession: Boolean, flags: Int, tickerText: CharSequence?): String? =
        if (hasMediaSession && flags and FLYME_LYRIC_FLAGS == FLYME_LYRIC_FLAGS) {
            tickerText?.take(200)?.toString()?.trim()?.takeIf(String::isNotBlank)
        } else null

    private fun readNotice(notification: StatusBarNotification): Notice? = runCatching {
        val extras = notification.notification.extras ?: return null
        @Suppress("DEPRECATION")
        val token = if (Build.VERSION.SDK_INT >= 33) extras.getParcelable(Notification.EXTRA_MEDIA_SESSION, MediaSession.Token::class.java)
            else extras.getParcelable<MediaSession.Token>(Notification.EXTRA_MEDIA_SESSION)
        val lyrics = buildList {
            for (key in lyricKeys) {
                extras.text(key)?.let { add(Lyrics.PublishedText(it.take(Lyrics.MAX_TEXT_LENGTH), allowCurrentLine = token != null)) }
            }
            flymeLyric(token != null, notification.notification.flags, notification.notification.tickerText)
                ?.let { add(Lyrics.PublishedText(it)) }
        }
        if (token == null && lyrics.isEmpty()) return null
        val title = (extras.text(Notification.EXTRA_TITLE) ?: extras.text(Notification.EXTRA_TITLE_BIG)).orEmpty()
        val artist = (extras.text(MediaMetadata.METADATA_KEY_ARTIST)
            ?: if (token != null) extras.text(Notification.EXTRA_TEXT) else null).orEmpty()
        Notice(notification.packageName, token, title, artist, lyrics)
    }.getOrNull()

    fun notice(notification: StatusBarNotification, removed: Boolean = false) {
        val value = if (removed) null else readNotice(notification)
        val previous = synchronized(notices) {
            val existing = notices[notification.key]
            if (existing == value) return
            notices.remove(notification.key)
            if (value != null) notices[notification.key] = value
            existing
        }
        val current = controller
        if (current == null || previous?.packageName == current.packageName || value?.packageName == current.packageName ||
            previous?.token != null || value?.token != null) signalMediaChange()
    }

    fun replaceNotices(active: Array<out StatusBarNotification>) {
        val snapshot = active.sortedBy { it.postTime }.mapNotNull { notification ->
            readNotice(notification)?.let { notification.key to it }
        }
        synchronized(notices) {
            if (notices.entries.map { it.key to it.value } == snapshot) return
            notices.clear()
            notices.putAll(snapshot)
        }
        signalMediaChange()
    }
}

class CompanionNotificationListener : NotificationListenerService() {
    override fun onListenerConnected() { CompanionMusic.replaceNotices(activeNotifications.orEmpty()) }
    override fun onListenerDisconnected() { CompanionMusic.replaceNotices(emptyArray()) }
    override fun onNotificationPosted(sbn: StatusBarNotification) { CompanionMusic.notice(sbn) }
    override fun onNotificationRemoved(sbn: StatusBarNotification) { CompanionMusic.notice(sbn, true) }
}
