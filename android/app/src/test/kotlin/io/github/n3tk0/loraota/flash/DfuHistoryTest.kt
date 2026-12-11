package io.github.n3tk0.loraota.flash

import java.io.File
import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

class DfuHistoryTest {
    private fun dir(): File = File.createTempFile("dfuh", "").let { it.delete(); it.mkdirs(); DfuHistory.dirFor(it, "AA:BB") }

    private fun rec(d: File, data: String, label: String, t: Long = 1) =
        DfuHistory.record(d, data.toByteArray(), label, "env", "v1", "$label.zip", t)

    @Test fun firstFlashHasNoPrevious() {
        val d = dir()
        assertFalse(rec(d, "A", "one"))
        val s = DfuHistory.read(d)
        assertEquals("one", s.current?.label)
        assertNull(s.previous)
    }

    @Test fun differentFileRotates() {
        val d = dir()
        rec(d, "A", "one", 1)
        assertTrue(rec(d, "B", "two", 2))
        val s = DfuHistory.read(d)
        assertEquals("two", s.current?.label)
        assertEquals("one", s.previous?.label)
        assertContentEquals("A".toByteArray(), DfuHistory.previousZip(d).readBytes())
        assertContentEquals("B".toByteArray(), File(d, "current.zip").readBytes())
    }

    @Test fun sameFileDoesNotRotate() {
        val d = dir()
        rec(d, "A", "one", 1)
        rec(d, "B", "two", 2)
        assertFalse(rec(d, "B", "two again", 3))
        val s = DfuHistory.read(d)
        assertEquals("two again", s.current?.label)
        assertEquals("one", s.previous?.label)
        assertEquals(3L, s.current?.date)
    }

    @Test fun restoreSwapsCurrentAndPrevious() {
        val d = dir()
        rec(d, "A", "one", 1)
        rec(d, "B", "two", 2)
        rec(d, String(DfuHistory.previousZip(d).readBytes()), "one", 3)
        val s = DfuHistory.read(d)
        assertEquals("one", s.current?.label)
        assertEquals("two", s.previous?.label)
    }

    @Test fun missingFilesGiveEmptyState() {
        val s = DfuHistory.read(dir())
        assertNull(s.current)
        assertNull(s.previous)
    }

    @Test fun keyIsSafeForAFileName() {
        assertEquals("AA_BB_CC", DfuHistory.safeKey("aa:bb:cc"))
        assertNotNull(DfuHistory.dirFor(File("/x"), "../a"))
        assertFalse(DfuHistory.safeKey("../a").contains("/"))
    }

    @Test fun otaStatusParses() {
        val a = OtaStatus.parse("> running, previous kept")!!
        assertTrue(a.previousKept); assertFalse(a.onTrial); assertFalse(a.rolledBack)
        val b = OtaStatus.parse("> new firmware not confirmed yet, no previous")!!
        assertTrue(b.onTrial); assertFalse(b.previousKept)
        val c = OtaStatus.parse("> running, previous kept, rolled back after crashes")!!
        assertTrue(c.rolledBack && c.previousKept)
        assertNull(OtaStatus.parse("Err - unknown command"))
        assertNull(OtaStatus.parse(""))
    }

    @org.junit.Test
    fun lookupKeysAddNeighbourAddresses() {
        org.junit.Assert.assertEquals(listOf("AA:BB:CC:DD:EE:10", "AA:BB:CC:DD:EE:11", "AA:BB:CC:DD:EE:0F"),
            DfuHistory.lookupKeys("AA:BB:CC:DD:EE:10"))
        org.junit.Assert.assertEquals(listOf("AA:BB:CC:DD:EE:FF", "AA:BB:CC:DD:EE:FE"), DfuHistory.lookupKeys("AA:BB:CC:DD:EE:FF"))
        org.junit.Assert.assertEquals(listOf("abcdef0123"), DfuHistory.lookupKeys("abcdef0123"))
    }
}
