package com.fuckingbms.cast

import android.annotation.SuppressLint
import android.content.Context
import android.os.Handler
import android.os.Looper
import android.webkit.*
import org.json.JSONArray
import org.json.JSONObject
import java.io.ByteArrayInputStream
import java.io.FilterInputStream
import java.util.concurrent.CancellationException
import java.util.concurrent.Executors

internal data class NavigationDestination(val name: String, val point: NavPoint? = null) {
    companion object {
        const val EXTRA_LONGITUDE = "destination.longitude"
        const val EXTRA_LATITUDE = "destination.latitude"

        fun gcjPoint(lon: Double, lat: Double): NavPoint? =
            if (lon in -180.0..180.0 && lat in -85.0..85.0) NavPoint(lat, lon) else null
    }
}

internal data class DestinationSuggestion(val destination: NavigationDestination, val detail: String) {
    companion object {
        fun parse(payload: String): List<DestinationSuggestion> {
            require(payload.length <= 16_000)
            val tips = JSONObject(payload).getJSONArray("tips")
            val seen = mutableSetOf<NavigationDestination>()
            return buildList {
                for (i in 0 until tips.length()) {
                    val tip = tips.optJSONObject(i) ?: continue
                    fun field(key: String) = (tip.opt(key) as? String)?.trim()?.take(160).orEmpty()
                    val name = field("name")
                    if (name.isEmpty()) continue
                    val coordinates = tip.optJSONArray("point") ?: continue
                    if (coordinates.length() != 2) continue
                    val point = NavigationDestination.gcjPoint(coordinates.optDouble(0), coordinates.optDouble(1)) ?: continue
                    val destination = NavigationDestination(name, point)
                    if (!seen.add(destination)) continue
                    val detail = listOf(field("district"), field("address")).filter(String::isNotBlank).distinct().joinToString(" ")
                    add(DestinationSuggestion(destination, detail))
                    if (size == 4) break
                }
            }
        }
    }
}

/** JS API owns authentication and routing; native callers consume validated routes and suggestions. */
internal class CompanionRiding(private val context: Context) {
    private val handler = Handler(Looper.getMainLooper())
    private val routeWorker = Executors.newSingleThreadExecutor()
    private var web: WebView? = null
    private var ready = false
    private var serial = 0L
    private var closed = false
    private var pending: Request? = null
    private var pendingSuggestions: SuggestionRequest? = null
    private data class SuggestionRequest(val id: String, val data: JSONObject,
        val callback: (List<DestinationSuggestion>?) -> Unit, var sent: Boolean = false)
    private val suggestionTimeout = Runnable {
        if (pending == null) {
            web?.destroy(); web = null; ready = false
        }
        finishSuggestions(null)
    }
    private data class Request(val id: String, val name: String, val data: JSONObject,
        val callback: (Result<Pair<NavPoint,NavRoute>>) -> Unit,
        var sent: Boolean = false, var parsing: Boolean = false)
    private val timeout = Runnable { finish(Result.failure(IllegalStateException("骑行规划超时，请检查手机网络后重试"))) }

    fun request(from: NavPoint, destination: NavPoint?, name: String,
                callback: (Result<Pair<NavPoint,NavRoute>>) -> Unit) {
        check(Looper.myLooper() == Looper.getMainLooper())
        check(!closed)
        cancel()
        val origin=NavGeo.gcj(from)
        val data=JSONObject().put("id",(++serial).toString())
            .put("origin",JSONArray(listOf(origin.lon,origin.lat))).put("name",name.take(160))
        destination?.let { data.put("destination",JSONArray(listOf(it.lon,it.lat))) }
        pending=Request(serial.toString(),name,data,callback)
        handler.postDelayed(timeout,60000)
        runCatching { if (web == null) createWebView(); dispatch() }
            .onFailure { finish(Result.failure(IllegalStateException("无法启动骑行规划，请检查系统 WebView"))) }
    }

    fun prepare() {
        check(Looper.myLooper() == Looper.getMainLooper())
        check(!closed)
        runCatching {
            val view = web
            if (view == null) createWebView()
            else if (ready) warmSdk(view)
        }
    }

