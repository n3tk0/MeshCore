package io.github.n3tk0.loraota.flash

import io.github.n3tk0.loraota.ble.BleAdvert
import io.github.n3tk0.loraota.ble.BleCentral
import io.github.n3tk0.loraota.ble.BleFailed
import io.github.n3tk0.loraota.ble.GattLink
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.NonCancellable
import kotlinx.coroutines.withContext
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.delay
import kotlinx.coroutines.withTimeoutOrNull
import org.json.JSONObject
import java.io.ByteArrayInputStream
import java.util.zip.ZipInputStream

/**
 * The image of a Nordic DFU .zip: its init packet (.dat), image (.bin) and [type]: the application, or the
 * bootloader alone ([isBootloader]; the bootloader copies itself over via the MBR and restarts).
 */
class DfuPackage(val dat: ByteArray, val bin: ByteArray, val type: Int = LegacyDfu.TYPE_APPLICATION) {
    val isBootloader get() = type == LegacyDfu.TYPE_BOOTLOADER

    companion object {
        /** Reads manifest.json and the application's (else the bootloader's) two files; anything else is refused. */
        fun read(zip: ByteArray): DfuPackage {
            val files = HashMap<String, ByteArray>()
            ZipInputStream(ByteArrayInputStream(zip)).use { z ->
                while (true) {
                    val e = z.nextEntry ?: break
                    if (!e.isDirectory) files[e.name.substringAfterLast('/')] = z.readBytes()
                }
            }
            val manifest = files["manifest.json"] ?: throw IllegalArgumentException("no manifest.json in the .zip")
            val m = JSONObject(String(manifest)).getJSONObject("manifest")
            val (app, type) = m.optJSONObject("application")?.let { it to LegacyDfu.TYPE_APPLICATION }
                ?: m.optJSONObject("bootloader")?.let { it to LegacyDfu.TYPE_BOOTLOADER }
                ?: throw IllegalArgumentException("the .zip has neither an application nor a bootloader (SoftDevice packages are not supported)")
            val dat = files[app.getString("dat_file")] ?: throw IllegalArgumentException("no ${app.getString("dat_file")} in the .zip")
            val bin = files[app.getString("bin_file")] ?: throw IllegalArgumentException("no ${app.getString("bin_file")} in the .zip")
            return DfuPackage(dat, bin, type)
        }
    }
}

/**
 * Nordic legacy DFU (SDK 11), what the Adafruit / OTAFIX bootloader of every nRF52 MeshCore board speaks. On Android
 * the Nordic library does this; on Windows this does it over [BleCentral]. Also the buttonless jump: a running
 * MeshCore app with the Adafruit DFU service restarts into its bootloader, which advertises on the same address or
 * on address + 1 (after it dropped the app's bond).
 */
