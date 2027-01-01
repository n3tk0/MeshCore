package io.github.n3tk0.loraota.ota

import io.github.n3tk0.loraota.tools.RepeaterUpdates
import java.io.ByteArrayOutputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.security.MessageDigest

/**
 * A prepared repeater update for the Wio Tracker L2 Pro, which sends it over LoRa by itself: a 256 byte header, then
 * the delta. The device's side is l2pro-firmware/core/RepUpdate.h (UpPackage): the two must stay the same.
 */
object L2Package {
    const val HEADER = 256
    private const val VERSION: Byte = 1

    fun build(repeaterKey: ByteArray, repeaterName: String, platform: Int, old: ByteArray, new: ByteArray, patch: ByteArray,
              env: String, from: String, to: String, madeSec: Long): ByteArray {
        val b = ByteBuffer.allocate(HEADER + patch.size).order(ByteOrder.LITTLE_ENDIAN)
        b.put("L2UP".toByteArray()).put(VERSION).put(platform.toByte())
        b.put(repeaterKey.copyOf(6))
        b.putInt(old.size).putInt(new.size).putInt(patch.size)
        b.put(sha(old)).put(sha(new)).put(sha(patch))
        b.put(text(env, 48)).put(text(repeaterName, 33)).put(text(from, 20)).put(text(to, 20))
        b.put(ByteArray(3)).putInt(madeSec.toInt()).put(ByteArray(8))
        check(b.position() == HEADER)
        return b.put(patch).array()
    }

    private fun sha(d: ByteArray) = MessageDigest.getInstance("SHA-256").digest(d)

    /** [s] in a field of [size] bytes with a zero at the end, never cut inside a letter. */
    internal fun text(s: String, size: Int): ByteArray {
        val raw = s.toByteArray()
        var n = minOf(raw.size, size - 1)
        while (n > 0 && n < raw.size && (raw[n].toInt() and 0xC0) == 0x80) n--
        return raw.copyOf(n).copyOf(size)
    }
}

/** What the device asks the phone for: the newest firmware ([tag] empty), a chosen one, or only the [list] of versions. */
class L2Wish(val key: ByteArray, val platform: Int, val sha: String, val ident: String, val tag: String, val name: String, val list: Boolean) {
    /** The same wish again (it comes as a push and in the answer of a poll). */
    fun same(o: L2Wish?) = o != null && key.contentEquals(o.key) && sha == o.sha && tag == o.tag && list == o.list

    companion object {
        /** [f]: what the device sends after the frame's code; null when it wants nothing (any more). */
        fun parse(f: ByteArray): L2Wish? {
            if (f.size < 43 || f[0].toInt() and 1 == 0) return null
            val texts = ArrayList<String>()
            var from = 40
            for (i in 40 until f.size) if (f[i].toInt() == 0) {
                texts.add(String(f, from, i - from, Charsets.UTF_8))
                from = i + 1
            }
            if (texts.size < 3) return null
            val sha = f.copyOfRange(8, 40).joinToString("") { "%02x".format(it) }
            return L2Wish(f.copyOfRange(1, 7), f[7].toInt() and 0xff, sha, texts[0], texts[1], texts[2], f[0].toInt() and 2 != 0)
        }
    }
}

class L2Error(val status: Int) : Exception("device status $status")

/**
 * The frames to the device's own interface (CMD_UI_FRAME of our companion firmware, see core/UpSource.h there).
 * [exchange] sends one and gives the answer, null when the companion does not know such frames.
 */
class L2Link(private val maxFrame: Int, private val exchange: suspend (ByteArray) -> ByteArray?) {
    companion object {
        const val CAPS = 0
        const val BEGIN = 1
        const val DATA = 2
        const val END = 3
        const val PROGRESS = 4
        const val FAIL = 5
        const val VERSIONS = 6
        const val POLL = 7

        const val OK = 0
        const val MEMORY = 2
        const val BROKEN = 3
        const val SPACE = 4
        const val OFFSET = 5

        const val NO_OTHER = 0
        const val NO_INTERNET = 1
        const val NO_VERSION = 2
        const val NOT_OURS = 3
        const val NEWEST = 4
    }

