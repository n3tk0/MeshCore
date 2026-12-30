package io.github.n3tk0.loraota.ota

import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertTrue

class OtaWindowTest {
    private fun st(next: Int, sack: Int, hasSack: Boolean = true) = OtaProtocol.Status(OtaProtocol.STATE_RECEIVING, next, 0, 0, sack, hasSack)

    @Test
    fun withoutSackTheNextOnesInARow() {
        assertEquals(listOf(5, 6, 7, 8), OtaSession.pendingSeqs(5, 0, false, 100, 4))
        assertEquals(listOf(98, 99), OtaSession.pendingSeqs(98, 0, false, 100, 8))
        assertEquals(emptyList(), OtaSession.pendingSeqs(100, 0, false, 100, 8))
    }

    @Test
    fun withSackOnlyTheMissingOnes() {
        // next 10; 11 and 13 kept (bits 0 and 2): 10, 12, 14, 15 ...
        assertEquals(listOf(10, 12, 14, 15), OtaSession.pendingSeqs(10, 0b101, true, 100, 4))
        // never further than 31 ahead of next (the repeater keeps no more)
        val far = OtaSession.pendingSeqs(0, 0, true, 1000, 64)
        assertEquals(32, far.size)
        assertEquals(31, far.last())
        // all after next kept: only next
        assertEquals(listOf(3), OtaSession.pendingSeqs(3, -1, true, 1000, 8))
        // the end of the patch
        assertEquals(listOf(8, 9), OtaSession.pendingSeqs(8, 0, true, 10, 8))
    }

    @Test
    fun deliveredSaysWhatGotThere() {
        val s = st(10, 0b10)   // 12 kept
        assertTrue(OtaSession.delivered(9, s))
        assertFalse(OtaSession.delivered(10, s))
        assertFalse(OtaSession.delivered(11, s))
        assertTrue(OtaSession.delivered(12, s))
        assertFalse(OtaSession.delivered(12, st(10, 0b10, hasSack = false)))
        assertFalse(OtaSession.delivered(10 + 40, st(10, -1)))   // past what the sack covers
    }

    @Test
    fun windowGrowsWithoutLossAndHalvesWithLoss() {
        assertEquals(16, OtaSession.nextWindow(8, 0, 31))
        assertEquals(31, OtaSession.nextWindow(24, 0, 31))
        assertEquals(16, OtaSession.nextWindow(16, 0, 16))
        assertEquals(12, OtaSession.nextWindow(24, 3, 31))
        assertEquals(OtaSession.WINDOW_MIN, OtaSession.nextWindow(5, 1, 31))
    }

    @Test
    fun pieceSizeFollowsTheCompanionAndTheLink() {
        assertEquals(160 to true, OtaSession.loraChunk(true, 247))
        assertEquals(136 to false, OtaSession.loraChunk(false, 247))
        assertEquals(160 to true, OtaSession.loraChunk(true, 174))    // 1+6+4+160 in one write of mtu - 3
        assertEquals(136 to false, OtaSession.loraChunk(false, 176))  // 1+32+4+136
        assertEquals(128 to false, OtaSession.loraChunk(true, 173))   // fits neither: the old 128 (1+32+4+128)
        assertEquals(128 to false, OtaSession.loraChunk(false, 160))
    }

    @Test
    fun piecesFitThePacketAndTheFrame() {
        // CMD_SEND_OTA_DATA: 1 + 6 + 4 + 160 within the companion's 176-byte frame
        assertTrue(1 + 6 + OtaProtocol.data(0, ByteArray(OtaSession.CHUNK_SHORT)).size <= 176)
        // CMD_SEND_BINARY_REQ: 1 + 32 + 4 + 136
        assertTrue(1 + 32 + OtaProtocol.data(0, ByteArray(OtaSession.CHUNK_FULL_KEY)).size <= 176)
        // on air: hashes, MAC and the AES blocks of timestamp + request within MAX_PACKET_PAYLOAD 184 (Mesh::createDatagram)
        val plain = 4 + 4 + OtaSession.CHUNK_SHORT
        assertTrue(2 + 2 + (plain + 15) / 16 * 16 <= 184)
        // 136 takes the same 9 AES blocks as 128: the same time on air
        assertEquals(requestPacketSize(4 + OtaSession.CHUNK), requestPacketSize(4 + OtaSession.CHUNK_FULL_KEY))
    }

    @Test
    fun statusReadsTheSack() {
        val b = ByteBuffer.allocate(2 + 1 + 2 + 4 + 4 + 4).order(ByteOrder.LITTLE_ENDIAN)
        b.put(OtaProtocol.OP_STATUS.toByte()).put(0).put(1).putShort(7).putInt(896).putInt(2000).putInt(0b1011)
        val s = OtaProtocol.parseStatus(OtaProtocol.parse(b.array())!!)
        assertEquals(7, s.nextSeq)
        assertEquals(0b1011, s.sack)
        assertTrue(s.hasSack)
        val old = ByteBuffer.allocate(2 + 11).order(ByteOrder.LITTLE_ENDIAN)
        old.put(OtaProtocol.OP_STATUS.toByte()).put(0).put(1).putShort(7).putInt(896).putInt(2000)
        assertFalse(OtaProtocol.parseStatus(OtaProtocol.parse(old.array())!!).hasSack)
    }

    @Test
    fun theFastCompanionWaitsLess() {
        val t = 0.3
        assertEquals(0.6, OtaSession.packetDelaySecs(t), 1e-9)
        assertTrue(OtaSession.packetDelaySecs(t, fast = true) < 0.4)
        assertEquals(OtaSession.MIN_PACKET_GAP_SECS, OtaSession.packetDelaySecs(0.005, fast = true), 1e-9)
        val slow = estimateMinutes(SideRadio.DEFAULT, AirtimeBudget(0.1), 30_000)
        val fast = estimateMinutes(SideRadio.DEFAULT, AirtimeBudget(0.1), 30_000, OtaSession.CHUNK_SHORT, true, OtaSession.WINDOW_MAX_SACK)
        assertTrue(fast < slow * 0.6, "fast $fast slow $slow")
    }
}
