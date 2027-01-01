package io.github.n3tk0.loraota.tools

import java.util.Locale

/**
 * A repeater out of direct range, for the 'Far' part of the nearby search: the zero-hop discover request is never
 * forwarded, so these come from what the app already knows (a repeater's neighbour list, the companion's contacts
 * with a path, the repeater directory).
 */
data class FarRepeater(
    /** Full 64-hex key when known, else the longest prefix we have. */
    val keyHex: String,
    val name: String,
    /** The repeater that heard it as a neighbour (the best one we can reach), and how well. */
    val viaKeyHex: String? = null,
    val viaName: String? = null,
    val snrDb: Float? = null,
    /** The via repeater is in contacts with a known path: adding gives a path, not flood. */
    val viaReachable: Boolean = false,
    val distanceKm: Double? = null,
    /** Its contact on the companion (null: not in contacts) and that contact's hops (null: flood). */
    val contactKeyHex: String? = null,
    val contactHops: Int? = null,
) {
    val hasFullKey: Boolean get() = keyHex.length == 64
    val inContacts: Boolean get() = contactKeyHex != null
    val shortId: String get() = keyHex.take(8).uppercase(Locale.ROOT)
}

object FarRepeaters {
    /** A contact as the list needs it. */
    data class KnownContact(
        val keyHex: String,
        val name: String,
        val hops: Int?,
        val coords: Pair<Double, Double>?,
    )

    /** Directory entries further than this from the reference are left out; at most [MAX_DIRECTORY] of them. */
    const val MAX_DIRECTORY = 40

    private fun norm(k: String) = k.trim().lowercase(Locale.ROOT)

    private fun same(a: String, b: String): Boolean =
        a == b || (minOf(a.length, b.length) >= 8 && (a.startsWith(b) || b.startsWith(a)))

    private class Acc(var key: String) {
        var name: String? = null
        var viaKey: String? = null
        var viaName: String? = null
        var viaReachable = false
        var snr: Float? = null
        var coords: Pair<Double, Double>? = null
        var contactKey: String? = null
        var contactHops: Int? = null
        fun takeKey(k: String) { if (k.length > key.length && k.startsWith(key)) key = k }
    }

