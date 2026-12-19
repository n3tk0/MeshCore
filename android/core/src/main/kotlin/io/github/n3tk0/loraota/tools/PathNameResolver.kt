package io.github.n3tk0.loraota.tools

import java.util.Locale

/**
 * Resolves repeater hop prefixes and neighbor IDs to human-readable node names without airtime,
 * prioritizing real repeaters (`type == 2`) over chat contacts, disambiguating 1-byte hop hashes
 * via the repeater neighbor graph (`observedNeighbors`), and never guessing when ambiguous.
 */
object PathNameResolver {

    private fun keysMatch(a: String, b: String): Boolean {
        val la = a.lowercase(Locale.ROOT)
        val lb = b.lowercase(Locale.ROOT)
        if (la.isEmpty() || lb.isEmpty()) return false
        if (la == lb) return true
        val min = minOf(la.length, lb.length)
        return min >= 8 && (la.startsWith(lb) || lb.startsWith(la))
    }

    private fun matchesPrefix(candidateKeyLow: String, prefixLow: String): Boolean {
        if (candidateKeyLow.startsWith(prefixLow)) return true
        return candidateKeyLow.length >= 8 && prefixLow.startsWith(candidateKeyLow)
    }

    /** Display form for a name whose hop hash cannot be tied to one repeater for sure. */
    fun markAmbiguous(name: String, hex: String): String =
        "${name.trim()}? (${hex.trim().uppercase(Locale.ROOT)})"

    private fun normalizePool(pool: Map<String, String>): Map<String, String> {
        if (pool.isEmpty()) return emptyMap()
        val out = LinkedHashMap<String, String>(pool.size)
        for ((k, v) in pool) {
            val lk = k.trim().lowercase(Locale.ROOT)
            val tv = v.trim()
            if (lk.isNotEmpty() && tv.isNotEmpty()) out[lk] = tv
        }
        return out
    }

    /**
     * Resolves a single short hop hash or neighbor key prefix:
     * 1. Unique non-blank name among known repeaters (`repeatersByKey`). If >= 2 repeaters collide,
     *    returns uppercase hex rather than guessing or falling back to a chat user.
     * 2. Unique non-blank name among other non-chat devices (`knownDevicesByKey`).
     * 3. Optional [fallbackLookup] (e.g., offline public map directory).
     * 4. Uppercase hex fallback.
     */
    fun resolveSingle(
        prefixHex: String,
        repeatersByKey: Map<String, String>,
        knownDevicesByKey: Map<String, String> = emptyMap(),
        ambiguityCheck: ((prefixHex: String, matchedKeyHex: String?) -> Boolean)? = null,
        fallbackLookup: ((String) -> String?)? = null,
    ): String {
        val p = prefixHex.trim().lowercase(Locale.ROOT)
        if (p.isEmpty()) return ""

        fun poolHit(pool: Map<String, String>): String? {
            pool[p]?.let { return it }
            val hits = pool.entries.filter { (k, _) -> matchesPrefix(k, p) }
            val names = hits.map { it.value }.distinct()
            if (names.size == 1) {
                val name = names[0]
                val key = hits.firstOrNull()?.key
                return if (p.length < 16 && ambiguityCheck?.invoke(p, key) == true) markAmbiguous(name, p) else name
            }
            if (names.size > 1) return p.uppercase(Locale.ROOT)
            return null
        }

        val repNorm = normalizePool(repeatersByKey)
        poolHit(repNorm)?.let { return it }

        val devNorm = normalizePool(knownDevicesByKey)
        poolHit(devNorm)?.let { return it }

        return fallbackLookup?.invoke(p)?.takeIf { it.isNotBlank() } ?: p.uppercase(Locale.ROOT)
    }

