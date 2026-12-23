package io.github.n3tk0.loraota.ble

import io.github.n3tk0.loraota.ota.OtaLink
import kotlinx.coroutines.channels.Channel

/**
 * The companion's link, one write = one command frame, one notification = one reply or push frame.
 * Android: CompanionLink (Nordic UART over the phone's Bluetooth); Windows: the Bluetooth helper program.
 */
interface FrameLink {
    val frames: Channel<ByteArray>
    /** The ATT MTU: a write carries at most mtu - 3 bytes. */
    val mtu: Int
    val isConnected: Boolean
    suspend fun send(frame: ByteArray, noResponse: Boolean = false)
}

/** A repeater reached directly over Bluetooth (`start ble`); Android: RepeaterBleLink. */
interface RepeaterBleRoute : OtaLink {
    val publicKey: ByteArray
    val alive: Boolean
    suspend fun cli(command: String, timeoutMs: Long = 10_000): String?
    suspend fun request(data: ByteArray, timeoutMs: Long = 8_000): ByteArray?
}
