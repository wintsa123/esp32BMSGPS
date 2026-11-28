package com.fuckingbms.cast

import java.io.IOException
import java.nio.ByteBuffer
import java.nio.ByteOrder

object CastProtocol {
    const val VERSION = 4
    const val MAX_FRAME_BYTES = 262_144
    const val MAX_INBOUND_FRAME_BYTES = 64
    const val DEFAULT_JPEG_QUALITY = 80
    const val FALLBACK_JPEG_QUALITY = 80
    const val TARGET_FPS = 20
    const val MAX_PIPELINE_FPS = 35
    const val MAX_PIPELINE_FRAMES = 4
    const val FRAME_HEADER_BYTES = 7
    const val JPEG_FRAME: Byte = 1
    const val INPUT_TOUCH: Byte = 2
    const val EXIT_CAST: Byte = 3
    const val HEARTBEAT: Byte = 4
    const val ACK: Byte = 0x81.toByte()
    const val INPUT_FRAME_BYTES = 7
    const val INPUT_PHASE_DOWN = 0
    const val INPUT_PHASE_MOVE = 1
    const val INPUT_PHASE_UP = 2
    const val EXIT_FRAME_BYTES = 2

    const val MAX_CLIENT_PACKET_BYTES = 14 + FRAME_HEADER_BYTES + MAX_FRAME_BYTES
    const val PREFERRED_JPEG_QUALITY = 90

    fun writeMaskedJpeg(destination: ByteArray, mask: Int, sequence: Int, rotation: Int, jpeg: ByteArray): Int {
        require(rotation in 0..3)
        require(jpeg.isNotEmpty() && jpeg.size <= MAX_FRAME_BYTES)
        val body = writeMaskedHeader(destination, mask, FRAME_HEADER_BYTES + jpeg.size)
        destination[body] = masked(JPEG_FRAME.toInt(), mask, 0)
        destination[body + 1] = masked(VERSION, mask, 1)
        for (index in 0..<4) {
            destination[body + 2 + index] = masked(sequence ushr (24 - index * 8), mask, 2 + index)
        }
        destination[body + 6] = masked(rotation, mask, 6)
        for (index in jpeg.indices) {
            destination[body + FRAME_HEADER_BYTES + index] =
                masked(jpeg[index].toInt(), mask, FRAME_HEADER_BYTES + index)
        }
        return body + FRAME_HEADER_BYTES + jpeg.size
    }

    fun writeMaskedHeartbeat(destination: ByteArray, mask: Int): Int {
        val body = writeMaskedHeader(destination, mask, 1)
        destination[body] = masked(HEARTBEAT.toInt(), mask, 0)
        return body + 1
    }

    private fun writeMaskedHeader(destination: ByteArray, mask: Int, payloadSize: Int): Int {
        val maskOffset = when {
            payloadSize < 126 -> 2
            payloadSize <= 0xffff -> 4
            else -> 10
        }
        val body = maskOffset + 4
        require(destination.size >= body + payloadSize)
        destination[0] = 0x82.toByte()
        destination[1] = (0x80 or when (maskOffset) {
            2 -> payloadSize
            4 -> 126
            else -> 127
        }).toByte()
        for (index in 2..<maskOffset) {
            destination[index] = (payloadSize.toLong() ushr ((maskOffset - 1 - index) * 8)).toByte()
        }
        for (index in 0..<4) {
            destination[maskOffset + index] = (mask ushr (24 - index * 8)).toByte()
        }
        return body
    }

    private fun masked(value: Int, mask: Int, offset: Int): Byte =
        (value xor (mask ushr (24 - (offset and 3) * 8))).toByte()

    fun ackSequence(packet: ByteArray): Int? = if (packet.size == 5 && packet[0] == ACK)
        ByteBuffer.wrap(packet, 1, 4).order(ByteOrder.BIG_ENDIAN).int else null

    /** Decodes a device -> phone touch event; null for anything else on the wire. */
    fun inputEvent(packet: ByteArray): TouchEvent? {
        if (packet.size != INPUT_FRAME_BYTES || packet[0] != INPUT_TOUCH ||
            packet[1] != VERSION.toByte()
        ) return null
        val phase = packet[2].toInt()
        if (phase !in INPUT_PHASE_DOWN..INPUT_PHASE_UP) return null
        return TouchEvent(
            phase = phase,
            x = ((packet[3].toInt() and 0xff) shl 8) or (packet[4].toInt() and 0xff),
            y = ((packet[5].toInt() and 0xff) shl 8) or (packet[6].toInt() and 0xff),
        )
    }
    /** True when the device asked the phone to stop casting (user long-pressed the panel). */
    fun exitRequest(packet: ByteArray): Boolean = packet.size == EXIT_FRAME_BYTES &&
        packet[0] == EXIT_CAST && packet[1] == VERSION.toByte()
}

/** Panel-space touch sample reported by the device. */
data class TouchEvent(val phase: Int, val x: Int, val y: Int)

/** What a device -> phone WebSocket frame turned out to be. */
internal sealed interface CastInbound {
    /** Frame acknowledgement for the given JPEG sequence. */
    data class Ack(val sequence: Int) : CastInbound

    data class Touch(val event: TouchEvent) : CastInbound

    /** The device ended the cast session; the phone must stop streaming and not retry. */
    object DeviceExit : CastInbound

    /** No data was received before the socket timeout. No partial frame was consumed. */
    object ReadIdle : CastInbound
}

/** Sender and ACK reader synchronize access on the same monitor as the latest captured frame. */
internal class CastAckWindow<T : Any>(private val capacity: Int) {
    data class Receipt<T>(val value: T, val acknowledgedAtNanos: Long)

    private data class Pending<T>(
        val sequence: Int,
        val sentAtNanos: Long,
        val value: T,
        var written: Boolean = false,
        var acknowledgedAtNanos: Long? = null,
    )

    init { require(capacity in 1..CastProtocol.MAX_PIPELINE_FRAMES) }

    private val pending = ArrayDeque<Pending<T>>(capacity)
    val hasRoom: Boolean get() = pending.size < capacity
    val oldestSentAtNanos: Long? get() = pending.firstOrNull()?.sentAtNanos

    fun reserve(sequence: Int, sentAtNanos: Long, value: T) {
        check(hasRoom)
        check(pending.lastOrNull()?.written != false)
        pending.addLast(Pending(sequence, sentAtNanos, value))
    }

    fun completeWrite(): Receipt<T>? {
        val entry = pending.last()
        check(!entry.written)
        entry.written = true
        return retire(entry)
    }

    fun acknowledge(sequence: Int, acknowledgedAtNanos: Long, onPresented: (T) -> Unit = {}): Receipt<T>? {
        val head = pending.firstOrNull()
        if (head == null || sequence != head.sequence || head.acknowledgedAtNanos != null) {
            throw IOException("投屏确认顺序错误：收到 $sequence，预期 ${head?.sequence ?: "无待确认画面"}")
        }
        head.acknowledgedAtNanos = acknowledgedAtNanos
        onPresented(head.value)
        return retire(head)
    }

    private fun retire(entry: Pending<T>): Receipt<T>? {
        if (!entry.written) return null
        val acknowledgedAtNanos = entry.acknowledgedAtNanos ?: return null
        check(pending.removeFirst() === entry)
        return Receipt(entry.value, acknowledgedAtNanos)
    }
}
