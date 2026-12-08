package io.github.n3tk0.loraota.tools

import java.util.Locale

data class CandidateNode(
    val keyHex: String,
    val name: String,
    val coords: Pair<Double, Double>? = null,
    val directInSnrDb: Float? = null,
)

data class NextHopSuggestion(
    val keyHex: String,
    val name: String,
    val snrDb: Float? = null,
    val secsAgo: Long? = null,
    val distanceKm: Double? = null,
    val cardinal: String? = null,
    val isDirectOrNeighbor: Boolean = false,
)

data class SuggestedRoute(
    val hopKeys: List<String>,
    val hopNames: List<String>,
    val worstSnrDb: Float?,
    val totalDistanceKm: Double?,
)

/**
 * Pure route-planning logic for the Interactive Set Path builder:
 * - Disambiguates short hop hashes along a draft path via neighbor-graph constraints
 * - Ranks next-hop repeater candidates by link SNR, direct/neighbor status, and distance
 * - Searches zero-airtime multi-hop repeater paths from direct nodes to the target
 */
object RoutePlanner {

    private fun keysMatch(a: String, b: String): Boolean {
        if (a.isEmpty() || b.isEmpty()) return false
        if (a == b) return true
        val min = minOf(a.length, b.length)
        return min >= 8 && (a.startsWith(b) || b.startsWith(a))
    }

    private fun matchesShortOrFull(candidateKeyLow: String, hopHexLow: String): Boolean {
        if (candidateKeyLow.isEmpty() || hopHexLow.isEmpty()) return false
        if (candidateKeyLow.startsWith(hopHexLow)) return true
        return candidateKeyLow.length >= 8 && hopHexLow.startsWith(candidateKeyLow)
    }

    private fun normalizeCandidates(candidates: List<CandidateNode>): List<CandidateNode> {
        if (candidates.isEmpty()) return emptyList()
        val byKey = LinkedHashMap<String, CandidateNode>(candidates.size)
        for (c in candidates) {
            val k = c.keyHex.trim().lowercase(Locale.ROOT)
            if (k.isEmpty()) continue
            val prev = byKey[k]
            if (prev == null) {
                byKey[k] = c.copy(keyHex = k)
            } else {
                byKey[k] = CandidateNode(
                    keyHex = k,
                    name = prev.name.ifBlank { c.name },
                    coords = prev.coords ?: c.coords,
                    directInSnrDb = prev.directInSnrDb ?: c.directInSnrDb,
                )
            }
        }
        return byKey.values.toList()
    }

    private fun resolveUniqueInPool(rawKey: String, pool: List<String>, poolSet: Set<String>): String? {
        val q = rawKey.trim().lowercase(Locale.ROOT)
        if (q.isEmpty()) return null
        if (q in poolSet) return q
        if (q.length < 8) return null
        return pool.filter { keysMatch(it, q) }.singleOrNull()
    }

    private fun buildDirectedObservations(
        observedNeighbors: Map<String, List<NeighborEntry>>,
        pool: List<String>,
        poolSet: Set<String>,
    ): Map<Pair<String, String>, NeighborEntry> {
        val directed = LinkedHashMap<Pair<String, String>, NeighborEntry>()
        for ((rawObs, entries) in observedNeighbors) {
            val obsKey = resolveUniqueInPool(rawObs, pool, poolSet) ?: continue
            for (n in entries) {
                val peerRaw = n.pubKeyHex ?: n.prefixHex
                val peerKey = resolveUniqueInPool(peerRaw, pool, poolSet) ?: continue
                if (obsKey == peerKey) continue
                val edge = obsKey to peerKey
                val prev = directed[edge]
                if (prev == null || n.secsAgo < prev.secsAgo) {
                    directed[edge] = n
                }
            }
        }
        return directed
    }

    private fun legDistanceKm(a: Pair<Double, Double>?, b: Pair<Double, Double>?): Double? {
        if (a == null || b == null) return null
        return MeshGeoTopology.distanceAndBearing(a.first, a.second, b.first, b.second)?.distanceKm
    }

