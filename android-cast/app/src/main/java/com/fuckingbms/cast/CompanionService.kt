package com.fuckingbms.cast

import android.Manifest
import android.app.*
import android.bluetooth.BluetoothManager
import android.graphics.Bitmap
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.content.pm.ServiceInfo
import android.location.Location
import android.location.LocationListener
import android.location.LocationManager
import android.media.AudioManager
import android.os.*
import org.json.JSONObject
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicLong

/** Syncs music and navigation to the panel while the app is backgrounded. */
class CompanionService : Service(), LocationListener {
    private val handler = Handler(Looper.getMainLooper())
    private val frames = Executors.newSingleThreadExecutor()
    private val riding by lazy { CompanionRiding(this) }
    private val sending = AtomicBoolean(false)
    private val refreshDevice = AtomicBoolean(true)
    private val clearNavigation = AtomicBoolean(false)
    private val navigationFrameDirty = AtomicBoolean(false)
    private val generation = AtomicLong(0)
    private lateinit var ble: DeviceBleSession
    private var wifiHost: String? = null
    private var wifiTransport: DeviceTransport? = null
    private var verifiedTransport: DeviceTransport? = null
    private var phoneVolumeLink: DeviceBleStatus? = null
    private var retryWifiAt = 0L
    private var width = 0; private var height = 0; private var musicHeight = 0
    private var httpChunkBytes = CompanionFrame.DEFAULT_CHUNK_BYTES
    private var panelSkips = 0L
    private var musicRows = false
    private var musicProgress = false
    private data class SentMusicRows(
        val id: Int,
        val track: CompanionMusic.State,
        val playback: Int,
        val positionMs: Long,
        val durationMs: Long,
        val positionUpdatedAtMs: Long,
    )
    private var sentMusicRows: SentMusicRows? = null
    private var musicCleared = false
    private var lastPing = 0L; private var lastReconnect = 0L
    private var reconnectDelayMs = 15_000L
    private var lastInfo = 0L; private var displaySlot = -1; private var displayBootId = 0L
    private var lastFrame = 0L; private var lastRouteRequest = 0L
    @Volatile private var running = true
    @Volatile private var navigator: LocalNavigator? = null
    @Volatile private var progress: NavProgress? = null
    @Volatile private var target: NavPoint? = null
    private var destinationName = ""
    @Volatile private var requestedPage = -1
    @Volatile private var routing = false
    @Volatile private var waitingForRouteFix = false
    private var location: Location? = null
    private val prefs by lazy { getSharedPreferences("companion",MODE_PRIVATE) }
    private val locations by lazy { getSystemService(Context.LOCATION_SERVICE) as LocationManager }
    private val audioManager by lazy { getSystemService(AudioManager::class.java) }
    private val phoneVolume = CompanionPhoneVolume(
        read = {
            audioManager?.let { audio ->
                CompanionPhoneVolume.Steps(
                    audio.getStreamMinVolume(AudioManager.STREAM_MUSIC),
                    audio.getStreamMaxVolume(AudioManager.STREAM_MUSIC),
                    audio.getStreamVolume(AudioManager.STREAM_MUSIC),
                )
            }
        },
        write = { index ->
            audioManager?.let { audio ->
                if (!audio.isVolumeFixed) audio.setStreamVolume(AudioManager.STREAM_MUSIC, index, 0)
            }
        },
        onAudioError = { error -> android.util.Log.d("CompanionSync", "读取或调整媒体音量失败", error) },
    )

    override fun onCreate() {
        super.onCreate(); active = this
        ble = CompanionLink.observe(this,this) { state,_ ->
            if (state == DeviceBleState.CONNECTED) refreshDevice.set(true)
        }
        (getSystemService(Context.NOTIFICATION_SERVICE) as NotificationManager).createNotificationChannel(
            NotificationChannel("companion","音乐与导航",NotificationManager.IMPORTANCE_LOW))
        foreground(false)
        CompanionMusic.onMediaChanged = ::wakeSync
        wakeSync()
    }

