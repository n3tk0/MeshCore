package io.github.n3tk0.loraota.ble

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class RepeaterBleFramesTest {
    @Test
    fun shortFrameIsOnePiece() {
        val p = RepeaterBleFrames.split(RepeaterBleFrames.CLI, "get name".toByteArray(), 244)
        assertEquals(1, p.size)
        assertEquals(RepeaterBleFrames.CLI, p[0][0].toInt())
        assertArrayEquals("get name".toByteArray(), p[0].copyOfRange(1, p[0].size))
    }

    @Test
    fun longFrameIsCutWithMoreBits() {
        val payload = ByteArray(50) { it.toByte() }
        val p = RepeaterBleFrames.split(RepeaterBleFrames.OTA, payload, 20)   // 19 bytes after the type byte
        assertEquals(3, p.size)
        assertEquals(RepeaterBleFrames.OTA or RepeaterBleFrames.MORE, p[0][0].toInt() and 0xff)
        assertEquals(RepeaterBleFrames.OTA or RepeaterBleFrames.MORE, p[1][0].toInt() and 0xff)
        assertEquals(RepeaterBleFrames.OTA, p[2][0].toInt())
        // the firmware keeps the first piece whole and drops the type byte of the others
        val joined = p[0] + p.drop(1).flatMap { it.copyOfRange(1, it.size).toList() }
        assertArrayEquals(payload, joined.copyOfRange(1, joined.size))
    }

    @Test
    fun otaDataFitsOnePiece() {
        // [type][0x40][op][seq u16][224 bytes] in a 244-byte write (MTU 247)
        val data = io.github.n3tk0.loraota.ota.OtaProtocol.data(7, ByteArray(RepeaterBleLink.OTA_CHUNK))
        assertEquals(1, RepeaterBleFrames.split(RepeaterBleFrames.OTA, data, 244).size)
    }

    @Test
    fun joinerPutsRepliesTogether() {
        val j = RepeaterBleFrames.Joiner()
        // as the firmware cuts them: [type|more][status][data...], then [type|more][data...]
        assertNull(j.add(byteArrayOf((2 or 0x80).toByte(), 0, 'a'.code.toByte())))
        assertNull(j.add(byteArrayOf((2 or 0x80).toByte(), 'b'.code.toByte())))
        val whole = j.add(byteArrayOf(2, 'c'.code.toByte()))!!
        assertArrayEquals(byteArrayOf(2, 0, 'a'.code.toByte(), 'b'.code.toByte(), 'c'.code.toByte()), whole)
        // and the next one starts fresh
        assertArrayEquals(byteArrayOf(1, 1), j.add(byteArrayOf(1, 1)))
    }

    @Test
    fun parsesStartBleReply() {
        val o = RepeaterBleFrames.parseOpened("OK - mac: C1:22:33:44:55:66 code: 0123456789ABCDEF ble: 10 min")!!
        assertEquals("C1:22:33:44:55:66", o.address)
        assertEquals("0123456789ABCDEF", o.code)
        // upstream's `start ota` has no code: not a link
        assertNull(RepeaterBleFrames.parseOpened("OK - mac: C1:22:33:44:55:66"))
        assertNull(RepeaterBleFrames.parseOpened("Unknown command"))
    }
}
