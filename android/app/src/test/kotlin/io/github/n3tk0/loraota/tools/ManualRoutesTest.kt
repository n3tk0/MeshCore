package io.github.n3tk0.loraota.tools

import io.github.n3tk0.loraota.asKeyValue
import io.github.n3tk0.loraota.screens.MemoryPrefs
import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

class ManualRoutesTest {
    private fun frame(pathLen: Int = 0xFF): ByteArray = ByteArray(148).also {
        it[0] = 3; it[33] = 2; it[35] = pathLen.toByte()
        for (i in 36 until 100) it[i] = 0x55
        it[100] = 'R'.code.toByte(); it[144] = 9
    }

    @Test
    fun hashSizeFollowsModeAndNeverFour() {
        assertEquals(listOf(1, 2, 3, 3), listOf(0, 1, 2, 7).map { ManualRoutes.hashSizeForMode(it) })
        assertEquals(63, ManualRoutes.maxHops(1))
        assertEquals(32, ManualRoutes.maxHops(2))
        assertEquals(21, ManualRoutes.maxHops(3))
    }

    @Test
    fun parsesSeparatorsAndChecksSize() {
        val p = ManualRoutes.parse("a1, B2  c3\n04;ff", 1)
        assertNull(p.error)
        assertEquals(listOf("a1", "b2", "c3", "04", "ff"), p.hops.map { ManualRoutes.hex(it) })
        assertTrue(ManualRoutes.parse("", 2).hops.isEmpty())
        assertEquals(RouteError.WRONG_SIZE, ManualRoutes.parse("a1,b2c3", 1).error)
        assertEquals("b2c3", ManualRoutes.parse("a1,b2c3", 1).badToken)
        assertEquals(RouteError.BAD_HEX, ManualRoutes.parse("zz", 1).error)
        assertEquals(RouteError.BAD_HEX, ManualRoutes.parse("a", 1).error)
        assertEquals(RouteError.TOO_MANY, ManualRoutes.parse(List(22) { "aabbcc" }.joinToString(","), 3).error)
        assertNull(ManualRoutes.parse(List(21) { "aabbcc" }.joinToString(","), 3).error)
        assertNull(ManualRoutes.parse(List(63) { "aa" }.joinToString(","), 1).error)
    }

    @Test
    fun encodesLikeTheFirmware() {
        val r = ManualRoute(2, listOf(byteArrayOf(1, 2), byteArrayOf(3, 4)))
        val f = ManualRoutes.applyTo(frame(), r)
        assertEquals(9, f[0].toInt())
        assertEquals(0x42, f[35].toInt() and 0xff)   // (2 - 1) shl 6 or 2 hops
        assertContentEquals(byteArrayOf(1, 2, 3, 4, 0, 0), f.copyOfRange(36, 42))   // the rest of the 64 bytes is zero
        assertEquals(0, f[99].toInt())
        assertEquals('R'.code.toByte(), f[100])         // the rest of the contact is untouched
        assertEquals(144, f.size)   // no lastmod: the companion stamps the change
        // 3-byte hashes: top bits 10
        assertEquals(0x81, ManualRoutes.applyTo(frame(), ManualRoute(3, listOf(byteArrayOf(1, 2, 3))))[35].toInt() and 0xff)
        // direct: 0 hops, length byte 0, path cleared
        val d = ManualRoutes.applyTo(frame(), ManualRoute(2, emptyList()))
        assertEquals(0, d[35].toInt())
        assertEquals(0, d[36].toInt())
    }

    @Test
    fun readsBackWhatItWrote() {
        val r = ManualRoute(3, listOf(byteArrayOf(1, 2, 3), byteArrayOf(4, 5, 6)))
        val back = ManualRoutes.routeOf(ManualRoutes.applyTo(frame(), r))
        assertNotNull(back)
        assertTrue(ManualRoutes.sameRoute(r, back))
        assertNull(ManualRoutes.routeOf(frame(0xFF)))
        assertNull(ManualRoutes.routeOf(frame(0xC1)))   // hash size 4 is reserved
        assertNull(ManualRoutes.routeOf(frame(0x80 or 30)))   // 90 bytes: too long
        assertTrue(ManualRoutes.routeOf(frame(0x40))!!.direct)   // zero hops with a hash size bit is direct too
    }

