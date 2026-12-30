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
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.withTimeoutOrNull

/**
 * One write of the phone's position to the companion: connect, find the characteristic, write, read the
 * state back, disconnect. When the messaging app on this phone holds the companion, Android carries this
 * over the same link; from another device the companion lets it in as its second link.
 */
class PhoneLocationWriter(private val ctx: Context) {
    enum class Error { NO_BLUETOOTH, CONNECT, NOT_PAIRED, NO_SUPPORT, WRITE }
    class Failure(val error: Error, val detail: String = "") : Exception(error.name + if (detail.isEmpty()) "" else ": $detail")

    @SuppressLint("MissingPermission")
    suspend fun send(address: String, payload: ByteArray): PhoneLocationFrame.Status? {
        val adapter = (ctx.getSystemService(Context.BLUETOOTH_SERVICE) as? BluetoothManager)?.adapter
            ?: throw Failure(Error.NO_BLUETOOTH)
        if (!adapter.isEnabled || !BluetoothAdapter.checkBluetoothAddress(address)) throw Failure(Error.NO_BLUETOOTH)
        val device: BluetoothDevice = adapter.getRemoteDevice(address)
        // never from here: a pairing request (the PIN) would pop up out of nowhere; the app's Connect pairs
        if (device.bondState != BluetoothDevice.BOND_BONDED) throw Failure(Error.NOT_PAIRED, "not bonded")

        val connected = CompletableDeferred<Boolean>()
        val discovered = CompletableDeferred<Boolean>()
        var written = CompletableDeferred<Int>()
        val read = CompletableDeferred<ByteArray?>()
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
            if (!gatt.discoverServices() || withTimeoutOrNull(15_000) { discovered.await() } != true) {
                throw Failure(Error.CONNECT, "services")
            }
            // nRF52: a service of its own; ESP32: in the UART service
            val c = gatt.getService(PhoneLocationFrame.SERVICE)?.getCharacteristic(PhoneLocationFrame.CHAR)
                ?: gatt.services.firstNotNullOfOrNull { it.getCharacteristic(PhoneLocationFrame.CHAR) }
                ?: throw Failure(Error.NO_SUPPORT)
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
                // a bonded phone encrypts on the first refused write and Android repeats it; pairing anew (the PIN)
                // takes longer, so the wait is long
                val st = withTimeoutOrNull(45_000) { written.await() } ?: throw Failure(Error.WRITE, "timeout")
                when (st) {
                    BluetoothGatt.GATT_SUCCESS -> break
                    BluetoothGatt.GATT_INSUFFICIENT_AUTHENTICATION, BluetoothGatt.GATT_INSUFFICIENT_ENCRYPTION, 0x0C ->
                        if (attempt == 2) throw Failure(Error.NOT_PAIRED, "status $st")
                    else -> throw Failure(Error.WRITE, "status $st")
                }
            }
            val okRead = gatt.readCharacteristic(c)
            val v = if (okRead) withTimeoutOrNull(5_000) { read.await() } else null
            return PhoneLocationFrame.decodeStatus(v)
        } finally {
            runCatching { gatt.disconnect() }
            runCatching { gatt.close() }
        }
    }
}