    private fun displayName(node: CandidateNode): String =
        node.name.trim().ifEmpty { node.keyHex.take(8).uppercase(Locale.ROOT) }

    fun resolveHopNodeKeys(
        hopHexes: List<String>,
        targetKeyHex: String?,
        candidates: List<CandidateNode>,
        companionDirectKeys: Set<String>,
        observedNeighbors: Map<String, List<NeighborEntry>>,
    ): List<String?> {
        if (hopHexes.isEmpty()) return emptyList()
        val normCandidates = normalizeCandidates(candidates)
        val candidateKeys = normCandidates.map { it.keyHex }
        val candidateKeySet = candidateKeys.toHashSet()
        val targetNorm = targetKeyHex?.trim()?.lowercase(Locale.ROOT)?.takeIf { it.isNotEmpty() }
        val resolvedTarget = targetNorm?.let { resolveUniqueInPool(it, candidateKeys, candidateKeySet) ?: it }
        val pool = if (resolvedTarget != null && resolvedTarget !in candidateKeySet) candidateKeys + resolvedTarget else candidateKeys
        val poolSet = pool.toHashSet()

        val directKeys = LinkedHashSet<String>()
        for (raw in companionDirectKeys) {
            val resolved = resolveUniqueInPool(raw, candidateKeys, candidateKeySet)
            if (resolved != null) directKeys.add(resolved)
            else raw.trim().lowercase(Locale.ROOT).takeIf { it.isNotEmpty() }?.let { directKeys.add(it) }
        }
        for (c in normCandidates) {
            if (c.directInSnrDb != null) directKeys.add(c.keyHex)
        }

        val directedObs = buildDirectedObservations(observedNeighbors, pool, poolSet)
        fun areNeighbors(a: String, b: String): Boolean {
            if (keysMatch(a, b)) return false
            return (a to b) in directedObs || (b to a) in directedObs
        }

        val hopNorms = hopHexes.map { it.trim().lowercase(Locale.ROOT) }
        val slots = Array(hopNorms.size) { i ->
            val h = hopNorms[i]
            if (h.isEmpty()) emptyList()
            else if (h in candidateKeySet) listOf(h)
            else candidateKeys.filter { matchesShortOrFull(it, h) }
        }

        val maxIters = maxOf(2, hopNorms.size + 1)
        for (iter in 0 until maxIters) {
            var changed = false
            for (i in slots.indices) {
                val cur = slots[i]
                if (cur.size <= 1) continue
                if (i == 0 && directKeys.isNotEmpty()) {
                    val narrowed = cur.filter { c -> directKeys.any { d -> keysMatch(c, d) } }
                    if (narrowed.isNotEmpty() && narrowed.size < cur.size) {
                        slots[0] = narrowed
                        changed = true
                    }
                }
                if (i > 0 && slots[i].size > 1 && slots[i - 1].isNotEmpty()) {
                    val prev = slots[i - 1]
                    val narrowed = slots[i].filter { c -> prev.any { p -> areNeighbors(p, c) } }
                    if (narrowed.isNotEmpty() && narrowed.size < slots[i].size) {
                        slots[i] = narrowed
                        changed = true
                    }
                }
            }
            for (i in slots.indices.reversed()) {
                val cur = slots[i]
                if (cur.size <= 1) continue
                val nextSet = when (i) {
                    slots.lastIndex -> listOfNotNull(resolvedTarget)
                    else -> slots[i + 1]
                }
                if (nextSet.isNotEmpty()) {
                    val narrowed = cur.filter { c -> nextSet.any { n -> areNeighbors(c, n) } }
                    if (narrowed.isNotEmpty() && narrowed.size < cur.size) {
                        slots[i] = narrowed
                        changed = true
                    }
                }
            }
            if (!changed) break
        }

        return slots.map { cands -> if (cands.size == 1) cands[0] else null }
    }