    private fun foreground(navigating: Boolean) {
        val open = PendingIntent.getActivity(this,0,Intent(this,CompanionActivity::class.java),PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT)
        val stop = PendingIntent.getService(this,1,Intent(this,CompanionService::class.java).setAction("STOP"),PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT)
        val notification = Notification.Builder(this,"companion").setSmallIcon(android.R.drawable.ic_media_play)
            .setContentTitle(if (navigating) "本地导航进行中" else "音乐同步已开启")
            .setContentText(if (navigating) destinationName else "同步歌名、歌手与播放状态")
            .setContentIntent(open).setOngoing(true).addAction(Notification.Action.Builder(null,"停止",stop).build()).build()
        var types = ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE
        if (navigating) types = types or ServiceInfo.FOREGROUND_SERVICE_TYPE_LOCATION
        startForeground(52,notification,types)
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        when (intent?.action) {
            "STOP" -> { prefs.edit().putBoolean("enabled",false).apply(); stopSelf(); return START_NOT_STICKY }
            "NAV_STOP" -> stopNavigation()
            "NAV_START" -> startNavigation(intent.getStringExtra("destination").orEmpty(), NavigationDestination.gcjPoint(
                intent.getDoubleExtra(NavigationDestination.EXTRA_LONGITUDE, Double.NaN),
                intent.getDoubleExtra(NavigationDestination.EXTRA_LATITUDE, Double.NaN),
            ))
        }
        return START_STICKY
    }

    private fun wakeSync() {
        if (!running) return
        handler.removeCallbacks(tick)
        handler.post(tick)
    }

    private val tick = object : Runnable {
        override fun run() {
            if (!running) return
            handler.removeCallbacks(this)
            val now = SystemClock.elapsedRealtime()
            if (!ble.connected && ble.state != DeviceBleState.CONNECTING && ble.state != DeviceBleState.SCANNING &&
                now-lastReconnect >= reconnectDelayMs) {
                lastReconnect=now
                val adapter = (getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager).adapter
                if (adapter?.isEnabled == true && DeviceBleSession.hasPermissions(this@CompanionService)) {
                    val rememberedMac = getSharedPreferences("ble",MODE_PRIVATE).getString("last_mac",null)
                    if (!rememberedMac.isNullOrBlank()) {
                        ble.autoConnect()
                        reconnectDelayMs = (reconnectDelayMs * 2).coerceAtMost(300_000L)
                    }
                }
            } else if (ble.connected) {
                reconnectDelayMs = 15_000L
            }
            val gps=location
            if (navigator != null && gps != null && progress?.arrived != true && now-gps.elapsedRealtimeNanos/1000000 > 15000) {
                progress=progress?.copy(reliable=false,offRoute=false)
                navigationStatus="GPS 信号中断"
            }
            val media = CompanionMusic.refresh(this@CompanionService).copy(positionMs = 0)
            val host = rememberedWifiHost(this@CompanionService)
            if ((ble.connected || host != null || (previewVisible && navigator != null)) && sending.compareAndSet(false,true)) {
                val epoch = generation.get()
                frames.execute {
                    var attemptedMusic: CompanionMusic.State? = null
                    try { attemptedMusic = syncDisplay(host, now, epoch) }
                    finally {
                        sending.set(false)
                        if (running && attemptedMusic != null && CompanionMusic.state != attemptedMusic) {
                            handler.post { wakeSync() }
                        }
                    }
                }
            }
            handler.postDelayed(this, 600L)
        }
    }

