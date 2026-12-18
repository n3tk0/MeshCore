package io.github.n3tk0.loraota.flash

import android.annotation.SuppressLint
import android.app.Activity
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothManager
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.Context
import android.os.Build
import io.github.n3tk0.loraota.Lang
import io.github.n3tk0.loraota.MainActivity
import io.github.n3tk0.loraota.R
import io.github.n3tk0.loraota.ble.scanNeedsLocation
import io.github.n3tk0.loraota.ble.scanNeedsLocationPermission
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.delay
import no.nordicsemi.android.dfu.DfuBaseService
import no.nordicsemi.android.dfu.DfuLogListener
import no.nordicsemi.android.dfu.DfuProgressListenerAdapter
import no.nordicsemi.android.dfu.DfuServiceInitiator
import no.nordicsemi.android.dfu.DfuServiceListenerHelper
import java.io.File

/** The Nordic DFU library's service (declared in the manifest). */
class DfuService : DfuBaseService() {
    override fun getNotificationTarget(): Class<out Activity> = MainActivity::class.java
    override fun isDebug() = false

    /**
     * Always clear Android's GATT cache, bonded or not. The library skips it for a bonded device and relies on
     * the Service Changed indication; a companion (PIN bond) whose bootloader comes back on the same address
     * then gets the application's cached handles: the first write to the bootloader's DFU characteristics
     * fails with GATT INVALID HANDLE (seen on the Wio Tracker L1). A fresh discovery costs a second.
     */
    override fun refreshDeviceCache(gatt: BluetoothGatt, force: Boolean) = super.refreshDeviceCache(gatt, true)
}

/** A device seen advertising its DFU mode: after `start ota` a MeshCore nRF52 node is "<BOARD>_OTA". */
class DfuDevice(val address: String, val name: String, val rssi: Int)

open class FlashFailed(msg: String) : Exception(msg)

/**
 * The DFU library waits for some Bluetooth answers with no timeout (MTU, writes): when the phone never gives one,
 * nothing moves and its own abort cannot end the wait. No retry then: that service still holds the link until
 * Bluetooth goes off.
 */
class FlashStalled(msg: String) : FlashFailed(msg)

@SuppressLint("MissingPermission")
object BleDfu {
    /** Devices with a MeshCore DFU name (or the Adafruit bootloader's) seen within [ms], the strongest first. */
    suspend fun scan(ctx: Context, ms: Long): List<DfuDevice> {
        val scanner = (ctx.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager).adapter?.bluetoothLeScanner
            ?: throw FlashFailed("Bluetooth")
        if (scanNeedsLocationPermission(ctx)) throw FlashFailed(Lang.wrap(ctx).getString(R.string.msg_no_location_permission))
        if (scanNeedsLocation(ctx)) throw FlashFailed(Lang.wrap(ctx).getString(R.string.msg_location_off))
        val found = LinkedHashMap<String, DfuDevice>()
        var scanError: Int? = null
        val cb = object : ScanCallback() {
            override fun onScanResult(callbackType: Int, r: ScanResult) {
                val devName = try {
                    r.device.name
                } catch (_: SecurityException) {
                    null
                }
                val name = r.scanRecord?.deviceName ?: devName ?: return
                // the app's DFU name, or a bootloader waiting by itself (OTAFIX "<BOARD>_DFU", AdaDFU)
                if (name.endsWith("_OTA", ignoreCase = true) || BoardCheck.isBootloaderName(name)) {
                    synchronized(found) { found[r.device.address] = DfuDevice(r.device.address, name, r.rssi) }
                }
            }

            override fun onScanFailed(errorCode: Int) {
                scanError = errorCode
            }
        }
        try {
            scanner.startScan(null, ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build(), cb)
        } catch (e: SecurityException) {
            throw FlashFailed(Lang.wrap(ctx).getString(io.github.n3tk0.loraota.ble.scanPermissionMessage()))
        }
        try {
            delay(ms)
        } finally {
            runCatching { scanner.stopScan(cb) }
        }
        scanError?.let { code ->
            if (synchronized(found) { found.isEmpty() }) throw FlashFailed("BLE scan failed ($code)")
        }
        return synchronized(found) { found.values.sortedByDescending { it.rssi } }
    }

