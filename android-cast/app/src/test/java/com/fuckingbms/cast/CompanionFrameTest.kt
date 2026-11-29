package com.fuckingbms.cast

import org.json.JSONObject
import org.junit.Assert.*
import org.junit.Test

class CompanionFrameTest {
    @Test fun negotiatesHttpChunksWithLegacyDefaultAndBounds() {
        assertEquals(128, CompanionFrame.httpChunkBytes(JSONObject().put("chunk_bytes", 128)))
        assertEquals(128, CompanionFrame.httpChunkBytes(JSONObject().put("http_chunk_bytes", "invalid")))
        assertEquals(128, CompanionFrame.httpChunkBytes(JSONObject().put("http_chunk_bytes", 64)))
        assertEquals(1024, CompanionFrame.httpChunkBytes(JSONObject().put("http_chunk_bytes", 4096)))
        assertEquals(768, CompanionFrame.httpChunkBytes(JSONObject().put("http_chunk_bytes", 768)))
    }

    @Test fun navigationOffsetsUseUnencodedBytesAtBleAndHttpChunkSizes() {
        val encoded = ByteArray(4788) { it.toByte() }
        for ((limit, expectedChunks) in listOf(128 to 38, 1024 to 5)) {
            val requests = mutableListOf<JSONObject>()
            val transport = DeviceTransport { method, path, body ->
                assertEquals("POST", method)
                assertEquals("/api/companion", path)
                requests += checkNotNull(body)
                ""
            }
            assertEquals(encoded.size, CompanionFrame.sendEncoded(transport, 1, 480, 320, encoded, { false }, chunkBytes = limit))
            val begin = requests.first()
            val commit = requests.last()
            assertEquals("begin", begin.getString("op"))
            assertEquals(480, begin.getInt("width"))
            assertEquals(320, begin.getInt("height"))
            assertEquals("commit", commit.getString("op"))
            assertEquals(setOf("op", "slot", "frame"), commit.keys().asSequence().toSet())
            val chunks = requests.subList(1, requests.lastIndex)
            assertEquals(expectedChunks, chunks.size)
            assertTrue(requests.all { it.getInt("slot") == 1 && it.getInt("frame") == begin.getInt("frame") })
            val decoded = chunks.flatMapIndexed { index, body ->
                assertEquals("chunk", body.getString("op"))
                assertEquals(index * limit, body.getInt("offset"))
                val data = body.getString("data")
                assertEquals(minOf(limit, encoded.size - index * limit) * 2, data.length)
                data.chunked(2).map { it.toInt(16).toByte() }
            }.toByteArray()
            assertArrayEquals(encoded, decoded)
        }
    }

    @Test fun aPageChangeCancelsNavigationAndTheNextRouteUsesANewFrame() {
        var page = 1
        val requests = mutableListOf<JSONObject>()
        val transport = DeviceTransport { _, _, body -> requests.add(checkNotNull(body)); "" }
        val encoded = ByteArray(400)
        assertThrows(CompanionFrame.Cancelled::class.java) {
            CompanionFrame.sendEncoded(transport, 1, 480, 320, encoded, { page != 1 }, { page = 0 })
        }
        assertEquals(listOf("begin", "chunk"), requests.map { it.getString("op") })
        val interrupted = requests.first().getInt("frame")
        page = 1
        CompanionFrame.sendEncoded(transport, 1, 480, 320, encoded, { page != 1 })
        assertEquals("commit", requests.last().getString("op"))
        assertNotEquals(interrupted, requests.last().getInt("frame"))
    }

    @Test fun musicCannotUseTheNavigationSender() {
        val transport = DeviceTransport { _, _, _ -> error("No request should be sent") }
        for (slot in listOf(0, 2)) {
            assertThrows(IllegalArgumentException::class.java) {
                CompanionFrame.sendEncoded(transport, slot, 480, 320, byteArrayOf(0), { false })
            }
        }
    }

    @Test fun cancellationIsCheckedBeforeCommitEvenAfterTheLastChunk() {
        var cancelled = false
        val requests = mutableListOf<String>()
        val transport = DeviceTransport { _, _, body ->
            val operation = checkNotNull(body).getString("op")
            requests += operation
            if (operation == "chunk") cancelled = true
            ""
        }
        assertThrows(CompanionFrame.Cancelled::class.java) {
            CompanionFrame.sendEncoded(transport, 1, 480, 320, ByteArray(64), { cancelled })
        }
        assertEquals(listOf("begin", "chunk"), requests)
    }
}
