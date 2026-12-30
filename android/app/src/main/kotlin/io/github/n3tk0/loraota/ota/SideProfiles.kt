package io.github.n3tk0.loraota.ota

import kotlin.math.log10
import kotlin.math.max
import kotlin.math.min

/**
 * The side channel settings to choose from, fastest first, and the one the measured link allows.
 *
 * Sensitivity uses the same model as the fleet tools: thermal noise in the receiver's bandwidth, a 6 dB noise
 * figure and what the demodulator needs above the noise (LoRa: -2.5 dB per SF from -2.5 at SF5; GFSK: about 10 dB
 * in its RX bandwidth, see the firmware's SX126xFsk.h for that bandwidth). A choice needs [marginFor] over it on the
 * weaker direction, for fading and a phone held differently than at the measurement.
 *
 * GFSK and SF5/SF6 need an SX126x radio and our firmware from 2026-12 on both ends (the repeater says so in INFO,
 * the companion in `tempradio caps`); the rest works with any of our firmware.
 */
object SideProfiles {
    const val MARGIN_DB = 10.0
    /** GFSK: less (Petko 2026-12-30): a GFSK that is not heard falls back to LoRa within about a minute (firmware from 2026-12-30). */
    const val MARGIN_FSK_DB = 6.0

    fun marginFor(r: SideRadio) = if (r.isFsk) MARGIN_FSK_DB else MARGIN_DB
    /** LoRa SNR readings stop growing near +10 dB: above this a reading only says "at least". */
    const val SNR_SATURATED = 8.0
    private const val NF_DB = 6.0
    private const val FSK_SNR_DB = 10.0

    /** 869.40-869.65 MHz: 10 % duty, 500 mW; 250 kHz fits only centred here. */
    const val EU_WIDE_KHZ = 869_525
    const val EU_NARROW_KHZ = 869_470

    /** One choice; [fast]: needs GFSK / SF5-6 support on both ends. */
    data class Profile(val radio: SideRadio, val fast: Boolean)

    /** A profile with what the link says about it. [marginDb] null: no measurement. */
    data class Option(val profile: Profile, val sensitivityDbm: Double, val bytesPerSec: Double, val marginDb: Double?,
                      val available: Boolean) {
        val need get() = marginFor(profile.radio)
        val fits get() = available && marginDb != null && marginDb >= need
    }

    fun isEu868(freqKhz: Int) = freqKhz in 863_000..870_000

    /**
     * The profiles for a network on [mainFreqKhz] (the companion's normal frequency). In the EU 868 band they have
     * their own centres in 869.40-869.65; elsewhere they keep [sideFreqKhz] (the side channel's frequency as set) and
     * add 500 kHz LoRa: the local rules are the user's to check.
     */
    fun profiles(mainFreqKhz: Int?, sideFreqKhz: Int): List<Profile> {
        val eu = mainFreqKhz == null || isEu868(mainFreqKhz)
        val wide = if (eu) EU_WIDE_KHZ else sideFreqKhz
        val narrow = if (eu) EU_NARROW_KHZ else sideFreqKhz
        val list = mutableListOf(
            Profile(SideRadio(wide, 100_000, 0, 0), true),
            Profile(SideRadio(wide, 50_000, 0, 0), true),
        )
        if (!eu) {
            list += Profile(SideRadio(wide, 500_000, 5, 5), true)
            list += Profile(SideRadio(wide, 500_000, 7, 5), false)
        }
        list += Profile(SideRadio(wide, 250_000, 5, 5), true)
        list += Profile(SideRadio(wide, 250_000, 6, 5), true)
        list += Profile(SideRadio(wide, 250_000, 7, 5), false)
        list += Profile(SideRadio(narrow, 125_000, 7, 5), false)
        list += Profile(SideRadio(narrow, 125_000, 9, 5), false)
        return list
    }

