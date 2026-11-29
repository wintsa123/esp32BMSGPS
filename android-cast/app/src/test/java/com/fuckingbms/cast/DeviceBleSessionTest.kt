package com.fuckingbms.cast

import org.junit.Assert.assertArrayEquals
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Test

class DeviceBleSessionTest {
    @Test fun reportsOnlyTerminalErrorsToTheDashboard() {
        val failure = JSONObject(DeviceBleStatus(DeviceBleState.ERROR, "蓝牙权限未授予").toBridgeJson())
        assertEquals("ERROR", failure.getString("state"))
        assertEquals("蓝牙权限未授予", failure.getString("error"))

        val connecting = JSONObject(DeviceBleStatus(DeviceBleState.CONNECTING, "正在连接").toBridgeJson())
        assertEquals("CONNECTING", connecting.getString("state"))
        assertFalse(connecting.has("error"))

        val connected = JSONObject(DeviceBleStatus(DeviceBleState.CONNECTED).toBridgeJson())
        assertEquals("CONNECTED", connected.getString("state"))
        assertFalse(connected.has("error"))
    }

    @Test fun fragmentsRequestsAndReassemblesResponses() {
        val payload = ByteArray(50) { it.toByte() }
        val fragments = bleRequestFragments(payload, 23)

        assertEquals(3, fragments.size)
        assertEquals(1, fragments.first()[0].toInt())
        assertEquals(2, fragments.last()[0].toInt())

        val assembler = BleResponseAssembler()
        assertNull(assembler.accept(byteArrayOf(1) + "hello ".toByteArray()))
        assertArrayEquals("hello world".toByteArray(), assembler.accept(byteArrayOf(2) + "world".toByteArray()))
    }

    @Test fun musicFramesKeepBinaryPayloadAndMarkEveryFragment() {
        val payload = ByteArray(DeviceBleSession.MAX_REQUEST_BYTES) { it.toByte() }
        val fragments = bleRequestFragments(payload, 128, music = true)

        assertEquals(listOf(5, 4, 4, 4, 6), fragments.map { it[0].toInt() })
        assertArrayEquals(payload, fragments.flatMap { it.drop(1) }.toByteArray())
        assertEquals(7, bleRequestFragments(byteArrayOf(0), 23, music = true).single()[0].toInt())
    }

    @Test fun acceptsFullSettingsManifestAndRejectsOversize() {
        val payload = ByteArray(6144) { 65 }
        val assembler = BleResponseAssembler()
        assertNull(assembler.accept(byteArrayOf(1) + payload.copyOfRange(0, 3072)))
        assertArrayEquals(payload, assembler.accept(byteArrayOf(2) + payload.copyOfRange(3072, 6144)))
        org.junit.Assert.assertThrows(IllegalArgumentException::class.java) {
            assembler.accept(byteArrayOf(3) + ByteArray(8193))
        }
    }
}