    fun suggest(query: String, callback: (List<DestinationSuggestion>?) -> Unit) {
        check(Looper.myLooper() == Looper.getMainLooper())
        check(!closed)
        cancelSuggestions()
        val id = (++serial).toString()
        pendingSuggestions = SuggestionRequest(id, JSONObject().put("id", id).put("query", query), callback)
        handler.postDelayed(suggestionTimeout, 20_000)
        runCatching { if (web == null) createWebView(); dispatch() }
            .onFailure { finishSuggestions(null) }
    }

    fun cancelSuggestions() {
        val sent = pendingSuggestions?.sent == true
        pendingSuggestions = null
        handler.removeCallbacks(suggestionTimeout)
        if (sent) web?.evaluateJavascript("window.cancelSuggestions();", null)
    }

    private fun finishSuggestions(results: List<DestinationSuggestion>?) {
        val request = pendingSuggestions ?: return
        cancelSuggestions()
        request.callback(results)
    }

    @SuppressLint("SetJavaScriptEnabled")
    private fun createWebView() {
        web=WebView(context).apply {
            settings.javaScriptEnabled=true
            settings.allowFileAccess=false; settings.allowContentAccess=false
            settings.mixedContentMode=WebSettings.MIXED_CONTENT_NEVER_ALLOW
            val userAgent = settings.userAgentString
            addJavascriptInterface(Bridge(),"BmsRiding")
            webChromeClient=object : WebChromeClient() {
                override fun onConsoleMessage(message: ConsoleMessage?): Boolean {
                    if (BuildConfig.DEBUG) android.util.Log.d("CompanionRiding",message?.message().orEmpty().replace(Regex("[a-fA-F0-9]{32}"),"[隐藏]").take(240))
                    return true
                }
            }
            webViewClient=object : WebViewClient() {
                override fun shouldOverrideUrlLoading(view: WebView, request: WebResourceRequest) = true
                override fun shouldInterceptRequest(view: WebView, request: WebResourceRequest): WebResourceResponse {
                    if (request.url.toString() == PAGE && request.isForMainFrame) {
                        return WebResourceResponse("text/html","UTF-8",200,"OK",mapOf("Content-Security-Policy" to
                            "default-src 'none'; script-src 'self' 'unsafe-inline' 'unsafe-eval' https://*.amap.com; connect-src 'self' https://*.amap.com; img-src data: https://*.amap.com; style-src 'unsafe-inline'; worker-src blob:; frame-src 'none'; object-src 'none'; base-uri 'none'"),context.assets.open("companion-riding.html"))
                    }
                    if (request.isForMainFrame || request.method != "GET" || !trustedResource(request.url.toString())) return unavailable()
                    return resource(request,userAgent)
                }
                override fun onPageFinished(view: WebView, url: String) {
                    if (view !== web || url != PAGE) return
                    ready = true
                    if (pending == null && pendingSuggestions == null) warmSdk(view)
                    dispatch()
                }
                override fun onReceivedError(view: WebView, request: WebResourceRequest, error: WebResourceError) {
                    if (!request.isForMainFrame || view !== web) return
                    if (pending == null) { web = null; ready = false; view.destroy() }
                    finish(Result.failure(IllegalStateException("骑行规划页面加载失败")))
                    finishSuggestions(null)
                }
                override fun onRenderProcessGone(view: WebView, detail: RenderProcessGoneDetail): Boolean {
                    ready=false; web=null; view.destroy()
                    finishSuggestions(null)
                    finish(Result.failure(IllegalStateException("系统 WebView 已退出，请重试骑行规划")))
                    return true
                }
            }
            loadUrl(PAGE)
        }
    }

    private fun warmSdk(view: WebView) {
        view.evaluateJavascript(
            "if (typeof loadAMap === 'function') Promise.resolve().then(loadAMap).catch(() => {});",
            null,
        )
    }

