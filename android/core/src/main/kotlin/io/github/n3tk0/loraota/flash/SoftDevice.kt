package io.github.n3tk0.loraota.flash

import java.io.ByteArrayInputStream
import java.util.zip.ZipInputStream

/**
 * Does a DFU image fit the SoftDevice the device has? The Adafruit bootloader erases the application on
 * 'Start' and only then checks the init packet's SoftDevice list ('Init'): an image for the other SoftDevice
 * (S140 v7 on a v6 board) fails after the device has lost its firmware. So the app checks first.
 *
 * Compared by where the application starts, i.e. where the SoftDevice ends: S140 v6 0x26000, v7 0x27000.
 */
object SoftDevice {
    const val ANY = 0xFFFE
    const val V6_START = 0x26000
    const val V7_START = 0x27000

    // SoftDevice firmware ids (sd_fwid) used by the boards in this repository
    private val idStart = mapOf(0x00B6 to V6_START, 0x0123 to V7_START)

    // board words (from device names, DFU names and build envs) whose bootloader ships with a known
    // SoftDevice; checked by BoardCheck-like matching on the name without separators. v7 first:
    // the Seeed boards (boards/*.json sd_fwid 0x0123), then v6 ones (0x00B6).
    private val v7Words = listOf("xiao", "wiotracker", "sensecap", "t1000", "ikoka", "wm1110", "minewsemi", "me25ls01", "meshtrackerx1")
    private val v6Words = listOf("rak", "wismesh", "heltec", "t114", "techo", "thinknode", "promicro", "faketec", "nicenano",
        "nanog2", "muzi", "keepteen", "meshtiny", "impulse")

    fun label(start: Int?) = when (start) {
        V6_START -> "S140 v6"
        V7_START -> "S140 v7"
        else -> "?"
    }

    /** The SoftDevice ids in the image's init packet, or null when it takes any or cannot be read. */
    fun required(zip: ByteArray): List<Int>? {
        val dat = try {
            var found: ByteArray? = null
            ZipInputStream(ByteArrayInputStream(zip)).use { z ->
                while (true) {
                    val e = z.nextEntry ?: break
                    if (e.name.endsWith(".dat", ignoreCase = true)) { found = z.readBytes(); break }
                }
            }
            found
        } catch (_: Exception) {
            null
        } ?: return null
        return requiredFromDat(dat)
    }

    /** Legacy init packet: type(2) revision(2) version(4) count(2) ids(2 x count) crc(2), little endian. */
    fun requiredFromDat(dat: ByteArray): List<Int>? {
        fun u16(i: Int) = (dat[i].toInt() and 0xFF) or ((dat[i + 1].toInt() and 0xFF) shl 8)
        if (dat.size < 12) return null
        val n = u16(8)
        if (n == 0 || dat.size < 12 + 2 * n) return null   // ids and the CRC after them
        val ids = (0 until n).map { u16(10 + 2 * it) }
        return if (ANY in ids) null else ids
    }

    /** Where the image's application starts: from its init packet, else the .uf2's own address, else its build env. */
    fun imageStarts(zip: ByteArray, uf2Start: Int?, env: String?): Set<Int>? {
        required(zip)?.let { ids ->
            val s = ids.mapNotNull { idStart[it] }.toSet()
            return s.ifEmpty { null }
        }
        if (uf2Start != null) return if (uf2Start == V6_START || uf2Start == V7_START) setOf(uf2Start) else null
        return env?.let { startOfName(it) }?.let { setOf(it) }
    }

    /** From a bootloader's "sd=S140/7.3.0" (BootloaderInfo.softDevice "S140 7.3.0"). */
    fun startOfVersion(sd: String?): Int? {
        val m = Regex("""S140[ /](\d+)\.""").find(sd ?: return null) ?: return null
        return when (m.groupValues[1]) {
            "6" -> V6_START
            "7" -> V7_START
            else -> null
        }
    }

    /** From a board's name (device, DFU name or build env), when its bootloader's SoftDevice is known. */
    fun startOfName(name: String): Int? {
        // an OTAFIX bootloader's short name (WTL1_DFU, T1KE_DFU...): by the envs it stands for
        BoardCheck.bootloaderEnvs(name)?.let { envs ->
            return envs.mapNotNull { startOfName(it) }.toSet().singleOrNull()
        }
        val n = name.lowercase().replace(Regex("[^a-z0-9]"), "")
        if (v7Words.any { it in n }) return V7_START
        if (v6Words.any { it in n }) return V6_START
        return null
    }

    /**
     * null when the image fits or nothing tells; else (device, image) as labels for the error.
     * [bootloaderSd]: what the device's bootloader says (sure); [names]: the device's names, best first (a guess).
     */
    fun mismatch(zip: ByteArray, uf2Start: Int?, env: String?, bootloaderSd: String?, names: List<String?>): Pair<String, String>? {
        val image = imageStarts(zip, uf2Start, env) ?: return null
        val device = startOfVersion(bootloaderSd)
            ?: names.firstNotNullOfOrNull { it?.takeIf(String::isNotBlank)?.let(::startOfName) }
            ?: return null
        return if (device in image) null else label(device) to image.joinToString("/") { label(it) }
    }
}
