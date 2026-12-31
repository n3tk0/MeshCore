package io.github.n3tk0.loraota.gps

import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.UUID
import kotlin.math.roundToInt

/**
 * The companion's phone-location characteristic (firmware: src/helpers/PhoneLocation.h).
 * It is a characteristic of its own, so the app writes it next to the messaging app (over the same
 * Bluetooth link when that app runs on this phone, or over the companion's second link) and never
 * puts a frame into that app's UART stream.
 */
object PhoneLocationFrame {
    val SERVICE: UUID = UUID.fromString("6d630100-5048-4f4e-454c-4f4341544e31")
    val CHAR: UUID = UUID.fromString("6d630101-5048-4f4e-454c-4f4341544e31")
    const val WRITE_LEN = 15

    const val STATE_NONE = 0
    const val STATE_USED = 1
    const val STATE_OWN_GPS = 2
    const val STATE_REJECTED = 3

    /** lat/lon in degrees; alt in metres; accuracy in metres; age of the fix in seconds. */
    fun encode(lat: Double, lon: Double, altM: Double?, accM: Float?, ageS: Long): ByteArray {
        require(lat in -90.0..90.0 && lon in -180.0..180.0) { "coordinates out of range" }
        val b = ByteBuffer.allocate(WRITE_LEN).order(ByteOrder.LITTLE_ENDIAN)
        b.put(1)
        b.putInt((lat * 1e6).roundToInt())
        b.putInt((lon * 1e6).roundToInt())
        b.putShort((altM ?: 0.0).roundToInt().coerceIn(-32768, 32767).toShort())
        b.putShort((accM ?: 0f).roundToInt().coerceIn(0, 65535).toShort())
        b.putShort(ageS.coerceIn(0, 65535).toInt().toShort())
        return b.array()
    }

    const val STATUS_LEN = 8

    /** [writes]: how many writes the companion has handled (mod 256); it changes once ours is. */
    data class Status(val state: Int, val ageS: Int?, val writes: Int)

    /** What a read of the characteristic returns; null when it is not the 8-byte state (e.g. a 15-byte write echoed). */
    fun decodeStatus(v: ByteArray?): Status? {
        if (v == null || v.size != STATUS_LEN || v[0].toInt() != 1) return null
        val age = (v[2].toInt() and 0xff) or ((v[3].toInt() and 0xff) shl 8)
        return Status(v[1].toInt() and 0xff, if (age == 0xFFFF) null else age, v[4].toInt() and 0xff)
    }
}
