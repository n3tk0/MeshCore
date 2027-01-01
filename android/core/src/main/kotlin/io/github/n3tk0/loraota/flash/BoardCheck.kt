package io.github.n3tk0.loraota.flash

/** What a firmware is for, from its build env (e.g. Xiao_nrf52_repeater, Faketec_v5_companion_radio_ble). */
enum class Role { REPEATER, COMPANION, ROOM_SERVER, OTHER }

object BoardCheck {
    // words that say nothing about the board
    private val generic = setOf("seeed", "diy", "board", "repeater", "companion", "radio", "ble", "usb", "wifi", "room",
        "server", "lite", "ota", "sensor", "modem", "kiss", "adadfu")

    fun role(env: String): Role {
        val e = env.lowercase()
        return when {
            "repeater" in e -> Role.REPEATER
            "companion" in e -> Role.COMPANION
            "room_server" in e -> Role.ROOM_SERVER
            else -> Role.OTHER
        }
    }

    /** A companion over Bluetooth needs a BLE build: a USB or Wi-Fi one would leave the phone with no way back in. */
    fun fitsCompanion(env: String) = role(env) == Role.COMPANION && "usb" !in env.lowercase() && "wifi" !in env.lowercase()

    // chip names say the platform (checked on its own), not the board: an nRF52840 build fits many boards
    private val chips = setOf("esp32", "esp32s3", "esp32c3", "esp32c6", "nrf52", "nrf52840", "rp2040", "stm32", "stm32wl")

    // two letters count when one is a digit: ThinkNode M1 is not an M6
    private fun words(s: String) = s.lowercase().split(Regex("[^a-z0-9]+"))
        .filter { (it.length >= 3 || (it.length == 2 && it.any(Char::isDigit))) && it !in generic && it !in chips }

    /** [w] in [e], and a model number not inside a longer one (T1 is not a T114). */
    private fun has(e: String, w: String): Boolean {
        if (w.none(Char::isDigit)) return w in e
        var at = e.indexOf(w)
        while (at >= 0) {
            if (e.getOrNull(at + w.length)?.isDigit() != true) return true
            at = e.indexOf(w, at + 1)
        }
        return false
    }

    /**
     * Does the build env name the board the device says it is (its Bluetooth DFU name like XIAO_NRF52_OTA,
     * or the companion's manufacturer name like "RAK WisMesh Tag")? null: nothing to compare.
     */
    fun matches(env: String, device: String): Boolean? {
        val d = words(device)
        if (d.isEmpty() || env.isEmpty()) return null
        // separators go, except between two digits: glued, "L1-1W" would read "l11w" and hide the model number L1
        val e = env.lowercase()
            .replace(Regex("(?<=\\d)[^a-z0-9]+(?=\\d)"), " ")
            .replace(Regex("[^a-z0-9 ]"), "")
        // a model number must be there (M1 is not M6), and at least half the words ("RAK WisMesh Tag" is not RAK_4631)
        if (d.any { w -> w.any(Char::isDigit) && !has(e, w) }) return false
        if (d.count { has(e, it) } * 2 < d.size) return false
        // a variant the device's name does not say: the Wio Tracker L1, L1 1W and L1 E-Ink all call
        // themselves "Seeed Wio Tracker L1", so a WioTrackerL1Eink build is not a match, only maybe
        if (variantOf(env) != null && variantOf(device) == null) return null
        return true
    }

    /**
     * The name an OTAFIX-based bootloader advertises in Bluetooth DFU mode ("XIAO_DFU", "WTL1_DFU", the stock
     * Adafruit "AdaDFU", Nordic's "DfuTarg"): the device waits in its bootloader, not in the app.
     */
    fun isBootloaderName(name: String) = name.endsWith("_DFU", ignoreCase = true) || name == "AdaDFU" || name == "DfuTarg"

    // the board part of OTAFIX's DEVICE_NAME (src/boards/*/board.mk) -> how our build envs start
    private val bootloaderBoards = mapOf(
        "XIAO" to listOf("xiao_nrf52", "ikoka_"),
        "T096" to listOf("heltec_t096"),
        "T1" to listOf("heltec_t1_"),
        "T114" to listOf("heltec_t114"),
        "LGTE" to listOf("lilygo_t-echo_"),
        "MX25" to listOf("minewsemi_"),
        "PROM" to listOf("promicro_", "faketec_"),
        "SCAP" to listOf("sensecap_solar"),
        "T1KE" to listOf("t1000e_"),
        "MTX1" to listOf("meshtracker_x1"),   // SenseCAP MeshTracker X1 (Meshtastic nRF52 bootloader, OTAFIX 2.5+)
        "TNM1" to listOf("thinknode_m1_"),
        "TNM3" to listOf("thinknode_m3_"),
        "TNM6" to listOf("thinknode_m6_"),
        "WTL1" to listOf("wiotrackerl1"),
        "3401" to listOf("rak_3401"),
        "4631" to listOf("rak_4631"),
        "RTAG" to listOf("rak_wismesh_tag"),
    )

    /** The build env prefixes of a bootloader's "<BOARD>_DFU" name (WTL1_DFU: wiotrackerl1), or null. */
    fun bootloaderEnvs(name: String): List<String>? =
        if (isBootloaderName(name)) bootloaderBoards[name.uppercase().removeSuffix("_DFU")] else null

    /** Is a bootloader's "<BOARD>_DFU" name one OTAFIX gives a board (then [fitsDfuName] can tell its envs). */
    fun knowsBootloaderBoard(name: String) = bootloaderBoards.containsKey(name.uppercase().removeSuffix("_DFU"))

    /**
     * Does the build env fit a device seen in Bluetooth DFU mode: the bootloader's "<BOARD>_DFU" name, or the
     * app's "<BOARD>_OTA" one (then as [matches])? null: the name says nothing (AdaDFU, an unknown board).
     */
    fun fitsDfuName(env: String, name: String): Boolean? {
        if (isBootloaderName(name)) {
            val prefixes = bootloaderBoards[name.uppercase().removeSuffix("_DFU")] ?: return null
            val e = env.lowercase()
            return prefixes.any { e.startsWith(it) }
        }
        // the Ikoka boards (a XIAO inside) advertise the XIAO's name from their firmware too
        if (name.uppercase().startsWith("XIAO_NRF52") && env.lowercase().startsWith("ikoka_")) return true
        return matches(env, name)
    }

    // hardware variants spelled in build envs that a device name may leave out
    private val variants = listOf("eink", "epaper", "1w")

    /** The variant word in [s] (eInk, 1W...), or null. */
    fun variantOf(s: String): String? {
        val l = s.lowercase()
        val t = l.replace(Regex("[^a-z0-9]"), "")
        val tokens = l.split(Regex("[^a-z0-9]+"))
        // 1W only as a word of its own (L1-1W, T-Beam 1W), eInk / ePaper anywhere (WioTrackerL1Eink)
        return variants.firstOrNull { v -> if (v == "1w") v in tokens else v in t }
    }
}