    fun rankNextHops(
        currentHopHexes: List<String>,
        targetKeyHex: String,
        candidates: List<CandidateNode>,
        companionDirectKeys: Set<String>,
        observedNeighbors: Map<String, List<NeighborEntry>>,
        companionCoords: Pair<Double, Double>? = null,
    ): List<NextHopSuggestion> {
        val normCandidates = normalizeCandidates(candidates)
        if (normCandidates.isEmpty()) return emptyList()

        val targetNorm = targetKeyHex.trim().lowercase(Locale.ROOT)
        val candidateKeys = normCandidates.map { it.keyHex }
        val candidateKeySet = candidateKeys.toHashSet()
        val resolvedTarget = targetNorm.takeIf { it.isNotEmpty() }?.let { resolveUniqueInPool(it, candidateKeys, candidateKeySet) ?: it }
        val pool = if (resolvedTarget != null && resolvedTarget !in candidateKeySet) candidateKeys + resolvedTarget else candidateKeys
        val poolSet = pool.toHashSet()

        val directNorm = companionDirectKeys.map { it.trim().lowercase(Locale.ROOT) }.filter { it.isNotEmpty() }.toSet()

        val hopNorms = currentHopHexes.map { it.trim().lowercase(Locale.ROOT) }
        val resolvedCurrent = if (hopNorms.isEmpty()) {
            emptyList()
        } else {
            resolveHopNodeKeys(hopNorms, null, normCandidates, companionDirectKeys, observedNeighbors)
        }

        val lastHopKey = resolvedCurrent.lastOrNull()
        val anchorCoords = if (hopNorms.isEmpty()) {
            companionCoords
        } else {
            lastHopKey?.let { lk -> normCandidates.firstOrNull { keysMatch(it.keyHex, lk) }?.coords }
        }
        val directedObs = if (lastHopKey != null) {
            buildDirectedObservations(observedNeighbors, pool, poolSet)
        } else {
            emptyMap()
        }

        val suggestions = ArrayList<NextHopSuggestion>(normCandidates.size)
        for (c in normCandidates) {
            if (targetNorm.isNotEmpty() && keysMatch(c.keyHex, targetNorm)) continue
            var alreadyUsed = false
            for (i in hopNorms.indices) {
                val r = resolvedCurrent[i]
                if (r != null) {
                    if (keysMatch(c.keyHex, r)) {
                        alreadyUsed = true
                        break
                    }
                } else {
                    val h = hopNorms[i]
                    if (h.isNotEmpty() && matchesShortOrFull(c.keyHex, h)) {
                        alreadyUsed = true
                        break
                    }
                }
            }
            if (alreadyUsed) continue

            val geo = if (anchorCoords != null && c.coords != null) {
                MeshGeoTopology.distanceAndBearing(anchorCoords.first, anchorCoords.second, c.coords.first, c.coords.second)
            } else {
                null
            }

            if (hopNorms.isEmpty()) {
                val isDirect = directNorm.any { keysMatch(c.keyHex, it) } || c.directInSnrDb != null
                suggestions.add(
                    NextHopSuggestion(
                        keyHex = c.keyHex,
                        name = displayName(c),
                        snrDb = c.directInSnrDb,
                        secsAgo = null,
                        distanceKm = geo?.distanceKm,
                        cardinal = geo?.cardinal,
                        isDirectOrNeighbor = isDirect,
                    ),
                )
            } else if (lastHopKey != null) {
                val obsA = directedObs[lastHopKey to c.keyHex]
                val obsB = directedObs[c.keyHex to lastHopKey]
                val both = listOfNotNull(obsA, obsB)
                suggestions.add(
                    NextHopSuggestion(
                        keyHex = c.keyHex,
                        name = displayName(c),
                        snrDb = both.minOfOrNull { it.snrDb },
                        secsAgo = both.minOfOrNull { it.secsAgo },
                        distanceKm = geo?.distanceKm,
                        cardinal = geo?.cardinal,
                        isDirectOrNeighbor = both.isNotEmpty(),
                    ),
                )
            } else {
                suggestions.add(
                    NextHopSuggestion(
                        keyHex = c.keyHex,
                        name = displayName(c),
                        snrDb = null,
                        secsAgo = null,
                        distanceKm = null,
                        cardinal = null,
                        isDirectOrNeighbor = false,
                    ),
                )
            }
        }

        return suggestions.sortedWith(
            compareByDescending<NextHopSuggestion> { it.isDirectOrNeighbor }
                .thenByDescending { it.snrDb != null }
                .thenByDescending { it.snrDb ?: Float.NEGATIVE_INFINITY }
                .thenByDescending { it.distanceKm != null }
                .thenBy { it.distanceKm ?: Double.POSITIVE_INFINITY }
                .thenBy { it.name.lowercase(Locale.ROOT) },
        )
    }

