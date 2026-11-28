package com.fuckingbms.cast

internal object Lyrics {
    data class Line(val timeMs: Long, val text: String)
    data class PublishedText(val text: String, val allowCurrentLine: Boolean = true)
    data class Published(val lines: List<Line>, val currentLine: String = "") {
        fun at(positionMs: Long): String = if (lines.isEmpty()) currentLine else current(lines, positionMs)
    }

    const val MAX_TEXT_LENGTH = 200000
    private val spacing = Regex("\\s+")
    private val lrcTag = Regex("^\\[[a-zA-Z][a-zA-Z0-9_-]*:.*]$")
    private val stamp = Regex("\\[(\\d{1,3}):(\\d{2})(?:[.:](\\d{1,3}))?]")

    fun parse(text: String): List<Line> {
        var offset = Regex("\\[offset:([+-]?\\d+)]", RegexOption.IGNORE_CASE).find(text)?.groupValues?.get(1)?.toLongOrNull() ?: 0L
        offset = offset.coerceIn(-60000, 60000)
        return text.take(MAX_TEXT_LENGTH).lineSequence().flatMap { raw ->
            val words = raw.replace(stamp, "").trim().take(200)
            stamp.findAll(raw).mapNotNull { match ->
                val minutes = match.groupValues[1].toLongOrNull() ?: return@mapNotNull null
                val seconds = match.groupValues[2].toLongOrNull() ?: return@mapNotNull null
                if (seconds > 59) return@mapNotNull null
                val fraction = match.groupValues[3].padEnd(3, '0').take(3).toLongOrNull() ?: 0
                Line((minutes * 60000 + seconds * 1000 + fraction + offset).coerceAtLeast(0), words)
            }
        }.take(5000).sortedBy { it.timeMs }.toList()
    }

    fun published(source: PublishedText, title: String, artist: String): Published? {
        val text = source.text.take(MAX_TEXT_LENGTH)
        val titleLabel = label(title)
        val artistLabel = label(artist)
        val trackLabels = mutableSetOf(titleLabel, artistLabel, "")
        if (titleLabel.isNotEmpty() && artistLabel.isNotEmpty()) {
            for (separator in listOf(" - ", " – ", " — ", " / ", " · ", " by ")) {
                trackLabels.add(titleLabel + separator + artistLabel)
                trackLabels.add(artistLabel + separator + titleLabel)
            }
        }
        fun isLyric(line: String): Boolean = label(line) !in trackLabels && !lrcTag.matches(line)

        val lines = parse(text)
        if (lines.isNotEmpty()) {
            if (lines.none { isLyric(it.text) }) return null
            // 保留空白时间点，让前一句按播放器提供的时间清屏。
            return Published(lines.map { if (isLyric(it.text)) it else it.copy(text = "") })
        }
        if (!source.allowCurrentLine || stamp.containsMatchIn(text)) return null
        // 无时间轴时只接收播放器发布的一行。
        val line = text.trim().takeIf { '\n' !in it && '\r' !in it && isLyric(it) } ?: return null
        return Published(emptyList(), line.take(200))
    }

    private fun label(text: String): String = text.trim().replace(spacing, " ").lowercase()

    fun current(lines: List<Line>, positionMs: Long): String = lines.lastOrNull { it.timeMs <= positionMs }?.text.orEmpty()
}
