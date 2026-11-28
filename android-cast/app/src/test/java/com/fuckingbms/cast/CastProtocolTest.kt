package com.fuckingbms.cast

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.IOException
import org.junit.Assert.assertThrows

class CastProtocolTest {
    @Test fun reservesFourFramesAndRecyclesOnlyInOrder() {
        val window = CastAckWindow<Int>(4)
        for (sequence in 1..4) {
            assertTrue(window.hasRoom)
            window.reserve(sequence, 100L * sequence, sequence)
            assertNull(window.completeWrite())
        }
        assertFalse(window.hasRoom)
        assertEquals(100L, window.oldestSentAtNanos)
        assertThrows(IOException::class.java) { window.acknowledge(2, 500) }
        assertEquals(CastAckWindow.Receipt(1, 500), window.acknowledge(1, 500))
        assertTrue(window.hasRoom)
        assertEquals(200L, window.oldestSentAtNanos)
        window.reserve(5, 600, 5)
        assertNull(window.completeWrite())
        assertFalse(window.hasRoom)
        for (sequence in 2..5) {
            assertEquals(CastAckWindow.Receipt(sequence, 700), window.acknowledge(sequence, 700))
        }
        assertNull(window.oldestSentAtNanos)
        assertThrows(IOException::class.java) { window.acknowledge(5, 800) }
    }

    @Test fun handlesAckBeforeWriteReturnsAndKeepsLegacyWindowAtOne() {
        val window = CastAckWindow<String>(1)
        window.reserve(Int.MAX_VALUE, 100, "portrait")
        assertFalse(window.hasRoom)
        var presented: String? = null
        assertNull(window.acknowledge(Int.MAX_VALUE, 110) { presented = it })
        assertEquals("portrait", presented)
        assertFalse(window.hasRoom)
        assertThrows(IOException::class.java) { window.acknowledge(Int.MAX_VALUE, 111) }
        assertEquals(CastAckWindow.Receipt("portrait", 110), window.completeWrite())
        assertTrue(window.hasRoom)
        window.reserve(1, 120, "landscape")
        assertNull(window.completeWrite())
        assertEquals(CastAckWindow.Receipt("landscape", 130), window.acknowledge(1, 130))
    }

    @Test fun fourFrameWindowSustainsThirtyFiveFpsAtOneHundredMsAckLatency() {
        fun transmissions(capacity: Int): Int {
            val window = CastAckWindow<Int>(capacity)
            val acks = ArrayDeque<Pair<Int, Long>>()
            var sequence = 1
            for (timeMs in 0L..<10_000L) {
                while (acks.firstOrNull()?.second == timeMs) {
                    val (ack, _) = acks.removeFirst()
                    assertEquals(ack, window.acknowledge(ack, timeMs)?.value)
                }
                val newFrame = timeMs == 0L || timeMs * 35 / 1000 != (timeMs - 1) * 35 / 1000
                if (newFrame && window.hasRoom) {
                    window.reserve(sequence, timeMs, sequence)
                    window.completeWrite()
                    acks.addLast(sequence++ to timeMs + 100L)
                }
            }
            return sequence - 1
        }

        assertEquals(88, transmissions(1))
        assertEquals(350, transmissions(4))
    }

    @Test fun captureCadencePacesThirtyFiveFpsOnJitteredSixtyHzCallbacks() {
        val cadence = CastCaptureCadence(35)
        val captures = (0..<600).count { index ->
            val jitter = ((index % 5) - 2) * 300_000L
            cadence.shouldCapture(1_000_000L + index * 1_000_000_000L / 60 + jitter)
        }
        assertEquals(350, captures)
    }

    @Test fun parsesDeviceExitRequest() {
        assertTrue(
            CastProtocol.exitRequest(
                byteArrayOf(CastProtocol.EXIT_CAST, CastProtocol.VERSION.toByte()),
            ),
        )
        assertFalse(
            CastProtocol.exitRequest(
                byteArrayOf(CastProtocol.EXIT_CAST, (CastProtocol.VERSION - 1).toByte()),
            ),
        )
        assertFalse(CastProtocol.exitRequest(byteArrayOf(CastProtocol.EXIT_CAST)))
    }

    @Test fun jpegPacketKeepsProtocolHeaderAndMaskAcrossWebSocketLengthBoundaries() {
        val mask = byteArrayOf(0x12, 0x34, 0x56, 0x78)
        val packet = ByteArray(CastProtocol.MAX_CLIENT_PACKET_BYTES)
        for (payloadSize in listOf(125, 126, 65_535, 65_536, CastProtocol.MAX_FRAME_BYTES + 7)) {
            val jpeg = ByteArray(payloadSize - CastProtocol.FRAME_HEADER_BYTES) { (it * 17).toByte() }
            val input = jpeg.copyOf()
            val written = CastProtocol.writeMaskedJpeg(packet, 0x12345678, 0x89abcdef.toInt(), 3, jpeg)
            val length = when (payloadSize) {
                125 -> byteArrayOf(0xfd.toByte())
                126 -> byteArrayOf(0xfe.toByte(), 0, 126)
                65_535 -> byteArrayOf(0xfe.toByte(), 0xff.toByte(), 0xff.toByte())
                65_536 -> byteArrayOf(0xff.toByte(), 0, 0, 0, 0, 0, 1, 0, 0)
                else -> byteArrayOf(0xff.toByte(), 0, 0, 0, 0, 0, 4, 0, 7)
            }
            assertEquals(0x82.toByte(), packet[0])
            assertArrayEquals(length, packet.copyOfRange(1, 1 + length.size))
            val body = 1 + length.size + mask.size
            assertArrayEquals(mask, packet.copyOfRange(body - mask.size, body))
            assertEquals(body + payloadSize, written)
            val decoded = ByteArray(payloadSize) { index ->
                (packet[body + index].toInt() xor mask[index % mask.size].toInt()).toByte()
            }
            assertArrayEquals(
                byteArrayOf(CastProtocol.JPEG_FRAME, CastProtocol.VERSION.toByte(),
                    0x89.toByte(), 0xab.toByte(), 0xcd.toByte(), 0xef.toByte(), 3) + input,
                decoded,
            )
            assertArrayEquals(input, jpeg)
        }
    }

