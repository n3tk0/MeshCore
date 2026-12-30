package io.github.n3tk0.loraota.gps

import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertFailsWith
import kotlin.test.assertNull

class PhoneLocationFrameTest {
    @Test
    fun encodesLittleEndianLayout() {
        val b = PhoneLocationFrame.encode(43.140485, 24.932399, 548.4, 12.6f, 3)
        assertEquals(PhoneLocationFrame.WRITE_LEN, b.size)
        assertEquals(1, b[0].toInt())
        // 43140485 = 0x0292_4585, 24932399 = 0x017C_702F
        assertContentEquals(byteArrayOf(0x85.toByte(), 0x45, 0x92.toByte(), 0x02), b.copyOfRange(1, 5))
        assertContentEquals(byteArrayOf(0x2F, 0x70, 0x7C, 0x01), b.copyOfRange(5, 9))
        assertContentEquals(byteArrayOf(0x24, 0x02), b.copyOfRange(9, 11))   // 548 m
        assertContentEquals(byteArrayOf(13, 0), b.copyOfRange(11, 13))        // accuracy rounded
        assertContentEquals(byteArrayOf(3, 0), b.copyOfRange(13, 15))
    }

    @Test
    fun negativeAndClamped() {
        val b = PhoneLocationFrame.encode(-33.5, -70.25, -50000.0, 99999f, 100000)
        assertContentEquals(byteArrayOf(0x00, 0x80.toByte()), b.copyOfRange(9, 11))   // alt clamped to -32768
        assertContentEquals(byteArrayOf(0xFF.toByte(), 0xFF.toByte()), b.copyOfRange(11, 13))
        assertContentEquals(byteArrayOf(0xFF.toByte(), 0xFF.toByte()), b.copyOfRange(13, 15))
    }

    @Test
    fun rejectsOutOfRange() {
        assertFailsWith<IllegalArgumentException> { PhoneLocationFrame.encode(91.0, 0.0, null, null, 0) }
    }

    @Test
    fun decodesStatus() {
        val s = PhoneLocationFrame.decodeStatus(byteArrayOf(1, 1, 0x2C, 0x01, 7, 0, 0, 0))!!
        assertEquals(7, s.writes)
        assertEquals(PhoneLocationFrame.STATE_USED, s.state)
        assertEquals(300, s.ageS)
        assertNull(PhoneLocationFrame.decodeStatus(byteArrayOf(1, 0, 0xFF.toByte(), 0xFF.toByte(), 0, 0, 0, 0))!!.ageS)
        assertNull(PhoneLocationFrame.decodeStatus(byteArrayOf(2, 1, 0, 0, 0, 0, 0, 0)))
        // our own 15-byte write read back before the companion put its state over it
        assertNull(PhoneLocationFrame.decodeStatus(PhoneLocationFrame.encode(42.7, 23.3, 550.0, 5f, 3)))
        assertNull(PhoneLocationFrame.decodeStatus(null))
    }
}
