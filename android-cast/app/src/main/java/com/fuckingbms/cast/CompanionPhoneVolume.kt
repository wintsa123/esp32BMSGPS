package com.fuckingbms.cast

import org.json.JSONObject
import kotlin.math.roundToInt

internal class CompanionPhoneVolume(
    private val read: () -> Steps?,
    private val write: (Int) -> Unit,
    private val onAudioError: (RuntimeException) -> Unit,
) {
    data class Steps(val min: Int, val max: Int, val current: Int) {
        fun percent(): Int {
            if (max <= min) return if (current <= 0) 0 else 100
            return ((current.coerceIn(min, max) - min) * 100.0 / (max - min)).roundToInt()
        }

        fun index(percent: Int): Int = min + ((max - min) * percent.toDouble() / 100).roundToInt()
    }

    private var reported: Steps? = null
    private var reportedAt = 0L

    fun reset() {
        reported = null
    }

    fun apply(percent: Int) {
        withAudio {
            val steps = read() ?: return@withAudio
            if (steps.max > steps.min) {
                val index = steps.index(percent)
                if (index != steps.current) write(index)
            }
        }
    }

    fun report(transport: DeviceTransport, now: Long, force: Boolean) {
        val steps = withAudio(read) ?: return
        if (!force && steps == reported && now - reportedAt < 5_000L) return
        transport.request("POST", "/api/companion", JSONObject()
            .put("op", "volume").put("slot", 0).put("offset", steps.percent()))
        reported = steps
        reportedAt = now
    }

    private fun <T> withAudio(operation: () -> T): T? = try {
        operation()
    } catch (error: RuntimeException) {
        onAudioError(error)
        null
    }
}
