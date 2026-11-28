package com.fuckingbms.cast

import android.app.Instrumentation
import android.content.Intent
import android.content.res.Configuration
import android.graphics.drawable.ColorDrawable
import android.os.SystemClock
import android.view.View
import android.view.ViewGroup
import android.webkit.WebView
import android.widget.TextView
import java.util.concurrent.ArrayBlockingQueue
import java.util.concurrent.TimeUnit
import org.json.JSONObject

internal object CompanionPageChecks {
    fun run(test: Instrumentation) {
        val host = test.startActivitySync(Intent(test.targetContext, DashboardActivity::class.java)
            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
        try {
            lateinit var web: WebView
            test.runOnMainSync { web = views(host.window.decorView).filterIsInstance<WebView>().single() }
            fun js(expression: String): String? {
                val value = ArrayBlockingQueue<String>(1)
                test.runOnMainSync { web.evaluateJavascript(expression) { value.offer(it) } }
                return value.poll(5, TimeUnit.SECONDS)
            }
            val deadline = SystemClock.elapsedRealtime() + 10_000
            while (js("typeof window.BmsNative?.openCompanionThemed === 'function'") != "true") {
                check(SystemClock.elapsedRealtime() < deadline) { "Dashboard theme interface did not load" }
                SystemClock.sleep(100)
            }
            fun checkPage(expression: String, title: String, action: String, color: Int, absent: String) {
                val monitor = test.addMonitor(CompanionActivity::class.java.name, null, false)
                val page = try {
                    js(expression)
                    checkNotNull(test.waitForMonitorWithTimeout(monitor, 5_000)) { "Dashboard did not open $title" }
                } finally { test.removeMonitor(monitor) }
                test.runOnMainSync {
                    try {
                        val root = page.findViewById<ViewGroup>(android.R.id.content).getChildAt(0)
                        check((root.background as? ColorDrawable)?.color == color) { "$title background did not match dashboard" }
                        val labels = views(root).filterIsInstance<TextView>().toList()
                        check(labels.any { it.isAccessibilityHeading && it.text.toString() == title }) { "$title heading missing" }
                        check(labels.any { it.text.toString() == action }) { "$title action missing" }
                        check(labels.none { it.text.toString() == absent }) { "$title contains controls from another page" }
                        val back = views(root).single { it.contentDescription?.toString() in listOf("Back", "返回") }
                        back.performClick()
                        check(page.isFinishing) { "$title back action did not close the page" }
                    } finally { if (!page.isFinishing) page.finish() }
                }
                test.waitForIdleSync()
            }
            val light = JSONObject.quote("""{"bg-page":"#E9F4E2"}""")
            checkPage("BmsNative.openCompanionThemed('music','en',false,$light)", "Music & lyrics",
                "Show music on display", 0xffe9f4e2.toInt(), "Start navigation")
            val dark = JSONObject.quote("""{"bg-page":"#122311"}""")
            checkPage("BmsNative.openCompanionThemed('navigation','zh',true,$dark)", "实时导航",
                "开始导航", 0xff122311.toInt(), "在设备显示音乐")
            val systemDark = host.resources.configuration.uiMode and Configuration.UI_MODE_NIGHT_MASK == Configuration.UI_MODE_NIGHT_YES
            val defaultBackground = if (systemDark) 0xff141218.toInt() else 0xfff3edf7.toInt()
            checkPage("BmsNative.openCompanion('settings','zh')", "同步与地图设置", "保存地图设置", defaultBackground, "开始导航")
        } finally { test.runOnMainSync { host.finish() } }
    }

    private fun views(root: View): Sequence<View> = sequence {
        yield(root)
        if (root is ViewGroup) for (index in 0 until root.childCount) yieldAll(views(root.getChildAt(index)))
    }
}
