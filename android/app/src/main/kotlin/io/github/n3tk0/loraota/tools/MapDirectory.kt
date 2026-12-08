package io.github.n3tk0.loraota.tools

import java.io.BufferedReader
import java.io.File
import java.io.InputStream
import java.io.InputStreamReader
import java.io.Reader
import java.net.HttpURLConnection
import java.net.URL
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.util.Locale
import java.util.zip.GZIPInputStream

/**
 * Offline cache and streaming JSON importer for the public MeshCore repeater directory
 * (`https://map.meshcore.io/api/v1/nodes?short=1`), CoreScope exports (`{"nodes":[...]}`),
 * and simple `{ "<pubkey_hex>": "<name>" }` regional JSON files.
 *
 * Uses a 256-bucket prefix index and regional geographic disambiguation (`<= 150 km`)
 * so even 1-byte (`2-hex`) path hop hashes can resolve cleanly without guessing globally.
 */
object MapDirectory {
    const val DEFAULT_API_URL = "https://map.meshcore.io/api/v1/nodes?short=1"
    const val CACHE_FILE_NAME = "map_repeaters.tsv"
    const val MAX_REGIONAL_KM = 150.0
    private const val CONNECT_TIMEOUT_MS = 15_000
    private const val READ_TIMEOUT_MS = 30_000
    private const val MAX_REDIRECTS = 5
    private const val MAX_SAME_NAME_COORDS_SPREAD_KM = 5.0

    data class Entry(
        val pubKeyHex: String,
        val name: String,
        val lat: Double? = null,
        val lon: Double? = null,
    )

