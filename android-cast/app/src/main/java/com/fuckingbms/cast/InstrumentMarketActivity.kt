package com.fuckingbms.cast

import android.app.Activity
import android.app.Dialog
import android.content.Intent
import android.content.res.ColorStateList
import android.content.res.Configuration
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Movie
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.RippleDrawable
import android.net.ConnectivityManager
import android.net.NetworkCapabilities
import android.os.Build
import android.os.Bundle
import android.os.SystemClock
import android.text.TextUtils
import android.util.AtomicFile
import android.view.Gravity
import android.view.View
import android.view.WindowInsets
import android.view.WindowInsetsController
import android.widget.Button
import android.widget.GridLayout
import android.widget.ImageView
import android.widget.ImageButton
import android.widget.LinearLayout
import android.widget.ProgressBar
import android.widget.PopupMenu
import android.widget.ScrollView
import android.widget.TextView
import java.io.File
import java.io.IOException
import java.net.HttpURLConnection
import java.net.InetAddress
import java.net.Proxy
import java.net.URL
import java.util.concurrent.Executors

internal class InstrumentMarketActivity : Activity() {
    private val worker = Executors.newFixedThreadPool(2)
    private lateinit var theme: CompanionTheme
    private lateinit var api: InstrumentThemeApi
    private lateinit var storage: File
    private lateinit var networks: ConnectivityManager
    private lateinit var catalogStatus: TextView
    private lateinit var entries: GridLayout
    private lateinit var notice: TextView
    private lateinit var progress: ProgressBar
    private lateinit var backButton: ImageButton
    private lateinit var refreshCatalogButton: ImageButton
    private lateinit var moreButton: ImageButton
    private var english = false
    private var host: String? = null
    private var activeId: String? = null
    private var deviceError: String? = null
    private var loadingDevice = false
    private var catalog: InstrumentThemeApi.Catalog? = null
    private var catalogError: String? = null
    private var loadingCatalog = false
    private var downloaded = emptySet<String>()
    private var operation: Operation? = null