    private fun syncDisplay(host: String?, now: Long, epoch: Long): CompanionMusic.State? {
        fun isCasting() = when (CastService.currentState) {
            CastService.STATE_CONNECTING, CastService.STATE_RETRYING, CastService.STATE_STREAMING -> true
            else -> false
        }
        val casting = isCasting()
        if (casting) lastInfo = 0
        val skipsAtStart = panelSkips
        if (host != wifiHost) {
            wifiHost = host
            wifiTransport = host?.let(DeviceApi::httpTransport)
            retryWifiAt = 0L
        }
        val candidate = when {
            casting -> null
            ble.connected -> ble
            else -> wifiTransport?.takeIf { now >= retryWifiAt }
        }
        val transport = candidate?.takeIf {
            try {
                val refresh = refreshDevice.getAndSet(false)
                if (it !== verifiedTransport || refresh) {
                    verifiedTransport = null
                    phoneVolumeLink = null
                    phoneVolume.reset()
                    sentMusicRows = null; musicCleared = false
                    lastInfo = 0; lastPing = 0; lastFrame = 0
                }
                if (lastInfo == 0L || now-lastInfo >= 1200) pollDevice(it)
                else reportPhoneVolume(it)
                verifiedTransport = it
                true
            } catch (error: Exception) {
                disconnectDisplay(it,error)
                false
            }
        }
        fun cancelled() = !running || isCasting() || generation.get() != epoch || when (transport) {
            null -> true
            ble -> !ble.connected || refreshDevice.get()
            else -> rememberedWifiHost(this@CompanionService) != host
        }
        var attemptedMusic: CompanionMusic.State? = null
        try {
            if (transport != null && !cancelled() && clearNavigation.compareAndSet(true,false)) {
                try { transport.request("POST","/api/companion",JSONObject().put("op","clear").put("slot",1)) }
                catch (error: Exception) { clearNavigation.set(true); throw error }
            }
            val page = requestedPage
            if (transport != null && page >= 0 && !cancelled()) {
                transport.request("POST","/api/companion",JSONObject().put("op","select").put("slot",page))
                if (requestedPage == page) requestedPage = -1
                pollDevice(transport)
            }
            fun pollDuringFrame() {
                if (transport != null && SystemClock.elapsedRealtime()-lastInfo >= 1200) pollDevice(transport)
            }
            val music = CompanionMusic.state
            val chunkBytes = if (transport === ble) CompanionFrame.DEFAULT_CHUNK_BYTES else httpChunkBytes
            if (transport != null && musicRows && displaySlot == 0 && panelSkips == skipsAtStart && !cancelled()) {
                attemptedMusic = music
                val frameWidth = width
                val frameHeight = musicHeight
                val bootId = displayBootId
                fun obsolete() = cancelled() || displaySlot != 0 || requestedPage >= 0 || !musicRows ||
                    (transport !== ble && ble.connected) || width != frameWidth || musicHeight != frameHeight ||
                    displayBootId != bootId || panelSkips != skipsAtStart ||
                    !CompanionMusicRows.sameTrack(music, CompanionMusic.state)
                fun validate() {
                    if (obsolete()) throw CompanionFrame.Cancelled()
                    pollDuringFrame()
                    if (obsolete()) throw CompanionFrame.Cancelled()
                }
                if (music.title.isBlank()) {
                    if (!musicCleared) {
                        validate()
                        transport.request("POST","/api/companion",JSONObject().put("op","clear").put("slot",0))
                        musicCleared = true
                        sentMusicRows = null
                    }
                } else {
                    musicCleared = false
                    syncMusicRows(music, frameWidth, frameHeight) { packet ->
                        validate()
                        if (transport === ble) ble.sendMusic(packet) else DeviceApi.sendMusic(checkNotNull(host), packet)
                    }
                }
            }
            val nav = navigator; val position = progress
            if (nav != null && position != null && ((transport != null && displaySlot == 1) || previewVisible) &&
                (navigationFrameDirty.getAndSet(false) || now-lastFrame >= 2500) && running && generation.get() == epoch) {
                val theme = CompanionNavigationTheme.read(prefs)
                val zoom = prefs.getInt("navigation_zoom", 15).coerceIn(13, 17)
                CompanionNavigationFrame.render(this@CompanionService, if (width > 0) width else 320,
                    if (height > 0) height else 480, nav, position, theme, zoom) {
                    navigationFrameDirty.set(true)
                    wakeSync()
                }.let { image ->
                    try {
                        if (previewVisible) preview=image.copy(Bitmap.Config.ARGB_8888,false)
                        if (transport != null && displaySlot == 1 && !cancelled()) {
                            CompanionFrame.send(transport, 1, image, {
                                cancelled() || displaySlot != 1 || CompanionNavigationTheme.read(prefs) != theme ||
                                    prefs.getInt("navigation_zoom", 15).coerceIn(13, 17) != zoom
                            },
                                ::pollDuringFrame, chunkBytes = chunkBytes)
                        }
                    } finally { image.recycle() }
                }
                lastFrame=now
            }
            if (transport != null && now-lastPing >= 10000 && !cancelled()) {
                for (slot in 0..1) transport.request("POST","/api/companion",JSONObject().put("op","ping").put("slot",slot))
                lastPing=now
            }
            val link = when (transport) {
                null -> if (casting) "投屏中 · 暂停仪表同步" else if (navigator != null) "手机导航中 · 等待设备连接" else "等待设备连接"
                ble -> "蓝牙已连接 · 自动同步"
                else -> "Wi-Fi 已连接 · 自动同步"
            }
            linkStatus = if (transport != null && !musicRows) "$link · 音乐同步需更新设备固件" else link
        } catch (_: CompanionFrame.Cancelled) {
            // 未提交的帧仍在设备的接收区，保留上次成功提交的显示记录。
        } catch (error: Exception) {
            if (transport != null) disconnectDisplay(transport,error)
            else android.util.Log.d("CompanionSync", "Navigation preview failed: ${error.message}")
        }
        return attemptedMusic
    }

