package io.github.n3tk0.loraota.tools

import io.github.n3tk0.loraota.backup.Backup
import io.github.n3tk0.loraota.backup.BackupItem
import io.github.n3tk0.loraota.backup.DeviceKind
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

class RoutePlannerTest {

    private fun key(prefixHex: String, fill: String = "1"): String =
        (prefixHex.lowercase() + fill.repeat(64)).take(64)

    @Test
    fun manualRoutesEditingHelpersWorkCleanly() {
        // removeAt
        assertEquals("b2,c3", ManualRoutes.removeAt("a1, b2, c3", 0))
        assertEquals("a1,c3", ManualRoutes.removeAt("a1, b2, c3", 1))
        assertEquals("a1,b2,c3", ManualRoutes.removeAt("a1, b2, c3", -1))
        assertEquals("a1,b2,c3", ManualRoutes.removeAt("a1, b2, c3", 5))
        assertEquals("", ManualRoutes.removeAt("a1", 0))

        // move
        assertEquals("b2,c3,a1", ManualRoutes.move("a1,b2,c3", 0, 2))
        assertEquals("c3,a1,b2", ManualRoutes.move("a1,b2,c3", 2, 0))
        assertEquals("a1,b2,c3", ManualRoutes.move("a1,b2,c3", 1, 1))
        assertEquals("a1,b2,c3", ManualRoutes.move("a1,b2,c3", 0, 99))

        // reverse
        assertEquals("c3,b2,a1", ManualRoutes.reverse("a1, b2; c3"))
        assertEquals("", ManualRoutes.reverse(""))

        // toggleHop
        assertEquals("a1,b2", ManualRoutes.toggleHop("a1", " B2 ", maxHops = 63))
        assertEquals("a1", ManualRoutes.toggleHop("a1, B2", "b2", maxHops = 63))
        assertEquals("a1,b2", ManualRoutes.toggleHop("a1,b2", "c3", maxHops = 2))
        assertEquals("a1,b2,c3", ManualRoutes.toggleHop("a1,b2", "C3", maxHops = 3))
    }

    @Test
    fun resolveHopNodeKeysDisambiguatesAndLeavesAmbiguousNull() {
        val kVitosha = key("a4112233", "1")
        val kBotev = key("a4998877", "2")
        val kPlovdiv = key("b7112233", "3")
        val kTarget = key("cc445566", "4")

        val candidates = listOf(
            CandidateNode(kVitosha, "Vitosha"),
            CandidateNode(kBotev, "Botev"),
            CandidateNode(kPlovdiv, "Plovdiv"),
        )
        val observed = mapOf(
            kVitosha to listOf(NeighborEntry(kPlovdiv.take(8), 15L, 5.0f, "Plovdiv", kPlovdiv)),
            kTarget to listOf(NeighborEntry(kPlovdiv.take(8), 20L, 3.0f, "Plovdiv", kPlovdiv)),
        )

        val resolved = RoutePlanner.resolveHopNodeKeys(
            hopHexes = listOf("a4", "b7"),
            targetKeyHex = kTarget,
            candidates = candidates,
            companionDirectKeys = emptySet(),
            observedNeighbors = observed,
        )
        assertEquals(listOf(kVitosha, kPlovdiv), resolved)

        // Genuinely ambiguous without neighbor graph or direct set -> null
        val ambiguous = RoutePlanner.resolveHopNodeKeys(
            hopHexes = listOf("a4", "ff"),
            targetKeyHex = null,
            candidates = candidates,
            companionDirectKeys = emptySet(),
            observedNeighbors = emptyMap(),
        )
        assertEquals(listOf<String?>(null, null), ambiguous)
    }