    private enum class Operation { DOWNLOAD, APPLY, RESTORE }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        english = intent.getStringExtra(EXTRA_LANGUAGE) == "en"
        networks = getSystemService(ConnectivityManager::class.java)
        host = intent.getStringExtra(EXTRA_HOST)
            ?.let { runCatching { DashboardPolicy.localHost(it) }.getOrNull() }
            ?: CompanionService.rememberedWifiHost(this)
                ?.let { runCatching { DashboardPolicy.localHost(it) }.getOrNull() }
            ?: setupAccessPointHost()
        val systemDark = resources.configuration.uiMode and Configuration.UI_MODE_NIGHT_MASK == Configuration.UI_MODE_NIGHT_YES
        theme = CompanionTheme.fromDashboard(intent.getBooleanExtra(CompanionTheme.EXTRA_DARK, systemDark),
            intent.getStringExtra(CompanionTheme.EXTRA_COLORS))
        val context = applicationContext
        storage = File(filesDir, "instrument-market")
        api = InstrumentThemeApi(
            openInternet = { CompanionMaps.openConnection(context, it.toString()) },
            openLan = { openDeviceConnection(networks, it) },
        )
        showPage()
        reloadCatalog()
    }

    override fun onResume() {
        super.onResume()
        refreshDevice()
    }

    override fun onDestroy() {
        worker.shutdownNow()
        super.onDestroy()
    }

    @Deprecated("Handled by the system back gesture on this Activity")
    override fun onBackPressed() {
        if (operation != Operation.APPLY && operation != Operation.RESTORE) super.onBackPressed()
    }

    private fun showPage() {
        val root = column().apply { setBackgroundColor(theme.page) }
        val header = LinearLayout(this).apply {
            gravity = Gravity.CENTER_VERTICAL
            setPadding(dp(8), dp(4), dp(8), dp(4))
        }
        backButton = iconButton(R.drawable.ic_arrow_back_24, text("返回", "Back")) { onBackPressed() }
        header.addView(backButton, LinearLayout.LayoutParams(dp(48), dp(48)))
        header.addView(label(text("\u4e3b\u9898\u5e02\u573a", "Theme market"), 20, theme.text, true).apply {
            setPadding(dp(8), 0, 0, 0)
            isAccessibilityHeading = true
        }, LinearLayout.LayoutParams(0, -2, 1f))
        moreButton = iconButton(R.drawable.ic_more_vert_24, text("更多", "More")) {
            showMoreMenu()
        }
        header.addView(moreButton, LinearLayout.LayoutParams(dp(48), dp(48)))
        refreshCatalogButton = iconButton(R.drawable.ic_refresh_24, text("刷新市场", "Refresh market")) {
            reloadCatalog()
        }
        header.addView(refreshCatalogButton, LinearLayout.LayoutParams(dp(48), dp(48)))
        root.addView(header)
        val activityStatus = column().apply { setPadding(dp(20), 0, dp(20), 0) }
        root.addView(activityStatus)
        val scroll = ScrollView(this).apply { isFillViewport = true }
        val body = column().apply { setPadding(dp(12), dp(8), dp(12), dp(16)) }
        scroll.addView(body)
        root.addView(scroll, LinearLayout.LayoutParams(-1, 0, 1f))

        notice = label("", 15, theme.text).apply {
            accessibilityLiveRegion = View.ACCESSIBILITY_LIVE_REGION_POLITE
            visibility = View.GONE
        }
        activityStatus.addSpaced(notice)
        progress = ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal).apply {
            progressTintList = ColorStateList.valueOf(theme.primary)
            indeterminateTintList = ColorStateList.valueOf(theme.primary)
            visibility = View.GONE
        }
        activityStatus.addSpaced(progress)

        catalogStatus = label("", 14, theme.muted).apply { accessibilityLiveRegion = View.ACCESSIBILITY_LIVE_REGION_POLITE }
        body.addView(catalogStatus)
        entries = GridLayout(this).apply {
            columnCount = 3
            useDefaultMargins = false
            alignmentMode = GridLayout.ALIGN_BOUNDS
        }
        body.addView(entries)

        setContentView(root)
        applyInsets(root)
        render()
    }

    @Suppress("DEPRECATION")
    private fun applyInsets(root: View) {
        if (Build.VERSION.SDK_INT < 35) {
            window.statusBarColor = theme.page
            window.navigationBarColor = theme.page
        }
        if (Build.VERSION.SDK_INT >= 30) {
            window.setDecorFitsSystemWindows(false)
            val bars = WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS or WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS
            window.insetsController?.setSystemBarsAppearance(if (theme.dark) 0 else bars, bars)
            root.setOnApplyWindowInsetsListener { view, insets ->
                val area = insets.getInsets(WindowInsets.Type.systemBars() or WindowInsets.Type.displayCutout())
                view.setPadding(area.left, area.top, area.right, area.bottom)
                insets
            }
        } else {
            window.decorView.systemUiVisibility = if (theme.dark) 0 else
                View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR or View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR
        }
    }

    private fun refreshDevice() {
        val session = CompanionLink.session(this)
        val target = host ?: setupAccessPointHost()?.also { host = it }
        if (!session.connected && target == null) return
        if (loadingDevice || operation == Operation.APPLY || operation == Operation.RESTORE) return
        loadingDevice = true
        deviceError = null
        render()
        worker.execute {
            val result = runCatching {
                if (session.connected) api.active(session) else api.active(target!!)
            }
            onPage {
                loadingDevice = false
                activeId = result.getOrNull()
                deviceError = result.exceptionOrNull()?.let { error ->
                    if (error is InstrumentThemeApi.HttpFailure && error.status in setOf(404, 405, 501))
                        text("当前固件不支持仪表市场，请更新 ESP32 固件。", "Update the ESP32 firmware to use the instrument market.")
                    else withDetail(text("读取仪表状态失败。", "Could not read the current instrument."), error)
                }
                render()
            }
        }
    }

    private fun setupAccessPointHost(): String? {
        for (network in networks.allNetworks) {
            if (networks.getNetworkCapabilities(network)
                    ?.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) != true) continue
            val routes = networks.getLinkProperties(network)?.routes.orEmpty()
            if (routes.any { it.isDefaultRoute && it.gateway?.hostAddress == SETUP_AP_HOST }) {
                return SETUP_AP_HOST
            }
        }
        return null
    }

    private fun reloadCatalog() {
        if (loadingCatalog || operation != null) return
        loadingCatalog = true
        catalogError = null
        render()
        worker.execute {
            val cached = runCatching {
                val file = catalogFile()
                if (file.baseFile.length() > InstrumentThemeApi.MAX_CACHED_CATALOG_BYTES) error("Catalog is too large")
                InstrumentThemeApi.parseCachedCatalog(file.readFully())
            }.getOrNull()
            if (cached != null) {
                val verified = verifyDownloads(cached.themes)
                onPage {
                    catalog = cached
                    downloaded = verified
                    render()
                }
            }
            val result = runCatching {
                val fresh = api.fetchCatalog()
                val verified = verifyDownloads(fresh.themes)
                // 网络目录读取成功后，即使缓存写入失败也可以继续浏览。
                runCatching { catalogFile().write(fresh.cacheBytes()) }
                fresh to verified
            }
            onPage {
                loadingCatalog = false
                result.onSuccess { (themes, verified) ->
                    catalog = themes
                    downloaded = verified
                }.onFailure { error ->
                    catalogError = withDetail(text("市场目录加载失败。", "Could not load the market catalog."), error)
                }
                render()
            }
        }
    }

    private fun download(item: InstrumentTheme) {
        val source = catalog ?: return
        if (operation != null || loadingCatalog) return
        operation = Operation.DOWNLOAD
        render()
        showNotice(text("正在下载 ${item.name(english)}", "Downloading ${item.name(english)}"), 0)
        worker.execute {
            val result = runCatching {
                val bytes = api.download(source, item) { percent ->
                    onPage {
                        if (percent < 100) showNotice(text("下载中 · $percent%", "Downloading · $percent%"), percent)
                        else showNotice(text("正在验证主题包…", "Verifying theme package…"), -1)
                    }
                }
                packageFile(item).write(bytes)
            }
            onPage {
                operation = null
                result.onSuccess {
                    downloaded += item.sha256
                    showNotice(text("${item.name(english)} 已下载", "${item.name(english)} downloaded"))
                }.onFailure { error ->
                    showNotice(withDetail(text("主题下载失败。", "Theme download failed."), error))
                }
                render()
            }
        }
    }

    private fun apply(item: InstrumentTheme) {
        val session = CompanionLink.session(this)
        val target = host
        if (item.sha256 !in downloaded || !canApplyTheme()) return
        changeTheme(Operation.APPLY) { sent ->
            val bytes = readPackage(item) ?: throw PackageUnavailable()
            if (session.connected) api.apply(session, item, bytes, sent)
            else api.apply(target ?: throw IOException("No device connection"), item, bytes, sent)
        }
    }

    private fun restoreDefault() {
        val session = CompanionLink.session(this)
        val target = host
        if (!canChangeTheme() || activeId == InstrumentThemeApi.DEFAULT_THEME) return
        changeTheme(Operation.RESTORE) { sent ->
            if (session.connected) api.restoreDefault(session, sent)
            else api.restoreDefault(target ?: throw IOException("No device connection"), sent)
        }
    }

    private fun changeTheme(action: Operation, request: (() -> Unit) -> String) {
        operation = action
        render()
        showNotice(text("正在发送到 ESP32…", "Sending to ESP32…"), 0)
        val items = catalog?.themes.orEmpty()
        worker.execute {
            val result = runCatching {
                request {
                    onPage { showNotice(text("已发送 · 正在等待设备确认…", "Sent · Waiting for device confirmation…"), -1) }
                }
            }
            val verified = if (result.exceptionOrNull() is PackageUnavailable) verifyDownloads(items) else null
            onPage {
                if (verified != null) downloaded = verified
                operation = null
                result.onSuccess { active ->
                    activeId = active
                    showNotice(if (active == InstrumentThemeApi.DEFAULT_THEME)
                        text("已恢复默认仪表", "Default instrument restored")
                    else text("已应用 ${activeName(active)}", "${activeName(active)} applied"))
                }.onFailure { error ->
                    showNotice(if (error is PackageUnavailable)
                        text("主题包已失效，请重新下载。", "Download the theme package again.")
                    else withDetail(if (action == Operation.RESTORE)
                        text("恢复默认仪表失败。", "Could not restore the default instrument.")
                    else text("应用仪表失败。", "Could not apply the instrument."), error))
                    if (error !is PackageUnavailable) refreshDevice()
                }
                render()
            }
        }
    }

    private fun canChangeTheme() = (host != null || CompanionLink.session(this).connected) &&
        activeId != null && !loadingDevice && operation == null

    private fun canApplyTheme() = (host != null || CompanionLink.session(this).connected) && operation == null

    private fun render() {
        val active = activeId
        val applying = operation == Operation.APPLY || operation == Operation.RESTORE
        backButton.isEnabled = !applying
        backButton.alpha = if (applying) 0.45f else 1f
        refreshCatalogButton.isEnabled = !loadingCatalog && operation == null
        refreshCatalogButton.alpha = if (refreshCatalogButton.isEnabled) 1f else 0.45f
        moreButton.isEnabled = !applying
        moreButton.alpha = if (applying) 0.45f else 1f
        catalogStatus.text = when {
            loadingCatalog -> text("正在加载市场…", "Loading market…")
            catalogError != null && catalog != null -> "$catalogError ${text("已显示缓存目录。", "Showing the cached catalog.")}"
            catalogError != null -> catalogError
            host == null -> text("请先在车辆设置中连接设备 Wi‑Fi。", "Connect to the device Wi-Fi in Vehicle Settings.")
            deviceError != null -> deviceError
            catalog?.themes?.isEmpty() == true -> text("暂无可下载的仪表。", "No instruments available.")
            else -> ""
        }
        catalogStatus.visibility = if (catalogStatus.text.isEmpty()) View.GONE else View.VISIBLE
        entries.removeAllViews()
        catalog?.themes.orEmpty().forEach { item ->
            val tile = column().apply {
                background = rounded(theme.surface, 8)
                setPadding(dp(8), dp(8), dp(8), dp(8))
            }
            val image = ImageView(this).apply {
                scaleType = ImageView.ScaleType.FIT_CENTER
                contentDescription = text("${item.name(english)} 仪表预览", "${item.name(english)} instrument preview")
                setImageResource(if (item.id.contains("fireblade", ignoreCase = true))
                    R.drawable.instrument_market_fireblade else R.drawable.instrument_market_s1000rr)
            }
            val cellWidth = (resources.displayMetrics.widthPixels - dp(48)) / 3
            val previewHeight = (cellWidth * 3 / 4).coerceIn(dp(78), dp(132))
            image.isClickable = true
            image.setOnClickListener { showPreview(item) }
            tile.addView(image, LinearLayout.LayoutParams(-1, previewHeight))
            tile.addSpaced(label(item.name(english), 15, theme.text, true).apply {
                setLines(2)
                ellipsize = TextUtils.TruncateAt.END
            })
            val action = when {
                active == item.id -> button(text("\u4f7f\u7528\u4e2d", "In use")) {}.apply {
                    isEnabled = false
                    background = rounded(theme.inset, 24)
                    setTextColor(theme.muted)
                }
                item.sha256 in downloaded -> button(text("\u5e94\u7528\u5230 ESP32", "Apply to ESP32"), true) { apply(item) }.apply {
                    available(canApplyTheme())
                }
                else -> button(text("\u4e0b\u8f7d", "Download"), true) { download(item) }.apply {
                    available(!loadingCatalog && operation == null)
                }
            }
            action.setLines(2)
            action.ellipsize = TextUtils.TruncateAt.END
            action.setPadding(dp(4), dp(6), dp(4), dp(6))
            tile.addSpaced(action)
            entries.addView(tile, GridLayout.LayoutParams(
                GridLayout.spec(GridLayout.UNDEFINED, 1f), GridLayout.spec(GridLayout.UNDEFINED, 1f),
            ).apply {
                width = 0
                height = -2
                setMargins(dp(4), dp(4), dp(4), dp(4))
            })
        }
    }

    private fun showPreview(item: InstrumentTheme) {
        val dialog = Dialog(this)
        val resource = if (item.id.contains("fireblade", ignoreCase = true))
            R.raw.theme_fireblade else R.raw.theme_s1000rr
        val movie = resources.openRawResource(resource).use { Movie.decodeStream(it) }
        val preview = object : View(this) {
            private val startedAt = SystemClock.uptimeMillis()

            init {
                setBackgroundColor(theme.page)
                contentDescription = text("${item.name(english)} \u4eea\u8868\u9884\u89c8", "${item.name(english)} instrument preview")
                setLayerType(View.LAYER_TYPE_SOFTWARE, null)
            }

            override fun onDraw(canvas: Canvas) {
                super.onDraw(canvas)
                val duration = movie.duration().coerceAtLeast(1)
                val frame = ((SystemClock.uptimeMillis() - startedAt) % duration).toInt()
                val scale = minOf(width.toFloat() / movie.width(), height.toFloat() / movie.height())
                val left = (width - movie.width() * scale) / 2f
                val top = (height - movie.height() * scale) / 2f
                canvas.save()
                canvas.translate(left, top)
                canvas.scale(scale, scale)
                movie.setTime(frame)
                movie.draw(canvas, 0f, 0f)
                canvas.restore()
                postInvalidateDelayed(16)
            }
        }
        dialog.setContentView(preview)
        dialog.window?.setBackgroundDrawableResource(android.R.color.transparent)
        dialog.window?.setLayout(-1, -1)
        preview.setOnClickListener { dialog.dismiss() }
        dialog.show()
        dialog.window?.setBackgroundDrawableResource(android.R.color.transparent)
        dialog.window?.setLayout(-1, -1)
    }

    private fun showMoreMenu() {
        PopupMenu(this, moreButton).apply {
            menu.add(text("刷新设备状态", "Refresh device status")).isEnabled = !loadingDevice && operation == null
            menu.add(text("恢复默认仪表", "Restore default instrument")).isEnabled = canChangeTheme()
            setOnMenuItemClickListener { item ->
                when (item.title.toString()) {
                    text("刷新设备状态", "Refresh device status") -> refreshDevice()
                    text("恢复默认仪表", "Restore default instrument") -> restoreDefault()
                    else -> return@setOnMenuItemClickListener false
                }
                true
            }
            show()
        }
    }

    private fun activeName(id: String): String = if (id == InstrumentThemeApi.DEFAULT_THEME) text("默认", "Default")
        else catalog?.themes?.firstOrNull { it.id == id }?.name(english) ?: id

    private fun showNotice(message: String, percent: Int? = null) {
        notice.text = message
        notice.visibility = View.VISIBLE
        progress.visibility = if (percent == null) View.GONE else View.VISIBLE
        progress.isIndeterminate = percent == -1
        if (percent != null && percent >= 0) progress.progress = percent
    }

    private fun withDetail(message: String, error: Throwable): String = error.localizedMessage?.takeIf { it.isNotBlank() }
        ?.let { "$message ${it.take(150)}" } ?: message

    private fun onPage(action: () -> Unit) = runOnUiThread { if (!isDestroyed && !isFinishing) action() }

    private fun verifyDownloads(items: List<InstrumentTheme>): Set<String> = items.mapNotNull { item ->
        item.sha256.takeIf { readPackage(item) != null }
    }.toSet()

    private fun readPackage(item: InstrumentTheme): ByteArray? = runCatching {
        val file = packageFile(item)
        if (file.baseFile.length() != InstrumentThemeApi.PACKAGE_BYTES.toLong()) return null
        file.readFully().takeIf { InstrumentThemeApi.matchesPackage(item, it) }
    }.getOrNull()

    private fun packageFile(item: InstrumentTheme) = AtomicFile(File(storage, "${item.sha256}.bmst"))
    private fun catalogFile() = AtomicFile(File(storage, "catalog-v1.json"))

    private fun AtomicFile.write(bytes: ByteArray) {
        val output = startWrite()
        try {
            output.write(bytes)
            finishWrite(output)
        } catch (error: Exception) {
            failWrite(output)
            throw error
        }
    }

    private fun text(zh: String, en: String) = if (english) en else zh
    private fun dp(value: Int) = (value * resources.displayMetrics.density + 0.5f).toInt()

    private fun column() = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }

    private fun label(value: String, size: Int, color: Int, strong: Boolean = false) = TextView(this).apply {
        text = value
        textSize = size.toFloat()
        setTextColor(color)
        if (strong) setTypeface(typeface, Typeface.BOLD)
    }

    private fun rounded(color: Int, radius: Int) = GradientDrawable().apply {
        setColor(color)
        cornerRadius = dp(radius).toFloat()
    }

    private fun button(value: String, primary: Boolean = false, click: () -> Unit) = Button(this).apply {
        text = value
        isAllCaps = false
        textSize = 14f
        minHeight = dp(48)
        minWidth = dp(48)
        setPadding(dp(14), dp(6), dp(14), dp(6))
        setTextColor(if (primary) theme.onPrimary else theme.onSecondaryContainer)
        stateListAnimator = null
        background = RippleDrawable(ColorStateList.valueOf(0x22000000),
            rounded(if (primary) theme.primary else theme.secondaryContainer, 24), rounded(Color.WHITE, 24))
        setOnClickListener { click() }
    }

    private fun iconButton(icon: Int, description: String, click: () -> Unit) = ImageButton(this).apply {
        contentDescription = description
        setImageResource(icon)
        imageTintList = ColorStateList.valueOf(theme.text)
        scaleType = ImageView.ScaleType.CENTER
        background = RippleDrawable(ColorStateList.valueOf(0x22000000),
            rounded(theme.surface, 24), rounded(Color.WHITE, 24))
        stateListAnimator = null
        setOnClickListener { click() }
    }

    private fun Button.available(value: Boolean) {
        isEnabled = value
        alpha = if (value) 1f else 0.45f
    }

    private fun LinearLayout.addSpaced(view: View) {
        addView(view, LinearLayout.LayoutParams(-1, -2).apply { topMargin = dp(8) })
    }

    private class PackageUnavailable : IllegalStateException()

    @Suppress("DEPRECATION")
    private fun openDeviceConnection(networks: ConnectivityManager, url: URL): HttpURLConnection {
        val address = InetAddress.getByName(url.host)
        // 手机使用蜂窝数据上网时，设备热点仍可能是唯一可达 ESP32 的接口。
        val lan = networks.allNetworks.firstOrNull { network ->
            val capabilities = networks.getNetworkCapabilities(network)
            val localTransport = capabilities?.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) == true ||
                capabilities?.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET) == true
            localTransport && networks.getLinkProperties(network)?.routes?.any { route ->
                !route.isDefaultRoute && route.matches(address)
            } == true
        }
        return (lan?.openConnection(url, Proxy.NO_PROXY) ?: url.openConnection(Proxy.NO_PROXY)) as HttpURLConnection
    }

    companion object {
        private const val SETUP_AP_HOST = "192.168.4.1"
        private const val EXTRA_HOST = "instrument_market_device"
        private const val EXTRA_LANGUAGE = "instrument_market_language"

        fun createIntent(activity: Activity, host: String, language: String, dark: Boolean, colorsJson: String): Intent =
            Intent(activity, InstrumentMarketActivity::class.java).apply {
                runCatching { DashboardPolicy.localHost(host) }.getOrNull()?.let { putExtra(EXTRA_HOST, it) }
                putExtra(EXTRA_LANGUAGE, if (language == "en") "en" else "zh")
                putExtra(CompanionTheme.EXTRA_DARK, dark)
                if (colorsJson.length <= CompanionTheme.MAX_COLORS_LENGTH) putExtra(CompanionTheme.EXTRA_COLORS, colorsJson)
            }
    }
}
