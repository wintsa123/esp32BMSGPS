package com.fuckingbms.cast

import org.json.JSONArray
import org.json.JSONObject

data class CastTarget(
    val rotation: Int,
    val width: Int,
    val height: Int,
    val pipelineFrameWidth: Int? = null,
    val pipelineFrameHeight: Int? = null,
) {
    init {
        require(rotation in 0..3)
        require(width in 1..CastInfo.MAX_DIMENSION && height in 1..CastInfo.MAX_DIMENSION)
        require(width != height)
    }

    val landscape: Boolean get() = width > height

    internal fun pipelineTarget(): CastTarget {
        val frameWidth = pipelineFrameWidth ?: return this
        val frameHeight = pipelineFrameHeight ?: return this
        if (frameWidth !in 1..width || frameHeight !in 1..height || frameWidth == frameHeight ||
            (frameWidth > frameHeight) != landscape
        ) return this
        return CastTarget(rotation, frameWidth, frameHeight)
    }
}

data class CastInfo(
    val physicalWidth: Int,
    val physicalHeight: Int,
    val orientations: List<CastTarget>,
    val codec: String,
    val jpegQuality: Int,
    val targetFps: Int,
    val maxFrameBytes: Int,
    val pipelineFrames: Int? = null,
    val pipelineFps: Int? = null,
) {
    init {
        require(physicalWidth in 1..MAX_DIMENSION && physicalHeight in 1..MAX_DIMENSION)
        require(codec == "jpeg") { "设备投屏编码不兼容" }
        require(jpegQuality in CastProtocol.FALLBACK_JPEG_QUALITY..100)
        require(targetFps in 1..CastProtocol.TARGET_FPS)
        require(maxFrameBytes in 1..CastProtocol.MAX_FRAME_BYTES)
        require(orientations.size == 2)
        require(orientations.any { it.landscape })
        require(orientations.any { !it.landscape })
        require(orientations.all {
            (it.width == physicalWidth && it.height == physicalHeight) ||
                (it.width == physicalHeight && it.height == physicalWidth)
        })
        require(orientations.all { it.landscape == (it.rotation % 2 == 1) })
    }

    val width: Int get() = orientations.first().width
    val height: Int get() = orientations.first().height
    val rotation: Int get() = orientations.first().rotation

    val sendWindow: Int
        get() = if (pipelineFps != null && pipelineFps > 0 && pipelineFrames != null && pipelineFrames >= 2) {
            pipelineFrames.coerceAtMost(CastProtocol.MAX_PIPELINE_FRAMES)
        } else {
            1
        }

    val captureFps: Int
        get() = if (sendWindow > 1) requireNotNull(pipelineFps).coerceAtMost(CastProtocol.MAX_PIPELINE_FPS)
            else targetFps

    internal fun mediaTarget(panel: CastTarget): CastTarget =
        if (sendWindow > 1) panel.pipelineTarget() else panel

    internal fun targetForPanelRotation(rotation: Int): CastTarget {
        require(rotation in 0..3)
        // 固件只公布横、竖两组尺寸，反向共用同组尺寸，帧头保留实际方向。
        return orientations.first { it.rotation % 2 == rotation % 2 }.copy(rotation = rotation)
    }

    internal fun bridgeCapabilities(): String = JSONObject()
        .put("maxFps", captureFps)
        .put("maxFrameBytes", maxFrameBytes)
        .put("maxBitrateKbps", CastOptions.MAX_BITRATE_KBPS)
        .put("orientations", JSONArray().apply {
            orientations.forEach { panel ->
                val media = mediaTarget(panel)
                put(JSONObject().put("width", panel.width).put("height", panel.height).apply {
                    if (media !== panel) put("reducedWidth", media.width).put("reducedHeight", media.height)
                })
            }
        }).toString()

    companion object {
        const val MAX_DIMENSION = 4096

        fun parse(json: String): CastInfo {
            require(integer(json, "protocol_version") == CastProtocol.VERSION) { "设备协议版本不兼容" }
            val orientationsBody = Regex("\\\"orientations\\\"\\s*:\\s*\\[(.*?)\\]", RegexOption.DOT_MATCHES_ALL)
                .find(json)?.groupValues?.get(1) ?: error("设备未返回投屏方向")
            val orientations = Regex("\\{([^{}]*)\\}").findAll(orientationsBody).map { match ->
                val fields = match.groupValues[1]
                CastTarget(
                    rotation = integer(fields, "rotation"),
                    width = integer(fields, "width"),
                    height = integer(fields, "height"),
                    pipelineFrameWidth = optionalInteger(fields, "pipeline_frame_width"),
                    pipelineFrameHeight = optionalInteger(fields, "pipeline_frame_height"),
                )
            }.toList()
            return CastInfo(
                physicalWidth = integer(json, "physical_width"),
                physicalHeight = integer(json, "physical_height"),
                orientations = orientations,
                codec = string(json, "codec"),
                jpegQuality = integer(json, "jpeg_quality"),
                targetFps = integer(json, "target_fps"),
                maxFrameBytes = integer(json, "max_frame_bytes"),
                pipelineFrames = optionalInteger(json, "pipeline_frames"),
                pipelineFps = optionalInteger(json, "pipeline_fps"),
            )
        }

        private fun integer(json: String, name: String): Int =
            Regex("\\\"${Regex.escape(name)}\\\"\\s*:\\s*(\\d+)").find(json)?.groupValues?.get(1)?.toIntOrNull()
                ?: error("设备返回数据无效")

        private fun optionalInteger(json: String, name: String): Int? =
            Regex(""""${Regex.escape(name)}"\s*:\s*(\d+)\s*(?=[,}]|$)""")
                .find(json)?.groupValues?.get(1)?.toIntOrNull()

        private fun string(json: String, name: String): String =
            Regex("\\\"${Regex.escape(name)}\\\"\\s*:\\s*\\\"([^\\\"]+)\\\"")
                .find(json)?.groupValues?.get(1) ?: error("设备返回数据无效")
    }
}

