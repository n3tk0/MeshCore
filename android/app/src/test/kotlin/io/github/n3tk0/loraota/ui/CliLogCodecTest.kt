package io.github.n3tk0.loraota.ui

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.nio.file.Files
import java.util.Calendar

class CliLogCodecTest {
    private fun cmd(t: Long, x: String) = CliLine(t, x, CliLineKind.COMMAND)
    private fun reply(t: Long, x: String, d: Long? = null) = CliLine(t, x, CliLineKind.REPLY, d)
    private fun sep(t: Long) = CliLine(t, "", CliLineKind.SESSION)

    @Test fun roundTripKeepsKindsTimesAndRtt() {
        val lines = listOf(
            sep(1_000L),
            cmd(1_001L, "ver"),
            reply(1_002L, "v1.19.0", 850L),
            CliLine(1_003L, "timeout", CliLineKind.ERROR),
            CliLine(1_004L, "sent", CliLineKind.INFO),
        )
        assertEquals(lines, CliLogCodec.decode(CliLogCodec.encode(lines)))
    }

    @Test fun secretsAreHiddenWhenSaved() {
        val lines = listOf(
            cmd(1L, "password hunter2"),
            reply(2L, "password now: hunter2"),
            cmd(3L, "get prv.key"),
            reply(4L, "> 0123abcd"),
            sep(5L),
            cmd(6L, "get name"),
            reply(7L, "> Bakon"),
        )
        val saved = CliLogCodec.decode(CliLogCodec.encode(lines)).map { it.text }
        assertFalse(saved.any { "hunter2" in it || "0123abcd" in it })
        assertEquals("[REDACTED]", saved[3])
        assertEquals("> Bakon", saved[6])
        // saving again what was read does not change it
        val again = CliLogCodec.decode(CliLogCodec.encode(CliLogCodec.decode(CliLogCodec.encode(lines)))).map { it.text }
        assertEquals(saved, again)
    }

    @Test fun damagedOrUnknownEntriesAreSkipped() {
        assertTrue(CliLogCodec.decode("not json").isEmpty())
        val raw = """[{"t":5,"k":"COMMAND","x":"ver"},{"t":6,"k":"WHAT","x":"?"},{"k":"REPLY","x":"no time"},7]"""
        assertEquals(listOf(cmd(5L, "ver")), CliLogCodec.decode(raw))
    }

    @Test fun trimKeepsNewestAndDropsLeadingEmptySeparators() {
        val many = (1..250).map { cmd(it.toLong(), "c$it") }
        val trimmed = CliLogCodec.trim(many)
        assertEquals(CliLogCodec.MAX_LINES, trimmed.size)
        assertEquals("c51", trimmed.first().text)

        val seps = listOf(sep(1L), sep(2L), cmd(3L, "ver"))
        assertEquals(listOf(sep(2L), cmd(3L, "ver")), CliLogCodec.trim(seps))
    }

    @Test fun separatorAtSessionStartAndNewDay() {
        val cal = Calendar.getInstance().apply { set(2026, 11, 8, 23, 50, 0) }
        val late = cal.timeInMillis
        val lines = listOf(cmd(late, "ver"))
        assertTrue(CliLogCodec.needsSeparator(emptyList(), sessionStarted = false, nowMs = late))
        assertTrue(CliLogCodec.needsSeparator(lines, sessionStarted = false, nowMs = late + 60_000L))
        assertFalse(CliLogCodec.needsSeparator(lines, sessionStarted = true, nowMs = late + 60_000L))
        assertTrue(CliLogCodec.needsSeparator(lines, sessionStarted = true, nowMs = late + 20 * 60_000L))
    }

    @Test fun fileNamesOnlyForHexKeysAndCompanion() {
        assertEquals("companion.json", CliLogCodec.fileName("companion"))
        assertEquals("r_00ff.json", CliLogCodec.fileName("00ff"))
        assertNull(CliLogCodec.fileName(""))
        assertNull(CliLogCodec.fileName("../x"))
        assertNull(CliLogCodec.fileName("00FF"))
    }

    @Test fun loneSeparatorAtTheEndIsDropped() {
        assertTrue(CliLogCodec.decode("""[{"t":5,"k":"SESSION","x":""}]""").isEmpty())
        val raw = """[{"t":5,"k":"SESSION","x":""},{"t":6,"k":"COMMAND","x":"ver"},{"t":7,"k":"SESSION","x":""}]"""
        assertEquals(listOf(sep(5L), cmd(6L, "ver")), CliLogCodec.decode(raw))
    }

    @Test fun storeSavesLoadsAppendsAndDeletesInOrder() {
        val dir = Files.createTempDirectory("cli_logs").toFile()
        try {
            val store = CliLogStore(dir)
            val key = "00ff"
            val lines = listOf(sep(1L), cmd(2L, "ver"), reply(3L, "v1", 500L))
            store.save(key, lines)
            assertEquals(lines, store.load(key))          // the queued save is done before the read
            // a late reply for a repeater that is not shown is added to its file
            store.append(key, reply(4L, "late"))
            assertEquals(lines + reply(4L, "late"), store.load(key))
            assertTrue(store.load("companion").isEmpty())
            assertFalse(java.io.File(dir, "r_$key.json.tmp").exists())
            store.delete(key)
            assertTrue(store.load(key).isEmpty())
            // a key that is no file name is ignored
            store.save("../x", lines)
            assertTrue(store.load("../x").isEmpty())
        } finally {
            dir.deleteRecursively()
        }
    }

    @Test fun oldRepeaterLogsArePrunedAfter90Days() {
        val dir = Files.createTempDirectory("clilogs").toFile()
        try {
            val now = 1000L * 24 * 60 * 60 * 1000
            val day = 24L * 60 * 60 * 1000
            fun file(name: String, ageDays: Long) = java.io.File(dir, name).also {
                it.writeText("[]"); it.setLastModified(now - ageDays * day)
            }
            val oldR = file("r_aabb.json", 91)
            val newR = file("r_ccdd.json", 89)
            val oldCompanion = file("companion.json", 365)
            val other = file("notes.json", 365)
            val store = CliLogStore(dir)
            assertEquals(listOf("aabb"), store.pruneOld(now))
            assertFalse(oldR.exists())
            assertTrue(newR.exists())
            assertTrue(oldCompanion.exists())   // the companion's is never pruned
            assertTrue(other.exists())
        } finally {
            dir.deleteRecursively()
        }
    }

    @Test fun repeaterFileNames() {
        assertEquals("aabb01", CliLogCodec.repeaterOf("r_aabb01.json"))
        assertNull(CliLogCodec.repeaterOf("companion.json"))
        assertNull(CliLogCodec.repeaterOf("r_zz.json"))
        assertNull(CliLogCodec.repeaterOf("r_aabb.json.tmp"))
        assertTrue(CliLogCodec.isStale(0L + 1, 1 + CliLogCodec.MAX_AGE_MS + 1))
        assertFalse(CliLogCodec.isStale(1, 1 + CliLogCodec.MAX_AGE_MS))
    }

    @Test fun clearInvalidatesALoadThatStartedBefore() {
        val g = LoadGeneration()
        val t = g.begin()
        assertTrue(g.valid(t))
        g.invalidate()                      // Clear
        assertFalse(g.valid(t))             // the load that finishes now must not refill
        assertTrue(g.valid(g.begin()))      // a load started after the Clear is fine
    }
}
