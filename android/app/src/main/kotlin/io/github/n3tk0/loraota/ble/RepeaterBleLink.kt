package io.github.n3tk0.loraota.ble

import android.annotation.SuppressLint
import android.bluetooth.BluetoothManager
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.Context
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withTimeoutOrNull
import java.util.UUID

/**
 * The frames of a repeater's Bluetooth link (src/helpers/nrf52/RepeaterBle.h): [type][payload], cut into pieces
 * that each start with the type byte, bit 7 set while more pieces follow. A reply is [type][status][data].
 */
object RepeaterBleFrames {
    const val AUTH = 1
    const val CLI = 2
    const val REQ = 3
    const val OTA = 4
    const val MORE = 0x80

    const val OK = 0
    const val DENIED = 1
    const val BAD = 2

    /** The pieces of one frame for writes of at most [piece] bytes. */
    fun split(type: Int, payload: ByteArray, piece: Int): List<ByteArray> {
        val room = piece.coerceAtLeast(20) - 1
        val out = ArrayList<ByteArray>()
        var at = 0
        do {
            val n = minOf(room, payload.size - at)
            val more = at + n < payload.size
            out.add(byteArrayOf((type or if (more) MORE else 0).toByte()) + payload.copyOfRange(at, at + n))
            at += n
        } while (at < payload.size)
        return out
    }

    /** Puts notifications back together: [add] returns a whole reply [type][status][data...] when its last piece came. */
    class Joiner {
        private var part: ByteArray? = null

        fun add(piece: ByteArray): ByteArray? {
            if (piece.isEmpty()) return null
            val more = (piece[0].toInt() and MORE) != 0
            val cur = part
            val whole = if (cur == null) {
                piece.copyOf().also { it[0] = (it[0].toInt() and MORE.inv()).toByte() }
            } else {
                cur + piece.copyOfRange(1, piece.size)
            }
            if (whole.size > 4096) {   // a lost last piece: start over
                part = null
                return null
            }
            part = if (more) whole else null
            return if (more) null else whole
        }
    }

    /** `start ble` / `start ota` reply of our repeater: "OK - mac: AA:BB:CC:DD:EE:FF code: 0123456789ABCDEF ...". */
    class Opened(val address: String, val code: String)

    fun parseOpened(reply: String): Opened? {
        val m = Regex("""mac: ([0-9A-Fa-f]{2}(?::[0-9A-Fa-f]{2}){5}) code: ([0-9A-F]{16})""").find(reply) ?: return null
        return Opened(m.groupValues[1].uppercase(), m.groupValues[2])
    }
}

class RepeaterBleFailed(msg: String) : io.github.n3tk0.loraota.ota.OtaLinkLost(msg)

/**
 * The app's link to a repeater of our firmware over Bluetooth, opened with `start ble` over LoRa: its console,
 * the requests an admin sends over LoRa and the LoRa OTA packets, without the LoRa round trips.
 */
@SuppressLint("MissingPermission")
class RepeaterBleLink(private val context: Context, val address: String, val publicKey: ByteArray) : io.github.n3tk0.loraota.ota.OtaLink {
    companion object {
        val SERVICE: UUID = UUID.fromString("6d630001-b5a3-f393-e0a9-e50e24dcca9e")
        val RX: UUID = UUID.fromString("6d630002-b5a3-f393-e0a9-e50e24dcca9e")
        val TX: UUID = UUID.fromString("6d630003-b5a3-f393-e0a9-e50e24dcca9e")
        const val OTA_CHUNK = 224   // a DATA in one 244-byte piece: [type][0x40][op][seq u16][chunk]
    }

    override val otaChunk = OTA_CHUNK
    private val link = CompanionLink(context, SERVICE, RX, TX)
    private val lock = Mutex()
    private var joiner = RepeaterBleFrames.Joiner()
    @Volatile private var authed = false

    /** Connected and the code taken: requests may go this way. */
    val alive: Boolean get() = authed && link.isConnected

    /** Closed by [closeAfterUpdate]: the repeater restarts with the new firmware, nothing was lost. */
    @Volatile var updated = false
        private set

    override fun closeAfterUpdate() {
        updated = true
        close()
    }

    /** Called once when an open link drops (out of range, the window closed, a restart). */
    var onLost: (() -> Unit)? = null

