package io.github.n3tk0.loraota.ota

import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Test
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.security.MessageDigest

class L2ProTest {
    private fun hex(b: ByteArray) = b.joinToString("") { "%02x".format(it) }

    /** The checksum is of the same header made by the device's own struct (UpPackage in its RepUpdate.h). */
    @Test fun headerIsTheDevices() {
        val f = L2Package.build(ByteArray(32) { (0xA0 + it).toByte() }, "Витоша", 2, ByteArray(300) { 1 }, ByteArray(500) { 2 }, ByteArray(40) { 3 },
            "Xiao_nrf52_repeater", "v1.19.0-r10", "v1.19.0-r11", 1798160000)
        assertEquals(256 + 40, f.size)
        assertEquals("28d8e45485cdb48f3945ee7e290dfbcebdfe949a9cac772bfbdb14d72c3b7889",
            hex(MessageDigest.getInstance("SHA-256").digest(f.copyOf(256))))
    }

    @Test fun namesAreNotCutInsideALetter() {
        assertEquals("аб", String(L2Package.text("абв", 6)).trimEnd('\u0000'))
        assertEquals("abc", String(L2Package.text("abc", 4)).trimEnd('\u0000'))
        assertEquals(4, L2Package.text("abcdef", 4).size)
    }

    private fun wish(flags: Int, tag: String) = byteArrayOf(flags.toByte()) + ByteArray(6) { it.toByte() } + byteArrayOf(2) +
        ByteArray(32) { 0xAB.toByte() } + "v1 24 Dec 2026|env\u0000$tag\u0000Витоша\u0000".toByteArray()

    @Test fun wishes() {
        val w = L2Wish.parse(wish(1, "repeaters-v1.19.0-r11"))!!
        assertEquals("ab".repeat(32), w.sha)
        assertEquals("Витоша", w.name)
        assertEquals("repeaters-v1.19.0-r11", w.tag)
        assertEquals(2, w.platform)
        assertFalse(w.list)
        assertTrue(L2Wish.parse(wish(3, ""))!!.list)
        assertTrue(w.same(L2Wish.parse(wish(1, "repeaters-v1.19.0-r11"))))
        assertFalse(w.same(L2Wish.parse(wish(1, ""))))
        assertNull(L2Wish.parse(byteArrayOf(0)))
        assertNull(L2Wish.parse(wish(1, "x").copyOf(45)))   // cut short
    }

    /** The device's half: takes a file in order, [late] = it once answers that it already has a piece. */
    private class Device(var late: Boolean = false, val status: Int = 0) {
        var file = ByteArray(0)
        var at = 0
        var ended = false
        val lists = ArrayList<ByteArray>()
        var longest = 0
        fun frame(f: ByteArray): ByteArray {
            longest = maxOf(longest, f.size)
            val b = ByteBuffer.wrap(f, 1, f.size - 1).order(ByteOrder.LITTLE_ENDIAN)
            fun next(st: Int) = byteArrayOf(2, st.toByte()) + ByteArray(4) { (at shr (8 * it)).toByte() }
            return when (f[0].toInt()) {
                L2Link.CAPS -> byteArrayOf(0, 0, 1)
                L2Link.BEGIN -> { file = ByteArray(b.int); at = 0; byteArrayOf(1, status.toByte()) }
                L2Link.DATA -> {
                    val from = b.int
                    if (from != at) return next(L2Link.OFFSET)
                    f.copyInto(file, at, 5)
                    at += f.size - 5
                    if (late) { late = false; next(L2Link.OFFSET) } else next(L2Link.OK)
                }
                L2Link.END -> { ended = at == file.size; byteArrayOf(3, (if (ended) 0 else L2Link.BROKEN).toByte()) }
                L2Link.VERSIONS -> { lists.add(f.copyOfRange(1, f.size)); byteArrayOf(6, 0) }
                else -> byteArrayOf(f[0], 0)
            }
        }
    }

    @Test fun uploads() = runBlocking {
        val file = ByteArray(5001) { (it * 7).toByte() }
        for (late in listOf(false, true)) for (max in listOf(19, 175)) {
            val d = Device(late)
            var sent = 0
            L2Link(max) { d.frame(it) }.upload(file) { sent = it }
            assertArrayEquals(file, d.file)
            assertTrue(d.ended)
            assertEquals(file.size, sent)
            assertTrue(d.longest <= max)
        }
    }

    @Test fun refusals() = runBlocking {
        val d = Device(status = L2Link.SPACE)
        try {
            L2Link(175) { d.frame(it) }.upload(ByteArray(300))
            fail()
        } catch (e: L2Error) {
            assertEquals(L2Link.SPACE, e.status)
        }
        assertFalse(L2Link(175) { null }.known())
        assertTrue(L2Link(175) { d.frame(it) }.known())
        assertFalse(L2Link(175) { byteArrayOf(0, 1, 1) }.known())   // it answered, with an error
        assertNull(L2Link(175) { d.frame(it) }.poll())
    }

    @Test fun versionListInPieces() = runBlocking {
        val tags = List(30) { "repeaters-v1.19.0-r$it" }
        val d = Device()
        L2Link(175) { d.frame(it) }.versions(tags)
        assertTrue(d.longest <= 175)
        assertEquals(1, d.lists.first()[0].toInt())
        assertEquals(2, d.lists.last()[0].toInt())
        assertEquals(tags, d.lists.joinToString("") { String(it, 1, it.size - 1) }.trim().lines())
        val none = Device()
        L2Link(175) { none.frame(it) }.versions(emptyList())
        assertEquals(3, none.lists.single()[0].toInt())
    }

    @Test fun choosesTheNewestOrTheWanted() {
        fun fw(tag: String, day: Int, env: String = "e", pre: Boolean = false) = FirmwareFile(tag, env, "v-$tag", "$env-$tag.bin", 1, "s$tag$env", "u",
            published = "2026-12-%02dT10:00:00Z".format(day), prerelease = pre)
        val all = listOf(fw("repeaters-v1.19.0-r9", 3), fw("repeaters-v1.19.0-r11", 9), fw("repeaters-v1.19.0-r10", 6),
            fw("repeaters-v1.19.0-r12", 10, env = "other"), fw("boards-5", 12, pre = true))
        assertEquals(listOf("r11", "r10", "r9"), L2Choice.versions(all[0], all).map { it.release.substringAfterLast('-') })
        assertEquals(all[1], L2Choice.target(L2Wish.parse(wish(1, ""))!!, all[0], all))
        assertEquals(all[2], L2Choice.target(L2Wish.parse(wish(1, "repeaters-v1.19.0-r10"))!!, all[0], all))
        assertNull(L2Choice.target(L2Wish.parse(wish(1, "repeaters-v1.19.0-r12"))!!, all[0], all))
        assertEquals("v1.19.0-r9", L2Choice.label(all[0]))
    }
}
