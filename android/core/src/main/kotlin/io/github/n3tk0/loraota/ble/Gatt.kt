package io.github.n3tk0.loraota.ble

import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock

/** One advertisement seen in a scan. [services]: 128-bit UUIDs, lower case. */
data class BleAdvert(val address: String, val name: String, val rssi: Int, val services: List<String> = emptyList())

class BleFailed(msg: String) : Exception(msg)

/**
 * Bluetooth LE as a central, the way the Windows program has it (its helper program on the Windows Bluetooth API).
 * UUIDs are full 128-bit strings in lower case; addresses "AA:BB:CC:DD:EE:FF".
 */
interface BleCentral {
    /** Scans for [ms], calling [onAdvert] for every advertisement (the same device many times). */
    suspend fun scan(ms: Long, onAdvert: (BleAdvert) -> Unit)

    /** Connects and discovers the services afresh (no cache). Throws [BleFailed]. */
    suspend fun connect(address: String, timeoutMs: Long = 20_000): GattLink

    /** Pairs with a PIN (a companion's 6 digits). True when paired (also when it already was). */
    suspend fun pair(address: String, pin: String): Boolean

    /** Forgets the pairing (a bootloader on the companion's address must not get its old bond). */
    suspend fun unpair(address: String)

    /** Whether the computer has a pairing with [address]. */
    suspend fun isPaired(address: String): Boolean
}

interface GattLink {
    val address: String
    /** The ATT MTU; a write carries at most mtu - 3 bytes. */
    val mtu: Int
    val isConnected: Boolean
    /** Called once when the link drops (not after [close]). */
    var onDisconnect: (() -> Unit)?

    suspend fun has(service: String, characteristic: String): Boolean
    suspend fun read(service: String, characteristic: String): ByteArray
    suspend fun write(service: String, characteristic: String, data: ByteArray, withResponse: Boolean)
    /** Notifications (or indications) of [characteristic] go to [onValue] from now on. */
    suspend fun subscribe(service: String, characteristic: String, onValue: (ByteArray) -> Unit)
    /** Asks for a short connection interval (faster transfers; Windows 11). False when it cannot. */
    suspend fun requestFast(): Boolean = false
    fun close()
    /** Like [close], but returns only once the link is really down (before connecting to the same address again). */
    suspend fun closeAndWait() = close()
}

/** The companion over Nordic UART on a [GattLink]: one write = one frame, one notification = one frame. */
class GattFrameLink(private val gatt: GattLink) : FrameLink {
    companion object {
        const val SERVICE = "6e400001-b5a3-f393-e0a9-e50e24dcca9e"
        const val RX = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"   // we write
        const val TX = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"   // it notifies

        suspend fun open(gatt: GattLink): GattFrameLink {
            if (!gatt.has(SERVICE, TX) || !gatt.has(SERVICE, RX)) throw BleFailed("no MeshCore companion service")
            val l = GattFrameLink(gatt)
            gatt.subscribe(SERVICE, TX) { l.frames.trySend(it) }
            return l
        }
    }

    private val writeLock = Mutex()
    override val frames = Channel<ByteArray>(Channel.UNLIMITED)
    override val mtu: Int get() = gatt.mtu
    override val isConnected: Boolean get() = gatt.isConnected
    val address: String get() = gatt.address

    override suspend fun send(frame: ByteArray, noResponse: Boolean) = writeLock.withLock {
        gatt.write(SERVICE, RX, frame, withResponse = !noResponse)
    }

    fun close() = gatt.close()
    suspend fun closeAndWait() = gatt.closeAndWait()
}
