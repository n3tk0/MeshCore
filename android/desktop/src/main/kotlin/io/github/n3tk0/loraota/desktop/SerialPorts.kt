package io.github.n3tk0.loraota.desktop

import com.sun.jna.Native
import com.sun.jna.Pointer
import com.sun.jna.WString
import com.sun.jna.platform.win32.Advapi32Util
import com.sun.jna.platform.win32.WinReg
import com.sun.jna.ptr.IntByReference
import com.sun.jna.win32.StdCallLibrary
import io.github.n3tk0.loraota.flash.SerialLink
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.ByteOrder

/** A USB serial port of a board that may be an nRF52: [com] as Windows names it (COM5). */
data class UsbPort(val com: String, val vid: Int, val pid: Int) {
    val id: String get() = "%04X:%04X".format(vid, pid)

    /** How the build envs of the boards with this USB id start; empty when the id says nothing (the Adafruit default). */
    val envs: List<String> get() = UsbPorts.envsOf(vid, pid)

    val label: String get() = envs.joinToString(" / ") { UsbPorts.names[it] ?: it }

    /** Does the build env fit? null: the id says nothing. */
    fun fits(env: String): Boolean? = envs.takeIf { it.isNotEmpty() }?.any { env.lowercase().startsWith(it) }
}

object UsbPorts {
    private const val ADAFRUIT = 0x239A
    private const val SEEED = 0x2886
    private val vids = setOf(ADAFRUIT, SEEED)   // what the nRF52 boards' app and bootloader use

    /** The boards' names for the window. */
    internal val names = mapOf("xiao_nrf52" to "Xiao nRF52840", "ikoka_" to "Ikoka", "sensecap_solar" to "SenseCAP Solar",
        "t1000e_" to "T1000-E", "meshtracker_x1" to "MeshTracker X1", "wiotrackerl1" to "Wio Tracker L1",
        "promicro_" to "ProMicro", "faketec_" to "Faketec", "heltec_" to "Heltec nRF52", "thinknode_" to "ThinkNode")

    /** From the bootloaders' board.h (app: the same id or + 0x8000) and boards/ *.json. */
    fun envsOf(vid: Int, pid: Int): List<String> = when (vid to (pid and 0x7FFF)) {
        SEEED to 0x0044 -> listOf("xiao_nrf52", "ikoka_", "sensecap_solar")
        SEEED to 0x0045 -> listOf("xiao_nrf52", "ikoka_")
        SEEED to 0x0059 -> listOf("sensecap_solar")
        SEEED to 0x0057 -> listOf("t1000e_", "meshtracker_x1")
        SEEED to 0x1667, SEEED to 0x1668 -> listOf("wiotrackerl1")
        ADAFRUIT to 0x00B3 -> listOf("promicro_", "faketec_")
        ADAFRUIT to 0x0071 -> listOf("heltec_")
        ADAFRUIT to 0x00DA -> listOf("thinknode_")
        else -> emptyList()
    }

    /** (vid, pid) of a key like VID_2886&PID_8044&MI_00. */
    fun parseId(key: String): Pair<Int, Int>? =
        Regex("VID_([0-9A-F]{4})&PID_([0-9A-F]{4})", RegexOption.IGNORE_CASE).find(key)
            ?.let { it.groupValues[1].toInt(16) to it.groupValues[2].toInt(16) }

    /** The ports there are now: the registry's list of every USB device ever seen, less those not plugged in. */
    fun list(): List<UsbPort> {
        if (!AppDirs.isWindows) return emptyList()
        val root = WinReg.HKEY_LOCAL_MACHINE
        val live = runCatching {
            Advapi32Util.registryGetValues(root, "HARDWARE\\DEVICEMAP\\SERIALCOMM").values.map { it.toString() }.toSet()
        }.getOrDefault(emptySet())   // no such key: no serial port at all
        if (live.isEmpty()) return emptyList()
        val usb = "SYSTEM\\CurrentControlSet\\Enum\\USB"
        val out = ArrayList<UsbPort>()
        for (k in runCatching { Advapi32Util.registryGetKeys(root, usb) }.getOrDefault(emptyArray())) {
            val (vid, pid) = parseId(k) ?: continue
            if (vid !in vids) continue
            for (inst in runCatching { Advapi32Util.registryGetKeys(root, "$usb\\$k") }.getOrDefault(emptyArray())) {
                val com = runCatching {
                    Advapi32Util.registryGetStringValue(root, "$usb\\$k\\$inst\\Device Parameters", "PortName")
                }.getOrNull() ?: continue
                if (com in live) out.add(UsbPort(com, vid, pid))
            }
        }
        return out.distinctBy { it.com }.sortedBy { it.com.filter(Char::isDigit).toIntOrNull() ?: 0 }
    }
}