    /**
     * Builds the list, sorted: neighbours of a reachable repeater by SNR (best first), then by distance from [self]
     * (when both places are known), then the rest by name. [exclude] holds the keys already shown as nearby, and the
     * companion's zero-hop contacts are left out too (they are in direct range).
     */
    fun build(
        contacts: List<KnownContact>,
        observed: Map<String, List<NeighborEntry>>,
        directory: List<MapDirectory.Entry>,
        names: Map<String, String>,
        exclude: Collection<String>,
        self: Pair<Double, Double>?,
        reference: Pair<Double, Double>?,
    ): List<FarRepeater> {
        val excl = exclude.map(::norm).filter { it.length >= 8 }.toMutableList()
        for (c in contacts) if (c.hops == 0) excl.add(norm(c.keyHex))
        val byContact = contacts.associateBy { norm(it.keyHex) }
        fun contactOf(k: String): KnownContact? = byContact[k] ?: contacts.firstOrNull { same(norm(it.keyHex), k) }
        val accs = ArrayList<Acc>()
        fun accFor(k: String): Acc? {
            if (k.length < 8 || excl.any { same(it, k) }) return null
            accs.firstOrNull { same(it.key, k) }?.let { it.takeKey(k); return it }
            return Acc(k).also { accs.add(it) }
        }

        for ((viaRaw, list) in observed) {
            val via = norm(viaRaw)
            val viaContact = contactOf(via)
            val reachable = viaContact != null && viaContact.hops != null
            for (n in list) {
                val k = norm(n.pubKeyHex ?: n.prefixHex)
                if (same(k, via)) continue
                val a = accFor(k) ?: continue
                if (a.name == null) n.resolvedName?.takeIf { it.isNotBlank() }?.let { a.name = it }
                // a repeater we can reach beats one we cannot; then the better SNR
                val better = a.viaKey == null || (reachable && !a.viaReachable) ||
                    (reachable == a.viaReachable && (a.snr ?: -99f) < n.snrDb)
                if (better) {
                    a.viaKey = via
                    a.viaName = viaContact?.name?.takeIf { it.isNotBlank() } ?: names[via]
                    a.viaReachable = reachable
                    a.snr = n.snrDb
                }
            }
        }
        for (c in contacts) {
            if (c.hops == 0) continue
            val a = accFor(norm(c.keyHex)) ?: continue
            a.contactKey = norm(c.keyHex)
            a.contactHops = c.hops
            if (c.name.isNotBlank()) a.name = c.name
            if (c.coords != null) a.coords = c.coords
        }
        // contacts and neighbours we already have: their place from the directory
        for (a in accs) {
            if (a.coords != null) continue
            directory.firstOrNull { same(norm(it.pubKeyHex), a.key) }?.let { e ->
                val la = e.lat
                val lo = e.lon
                if (la != null && lo != null) a.coords = la to lo
                if (a.name == null && e.name.isNotBlank()) a.name = e.name
            }
        }
        val ref = reference ?: self
        if (ref != null) {
            val near = directory.mapNotNull { e ->
                val lat = e.lat ?: return@mapNotNull null
                val lon = e.lon ?: return@mapNotNull null
                val d = MeshGeoTopology.distanceAndBearing(ref.first, ref.second, lat, lon)?.distanceKm ?: return@mapNotNull null
                if (d > MapDirectory.MAX_REGIONAL_KM) null else Triple(e, lat to lon, d)
            }.sortedBy { it.third }
            var added = 0
            for ((e, ll, _) in near) {
                if (added >= MAX_DIRECTORY) break
                val k = norm(e.pubKeyHex)
                if (accs.any { same(it.key, k) }) continue
                val a = accFor(k) ?: continue
                a.name = e.name.takeIf { it.isNotBlank() }
                a.coords = ll
                added++
            }
        }

        val out = accs.map { a ->
            val dist = if (self != null && a.coords != null) {
                MeshGeoTopology.distanceAndBearing(self.first, self.second, a.coords!!.first, a.coords!!.second)?.distanceKm
            } else null
            FarRepeater(
                keyHex = a.key,
                name = a.name ?: names[a.key] ?: names.entries.firstOrNull { same(norm(it.key), a.key) }?.value
                    ?: a.key.take(8).uppercase(Locale.ROOT),
                viaKeyHex = a.viaKey,
                viaName = a.viaName,
                snrDb = a.snr,
                viaReachable = a.viaReachable,
                distanceKm = dist,
                contactKeyHex = a.contactKey,
                contactHops = a.contactHops,
            )
        }
        // a neighbour of a repeater we can reach first (it gets a path), then the better SNR
        val withSnr = out.filter { it.snrDb != null }
            .sortedWith(compareByDescending<FarRepeater> { it.viaReachable }.thenByDescending { it.snrDb })
        val withDist = out.filter { it.snrDb == null && it.distanceKm != null }.sortedBy { it.distanceKm }
        val rest = out.filter { it.snrDb == null && it.distanceKm == null }.sortedBy { it.name.lowercase(Locale.ROOT) }
        return withSnr + withDist + rest
    }

    /**
     * The path to a neighbour of [viaHops] (the via repeater's own path, empty = direct): that path plus the via's
     * hash. Null when the result would be longer than [maxHops].
     */
    fun pathVia(viaHops: List<ByteArray>, viaKey: ByteArray, hashSize: Int, maxHops: Int): List<ByteArray>? {
        if (viaKey.size < hashSize) return null
        val hops = viaHops + listOf(viaKey.copyOf(hashSize))
        return if (hops.size > maxHops) null else hops
    }
}