    /** Scans up to [ms] for [address]: Android often fails a first connect to a device it has not seen advertising. */
    private suspend fun seen(ms: Long): Boolean {
        val scanner = (context.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager).adapter?.bluetoothLeScanner
            ?: return false
        val found = CompletableDeferred<Unit>()
        val cb = object : ScanCallback() {
            override fun onScanResult(callbackType: Int, r: ScanResult) {
                if (r.device.address.equals(address, ignoreCase = true)) found.complete(Unit)
            }
        }
        runCatching {
            scanner.startScan(null, ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build(), cb)
        }.onFailure { return false }
        return try {
            withTimeoutOrNull(ms) { found.await() } != null
        } finally {
            runCatching { scanner.stopScan(cb) }
        }
    }

    /** Finds, connects and sends the one-time [code]; true when the repeater took it and is the one asked for. */
    suspend fun connect(code: String, scanMs: Long = 6_000): Boolean {
        if (!seen(scanMs)) throw RepeaterBleFailed("not seen")
        val adapter = (context.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager).adapter
            ?: throw RepeaterBleFailed("Bluetooth")
        link.onDisconnect = null
        if (!link.connect(adapter.getRemoteDevice(address))) throw RepeaterBleFailed(link.lastError.ifEmpty { "connect" })
        // connected but not in yet: any way out of here (refused, wrong repeater, a Stop) closes the link, or the
        // repeater stays connected to us and does not advertise for a retry
        try {
            val r = exchange(RepeaterBleFrames.AUTH, code.toByteArray(), 5_000)
            if (r == null || r.status != RepeaterBleFrames.OK) throw RepeaterBleFailed(if (r == null) "no answer" else "code refused")
            if (r.data.size < 32 || !r.data.copyOf(32).contentEquals(publicKey)) throw RepeaterBleFailed("another repeater")
        } catch (e: Throwable) {
            close()
            throw e
        }
        authed = true
        link.onDisconnect = {
            val was = authed
            authed = false
            if (was) onLost?.invoke()
        }
        return true
    }

    class Reply(val type: Int, val status: Int, val data: ByteArray)

    private suspend fun write(type: Int, payload: ByteArray, noResponse: Boolean = false) {
        for (p in RepeaterBleFrames.split(type, payload, link.mtu - 3)) link.send(p, noResponse)
    }

    /** One frame and its reply (the same type), or null when none came in [timeoutMs] or the link is gone. */
    private suspend fun exchange(type: Int, payload: ByteArray, timeoutMs: Long): Reply? = lock.withLock {
        // replies to earlier frames that timed out: not for this one
        while (link.frames.tryReceive().isSuccess) { }
        joiner = RepeaterBleFrames.Joiner()   // and any half of one
        try {
            write(type, payload)
        } catch (e: IllegalStateException) {
            return null
        }
        withTimeoutOrNull(timeoutMs) {
            while (true) {
                val whole = joiner.add(link.frames.receive()) ?: continue
                if (whole.size < 2) continue
                val t = whole[0].toInt() and 0x7f
                if (t != type) continue
                return@withTimeoutOrNull Reply(t, whole[1].toInt() and 0xff, whole.copyOfRange(2, whole.size))
            }
            @Suppress("UNREACHABLE_CODE")
            null
        }
    }

    /** A console command and its reply text; null when none came. */
    suspend fun cli(command: String, timeoutMs: Long = 10_000): String? {
        val r = exchange(RepeaterBleFrames.CLI, command.toByteArray(), timeoutMs) ?: return null
        if (r.status != RepeaterBleFrames.OK) return null
        return String(r.data, Charsets.UTF_8)
    }

    /** A request as sent over LoRa ([data]: type byte + payload); its reply without the timestamp, as the companion gives it. */
    suspend fun request(data: ByteArray, timeoutMs: Long = 8_000): ByteArray? {
        val r = exchange(RepeaterBleFrames.REQ, data, timeoutMs) ?: return null
        return if (r.status == RepeaterBleFrames.OK) r.data else null
    }

    /** A LoRa OTA request (not DATA) and its reply. */
    override suspend fun ota(req: ByteArray, timeoutMs: Long): ByteArray? {
        val r = exchange(RepeaterBleFrames.OTA, req, timeoutMs) ?: return null
        return if (r.status == RepeaterBleFrames.OK) r.data else null
    }

    /** A LoRa OTA DATA (no reply): a write without response, the STATUS after a window says what got there. */
    override suspend fun otaData(req: ByteArray): Unit = lock.withLock {
        try {
            write(RepeaterBleFrames.OTA, req, noResponse = true)
        } catch (e: IllegalStateException) {
            throw RepeaterBleFailed("lost")
        }
    }

    /** Closes the link; an open one counts as lost (onLost), so whoever routes requests here stops doing so. */
    override fun close() {
        val was = authed
        authed = false
        link.onDisconnect = null
        link.close()
        if (was) onLost?.invoke()
    }
}