    private fun syncMusicRows(music: CompanionMusic.State, frameWidth: Int, frameHeight: Int, send: (ByteArray) -> Unit) {
        val rows = CompanionMusicRows
        var sent = sentMusicRows
        if (sent == null || !rows.sameTrack(sent.track, music)) {
            val track = rows.nextTrack()
            val playback = rows.playbackCode(music.playback)
            sentMusicRows = null
            send(rows.start(track, playback))
            rows.writeRow(track, CompanionMusicRows.Field.TITLE, frameWidth, frameHeight, music.title, send)
            rows.writeRow(track, CompanionMusicRows.Field.ARTIST, frameWidth, frameHeight, music.artist, send)
            send(rows.commit(track))
            sent = SentMusicRows(track, music, playback, music.positionMs, music.durationMs,
                music.positionUpdatedAtMs)
            sentMusicRows = sent
            if (musicProgress) send(rows.progress(track, playback, music.positionMs, music.durationMs))
        }
        val latest = CompanionMusic.state
        if (!rows.sameTrack(music, latest)) throw CompanionFrame.Cancelled()
        val playback = rows.playbackCode(latest.playback)
        val progressChanged = playback != sent.playback || latest.durationMs != sent.durationMs ||
            latest.positionUpdatedAtMs != sent.positionUpdatedAtMs ||
            kotlin.math.abs(latest.positionMs - sent.positionMs) >= 800L
        if (musicProgress && progressChanged) {
            send(rows.progress(sent.id, playback, latest.positionMs, latest.durationMs))
            sentMusicRows = sent.copy(
                playback = playback,
                positionMs = latest.positionMs,
                durationMs = latest.durationMs,
                positionUpdatedAtMs = latest.positionUpdatedAtMs,
            )
        } else if (!musicProgress && playback != sent.playback) {
            send(rows.playback(sent.id, playback))
            sentMusicRows = sent.copy(playback = playback)
        }
    }

    private fun disconnectDisplay(transport: DeviceTransport, error: Exception) {
        verifiedTransport = null
        if (transport !== ble) retryWifiAt = SystemClock.elapsedRealtime()+3000
        linkStatus = if (ble.connected) "等待设备支持同步协议" else "等待设备连接"
        android.util.Log.d("CompanionSync", "${if (transport === ble) "BLE" else "Wi-Fi"} sync interrupted: ${error.message}")
    }

    private fun phoneVolumeEnabled(transport: DeviceTransport): Boolean =
        transport === ble && running && phoneVolumeLink === ble.status

    private fun reportPhoneVolume(transport: DeviceTransport, force: Boolean = false) {
        if (phoneVolumeEnabled(transport)) phoneVolume.report(transport, SystemClock.elapsedRealtime(), force)
    }