    /** The narrowest SX126x GFSK RX bandwidth for [bps] (SX126xFsk.h: signal, 0.35 x deviation, 20 kHz crystal error). */
    fun fskRxBwHz(bps: Int): Double {
        val kbps = bps / 1000.0
        val need = kbps + 2 * 0.35 * kbps + 20.0
        val bws = doubleArrayOf(4.8, 5.8, 7.3, 9.7, 11.7, 14.6, 19.5, 23.4, 29.3, 39.0, 46.9, 58.6, 78.2, 93.8, 117.3,
            156.2, 187.2, 234.3, 312.0, 373.6, 467.0)
        return (bws.firstOrNull { it >= need } ?: 467.0) * 1000.0
    }

    fun sensitivityDbm(r: SideRadio): Double {
        if (r.isFsk) return -174.0 + 10 * log10(fskRxBwHz(r.bwHz)) + NF_DB + FSK_SNR_DB
        val snr = -2.5 * (r.sf - 4)   // SF5 -2.5 ... SF12 -20
        return -174.0 + 10 * log10(r.bwHz.toDouble()) + NF_DB + snr
    }

    /** The noise in a LoRa receiver of [bwHz], to turn a LoRa SNR into a signal level. */
    fun noiseDbm(bwHz: Int): Double = -174.0 + 10 * log10(bwHz.toDouble()) + NF_DB

    /** Delta bytes a second, as the session sends them (packet, then a pause, a STATUS per window). */
    fun bytesPerSec(r: SideRadio): Double {
        val t = r.airtime(requestPacketSize(4 + OtaSession.CHUNK))
        val perPacket = OtaSession.packetDelaySecs(t)
        val status = OtaSession.windowOverheadSecs(r)
        return OtaSession.CHUNK * OtaSession.WINDOW / (perPacket * OtaSession.WINDOW + status)
    }

    /**
     * What the link measurements say, as the weaker direction's signal in dBm; null with nothing measured.
     * [outRssi]: what the repeater heard us with (its status); [outSnr]/[inSnr]: the trace, on the normal channel
     * of [mainBwHz]. An SNR near its ceiling only gives a lower bound: there the repeater's RSSI stands for both ways.
     */
    fun linkDbm(outRssi: Int?, outSnr: Double?, inSnr: Double?, mainBwHz: Int?): Double? {
        val noise = mainBwHz?.takeIf { it > 0 }?.let { noiseDbm(it) }
        val out = outRssi?.toDouble() ?: if (noise != null && outSnr != null) noise + outSnr else null
        var inn = if (noise != null && inSnr != null) noise + inSnr else null
        if (inn != null && inSnr != null && inSnr >= SNR_SATURATED && outRssi != null) inn = max(inn, outRssi.toDouble())
        return when {
            out != null && inn != null -> min(out, inn)
            else -> out ?: inn
        }
    }

    /** Every profile with its margin; [canFast]: both ends can do GFSK / SF5-6. */
    fun options(profiles: List<Profile>, linkDbm: Double?, canFast: Boolean): List<Option> = profiles.map { p ->
        val sens = sensitivityDbm(p.radio)
        Option(p, sens, bytesPerSec(p.radio), linkDbm?.let { it - sens }, canFast || !p.fast)
    }

    /** The fastest profile the link allows with [marginFor] to spare; null when nothing was measured or none fits. */
    fun recommend(options: List<Option>): Option? = options.filter { it.fits }.maxByOrNull { it.bytesPerSec }

    /**
     * When the update starts on GFSK: the LoRa setting to go on with if GFSK is lost half way (the fastest LoRa one
     * that fits, else the narrow default).
     */
    fun fallback(options: List<Option>): SideRadio? {
        val lora = options.filter { !it.profile.radio.isFsk && it.available }
        return (lora.filter { it.fits }.maxByOrNull { it.bytesPerSec } ?: lora.lastOrNull { it.profile.radio.sf == 7 })?.profile?.radio
    }
}
