package io.github.n3tk0.loraota.tools

import java.io.File
import java.io.StringReader
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

class MapDirectoryTest {

    private fun key(prefix: String, fill: String = "0"): String =
        (prefix.lowercase() + fill.repeat(64)).take(64)

    @Test
    fun parsesShortMapArrayFiltersRepeatersAndSupportsPairCoords() {
        val kRep1 = key("8b22a7b1", "1")
        val kChat = key("11223344", "2")
        val kRep2 = key("fac6efc2", "3")
        val json = """
            [
              {"pk":"$kRep1","n":"BG-Vitosha","t":2,"p":[42.5636,23.2784]},
              {"pk":"$kChat","n":"SomeChatUser","t":1,"lat":42.7,"lon":23.3},
              {"pk":"$kRep2","n":"Plovdiv\\North","t":"repeater","lat":42.15,"lon":24.75}
            ]
        """.trimIndent()

        val entries = MapDirectory.parseJson(StringReader(json))
        assertEquals(2, entries.size)
        val idx = MapDirectory.DirectoryIndex(entries)
        assertEquals("BG-Vitosha", idx.lookupName("8b22a7b1"))
        assertEquals("Plovdiv\\North", idx.lookupName("fac6efc2"))
        assertNull(idx.lookupName("11223344")) // chat user filtered out
        val coords = idx.lookupCoords("8b22a7b1")
        assertNotNull(coords)
        assertEquals(42.5636, coords.first, 0.0001)
        assertEquals(23.2784, coords.second, 0.0001)
    }

    @Test
    fun parsesWrapperNodesAndSimpleRegionalMapFormats() {
        val k1 = key("aa112233", "a")
        val k2 = key("bb445566", "b")
        val wrapper = """{"generated_at":1700000000,"nodes":[{"public_key":"$k1","adv_name":"Rila-Peak","type":2,"coords":{"lat":42.18,"lon":23.58}}]}"""
        val simple = """{"$k2":"Stara-Planina"}"""

        val e1 = MapDirectory.parseJson(StringReader(wrapper))
        val e2 = MapDirectory.parseJson(StringReader(simple))
        val idx = MapDirectory.DirectoryIndex(e1 + e2)
        assertEquals(2, idx.size)
        assertEquals("Rila-Peak", idx.lookupName("aa11"))
        assertEquals("Stara-Planina", idx.lookupName("bb44"))
    }

    @Test
    fun regionalOneByteDisambiguationResolvesLocalAndRejectsCollisions() {
        val kSofia = key("8b110000", "a")
        val kSofia2 = key("8b990000", "c")
        val kLondon = key("8b220000", "b")

        // Globally 8b has BG + UK -> null without reference coords, BG-Vitosha when near Sofia!
        val idxGlobal = MapDirectory.DirectoryIndex(
            listOf(
                MapDirectory.Entry(kSofia, "BG-Vitosha", 42.5636, 23.2784),
                MapDirectory.Entry(kLondon, "UK-London", 51.5074, -0.1278),
            ),
        )
        assertNull(idxGlobal.lookupName("8b"))
        assertEquals("BG-Vitosha", idxGlobal.lookupName("8b", refLat = 42.6977, refLon = 23.3219))
        assertEquals("UK-London", idxGlobal.lookupName("8b", refLat = 51.51, refLon = -0.10))

        // If two regional repeaters within 150 km both share 8b, never guess!
        val idxLocalCollision = MapDirectory.DirectoryIndex(
            listOf(
                MapDirectory.Entry(kSofia, "BG-Vitosha", 42.5636, 23.2784),
                MapDirectory.Entry(kSofia2, "BG-Plovdiv", 42.1354, 24.7453),
            ),
        )
        assertNull(idxLocalCollision.lookupName("8b", refLat = 42.6977, refLon = 23.3219))
        // Longer 2-byte prefix still resolves cleanly
        assertEquals("BG-Plovdiv", idxLocalCollision.lookupName("8b99", refLat = 42.6977, refLon = 23.3219))
    }

