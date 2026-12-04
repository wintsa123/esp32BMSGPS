package com.fuckingbms.cast

import android.app.Activity
import android.content.Intent
import android.content.res.ColorStateList
import android.content.res.Configuration
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.RippleDrawable
import android.net.ConnectivityManager
import android.net.NetworkCapabilities
import android.os.Build
import android.os.Bundle
import android.util.AtomicFile
import android.view.Gravity
import android.view.View
import android.view.WindowInsets
import android.view.WindowInsetsController
import android.widget.Button
import android.widget.GridLayout
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.ProgressBar
import android.widget.ScrollView
import android.widget.TextView
import java.io.File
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
    private lateinit var current: TextView
    private lateinit var refreshDeviceButton: Button
    private lateinit var restoreButton: Button
    private lateinit var refreshCatalogButton: Button
    private lateinit var catalogStatus: TextView
    private lateinit var entries: GridLayout
    private lateinit var notice: TextView
    private lateinit var progress: ProgressBar
    private lateinit var backButton: Button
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
        host = intent.getStringExtra(EXTRA_HOST)?.let { runCatching { DashboardPolicy.localHost(it) }.getOrNull() }
        val systemDark = resources.configuration.uiMode and Configuration.UI_MODE_NIGHT_MASK == Configuration.UI_MODE_NIGHT_YES
        theme = CompanionTheme.fromDashboard(intent.getBooleanExtra(CompanionTheme.EXTRA_DARK, systemDark),
            intent.getStringExtra(CompanionTheme.EXTRA_COLORS))
        val context = applicationContext
        storage = File(filesDir, "instrument-market")
        val networks = getSystemService(ConnectivityManager::class.java)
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
            setPadding(dp(10), dp(4), dp(16), dp(4))
        }
        backButton = button(text("返回", "Back")) { onBackPressed() }
        header.addView(backButton)
        header.addView(label(text("仪表市场", "Instrument market"), 23, theme.text, true).apply {
            setPadding(dp(12), 0, 0, 0)
            isAccessibilityHeading = true
        })
        root.addView(header)
        val activityStatus = column().apply { setPadding(dp(20), 0, dp(20), 0) }
        root.addView(activityStatus)
        val scroll = ScrollView(this).apply { isFillViewport = true }
        val body = column().apply { setPadding(dp(16), dp(8), dp(16), dp(24)) }
        scroll.addView(body)
        root.addView(scroll, LinearLayout.LayoutParams(-1, 0, 1f))

        val deviceCard = card(body)
        deviceCard.addView(label(text("车载仪表", "Vehicle instrument"), 18, theme.text, true))
        current = label("", 15, theme.muted).apply { accessibilityLiveRegion = View.ACCESSIBILITY_LIVE_REGION_POLITE }
        deviceCard.addSpaced(current)
        refreshDeviceButton = button(text("刷新设备状态", "Refresh device status")) { refreshDevice() }
        if (host != null) deviceCard.addSpaced(refreshDeviceButton)
        restoreButton = button(text("恢复默认仪表", "Restore default instrument")) { restoreDefault() }
        deviceCard.addSpaced(restoreButton)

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

        val catalogControls = LinearLayout(this).apply { gravity = Gravity.CENTER_VERTICAL }
        catalogControls.addView(label(text("可下载仪表", "Available instruments"), 18, theme.text, true), LinearLayout.LayoutParams(0, -2, 1f))
        refreshCatalogButton = button(text("刷新市场", "Refresh market")) { reloadCatalog() }
        catalogControls.addView(refreshCatalogButton)
        body.addSpaced(catalogControls)
        catalogStatus = label("", 14, theme.muted).apply { accessibilityLiveRegion = View.ACCESSIBILITY_LIVE_REGION_POLITE }
        body.addSpaced(catalogStatus)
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
        val target = host ?: return
        if (loadingDevice || operation == Operation.APPLY || operation == Operation.RESTORE) return
        loadingDevice = true
        deviceError = null
        render()
        worker.execute {
            val result = runCatching { api.active(target) }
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
        val target = host ?: return
        if (item.sha256 !in downloaded || !canApplyTheme()) return
        changeTheme(Operation.APPLY) { sent ->
            val bytes = readPackage(item) ?: throw PackageUnavailable()
            api.apply(target, item, bytes, sent)
        }
    }

    private fun restoreDefault() {
        val target = host ?: return
        if (!canChangeTheme() || activeId == InstrumentThemeApi.DEFAULT_THEME) return
        changeTheme(Operation.RESTORE) { sent -> api.restoreDefault(target, sent) }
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

    private fun canChangeTheme() = host != null && activeId != null && !loadingDevice && operation == null

    private fun canApplyTheme() = host != null && operation == null

    private fun render() {
        val active = activeId
        current.text = when {
            host == null -> text("请从车辆设置连接设备的 Wi-Fi 或 LAN 后应用仪表。", "Connect to the device over Wi-Fi or LAN in Vehicle Settings to apply an instrument.")
            loadingDevice -> text("正在读取仪表状态…", "Reading current instrument…")
            active != null -> text("当前仪表 · ${activeName(active)}", "Current instrument · ${activeName(active)}")
            else -> deviceError ?: ""
        }
        val applying = operation == Operation.APPLY || operation == Operation.RESTORE
        backButton.available(!applying)
        refreshDeviceButton.available(!loadingDevice && !applying)
        restoreButton.visibility = if (active != null && active != InstrumentThemeApi.DEFAULT_THEME) View.VISIBLE else View.GONE
        restoreButton.available(canChangeTheme())
        refreshCatalogButton.available(!loadingCatalog && operation == null)
        catalogStatus.text = when {
            loadingCatalog -> text("正在加载市场…", "Loading market…")
            catalogError != null && catalog != null -> "$catalogError ${text("已显示缓存目录。", "Showing the cached catalog.")}"
            catalogError != null -> catalogError
            catalog?.themes?.isEmpty() == true -> text("暂无可下载的仪表。", "No instruments available.")
            else -> ""
        }
        catalogStatus.visibility = if (catalogStatus.text.isEmpty()) View.GONE else View.VISIBLE
        entries.removeAllViews()
        catalog?.themes.orEmpty().forEach { item ->
            val tile = column().apply {
                background = rounded(theme.surface, 12)
                setPadding(dp(8), dp(8), dp(8), dp(8))
            }
            val image = ImageView(this).apply {
                scaleType = ImageView.ScaleType.CENTER_CROP
                contentDescription = text("${item.name(english)} 仪表预览", "${item.name(english)} instrument preview")
                setImageResource(if (item.id.contains("fireblade", ignoreCase = true))
                    R.drawable.instrument_market_fireblade else R.drawable.instrument_market_s1000rr)
            }
            tile.addView(image, LinearLayout.LayoutParams(-1, dp(76)))
            tile.addSpaced(label(item.name(english), 15, theme.text, true))
            when {
                active == item.id -> tile.addSpaced(label(text("使用中", "Active"), 14, theme.primary))
                item.sha256 in downloaded -> {
                    tile.addSpaced(label(text("已下载", "Downloaded"), 13, theme.muted))
                    tile.addSpaced(button(text("应用", "Apply"), true) { apply(item) }.apply {
                        available(canApplyTheme())
                    })
                }
                else -> tile.addSpaced(button(text("下载", "Download"), true) { download(item) }.apply {
                    available(!loadingCatalog && operation == null)
                })
            }
            entries.addView(tile, GridLayout.LayoutParams(
                GridLayout.spec(GridLayout.UNDEFINED, 1f), GridLayout.spec(GridLayout.UNDEFINED, 1f),
            ).apply {
                width = 0
                height = -2
                setMargins(dp(4), dp(4), dp(4), dp(4))
            })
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

    private fun Button.available(value: Boolean) {
        isEnabled = value
        alpha = if (value) 1f else 0.45f
    }

    private fun card(parent: LinearLayout) = column().apply {
        background = rounded(theme.surface, 18)
        setPadding(dp(16), dp(14), dp(16), dp(14))
        parent.addSpaced(this)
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
