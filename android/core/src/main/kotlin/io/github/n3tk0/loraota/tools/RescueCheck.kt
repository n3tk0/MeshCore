package io.github.n3tk0.loraota.tools

import io.github.n3tk0.loraota.ota.FirmwareFile
import io.github.n3tk0.loraota.ota.OtaProtocol
import java.util.zip.CRC32

/**
 * The repeater's `rescue info` reply ("> installed, 98304 bytes, crc 1a2b3c4d, intact, config ok") against the rescue
 * firmware a release offers: an old rescue is replaced as part of the next update. The firmware's CRC is the standard
 * reflected CRC-32 (polynomial 0xEDB88320, start and end value 0xFFFFFFFF; `ota_stage_crc32`), as java.util.zip.CRC32.
 */
object RescueCheck {
    /** [damaged]: the repeater's own check failed ("DAMAGED"); "intact" and "not checked now" are both false. */
    data class Info(val size: Long, val crc: Long, val damaged: Boolean, val configOk: Boolean)

    private val REPLY = Regex(
        """installed,\s*(\d+)\s*bytes,\s*crc\s*([0-9a-fA-F]{1,8}),\s*(intact|DAMAGED|not checked now),\s*config\s*(ok|missing)""",
        RegexOption.IGNORE_CASE,
    )

    /** Null when the reply is not an "installed" line (not installed, not possible, an error, nothing). */
    fun parse(raw: String?): Info? {
        val m = REPLY.find(raw ?: return null) ?: return null
        return Info(
            size = m.groupValues[1].toLongOrNull() ?: return null,
            crc = m.groupValues[2].toLong(16),
            damaged = m.groupValues[3].equals("DAMAGED", ignoreCase = true),
            configOk = m.groupValues[4].equals("ok", ignoreCase = true),
        )
    }

    /** True when the reply says the repeater has no rescue firmware to compare ("not installed"). */
    fun isNotInstalled(raw: String?): Boolean = raw?.contains("not installed", ignoreCase = true) == true

    fun crc32(data: ByteArray): Long = CRC32().also { it.update(data) }.value

    /**
     * True when the rescue firmware on the repeater should be replaced by [release] (the release's rescue .bin):
     * it is damaged, or its size or CRC differ. An unreadable reply ([info] null, [notInstalled] false) is "no":
     * the repeater's own flag says the rescue is fine, and a failed check must not cost an install.
     */
    fun needsRefresh(info: Info?, notInstalled: Boolean, release: ByteArray): Boolean {
        if (notInstalled) return true
        if (info == null) return false
        return info.damaged || info.size != release.size.toLong() || info.crc != crc32(release)
    }

    /**
     * The rescue firmware to send before an update to [env]: the repeater ([i]) takes one (bootloader mcota3 or newer, no
     * QSPI flash) and has none ([refresh]: has one, to compare). The one of the release with the new image ([newSha]),
     * else the newest for the board of [all].
     */
    fun file(all: List<FirmwareFile>, i: OtaProtocol.Info?, env: String?, newSha: String?, refresh: Boolean = false): FirmwareFile? {
        if (i == null || i.rescue || !i.rescueCan || i.rescueOk != refresh || env == null) return null
        val mine = all.filter { it.env == env && it.hasRescue }
        return mine.firstOrNull { it.sha256 == newSha } ?: mine.maxByOrNull { it.publishedMillis }
    }
}