    @Test
    fun tsvSaveAndLoadRoundTripsCleanly() {
        val dir = File.createTempFile("mapdir_test", "").apply { delete(); mkdirs() }
        try {
            val k1 = key("cafe0001", "1")
            val orig = MapDirectory.DirectoryIndex(
                listOf(MapDirectory.Entry(k1, "Musala-Rep", 42.1792, 23.5852)),
                updatedAtMs = 1_765_000_000_000L,
            )
            MapDirectory.saveCache(dir, orig)
            val loaded = MapDirectory.loadCache(dir)
            assertEquals(1, loaded.size)
            assertEquals(1_765_000_000_000L, loaded.updatedAtMs)
            assertEquals("Musala-Rep", loaded.lookupName("cafe0001"))
            val coords = loaded.lookupCoords("cafe0001")
            assertTrue(coords != null && coords.first > 42.0 && coords.second > 23.0)

            MapDirectory.clearCache(dir)
            assertEquals(0, MapDirectory.loadCache(dir).size)
        } finally {
            dir.deleteRecursively()
        }
    }

    @Test
    fun idNeverOverwritesExplicitKeyAndNumericIdIsIgnored() {
        val kAfter = key("aa112233", "a")
        val kBefore = key("bb445566", "b")
        val kOther = key("cc778899", "c")
        val kOnlyId = key("dd001122", "d")
        val json = """
            [
              {"public_key":"$kAfter","id":"$kOther","n":"After-Node","t":2},
              {"id":"$kOther","public_key":"$kBefore","n":"Before-Node","t":2},
              {"id":42,"n":"Small-Numeric-Id","t":2},
              {"id":12345678,"n":"Eight-Digit-Numeric-Id","t":2},
              {"id":"$kOnlyId","n":"String-Id-Only","t":2}
            ]
        """.trimIndent()

        val entries = MapDirectory.parseJson(StringReader(json))
        assertEquals(3, entries.size)
        assertEquals(kAfter, entries[0].pubKeyHex)
        assertEquals("After-Node", entries[0].name)
        assertEquals(kBefore, entries[1].pubKeyHex)
        assertEquals("Before-Node", entries[1].name)
        assertEquals(kOnlyId, entries[2].pubKeyHex)
        assertEquals("String-Id-Only", entries[2].name)

        val idx = MapDirectory.DirectoryIndex(entries)
        assertEquals("After-Node", idx.lookupName(kAfter))
        assertEquals("Before-Node", idx.lookupName(kBefore))
        assertEquals("String-Id-Only", idx.lookupName(kOnlyId))
        assertNull(idx.lookupName(kOther))
        assertNull(idx.lookupName("12345678"))
    }

    @Test
    fun parsesBomPrefixedJson() {
        val k1 = key("ef012345", "1")
        val k2 = key("fe543210", "2")
        val arrayWithBom = "\uFEFF" + """[{"pk":"$k1","n":"BOM-Array-Node","t":2,"lat":42.5,"lon":23.3}]"""
        val wrapperWithBom = "\uFEFF" + """{"nodes":[{"public_key":"$k2","adv_name":"BOM-Wrapper-Node","type":2}]}"""

        val e1 = MapDirectory.parseJson(StringReader(arrayWithBom))
        val e2 = MapDirectory.parseJson(StringReader(wrapperWithBom))
        assertEquals(1, e1.size)
        assertEquals("BOM-Array-Node", e1[0].name)
        assertEquals(1, e2.size)
        assertEquals("BOM-Wrapper-Node", e2[0].name)
    }

