package io.github.n3tk0.loraota.ota

/**
 * A device's `bootloader` line (src/helpers/nrf52/BootloaderInfo.h): what INFO_UF2.TXT says, read
 * from the bootloader's flash, e.g.
 * "ours ver=0.9.2-OTAFIX2.3-BP1.4-mcota1 board=nRF52840-SeeedXiaoSense-v1 date=2026-10-22 sd=S140/6.1.1 feat=staged,rollback".
 */
class BootloaderInfo(val kind: Kind, val values: Map<String, String>) {
    enum class Kind { OURS, OTAFIX, ADAFRUIT, OTHER, NONE, NOT_NRF52, GDFU }

    val version: String? get() = values["ver"]
    val board: String? get() = values["board"]
    val date: String? get() = values["date"]
    val softDevice: String? get() = values["sd"]?.replace('/', ' ')
    val staged: Boolean get() = values["feat"]?.split(',')?.contains("staged") == true
    val rollback: Boolean get() = values["feat"]?.split(',')?.contains("rollback") == true
    /** mcota2: a double reset with no USB host (battery, solar) opens Bluetooth DFU for 5 minutes. */
    val doubleResetBle: Boolean get() = values["feat"]?.split(',')?.contains("dblble") == true
    /** mcota3: starts the rescue firmware (nRF52 without QSPI) after 3 crashes or with no valid app. */
    val rescue: Boolean get() = values["feat"]?.split(',')?.contains("rescue") == true
    /** mcota3: checks the installed app at every start and copies it back when it is damaged. */
    val heal: Boolean get() = values["feat"]?.split(',')?.contains("heal") == true

    /** mcota4: a deliberate reset is no crash, the rescue firmware stays over a power cut, a DFU clears the crash counter. */
    val sticky: Boolean get() = values["feat"]?.split(',')?.contains("sticky") == true

    /** GDFU takes firmware only over its GFSK radio (GDFU app + proxy): no Bluetooth DFU. Also told by its version. */
    val gdfu: Boolean get() = kind == Kind.GDFU || isGdfuVersion(version)

    companion object {
        const val COMMAND = "bootloader"

        /** `get bootloader.ver` / `ver=` of a GDFU bootloader: "gdfu-..." */
        fun isGdfuVersion(ver: String?): Boolean = ver?.trim()?.removePrefix(">")?.trim()?.startsWith("gdfu-", ignoreCase = true) == true

        fun parse(line: String): BootloaderInfo? {
            val words = line.trim().removePrefix("> ").trim().split(' ').filter { it.isNotEmpty() }
            if (words.isEmpty()) return null
            if (words[0] == "n/a") return BootloaderInfo(Kind.NOT_NRF52, emptyMap())
            val kind = when (words[0]) {
                "ours" -> Kind.OURS
                "otafix" -> Kind.OTAFIX
                "gdfu" -> Kind.GDFU   // GFSK radio bootloader (jbrazio/gdfu-bootloader): no Bluetooth DFU
                "adafruit" -> Kind.ADAFRUIT
                "other" -> Kind.OTHER
                "none" -> Kind.NONE
                else -> return null   // an older firmware: "Unknown command"
            }
            val values = LinkedHashMap<String, String>()
            for (w in words.drop(1)) {
                val k = w.substringBefore('=', "")
                if (k.isNotEmpty()) values[k] = w.substringAfter('=')
            }
            return BootloaderInfo(kind, values)
        }
    }
}