    class DirectoryIndex(
        entries: List<Entry>,
        val updatedAtMs: Long = 0L,
    ) {
        private val buckets: Array<MutableList<Entry>> = Array(256) { ArrayList(4) }
        val size: Int
        val entriesList: List<Entry>

        init {
            val dedup = LinkedHashMap<String, Entry>(entries.size)
            for (raw in entries) {
                val k = normalizeHexKey(raw.pubKeyHex) ?: continue
                val n = raw.name.trim()
                if (n.isEmpty()) continue
                val c = validCoords(raw.lat, raw.lon)
                val clean = Entry(k, n, c?.first, c?.second)
                val prev = dedup[k]
                if (prev == null || (prev.lat == null && clean.lat != null)) {
                    dedup[k] = clean
                }
            }
            for (e in dedup.values) {
                val b = e.pubKeyHex.substring(0, 2).toInt(16)
                buckets[b].add(e)
            }
            size = dedup.size
            entriesList = dedup.values.toList()
        }

        private fun findMatches(prefixHex: String): List<Entry> {
            if (size == 0) return emptyList()
            val p = prefixHex.trim().lowercase(Locale.ROOT)
            if (p.length < 2 || p.length % 2 != 0 || !p.all { it in '0'..'9' || it in 'a'..'f' }) return emptyList()
            val b = p.substring(0, 2).toIntOrNull(16) ?: return emptyList()
            val bucket = buckets[b]
            if (bucket.isEmpty()) return emptyList()
            return bucket.filter { e ->
                e.pubKeyHex.startsWith(p) || (e.pubKeyHex.length >= 8 && p.startsWith(e.pubKeyHex))
            }
        }

        /**
         * Resolves [prefixHex] (at least 2 even hex chars). When multiple entries match globally
         * (common for 1-byte 2-hex prefixes) and [refLat]/[refLon] are provided, narrows to entries
         * within [maxRegionalKm] and returns the match only when a single unique repeater name remains.
         */
        fun findEntry(
            prefixHex: String,
            refLat: Double? = null,
            refLon: Double? = null,
            maxRegionalKm: Double = MAX_REGIONAL_KM,
        ): Entry? = findEntryDetailed(prefixHex, refLat, refLon, maxRegionalKm)?.entry

        /** A directory hit plus whether the hop hash is ambiguous (see [findEntryDetailed]). */
        data class HopMatch(val entry: Entry, val ambiguous: Boolean)

        private fun distKm(refLat: Double, refLon: Double, e: Entry): Double? {
            val c = validCoords(e.lat, e.lon) ?: return null
            return MeshGeoTopology.distanceAndBearing(refLat, refLon, c.first, c.second)?.distanceKm
        }

        /**
         * Like [findEntry], but also flags the result as ambiguous when another directory entry shares
         * the same hash prefix, or when the single match lies farther than [maxRegionalKm] from the reference.
         */
        fun findEntryDetailed(
            prefixHex: String,
            refLat: Double? = null,
            refLon: Double? = null,
            maxRegionalKm: Double = MAX_REGIONAL_KM,
        ): HopMatch? {
            val matches = findMatches(prefixHex)
            if (matches.isEmpty()) return null
            if (matches.size == 1) {
                val e = matches[0]
                val far = refLat != null && refLon != null &&
                    (distKm(refLat, refLon, e)?.let { it > maxRegionalKm } ?: false)
                return HopMatch(e, far)
            }
            val picked = findEntryUnique(matches, refLat, refLon, maxRegionalKm) ?: return null
            return HopMatch(picked, true)
        }

        /** True when the directory has a repeater with this prefix other than [excludeKeyHex]. */
        fun hasOtherMatch(prefixHex: String, excludeKeyHex: String?): Boolean {
            val ex = excludeKeyHex?.trim()?.lowercase(Locale.ROOT)
            return findMatches(prefixHex).any { e ->
                ex == null || !(e.pubKeyHex.startsWith(ex) || ex.startsWith(e.pubKeyHex))
            }
        }

        private fun findEntryUnique(
            matches: List<Entry>,
            refLat: Double?,
            refLon: Double?,
            maxRegionalKm: Double,
        ): Entry? {
            if (refLat != null && refLon != null) {
                val regional = matches.filter { e ->
                    (distKm(refLat, refLon, e) ?: Double.MAX_VALUE) <= maxRegionalKm
                }
                if (regional.map { it.name }.distinct().size == 1) {
                    return regional.firstOrNull { it.lat != null && it.lon != null } ?: regional[0]
                }
                return null
            }
            if (matches.map { it.name }.distinct().size == 1) {
                return matches.firstOrNull { it.lat != null && it.lon != null } ?: matches[0]
            }
            return null
        }

        fun lookupName(
            prefixHex: String,
            refLat: Double? = null,
            refLon: Double? = null,
            maxRegionalKm: Double = MAX_REGIONAL_KM,
        ): String? = findEntry(prefixHex, refLat, refLon, maxRegionalKm)?.name

        fun lookupCoords(
            keyOrPrefixHex: String,
            refLat: Double? = null,
            refLon: Double? = null,
            maxRegionalKm: Double = MAX_REGIONAL_KM,
        ): Pair<Double, Double>? {
            val matches = findMatches(keyOrPrefixHex)
            if (matches.isEmpty()) return null
            if (matches.size == 1) {
                val only = matches[0]
                // A lone short-prefix hit far from our position is likely a wrong repeater: no pin.
                if (refLat != null && refLon != null && keyOrPrefixHex.trim().length < 16) {
                    val d = distKm(refLat, refLon, only)
                    if (d != null && d > maxRegionalKm) return null
                }
                return validCoords(only.lat, only.lon)
            }

            val candidates = if (refLat != null && refLon != null) {
                val regional = matches.filter { e ->
                    val c = validCoords(e.lat, e.lon) ?: return@filter false
                    (MeshGeoTopology.distanceAndBearing(refLat, refLon, c.first, c.second)?.distanceKm ?: Double.MAX_VALUE) <= maxRegionalKm
                }
                if (regional.isEmpty() || regional.map { it.name }.distinct().size != 1) return null
                regional
            } else {
                if (matches.map { it.name }.distinct().size != 1) return null
                matches
            }

            val withCoords = candidates.mapNotNull { validCoords(it.lat, it.lon) }
            if (withCoords.isEmpty()) return null
            for (i in withCoords.indices) {
                for (j in i + 1 until withCoords.size) {
                    val dist = MeshGeoTopology.distanceAndBearing(
                        withCoords[i].first,
                        withCoords[i].second,
                        withCoords[j].first,
                        withCoords[j].second,
                    )?.distanceKm ?: Double.MAX_VALUE
                    if (dist > MAX_SAME_NAME_COORDS_SPREAD_KM) return null
                }
            }
            return withCoords[0]
        }
    }

