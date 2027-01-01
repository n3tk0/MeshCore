package io.github.n3tk0.loraota.flash

import org.json.JSONObject
import java.io.File
import java.security.MessageDigest

/**
 * The DFU .zip files a device was written with over Bluetooth: the one now on it ("current") and the one before
 * ("previous"), so the phone can write the old firmware back when the device has no backup of its own.
 * Lives in `<filesDir>/dfu_history/<key>/{current.zip,previous.zip,meta.json}`.
 */
object DfuHistory {
    /** What meta.json says of one of the two files. */
    class Entry(val label: String, val date: Long, val sha: String, val env: String?, val version: String, val name: String)

    class State(val current: Entry?, val previous: Entry?)

    fun sha256(data: ByteArray): String = MessageDigest.getInstance("SHA-256").digest(data).joinToString("") { "%02x".format(it) }

    /** A directory name from a device key (a public key in hex, or a BLE address). */
    fun safeKey(key: String): String = key.trim().uppercase(java.util.Locale.ROOT).replace(Regex("[^A-Z0-9]"), "_")

    fun dirFor(root: File, key: String) = File(File(root, "dfu_history"), safeKey(key))

    /**
     * The keys to look a device up by: [key] itself, and for a BLE address also the address with its last byte one up
     * and one down. An unbonded Adafruit bootloader advertises on the app's address + 1, so a device flashed from the
     * DFU list is kept under the other address than when it was flashed while running.
     */
    fun lookupKeys(key: String): List<String> {
        val m = Regex("^([0-9A-Fa-f]{2}(?::[0-9A-Fa-f]{2}){4}):([0-9A-Fa-f]{2})$").matchEntire(key) ?: return listOf(key)
        val head = m.groupValues[1]
        val last = m.groupValues[2].toInt(16)
        val out = mutableListOf(key)
        if (last < 0xFF) out.add("%s:%02X".format(head, last + 1))
        if (last > 0) out.add("%s:%02X".format(head, last - 1))
        return out
    }

    fun previousZip(dir: File) = File(dir, "previous.zip")

    fun read(dir: File): State = try {
        val j = JSONObject(File(dir, "meta.json").readText())
        State(entry(j.optJSONObject("current"))?.takeIf { File(dir, "current.zip").exists() },
            entry(j.optJSONObject("previous"))?.takeIf { previousZip(dir).exists() })
    } catch (_: Exception) {
        State(null, null)
    }

    /**
     * Keeps [zip] (just written to the device) as current. A different file than the current one pushes that one to
     * previous; the same file (SHA-256) only refreshes the current's label and date. True when it rotated.
     */
    fun record(dir: File, zip: ByteArray, label: String, env: String?, version: String, name: String, nowMs: Long): Boolean {
        dir.mkdirs()
        val state = read(dir)
        val sha = sha256(zip)
        val cur = state.current
        val entry = Entry(label, nowMs, sha, env, version, name)
        val rotate = cur != null && cur.sha != sha
        var previous = state.previous
        if (rotate) {
            val c = File(dir, "current.zip")
            val p = previousZip(dir)
            p.delete()
            if (!c.renameTo(p)) {
                p.writeBytes(c.readBytes())
            }
            previous = cur
        }
        if (cur == null || rotate) File(dir, "current.zip").writeBytes(zip)
        write(dir, entry, previous)
        return rotate
    }

    private fun write(dir: File, current: Entry, previous: Entry?) {
        val j = JSONObject().put("current", json(current))
        previous?.let { j.put("previous", json(it)) }
        File(dir, "meta.json").writeText(j.toString())
    }

    private fun json(e: Entry) = JSONObject().put("label", e.label).put("date", e.date).put("sha", e.sha)
        .put("env", e.env ?: JSONObject.NULL).put("version", e.version).put("name", e.name)

    private fun entry(j: JSONObject?): Entry? = j?.let {
        Entry(it.optString("label"), it.optLong("date"), it.optString("sha"),
            if (it.isNull("env")) null else it.optString("env"), it.optString("version"), it.optString("name", "previous.zip"))
    }
}

/** A companion's reply to `ota status` (our firmware on nRF52); null for anything else (an error, stock firmware). */
class OtaStatus(val previousKept: Boolean, val onTrial: Boolean, val rolledBack: Boolean) {
    companion object {
        fun parse(reply: String): OtaStatus? {
            val t = reply.trim().lowercase(java.util.Locale.ROOT)
            if (t.isEmpty() || t.removePrefix(">").trim().let { it.startsWith("err") || it.contains("unknown") }) return null
            val known = t.contains("running") || t.contains("not confirmed")
            if (!known) return null
            return OtaStatus(previousKept = t.contains("previous kept"), onTrial = t.contains("not confirmed yet"),
                rolledBack = t.contains("rolled back"))
        }
    }
}
