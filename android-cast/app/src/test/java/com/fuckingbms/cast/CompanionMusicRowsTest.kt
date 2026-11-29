package com.fuckingbms.cast

import java.nio.ByteBuffer
import java.nio.ByteOrder
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class CompanionMusicRowsTest {
    private val rows = CompanionMusicRows

    @Test fun controlsCarryOnlyTheTrackAndStatus() {
        val track = 0x89abcdef.toInt()
        val littleEndianId = byteArrayOf(0xef.toByte(), 0xcd.toByte(), 0xab.toByte(), 0x89.toByte())
        val unused = ByteArray(8)
        assertArrayEquals(byteArrayOf(0, 2) + littleEndianId + unused, rows.start(track, 2))
        assertArrayEquals(byteArrayOf(2, 0) + littleEndianId + unused, rows.commit(track))
        assertArrayEquals(byteArrayOf(3, 1) + littleEndianId + unused, rows.playback(track, 1))
        assertEquals(2, rows.playbackCode(CompanionMusic.Playback.PLAYING))
        assertEquals(1, rows.playbackCode(CompanionMusic.Playback.STOPPED))
        assertEquals(1, rows.playbackCode(CompanionMusic.Playback.PAUSED))
        assertEquals(0, rows.playbackCode(CompanionMusic.Playback.BUFFERING))
    }

    @Test fun rowsPreserveEncodedBytesAndTheirOffsetsAcrossPackets() {
        val input = ByteArray(1012) { it.toByte() }
        val packets = mutableListOf<ByteArray>()
        rows.writeEncodedRow(42, CompanionMusicRows.Field.LYRIC, 420, 68, input) { packets.add(it) }
        assertEquals(listOf(508, 508, 38), packets.map { it.size })
        var offset = 0
        for (packet in packets) {
            val bytes = ByteBuffer.wrap(packet).order(ByteOrder.LITTLE_ENDIAN)
            assertEquals(1, bytes.get().toInt())
            assertEquals(2, bytes.get().toInt())
            assertEquals(42, bytes.int)
            assertEquals(420, bytes.short.toInt())
            assertEquals(68, bytes.short.toInt())
            assertEquals(offset, bytes.int)
            val payload = ByteArray(bytes.remaining()).also { bytes.get(it) }
            assertArrayEquals(input.copyOfRange(offset, offset + payload.size), payload)
            offset += payload.size
        }
        assertEquals(input.size, offset)
    }

    @Test fun clearingOneRowSendsOneHeaderWithZeroGeometry() {
        val packets = mutableListOf<ByteArray>()
        rows.writeEncodedRow(7, CompanionMusicRows.Field.ARTIST, 0, 0, byteArrayOf()) { packets.add(it) }
        assertArrayEquals(byteArrayOf(1, 1, 7) + ByteArray(11), packets.single())
    }

    @Test fun bandHeightsRoundOutAndViewportRoundsDownToAnEvenWidth() {
        assertEquals(38, CompanionMusicRows.Field.TITLE.height(200))
        assertEquals(38, CompanionMusicRows.Field.ARTIST.height(200))
        assertEquals(68, CompanionMusicRows.Field.LYRIC.height(200))
        assertEquals(39, CompanionMusicRows.Field.TITLE.height(201))
        assertEquals(39, CompanionMusicRows.Field.ARTIST.height(201))
        assertEquals(69, CompanionMusicRows.Field.LYRIC.height(201))
        assertEquals(420, rows.viewportWidth(480))
        assertEquals(280, rows.viewportWidth(322))
    }

    @Test fun lyricsAndPlaybackDoNotReplaceTrackIdentity() {
        val track = CompanionMusic.State(title = "Track", artist = "Artist", packageName = "one", mediaId = "id")
        assertTrue(rows.sameTrack(track, track.copy(line = "new lyric", playback = CompanionMusic.Playback.PLAYING)))
        assertFalse(rows.sameTrack(track, track.copy(packageName = "two")))
        assertFalse(rows.sameTrack(track, track.copy(mediaId = "different")))
        val ids = List(256) { rows.nextTrack() }
        assertFalse(0 in ids)
        assertEquals(ids.size, ids.toSet().size)
    }
}
