package com.fuckingbms.cast

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertThrows
import org.junit.Test
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.DataInputStream
import java.io.InputStream
import java.io.IOException
import java.net.HttpURLConnection
import java.net.InetSocketAddress
import java.net.Proxy
import java.net.ServerSocket
import java.net.URL
import java.security.MessageDigest
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit

class InstrumentThemeApiTest {
    private val pack = ByteArray(32) { it.toByte() }.also {
        "BMST".encodeToByteArray().copyInto(it)
        it[4] = 1
        "s1000rr".encodeToByteArray().copyOf(12).copyInto(it, 8)
    }
    private val hash = MessageDigest.getInstance("SHA-256").digest(pack).joinToString("") { "%02x".format(it) }
    private fun catalog(file: String = "s1000rr.bmst") = """
        {"schema":1,"themes":[{"id":"s1000rr","nameZh":"宝马 S1000RR","nameEn":"BMW S1000RR","file":"$file","sha256":"$hash"}]}
    """.trimIndent().encodeToByteArray()

    @Test fun fallbackCatalogUsesItsOwnOriginAndCacheRetainsIt() {
        val requests = mutableListOf<URL>()
        val api = InstrumentThemeApi(openInternet = { url ->
            requests += url
            when (url.path.substringAfterLast('/')) {
                "catalog.json" -> if (url.host == "fuckbms.com") response(url, 404) else response(url, body = catalog())
                "s1000rr.bmst" -> response(url, body = pack)
                else -> error("Unexpected path: $url")
            }
        }, openLan = { error("Unexpected LAN request") })

        val cached = InstrumentThemeApi.parseCachedCatalog(api.fetchCatalog().cacheBytes())
        val item = cached.themes.single()
        val updates = mutableListOf<Int>()
        assertArrayEquals(pack, api.download(cached, item, updates::add))
        assertEquals("宝马 S1000RR", item.name(false))
        assertEquals("BMW S1000RR", item.name(true))
        assertEquals(listOf(100), updates)
        assertEquals(listOf(
            "https://fuckbms.com/instrument-themes/catalog.json",
            "https://raw.githubusercontent.com/wintsa123/espBmsSetting/main/public/instrument-themes/catalog.json",
            "https://raw.githubusercontent.com/wintsa123/espBmsSetting/main/public/instrument-themes/s1000rr.bmst",
        ), requests.map(URL::toString))
    }

    @Test fun rejectsCatalogPathTraversalAndInvalidPackageLengthOrHash() {
        val badCatalog = InstrumentThemeApi(openInternet = { url -> response(url, body = catalog("../s1000rr.bmst")) },
            openLan = { error("Unexpected LAN request") })
        assertThrows(IOException::class.java) { badCatalog.fetchCatalog() }

        for (invalid in listOf(pack.copyOf(31), pack.copyOf(33), ByteArray(32))) {
            val api = InstrumentThemeApi(openInternet = { url ->
                response(url, body = if (url.path.endsWith(".json")) catalog() else invalid)
            }, openLan = { error("Unexpected LAN request") })
            val market = api.fetchCatalog()
            assertThrows(IOException::class.java) { api.download(market, market.themes.single()) {} }
        }
    }

    @Test fun rejectsPackageWithCorrectHashButDifferentId() {
        val item = InstrumentTheme("fireblade", "本田", "Honda", "fireblade.bmst", hash)
        assertFalse(InstrumentThemeApi.matchesPackage(item, pack))
    }

    @Test fun deviceUsesNativeGetAndBinaryPostWithoutOrigin() {
        data class Call(val method: String, val origin: String?, val type: String?, val length: String?, val body: ByteArray)
        val server = ServerSocket().apply {
            bind(InetSocketAddress("127.0.0.1", 0))
            soTimeout = 5_000
        }
        val listener = Executors.newSingleThreadExecutor()
        val calls = listener.submit<List<Call>> {
            List(3) {
                server.accept().use { socket ->
                    socket.soTimeout = 5_000
                    val input = DataInputStream(socket.getInputStream().buffered())
                    val method = input.readHttpLine().substringBefore(' ')
                    val headers = generateSequence { input.readHttpLine().takeIf(String::isNotEmpty) }
                        .associate { it.substringBefore(':').lowercase() to it.substringAfter(':').trim() }
                    val length = headers["content-length"]
                    val body = ByteArray(length?.toInt() ?: 0).also(input::readFully)
                    val active = if (body.isEmpty()) "default" else "s1000rr"
                    val reply = """{"active":"$active"}""".encodeToByteArray()
                    socket.getOutputStream().use { output ->
                        output.write("HTTP/1.1 200 OK\r\nContent-Length: ${reply.size}\r\nConnection: close\r\n\r\n".encodeToByteArray())
                        output.write(reply)
                    }
                    Call(method, headers["origin"], headers["content-type"], length, body)
                }
            }
        }
        try {
            val host = "192.168.4.1:8080"
            val api = InstrumentThemeApi(openInternet = { url -> response(url, body = catalog()) }, openLan = { url ->
                assertEquals("http://$host/api/instrument-theme", url.toString())
                URL("http://127.0.0.1:${server.localPort}${url.path}").openConnection(Proxy.NO_PROXY) as HttpURLConnection
            })
            val theme = api.fetchCatalog().themes.single()
            var sent = 0
            assertEquals("default", api.active(host))
            assertEquals("s1000rr", api.apply(host, theme, pack) { sent++ })
            assertEquals("default", api.restoreDefault(host) { sent++ })
            assertEquals(2, sent)

            val (read, apply, restore) = calls.get(2, TimeUnit.SECONDS)
            assertEquals("GET", read.method)
            assertNull(read.origin)
            for (write in listOf(apply, restore)) {
                assertEquals("POST", write.method)
                assertNull(write.origin)
                assertEquals("application/octet-stream", write.type)
            }
            assertEquals("32", apply.length)
            assertArrayEquals(pack, apply.body)
            assertEquals("0", restore.length)
            assertArrayEquals(ByteArray(0), restore.body)
        } finally {
            server.close()
            listener.shutdownNow()
        }
    }

    @Test fun firmwareReplyDefinesSuccessAndBleCannotOpenLanConnection() {
        val api = InstrumentThemeApi(openInternet = { url -> response(url, body = catalog()) }, openLan = { url ->
            check(url.host == "192.168.4.1")
            response(url, body = """{"active":"default"}""".encodeToByteArray())
        })
        val item = api.fetchCatalog().themes.single()
        assertThrows(IOException::class.java) { api.apply("192.168.4.1", item, pack) {} }
        assertThrows(IllegalArgumentException::class.java) { api.active("ble") }
    }

    private fun InputStream.readHttpLine(): String {
        val line = ByteArrayOutputStream()
        while (true) {
            val next = read()
            if (next < 0) throw IOException("Incomplete HTTP headers")
            if (next == '\n'.code) return line.toString(Charsets.US_ASCII.name()).trimEnd('\r')
            line.write(next)
        }
    }

    private fun response(url: URL, status: Int = 200, body: ByteArray = ByteArray(0)) = object : HttpURLConnection(url) {
        override fun connect() = Unit
        override fun disconnect() = Unit
        override fun usingProxy() = false
        override fun getResponseCode() = status
        override fun getInputStream() = ByteArrayInputStream(body)
        override fun getOutputStream() = java.io.ByteArrayOutputStream()
    }
}