internal data class CastOptions(
    val resolution: String = "auto",
    val fps: Int = 0,
    val bitrateKbps: Int = 0,
) {
    fun profile(info: CastInfo): CastProfile {
        val captureFps = if (fps > 0) minOf(fps, info.captureFps) else info.captureFps
        val maxKbps = (info.maxFrameBytes.toLong() * captureFps * 8L / 1_000L)
            .coerceAtMost(MAX_BITRATE_KBPS.toLong()).toInt()
        val targetKbps = when {
            bitrateKbps > 0 -> minOf(bitrateKbps, maxKbps)
            info.sendWindow > 1 -> minOf(AUTO_BITRATE_KBPS, maxKbps)
            else -> 0
        }
        val canReduce = info.orientations.all { info.mediaTarget(it) !== it }
        return CastProfile(
            captureFps = captureFps,
            mediaTargets = info.orientations.map { if (resolution != "native" && (resolution == "auto" || canReduce)) info.mediaTarget(it) else it },
            targetKbps = targetKbps,
        )
    }

    companion object {
        const val MAX_BITRATE_KBPS = 8_000
        private const val AUTO_BITRATE_KBPS = 2_100

        fun parse(value: String): CastOptions = runCatching {
            require(value.length <= 512)
            val json = JSONObject(value)
            val resolution = json.optString("resolution", "auto").takeIf { it in listOf("auto", "native", "reduced") } ?: "auto"
            CastOptions(resolution, json.optInt("fps"), json.optInt("bitrateKbps"))
        }.getOrDefault(CastOptions())
    }
}

internal data class CastProfile(val captureFps: Int, val mediaTargets: List<CastTarget>, val targetKbps: Int) {
    val averageFrameBytes: Int? get() = targetKbps.takeIf { it > 0 }?.let { it * 1_000 / (8 * captureFps) }

    fun mediaTarget(panel: CastTarget): CastTarget =
        mediaTargets.first { it.landscape == panel.landscape }.copy(rotation = panel.rotation)
}

internal fun parseCastPanelRotation(config: String): Int = when (JSONObject(config).optString("display_rotation")) {
    "portrait" -> 0
    "landscape" -> 1
    "inverted_portrait" -> 2
    "inverted_landscape" -> 3
    else -> error("设备未返回有效的屏幕方向")
}
