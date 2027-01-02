package io.github.n3tk0.loraota.flash

import java.io.ByteArrayOutputStream
import java.io.IOException
import java.security.MessageDigest
import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertFailsWith
import kotlin.test.assertFalse
import kotlin.test.assertNull
import kotlin.test.assertTrue

class SerialDfuTest {
    /** The bootloader's side (SDK 11 hci_transport.c, dfu_transport_serial.c). */
    private class Bootloader(val loseFrame: Int = -1, val loseAck: Int = -1, val dieAfter: Int = Int.MAX_VALUE) : SerialLink {
        var expected = 1
        var start: ByteArray? = null
        var init: ByteArray? = null
        val image = ByteArrayOutputStream()
        var stopped = false
        var frames = 0
        private val out = ByteArrayOutputStream()

        override fun write(data: ByteArray) {
            if (++frames > dieAfter) return
            if (frames == loseFrame) return
            assertEquals(0xC0.toByte(), data.first())
            assertEquals(0xC0.toByte(), data.last())
            val b = ByteArrayOutputStream()
            var i = 1
            while (i < data.size - 1) {
                if (data[i] == 0xDB.toByte()) b.write(if (data[++i] == 0xDC.toByte()) 0xC0 else 0xDB) else b.write(data[i].toInt())
                i++
            }
            val p = b.toByteArray()
            assertEquals(0, (p[0] + p[1] + p[2] + p[3]) and 0xFF)
            assertEquals(Uf2.crc16(p.copyOf(p.size - 2)), (p[p.size - 2].toInt() and 0xFF) or ((p[p.size - 1].toInt() and 0xFF) shl 8))
            assertEquals(p.size - 6, ((p[1].toInt() and 0xF0) ushr 4) or ((p[2].toInt() and 0xFF) shl 4))
            if (p[0].toInt() and 7 == expected) {
                expected = (expected + 1) and 7
                val d = p.copyOfRange(8, p.size - 2)
                when (p[4].toInt()) {
                    3 -> start = d
                    1 -> init = d
                    4 -> { assertTrue(d.size % 4 == 0); image.write(d) }
                    5 -> stopped = true
                }
            }
            if (frames == loseAck) return
            val h = expected shl 3
            out.write(byteArrayOf(0xC0.toByte(), h.toByte(), 0, 0, (-h).toByte(), 0xC0.toByte()))
        }

        override fun read(timeoutMs: Int): ByteArray = out.toByteArray().also { out.reset() }
        override fun close() {}
    }

    private val bin = ByteArray(10_000) { (it * 7).toByte() }
    private val pkg = DfuPackage(ByteArray(14) { it.toByte() }, bin)
    private fun dfu(b: SerialLink) = SerialDfu(b, {}, sleep = {}, ackMs = 60)

    /** Frames 1 to 8 of adafruit-nrfutil 0.5.3.post16's own HciPacket for the same payloads. */
    @Test
    fun framesAreAsAdafruitNrfutilMakesThem() {
        val theirs = listOf("9ddd8e0c2de7cbff", "05995d726f9f9507", "c32b12dabe0b4f19", "5a6c66dd49cf17f0",
            "af215725a47e8df6", "95ab4cc32535e9a4", "dda15c9c45578fd2", "dada46fa0a759551")
        for (n in 1..8) {
            val f = SerialDfu.frame(n % 8, byteArrayOf(4, 0, 0, 0) + ByteArray(if (n < 8) 60 else 512) { (it * 37 + n).toByte() })
            val sha = MessageDigest.getInstance("SHA-256").digest(f).joinToString("") { "%02x".format(it) }
            assertEquals(theirs[n - 1], sha.take(16))
        }
    }

    @Test
    fun wholeFirmwareArrives() {
        val b = Bootloader()
        val d = dfu(b)
        assertEquals(1, d.probe())
        d.send(pkg)
        assertContentEquals(byteArrayOf(4, 0, 0, 0) + LegacyDfu.sizes(bin.size), b.start)
        assertContentEquals(pkg.dat + ByteArray(2), b.init)
        assertContentEquals(bin, b.image.toByteArray())
        assertTrue(b.stopped)
    }

    @Test
    fun aLostPacketOrAnswerIsSentAgainOnce() {
        for (b in listOf(Bootloader(loseFrame = 6), Bootloader(loseAck = 6), Bootloader(loseFrame = 1), Bootloader(loseAck = 2))) {
            dfu(b).send(pkg)
            assertContentEquals(bin, b.image.toByteArray())
            assertTrue(b.stopped)
        }
    }

    @Test
    fun aSilentBootloaderFails() {
        assertFailsWith<IOException> { dfu(Bootloader(dieAfter = 9)).send(pkg) }
    }

    @Test
    fun probeTellsTheBootloaderAndHowFarItIs() {
        val b = Bootloader()
        dfu(b).send(DfuPackage(pkg.dat, bin.copyOf(4)))   // four packets
        assertEquals(5, SerialDfu(b, {}).probe())
        assertNull(SerialDfu(object : SerialLink {   // a repeater's console echoes what it gets
            var last = ByteArray(0)
            override fun write(data: ByteArray) { last = data }
            override fun read(timeoutMs: Int) = last.also { last = ByteArray(0) }
            override fun close() {}
        }, {}).probe(50))
        // no line end and no start of a companion frame in it: an app does nothing with it
        assertFalse(SerialDfu.PROBE.any { it == '\r'.code.toByte() || it == '\n'.code.toByte() || it == '<'.code.toByte() })
    }

    @Test
    fun stopIsHeardBetweenPackets() {
        var n = 0
        val b = Bootloader()
        assertFailsWith<IllegalStateException> { SerialDfu(b, {}, check = { check(++n < 12) }, sleep = {}).send(pkg) }
        assertFalse(b.stopped)
    }

    @Test
    fun aBootloaderOrAnOddImageIsRefusedBeforeAnythingIsErased() {
        val b = Bootloader()
        assertFailsWith<IllegalArgumentException> { dfu(b).send(DfuPackage(pkg.dat, bin, LegacyDfu.TYPE_BOOTLOADER)) }
        assertFailsWith<IllegalArgumentException> { dfu(b).send(DfuPackage(pkg.dat, bin.copyOf(9_999))) }
        assertEquals(0, b.frames)
    }
}
