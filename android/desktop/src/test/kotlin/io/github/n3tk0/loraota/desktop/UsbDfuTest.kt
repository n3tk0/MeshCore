package io.github.n3tk0.loraota.desktop

import io.github.n3tk0.loraota.flash.SerialLink
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFailsWith
import kotlin.test.assertNull
import kotlin.test.assertTrue

class UsbDfuTest {
    private val xiao = UsbPort("COM5", 0x2886, 0x8044)
    private val boot = UsbPort("COM6", 0x2886, 0x0044)

    @Test
    fun boardsByUsbId() {
        assertEquals(0x2886 to 0x8044, UsbPorts.parseId("VID_2886&PID_8044&MI_00"))
        assertNull(UsbPorts.parseId("ROOT_HUB30"))
        assertEquals(true, xiao.fits("Xiao_nrf52_repeater"))
        assertEquals(false, xiao.fits("RAK_4631_repeater"))
        assertEquals(true, UsbPort("COM3", 0x239A, 0x00B3).fits("Faketec_v5_companion_radio_ble"))
        assertNull(UsbPort("COM3", 0x239A, 0x8029).fits("RAK_4631_repeater"))   // many boards have this id
    }

    private fun wait(vararg steps: List<UsbPort>): UsbPort? {
        var i = 0
        var t = 0L
        return waitForPort(xiao, setOf(xiao), { steps[minOf(i++, steps.size - 1)] }, 1_000, { t }, { t += 100 })
    }

    @Test
    fun theBootloaderIsFoundUnderAnyPort() {
        assertEquals(boot, wait(listOf(xiao), emptyList(), listOf(boot)))
        assertEquals(xiao, wait(listOf(xiao), emptyList(), listOf(xiao)))   // the same number and id again (Faketec)
        assertEquals(boot, wait(listOf(xiao), listOf(boot)))
        assertNull(wait(listOf(xiao)))      // it never restarted
        assertNull(wait(listOf(xiao), emptyList()))
    }

    private class Console(val replies: Map<String, String>) : SerialLink {
        private var out = ""
        override fun write(data: ByteArray) {
            val cmd = String(data).trimEnd('\r')
            out += cmd + "\n"
            replies[cmd]?.let { out += "  -> $it\r\n" }
        }
        override fun read(timeoutMs: Int) = out.take(7).toByteArray().also { out = out.drop(7) }   // in pieces
        override fun close() {}
    }

    @Test
    fun theRepeaterSaysWhatItIs() {
        val id = UsbConsole.ident(Console(mapOf("board" to "Seeed Xiao-nrf52", "ver" to "v1.19.0-r12 (Build: 1 Jan)",
            "bootloader" to "ours ver=x board=y sd=S140/7.3.0 feat=staged")))!!
        assertEquals("Seeed Xiao-nrf52", id.board)
        assertEquals("v1.19.0-r12 (Build: 1 Jan)", id.version)
        assertEquals("S140 7.3.0", id.bootloader?.softDevice)
        assertNull(UsbConsole.ask(Console(emptyMap()), "board", 50))
    }

    @Test
    fun portSettingsAreWindowsOwnStructure() {
        val b = ByteBuffer.wrap(WinSerial.dcb(1200, true)).order(ByteOrder.LITTLE_ENDIAN)
        assertEquals(28, b.getInt(0))
        assertEquals(1200, b.getInt(4))
        assertEquals(0x1011, b.getInt(8))
        assertEquals(8, b.get(18).toInt())
    }

    /** On the Windows build machine only: the calls themselves work. */
    @Test
    fun windowsAnswers() {
        if (!AppDirs.isWindows) return
        UsbPorts.list()
        val e = assertFailsWith<IOException> { WinSerial.open("COM250", 115_200) }
        assertTrue(e is WinSerial.PortError && e.code == 2, e.toString())   // ERROR_FILE_NOT_FOUND
    }
}
