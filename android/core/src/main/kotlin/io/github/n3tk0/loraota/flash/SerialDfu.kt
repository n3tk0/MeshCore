package io.github.n3tk0.loraota.flash

import java.io.ByteArrayOutputStream
import java.io.IOException

/** An open serial port. Both calls block; they throw [IOException] when the device is gone. */
interface SerialLink : AutoCloseable {
    fun write(data: ByteArray)

    /** What came in, or nothing after about [timeoutMs]. */
    fun read(timeoutMs: Int): ByteArray
}

/**
 * Nordic's legacy DFU over the USB serial port of the Adafruit / OTAFIX bootloader, what `adafruit-nrfutil dfu serial`
 * speaks: HCI packets in SLIP frames, each acknowledged with the number of the next one expected.
 * The bootloader says nothing else: a packet it refuses restarts the board.
 */
class SerialDfu(
    private val link: SerialLink,
    private val log: (String) -> Unit,
    private val progress: (sent: Int, total: Int) -> Unit = { _, _ -> },
    /** Called between packets: throws to stop. */
    private val check: () -> Unit = {},
    private val sleep: (Long) -> Unit = { Thread.sleep(it) },
    private val ackMs: Long = 3_000,
) {
    companion object {
        const val CHUNK = 512
        private const val END = 0xC0
        private const val ESC = 0xDB
        private const val INIT = 1
        private const val START = 3
        private const val DATA = 4
        private const val STOP = 5
        private const val TRIES = 4

        // as adafruit-nrfutil: the bootloader's CPU stands still while the flash is erased or written
        private const val PAGE = 4096
        private const val PAGE_ERASE_MS = 90L
        private const val PAGE_WRITE_MS = 103L

        private fun int32(v: Int) = ByteArray(4) { (v ushr (8 * it)).toByte() }

        /** One packet as it goes on the wire. */
        fun frame(seq: Int, payload: ByteArray): ByteArray {
            val h = ByteArray(4)
            h[0] = (seq or (((seq + 1) and 7) shl 3) or 0x40 or 0x80).toByte()   // with a CRC, reliable
            h[1] = (14 or ((payload.size and 0xF) shl 4)).toByte()                // vendor specific
            h[2] = (payload.size ushr 4).toByte()
            h[3] = (-(h[0] + h[1] + h[2])).toByte()
            val body = h + payload
            val crc = Uf2.crc16(body)
            val out = ByteArrayOutputStream()
            out.write(END)
            for (b in body + byteArrayOf(crc.toByte(), (crc ushr 8).toByte())) when (b.toInt() and 0xFF) {
                END -> { out.write(ESC); out.write(0xDC) }
                ESC -> { out.write(ESC); out.write(0xDD) }
                else -> out.write(b.toInt())
            }
            out.write(END)
            return out.toByteArray()
        }

        /** The acknowledged number in [raw] (the newest whole acknowledgement), or null. */
        fun ack(raw: ByteArray): Int? {
            var found: Int? = null
            val cur = ArrayList<Int>()
            var esc = false
            for (b in raw) {
                val v = b.toInt() and 0xFF
                when {
                    v == END -> {
                        if (cur.size == 4 && cur.sum() and 0xFF == 0 && cur[1] == 0 && cur[2] == 0) found = (cur[0] ushr 3) and 7
                        cur.clear()
                        esc = false
                    }
                    v == ESC -> esc = true
                    esc -> { cur.add(if (v == 0xDC) END else ESC); esc = false }
                    else -> cur.add(v)
                }
            }
            return found
        }

        /** Out of turn on purpose: the bootloader drops it and answers which packet it expects; an app ignores it. */
        val PROBE = frame(0, ByteArray(4))
    }

    private var seq = 1

    private fun readAck(ms: Long, want: Int? = null): Int? {
        val got = ByteArrayOutputStream()
        val until = System.nanoTime() + ms * 1_000_000
        var last: Int? = null
        do {
            check()
            val d = link.read(50)
            if (d.isEmpty()) continue
            got.write(d)
            last = ack(got.toByteArray()) ?: last
            if (last != null && (want == null || last == want)) return last
        } while (System.nanoTime() < until)
        return if (want == null) last else null
    }

    /**
     * The number of the packet the bootloader waits for, or null: no bootloader answers here. 1: nothing sent yet (or,
     * one time in eight, a flash that broke off: its bootloader then restarts at the next start packet).
     */
    fun probe(ms: Long = 700): Int? {
        link.write(PROBE)
        return readAck(ms)
    }

    private fun send(payload: ByteArray) {
        val f = frame(seq, payload)
        val next = (seq + 1) and 7
        repeat(TRIES) { n ->
            check()
            if (n > 0) log("[usb dfu] packet sent again (${n + 1} of $TRIES)")
            link.write(f)
            // a packet that got through but whose answer was lost: sent again it is dropped and answered the same
            if (readAck(ackMs, next) != null) {
                seq = next
                return
            }
        }
        throw IOException("the bootloader does not answer")
    }

    /** Writes the application in [pkg]; the board then restarts into it. */
    fun send(pkg: DfuPackage) {
        require(!pkg.isBootloader) { "a bootloader does not go over USB DFU" }
        val img = pkg.bin
        require(img.isNotEmpty() && img.size % 4 == 0) { "the image is not a whole number of words" }
        log("[usb dfu] start: the bootloader erases the old firmware")
        progress(0, img.size)
        send(int32(START) + int32(LegacyDfu.TYPE_APPLICATION) + LegacyDfu.sizes(img.size))
        pause(maxOf(500L, (img.size / PAGE + 1) * PAGE_ERASE_MS))
        send(int32(INIT) + pkg.dat + ByteArray(2))
        log("[usb dfu] sending ${img.size} bytes")
        val t0 = System.nanoTime()
        for ((i, at) in (img.indices step CHUNK).withIndex()) {
            val end = minOf(at + CHUNK, img.size)
            send(int32(DATA) + img.copyOfRange(at, end))
            progress(end, img.size)
            if (i % (PAGE / CHUNK) == 0) sleep(PAGE_WRITE_MS)
        }
        sleep(PAGE_WRITE_MS)
        try {
            send(int32(STOP))
        } catch (_: IOException) {
            log("[usb dfu] no answer to the last packet: the board may have restarted already")
        }
        val s = (System.nanoTime() - t0) / 1e9
        log("[usb dfu] sent in %.0f s (%.1f KB/s)".format(java.util.Locale.US, s, img.size / 1024.0 / maxOf(s, 0.001)))
    }

    private fun pause(ms: Long) {
        var left = ms
        while (left > 0) {
            check()
            sleep(minOf(left, 100))
            left -= 100
        }
    }
}