/** A COM port over the Windows API. DTR is on while it is open: the boards answer only then. */
class WinSerial private constructor(private val k: Api, private val h: Pointer, private val com: String) : SerialLink {
    private interface Api : StdCallLibrary {
        fun CreateFileW(name: WString, access: Int, share: Int, security: Pointer?, disposition: Int, flags: Int, template: Pointer?): Pointer?
        fun ReadFile(h: Pointer, buf: ByteArray, n: Int, read: IntByReference, overlapped: Pointer?): Boolean
        fun WriteFile(h: Pointer, buf: ByteArray, n: Int, written: IntByReference, overlapped: Pointer?): Boolean
        fun GetCommState(h: Pointer, dcb: ByteArray): Boolean
        fun SetCommState(h: Pointer, dcb: ByteArray): Boolean
        fun SetCommTimeouts(h: Pointer, timeouts: ByteArray): Boolean
        fun CloseHandle(h: Pointer): Boolean
    }

    /** [code]: the Windows error; 5 is a port another program holds. */
    class PortError(val com: String, val code: Int, what: String) : IOException("$com: $what (Windows $code)")

    private var open = true
    private var timeout = -1

    private fun fail(what: String): Nothing = throw PortError(com, Native.getLastError(), what)

    private fun dtr(on: Boolean) {
        val dcb = ByteArray(DCB_SIZE)
        if (k.GetCommState(h, dcb)) {
            k.SetCommState(h, dcb(ByteBuffer.wrap(dcb).order(ByteOrder.LITTLE_ENDIAN).getInt(4), on))
        }
    }

    private fun timeouts(ms: Int) {
        if (ms == timeout) return
        // a read gives what is there at once, else waits [ms] for the first byte; a write at most 5 s
        val t = ByteBuffer.allocate(20).order(ByteOrder.LITTLE_ENDIAN).putInt(-1).putInt(-1).putInt(ms).putInt(0).putInt(5_000)
        if (!k.SetCommTimeouts(h, t.array())) fail("timeouts")
        timeout = ms
    }

    override fun write(data: ByteArray) {
        val n = IntByReference()
        if (!k.WriteFile(h, data, data.size, n, null)) fail("write")
        if (n.value != data.size) throw IOException("$com: the board does not take data")
    }

    override fun read(timeoutMs: Int): ByteArray {
        timeouts(timeoutMs)
        val buf = ByteArray(1024)
        val n = IntByReference()
        if (!k.ReadFile(h, buf, buf.size, n, null)) fail("read")
        return buf.copyOf(n.value)
    }

    override fun close() {
        if (!open) return
        open = false
        runCatching { dtr(false) }   // at 1200 baud this is what sends the board to its bootloader
        k.CloseHandle(h)
    }

    companion object {
        private const val DCB_SIZE = 28
        private const val ACCESS_DENIED = 5
        private val api: Api by lazy { Native.load("kernel32", Api::class.java) }

        /** The DCB structure: 8 data bits, no parity, 1 stop bit, no flow control, RTS on. */
        internal fun dcb(baud: Int, dtr: Boolean): ByteArray = ByteBuffer.allocate(DCB_SIZE).order(ByteOrder.LITTLE_ENDIAN)
            .putInt(0, DCB_SIZE).putInt(4, baud)
            .putInt(8, 0x0001 or (if (dtr) 0x0010 else 0) or 0x1000)   // fBinary, DTR_CONTROL_ENABLE, RTS_CONTROL_ENABLE
            .put(18, 8).array()

        /** Opens [com]; a port that has just shown up may refuse for a moment, so it is tried for [waitMs]. */
        fun open(com: String, baud: Int, waitMs: Long = 0): WinSerial {
            val until = System.nanoTime() + waitMs * 1_000_000
            while (true) {
                try {
                    return openNow(com, baud)
                } catch (e: PortError) {
                    if (System.nanoTime() >= until) throw if (e.code == ACCESS_DENIED) IOException(tr(
                        "$com е зает от друга програма (сериен монитор, браузър?). Затвори я и опитай пак.",
                        "$com is in use by another program (a serial monitor, a browser?). Close it and try again."), e) else e
                    Thread.sleep(200)
                }
            }
        }

        private fun openNow(com: String, baud: Int): WinSerial {
            val k = api
            val h = k.CreateFileW(WString("\\\\.\\$com"), 0xC0000000.toInt(), 0, null, 3, 0, null)   // read + write, not shared, existing
            if (h == null || Pointer.nativeValue(h) == -1L) throw PortError(com, Native.getLastError(), "open")
            val s = WinSerial(k, h, com)
            try {
                if (!k.SetCommState(h, dcb(baud, true))) s.fail("settings")
                s.timeouts(50)
            } catch (e: IOException) {
                k.CloseHandle(h)
                throw e
            }
            return s
        }
    }
}