    @Test
    fun rankNextHopsOrdersZeroHopAndChainedNeighborsBySnrAndDistance() {
        val kAlpha = key("aa110000", "1")
        val kBeta = key("bb220000", "2")
        val kGamma = key("cc330000", "3")
        val kDelta = key("dd440000", "4")
        val kTarget = key("ee550000", "5")

        val companionCoords = 42.6977 to 23.3219 // Sofia
        val cAlpha = CandidateNode(kAlpha, "Alpha", coords = 42.65 to 23.30, directInSnrDb = 3.0f) // ~5.6 km
        val cBeta = CandidateNode(kBeta, "Beta", coords = 42.14 to 24.75, directInSnrDb = 8.0f) // ~133 km, higher SNR
        val cGamma = CandidateNode(kGamma, "Gamma", coords = 42.71 to 23.33, directInSnrDb = null) // ~1.5 km, not direct
        val cDelta = CandidateNode(kDelta, "Delta", coords = 42.80 to 23.40, directInSnrDb = null) // ~13 km, direct via set
        val cTarget = CandidateNode(kTarget, "Target", coords = 42.50 to 24.00, directInSnrDb = 12.0f)

        val candidates = listOf(cAlpha, cBeta, cGamma, cDelta, cTarget)

        // 0-hop: target excluded; direct with higher SNR first, then direct without SNR, then non-direct by distance
        val zeroHop = RoutePlanner.rankNextHops(
            currentHopHexes = emptyList(),
            targetKeyHex = kTarget,
            candidates = candidates,
            companionDirectKeys = setOf(kDelta),
            observedNeighbors = emptyMap(),
            companionCoords = companionCoords,
        )
        assertEquals(listOf("Beta", "Alpha", "Delta", "Gamma"), zeroHop.map { it.name })
        assertTrue(zeroHop[0].isDirectOrNeighbor)
        assertEquals(8.0f, zeroHop[0].snrDb)
        assertTrue(zeroHop[2].isDirectOrNeighbor)
        assertNull(zeroHop[2].snrDb)
        assertFalse(zeroHop[3].isDirectOrNeighbor)
        assertNotNull(zeroHop[0].distanceKm)
        assertNotNull(zeroHop[0].cardinal)

        // Chained after Alpha ("aa"): Alpha excluded; Gamma and Delta are neighbors of Alpha
        // Bidirectional link with Gamma: Alpha hears Gamma at +6.0 dB (30s), Gamma hears Alpha at +1.5 dB (10s) -> min snr 1.5, min secs 10
        // Unidirectional link with Delta: Delta hears Alpha at +4.5 dB (25s)
        val observed = mapOf(
            kAlpha to listOf(NeighborEntry(kGamma.take(8), 30L, 6.0f, "Gamma", kGamma)),
            kGamma to listOf(NeighborEntry(kAlpha.take(8), 10L, 1.5f, "Alpha", kAlpha)),
            kDelta to listOf(NeighborEntry(kAlpha.take(8), 25L, 4.5f, "Alpha", kAlpha)),
        )
        val chained = RoutePlanner.rankNextHops(
            currentHopHexes = listOf("aa"),
            targetKeyHex = kTarget,
            candidates = candidates,
            companionDirectKeys = setOf(kAlpha),
            observedNeighbors = observed,
            companionCoords = companionCoords,
        )
        assertEquals(listOf("Delta", "Gamma", "Beta"), chained.map { it.name })
        assertTrue(chained[0].isDirectOrNeighbor)
        assertEquals(4.5f, chained[0].snrDb)
        assertEquals(25L, chained[0].secsAgo)

        assertTrue(chained[1].isDirectOrNeighbor)
        assertEquals(1.5f, chained[1].snrDb)
        assertEquals(10L, chained[1].secsAgo)

        assertFalse(chained[2].isDirectOrNeighbor)
        assertNull(chained[2].snrDb)
    }

    @Test
    fun suggestRoutesReturnsShortestAndSignificantlyStrongerPathOrEmptyWhenDisconnected() {
        val kA = key("a1000000", "1")
        val kB = key("b2000000", "2")
        val kC = key("c3000000", "3")
        val kTarget = key("t9000000", "9")

        val companionCoords = 42.70 to 23.30
        val targetCoords = 42.90 to 23.60

        val candidates = listOf(
            CandidateNode(kA, "Alpha", coords = 42.75 to 23.35, directInSnrDb = 7.0f),
            CandidateNode(kB, "Beta", coords = 42.82 to 23.48, directInSnrDb = null),
            CandidateNode(kC, "Gamma", coords = 42.72 to 23.45, directInSnrDb = null),
        )

        // Alpha -> Target directly has weak -3.0 dB; Alpha -> Beta -> Target has +5.0 dB (>= -3.0 + 2.0)
        // Alpha -> Gamma -> Target has +4.0 dB (worse than Beta path)
        val observed = mapOf(
            kA to listOf(
                NeighborEntry(kTarget.take(8), 10L, -3.0f, null, kTarget),
                NeighborEntry(kB.take(8), 10L, 6.0f, "Beta", kB),
                NeighborEntry(kC.take(8), 10L, 4.0f, "Gamma", kC),
            ),
            kB to listOf(NeighborEntry(kTarget.take(8), 12L, 5.0f, null, kTarget)),
            kC to listOf(NeighborEntry(kTarget.take(8), 12L, 5.5f, null, kTarget)),
        )

        val routes = RoutePlanner.suggestRoutes(
            targetKeyHex = kTarget,
            candidates = candidates,
            companionDirectKeys = setOf(kA),
            observedNeighbors = observed,
            companionCoords = companionCoords,
            targetCoords = targetCoords,
        )
        assertEquals(2, routes.size)
        // 1st: shortest (1-hop) path [Alpha] with worstSnrDb = -3.0f
        assertEquals(listOf(kA), routes[0].hopKeys)
        assertEquals(listOf("Alpha"), routes[0].hopNames)
        assertEquals(-3.0f, routes[0].worstSnrDb)
        assertNotNull(routes[0].totalDistanceKm)

        // 2nd: 2-hop [Alpha, Beta] with worstSnrDb = 5.0f (>= -3.0 + 2.0)
        assertEquals(listOf(kA, kB), routes[1].hopKeys)
        assertEquals(listOf("Alpha", "Beta"), routes[1].hopNames)
        assertEquals(5.0f, routes[1].worstSnrDb)
        assertNotNull(routes[1].totalDistanceKm)

        // When 2-hop is NOT >= bestShortest + 2.0f, only shortest is returned
        val modestGainObserved = mapOf(
            kA to listOf(
                NeighborEntry(kTarget.take(8), 10L, 4.0f, null, kTarget),
                NeighborEntry(kB.take(8), 10L, 5.5f, "Beta", kB),
            ),
            kB to listOf(NeighborEntry(kTarget.take(8), 12L, 5.5f, null, kTarget)),
        )
        val singleRoute = RoutePlanner.suggestRoutes(
            targetKeyHex = kTarget,
            candidates = candidates,
            companionDirectKeys = setOf(kA),
            observedNeighbors = modestGainObserved,
        )
        assertEquals(1, singleRoute.size)
        assertEquals(listOf(kA), singleRoute[0].hopKeys)
        assertNull(singleRoute[0].totalDistanceKm)

        // Disconnected graph returns empty
        val disconnected = RoutePlanner.suggestRoutes(
            targetKeyHex = kTarget,
            candidates = candidates,
            companionDirectKeys = setOf(kA),
            observedNeighbors = mapOf(kA to listOf(NeighborEntry(kB.take(8), 10L, 6.0f, "Beta", kB))),
        )
        assertTrue(disconnected.isEmpty())
    }

