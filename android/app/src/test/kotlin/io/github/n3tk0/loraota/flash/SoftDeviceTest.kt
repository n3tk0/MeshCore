package io.github.n3tk0.loraota.flash

import java.io.ByteArrayOutputStream
import java.io.File
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertNotNull
import kotlin.test.assertNull

class SoftDeviceTest {
    private fun dat(vararg ids: Int): ByteArray {
        val b = ArrayList<Byte>()
        fun u16(v: Int) { b.add((v and 0xFF).toByte()); b.add((v shr 8 and 0xFF).toByte()) }
        u16(0x52); u16(0xFFFF); u16(0xFFFF); u16(0xFFFF); u16(ids.size); ids.forEach { u16(it) }; u16(0x1234)
        return b.toByteArray()
    }

    private fun zip(dat: ByteArray): ByteArray {
        val out = ByteArrayOutputStream()
        ZipOutputStream(out).use { z ->
            z.putNextEntry(ZipEntry("firmware.bin")); z.write(ByteArray(16)); z.closeEntry()
            z.putNextEntry(ZipEntry("firmware.dat")); z.write(dat); z.closeEntry()
        }
        return out.toByteArray()
    }

    @Test
    fun readsTheInitPacket() {
        // the WisMesh Tag case: a Seeed (S140 7.3.0) image
        assertEquals(listOf(0x0123), SoftDevice.required(zip(dat(0x0123))))
        assertNull(SoftDevice.required(zip(dat(0xFFFE))))   // any SoftDevice: nothing to check
        assertNull(SoftDevice.required(ByteArray(10)))
    }

    @Test
    fun stopsAnImageForTheOtherSoftDevice() {
        val seeed = zip(dat(0x0123))
        val rak = zip(dat(0x00B6))
        assertNotNull(SoftDevice.mismatch(seeed, null, null, null, listOf("RAK WisMesh Tag")))
        assertNotNull(SoftDevice.mismatch(seeed, null, null, "S140 6.1.1", listOf("Freesofia")))
        assertNull(SoftDevice.mismatch(rak, null, null, null, listOf("RAK WisMesh Tag")))
        assertNull(SoftDevice.mismatch(seeed, null, null, null, listOf("XIAO_NRF52_OTA")))
        // the bootloader's own answer wins over the name
        assertNull(SoftDevice.mismatch(seeed, null, null, "S140 7.3.0", listOf("RAK WisMesh Tag")))
        // nothing known about the device: no stop
        assertNull(SoftDevice.mismatch(seeed, null, null, null, listOf("AdaDFU", "")))
        // a .uf2 made into a .zip (any SoftDevice in its packet): its own start address tells
        val any = zip(dat(0xFFFE))
        assertNotNull(SoftDevice.mismatch(any, 0x27000, null, null, listOf("RAK4631_OTA")))
        assertNull(SoftDevice.mismatch(any, 0x26000, null, null, listOf("RAK4631_OTA")))
        // ... and a release's env when its packet takes any
        assertNotNull(SoftDevice.mismatch(any, null, "WioTrackerL1_companion_radio_ble", null, listOf("RAK WisMesh Tag")))
    }

    @Test
    fun boardWordsAgreeWithTheRepository() {
        // every build env whose name the table knows must have the SoftDevice of its board (boards/*.json sd_fwid)
        val fwid = File("../../boards").listFiles { f -> f.name.endsWith(".json") }!!.associate { f ->
            f.name.removeSuffix(".json") to Regex("\"sd_fwid\":\\s*\"(0x[0-9A-Fa-f]+)\"").find(f.readText())?.groupValues?.get(1)?.lowercase()
        }
        val starts = mapOf("0x00b6" to SoftDevice.V6_START, "0x0123" to SoftDevice.V7_START)
        var checked = 0
        for (ini in File("../../variants").walk().filter { it.name == "platformio.ini" }) {
            val text = ini.readText()
            val boards = Regex("(?m)^board\\s*=\\s*(\\S+)").findAll(text).map { it.groupValues[1] }.toSet()
            if (boards.size != 1) continue
            val want = starts[fwid[boards.first()] ?: continue] ?: continue
            for (env in Regex("(?m)^\\[env:([^]]+)]").findAll(text).map { it.groupValues[1] }) {
                val got = SoftDevice.startOfName(env) ?: continue
                assertEquals(want, got, "$env (${boards.first()})")
                checked++
            }
        }
        assert(checked > 50) { "only $checked envs checked" }
        assertEquals(SoftDevice.V6_START, SoftDevice.startOfName("RAK WisMesh Tag"))
        assertEquals(SoftDevice.V7_START, SoftDevice.startOfName("Seeed Wio Tracker L1"))
        // OTAFIX bootloader short names
        assertEquals(SoftDevice.V7_START, SoftDevice.startOfName("WTL1_DFU"))
        assertEquals(SoftDevice.V7_START, SoftDevice.startOfName("T1KE_DFU"))
        assertEquals(SoftDevice.V7_START, SoftDevice.startOfName("MTX1_DFU"))
        assertEquals(SoftDevice.V6_START, SoftDevice.startOfName("RTAG_DFU"))
        assertEquals(SoftDevice.V6_START, SoftDevice.startOfName("4631_DFU"))
        assertNull(SoftDevice.startOfName("AdaDFU"))
    }

    @Test
    fun bootloaderVersions() {
        assertEquals(SoftDevice.V7_START, SoftDevice.startOfVersion("S140 7.3.0"))
        assertEquals(SoftDevice.V6_START, SoftDevice.startOfVersion("S140/6.1.1"))
        assertNull(SoftDevice.startOfVersion("S132 6.1.1"))
    }
}
