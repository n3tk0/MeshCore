package io.github.n3tk0.loraota.ota

import io.github.n3tk0.loraota.tools.ManualRoute
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

class RepeaterNeighborsTest {

    @Test
    fun buildRequestEncodes11BytesWithClampedPrefixLen() {
        val req = RepeaterNeighbors.buildRequest(
            count = 3,
            offset = 0x0102,
            orderBy = RepeaterNeighbors.ORDER_STRONGEST,
            pubKeyPrefixLen = 99,
            randomBlob = 0x11223344,
        )
        assertEquals(11, req.size)
        assertEquals(0x06, req[0].toInt() and 0xFF)
        assertEquals(0x00, req[1].toInt() and 0xFF)
        assertEquals(3, req[2].toInt() and 0xFF)
        assertEquals(0x02, req[3].toInt() and 0xFF)
        assertEquals(0x01, req[4].toInt() and 0xFF)
        assertEquals(2, req[5].toInt() and 0xFF)
        assertEquals(32, req[6].toInt() and 0xFF)
    }

    @Test
    fun parseReplyV0HandlesFullKeysNegativeSnrAndUnsignedSecs() {
        val k1 = ByteArray(32) { (0x10 + it).toByte() }
        val k2 = ByteArray(32) { (0x80 + it).toByte() }
        val buf = ByteBuffer.allocate(4 + 2 * 37).order(ByteOrder.LITTLE_ENDIAN)
        buf.putShort(5) // totalCount
        buf.putShort(2) // resultsCount
        buf.put(k1); buf.putInt(42); buf.put((-18).toByte())          // -4.5 dB
        buf.put(k2); buf.putInt(0x80000010.toInt()); buf.put(38.toByte()) // unsigned secs, +9.5 dB

        val page = RepeaterNeighbors.parseReply(buf.array(), 32)
        assertNotNull(page)
        assertEquals(5, page.totalCount)
        assertEquals(2, page.resultsCount)
        assertEquals(2, page.entries.size)
        assertContentEquals(k1, page.entries[0].pubKeyPrefix)
        assertEquals(42L, page.entries[0].secsAgo)
        assertEquals(-4.5f, page.entries[0].snrDb, 0.001f)
        assertEquals(0x80000010L, page.entries[1].secsAgo)
        assertEquals(9.5f, page.entries[1].snrDb, 0.001f)
    }

    @Test
    fun parseReplyRejectsTruncatedFrames() {
        val truncated = ByteBuffer.allocate(4 + 10).order(ByteOrder.LITTLE_ENDIAN)
            .putShort(1).putShort(1).array()
        assertNull(RepeaterNeighbors.parseReply(truncated, 32))
        assertNull(RepeaterNeighbors.parseReply(ByteArray(3), 32))
    }

    @Test
    fun parseReplyV1ExtractsNamesAlongsideFullKeys() {
        val k = ByteArray(32) { (0xA0 + it).toByte() }
        val nameBytes = "Rila-Peak".toByteArray(Charsets.UTF_8)
        val buf = ByteBuffer.allocate(4 + 32 + 4 + 1 + 1 + nameBytes.size).order(ByteOrder.LITTLE_ENDIAN)
        buf.putShort(1).putShort(1)
        buf.put(k).putInt(15).put(24.toByte()).put(nameBytes.size.toByte()).put(nameBytes)

        val page = RepeaterNeighbors.parseReplyV1(buf.array(), 32)
        assertNotNull(page)
        assertEquals(1, page.entries.size)
        assertEquals("Rila-Peak", page.entries[0].name)
        assertContentEquals(k, page.entries[0].pubKeyPrefix)
        assertEquals(6.0f, page.entries[0].snrDb, 0.001f)
    }

    @Test
    fun parseReplyV1RejectsOversizedCountAndTruncatedFrames() {
        val oversized = ByteBuffer.allocate(4 + 38).order(ByteOrder.LITTLE_ENDIAN)
            .putShort(0xFFFF.toShort())
            .putShort(0xFFFF.toShort())
            .array()
        assertNull(RepeaterNeighbors.parseReplyV1(oversized, 32))

        val tooManyForPayload = ByteBuffer.allocate(4 + 38).order(ByteOrder.LITTLE_ENDIAN)
            .putShort(2)
            .putShort(2)
            .array()
        assertNull(RepeaterNeighbors.parseReplyV1(tooManyForPayload, 32))
        assertNull(RepeaterNeighbors.parseReplyV1(ByteArray(3), 32))
    }

    @Test
    fun ownerRequestDataAndTransientContactFrameMatchFirmwareLayout() {
        assertContentEquals(byteArrayOf(0x02, 0x00), NodeDiscover.ownerRequestData(null))
        assertContentEquals(byteArrayOf(0x02, 0x00), NodeDiscover.ownerRequestData(ManualRoute(1, emptyList())))

        val r1 = ManualRoute(1, listOf(byteArrayOf(0xa1.toByte()), byteArrayOf(0xb2.toByte())))
        assertContentEquals(byteArrayOf(0x02, 0x02, 0xa1.toByte(), 0xb2.toByte()), NodeDiscover.ownerRequestData(r1))

        val r2 = ManualRoute(2, listOf(byteArrayOf(0x11, 0x22), byteArrayOf(0x33, 0x44)))
        assertContentEquals(byteArrayOf(0x02, 0x42, 0x11, 0x22, 0x33, 0x44), NodeDiscover.ownerRequestData(r2))

        val key = ByteArray(32) { (it + 1).toByte() }
        val frame = NodeDiscover.transientAnonContactFrame(key, r1)
        assertEquals(144, frame.size)
        assertEquals(9, frame[0].toInt() and 0xFF)
        assertEquals(NodeDiscover.ADV_TYPE_NONE, frame[33].toInt() and 0xFF)
        assertEquals(0x02, frame[35].toInt() and 0xFF)
        assertEquals(0xa1, frame[36].toInt() and 0xFF)
        assertEquals(0xb2, frame[37].toInt() and 0xFF)
        assertTrue(frame.copyOfRange(100, 144).all { it.toInt() == 0 })
    }
}