    private fun pollDevice(transport: DeviceTransport) {
        val bleLink = ble.status.takeIf { transport === ble && it.state == DeviceBleState.CONNECTED }
        val info = JSONObject(transport.request("GET","/api/companion",null))
        require(info.optInt("version") == 1 && info.optString("encoding") == "rle4")
        val w = info.getInt("width"); val h = info.getInt("height")
        require(w in 2..480 && w%2 == 0 && h in 1..480 && w*h <= 153600)
        val bootId=info.optLong("boot_id")
        // BLE 会话对象会复用，能力和上报记录随当前连接状态重置。
        val volumeLink = bleLink?.takeIf { it === ble.status && info.opt("phone_volume") == true }
        if (volumeLink !== phoneVolumeLink || bootId != displayBootId) phoneVolume.reset()
        phoneVolumeLink = volumeLink
        val actionId=info.optLong("action_id",0)
        val action = info.optInt("action")
        val volumeAction = actionId != 0L && action == 6
        if (actionId != 0L && (!volumeAction || phoneVolumeEnabled(transport))) {
            val token="$bootId:$actionId"
            if (prefs.getString("last_action","") != token) {
                check(prefs.edit().putString("last_action",token).commit())
                when (action) {
                    7 -> {
                        val currentZoom = prefs.getInt("navigation_zoom", 15).coerceIn(13, 17)
                        val nextZoom = if (currentZoom == 17) 13 else currentZoom + 1
                        check(prefs.edit().putInt("navigation_zoom", nextZoom).commit())
                        navigationFrameDirty.set(true)
                    }
                    20, 21, 22 -> {
                        val themeId = when (action) {
                            20 -> "google"
                            21 -> "dragon_ball"
                            else -> "gta"
                        }
                        check(prefs.edit().putString(CompanionNavigationTheme.PREF_KEY, themeId).commit())
                        navigationFrameDirty.set(true)
                    }
                    1, 3 -> {
                        panelSkips++
                        CompanionMusic.control(if (action == 1) "previous" else "next")
                    }
                    2 -> CompanionMusic.control("toggle")
                    4,5 -> (getSystemService(Context.AUDIO_SERVICE) as AudioManager).adjustStreamVolume(
                        AudioManager.STREAM_MUSIC,if (action == 4) -1 else 1,0)
                    6 -> if (phoneVolumeEnabled(transport)) {
                        val percent = info.optInt("action_value", -1)
                        if (percent in 0..100) phoneVolume.apply(percent)
                    }
                }
            }
            if (!volumeAction || phoneVolumeEnabled(transport)) {
                transport.request("POST","/api/companion",JSONObject().put("op","ack").put("slot",0).put("frame",actionId))
            }
        }
        reportPhoneVolume(transport, force = volumeAction)
        val slot=info.optInt("page",-1)
        val frameHeight=info.getInt("music_height").coerceIn(1,h)
        val rows = info.optBoolean("music_rows")
        val progress = info.optBoolean("music_progress")
        if (slot != displaySlot || w != width || h != height || frameHeight != musicHeight ||
            bootId != displayBootId || rows != musicRows || progress != musicProgress) {
            sentMusicRows = null; musicCleared = false; lastFrame = 0
        }
        musicRows = rows
        musicProgress = progress
        displaySlot=slot; displayBootId=bootId; lastInfo=SystemClock.elapsedRealtime()
        width=w; height=h; musicHeight=frameHeight
        httpChunkBytes = if (transport === ble) CompanionFrame.DEFAULT_CHUNK_BYTES else CompanionFrame.httpChunkBytes(info)
    }