    internal fun normalizeHexKey(raw: String?): String? {
        if (raw == null) return null
        val s = raw.trim().lowercase(Locale.ROOT)
        if (s.length !in 8..64 || s.length % 2 != 0) return null
        if (!s.all { it in '0'..'9' || it in 'a'..'f' }) return null
        return s
    }

    internal fun validCoords(lat: Double?, lon: Double?): Pair<Double, Double>? {
        if (lat == null || lon == null || !lat.isFinite() || !lon.isFinite()) return null
        if (lat !in -90.0..90.0 || lon !in -180.0..180.0) return null
        if (lat == 0.0 && lon == 0.0) return null
        return lat to lon
    }

    /** Typed download failure so the UI can localize the message. */
    class DownloadException(val kind: Kind, val httpCode: Int = 0) : Exception("${kind.name} $httpCode") {
        enum class Kind { HTTPS_REQUIRED, TOO_MANY_REDIRECTS, HTTP_ERROR }
    }

    /** Downloads and streams the MeshCore public map node JSON into a [DirectoryIndex]. */
    fun download(
        apiUrl: String = DEFAULT_API_URL,
        onConnection: (HttpURLConnection) -> Unit = {},
    ): DirectoryIndex {
        var cur = URL(apiUrl)
        var redirects = 0
        var conn: HttpURLConnection
        while (true) {
            if (!cur.protocol.equals("https", ignoreCase = true)) {
                throw DownloadException(DownloadException.Kind.HTTPS_REQUIRED)
            }
            conn = (cur.openConnection() as HttpURLConnection).apply {
                instanceFollowRedirects = false
                connectTimeout = CONNECT_TIMEOUT_MS
                readTimeout = READ_TIMEOUT_MS
                setRequestProperty("Accept", "application/json")
                setRequestProperty("Accept-Encoding", "gzip")
                setRequestProperty("User-Agent", "MeshCore-Android-Updater")
            }
            onConnection(conn)
            val code = conn.responseCode
            if (code in 300..399) {
                val loc = conn.getHeaderField("Location")
                conn.disconnect()
                if (loc.isNullOrBlank() || ++redirects > MAX_REDIRECTS) {
                    throw DownloadException(DownloadException.Kind.TOO_MANY_REDIRECTS)
                }
                cur = URL(cur, loc)
                continue
            }
            if (code !in 200..299) {
                conn.disconnect()
                throw DownloadException(DownloadException.Kind.HTTP_ERROR, code)
            }
            break
        }
        try {
            val rawStream: InputStream = conn.inputStream
            val stream = if (conn.contentEncoding?.contains("gzip", ignoreCase = true) == true) {
                GZIPInputStream(rawStream)
            } else {
                rawStream
            }
            val entries = InputStreamReader(stream, Charsets.UTF_8).use { parseJson(it) }
            return DirectoryIndex(entries, System.currentTimeMillis())
        } finally {
            conn.disconnect()
        }
    }

    fun cacheFile(filesDir: File): File = File(filesDir, CACHE_FILE_NAME)

    fun saveCache(filesDir: File, index: DirectoryIndex) {
        val target = cacheFile(filesDir)
        val tmp = File(filesDir, "$CACHE_FILE_NAME.tmp")
        filesDir.mkdirs()
        tmp.bufferedWriter(Charsets.UTF_8).use { w ->
            w.write("# v1\t${index.updatedAtMs}\n")
            for (e in index.entriesList) {
                val cleanName = e.name.replace('\t', ' ').replace('\r', ' ').replace('\n', ' ').trim()
                if (cleanName.isEmpty()) continue
                val latStr = e.lat?.toString() ?: ""
                val lonStr = e.lon?.toString() ?: ""
                w.write("${e.pubKeyHex}\t$cleanName\t$latStr\t$lonStr\n")
            }
        }
        try {
            Files.move(
                tmp.toPath(),
                target.toPath(),
                StandardCopyOption.ATOMIC_MOVE,
                StandardCopyOption.REPLACE_EXISTING,
            )
        } catch (_: Exception) {
            if (!tmp.renameTo(target)) {
                tmp.copyTo(target, overwrite = true)
                tmp.delete()
            }
        }
    }

