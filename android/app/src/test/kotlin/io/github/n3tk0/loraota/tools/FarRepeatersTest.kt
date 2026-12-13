package io.github.n3tk0.loraota.tools

import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertNull
import kotlin.test.assertTrue

class FarRepeatersTest {
    private fun key(c: Char) = c.toString().repeat(64)
    private val direct = key('a')     // a zero-hop contact: in range, never 'far'
    private val viaFar = key('b')     // a contact two hops away
    private val n1 = key('c')
    private val n2 = key('d')
    private val dirOnly = key('e')

    @Test
    fun sourcesMergedSortedAndInRangeLeftOut() {
        val contacts = listOf(
            FarRepeaters.KnownContact(direct, "Direct", 0, null),
            FarRepeaters.KnownContact(viaFar, "Far contact", 2, 42.70 to 23.40),
        )
        val observed = mapOf(
            direct to listOf(
                NeighborEntry(n1.take(8), 60, 2.5f, "N1", n1),
                NeighborEntry(n2.take(8), 60, 9.0f, null, n2),
                NeighborEntry(direct.take(8), 60, 1f, null, direct),
            ),
        )
        val dir = listOf(
            MapDirectory.Entry(dirOnly, "Dir only", 42.66, 23.37),
            MapDirectory.Entry(n2, "N2 from dir", 42.67, 23.38),
        )
        val list = FarRepeaters.build(contacts, observed, dir, emptyMap(), exclude = emptyList(),
            self = 42.65 to 23.36, reference = 42.65 to 23.36)
        val keys = list.map { it.keyHex }
        assertTrue(direct !in keys)
        // neighbours first by SNR, then by distance
        assertEquals(listOf(n2, n1), keys.take(2))
        assertEquals("N2 from dir", list[0].name)
        assertEquals(direct, list[0].viaKeyHex)
        assertEquals("Direct", list[0].viaName)
        assertEquals(listOf(dirOnly, viaFar), keys.drop(2))
        assertEquals(2, list.last().contactHops)
    }

    @Test
    fun nearbyKeysExcluded() {
        val list = FarRepeaters.build(emptyList(), emptyMap(), listOf(MapDirectory.Entry(dirOnly, "X", 1.0, 1.0)),
            emptyMap(), exclude = listOf(dirOnly.take(16)), self = null, reference = 1.0 to 1.0)
        assertTrue(list.isEmpty())
    }

    @Test
    fun pathViaAddsTheViaHash() {
        val via = ByteArray(32) { 0x5A }
        val hops = FarRepeaters.pathVia(listOf(byteArrayOf(0x11)), via, 1, 64)!!
        assertEquals(2, hops.size)
        assertContentEquals(byteArrayOf(0x5A), hops[1])
        assertContentEquals(byteArrayOf(0x5A), FarRepeaters.pathVia(emptyList(), via, 1, 64)!!.single())
        assertNull(FarRepeaters.pathVia(listOf(byteArrayOf(1), byteArrayOf(2)), via, 1, 2))
    }
}