    /** The address a nRF52 bootloader advertises on after losing the app's peer data (as the DFU library does). */
    private fun incremented(address: String): String =
        address.substring(0, 15) + "%02X".format(java.util.Locale.US, (address.substring(15).toInt(16) + 1) and 0xFF)

    /**
     * Scans up to [ms] for the device on [address] or its bootloader on `address + 1` and returns the address
     * to flash: [address] when the device answers there, `address + 1` when only a bootloader there does (a
     * previous attempt left it in DFU mode), else [address]. Also, `connectGatt(autoConnect = false)` before
     * Android has seen an advertisement of the device often fails within 200 ms with 0x85 (GATT_ERROR).
     * Other devices' `*_OTA` / `AdaDFU` advertisements are ignored: they may be another node in DFU mode.
     */
    private suspend fun awaitAdvertising(ctx: Context, address: String, ms: Long, log: (String) -> Unit,
                                         fallback: String = address): String {
        val scanner = (ctx.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager).adapter?.bluetoothLeScanner
            ?: return fallback
        val plusOne = incremented(address.uppercase())
        val exact = CompletableDeferred<Unit>()
        val bootloader = CompletableDeferred<Unit>()
        val sawBootloader = java.util.concurrent.atomic.AtomicBoolean(false)
        val cb = object : ScanCallback() {
            override fun onScanResult(callbackType: Int, r: ScanResult) {
                val addr = r.device.address
                if (addr.equals(address, ignoreCase = true)) exact.complete(Unit)
                else if (addr.equals(plusOne, ignoreCase = true)) { sawBootloader.set(true); bootloader.complete(Unit) }
            }
        }
        runCatching {
            scanner.startScan(null, ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build(), cb)
        }.onFailure { return fallback }
        val found = try {
            kotlinx.coroutines.withTimeoutOrNull(ms) {
                // the device's own address wins; once a bootloader on + 1 shows up, give the address only
                // a short grace (both should not advertise at once) instead of the whole timeout
                kotlinx.coroutines.selects.select<Unit> {
                    exact.onAwait {}
                    bootloader.onAwait {}
                }
                if (!exact.isCompleted) kotlinx.coroutines.withTimeoutOrNull(500) { exact.await() }
            }.let { exact.isCompleted }
        } finally {
            runCatching { scanner.stopScan(cb) }
        }
        return when {
            found -> address
            sawBootloader.get() -> plusOne.also { log("[app] bootloader found on $it, flashing there") }
            else -> fallback.also { log("[app] $address not seen advertising in ${ms / 1000} s, trying $it anyway") }
        }
    }

