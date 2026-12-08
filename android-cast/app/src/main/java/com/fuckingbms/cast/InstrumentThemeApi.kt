package com.fuckingbms.cast

import org.json.JSONObject
import java.io.ByteArrayOutputStream
import java.io.IOException
import java.io.InputStream
import java.net.HttpURLConnection
import java.net.URL
import java.security.MessageDigest

internal data class InstrumentTheme(
    val id: String,
    val nameZh: String,
    val nameEn: String,
    val file: String,
    val sha256: String,
) {
    fun name(english: Boolean) = if (english) nameEn else nameZh
}

internal class InstrumentThemeApi(
    private val openInternet: (URL) -> HttpURLConnection,
    private val openLan: (URL) -> HttpURLConnection,
) {
    fun fetchCatalog(): Catalog {
        val failures = mutableListOf<String>()
        for (source in Source.entries) {
            try {
                return parseCatalog(fetch(source.catalog, MAX_CATALOG_BYTES), source)
            } catch (error: Exception) {
                failures += "${source.label}: ${error.message}"
            }
        }
        throw IOException(failures.joinToString(" · "))
    }

    fun download(catalog: Catalog, theme: InstrumentTheme, progress: (Int) -> Unit): ByteArray {
        val bytes = fetch(URL(catalog.source.catalog, theme.file), PACKAGE_BYTES, progress)
        if (!matchesPackage(theme, bytes)) throw IOException("Invalid theme package size or SHA-256")
        return bytes
    }

    fun active(host: String): String = deviceRequest(host)

    fun active(session: DeviceBleSession): String = parseActive(
        session.request("GET", DEVICE_PATH, null),
    )

    fun apply(session: DeviceBleSession, theme: InstrumentTheme, bytes: ByteArray, sent: () -> Unit): String {
        require(matchesPackage(theme, bytes)) { "Invalid theme package size or SHA-256" }
        sent()
        val body = JSONObject().put("package", bytes.joinToString("") { byte -> "%02x".format(byte) })
        return parseActive(session.request("POST", DEVICE_PATH, body)).also {
            if (it != theme.id) throw IOException("ESP32 reported a different active theme ($it)")
        }
    }

    fun restoreDefault(session: DeviceBleSession, sent: () -> Unit): String {
        sent()
        val body = JSONObject().put("package", "")
        return parseActive(session.request("POST", DEVICE_PATH, body)).also {
            if (it != DEFAULT_THEME) throw IOException("ESP32 reported a different active theme ($it)")
        }
    }

    fun apply(host: String, theme: InstrumentTheme, bytes: ByteArray, sent: () -> Unit): String {
        require(matchesPackage(theme, bytes)) { "Invalid theme package size or SHA-256" }
        return deviceRequest(host, bytes, sent).also {
            if (it != theme.id) throw IOException("ESP32 reported a different active theme ($it)")
        }
    }

    fun restoreDefault(host: String, sent: () -> Unit): String =
        deviceRequest(host, ByteArray(0), sent).also {
            if (it != DEFAULT_THEME) throw IOException("ESP32 reported a different active theme ($it)")
        }

    private fun parseActive(reply: String): String =
        (JSONObject(reply).opt("active") as? String).let {
            if (it == null || !THEME_ID.matches(it)) throw IOException("Invalid active theme in ESP32 response")
            it
        }

    private fun fetch(url: URL, maxBytes: Int, progress: ((Int) -> Unit)? = null): ByteArray {
        val connection = openInternet(url).apply {
            useCaches = false
            instanceFollowRedirects = false
        }
        return try {
            if (connection.responseCode != HttpURLConnection.HTTP_OK) throw HttpFailure(connection.responseCode)
            if (connection.contentLengthLong > maxBytes) throw IOException("Market response is too large")
            connection.inputStream.use { it.readBounded(maxBytes, progress) }
        } finally {
            connection.disconnect()
        }
    }

    private fun deviceRequest(host: String, payload: ByteArray? = null, sent: (() -> Unit)? = null): String {
        val device = DashboardPolicy.localHost(host)
        val connection = openLan(URL("http://$device$DEVICE_PATH")).apply {
            connectTimeout = 4_000
            readTimeout = 10_000
            useCaches = false
            instanceFollowRedirects = false
            if (payload != null) {
                requestMethod = "POST"
                setRequestProperty("Content-Type", "application/octet-stream")
                doOutput = true
                setFixedLengthStreamingMode(payload.size)
            }
        }
        return try {
            if (payload != null) {
                connection.outputStream.use { it.write(payload) }
                sent?.invoke()
            }
            val code = connection.responseCode
            if (code != HttpURLConnection.HTTP_OK) {
                val detail = runCatching {
                    connection.errorStream?.use { it.readBounded(MAX_DEVICE_REPLY_BYTES).decodeToString() }
                }.getOrNull()
                val message = detail?.let { runCatching { JSONObject(it).optString("error") }.getOrNull() }
                throw HttpFailure(code, message?.takeIf { it.isNotBlank() } ?: detail.orEmpty())
            }
            val reply = connection.inputStream.use { it.readBounded(MAX_DEVICE_REPLY_BYTES).decodeToString() }
            parseActive(reply)
        } finally {
            connection.disconnect()
        }
    }

    private fun InputStream.readBounded(limit: Int, progress: ((Int) -> Unit)? = null): ByteArray {
        val buffer = ByteArray(minOf(limit, DEFAULT_BUFFER_SIZE))
        val output = ByteArrayOutputStream()
        while (output.size() < limit) {
            val read = read(buffer, 0, minOf(buffer.size, limit - output.size()))
            if (read < 0) return output.toByteArray()
            output.write(buffer, 0, read)
            progress?.invoke(output.size() * 100 / limit)
        }
        if (read() != -1) throw IOException("Response is too large")
        return output.toByteArray()
    }

    enum class Source(val label: String, base: String) {
        CLOUDFLARE("Cloudflare", UpdateApi.BASE_URL),
        GITHUB("GitHub", "https://raw.githubusercontent.com/wintsa123/espBmsSetting/main/public/");

        val catalog = URL(base + "instrument-themes/catalog.json")
    }

    data class Catalog(val source: Source, val themes: List<InstrumentTheme>, private val value: JSONObject) {
        fun cacheBytes() = JSONObject().put("source", source.name).put("catalog", value).toString().encodeToByteArray()
    }

    class HttpFailure(val status: Int, detail: String = "") : IOException(
        if (detail.isBlank()) "HTTP $status" else "HTTP $status · ${detail.take(120)}",
    )

    companion object {
        const val DEFAULT_THEME = "default"
        private const val MAX_CATALOG_BYTES = 64 * 1024
        const val MAX_CACHED_CATALOG_BYTES = MAX_CATALOG_BYTES + 128
        const val PACKAGE_BYTES = 32
        private const val MAX_DEVICE_REPLY_BYTES = 2 * 1024
        private const val DEVICE_PATH = "/api/instrument-theme"
        private val THEME_ID = Regex("[a-z0-9-]{1,12}")
        private val PACKAGE_SIGNATURE = byteArrayOf('B'.code.toByte(), 'M'.code.toByte(), 'S'.code.toByte(), 'T'.code.toByte(), 1)
        private val FILE_NAME = Regex("[a-zA-Z0-9][a-zA-Z0-9_-]{0,63}\\.bmst")
        private val SHA256 = Regex("[a-fA-F0-9]{64}")

        fun parseCachedCatalog(bytes: ByteArray): Catalog {
            val cache = JSONObject(bytes.decodeToString())
            return parseCatalog(cache.getJSONObject("catalog"), Source.valueOf(cache.getString("source")))
        }

        private fun parseCatalog(bytes: ByteArray, source: Source): Catalog =
            parseCatalog(JSONObject(bytes.decodeToString()), source)

        private fun parseCatalog(catalog: JSONObject, source: Source): Catalog {
            require(catalog.opt("schema") == 1) { "Unsupported market catalog schema" }
            val themes = catalog.getJSONArray("themes")
            val knownIds = mutableSetOf<String>()
            val entries = List(themes.length()) { index ->
                val entry = themes.getJSONObject(index)
                val id = entry.getString("id")
                val nameZh = entry.getString("nameZh").trim()
                val nameEn = entry.getString("nameEn").trim()
                val file = entry.getString("file")
                val sha256 = entry.getString("sha256")
                require(THEME_ID.matches(id) && id != DEFAULT_THEME && knownIds.add(id) &&
                    nameZh.length in 1..120 && nameEn.length in 1..120 && FILE_NAME.matches(file) &&
                    SHA256.matches(sha256)) { "Invalid market catalog entry (${index + 1})" }
                InstrumentTheme(id, nameZh, nameEn, file, sha256.lowercase())
            }
            return Catalog(source, entries, catalog)
        }

        fun matchesPackage(theme: InstrumentTheme, bytes: ByteArray): Boolean {
            if (bytes.size != PACKAGE_BYTES || !bytes.copyOfRange(0, 5).contentEquals(PACKAGE_SIGNATURE)) return false
            val packageId = theme.id.encodeToByteArray().copyOf(12)
            if (!bytes.copyOfRange(8, 20).contentEquals(packageId)) return false
            val digest = MessageDigest.getInstance("SHA-256").digest(bytes)
            return digest.joinToString("") { "%02x".format(it) } == theme.sha256
        }
    }
}