    fun suggestRoutes(
        targetKeyHex: String,
        candidates: List<CandidateNode>,
        companionDirectKeys: Set<String>,
        observedNeighbors: Map<String, List<NeighborEntry>>,
        companionCoords: Pair<Double, Double>? = null,
        targetCoords: Pair<Double, Double>? = null,
        maxHops: Int = 4,
        maxResults: Int = 2,
    ): List<SuggestedRoute> {
        val targetNorm = targetKeyHex.trim().lowercase(Locale.ROOT)
        if (targetNorm.isEmpty() || maxHops <= 0 || maxResults <= 0) return emptyList()

        val normCandidates = normalizeCandidates(candidates)
        if (normCandidates.isEmpty()) return emptyList()

        val resolvedTargetCoords = targetCoords
            ?: normCandidates.firstOrNull { keysMatch(it.keyHex, targetNorm) }?.coords

        val hopCandidates = normCandidates.filterNot { keysMatch(it.keyHex, targetNorm) }
        if (hopCandidates.isEmpty()) return emptyList()

        val candByKey = hopCandidates.associateBy { it.keyHex }
        val pool = hopCandidates.map { it.keyHex } + targetNorm
        val poolSet = pool.toHashSet()

        val directNorm = companionDirectKeys.map { it.trim().lowercase(Locale.ROOT) }.filter { it.isNotEmpty() }.toSet()
        val startNodes = hopCandidates.filter { c ->
            c.directInSnrDb != null || directNorm.any { keysMatch(c.keyHex, it) }
        }
        if (startNodes.isEmpty()) return emptyList()

        val directedObs = buildDirectedObservations(observedNeighbors, pool, poolSet)
        val unorderedPairs = LinkedHashSet<Pair<String, String>>()
        for ((a, b) in directedObs.keys) {
            if (a == b) continue
            unorderedPairs.add(if (a < b) a to b else b to a)
        }

        data class NeighborLink(val peerKey: String, val snrDb: Float)

        val adj = LinkedHashMap<String, MutableList<NeighborLink>>()
        for ((a, b) in unorderedPairs) {
            val snr = listOfNotNull(directedObs[a to b]?.snrDb, directedObs[b to a]?.snrDb).min()
            adj.getOrPut(a) { ArrayList() }.add(NeighborLink(b, snr))
            adj.getOrPut(b) { ArrayList() }.add(NeighborLink(a, snr))
        }
        for (list in adj.values) {
            list.sortWith(compareByDescending<NeighborLink> { it.snrDb }.thenBy { it.peerKey })
        }

        val allRoutes = ArrayList<SuggestedRoute>()
        val path = ArrayList<CandidateNode>(maxHops)
        val visited = HashSet<String>(maxHops * 2)
        var steps = 0
        val maxSteps = 200_000

        fun emitRoute(finalEdgeSnr: Float, currentWorstSnr: Float?, distSum: Double, hasDist: Boolean) {
            val worst = if (currentWorstSnr != null) minOf(currentWorstSnr, finalEdgeSnr) else finalEdgeSnr
            val lastDist = legDistanceKm(path.last().coords, resolvedTargetCoords)
            val totalDist = if (hasDist || lastDist != null) distSum + (lastDist ?: 0.0) else null
            allRoutes.add(
                SuggestedRoute(
                    hopKeys = path.map { it.keyHex },
                    hopNames = path.map { displayName(it) },
                    worstSnrDb = worst,
                    totalDistanceKm = totalDist,
                ),
            )
        }

        fun dfs(cur: CandidateNode, worstSnr: Float?, distSum: Double, hasDist: Boolean) {
            if (steps >= maxSteps) return
            steps++
            val neighbors = adj[cur.keyHex] ?: return
            for (edge in neighbors) {
                if (edge.peerKey == targetNorm) {
                    emitRoute(edge.snrDb, worstSnr, distSum, hasDist)
                    continue
                }
                if (path.size >= maxHops) continue
                if (edge.peerKey in visited) continue
                val nextNode = candByKey[edge.peerKey] ?: continue
                val nextWorst = if (worstSnr != null) minOf(worstSnr, edge.snrDb) else edge.snrDb
                val legDist = legDistanceKm(cur.coords, nextNode.coords)
                val nextHasDist = hasDist || legDist != null
                val nextDist = distSum + (legDist ?: 0.0)
                visited.add(nextNode.keyHex)
                path.add(nextNode)
                dfs(nextNode, nextWorst, nextDist, nextHasDist)
                path.removeAt(path.lastIndex)
                visited.remove(nextNode.keyHex)
            }
        }

        for (start in startNodes.sortedWith(compareByDescending<CandidateNode> { it.directInSnrDb != null }.thenByDescending { it.directInSnrDb ?: Float.NEGATIVE_INFINITY })) {
            if (steps >= maxSteps) break
            val legDist = legDistanceKm(companionCoords, start.coords)
            visited.add(start.keyHex)
            path.add(start)
            dfs(start, start.directInSnrDb, legDist ?: 0.0, legDist != null)
            path.removeAt(path.lastIndex)
            visited.remove(start.keyHex)
        }

        if (allRoutes.isEmpty()) return emptyList()

        val minHops = allRoutes.minOf { it.hopKeys.size }
        val primaryComparator = compareByDescending<SuggestedRoute> { it.worstSnrDb != null }
            .thenByDescending { it.worstSnrDb ?: Float.NEGATIVE_INFINITY }
            .thenByDescending { it.totalDistanceKm != null }
            .thenBy { it.totalDistanceKm ?: Double.POSITIVE_INFINITY }
            .thenBy { it.hopKeys.joinToString(",") }

        val bestShortest = allRoutes
            .filter { it.hopKeys.size == minHops }
            .sortedWith(primaryComparator)
            .first()

        if (maxResults == 1) return listOf(bestShortest)

        val bestWorst = bestShortest.worstSnrDb
        val alternatives = allRoutes.filter { r ->
            r.hopKeys != bestShortest.hopKeys && (
                (r.worstSnrDb != null && bestWorst != null && r.worstSnrDb >= bestWorst + 2.0f) ||
                    (r.hopKeys.size == minHops && r.worstSnrDb == bestWorst)
                )
        }.sortedWith(
            compareByDescending<SuggestedRoute> { it.worstSnrDb != null }
                .thenByDescending { it.worstSnrDb ?: Float.NEGATIVE_INFINITY }
                .thenBy { it.hopKeys.size }
                .thenByDescending { it.totalDistanceKm != null }
                .thenBy { it.totalDistanceKm ?: Double.POSITIVE_INFINITY }
                .thenBy { it.hopKeys.joinToString(",") },
        )

        val out = ArrayList<SuggestedRoute>(maxResults)
        out.add(bestShortest)
        for (alt in alternatives) {
            if (out.size >= maxResults) break
            if (out.none { it.hopKeys == alt.hopKeys }) out.add(alt)
        }
        return out
    }
}