    /**
     * Flashes the DFU .zip: the device's application jumps to its bootloader (legacy buttonless DFU, the
     * Adafruit BLEDfu service), then the image goes over. [progress] gets 0..100, [log] the library's steps.
     * [bonded]: a companion (PIN bond kept, also on the tries after); a repeater is never bonded.
     */
    suspend fun flash(ctx: Context, address: String, name: String, zip: File, bonded: Boolean, log: (String) -> Unit,
              progress: (Int) -> Unit, savingBackup: (Boolean) -> Unit = {},
              confirmRemoveBond: suspend () -> Boolean = { true }) {
        // up to 3 tries by themselves: as asked; the repeater way (no receipts, fresh services, the bootloader
        // also on the address + 1); then whatever bootloader waits near by (AdaDFU after a broken write)
        var lastAddress = address
        var last: FlashFailed? = null
        var keepBond = bonded
        var cacheCleared = false
        for (attempt in 1..3) {
            try {
                when (attempt) {
                    1 -> flashOnce(ctx, awaitAdvertising(ctx, address, 3_000, log), name, zip, keepBond, log, progress,
                        savingBackup = savingBackup)
                    // scan around the original address (the device itself or its bootloader on + 1), not around
                    // the last one: when that is already + 1 its own + 1 would be a different device
                    2 -> flashOnce(ctx, awaitAdvertising(ctx, address, 4_000, log, fallback = lastAddress), name, zip,
                        keepBond, log, progress, retry = true, savingBackup = savingBackup)
                    else -> {
                        val boot = findBootloader(ctx, address, log) ?: throw last!!
                        flashOnce(ctx, boot.address, boot.name, zip, keepBond, log, progress, retry = true, savingBackup = savingBackup)
                    }
                }
                return
            } catch (e: FlashFailed) {
                // a Stop, or Location permission / Location off: another try would only wait for the same
                if (e is FlashStalled || e.message == ABORTED || attempt == 3 || scanNeedsLocationPermission(ctx) || scanNeedsLocation(ctx)) throw e
                last = e
                if (e is GattFailed) lastAddress = e.address.ifEmpty { lastAddress }
                // a bootloader that took the companion's bond comes up on the same address (Seeed X1 factory
                // bootloader): Android then reads the application's cached handles, and gatt.refresh() does not
                // clear them for a bonded device -> GATT INVALID HANDLE on every try. Drop Android's bond (the
                // PIN pairing is made again on the next connect) and go on unbonded with a fresh discovery.
                // First a harder cache clear that keeps the bond (own connection, refresh, close, pause); only when the
                // handles are still stale, and the user agrees, the bond goes.
                if (e is GattFailed && e.message?.contains("INVALID HANDLE", ignoreCase = true) == true) {
                    val addrs = listOf(lastAddress, address).map { it.uppercase() }.distinct()
                    if (!cacheCleared) {
                        cacheCleared = true
                        for (a in addrs) hardRefresh(ctx, a, log)
                    } else if (keepBond && confirmRemoveBond()) {
                        for (a in addrs) if (removeBond(ctx, a, log)) keepBond = false
                    }
                }
                log("[app] ${e.message}: try ${attempt + 1} of 3" + when (attempt) {
                    1 -> if (keepBond) ", the repeater way (no receipts, bootloader also on + 1)" else ", with fresh services"
                    else -> ", looking for a bootloader waiting near by"
                })
                progress(0)
                delay(2000)
            }
        }
    }

    private const val ABORTED = "aborted"
    /** Longer than the bootloader scan (30 s) and its QSPI copy before it advertises (~15 s). */
    private const val STALL_MS = 60_000L

    /**
     * Clears Android's GATT cache of [address] on a connection of our own: connect, hidden refresh(), disconnect,
     * close, and a pause so the next connection starts from a fresh service discovery. The bond stays.
     */
    @SuppressLint("MissingPermission")
    private suspend fun hardRefresh(ctx: Context, address: String, log: (String) -> Unit): Boolean {
        val adapter = (ctx.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager).adapter ?: return false
        val device = runCatching { adapter.getRemoteDevice(address) }.getOrNull() ?: return false
        val state = CompletableDeferred<Boolean>()
        val cb = object : android.bluetooth.BluetoothGattCallback() {
            override fun onConnectionStateChange(g: BluetoothGatt, status: Int, newState: Int) {
                if (newState == android.bluetooth.BluetoothProfile.STATE_CONNECTED) state.complete(true)
                else if (newState == android.bluetooth.BluetoothProfile.STATE_DISCONNECTED) state.complete(false)
            }
        }
        val gatt = runCatching { device.connectGatt(ctx, false, cb, BluetoothDevice.TRANSPORT_LE) }.getOrNull() ?: return false
        var refreshed = false
        try {
            val connected = kotlinx.coroutines.withTimeoutOrNull(8_000) { state.await() } == true
            refreshed = runCatching { gatt.javaClass.getMethod("refresh").invoke(gatt) as Boolean }.getOrDefault(false)
            log("[app] GATT cache of $address " + (if (refreshed) "cleared" else "could not be cleared") +
                if (connected) "" else " (not connected)")
            delay(600)
        } finally {
            runCatching { gatt.disconnect() }
            delay(300)
            runCatching { gatt.close() }
            delay(2_000)
        }
        return refreshed
    }

