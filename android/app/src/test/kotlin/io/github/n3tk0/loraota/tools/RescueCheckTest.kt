package io.github.n3tk0.loraota.tools

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

class RescueCheckTest {
    private val image = ByteArray(1000) { (it * 7 + 3).toByte() }

    private fun reply(size: Int, crc: Long, state: String = "intact") =
        "> installed, $size bytes, crc %08x, $state, config ok".format(crc)

    @Test fun crcIsStandard() {
        // the well-known check value of CRC-32 (zlib, 0xEDB88320, init and xorout 0xFFFFFFFF)
        assertEquals(0xCBF43926L, RescueCheck.crc32("123456789".toByteArray()))
    }

    @Test fun parsesInstalled() {
        val i = assertNotNull(RescueCheck.parse("> installed, 98304 bytes, crc 1a2b3c4d, intact, config ok"))
        assertEquals(98304L, i.size)
        assertEquals(0x1a2b3c4dL, i.crc)
        assertFalse(i.damaged)
        assertTrue(i.configOk)
        val d = assertNotNull(RescueCheck.parse("> installed, 10 bytes, crc 0000000f, DAMAGED, config missing"))
        assertTrue(d.damaged)
        assertFalse(d.configOk)
        assertFalse(assertNotNull(RescueCheck.parse("installed, 10 bytes, crc f, not checked now, config ok")).damaged)
    }

    @Test fun otherRepliesAreNotInfo() {
        assertNull(RescueCheck.parse("> not installed"))
        assertNull(RescueCheck.parse("> not possible here (needs bootloader mcota3)"))
        assertNull(RescueCheck.parse("Unknown command"))
        assertNull(RescueCheck.parse(null))
        assertTrue(RescueCheck.isNotInstalled("> not installed"))
        assertFalse(RescueCheck.isNotInstalled("> not possible here (needs bootloader mcota3)"))
    }

    @Test fun sameImageNeedsNoRefresh() {
        val i = RescueCheck.parse(reply(image.size, RescueCheck.crc32(image)))
        assertFalse(RescueCheck.needsRefresh(i, false, image))
    }

    @Test fun differentCrcSizeOrDamageRefreshes() {
        val crc = RescueCheck.crc32(image)
        assertTrue(RescueCheck.needsRefresh(RescueCheck.parse(reply(image.size, crc xor 1)), false, image))
        assertTrue(RescueCheck.needsRefresh(RescueCheck.parse(reply(image.size + 4, crc)), false, image))
        assertTrue(RescueCheck.needsRefresh(RescueCheck.parse(reply(image.size, crc, "DAMAGED")), false, image))
        assertTrue(RescueCheck.needsRefresh(null, true, image))
    }

    @Test fun unreadableReplyKeepsTheOldRescue() {
        assertFalse(RescueCheck.needsRefresh(null, false, image))
    }
}