    private fun startNavigation(query: String, selectedPoint: NavPoint?) {
        if (query.isBlank() || routing) return
        generation.incrementAndGet(); clearNavigation.set(true); navigator=null; progress=null; preview=null
        if (checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION) != PackageManager.PERMISSION_GRANTED) {
            navigationStatus="请允许精确定位后再开始导航"; return
        }
        try {
            foreground(true)
            listOf(LocationManager.GPS_PROVIDER, LocationManager.NETWORK_PROVIDER).forEach { provider ->
                runCatching { locations.requestLocationUpdates(provider,1000L,0f,this,Looper.getMainLooper()) }
            }
            location = listOf(LocationManager.GPS_PROVIDER,LocationManager.NETWORK_PROVIDER).mapNotNull {
                runCatching { locations.getLastKnownLocation(it) }.getOrNull()
            }.filter { it.hasAccuracy() && it.accuracy in 0f..40f &&
                SystemClock.elapsedRealtimeNanos() - it.elapsedRealtimeNanos < 15_000_000_000L }
                .maxByOrNull { it.elapsedRealtimeNanos }
        } catch (_: Exception) { navigationStatus="定位不可用，请开启系统定位"; return }
        destinationName=query.take(160); target=selectedPoint; waitingForRouteFix=true
        navigationStatus = "GPS 定位中"
        val gps = location
        if (gps != null) {
            waitingForRouteFix = false
            requestRoute(gps, false)
        } else {
            riding.prepare()
        }
    }

    private fun requestRoute(gps: Location, automatic: Boolean) {
        if (routing || !running || destinationName.isBlank()) return
        val now = SystemClock.elapsedRealtime()
        if (lastRouteRequest != 0L && now-lastRouteRequest < if (automatic) 120000 else 10000) {
            if (!automatic) navigationStatus="请求过于频繁，请十秒后再试"
            return
        }
        val day = java.text.SimpleDateFormat("yyyy-MM-dd",java.util.Locale.ROOT).format(java.util.Date())
        val calls = if (prefs.getString("budget_day","") == day) prefs.getInt("route_calls",0) else 0
        if (calls >= 20) { navigationStatus="今日已请求 20 次路线，已暂停自动重算"; return }
        // Count attempts, including failures; retries also consume provider quotas.
        prefs.edit().putString("budget_day",day).putInt("route_calls",calls+1).apply()
        lastRouteRequest=now; routing=true; navigationStatus=if (automatic) "偏航确认，正在重算" else "正在获取路线（仅本次请求）"
        val epoch = generation.get(); val name = destinationName
        riding.request(NavPoint(gps.latitude,gps.longitude),target,name) { result ->
                routing=false
                if (!running || epoch != generation.get()) return@request
                result.onSuccess { (destination,route) ->
                    val nav=LocalNavigator(route)
                    target=destination; navigator=nav
                    progress=nav.update(NavPoint(gps.latitude,gps.longitude),gps.accuracy,SystemClock.elapsedRealtime())
                    navigationStatus="导航中 · 本地定位 · 今日算路 ${calls+1}/20"; foreground(true)
                    requestedPage=1; lastInfo=0
                    refreshNavigationFrame()
                }.onFailure { navigationStatus=it.message?.take(160) ?: "算路失败，请稍后重试" }
        }
    }

    override fun onLocationChanged(value: Location) {
        if (SystemClock.elapsedRealtimeNanos()-value.elapsedRealtimeNanos > 15_000_000_000L) return
        location=value
        val nav = navigator
        if (nav == null) {
            if (waitingForRouteFix && value.hasAccuracy() && value.accuracy in 0f..40f && destinationName.isNotBlank()) {
                waitingForRouteFix=false; requestRoute(value,false)
            }
            return
        }
        val state=nav.update(NavPoint(value.latitude,value.longitude),value.accuracy,SystemClock.elapsedRealtime())
        progress=state
        navigationStatus=when {
            state.arrived -> "已到达 ${nav.route.destination}"
            !state.reliable -> "GPS 定位中"
            state.offRoute -> "确认偏航，等待重算冷却"
            else -> "${CompanionNavigationFrame.distance(state.turnDistance)} · ${state.instruction}"
        }
        if (state.offRoute) requestRoute(value,true)
        if (state.arrived) locations.removeUpdates(this)
    }

    private fun stopNavigation() {
        generation.incrementAndGet(); clearNavigation.set(true); navigator=null; progress=null; preview=null; target=null; destinationName=""; waitingForRouteFix=false
        requestedPage = -1
        riding.cancel(); routing=false
        locations.removeUpdates(this); navigationStatus="导航未开始"; foreground(false)
    }

    override fun onDestroy() {
        CompanionMusic.onMediaChanged = null
        running=false; generation.incrementAndGet(); handler.removeCallbacksAndMessages(null)
        locations.removeUpdates(this); CompanionLink.remove(this); active=null
        frames.execute {
            val transport = verifiedTransport
            if (transport != null) for (slot in 0..1) runCatching {
                transport.request("POST","/api/companion",JSONObject().put("op","clear").put("slot",slot))
            }
        }
        frames.shutdown(); riding.close(); super.onDestroy()
    }
    override fun onBind(intent: Intent?) = null

    companion object {
        @Volatile var previewVisible=false
        @Volatile var preview: Bitmap? = null; private set
        @Volatile private var active: CompanionService? = null
        @Volatile var linkStatus="等待设备连接"; private set
        @Volatile var navigationStatus="导航未开始"; private set
        internal fun rememberedWifiHost(context: Context): String? =
            context.getSharedPreferences("companion",MODE_PRIVATE).getString("wifi_host",null)

        fun rememberWifiDevice(context: Context, host: String) {
            if (rememberedWifiHost(context) != host) {
                context.getSharedPreferences("companion",MODE_PRIVATE).edit().putString("wifi_host",host).apply()
            }
        }

        fun canSync(context: Context) = rememberedWifiHost(context) != null || DeviceBleSession.hasPermissions(context)

        fun startWhenAllowed(context: Context) {
            if (canSync(context) && context.getSharedPreferences("companion",MODE_PRIVATE).getBoolean("enabled",true)) {
                runCatching { context.startForegroundService(Intent(context,CompanionService::class.java)) }
            }
        }
        internal fun refreshNavigationFrame() {
            active?.let { service ->
                service.navigationFrameDirty.set(true)
                service.wakeSync()
            }
        }

        fun isRunning() = active != null

    }
}