    /** Removes Android's bond with [address] (hidden API, as the nRF Connect app does). True: it was bonded and is not now. */
    private suspend fun removeBond(ctx: Context, address: String, log: (String) -> Unit): Boolean {
        val adapter = (ctx.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager).adapter ?: return false
        val device = runCatching { adapter.getRemoteDevice(address.uppercase()) }.getOrNull() ?: return false
        val state = runCatching { device.bondState }.getOrDefault(BluetoothDevice.BOND_NONE)
        if (state == BluetoothDevice.BOND_NONE) return false
        val asked = runCatching { device.javaClass.getMethod("removeBond").invoke(device) as Boolean }.getOrDefault(false)
        var gone = false
        if (asked) {
            for (i in 0 until 25) {   // up to 5 s
                if (runCatching { device.bondState }.getOrDefault(BluetoothDevice.BOND_NONE) == BluetoothDevice.BOND_NONE) { gone = true; break }
                delay(200)
            }
        }
        log("[app] Android bond with $address " + if (gone) "removed (pair with the PIN again after the update)" else "could not be removed")
        return gone
    }

    /**
     * A bootloader waiting after a broken write: on [address] or its + 1 (any name), else the only one near by
     * (`<BOARD>_DFU`, `AdaDFU`)
     * (with several, none: which one is ours is not known). Null when there is none.
     */
    private suspend fun findBootloader(ctx: Context, address: String, log: (String) -> Unit): DfuDevice? {
        val plusOne = incremented(address.uppercase())
        val found = runCatching { scan(ctx, 8_000) }.getOrDefault(emptyList())
        val mine = found.firstOrNull { it.address.equals(address, true) || it.address.equals(plusOne, true) }
            ?: found.filter { BoardCheck.isBootloaderName(it.name) }.singleOrNull()
        log("[app] " + if (mine != null) "bootloader ${mine.name} on ${mine.address}" else "no bootloader found (${found.size} in DFU)")
        return mine
    }

    private class GattFailed(msg: String, val address: String) : FlashFailed(msg)