    @Test
    fun networkMapLogicBuildMergesValidExtraNodesAndDeduplicates() {
        val kBackup = key("11223344", "a")
        val kExtraValid = key("55667788", "b")
        val kExtraDupPrefix = "11223344" // matches kBackup (>= 8 chars)

        val backup = Backup(
            DeviceKind.REPEATER, kBackup, "BackupRep", 10L, false, "v1",
            listOf(
                BackupItem(BackupItem.GROUP_SETTING, "lat", "lat", "42.70"),
                BackupItem(BackupItem.GROUP_SETTING, "lon", "lon", "23.30"),
            ),
        )
        val extraNodes = listOf(
            MapNode(kExtraValid.uppercase(), "ContactRep", 42.80, 23.40, "online"),
            MapNode(kExtraDupPrefix, "DupRep", 42.90, 23.50),
            MapNode(key("99001122", "c"), "ZeroCoords", 0.0, 0.0),
            MapNode(key("99001133", "d"), "OutOfBounds", 95.0, 23.0),
            MapNode(key("99001144", "e"), "NanLat", Double.NaN, 23.0),
            MapNode("   ", "BlankKey", 42.75, 23.35),
        )
        val observed = mapOf(
            kBackup to listOf(NeighborEntry(kExtraValid.take(8), 10L, 6.0f, "ContactRep", kExtraValid)),
        )
        val names = mapOf(kBackup to "BackupRep", kExtraValid to "ContactRep")

        val mapData = NetworkMapLogic.build(
            backups = listOf(backup),
            observed = observed,
            knownNames = names,
            extraNodes = extraNodes,
        )
        assertEquals(setOf("BackupRep", "ContactRep"), mapData.nodes.map { it.name }.toSet())
        val extraAdded = mapData.nodes.first { it.name == "ContactRep" }
        assertEquals(kExtraValid, extraAdded.key)
        assertEquals("online", extraAdded.snippet)
        assertEquals(1, mapData.links.size)
        assertEquals(SnrClass.GOOD, mapData.links[0].snrClass)
    }

    @Test
    fun suggestRoutesSkipsHashCollisionsAndFallsBackWithFlag() {
        val kA = key("a1000000", "1")
        val kB = key("b2000000", "2")
        val kB2 = key("b2999999", "5")
        val kTarget = key("c9000000", "9")
        val candidates = listOf(
            CandidateNode(kA, "Alpha", directInSnrDb = 7.0f),
            CandidateNode(kB, "Beta"),
            CandidateNode(kB2, "BetaTwin"),
        )
        val observed = mapOf(
            kA to listOf(
                NeighborEntry(kB.take(8), 1L, 6.0f, "Beta", kB),
                NeighborEntry(kB2.take(8), 1L, 6.0f, "BetaTwin", kB2),
            ),
            kB to listOf(NeighborEntry(kTarget.take(8), 1L, 5.0f, null, kTarget)),
        )
        // 1-byte hashes: Beta and BetaTwin collide at step 2 -> only route is returned flagged.
        val r1 = RoutePlanner.suggestRoutes(kTarget, candidates, setOf(kA), observed, hashBytes = 1)
        assertEquals(1, r1.size)
        assertTrue(r1[0].hashCollision)
        // 2-byte hashes differ -> clean.
        val r2 = RoutePlanner.suggestRoutes(kTarget, candidates, setOf(kA), observed, hashBytes = 2)
        assertEquals(1, r2.size)
        assertFalse(r2[0].hashCollision)
    }
}
