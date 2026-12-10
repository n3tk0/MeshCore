package io.github.n3tk0.loraota.tools

import android.content.SharedPreferences
import org.json.JSONObject

/**
 * A route to a repeater that the user set by hand: [hashSize] bytes per hop (1..3), the [hops] nearest to us first
 * (empty: direct), and whether it is [locked] (the app keeps it and never floods around it).
 */
class ManualRoute(val hashSize: Int, val hops: List<ByteArray>, val locked: Boolean = false) {
    val direct: Boolean get() = hops.isEmpty()
    fun withLocked(v: Boolean) = ManualRoute(hashSize, hops, v)

    /** The hops as lower-case hex, joined with commas: "a1,b2". */
    fun hopsHex(): String = hops.joinToString(",") { ManualRoutes.hex(it) }

    override fun equals(other: Any?) = other is ManualRoute && ManualRoutes.sameRoute(this, other) && locked == other.locked
    override fun hashCode() = (hopsHex().hashCode() * 31 + if (hops.isEmpty()) 0 else hashSize) * 31 + locked.hashCode()
}

/** What went wrong with a typed path; the UI turns it into a message. */
enum class RouteError { BAD_HEX, WRONG_SIZE, TOO_MANY }

class RouteParse(val hops: List<ByteArray>, val error: RouteError?, val badToken: String? = null)

/**
 * Setting and reading a contact's route in the companion's own encoding (examples/companion_radio/MyMesh.cpp,
 * CMD_ADD_UPDATE_CONTACT; mesh::Packet::isValidPathLen): the contact frame's byte 35 is out_path_len =
 * ((hashSize - 1) shl 6) or hops, bytes 36..99 are the 64-byte out_path; 0xFF is "unknown" (flood).
 */
object ManualRoutes {
    const val MAX_PATH_BYTES = 64          // MAX_PATH_SIZE
    private const val PATH_LEN_AT = 35
    private const val PATH_AT = 36
    const val UNKNOWN = 0xFF               // OUT_PATH_UNKNOWN
    private const val CMD_ADD_UPDATE_CONTACT = 9

    /** The bytes per hop hash of the companion's path hash mode (0, 1, 2): 1, 2 or 3 (a hash size of 4 is reserved by the firmware). */
    fun hashSizeForMode(mode: Int): Int = mode.coerceIn(0, 2) + 1

    /** Most hops a path holds with this hash size: 64 bytes in all, and the length byte's 6 bits. */
    fun maxHops(hashSize: Int): Int = minOf(63, MAX_PATH_BYTES / hashSize.coerceIn(1, 3))

    fun hex(b: ByteArray): String = b.joinToString("") { "%02x".format(it.toInt() and 0xff) }

    fun unhex(s: String): ByteArray? =
        if (s.length % 2 != 0 || !s.all { it in '0'..'9' || it in 'a'..'f' || it in 'A'..'F' }) null
        else ByteArray(s.length / 2) { s.substring(it * 2, it * 2 + 2).toInt(16).toByte() }

    /** The path length byte for [hops] hops of [hashSize] bytes; 0 for a direct route (no hashes, as the app adds repeaters). */
    fun pathLenByte(hashSize: Int, hops: Int): Int = if (hops == 0) 0 else ((hashSize - 1) shl 6) or hops

    /**
     * "a1,b2 c3" -> hops. Separators are commas, spaces or new lines; each token is exactly [hashSize] bytes of hex
     * (an optional 0x is not accepted). Empty text is a direct route.
     */
    fun parse(text: String, hashSize: Int): RouteParse {
        val tokens = text.split(',', ' ', '\n', '\t', ';').map { it.trim() }
        val nonEmpty = tokens.filter { it.isNotEmpty() }
        if (nonEmpty.isEmpty()) return RouteParse(emptyList(), null)
        val out = ArrayList<ByteArray>()
        for (t in nonEmpty) {
            val b = unhex(t) ?: return RouteParse(out, RouteError.BAD_HEX, t)
            if (b.size != hashSize) return RouteParse(out, RouteError.WRONG_SIZE, t)
            out.add(b)
        }
        if (out.size > maxHops(hashSize)) return RouteParse(out, RouteError.TOO_MANY)
        return RouteParse(out, null)
    }

    private fun tokens(text: String) =
        text.split(',', ' ', '\n', '\t', ';').map { it.trim().lowercase(java.util.Locale.ROOT) }.filter { it.isNotEmpty() }

    /** The typed path with one more hop (hex) at its end, in the normal "a1,b2" form. */
    fun append(text: String, hopHex: String): String =
        (tokens(text) + hopHex.trim().lowercase(java.util.Locale.ROOT)).joinToString(",")

    /** The typed path without its last hop. */
    fun dropLast(text: String): String = tokens(text).dropLast(1).joinToString(",")

    /** The typed path with the hop at [index] removed (no-op if out of bounds). */
    fun removeAt(text: String, index: Int): String {
        val list = tokens(text).toMutableList()
        if (index in list.indices) list.removeAt(index)
        return list.joinToString(",")
    }

    /** The typed path with the hop at [fromIndex] moved to [toIndex] (no-op if indices are invalid or equal). */
    fun move(text: String, fromIndex: Int, toIndex: Int): String {
        val list = tokens(text).toMutableList()
        if (fromIndex in list.indices && toIndex in list.indices && fromIndex != toIndex) {
            val item = list.removeAt(fromIndex)
            list.add(toIndex, item)
        }
        return list.joinToString(",")
    }