    fun loadCache(filesDir: File): DirectoryIndex {
        val f = cacheFile(filesDir)
        if (!f.exists()) return DirectoryIndex(emptyList(), 0L)
        var updatedAt = 0L
        val entries = ArrayList<Entry>()
        f.bufferedReader(Charsets.UTF_8).useLines { lines ->
            lines.forEach { line ->
                if (line.startsWith("# v1\t")) {
                    updatedAt = line.removePrefix("# v1\t").trim().toLongOrNull() ?: 0L
                } else if (line.isNotBlank() && !line.startsWith("#")) {
                    val parts = line.split('\t')
                    if (parts.size >= 2) {
                        val key = normalizeHexKey(parts[0])
                        val name = parts[1].trim()
                        if (key != null && name.isNotEmpty()) {
                            val lat = parts.getOrNull(2)?.toDoubleOrNull()
                            val lon = parts.getOrNull(3)?.toDoubleOrNull()
                            val c = validCoords(lat, lon)
                            entries.add(Entry(key, name, c?.first, c?.second))
                        }
                    }
                }
            }
        }
        return DirectoryIndex(entries, updatedAt)
    }

    fun clearCache(filesDir: File) {
        runCatching { cacheFile(filesDir).delete() }
        runCatching { File(filesDir, "$CACHE_FILE_NAME.tmp").delete() }
    }

    /**
     * Streaming JSON parser supporting:
     * 1) `map.meshcore.io/api/v1/nodes?short=1` arrays (`pk`, `n`, `t`, `lat`/`lon` or `p: [lat, lon]`)
     * 2) Wrapper objects `{ "nodes": [...] }` / `{ "repeaters": [...] }`
     * 3) Simple regional maps `{ "<pubkey_hex>": "<name>" }` or `{ "<pubkey_hex>": { "name": ... } }`
     */
    fun parseJson(reader: Reader): List<Entry> {
        val s = JsonScanner(reader)
        if (s.peek() == '\uFEFF'.code) s.next()
        val out = ArrayList<Entry>()
        when (s.peekAfterWs()) {
            '['.code -> parseNodeArray(s, out)
            '{'.code -> {
                s.next() // '{'
                while (true) {
                    when (val c = s.peekAfterWs()) {
                        -1 -> break
                        '}'.code -> {
                            s.next()
                            break
                        }
                        ','.code -> {
                            s.next()
                            continue
                        }
                        '"'.code -> {
                            val key = s.readString()
                            if (s.peekAfterWs() != ':'.code) break
                            s.next() // ':'
                            val valFirst = s.peekAfterWs()
                            val normKey = normalizeHexKey(key)
                            when {
                                (key == "nodes" || key == "repeaters" || key == "data") && valFirst == '['.code -> {
                                    parseNodeArray(s, out)
                                }
                                normKey != null && valFirst == '"'.code -> {
                                    val name = s.readString().trim()
                                    if (name.isNotEmpty()) out.add(Entry(normKey, name))
                                }
                                normKey != null && valFirst == '{'.code -> {
                                    parseNodeObject(s, fallbackKeyHex = normKey)?.let { out.add(it) }
                                }
                                else -> s.skipValue()
                            }
                        }
                        else -> break
                    }
                }
            }
        }
        return out
    }

    private fun parseNodeArray(s: JsonScanner, out: MutableList<Entry>) {
        if (s.peekAfterWs() != '['.code) return
        s.next() // '['
        while (true) {
            when (s.peekAfterWs()) {
                -1 -> break
                ']'.code -> {
                    s.next()
                    break
                }
                ','.code -> {
                    s.next()
                    continue
                }
                '{'.code -> parseNodeObject(s, fallbackKeyHex = null)?.let { out.add(it) }
                else -> s.skipValue()
            }
        }
    }

