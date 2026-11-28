package com.fuckingbms.cast

import android.Manifest
import android.app.Activity
import android.content.Intent
import android.content.pm.PackageManager
import android.content.res.ColorStateList
import android.content.res.Configuration
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.BitmapDrawable
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.RippleDrawable
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.provider.Settings
import android.text.Editable
import android.text.InputType
import android.text.TextUtils
import android.text.TextWatcher
import android.view.Gravity
import android.view.View
import android.view.WindowInsets
import android.view.WindowInsetsController
import android.view.inputmethod.EditorInfo
import android.widget.Button
import android.widget.EditText
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.Switch
import android.widget.TextView
import android.widget.Toast

/** 每次从主页打开一个功能，音乐、导航和同步设置各有自己的页面。 */
class CompanionActivity : Activity() {
    private val prefs by lazy { getSharedPreferences("companion", MODE_PRIVATE) }
    private val handler = Handler(Looper.getMainLooper())
    private lateinit var content: LinearLayout
    private lateinit var status: TextView
    private lateinit var theme: CompanionTheme
    private lateinit var page: String
    private var english = false
    private var musicTitle: TextView? = null
    private var musicArtist: TextView? = null
    private var musicLyric: TextView? = null
    private var mediaAccess: Button? = null
    private var playbackButton: Button? = null
    private var navigation: TextView? = null
    private var preview: ImageView? = null
    private var pendingDestination: NavigationDestination? = null
    private var destinationRiding: CompanionRiding? = null
    private var clearDestinationSuggestions: (() -> Unit)? = null
    private fun t(zh: String, en: String) = if (english) en else zh
    private fun dp(n: Int) = (n * resources.displayMetrics.density).toInt()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        english = intent.getStringExtra("language") == "en"
        page = intent.getStringExtra("page")?.takeIf { it == "navigation" || it == "settings" } ?: "music"
        val systemDark = resources.configuration.uiMode and Configuration.UI_MODE_NIGHT_MASK == Configuration.UI_MODE_NIGHT_YES
        theme = CompanionTheme.fromDashboard(
            intent.getBooleanExtra(CompanionTheme.EXTRA_DARK, systemDark),
            intent.getStringExtra(CompanionTheme.EXTRA_COLORS),
        )
        val title = when (page) {
            "navigation" -> t("实时导航", "Navigation")
            "settings" -> t("同步与地图设置", "Sync & map settings")
            else -> t("音乐与歌词", "Music & lyrics")
        }
        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(theme.page)
        }
        val header = LinearLayout(this).apply {
            gravity = Gravity.CENTER_VERTICAL
            setPadding(dp(16), 0, dp(16), 0)
        }
        val back = button("‹", textOnly = true) { finish() }.apply {
            textSize = 28f
            contentDescription = t("返回", "Back")
        }
        header.addView(back, LinearLayout.LayoutParams(dp(48), dp(48)))
        header.addView(label(title, 20).apply {
            gravity = Gravity.CENTER
            isAccessibilityHeading = true
        }, LinearLayout.LayoutParams(0, -2, 1f))
        header.addView(View(this), LinearLayout.LayoutParams(dp(48), dp(48)))
        root.addView(header, LinearLayout.LayoutParams(-1, -2))

        val scroll = ScrollView(this).apply {
            isFillViewport = true
            clipToPadding = false
        }
        content = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            isFocusableInTouchMode = true
            setPadding(dp(16), dp(8), dp(16), dp(20))
        }
        status = label("", 13, theme.muted).apply { setPadding(dp(4), dp(4), dp(4), dp(12)) }
        content.addView(status)
        scroll.addView(content)
        root.addView(scroll, LinearLayout.LayoutParams(-1, 0, 1f))
        setContentView(root)
        applySystemBarTheme(root)
        when (page) {
            "navigation" -> showNavigation()
            "settings" -> showSettings()
            else -> showMusic()
        }
        if (savedInstanceState == null) content.requestFocus()
        update()
    }

    @Suppress("DEPRECATION")
    private fun applySystemBarTheme(root: View) {
        if (Build.VERSION.SDK_INT < 35) {
            window.statusBarColor = theme.page
            window.navigationBarColor = theme.page
        }
        if (Build.VERSION.SDK_INT >= 30) {
            window.setDecorFitsSystemWindows(false)
            val mask = WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS or
                WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS
            window.insetsController?.setSystemBarsAppearance(if (theme.dark) 0 else mask, mask)
            root.setOnApplyWindowInsetsListener { view, insets ->
                val safe = insets.getInsets(WindowInsets.Type.systemBars() or WindowInsets.Type.displayCutout() or WindowInsets.Type.ime())
                view.setPadding(safe.left, safe.top, safe.right, safe.bottom)
                insets
            }
        } else {
            window.decorView.systemUiVisibility = if (theme.dark) 0 else
                View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR or View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR
        }
    }

    private fun label(text: String, size: Int, color: Int = theme.text) = TextView(this).apply {
        this.text = text
        textSize = size.toFloat()
        setTextColor(color)
        gravity = Gravity.CENTER_VERTICAL
        typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
    }

    private fun rounded(color: Int, radius: Int) = GradientDrawable().apply {
        setColor(color)
        cornerRadius = dp(radius).toFloat()
    }

    private fun button(text: String, primary: Boolean = false, textOnly: Boolean = false, action: () -> Unit) = Button(this).apply {
        this.text = text
        isAllCaps = false
        textSize = 14f
        minimumWidth = 0
        minWidth = 0
        minHeight = dp(48)
        setPadding(dp(8), dp(6), dp(8), dp(6))
        val foreground = when {
            textOnly -> theme.primary
            primary -> theme.onPrimary
            else -> theme.onSecondaryContainer
        }
        val fill = when {
            textOnly -> Color.TRANSPARENT
            primary -> theme.primary
            else -> theme.secondaryContainer
        }
        setTextColor(foreground)
        stateListAnimator = null
        background = RippleDrawable(
            ColorStateList.valueOf((foreground and 0x00ffffff) or 0x24000000),
            rounded(fill, 26),
            rounded(Color.WHITE, 26),
        )
        setOnClickListener { action() }
    }

    private fun card(): LinearLayout = LinearLayout(this).apply {
        orientation = LinearLayout.VERTICAL
        setPadding(dp(16), dp(14), dp(16), dp(14))
        background = rounded(theme.surface, 18)
        content.addView(this, LinearLayout.LayoutParams(-1, -2).apply { bottomMargin = dp(12) })
    }

    private fun LinearLayout.paragraph(text: String) {
        addView(label(text, 14, theme.muted).apply { setPadding(0, dp(8), 0, dp(8)) })
    }

    private fun LinearLayout.action(text: String, primary: Boolean = false, action: () -> Unit) {
        addView(button(text, primary, action = action), LinearLayout.LayoutParams(-1, -2).apply { topMargin = dp(8) })
    }

    private fun LinearLayout.input(title: String, value: String): EditText {
        val fieldId = View.generateViewId()
        addView(label(title, 13, theme.muted).apply {
            labelFor = fieldId
            setPadding(0, dp(12), 0, dp(6))
        })
        return EditText(this@CompanionActivity).apply {
            id = fieldId
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_FLAG_CAP_SENTENCES
            isSingleLine = true
            setText(value)
            textSize = 16f
            setTextColor(theme.text)
            setHintTextColor(theme.muted)
            setPadding(dp(12), dp(10), dp(12), dp(10))
            minHeight = dp(50)
            background = rounded(theme.inset, 12).apply { setStroke(dp(1), theme.outline) }
            this@input.addView(this, LinearLayout.LayoutParams(-1, -2))
        }
    }

    private fun showMusic() {
        card().apply {
            musicTitle = label(t("等待手机播放", "Waiting for playback"), 26).also(::addView)
            musicArtist = label("", 15, theme.muted).also(::addView)
            musicLyric = label("", 18, theme.primary).apply {
                setPadding(0, dp(16), 0, dp(16))
                minHeight = dp(78)
            }.also(::addView)
            mediaAccess = button(t("开启通知访问", "Allow notification access")) {
                startActivity(Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS))
            }.also { addView(it, LinearLayout.LayoutParams(-1, -2).apply { bottomMargin = dp(8) }) }
            val controls = LinearLayout(this@CompanionActivity)
            val previous = button("‹‹") { CompanionMusic.control("previous") }.apply {
                contentDescription = t("上一首", "Previous track")
            }
            val next = button("››") { CompanionMusic.control("next") }.apply {
                contentDescription = t("下一首", "Next track")
            }
            val play = button("▶", primary = true) { CompanionMusic.control("toggle") }
            playbackButton = play
            controls.addView(previous, LinearLayout.LayoutParams(0, -2, 1f))
            controls.addView(play, LinearLayout.LayoutParams(0, -2, 1f).apply { marginStart = dp(6); marginEnd = dp(6) })
            controls.addView(next, LinearLayout.LayoutParams(0, -2, 1f))
            addView(controls)
            paragraph(t("播放音乐时，已连接的设备会自动显示歌曲与歌词。", "When music starts, the connected display shows the song and lyrics automatically."))
        }
        card().apply {
            addView(label(t("歌词来源", "Lyrics"), 18))
            paragraph(t("播放器通过 Android 媒体会话或媒体通知共享歌词时，会自动同步。播放器未共享时，可为当前歌曲导入 LRC。", "Lyrics sync automatically when the player shares them through Android media sessions or media notifications. You can import LRC for the current song as a fallback."))
            action(t("为当前歌曲导入 LRC", "Import LRC for this song")) {
                if (CompanionMusic.state.title.isBlank()) {
                    Toast.makeText(this@CompanionActivity, t("请先播放一首歌", "Play a song first"), Toast.LENGTH_SHORT).show()
                } else {
                    startActivityForResult(Intent(Intent.ACTION_OPEN_DOCUMENT).setType("*/*").addCategory(Intent.CATEGORY_OPENABLE), 81)
                }
            }
        }
    }

    private fun showNavigation() {
        card().apply {
            val savedName = prefs.getString("destination", "").orEmpty()
            val savedPoint = prefs.getString("destination_gcj", null)?.split(',')?.takeIf { it.size == 2 }?.let {
                NavigationDestination.gcjPoint(it[0].toDoubleOrNull() ?: Double.NaN, it[1].toDoubleOrNull() ?: Double.NaN)
            }
            var selected = savedPoint?.let { NavigationDestination(savedName, it) }
            val destination = input(t("目的地地址 / 高德经纬度", "Destination address / Amap lon,lat"), savedName)
            destination.imeOptions = EditorInfo.IME_ACTION_GO
            val suggestions = LinearLayout(this@CompanionActivity).apply {
                orientation = LinearLayout.VERTICAL
                background = rounded(theme.inset, 12)
                visibility = View.GONE
            }
            addView(suggestions, LinearLayout.LayoutParams(-1, -2).apply { topMargin = dp(6) })
            val suggestionStatus = label("", 13, theme.muted).apply {
                accessibilityLiveRegion = View.ACCESSIBILITY_LIVE_REGION_POLITE
                setPadding(dp(8), dp(6), dp(8), dp(6))
                visibility = View.GONE
            }
            addView(suggestionStatus)
            fun showSuggestionStatus(message: String) {
                suggestionStatus.text = message
                suggestionStatus.visibility = if (message.isEmpty()) View.GONE else View.VISIBLE
            }
            var debounce: Runnable? = null
            fun clearSuggestions() {
                debounce?.let(handler::removeCallbacks)
                debounce = null
                destinationRiding?.cancelSuggestions()
                suggestions.removeAllViews()
                suggestions.visibility = View.GONE
                showSuggestionStatus("")
            }
            clearDestinationSuggestions = ::clearSuggestions
            val coordinates = Regex("[+-]?\\d+(?:\\.\\d+)?\\s*[,，]\\s*[+-]?\\d+(?:\\.\\d+)?")
            destination.addTextChangedListener(object : TextWatcher {
                override fun beforeTextChanged(text: CharSequence?, start: Int, count: Int, after: Int) = Unit
                override fun onTextChanged(text: CharSequence?, start: Int, before: Int, count: Int) = Unit
                override fun afterTextChanged(text: Editable?) {
                    val query = text.toString().trim()
                    clearSuggestions()
                    if (selected?.name == query) return
                    selected = null
                    if (query.length !in 2..160 || coordinates.matches(query)) return
                    debounce = Runnable {
                        showSuggestionStatus(t("正在查找地点…", "Finding places…"))
                        val riding = destinationRiding ?: CompanionRiding(this@CompanionActivity).also { destinationRiding = it }
                        riding.suggest(query) { results ->
                            if (results.isNullOrEmpty()) {
                                showSuggestionStatus(if (results == null)
                                    t("暂时无法获取候选，可直接开始导航。", "Suggestions unavailable. You can still start navigation.")
                                else t("未找到候选地点。", "No matching places."))
                                return@suggest
                            }
                            showSuggestionStatus("")
                            results.forEach { suggestion ->
                                val choice = suggestion.destination
                                val title = listOf(choice.name, suggestion.detail).filter(String::isNotEmpty).joinToString("\n")
                                suggestions.addView(button(title, textOnly = true) {
                                    selected = choice
                                    destination.setText(choice.name)
                                    destination.setSelection(choice.name.length)
                                    destination.error = null
                                }.apply {
                                    gravity = Gravity.START or Gravity.CENTER_VERTICAL
                                    maxLines = 2
                                    ellipsize = TextUtils.TruncateAt.END
                                }, LinearLayout.LayoutParams(-1, -2))
                            }
                            suggestions.visibility = View.VISIBLE
                        }
                    }.also { handler.postDelayed(it, 350) }
                }
            })
            fun go() {
                val query = destination.text.toString().trim()
                if (query.isBlank()) {
                    destination.error = t("请输入目的地", "Enter a destination")
                    return
                }
                clearSuggestions()
                val directQuery = if (coordinates.matches(query)) query.replace('，', ',') else query
                val chosen = selected?.takeIf { it.name == query } ?: NavigationDestination(directQuery)
                pendingDestination = chosen
                prefs.edit().putString("destination", query)
                    .putString("destination_gcj", chosen.point?.let { "${it.lon},${it.lat}" }).apply()
                beginNavigation()
            }
            destination.setOnEditorActionListener { _, action, _ ->
                if (action == EditorInfo.IME_ACTION_GO) { go(); true } else false
            }
            action(t("开始导航", "Start navigation"), primary = true) { go() }
            action(t("结束导航", "End navigation")) {
                if (CompanionService.isRunning()) startService(Intent(this@CompanionActivity, CompanionService::class.java).setAction("NAV_STOP"))
            }
            navigation = label("", 15, theme.muted).apply { setPadding(0, dp(12), 0, 0) }.also(::addView)
            paragraph(t("确认持续偏航后自动重算，每天最多请求 20 次路线。", "Reroutes after sustained deviation, up to 20 route requests per day."))
        }
        preview = ImageView(this).apply {
            scaleType = ImageView.ScaleType.FIT_CENTER
            contentDescription = t("设备导航画面", "Display navigation preview")
            background = rounded(theme.surface, 18)
            clipToOutline = true
            visibility = View.GONE
            content.addView(this, LinearLayout.LayoutParams(-1, dp(320)).apply { bottomMargin = dp(12) })
        }
        content.addView(button(t("同步与地图设置", "Sync & map settings"), textOnly = true) {
            startActivity(Intent(intent).setFlags(0).putExtra("page", "settings"))
        }, LinearLayout.LayoutParams(-1, -2))
    }

    private fun showSettings() {
        card().apply {
            addView(label(t("后台同步", "Background sync"), 18))
            val enabled = Switch(this@CompanionActivity).apply {
                text = t("打开 App 后自动同步", "Sync automatically when opening the app")
                minHeight = dp(48)
                setTextColor(theme.text)
                val states = arrayOf(intArrayOf(android.R.attr.state_checked), intArrayOf())
                thumbTintList = ColorStateList(states, intArrayOf(theme.onPrimary, theme.muted))
                trackTintList = ColorStateList(states, intArrayOf(theme.primary, theme.inset))
                isChecked = prefs.getBoolean("enabled", true)
            }
            enabled.setOnCheckedChangeListener { _, checked ->
                prefs.edit().putBoolean("enabled", checked).apply()
                if (checked) enableSync() else stopService(Intent(this@CompanionActivity, CompanionService::class.java))
            }
            addView(enabled)
            paragraph(t("后台运行时显示常驻通知。关闭省电限制有助于保持蓝牙与导航；系统强制停止后需要重新打开 App。", "A persistent notification keeps sync active. Allow background activity in your battery settings; reopen the app after a force stop."))
            action(t("开启同步 / 授权蓝牙", "Start sync / allow Bluetooth")) { prefs.edit().putBoolean("enabled", true).apply(); enableSync() }
            action(t("播放器信息权限", "Media information permission")) { startActivity(Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS)) }
        }
        card().apply {
            addView(label(t("地图服务", "Map services"), 18))
            paragraph(t("高德骑行规划和天地图底图由应用自动配置。骑行规划不包含摩托车专用禁限行规则。", "Amap bicycle routing and Tianditu basemaps are configured automatically. Bicycle routes do not include motorcycle-specific restrictions."))
        }
    }

    private fun enableSync() {
        if (!CompanionService.canSync(this)) { requestPermissions(DeviceBleSession.permissions(),82); return }
        if (Build.VERSION.SDK_INT >= 33 && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) requestPermissions(arrayOf(Manifest.permission.POST_NOTIFICATIONS),84)
        CompanionService.startWhenAllowed(this)
    }
    private fun beginNavigation() {
        if (!CompanionService.canSync(this)) { requestPermissions(DeviceBleSession.permissions(),82); return }
        if (checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(arrayOf(Manifest.permission.ACCESS_FINE_LOCATION,Manifest.permission.ACCESS_COARSE_LOCATION),83); return
        }
        val destination=pendingDestination ?: return
        pendingDestination=null; prefs.edit().putBoolean("enabled",true).apply()
        startForegroundService(Intent(this, CompanionService::class.java).setAction("NAV_START").apply {
            putExtra("destination", destination.name)
            destination.point?.let {
                putExtra(NavigationDestination.EXTRA_LONGITUDE, it.lon)
                putExtra(NavigationDestination.EXTRA_LATITUDE, it.lat)
            }
        })
    }
    private val refresh=object : Runnable { override fun run() { update(); handler.postDelayed(this,1000) } }
    private fun update() {
        status.text=CompanionService.linkStatus
        if (page == "music") {
            val allowed = CompanionMusic.hasAccess(this)
            mediaAccess?.visibility = if (allowed) View.GONE else View.VISIBLE
            val music = if (!allowed) CompanionMusic.State() else if (CompanionService.isRunning()) CompanionMusic.state
                else CompanionMusic.refresh(this)
            playbackButton?.let { button ->
                val canPause = music.playback == CompanionMusic.Playback.PLAYING ||
                    music.playback == CompanionMusic.Playback.BUFFERING
                button.text = if (canPause) "Ⅱ" else "▶"
                button.contentDescription = if (canPause) t("暂停", "Pause") else t("播放", "Play")
            }
            musicTitle?.text = music.title.ifBlank { t("等待手机播放","Waiting for playback") }
            musicArtist?.text = music.artist
            musicLyric?.text = when {
                !allowed -> t("在系统设置中允许「音乐与歌词同步」读取通知，即可同步歌名与可用歌词。",
                    "In system settings, allow Music & lyrics sync to read notifications and share song details.")
                music.line.isNotBlank() -> music.line
                music.title.isNotBlank() -> t("暂无当前歌词","No current lyrics")
                else -> t("打开播放器即可同步","Open a player to begin")
            }
        }
        navigation?.text=CompanionService.navigationStatus
        preview?.let { image ->
            val bitmap = CompanionService.preview
            if ((image.drawable as? BitmapDrawable)?.bitmap !== bitmap) image.setImageBitmap(bitmap)
            image.visibility = if (bitmap == null) View.GONE else View.VISIBLE
        }
    }

    override fun onResume() {
        super.onResume()
        if (page == "navigation") CompanionService.previewVisible = true
        CompanionService.startWhenAllowed(this)
        handler.post(refresh)
    }

    override fun onPause() {
        handler.removeCallbacks(refresh)
        if (page == "navigation") {
            CompanionService.previewVisible = false
            clearDestinationSuggestions?.invoke()
        }
        super.onPause()
    }

    override fun onDestroy() {
        destinationRiding?.close()
        super.onDestroy()
    }

    override fun onRequestPermissionsResult(code: Int, permissions: Array<out String>, results: IntArray) {
        super.onRequestPermissionsResult(code,permissions,results)
        if (code == 82) {
            if (CompanionService.canSync(this)) {
                CompanionService.startWhenAllowed(this)
                if (pendingDestination != null) beginNavigation()
            }
        }
        if (code == 83 && checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED) beginNavigation()
    }
    override fun onActivityResult(code: Int,result: Int,data: Intent?) {
        super.onActivityResult(code,result,data)
        if (code == 81 && result == RESULT_OK) runCatching {
            val uri=data?.data ?: return@runCatching
            val text=contentResolver.openInputStream(uri)?.bufferedReader()?.use { reader ->
                val chars=CharArray(200001); var count=0
                while (count < chars.size) { val n=reader.read(chars,count,chars.size-count); if (n < 0) break; count+=n }
                require(count <= 200000) { "LRC 文件过大" }; String(chars,0,count).removePrefix("\uFEFF")
            }.orEmpty()
            require(Lyrics.parse(text).isNotEmpty()) { "没有找到 LRC 时间轴" }
            CompanionMusic.importLyrics(CompanionMusic.state.title,text)
            Toast.makeText(this,t("歌词已导入","Lyrics imported"),Toast.LENGTH_SHORT).show()
        }.onFailure { Toast.makeText(this,it.message ?: "LRC 读取失败",Toast.LENGTH_LONG).show() }
    }
}
