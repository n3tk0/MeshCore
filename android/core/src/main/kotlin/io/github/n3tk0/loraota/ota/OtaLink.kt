package io.github.n3tk0.loraota.ota

import io.github.n3tk0.loraota.ble.CompanionRadio

/** A link that is lost: the update pauses there and can go on with the same BEGIN. */
open class OtaLinkLost(msg: String) : Exception(msg)

/**
 * A short way to a device for the LoRa OTA packets (BEGIN, DATA, STATUS, END), next to the phone: a repeater's
 * Bluetooth window (`start ble`) or a companion's own link. The device stages and checks the image as over LoRa.
 */
interface OtaLink {
    /** The DATA piece size asked for in BEGIN (the device may answer with a smaller one of a paused update). */
    val otaChunk: Int

    /** A request (not DATA) and its reply; null when none came. */
    suspend fun ota(req: ByteArray, timeoutMs: Long = 8_000): ByteArray?

    /** A DATA, no reply; throws [OtaLinkLost] when the link is gone. */
    suspend fun otaData(req: ByteArray)

    /** After END: the device restarts, the link goes with it. */
    fun close()

    /** close() after a finished update: not a lost link. */
    fun closeAfterUpdate() = close()
}

/**
 * The connected companion itself (our firmware, CMD_OTA_REQUEST): the new image goes next to the running one, which
 * stays until the new one is whole and checked. A cut link leaves the old firmware running.
 */
class CompanionOtaLink(private val c: CompanionRadio) : OtaLink {
    companion object {
        const val CHUNK = 160   // a DATA in one frame: [cmd][0x40][op][seq u16][chunk], the companion takes 172
    }

    // the frame is one write (not cut into pieces): a phone with a small ATT MTU gets smaller pieces
    override val otaChunk: Int get() = minOf(CHUNK, (c.mtu - 8).coerceAtLeast(16))
    override suspend fun ota(req: ByteArray, timeoutMs: Long): ByteArray? = c.ownOta(req, timeoutMs)
    override suspend fun otaData(req: ByteArray) {
        try {
            c.ownOtaData(req)
        } catch (e: IllegalStateException) {
            throw OtaLinkLost("lost")
        }
    }
    override fun close() {}
}