    @Test
    fun sameNameFarAwayCollisionDoesNotReturnWrongCoords() {
        val kSofia = key("8b110000", "a")
        val kLondon = key("8b220000", "b")
        val idx = MapDirectory.DirectoryIndex(
            listOf(
                MapDirectory.Entry(kSofia, "Shared-Rep", 42.5636, 23.2784),
                MapDirectory.Entry(kLondon, "Shared-Rep", 51.5074, -0.1278),
            ),
        )

        val sofiaCoords = idx.lookupCoords("8b", refLat = 42.6977, refLon = 23.3219)
        assertNotNull(sofiaCoords)
        assertEquals(42.5636, sofiaCoords.first, 0.0001)
        assertEquals(23.2784, sofiaCoords.second, 0.0001)

        val londonCoords = idx.lookupCoords("8b", refLat = 51.51, refLon = -0.10)
        assertNotNull(londonCoords)
        assertEquals(51.5074, londonCoords.first, 0.0001)
        assertEquals(-0.1278, londonCoords.second, 0.0001)

        // Reference far away from both same-name nodes -> must not return either coords
        assertNull(idx.lookupCoords("8b", refLat = 35.6762, refLon = 139.6503))
        assertNull(idx.lookupName("8b", refLat = 35.6762, refLon = 139.6503))

        // No reference coords when matching nodes are > a few km apart -> must return null coords
        assertNull(idx.lookupCoords("8b"))
    }

    @Test(timeout = 5000)
    fun malformedJsonAlwaysTerminates() {
        for (bad in listOf("[}", "[:", "{\"p\":[1,}", "[{\"p\":[1,}", "[{\"n\":", "[{\"p\":[", "{\"nodes\":[:", "[{\"coords\":{\"lat\":}", "[\"abc", "[1,}2,]")) {
            MapDirectory.parseJson(StringReader(bad)) // must return, content irrelevant
        }
        val truncated = """[{"pk":"${key("aa")}","n":"X","p":[1.0,2.0]},{"pk":"${key("bb")}","n":"Y","p":["""
        val got = MapDirectory.parseJson(StringReader(truncated))
        assertTrue(got.isNotEmpty())
    }

    @Test
    fun detailedLookupFlagsCollisionAndFarSingleMatch() {
        val idx = MapDirectory.DirectoryIndex(
            listOf(
                MapDirectory.Entry(key("8b", "1"), "Sofia", 42.56, 23.27),
                MapDirectory.Entry(key("8b", "2"), "Sofia", 42.57, 23.28),
                MapDirectory.Entry(key("cc", "3"), "Tokyo", 35.68, 139.65),
                MapDirectory.Entry(key("dd", "4"), "Alone", 42.60, 23.30),
            ),
        )
        assertTrue(idx.findEntryDetailed("8b", 42.7, 23.3)!!.ambiguous)
        assertTrue(idx.findEntryDetailed("cc", 42.7, 23.3)!!.ambiguous)
        assertEquals(false, idx.findEntryDetailed("dd", 42.7, 23.3)!!.ambiguous)
        assertNull(idx.lookupCoords("cc", 42.7, 23.3))
        assertTrue(idx.hasOtherMatch("8b", key("8b", "1")))
        assertEquals(false, idx.hasOtherMatch("dd", key("dd", "4")))
    }

    @Test
    fun saveCacheOverwritesExistingFile() {
        val dir = kotlin.io.path.createTempDirectory("mapdir").toFile()
        try {
            val a = MapDirectory.DirectoryIndex(listOf(MapDirectory.Entry(key("aa"), "One")), 1L)
            val b = MapDirectory.DirectoryIndex(listOf(MapDirectory.Entry(key("bb"), "Two")), 2L)
            MapDirectory.saveCache(dir, a)
            MapDirectory.saveCache(dir, b)
            assertEquals("Two", MapDirectory.loadCache(dir).entriesList.single().name)
            assertEquals(false, File(dir, MapDirectory.CACHE_FILE_NAME + ".tmp").exists())
        } finally {
            dir.deleteRecursively()
        }
    }
}