    /**
     * Resolves an ordered sequence of repeater hops from our companion toward [targetKeyHex],
     * using [observedNeighbors] (hearing graph) and [companionDirectKeys] (0-hop neighbors) to
     * disambiguate 1-byte / 2-byte hop collisions along the chain.
     */
    fun resolveRoute(
        hops: List<ByteArray>,
        targetKeyHex: String?,
        observedNeighbors: Map<String, List<NeighborEntry>>,
        repeatersByKey: Map<String, String>,
        knownDevicesByKey: Map<String, String> = emptyMap(),
        companionDirectKeys: Set<String> = emptySet(),
        ambiguityCheck: ((prefixHex: String, matchedKeyHex: String?) -> Boolean)? = null,
        fallbackLookup: ((String) -> String?)? = null,
    ): List<String> {
        if (hops.isEmpty()) return emptyList()

        val repNorm = normalizePool(repeatersByKey)
        val devNorm = normalizePool(knownDevicesByKey)
        val directNorm = companionDirectKeys.map { it.trim().lowercase(Locale.ROOT) }.filter { it.isNotEmpty() }.toSet()
        val obsNorm = LinkedHashMap<String, List<NeighborEntry>>(observedNeighbors.size)
        val obsNeighborNames = LinkedHashMap<String, String>()
        val rawPoolKeys = LinkedHashSet<String>(repNorm.keys)

        for ((rawObs, entries) in observedNeighbors) {
            val obsKey = rawObs.trim().lowercase(Locale.ROOT)
            if (obsKey.isEmpty()) continue
            obsNorm[obsKey] = entries
            rawPoolKeys.add(obsKey)
            for (n in entries) {
                val nKey = (n.pubKeyHex ?: n.prefixHex).trim().lowercase(Locale.ROOT)
                if (nKey.length >= 8) {
                    rawPoolKeys.add(nKey)
                    val rn = n.resolvedName?.trim()
                    if (!rn.isNullOrEmpty() && !rn.equals(n.prefixHex, ignoreCase = true) && nKey !in obsNeighborNames) {
                        obsNeighborNames[nKey] = rn
                    }
                }
            }
        }

        // Deduplicate keys that refer to the same repeater (full 64-hex key subsumes its 8-hex prefix).
        val fullOrLongKeys = rawPoolKeys.filter { it.length >= 16 }.distinct()
        val shortOnlyKeys = rawPoolKeys.filter { it.length in 8..15 }.distinct()
            .filter { s -> fullOrLongKeys.none { it.startsWith(s) } }
        val canonicalKeys = (fullOrLongKeys + shortOnlyKeys).distinct()

        fun entriesForObserver(nodeKey: String): List<NeighborEntry> {
            val exact = obsNorm[nodeKey]
            if (exact != null) return exact
            return obsNorm.entries.filter { (ok, _) -> keysMatch(ok, nodeKey) }.flatMap { it.value }
        }

        fun hears(observerKey: String, peerKey: String): Boolean {
            val list = entriesForObserver(observerKey)
            if (list.isEmpty()) return false
            return list.any { n ->
                val nk = (n.pubKeyHex ?: n.prefixHex).trim().lowercase(Locale.ROOT)
                keysMatch(nk, peerKey)
            }
        }

        fun areNeighbors(keyA: String, keyB: String): Boolean {
            if (keysMatch(keyA, keyB)) return false
            return hears(keyA, keyB) || hears(keyB, keyA)
        }

        fun lookupPool(pool: Map<String, String>, key: String): String? {
            pool[key]?.let { return it }
            return pool.entries.filter { (rk, _) -> keysMatch(rk, key) }.map { it.value }.distinct().singleOrNull()
        }

        fun nameForKey(key: String): String? =
            lookupPool(repNorm, key) ?: lookupPool(devNorm, key) ?: lookupPool(obsNeighborNames, key)

        val hopHexes = hops.map { ManualRoutes.hex(it).lowercase(Locale.ROOT) }
        val candidates = Array(hopHexes.size) { i ->
            val h = hopHexes[i]
            if (h.isEmpty()) emptyList()
            else canonicalKeys.filter { it.startsWith(h) }
        }

        // Iterative forward + backward neighbor-graph constraint narrowing
        repeat(2) {
            for (i in candidates.indices) {
                val cur = candidates[i]
                if (cur.size <= 1) continue
                if (i == 0 && directNorm.isNotEmpty()) {
                    val narrowed = cur.filter { c -> directNorm.any { d -> keysMatch(c, d) } }
                    if (narrowed.isNotEmpty()) candidates[0] = narrowed
                }
                if (i > 0 && candidates[i].size > 1 && candidates[i - 1].isNotEmpty()) {
                    val prev = candidates[i - 1]
                    val narrowed = candidates[i].filter { c -> prev.any { p -> areNeighbors(p, c) } }
                    if (narrowed.isNotEmpty()) candidates[i] = narrowed
                }
            }
            for (i in candidates.indices.reversed()) {
                val cur = candidates[i]
                if (cur.size <= 1) continue
                val nextSet = when {
                    i == candidates.lastIndex -> {
                        val tk = targetKeyHex?.trim()?.lowercase(Locale.ROOT)
                        if (!tk.isNullOrEmpty()) listOf(tk) else emptyList()
                    }
                    else -> candidates[i + 1]
                }
                if (nextSet.isNotEmpty()) {
                    val narrowed = cur.filter { c -> nextSet.any { n -> areNeighbors(c, n) } }
                    if (narrowed.isNotEmpty()) candidates[i] = narrowed
                }
            }
        }

        return hopHexes.indices.map { i ->
            val h = hopHexes[i]
            val cands = candidates[i]
            when {
                h.isEmpty() -> ""
                cands.isEmpty() -> resolveSingle(h, repNorm, devNorm, ambiguityCheck, fallbackLookup)
                cands.size == 1 -> {
                    val k = cands[0]
                    nameForKey(k)
                        ?: fallbackLookup?.invoke(k)?.takeIf { it.isNotBlank() }
                        ?: h.uppercase(Locale.ROOT)
                }
                else -> {
                    val names = cands.mapNotNull { k ->
                        nameForKey(k) ?: fallbackLookup?.invoke(k)?.takeIf { it.isNotBlank() }
                    }.distinct()
                    if (names.size == 1 && cands.all { k ->
                            (nameForKey(k) ?: fallbackLookup?.invoke(k)) == names[0]
                        }
                    ) {
                        names[0]
                    } else {
                        h.uppercase(Locale.ROOT)
                    }
                }
            }
        }
    }

    /** True when the resolved display string is still blank or just the raw hex hash. */
    fun isUnresolved(displayName: String, rawHex: String): Boolean {
        val d = displayName.trim()
        val r = rawHex.trim()
        return d.isEmpty() || d.equals(r, ignoreCase = true)
    }
}
