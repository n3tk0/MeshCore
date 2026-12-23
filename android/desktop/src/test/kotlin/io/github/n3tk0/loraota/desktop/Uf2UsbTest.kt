package io.github.n3tk0.loraota.desktop

import java.io.File
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFailsWith
import kotlin.test.assertFalse
import kotlin.test.assertNull
import kotlin.test.assertTrue

class Uf2UsbTest {
    private fun block(family: Int = 0xADA52840.toInt(), flags: Int = 0x2000, total: Int = 1): ByteArray {
        val b = ByteBuffer.allocate(512).order(ByteOrder.LITTLE_ENDIAN)
        b.putInt(0, 0x0A324655).putInt(4, 0x9E5D5157.toInt()).putInt(8, flags).putInt(24, total).putInt(28, family)
        b.putInt(508, 0x0AB16F30)
        return b.array()
    }

    @Test
    fun infoFile() {
        val text = "UF2 Bootloader 0.9.2\r\nModel: Seeed XIAO nRF52840\r\nBoard-ID: nRF52840-SeeedXiaoSense-v1\r\n"
        assertEquals("Seeed XIAO nRF52840" to "nRF52840-SeeedXiaoSense-v1", Uf2Usb.parseInfo(text))
        assertEquals("" to "", Uf2Usb.parseInfo("nothing"))
    }

    @Test
    fun familyOfEveryBlock() {
        assertNull(Uf2Usb.check(block()))
        assertNull(Uf2Usb.check(block(total = 2) + block(total = 2)))
        assertEquals(Uf2Problem.WRONG_FAMILY, Uf2Usb.check(block(total = 2) + block(family = 0x1c5f21b0, total = 2)))
        assertEquals(Uf2Problem.WRONG_FAMILY, Uf2Usb.check(block(flags = 0)))
        assertEquals(Uf2Problem.BOOTLOADER, Uf2Usb.check(block(family = 0xD663823C.toInt())))
        assertEquals(Uf2Problem.TRUNCATED, Uf2Usb.check(block(total = 2)))
        assertEquals(Uf2Problem.NOT_UF2, Uf2Usb.check(ByteArray(512)))
        assertEquals(Uf2Problem.NOT_UF2, Uf2Usb.check(ByteArray(100)))
    }

    @Test
    fun obviousBoardMismatch() {
        val rak = Uf2Drive(File("."), "WisBlock RAK4631 Board", "WisBlock-RAK4631-Board")
        assertFalse(Uf2Usb.boardMismatch(rak, "RAK_4631_repeater-v1.9.uf2"))
        assertTrue(Uf2Usb.boardMismatch(rak, "Heltec_t114_repeater.uf2"))
        assertFalse(Uf2Usb.boardMismatch(rak, "firmware.uf2"))
        val echo = Uf2Drive(File("."), "LilyGo T-Echo", "nRF52840-TEcho-v1")
        assertFalse(Uf2Usb.boardMismatch(echo, "LilyGo_T-Echo_repeater.uf2"))
    }

    /** A drive that goes away: the write or the flush after [failAt] bytes fails. */
    private class Vanishing(private val failAt: Int) : Uf2Sink {
        var written = 0
        override fun write(data: ByteArray, offset: Int, length: Int) {
            if (written + length > failAt) throw IOException("gone")
            written += length
        }
        override fun sync() { if (written >= failAt) throw IOException("gone") }
        override fun close() {}
    }

    private fun copy(sink: Uf2Sink, present: Boolean) =
        Uf2Usb.copy(ByteArray(10_000), { sink }, { present }, {}, {}, rebootWaitMs = 0)

    @Test
    fun driveGoneAfterTheLastByteIsSuccess() {
        assertEquals(Uf2Copy.REBOOTED, copy(Vanishing(10_000), present = false))
        assertEquals(Uf2Copy.REBOOTED, copy(Vanishing(Int.MAX_VALUE), present = false))
        assertEquals(Uf2Copy.STILL_THERE, copy(Vanishing(Int.MAX_VALUE), present = true))
        assertFailsWith<IOException> { copy(Vanishing(5_000), present = false) }
        assertFailsWith<IOException> { copy(Vanishing(10_000), present = true) }
    }
}