    private fun parseNodeObject(s: JsonScanner, fallbackKeyHex: String?): Entry? {
        if (s.peekAfterWs() != '{'.code) return null
        s.next() // '{'
        var explicitKey: String? = null
        var idKey: String? = null
        var name: String? = null
        var nodeType: String? = null
        var lat: Double? = null
        var lon: Double? = null

        while (true) {
            when (s.peekAfterWs()) {
                -1 -> break
                '}'.code -> {
                    s.next()
                    break
                }
                ','.code -> {
                    s.next()
                    continue
                }
                '"'.code -> {
                    val k = s.readString()
                    if (s.peekAfterWs() != ':'.code) break
                    s.next() // ':'
                    when (k) {
                        "pk", "public_key", "publicKey", "pubkey", "key" -> {
                            val candidate = s.readScalarOrNull()
                            if (normalizeHexKey(candidate) != null) {
                                explicitKey = candidate
                            }
                        }
                        "id" -> {
                            if (s.peekAfterWs() == '"'.code) {
                                val candidate = s.readString()
                                if (explicitKey == null && normalizeHexKey(candidate) != null) {
                                    idKey = candidate
                                }
                            } else {
                                s.skipValue()
                            }
                        }
                        "n", "adv_name", "name" -> {
                            name = s.readScalarOrNull() ?: name
                        }
                        "t", "type", "role" -> {
                            nodeType = s.readScalarOrNull()?.trim()?.lowercase(Locale.ROOT) ?: nodeType
                        }
                        "lat", "latitude", "adv_lat" -> {
                            lat = s.readDoubleOrNull() ?: lat
                        }
                        "lon", "lng", "longitude", "adv_lon" -> {
                            lon = s.readDoubleOrNull() ?: lon
                        }
                        "p" -> {
                            if (s.peekAfterWs() == '['.code) {
                                parseCoordsPairArray(s)?.let { (la, lo) ->
                                    lat = la
                                    lon = lo
                                }
                            } else {
                                s.skipValue()
                            }
                        }
                        "coords", "location" -> {
                            if (s.peekAfterWs() == '{'.code) {
                                parseCoordsObject(s)?.let { (la, lo) ->
                                    lat = la
                                    lon = lo
                                }
                            } else {
                                s.skipValue()
                            }
                        }
                        else -> s.skipValue()
                    }
                }
                else -> break
            }
        }

        if (nodeType != null && nodeType != "2" && nodeType != "repeater") return null
        val normKey = normalizeHexKey(explicitKey ?: fallbackKeyHex ?: idKey) ?: return null
        val cleanName = name?.trim()?.takeIf { it.isNotEmpty() } ?: return null
        val coords = validCoords(lat, lon)
        return Entry(normKey, cleanName, coords?.first, coords?.second)
    }

    private fun parseCoordsPairArray(s: JsonScanner): Pair<Double, Double>? {
        if (s.peekAfterWs() != '['.code) return null
        s.next()
        var lat: Double? = null
        var lon: Double? = null
        var idx = 0
        while (true) {
            when (s.peekAfterWs()) {
                -1 -> break
                ']'.code -> {
                    s.next()
                    break
                }
                ','.code -> {
                    s.next()
                    continue
                }
                '}'.code, ':'.code -> break // malformed: cannot make progress here
                else -> {
                    val v = s.readDoubleOrNull()
                    if (idx == 0) lat = v else if (idx == 1) lon = v
                    idx++
                }
            }
        }
        return validCoords(lat, lon)
    }

    private fun parseCoordsObject(s: JsonScanner): Pair<Double, Double>? {
        if (s.peekAfterWs() != '{'.code) return null
        s.next()
        var lat: Double? = null
        var lon: Double? = null
        while (true) {
            when (s.peekAfterWs()) {
                -1 -> break
                '}'.code -> {
                    s.next()
                    break
                }
                ','.code -> {
                    s.next()
                    continue
                }
                '"'.code -> {
                    val k = s.readString()
                    if (s.peekAfterWs() != ':'.code) break
                    s.next()
                    when (k) {
                        "lat", "latitude" -> lat = s.readDoubleOrNull() ?: lat
                        "lon", "lng", "longitude" -> lon = s.readDoubleOrNull() ?: lon
                        else -> s.skipValue()
                    }
                }
                else -> break
            }
        }
        return validCoords(lat, lon)
    }