    @Test fun heartbeatWritesOnlyItsOwnPacketIntoReusedStorage() {
        val packet = ByteArray(20) { 0xff.toByte() }
        val written = CastProtocol.writeMaskedHeartbeat(packet, 0x12345678)
        assertEquals(7, written)
        assertArrayEquals(
            byteArrayOf(0x82.toByte(), 0x81.toByte(), 0x12, 0x34, 0x56, 0x78, 0x16),
            packet.copyOf(written),
        )
        assertEquals(0xff.toByte(), packet[written])
    }

    @Test fun captureCadenceKeepsTwentyFpsOnJitteredSixtyHzCallbacks() {
        val cadence = CastCaptureCadence(20)
        val captures = (0..<60).count { index ->
            val jitter = ((index % 5) - 2) * 300_000L
            cadence.shouldCapture(1_000_000L + index * 1_000_000_000L / 60 + jitter)
        }
        assertEquals(20, captures)
    }

    @Test fun captureCadenceSkipsBacklogAfterCaptureStalls() {
        val cadence = CastCaptureCadence(20)
        assertTrue(cadence.shouldCapture(0))
        assertTrue(cadence.shouldCapture(408_000_000))
        assertFalse(cadence.shouldCapture(418_000_000))
        assertTrue(cadence.shouldCapture(450_000_000))
    }

    @Test fun jpegQualityReducesOversizeFramesAndRecoversOnlyWithSustainedHeadroom() {
        val quality = CastJpegQuality(preferred = 90, limit = 1000)
        assertEquals(90, quality.current)
        assertFalse(quality.recordSize(2000))
        assertEquals(66, quality.current)
        repeat(7) { assertTrue(quality.recordSize(700)) }
        assertEquals(66, quality.current)
        assertTrue(quality.recordSize(1000))
        assertTrue(quality.recordSize(700))
        assertEquals(66, quality.current)
        repeat(7) { assertTrue(quality.recordSize(700)) }
        assertEquals(69, quality.current)
        assertFalse(quality.recordSize(100_000))
        assertFalse(quality.recordSize(100_000))
        assertEquals(45, quality.current)
        repeat(128) { assertTrue(quality.recordSize(700)) }
        assertEquals(90, quality.current)
    }

    @Test fun adjustsSoftAverageWithoutRejectingFramesBelowTheHardLimit() {
        val quality = CastJpegQuality(preferred = 90, limit = 5_000, averageFrameBytes = 1_000)
        repeat(4) { assertTrue(quality.recordSize(1_400)) }
        repeat(4) { assertTrue(quality.recordSize(600)) }
        assertEquals(90, quality.current)
        repeat(8) { assertTrue(quality.recordSize(1_500)) }
        assertEquals(82, quality.current)
        repeat(8) { assertTrue(quality.recordSize(750)) }
        assertEquals(84, quality.current)
        assertFalse(quality.recordSize(6_000))
        assertEquals(76, quality.current)
    }

    @Test fun parsesOnlyValidAck() {
        assertEquals(42, CastProtocol.ackSequence(byteArrayOf(0x81.toByte(), 0, 0, 0, 42)))
        assertNull(CastProtocol.ackSequence(byteArrayOf(0x81.toByte())))
    }

    @Test fun parsesTouchInputEvent() {
        val event = CastProtocol.inputEvent(
            byteArrayOf(
                CastProtocol.INPUT_TOUCH,
                CastProtocol.VERSION.toByte(),
                CastProtocol.INPUT_PHASE_MOVE.toByte(),
                0x01,
                0x2c,
                0x00,
                0x40,
            ),
        )
        assertEquals(CastProtocol.INPUT_PHASE_MOVE, event?.phase)
        assertEquals(300, event?.x)
        assertEquals(64, event?.y)
    }

    @Test fun rejectsMalformedInputEvents() {
        assertNull(CastProtocol.inputEvent(byteArrayOf(0x81.toByte(), 0, 0, 0, 42)))
        assertNull(
            CastProtocol.inputEvent(
                byteArrayOf(
                    CastProtocol.INPUT_TOUCH,
                    CastProtocol.VERSION.toByte(),
                    9,
                    0,
                    0,
                    0,
                    0,
                ),
            ),
        )
        assertNull(
            CastProtocol.inputEvent(
                byteArrayOf(
                    CastProtocol.INPUT_TOUCH,
                    (CastProtocol.VERSION - 1).toByte(),
                    CastProtocol.INPUT_PHASE_DOWN.toByte(),
                    0,
                    0,
                    0,
                    0,
                ),
            ),
        )
    }
}
