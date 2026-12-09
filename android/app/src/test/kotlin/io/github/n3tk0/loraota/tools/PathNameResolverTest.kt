package io.github.n3tk0.loraota.tools

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNull
import kotlin.test.assertTrue

class PathNameResolverTest {

    private fun key(prefixHex: String, fill: String = "1"): String =
        (prefixHex.lowercase() + fill.repeat(64)).take(64)

    @Test
    fun resolveSinglePrioritizesRepeatersOverChatUsersOnOneByteCollision() {
        val repeaters = mapOf(key("a4112233") to "Rila-Rep")
        val allNonChat = mapOf(key("a4112233") to "Rila-Rep")
        // Even if a chat user happens to have prefix a4, repeaters pool wins before knownDevices/fallback
        assertEquals("Rila-Rep", PathNameResolver.resolveSingle("a4", repeaters, allNonChat) { "IvanChat" })
    }

    @Test
    fun resolveSingleNeverGuessesWhenTwoRepeatersCollide() {
        val repeaters = mapOf(
            key("a4112233", "1") to "Vitosha",
            key("a4998877", "2") to "Botev",
        )
        assertEquals("A4", PathNameResolver.resolveSingle("a4", repeaters, fallbackLookup = { "Fallback" }))
        // With 2-byte prefix, unique match resolves cleanly
        assertEquals("Botev", PathNameResolver.resolveSingle("a499", repeaters))
    }

    @Test
    fun resolveRouteDisambiguatesOneByteCollisionUsingNeighborGraph() {
        val kVitosha = key("a4112233", "1")
        val kBotev = key("a4998877", "2")
        val kPlovdiv = key("b7112233", "3")
        val kTarget = key("cc445566", "4")

        val repeaters = mapOf(
            kVitosha to "Vitosha",
            kBotev to "Botev",
            kPlovdiv to "Plovdiv",
            kTarget to "BG-OGN-Rep",
        )
        // Only Vitosha <-> Plovdiv and Plovdiv <-> Target are observed neighbors (Botev is isolated)
        val observed = mapOf(
            kVitosha to listOf(NeighborEntry(kPlovdiv.take(8), 10L, 4.0f, "Plovdiv", kPlovdiv)),
            kTarget to listOf(NeighborEntry(kPlovdiv.take(8), 20L, 2.5f, "Plovdiv", kPlovdiv)),
        )

        val resolved = PathNameResolver.resolveRoute(
            hops = listOf(byteArrayOf(0xa4.toByte()), byteArrayOf(0xb7.toByte())),
            targetKeyHex = kTarget,
            observedNeighbors = observed,
            repeatersByKey = repeaters,
        )
        assertEquals(listOf("Vitosha", "Plovdiv"), resolved)
    }

    @Test
    fun resolveRouteDisambiguatesViaDirectCompanionSet() {
        val kLocal = key("a4110000", "a")
        val kRemote = key("a4220000", "b")
        val repeaters = mapOf(kLocal to "Local-A4", kRemote to "Remote-A4")

        val resolved = PathNameResolver.resolveRoute(
            hops = listOf(byteArrayOf(0xa4.toByte())),
            targetKeyHex = null,
            observedNeighbors = emptyMap(),
            repeatersByKey = repeaters,
            companionDirectKeys = setOf(kLocal),
        )
        assertEquals(listOf("Local-A4"), resolved)
    }

    @Test
    fun resolveRouteLeavesGenuinelyAmbiguousHopInHexAndDetectsUnresolved() {
        val k1 = key("a4110000", "a")
        val k2 = key("a4220000", "b")
        val resolved = PathNameResolver.resolveRoute(
            hops = listOf(byteArrayOf(0xa4.toByte())),
            targetKeyHex = null,
            observedNeighbors = emptyMap(),
            repeatersByKey = mapOf(k1 to "Rep-1", k2 to "Rep-2"),
        )
        assertEquals(listOf("A4"), resolved)
        assertTrue(PathNameResolver.isUnresolved(resolved[0], "a4"))
        assertFalse(PathNameResolver.isUnresolved("Rep-1", "a4"))
    }

    @Test
    fun neighborsParserPopulatesFullKeyAndAvoidsCollisionGuessing() {
        val fullA = key("8b22a7b1", "a")
        val fullB = key("8b22a7b1", "b") // shares 8-char prefix with different name!
        val fullC = key("fac6efc2", "c")

        val noCollision = NeighborsParser.parse(
            raw = "fac6efc2:42:16",
            contactsByPrefix = mapOf(fullC to "Plovdiv-North"),
        )
        assertEquals(1, noCollision.size)
        assertEquals("Plovdiv-North", noCollision[0].resolvedName)
        assertEquals(fullC, noCollision[0].pubKeyHex)

        val colliding = NeighborsParser.parse(
            raw = "8b22a7b1:42:16",
            contactsByPrefix = mapOf(fullA to "Node-A", fullB to "Node-B"),
        )
        assertEquals(1, colliding.size)
        assertNull(colliding[0].resolvedName)
        assertNull(colliding[0].pubKeyHex)
    }

    @Test
    fun resolveRouteSingleCandidateDoesNotUseShortHashFallback() {
        val kObserved = key("a4112233", "1")
        val kTarget = key("cc445566", "4")
        val observed = mapOf(
            kTarget to listOf(NeighborEntry(kObserved.take(8), 10L, 4.0f, null, kObserved)),
        )
        val queries = ArrayList<String>()

        val resolvedMiss = PathNameResolver.resolveRoute(
            hops = listOf(byteArrayOf(0xa4.toByte())),
            targetKeyHex = kTarget,
            observedNeighbors = observed,
            repeatersByKey = emptyMap(),
            fallbackLookup = { q ->
                queries.add(q)
                if (q.equals("a4", ignoreCase = true)) "Wrong-Short-Match" else null
            },
        )
        assertEquals(listOf("A4"), resolvedMiss)
        assertEquals(listOf(kObserved), queries)

        val resolvedHit = PathNameResolver.resolveRoute(
            hops = listOf(byteArrayOf(0xa4.toByte())),
            targetKeyHex = kTarget,
            observedNeighbors = observed,
            repeatersByKey = emptyMap(),
            fallbackLookup = { q ->
                if (q == kObserved) "Exact-Key-Match" else "Wrong-Short-Match"
            },
        )
        assertEquals(listOf("Exact-Key-Match"), resolvedHit)
    }

    @Test
    fun resolveSingleMarksNameAmbiguousWhenDirectoryHasAnotherRepeaterWithSameHash() {
        val k = key("a4112233", "1")
        val repeaters = mapOf(k to "Rila-Rep")
        assertEquals("Rila-Rep", PathNameResolver.resolveSingle("a4", repeaters))
        assertEquals(
            "Rila-Rep? (A4)",
            PathNameResolver.resolveSingle("a4", repeaters, ambiguityCheck = { _, _ -> true }),
        )
        assertEquals(
            "Rila-Rep",
            PathNameResolver.resolveSingle("a4", repeaters, ambiguityCheck = { _, _ -> false }),
        )
    }
}