    private suspend fun flashOnce(ctx: Context, address: String, name: String, zip: File, bonded: Boolean,
                                  log: (String) -> Unit, progress: (Int) -> Unit, retry: Boolean = false,
                                  savingBackup: (Boolean) -> Unit = {}) {
        // the forced scan for the bootloader's address + 1 needs Location on Android 7-11 as well
        if (scanNeedsLocationPermission(ctx)) throw FlashFailed(Lang.wrap(ctx).getString(R.string.msg_no_location_permission))
        if (scanNeedsLocation(ctx)) throw FlashFailed(Lang.wrap(ctx).getString(R.string.msg_location_off))
        val done = CompletableDeferred<Unit>()
        // the last sign of life from the library (a log line or progress), for the stall watch below
        val lastActivity = java.util.concurrent.atomic.AtomicLong(System.currentTimeMillis())
        val listener = object : DfuProgressListenerAdapter() {
            override fun onProgressChanged(deviceAddress: String, percent: Int, speed: Float, avgSpeed: Float,
                                           currentPart: Int, partsTotal: Int) {
                lastActivity.set(System.currentTimeMillis())
                savingBackup(false); progress(percent)
            }
            // the app has jumped to the bootloader: it may copy the running app to QSPI before it advertises
            override fun onDeviceDisconnecting(deviceAddress: String?) { lastActivity.set(System.currentTimeMillis()); savingBackup(true) }
            override fun onDfuProcessStarting(deviceAddress: String) { savingBackup(false) }
            override fun onDfuCompleted(deviceAddress: String) { savingBackup(false); done.complete(Unit) }
            override fun onDfuAborted(deviceAddress: String) { done.completeExceptionally(FlashFailed(ABORTED)) }
            override fun onError(deviceAddress: String, error: Int, errorType: Int, message: String?) {
                savingBackup(false)
                val msg = message ?: "DFU error $error"
                val commError = errorType == DfuBaseService.ERROR_TYPE_COMMUNICATION ||
                    errorType == DfuBaseService.ERROR_TYPE_COMMUNICATION_STATE
                done.completeExceptionally(if (commError) GattFailed(msg, deviceAddress) else FlashFailed(msg))
            }
        }
        val logs = DfuLogListener { _, _, message -> lastActivity.set(System.currentTimeMillis()); log(message) }
        // no address filter: the bootloader may come back on another address
        DfuServiceListenerHelper.registerProgressListener(ctx, listener)
        DfuServiceListenerHelper.registerLogListener(ctx, logs)
        try {
            val starter = DfuServiceInitiator(address)
                .setDeviceName(name)
                .setForceDfu(false)
                .setUnsafeExperimentalButtonlessServiceInSecureDfuEnabled(true)
                // after the jump the Xiao's bootloader did not answer on the app's address (log: connect to
                // the same address, GATT CONN TIMEOUT x3): it comes up on the address + 1 when it lost the
                // app's peer data. Scan for both, then the same address as before
                .setForceScanningForNewAddressInLegacyDfu(true)
                .setScanTimeout(30_000)   // the bootloader starts its SoftDevice first, and may copy the app to QSPI (~15 s)
            // MTU request only below Android 14: the library waits for onMtuChanged without a timeout, and Android 14+
            // phones (seen on a Xiaomi with a Wio Tracker L1 Pro bootloader) may never call it -> stuck at
            // 'gatt.requestMtu(517)' 0 % for good. There 20-byte packets: slower, not stuck. Older phones keep 247
            if (Build.VERSION.SDK_INT >= 34) starter.disableMtuRequest()
            if (bonded) starter.setKeepBond(true)   // the companion's PIN bond stays, also on the retry
            if (bonded && !retry) {
                starter.setPacketsReceiptNotificationsEnabled(true)
                    .setPacketsReceiptNotificationsValue(8)
            }
            // a repeater (never bonded): no receipts, no kept bond, as the nRF Device Firmware Update app
            starter
                // a foreground service: Android does not stop it mid-write when the app goes to the background
                .setForeground(true)
                .setDisableNotification(false)
                .setZip(zip.path)
            if (Build.VERSION.SDK_INT >= 26) DfuServiceInitiator.createDfuNotificationChannel(ctx)
            val controller = starter.start(ctx, DfuService::class.java)
            try {
                // the stall watch: no log line or progress for STALL_MS -> stop the service and say so
                while (!done.isCompleted) {
                    kotlinx.coroutines.withTimeoutOrNull(2_000) { done.join() }
                    if (!done.isCompleted && System.currentTimeMillis() - lastActivity.get() > STALL_MS) {
                        log("[app] no answer for ${STALL_MS / 1000} s: stopped")
                        controller.abort()
                        ctx.stopService(android.content.Intent(ctx, DfuService::class.java))
                        throw FlashStalled(Lang.wrap(ctx).getString(R.string.msg_dfu_stalled))
                    }
                }
                done.await()
            } catch (e: CancellationException) {
                // a Stop: the library's abort cannot end a wait for an answer that never comes, the service goes too
                controller.abort()
                ctx.stopService(android.content.Intent(ctx, DfuService::class.java))
                throw e
            }
        } finally {
            DfuServiceListenerHelper.unregisterProgressListener(ctx, listener)
            DfuServiceListenerHelper.unregisterLogListener(ctx, logs)
        }
    }
}