    @Test
    fun differsTellsAForeignPath() {
        val saved = ManualRoute(1, listOf(byteArrayOf(0xa1.toByte()), byteArrayOf(0xb2.toByte())), locked = true)
        assertFalse(ManualRoutes.differs(ManualRoutes.applyTo(frame(), saved), saved))
        assertTrue(ManualRoutes.differs(frame(0xFF), saved))
        assertTrue(ManualRoutes.differs(ManualRoutes.applyTo(frame(), ManualRoute(1, listOf(byteArrayOf(0xa1.toByte())))), saved))
        assertTrue(ManualRoutes.differs(ManualRoutes.applyTo(frame(), ManualRoute(2, listOf(byteArrayOf(0xa1.toByte(), 0xb2.toByte())))), saved))
        // a saved direct route: the companion's direct matches whatever the hash bits
        val direct = ManualRoute(1, emptyList())
        assertFalse(ManualRoutes.differs(frame(0x40), direct))
        assertTrue(ManualRoutes.differs(frame(0xFF), direct))
    }

    @Test
    fun storeKeepsRoutesAndLocks() {
        val prefs = MemoryPrefs()
        val s = ManualRoutes.Store(prefs.asKeyValue())
        assertNull(s.get("aa"))
        s.put("AA", ManualRoute(2, listOf(byteArrayOf(1, 2), byteArrayOf(3, 4)), locked = true))
        s.put("bb", ManualRoute(1, emptyList()))
        val again = ManualRoutes.Store(prefs.asKeyValue()).get("aa")!!
        assertEquals(2, again.hashSize)
        assertEquals("0102,0304", again.hopsHex())
        assertTrue(again.locked)
        assertTrue(ManualRoutes.Store(prefs.asKeyValue()).get("bb")!!.direct)
        assertEquals(setOf("aa", "bb"), s.keys())
        assertEquals(setOf("aa"), s.lockedKeys())
        s.remove("aa")
        assertNull(s.get("aa"))
        assertEquals(setOf("bb"), s.keys())
    }

    @Test
    fun storeReadsThePreferencesOnce() {
        var reads = 0
        val prefs = object : android.content.SharedPreferences by MemoryPrefs() {
            private val inner = MemoryPrefs()
            override fun getString(key: String?, defValue: String?): String? { reads++; return inner.getString(key, defValue) }
            override fun edit() = inner.edit()
        }
        val s = ManualRoutes.Store(prefs.asKeyValue())
        for (i in 0 until 50) s.put("k$i", ManualRoute(1, listOf(byteArrayOf(i.toByte()))))
        for (i in 0 until 50) assertEquals("%02x".format(i), s.get("k$i")!!.hopsHex())
        s.keys(); s.lockedKeys(); s.remove("k0")
        assertEquals(1, reads)
        assertEquals(49, s.keys().size)
    }

    @Test
    fun typedPathEditing() {
        assertEquals("a1", ManualRoutes.append("", "A1"))
        assertEquals("a1,b2", ManualRoutes.append("a1 ,", "b2"))
        assertEquals("a1", ManualRoutes.dropLast("a1, b2"))
        assertEquals("", ManualRoutes.dropLast("a1"))
        assertEquals("", ManualRoutes.dropLast(""))
    }

    @Test fun directRoutesEqualWithSameHash() {
        val a = ManualRoute(1, emptyList())
        val b = ManualRoute(2, emptyList())
        assertEquals(a, b)
        assertEquals(a.hashCode(), b.hashCode())
    }
}
