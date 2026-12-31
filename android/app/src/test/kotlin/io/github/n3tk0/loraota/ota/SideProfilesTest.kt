package io.github.n3tk0.loraota.ota

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

class SideProfilesTest {
    private val euMain = 869_618
    private val fsk100 = SideRadio(869_525, 100_000, 0, 0)

    @Test
    fun fskRadioFormatsAndTimesLikeTheFirmware() {
        assertTrue(fsk100.isFsk)
        assertEquals("869.525,100,0,0", fsk100.cliArgs())
        assertEquals("GFSK 100 kbps", fsk100.label())
        assertEquals("LoRa SF7 / 125 kHz", SideRadio.DEFAULT.label())
        // 150 B: 32 + 32 + 8 + 1200 + 16 bits at 100 kbit/s
        assertEquals(0.01288, fsk100.airtime(150), 1e-6)
        // the same packet on the default LoRa side channel takes ~20x longer
        assertTrue(SideRadio.DEFAULT.airtime(150) > 15 * fsk100.airtime(150))
    }

    @Test
    fun beginCarriesGfskAsSfZeroAndBitRate() {
        val b = OtaProtocol.begin(1000, 2000, ByteArray(32), ByteArray(32), 128, fsk100, 90)
        val buf = java.nio.ByteBuffer.wrap(b).order(java.nio.ByteOrder.LITTLE_ENDIAN)
        assertEquals(869_525, buf.getInt(2 + 73))
        assertEquals(100_000, buf.getInt(2 + 77))
        assertEquals(0, b[2 + 81].toInt())
    }

    @Test
    fun sensitivityModel() {
        assertEquals(-124.5, SideProfiles.sensitivityDbm(SideRadio(869_470, 125_000, 7, 5)), 0.1)
        assertEquals(-116.5, SideProfiles.sensitivityDbm(SideRadio(869_525, 250_000, 5, 5)), 0.1)
        // GFSK 100 kbps: 234.3 kHz receiver
        assertEquals(234_300.0, SideProfiles.fskRxBwHz(100_000), 1.0)
        assertEquals(-104.3, SideProfiles.sensitivityDbm(fsk100), 0.2)
        assertEquals(117_300.0, SideProfiles.fskRxBwHz(50_000), 1.0)
    }

    @Test
    fun euProfilesStayInTheTenPercentBand() {
        for (p in SideProfiles.profiles(euMain, 869_470)) {
            val half = if (p.radio.isFsk) 85.0 else p.radio.bwHz / 2000.0   // GFSK 100: ~170 kHz
            assertTrue(p.radio.freqKhz - half >= 869_400 && p.radio.freqKhz + half <= 869_650, p.radio.label())
            assertTrue(p.radio.bwHz <= 250_000 || p.radio.isFsk)
        }
        // elsewhere: the side channel's own frequency, and 500 kHz LoRa
        val us = SideProfiles.profiles(915_000, 916_500)
        assertTrue(us.all { it.radio.freqKhz == 916_500 })
        assertTrue(us.any { it.radio.bwHz == 500_000 })
    }

    @Test
    fun linkUsesTheWeakerDirection() {
        // 62.5 kHz main channel: noise ~ -120 dBm
        assertEquals(-120.0, SideProfiles.noiseDbm(62_500), 0.1)
        assertEquals(-117.0, SideProfiles.linkDbm(null, 5.0, 3.0, 62_500)!!, 0.1)
        assertEquals(-90.0, SideProfiles.linkDbm(-90, 5.0, 12.0, 62_500)!!, 0.1)  // in: saturated, the RSSI stands for it
        assertEquals(-115.0, SideProfiles.linkDbm(-90, 12.0, 5.0, 62_500)!!, 0.1) // in: a real reading, weaker
        assertNull(SideProfiles.linkDbm(null, null, null, 62_500))
        assertEquals(-80.0, SideProfiles.linkDbm(-80, null, null, null)!!, 0.1)
    }

    @Test
    fun strongLinkPicksGfskOnlyWhenBothEndsCan() {
        val profiles = SideProfiles.profiles(euMain, 869_470)
        val strong = SideProfiles.options(profiles, -80.0, canFast = true)
        val best = SideProfiles.recommend(strong)
        assertNotNull(best)
        assertEquals(fsk100, best.profile.radio)
        // fallback for a lost GFSK link: the fastest LoRa that fits
        assertEquals(SideRadio(869_525, 250_000, 5, 5), SideProfiles.fallback(strong))

        val old = SideProfiles.options(profiles, -80.0, canFast = false)
        val bestOld = SideProfiles.recommend(old)!!
        assertFalse(bestOld.profile.fast)
        assertEquals(SideRadio(869_525, 250_000, 7, 5), bestOld.profile.radio)
    }

    @Test
    fun weakerLinksStepDown() {
        val profiles = SideProfiles.profiles(euMain, 869_470)
        fun pick(dbm: Double) = SideProfiles.recommend(SideProfiles.options(profiles, dbm, canFast = true))?.profile?.radio
        // GFSK with 6 dB to spare (sensitivity ~-104.3 / ~-107.3 dBm), LoRa with 10
        assertEquals(SideRadio(869_525, 100_000, 0, 0), pick(-98.0))
        assertEquals(SideRadio(869_525, 50_000, 0, 0), pick(-99.0))
        assertEquals(SideRadio(869_525, 50_000, 0, 0), pick(-101.0))
        assertEquals(SideRadio(869_525, 250_000, 5, 5), pick(-105.0))
        assertEquals(SideRadio(869_470, 125_000, 7, 5), pick(-113.0))
        assertEquals(SideRadio(869_470, 125_000, 9, 5), pick(-117.0))
        assertNull(pick(-125.0))
    }

    @Test
    fun fasterProfilesAreFaster() {
        val rates = SideProfiles.profiles(euMain, 869_470).map { SideProfiles.bytesPerSec(it.radio) }
        // GFSK 100 > GFSK 50 > SF5 > SF6 > SF7/250 > SF7/125 > SF9
        assertEquals(rates.sortedDescending(), rates)
        // the default LoRa side channel is several times slower than GFSK 100
        assertTrue(rates.first() > 4 * SideProfiles.bytesPerSec(SideRadio.DEFAULT))   // ~5x (packet pauses, STATUS round trips)
    }
}