    /** The typed path with its hops reversed. */
    fun reverse(text: String): String = tokens(text).reversed().joinToString(",")

    /** Toggles [hopHex] in the typed path (removes all case-insensitive matches if present, else appends if under [maxHops]). */
    fun toggleHop(text: String, hopHex: String, maxHops: Int): String {
        val list = tokens(text).toMutableList()
        val norm = hopHex.trim().lowercase(java.util.Locale.ROOT)
        if (norm.isEmpty()) return list.joinToString(",")
        val removed = list.removeAll { it.equals(norm, ignoreCase = true) }
        if (!removed && list.size < maxHops) {
            list.add(norm)
        }
        return list.joinToString(",")
    }

    /** A copy of [frame] (a contact frame) as a 144-byte add / update command with [route] as its path. */
    fun applyTo(frame: ByteArray, route: ManualRoute): ByteArray {
        require(frame.size >= PATH_AT + MAX_PATH_BYTES) { "short contact frame" }
        require(route.hops.size <= maxHops(route.hashSize)) { "too many hops" }
        require(route.hops.all { it.size == route.hashSize }) { "hash size" }
        // without lastmod (bytes 144..147): the companion stamps the change itself, so 'since' syncs see it
        val f = frame.copyOf(minOf(frame.size, 144))
        f[0] = CMD_ADD_UPDATE_CONTACT.toByte()
        f[PATH_LEN_AT] = pathLenByte(route.hashSize, route.hops.size).toByte()
        java.util.Arrays.fill(f, PATH_AT, PATH_AT + MAX_PATH_BYTES, 0)
        var at = PATH_AT
        for (h in route.hops) { h.copyInto(f, at); at += h.size }
        return f
    }

    /** The route a contact frame holds: null for unknown (flood) or a bad length byte. */
    fun routeOf(frame: ByteArray): ManualRoute? {
        if (frame.size < PATH_AT + MAX_PATH_BYTES) return null
        val len = frame[PATH_LEN_AT].toInt() and 0xff
        if (len == UNKNOWN) return null
        val n = len and 63
        val size = (len shr 6) + 1
        if (size > 3 || n * size > MAX_PATH_BYTES) return null
        if (n == 0) return ManualRoute(1, emptyList())
        return ManualRoute(size, List(n) { frame.copyOfRange(PATH_AT + it * size, PATH_AT + (it + 1) * size) })
    }

    /** Same hops (and the same hash size when there are hops); a direct route has no hash size. The lock does not count. */
    fun sameRoute(a: ManualRoute?, b: ManualRoute?): Boolean {
        if (a == null || b == null) return a == null && b == null
        if (a.hops.size != b.hops.size) return false
        if (a.hops.isEmpty()) return true
        return a.hashSize == b.hashSize && a.hops.indices.all { a.hops[it].contentEquals(b.hops[it]) }
    }

    /** True when the companion's path in [frame] is not [saved] (the companion learns paths and overwrites them). */
    fun differs(frame: ByteArray, saved: ManualRoute): Boolean = !sameRoute(routeOf(frame), saved)

    /**
     * The saved routes, by public key (hex), on the phone: {"key":{"h":1,"p":"a1,b2","l":true}}. The JSON is read once
     * into a map; a change updates the map and writes the whole text back (no re-parse of everything on every call).
     * One instance per preferences file: the map is the truth while the app runs.
     */
    class Store(private val prefs: SharedPreferences) {
        private companion object { const val KEY = "routes" }

        private var cache: MutableMap<String, ManualRoute>? = null

        @Synchronized
        private fun routes(): MutableMap<String, ManualRoute> = cache ?: load().also { cache = it }

        private fun load(): MutableMap<String, ManualRoute> {
            val all = runCatching { JSONObject(prefs.getString(KEY, null) ?: "{}") }.getOrDefault(JSONObject())
            val out = LinkedHashMap<String, ManualRoute>()
            for (key in all.keys()) {
                val o = all.optJSONObject(key) ?: continue
                val size = o.optInt("h", 1)
                if (size !in 1..3) continue
                val p = parse(o.optString("p"), size)
                if (p.error != null) continue
                out[key.lowercase()] = ManualRoute(size, p.hops, o.optBoolean("l", false))
            }
            return out
        }

        private fun save(m: Map<String, ManualRoute>) {
            val o = JSONObject()
            for ((k, r) in m) o.put(k, JSONObject().put("h", r.hashSize).put("p", r.hopsHex()).put("l", r.locked))
            prefs.edit().putString(KEY, o.toString()).apply()
        }

        @Synchronized
        fun get(key: String): ManualRoute? = routes()[key.lowercase()]

        @Synchronized
        fun keys(): Set<String> = routes().keys.toSet()

        @Synchronized
        fun lockedKeys(): Set<String> = routes().filterValues { it.locked }.keys

        @Synchronized
        fun put(key: String, route: ManualRoute) {
            val m = routes()
            m[key.lowercase()] = route
            save(m)
        }

        @Synchronized
        fun remove(key: String) {
            val m = routes()
            if (m.remove(key.lowercase()) != null) save(m)
        }
    }
}