    private class JsonScanner(reader: Reader) {
        private val r = if (reader is BufferedReader) reader else BufferedReader(reader, 16 * 1024)
        private var lookahead: Int = -2

        fun peek(): Int {
            if (lookahead == -2) lookahead = r.read()
            return lookahead
        }

        fun next(): Int {
            val c = peek()
            lookahead = -2
            return c
        }

        fun peekAfterWs(): Int {
            while (true) {
                val c = peek()
                if (c == ' '.code || c == '\n'.code || c == '\r'.code || c == '\t'.code) {
                    next()
                } else {
                    return c
                }
            }
        }

        fun readString(): String {
            if (peekAfterWs() != '"'.code) return ""
            next() // opening quote
            val sb = StringBuilder()
            while (true) {
                val c = next()
                if (c == -1 || c == '"'.code) break
                if (c == '\\'.code) {
                    when (val esc = next()) {
                        -1 -> break
                        '"'.code -> sb.append('"')
                        '\\'.code -> sb.append('\\')
                        '/'.code -> sb.append('/')
                        'b'.code -> sb.append('\b')
                        'f'.code -> sb.append('\u000C')
                        'n'.code -> sb.append('\n')
                        'r'.code -> sb.append('\r')
                        't'.code -> sb.append('\t')
                        'u'.code -> {
                            var code = 0
                            var ok = true
                            for (i in 0 until 4) {
                                val h = next()
                                val d = when (h) {
                                    in '0'.code..'9'.code -> h - '0'.code
                                    in 'a'.code..'f'.code -> h - 'a'.code + 10
                                    in 'A'.code..'F'.code -> h - 'A'.code + 10
                                    else -> { ok = false; 0 }
                                }
                                if (!ok) break
                                code = (code shl 4) or d
                            }
                            if (ok) sb.append(code.toChar())
                        }
                        else -> sb.append(esc.toChar())
                    }
                } else {
                    sb.append(c.toChar())
                }
            }
            return sb.toString()
        }

        fun readLiteral(): String {
            peekAfterWs()
            val sb = StringBuilder()
            while (true) {
                val c = peek()
                if (c == -1 || c == ' '.code || c == '\n'.code || c == '\r'.code || c == '\t'.code ||
                    c == ','.code || c == '}'.code || c == ']'.code || c == ':'.code
                ) {
                    break
                }
                sb.append(next().toChar())
            }
            return sb.toString()
        }

        fun readScalarOrNull(): String? {
            return when (peekAfterWs()) {
                '"'.code -> readString()
                '{'.code, '['.code -> { skipValue(); null }
                -1 -> null
                else -> readLiteral().takeIf { it != "null" && it.isNotEmpty() }
            }
        }

        fun readDoubleOrNull(): Double? {
            val s = readScalarOrNull() ?: return null
            return s.toDoubleOrNull()
        }

        fun skipValue() {
            when (peekAfterWs()) {
                -1 -> return
                '"'.code -> readString()
                '{'.code -> {
                    next()
                    var depth = 1
                    while (depth > 0) {
                        when (next()) {
                            -1 -> return
                            '"'.code -> skipRestOfStringAfterQuote()
                            '{'.code -> depth++
                            '}'.code -> depth--
                        }
                    }
                }
                '['.code -> {
                    next()
                    var depth = 1
                    while (depth > 0) {
                        when (next()) {
                            -1 -> return
                            '"'.code -> skipRestOfStringAfterQuote()
                            '['.code -> depth++
                            ']'.code -> depth--
                        }
                    }
                }
                else -> {
                    // Always make progress: a stray '}' / ':' would otherwise yield an empty literal.
                    if (readLiteral().isEmpty()) next()
                }
            }
        }

        private fun skipRestOfStringAfterQuote() {
            while (true) {
                val c = next()
                if (c == -1 || c == '"'.code) break
                if (c == '\\'.code) next()
            }
        }
    }
}
