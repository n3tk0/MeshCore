package io.github.n3tk0.loraota.ota

import io.github.n3tk0.loraota.tools.ManualRoutes
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.ThreadLocalRandom

/**
 * Binary `REQ_TYPE_GET_NEIGHBOURS` (0x06) protocol for repeaters (`examples/simple_repeater/MyMesh.cpp`).
 *
 * Version 0 works on both stock and custom repeater firmware and works on stock companions via standard
 * `CMD_SEND_BINARY_REQ` / `PUSH_BINARY_RESPONSE` without needing admin CLI reply capture. Passing
 * `pubKeyPrefixLen = 32` fetches full 32-byte public keys (3 entries per 130-byte buffer page).
 */
object RepeaterNeighbors {
    const val REQ_TYPE_GET_NEIGHBOURS = 0x06
    const val VERSION_0 = 0
    const val VERSION_1 = 1
    const val FULL_PUBKEY_LEN = 32
    /** `3 * (32 + 4 + 1) = 111 <= 130` bytes `results_buffer` on repeater. */
    const val MAX_FULL_KEY_PER_PAGE = 3
    const val ORDER_NEWEST = 0
    const val ORDER_OLDEST = 1
    const val ORDER_STRONGEST = 2
    const val ORDER_WEAKEST = 3

    data class Entry(
        val pubKeyPrefix: ByteArray,
        val secsAgo: Long,
        val snrDb: Float,
        val name: String? = null,
    ) {
        val pubKeyHex: String get() = ManualRoutes.hex(pubKeyPrefix)
        val prefix8Hex: String get() = pubKeyHex.take(8)

        override fun equals(other: Any?): Boolean {
            if (this === other) return true
            if (other !is Entry) return false
            return pubKeyPrefix.contentEquals(other.pubKeyPrefix) &&
                secsAgo == other.secsAgo &&
                snrDb == other.snrDb &&
                name == other.name
        }

        override fun hashCode(): Int {
            var r = pubKeyPrefix.contentHashCode()
            r = 31 * r + secsAgo.hashCode()
            r = 31 * r + snrDb.hashCode()
            r = 31 * r + (name?.hashCode() ?: 0)
            return r
        }
    }

    data class Page(
        val totalCount: Int,
        val resultsCount: Int,
        val entries: List<Entry>,
    )

    fun buildRequest(
        count: Int = MAX_FULL_KEY_PER_PAGE,
        offset: Int = 0,
        orderBy: Int = ORDER_NEWEST,
        pubKeyPrefixLen: Int = FULL_PUBKEY_LEN,
        randomBlob: Int = ThreadLocalRandom.current().nextInt(),
    ): ByteArray = buildRequestVersioned(VERSION_0, count, offset, orderBy, pubKeyPrefixLen, randomBlob)

    fun buildRequestV1(
        count: Int = MAX_FULL_KEY_PER_PAGE,
        offset: Int = 0,
        orderBy: Int = ORDER_NEWEST,
        pubKeyPrefixLen: Int = FULL_PUBKEY_LEN,
        randomBlob: Int = ThreadLocalRandom.current().nextInt(),
    ): ByteArray = buildRequestVersioned(VERSION_1, count, offset, orderBy, pubKeyPrefixLen, randomBlob)

    private fun buildRequestVersioned(
        version: Int,
        count: Int,
        offset: Int,
        orderBy: Int,
        pubKeyPrefixLen: Int,
        randomBlob: Int,
    ): ByteArray {
        val off = offset.coerceIn(0, 0xFFFF)
        val clampedPrefix = pubKeyPrefixLen.coerceIn(1, FULL_PUBKEY_LEN)
        val buf = ByteBuffer.allocate(11).order(ByteOrder.LITTLE_ENDIAN)
        buf.put(REQ_TYPE_GET_NEIGHBOURS.toByte())
        buf.put(version.toByte())
        buf.put(count.coerceIn(0, 255).toByte())
        buf.putShort(off.toShort())
        buf.put(orderBy.coerceIn(0, 3).toByte())
        buf.put(clampedPrefix.toByte())
        buf.putInt(randomBlob)
        return buf.array()
    }

    /**
     * Parses a v0 reply payload (after the companion strips the 4-byte tag):
     * `[neighbours_count 2B LE][results_count 2B LE][entries...]`
     * where each entry is `[pubkey_prefix][heard_seconds_ago 4B LE][snr_x4 int8]`.
     */
    fun parseReply(data: ByteArray, pubKeyPrefixLen: Int = FULL_PUBKEY_LEN): Page? {
        val prefixLen = pubKeyPrefixLen.coerceIn(1, FULL_PUBKEY_LEN)
        if (data.size < 4) return null
        val total = (data[0].toInt() and 0xFF) or ((data[1].toInt() and 0xFF) shl 8)
        val count = (data[2].toInt() and 0xFF) or ((data[3].toInt() and 0xFF) shl 8)
        val entrySize = prefixLen + 4 + 1
        if (4L + count.toLong() * entrySize.toLong() > data.size.toLong()) return null

        val out = ArrayList<Entry>(count)
        var pos = 4
        for (i in 0 until count) {
            val key = data.copyOfRange(pos, pos + prefixLen)
            val secs = ByteBuffer.wrap(data, pos + prefixLen, 4).order(ByteOrder.LITTLE_ENDIAN).int.toLong() and 0xFFFFFFFFL
            val snrRaw = data[pos + prefixLen + 4].toInt() // signed int8
            out.add(Entry(key, secs, snrRaw / 4f, null))
            pos += entrySize
        }
        return Page(total, count, out)
    }

    /**
     * Parses a v1 reply payload (`examples/simple_repeater/MyMesh.cpp` with `request_version == 1`):
     * each entry appends `[name_len 1B][name UTF-8]` after `snr`.
     */
    fun parseReplyV1(data: ByteArray, pubKeyPrefixLen: Int = FULL_PUBKEY_LEN): Page? {
        val prefixLen = pubKeyPrefixLen.coerceIn(1, FULL_PUBKEY_LEN)
        if (data.size < 4) return null
        val total = (data[0].toInt() and 0xFF) or ((data[1].toInt() and 0xFF) shl 8)
        val count = (data[2].toInt() and 0xFF) or ((data[3].toInt() and 0xFF) shl 8)
        if (4L + count.toLong() * (prefixLen + 6) > data.size) return null
        val out = ArrayList<Entry>(count)
        var pos = 4
        for (i in 0 until count) {
            if (pos + prefixLen + 4 + 1 + 1 > data.size) return null
            val key = data.copyOfRange(pos, pos + prefixLen)
            val secs = ByteBuffer.wrap(data, pos + prefixLen, 4).order(ByteOrder.LITTLE_ENDIAN).int.toLong() and 0xFFFFFFFFL
            val snrRaw = data[pos + prefixLen + 4].toInt()
            val nameLen = data[pos + prefixLen + 5].toInt() and 0xFF
            pos += prefixLen + 6
            if (pos + nameLen > data.size) return null
            val name = if (nameLen > 0) String(data, pos, nameLen, Charsets.UTF_8).trim().takeIf { it.isNotEmpty() } else null
            pos += nameLen
            out.add(Entry(key, secs, snrRaw / 4f, name))
        }
        return Page(total, count, out)
    }
}