    private fun resource(request: WebResourceRequest, userAgent: String): WebResourceResponse {
        val connection=runCatching { CompanionMaps.openConnection(context,request.url.toString()) }.getOrNull() ?: return unavailable()
        return try {
            connection.setRequestProperty("User-Agent",userAgent)
            // Keep the SDK's browser identity while choosing an internet network independently of cast Wi-Fi.
            request.requestHeaders.filterKeys { it.equals("User-Agent",true) || it.equals("Referer",true) || it.equals("Origin",true) }
                .forEach { (name,value) -> connection.setRequestProperty(name,value) }
            check(connection.responseCode == 200)
            val headers=connection.headerFields.entries.mapNotNull { (name,values) ->
                name?.takeUnless { it.lowercase() in setOf("content-length","content-encoding","transfer-encoding") }?.let { it to values.joinToString(",") }
            }.toMap()
            val input=object : FilterInputStream(connection.inputStream) {
                private var bytes=0
                override fun read(): Int = super.read().also { if (it >= 0) { bytes++; check(bytes <= 8_000_000) } }
                override fun read(buffer: ByteArray, offset: Int, length: Int): Int = `in`.read(buffer,offset,length).also {
                    if (it > 0) { bytes+=it; check(bytes <= 8_000_000) }
                }
                override fun close() { try { super.close() } finally { connection.disconnect() } }
            }
            WebResourceResponse(connection.contentType?.substringBefore(';') ?: "application/javascript","UTF-8",200,"OK",headers,input)
        } catch (error: Exception) {
            android.util.Log.w("CompanionRiding","${request.url.host}${request.url.path}: ${error.javaClass.simpleName}")
            connection.disconnect(); unavailable()
        }
    }

    private fun dispatch() {
        if (!ready) return
        pending?.takeUnless { it.sent }?.let {
            it.sent = true
            web?.evaluateJavascript("window.planRiding(${it.data});", null)
        }
        pendingSuggestions?.takeUnless { it.sent }?.let {
            it.sent = true
            web?.evaluateJavascript("window.suggestDestinations(${it.data});", null)
        }
    }

    private inner class Bridge {
        @JavascriptInterface fun completeSuggestions(id: String, payload: String) {
            handler.post {
                if (pendingSuggestions?.id != id) return@post
                finishSuggestions(runCatching { DestinationSuggestion.parse(payload) }.getOrNull())
            }
        }

        @JavascriptInterface fun complete(id: String, payload: String) {
            handler.post {
                val request = pending ?: return@post
                if (id != request.id || request.parsing) return@post
                request.parsing = true
                routeWorker.execute {
                    val result = runCatching { parseRouteResponse(payload, request.name) }
                    handler.post {
                        if (pending === request) finish(result)
                    }
                }
            }
        }
    }

    private fun parseRouteResponse(payload: String, name: String): Pair<NavPoint, NavRoute> {
        require(payload.length <= 2_000_000) { "骑行路线响应过大" }
        val json = JSONObject(payload)
        val route = CompanionMaps.parseRoute(json, name)
        val pair = json.getJSONArray("destination")
        require(pair.length() == 2)
        val destination = NavigationDestination.gcjPoint(pair.getDouble(0), pair.getDouble(1))
        requireNotNull(destination) { "目的地坐标超出范围" }
        return destination to route
    }

    private fun finish(result: Result<Pair<NavPoint,NavRoute>>) {
        val request=pending ?: return
        pending=null; handler.removeCallbacks(timeout)
        if (result.isFailure) { web?.destroy(); web=null; ready=false }
        else web?.evaluateJavascript("window.cancelRiding && window.cancelRiding();",null)
        request.callback(result)
    }

    fun cancel() { finish(Result.failure(CancellationException("骑行规划已取消"))) }
    fun close() {
        closed = true
        cancelSuggestions()
        cancel()
        routeWorker.shutdownNow()
        web?.destroy()
        web = null
        ready = false
    }

    companion object {
        const val ORIGIN = "https://fuckbms.com"
        // 使用与网页相同的源，SDK 可直接访问已有的高德代理。
        private const val PAGE = "$ORIGIN/_app/companion-riding.html"
        private val proxyPaths = setOf("/_AMapService/config", "/_AMapService/v3/assistant/inputtips",
            "/_AMapService/v3/geocode/geo", "/_AMapService/v4/direction/bicycling", "/_AMapService/v3/log/init")

        fun trustedResource(url: String): Boolean = runCatching {
            val uri=java.net.URI(url)
            if (uri.scheme != "https" || uri.userInfo != null || (uri.port != -1 && uri.port != 443)) return false
            val host=uri.host ?: return false
            if (host == "fuckbms.com") uri.rawPath in proxyPaths
            else host == "amap.com" || host.endsWith(".amap.com")
        }.getOrDefault(false)
        private fun unavailable() = WebResourceResponse("text/plain","UTF-8",503,"Unavailable",emptyMap(),ByteArrayInputStream(ByteArray(0)))
    }
}