    private suspend fun ask(op: Int, args: ByteArray = ByteArray(0)): ByteArray {
        val r = exchange(byteArrayOf(op.toByte()) + args) ?: throw L2Error(-1)
        if (r.size < 2 || r[0].toInt() != op) throw L2Error(-1)
        return r
    }

    /** Whether it is an L2 Pro with these frames; tells the device that this app is there. */
    suspend fun known(): Boolean = exchange(byteArrayOf(CAPS.toByte()))?.let { it.size >= 3 && it[0].toInt() == CAPS && it[1].toInt() == OK && (it[2].toInt() and 0xff) >= 1 } ?: false

    suspend fun poll(): L2Wish? = ask(POLL).let { if (it.size > 2) L2Wish.parse(it.copyOfRange(2, it.size)) else null }

    /** False: the device does not want it any more. */
    suspend fun progress(thousandths: Int): Boolean =
        ask(PROGRESS, byteArrayOf(thousandths.toByte(), (thousandths shr 8).toByte()))[1].toInt() == OK

    suspend fun fail(why: Int) { ask(FAIL, byteArrayOf(why.toByte())) }

    suspend fun versions(tags: List<String>) {
        val parts = ArrayList<ByteArray>()
        var b = ByteArrayOutputStream()
        for (t in tags) {
            val line = (t + "\n").toByteArray()
            if (b.size() + line.size > maxFrame - 2 && b.size() > 0) { parts.add(b.toByteArray()); b = ByteArrayOutputStream() }
            b.write(line)
        }
        parts.add(b.toByteArray())
        parts.forEachIndexed { i, p ->
            val flags = (if (i == 0) 1 else 0) or (if (i == parts.lastIndex) 2 else 0)
            ask(VERSIONS, byteArrayOf(flags.toByte()) + p)
        }
    }

    /** Hands [file] over; the device checks it and keeps it. */
    suspend fun upload(file: ByteArray, onSent: (Int) -> Unit = {}) {
        check(ask(BEGIN, le32(file.size)))
        val step = maxFrame - 5
        var at = 0
        var again = 0
        while (at < file.size) {
            val end = minOf(file.size, at + step)
            val r = ask(DATA, le32(at) + file.copyOfRange(at, end))
            val next = if (r.size >= 6) ByteBuffer.wrap(r, 2, 4).order(ByteOrder.LITTLE_ENDIAN).int else -1
            // a piece it already has (its answer was late): on from where it is
            if (r[1].toInt() == OFFSET && next in 0..file.size && again++ < 5) { at = next; continue }
            check(r)
            at = end
            onSent(at)
        }
        check(ask(END))
    }

    private fun check(r: ByteArray) { if (r[1].toInt() != OK) throw L2Error(r[1].toInt()) }
    private fun le32(v: Int) = ByteArray(4) { (v shr (8 * it)).toByte() }
}

/** Which of the releases a device's wish means; the same choice as the update card's (full releases, the same board). */
object L2Choice {
    /** The releases with a file for [running]'s board, the newest first, each once. */
    fun versions(running: FirmwareFile, releases: List<FirmwareFile>): List<FirmwareFile> =
        RepeaterUpdates.releasesFor(running.env, releases, true).filter { it.release.length < 24 && it.isLite == running.isLite }
            .sortedByDescending { it.publishedMillis }.distinctBy { it.release }

    fun target(wish: L2Wish, running: FirmwareFile, releases: List<FirmwareFile>): FirmwareFile? =
        versions(running, releases).let { v -> if (wish.tag.isEmpty()) v.firstOrNull() else v.firstOrNull { it.release == wish.tag } }

    /** "repeaters-v1.19.0-r11" -> "v1.19.0-r11", as the device shows it. */
    fun label(f: FirmwareFile): String = f.release.removePrefix("repeaters-").ifEmpty { f.version }
}