class LegacyDfu(
    private val central: BleCentral,
    private val log: (String) -> Unit,
    private val progress: (sent: Int, total: Int) -> Unit,
    /** Packets between receipts from the bootloader: more is faster, too many can stall it. */
    private val prn: Int = PRN,
) {
    companion object {
        const val SERVICE = "00001530-1212-efde-1523-785feabcd123"
        const val CP = "00001531-1212-efde-1523-785feabcd123"
        const val PACKET = "00001532-1212-efde-1523-785feabcd123"
        const val VERSION = "00001534-1212-efde-1523-785feabcd123"

        const val OP_START = 1
        const val OP_INIT = 2
        const val OP_RECEIVE = 3
        const val OP_VALIDATE = 4
        const val OP_ACTIVATE = 5
        const val OP_PRN = 8
        const val OP_RESPONSE = 0x10
        const val OP_PRN_NOTIF = 0x11
        const val TYPE_BOOTLOADER = 2
        const val TYPE_APPLICATION = 4
        const val PRN = 10
        const val CHUNK = 20          // the bootloader takes 20 bytes a packet, whatever the MTU
        const val BOOTLOADER_SCAN_MS = 30_000L   // it may copy the running app to QSPI first (~15 s)

        val STATUS = mapOf(1 to "OK", 2 to "invalid state", 3 to "not supported", 4 to "data size exceeds limit",
            5 to "CRC error", 6 to "operation failed")

        /** The address a bootloader advertises on after it dropped the app's bond. */
        fun plusOne(address: String): String {
            val a = address.uppercase()
            return a.substring(0, 15) + "%02X".format(java.util.Locale.US, (a.substring(15).toInt(16) + 1) and 0xFF)
        }

        /** The 12-byte size packet of START: SoftDevice, bootloader, application ([size] in its slot by [type]). */
        fun sizes(size: Int, type: Int = TYPE_APPLICATION): ByteArray = ByteArray(12).also {
            val at = if (type == TYPE_BOOTLOADER) 4 else 8
            for (i in 0 until 4) it[at + i] = (size ushr (8 * i)).toByte()
        }

        fun isDfuAdvert(a: BleAdvert) = a.name.endsWith("_OTA", ignoreCase = true) || BoardCheck.isBootloaderName(a.name) ||
            SERVICE in a.services
    }

    class DfuFailed(msg: String) : Exception(msg)

    /**
     * Flashes [pkg] to the device on [address]: a running app jumps to its bootloader first. [paired]: the computer
     * has a pairing with it (a companion); a bootloader on the same address then gets it removed first, else
     * Windows talks to it with the app's keys. Up to 3 tries; a bootloader left waiting is found again.
     * Returns the Bluetooth address the bootloader was flashed on (may be [address] + 1).
     */
    suspend fun flash(address: String, pkg: DfuPackage, paired: Boolean): String {
        var last: Exception? = null
        for (attempt in 1..3) {
            try {
                val boot = if (attempt == 1) toBootloader(address, paired) else findBootloader(address, paired)
                    ?: throw (last ?: DfuFailed("no bootloader found"))
                val bootAddr = boot.address
                transfer(boot, pkg)
                return bootAddr
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                last = e
                if (attempt == 3) throw e
                log("[dfu] ${e.message}: try ${attempt + 1} of 3")
                progress(0, pkg.bin.size)
                delay(2_000)
            }
        }
        throw (last ?: DfuFailed("no bootloader found"))
    }

    /** Connects; a running app is sent to its bootloader, which is then looked for. Returns the bootloader's link. */
    private suspend fun toBootloader(address: String, paired: Boolean): GattLink {
        log("[dfu] connecting to $address")
        val g = central.connect(address)
        if (!g.has(SERVICE, CP)) {
            g.close()
            throw DfuFailed("the device has no DFU service")
        }
        if (isBootloader(g)) return g
        log("[dfu] running app: restarting it into the bootloader")
        try {
            g.subscribe(SERVICE, CP) {}
            g.write(SERVICE, CP, byteArrayOf(OP_START.toByte(), TYPE_APPLICATION.toByte()), withResponse = true)
        } catch (e: CancellationException) {
            throw e
        } catch (_: Exception) {
            // the app restarts at once: the write's answer may never come
        } finally {
            // wait until the link is really down: the bootloader may come up on the same address
            withContext(NonCancellable) { runCatching { g.closeAndWait() } }
        }
        delay(1_500)
        return findBootloader(address, paired) ?: throw DfuFailed("the bootloader did not show up")
    }

    private suspend fun isBootloader(g: GattLink): Boolean {
        if (!g.has(SERVICE, VERSION)) return true   // a bootloader of SDK 6-7 has no version characteristic
        val v = runCatching { g.read(SERVICE, VERSION) }.getOrNull() ?: return true
        val version = if (v.size >= 2) (v[0].toInt() and 0xff) or ((v[1].toInt() and 0xff) shl 8) else -1
        log("[dfu] DFU version 0x%04x".format(version))
        return version != 1   // 1: the application's buttonless service
    }

    /**
     * Scans for the bootloader on [address] or address + 1 (any name); when neither, the only bootloader near by.
     * Connects and returns it, null when none answers.
     */
    private suspend fun findBootloader(address: String, paired: Boolean): GattLink? {
        val plus = plusOne(address)
        log("[dfu] looking for the bootloader (${BOOTLOADER_SCAN_MS / 1000} s; it may first save the running firmware)")
        val seen = LinkedHashMap<String, BleAdvert>()
        val deadline = System.currentTimeMillis() + BOOTLOADER_SCAN_MS
        var hit: BleAdvert? = null
        while (hit == null && System.currentTimeMillis() < deadline) {
            val found = ArrayList<BleAdvert>()
            central.scan(3_000) { a ->
                if (isDfuAdvert(a) || a.address.equals(plus, true)) synchronized(found) { found.add(a) }
            }
            synchronized(found) { for (a in found) seen[a.address.uppercase()] = a }
            hit = seen[plus] ?: seen[address.uppercase()]?.takeIf { isDfuAdvert(it) }
        }
        if (hit == null) hit = seen.values.filter { BoardCheck.isBootloaderName(it.name) }.singleOrNull()
        if (hit == null) {
            log("[dfu] no bootloader found (${seen.size} DFU devices near by)")
            return null
        }
        log("[dfu] bootloader ${hit.name.ifEmpty { "?" }} on ${hit.address}")
        if (paired && hit.address.equals(address, true)) {
            // the bootloader on the app's address: Windows would use the app's pairing and stale services
            runCatching { central.unpair(address) }
            log("[dfu] pairing with $address removed for the bootloader")
        }
        return central.connect(hit.address)
    }

    private suspend fun transfer(g: GattLink, pkg: DfuPackage) {
        val q = Channel<ByteArray>(Channel.UNLIMITED)
        try {
            g.subscribe(SERVICE, CP) { q.trySend(it) }
            if (g.requestFast()) log("[dfu] fast connection asked")
            suspend fun cp(vararg b: Int) = g.write(SERVICE, CP, ByteArray(b.size) { b[it].toByte() }, withResponse = true)
            suspend fun packet(d: ByteArray) = g.write(SERVICE, PACKET, d, withResponse = false)
            suspend fun response(op: Int, ms: Long) = withTimeoutOrNull(ms) {
                while (true) {
                    val d = q.receive()
                    if (d.size >= 3 && (d[0].toInt() and 0xff) == OP_RESPONSE && d[1].toInt() == op) {
                        val st = d[2].toInt() and 0xff
                        if (st != 1) throw DfuFailed("step $op refused: ${STATUS[st] ?: st}")
                        return@withTimeoutOrNull
                    }
                }
            } ?: throw DfuFailed("no answer to step $op")

            val img = pkg.bin
            if (pkg.isBootloader) log("[dfu] start: new bootloader (${img.size} bytes)")
            else log("[dfu] start: the bootloader erases the old firmware")
            cp(OP_START, pkg.type)
            packet(sizes(img.size, pkg.type))
            response(OP_START, 60_000)
            cp(OP_INIT, 0)
            // 20-byte packets: the legacy DFU PACKET characteristic takes no more without a bigger MTU
            for (i in pkg.dat.indices step CHUNK) packet(pkg.dat.copyOfRange(i, minOf(i + CHUNK, pkg.dat.size)))
            cp(OP_INIT, 1)
            response(OP_INIT, 30_000)
            cp(OP_PRN, prn and 0xff, (prn ushr 8) and 0xff)
            cp(OP_RECEIVE)
            log("[dfu] sending ${img.size} bytes")
            var sent = 0
            var n = 0
            val t0 = System.currentTimeMillis()
            while (sent < img.size) {
                val len = minOf(CHUNK, img.size - sent)
                packet(img.copyOfRange(sent, sent + len))
                sent += len
                n++
                if (n % prn == 0 && sent < img.size) {
                    // withTimeoutOrNull: a plain timeout would be a CancellationException and look like Stop (no retry)
                    withTimeoutOrNull(30_000) {
                        while (true) {
                            val d = q.receive()
                            if (d.isEmpty()) continue
                            if ((d[0].toInt() and 0xff) == OP_PRN_NOTIF) break
                            if ((d[0].toInt() and 0xff) == OP_RESPONSE && d.size >= 3 && d[2].toInt() != 1)
                                throw DfuFailed("transfer refused: ${STATUS[d[2].toInt() and 0xff] ?: d[2]}")
                        }
                    } ?: throw DfuFailed("no receipt from the bootloader after $sent bytes")
                    progress(sent, img.size)
                }
            }
            progress(img.size, img.size)
            response(OP_RECEIVE, 60_000)
            val secs = (System.currentTimeMillis() - t0) / 1000.0
            log("[dfu] sent in %.0f s (%.1f KB/s), validating".format(secs, img.size / 1024.0 / maxOf(secs, 0.001)))
            cp(OP_VALIDATE)
            response(OP_VALIDATE, 30_000)
            log("[dfu] activate and restart")
            try {
                cp(OP_ACTIVATE)
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) {
                // the board restarts at once
            }
        } catch (e: BleFailed) {
            throw DfuFailed(e.message ?: "Bluetooth error")
        } finally {
            g.close()
        }
    }
}
