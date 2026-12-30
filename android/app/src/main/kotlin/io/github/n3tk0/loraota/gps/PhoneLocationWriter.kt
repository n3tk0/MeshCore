package io.github.n3tk0.loraota.gps

import android.annotation.SuppressLint
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothGattCallback
import android.bluetooth.BluetoothGattCharacteristic
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothProfile
import android.bluetooth.BluetoothStatusCodes
import android.content.Context
import android.os.Build
import io.github.n3tk0.loraota.ble.refreshGattCache
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.delay
import kotlinx.coroutines.withTimeoutOrNull

/**
 * One write of the phone's position to the companion: connect, find the characteristic, read the state,
 * write, read again until the companion has handled it, disconnect. When the messaging app on this phone
 * holds the companion, Android carries this over the same link; from another device the companion lets it
 * in as its second link.
 */
class PhoneLocationWriter(private val ctx: Context) {
    enum class Error { NO_BLUETOOTH, CONNECT, NOT_PAIRED, NO_SUPPORT, WRITE }
    class Failure(val error: Error, val detail: String = "") : Exception(error.name + if (detail.isEmpty()) "" else ": $detail")

    /** The companion's state after our write; null when it did not answer in time (the write itself went through). */
    suspend fun send(address: String, payload: ByteArray): PhoneLocationFrame.Status? {
        for (attempt in 1..2) {
            try {
                return sendOnce(address, payload, refresh = attempt == 2)
            } catch (e: Failure) {
                // GATT 133 (a busy stack) or a service list cached from older firmware: once more
                val again = attempt == 1 && (e.error == Error.CONNECT && e.detail.contains("133") || e.error == Error.NO_SUPPORT)
                if (!again) throw e
                delay(400)
            }
        }
        throw Failure(Error.CONNECT)
    }

    @SuppressLint("MissingPermission")
    private suspend fun sendOnce(address: String, payload: ByteArray, refresh: Boolean): PhoneLocationFrame.Status? {
        val adapter = (ctx.getSystemService(Context.BLUETOOTH_SERVICE) as? BluetoothManager)?.adapter
            ?: throw Failure(Error.NO_BLUETOOTH)
        if (!adapter.isEnabled || !BluetoothAdapter.checkBluetoothAddress(address)) throw Failure(Error.NO_BLUETOOTH)
        val device: BluetoothDevice = adapter.getRemoteDevice(address)
        // never from here: a pairing request (the PIN) would pop up out of nowhere; the app's Connect pairs
        if (device.bondState != BluetoothDevice.BOND_BONDED) throw Failure(Error.NOT_PAIRED, "not bonded")

        val connected = CompletableDeferred<Boolean>()
        var discovered = CompletableDeferred<Boolean>()
        var written = CompletableDeferred<Int>()
        var read = CompletableDeferred<ByteArray?>()
        var lastStatus = 0

        val cb = object : BluetoothGattCallback() {
            override fun onConnectionStateChange(g: BluetoothGatt, status: Int, newState: Int) {
                lastStatus = status
                if (newState == BluetoothProfile.STATE_CONNECTED && status == BluetoothGatt.GATT_SUCCESS) {
                    connected.complete(true)
                } else if (newState == BluetoothProfile.STATE_DISCONNECTED) {
                    connected.complete(false)
                    discovered.complete(false)
                    written.complete(-1)
                    read.complete(null)
                }
            }
            override fun onServicesDiscovered(g: BluetoothGatt, status: Int) {
                discovered.complete(status == BluetoothGatt.GATT_SUCCESS)
            }
            override fun onCharacteristicWrite(g: BluetoothGatt, c: BluetoothGattCharacteristic, status: Int) {
                written.complete(status)
            }
            @Deprecated("API < 33")
            override fun onCharacteristicRead(g: BluetoothGatt, c: BluetoothGattCharacteristic, status: Int) {
                @Suppress("DEPRECATION")
                read.complete(if (status == BluetoothGatt.GATT_SUCCESS) c.value else null)
            }
            override fun onCharacteristicRead(g: BluetoothGatt, c: BluetoothGattCharacteristic, value: ByteArray, status: Int) {
                read.complete(if (status == BluetoothGatt.GATT_SUCCESS) value else null)
            }
        }

        val gatt = device.connectGatt(ctx, false, cb, BluetoothDevice.TRANSPORT_LE) ?: throw Failure(Error.CONNECT, "connectGatt null")
        try {
            if (withTimeoutOrNull(20_000) { connected.await() } != true) throw Failure(Error.CONNECT, "status $lastStatus")
            if (refresh) {   // the second try: the cached service list may be from older firmware
                refreshGattCache(gatt)
                delay(300)
            }
            discovered = CompletableDeferred()
            if (!gatt.discoverServices() || withTimeoutOrNull(15_000) { discovered.await() } != true) {
                throw Failure(Error.CONNECT, "services")
            }
            // nRF52: a service of its own; ESP32: in the UART service
            val c = gatt.getService(PhoneLocationFrame.SERVICE)?.getCharacteristic(PhoneLocationFrame.CHAR)
                ?: gatt.services.firstNotNullOfOrNull { it.getCharacteristic(PhoneLocationFrame.CHAR) }
                ?: throw Failure(Error.NO_SUPPORT)

            suspend fun readStatus(): PhoneLocationFrame.Status? {
                read = CompletableDeferred()
                if (!gatt.readCharacteristic(c)) return null
                return PhoneLocationFrame.decodeStatus(withTimeoutOrNull(5_000) { read.await() })
            }

            // the count before: the companion handles the write in its main loop, after the write's reply
            val before = readStatus()   // also makes a bonded phone encrypt before the write
            for (attempt in 1..2) {
                written = CompletableDeferred()
                val started = if (Build.VERSION.SDK_INT >= 33) {
                    gatt.writeCharacteristic(c, payload, BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT) == BluetoothStatusCodes.SUCCESS
                } else {
                    @Suppress("DEPRECATION")
                    c.value = payload
                    c.writeType = BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
                    @Suppress("DEPRECATION")
                    gatt.writeCharacteristic(c)
                }
                if (!started) throw Failure(Error.WRITE, "start")
                val st = withTimeoutOrNull(30_000) { written.await() } ?: throw Failure(Error.WRITE, "timeout")
                when (st) {
                    BluetoothGatt.GATT_SUCCESS -> break
                    BluetoothGatt.GATT_INSUFFICIENT_AUTHENTICATION, BluetoothGatt.GATT_INSUFFICIENT_ENCRYPTION, 0x0C ->
                        if (attempt == 2) throw Failure(Error.NOT_PAIRED, "status $st") else delay(800)   // encrypting
                    else -> throw Failure(Error.WRITE, "status $st")
                }
            }
            for (i in 0 until 15) {   // up to about 3 s
                delay(200)
                val now = readStatus() ?: continue
                if (if (before == null) i >= 3 else now.writes != before.writes) return now   // no count before: give the loop 0.8 s
            }
            return null
        } finally {
            runCatching { gatt.disconnect() }
            runCatching { gatt.close() }
        }
    }
}
