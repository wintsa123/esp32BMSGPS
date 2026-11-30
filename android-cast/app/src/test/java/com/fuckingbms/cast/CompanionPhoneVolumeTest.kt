package com.fuckingbms.cast

import org.junit.Assert.assertEquals
import org.junit.Assert.assertThrows
import org.junit.Test
import org.json.JSONObject

class CompanionPhoneVolumeTest {
    private class Panel : DeviceTransport {
        val reports = mutableListOf<Int>()
        var failNext = false

        override fun request(method: String, path: String, body: JSONObject?): String {
            assertEquals("POST", method)
            assertEquals("/api/companion", path)
            val report = checkNotNull(body)
            assertEquals("volume", report.getString("op"))
            assertEquals(0, report.getInt("slot"))
            if (failNext) {
                failNext = false
                error("BLE disconnected")
            }
            reports += report.getInt("offset")
            return ""
        }
    }

    @Test fun reportsFirstReadingChangesHeartbeatAndReconnect() {
        val panel = Panel()
        var steps = CompanionPhoneVolume.Steps(0, 15, 5)
        val sync = CompanionPhoneVolume({ steps }, {}, { throw it })
        sync.report(panel, 100, false)
        sync.report(panel, 5_099, false)
        assertEquals(listOf(33), panel.reports)

        sync.report(panel, 5_100, false)
        steps = steps.copy(current = 6)
        sync.report(panel, 5_200, false)
        sync.reset()
        sync.report(panel, 5_300, false)
        assertEquals(listOf(33, 33, 40, 40), panel.reports)
    }

    @Test fun roundsToRealStepsAndReportsAudioReadback() {
        assertEquals(15, CompanionPhoneVolume.Steps(0, 50, 0).index(29))
        val panel = Panel()
        var steps = CompanionPhoneVolume.Steps(2, 9, 2)
        val writes = mutableListOf<Int>()
        val sync = CompanionPhoneVolume({ steps }, { index ->
            writes += index
            steps = steps.copy(current = index.coerceAtMost(7))
        }, { throw it })

        sync.apply(0)
        sync.apply(50)
        sync.report(panel, 100, true)
        sync.apply(100)
        sync.report(panel, 200, true)
        assertEquals(listOf(6, 9), writes)
        assertEquals(listOf(57, 71), panel.reports)
    }

    @Test fun fixedAndFailedWritesStillReportTheActualLevel() {
        val panel = Panel()
        var steps = CompanionPhoneVolume.Steps(5, 5, 5)
        var writes = 0
        var errors = 0
        val sync = CompanionPhoneVolume({ steps }, {
            writes++
            throw SecurityException("Audio policy rejected the change")
        }, { errors++ })

        sync.apply(0)
        sync.report(panel, 100, true)
        steps = CompanionPhoneVolume.Steps(0, 15, 9)
        sync.apply(0)
        sync.report(panel, 200, true)
        sync.report(panel, 300, true)
        assertEquals(1, writes)
        assertEquals(1, errors)
        assertEquals(listOf(100, 60, 60), panel.reports)
    }

    @Test fun failedReadsAndPostsCanBeRetried() {
        val panel = Panel()
        var canRead = false
        var errors = 0
        val sync = CompanionPhoneVolume({
            check(canRead)
            CompanionPhoneVolume.Steps(0, 15, 0)
        }, {}, { errors++ })

        sync.report(panel, 100, false)
        assertEquals(1, errors)
        assertEquals(emptyList<Int>(), panel.reports)

        canRead = true
        panel.failNext = true
        assertThrows(IllegalStateException::class.java) { sync.report(panel, 200, false) }
        sync.report(panel, 300, false)
        assertEquals(listOf(0), panel.reports)
    }
}
