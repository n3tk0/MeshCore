package io.github.n3tk0.loraota.desktop

import io.github.n3tk0.loraota.backup.b64Decode
import io.github.n3tk0.loraota.backup.b64Encode
import io.github.n3tk0.loraota.ble.BleAdvert
import io.github.n3tk0.loraota.ble.BleCentral
import io.github.n3tk0.loraota.ble.BleFailed
import io.github.n3tk0.loraota.ble.GattLink
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.withTimeoutOrNull
import org.json.JSONObject
import java.io.BufferedWriter
import java.io.File
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.atomic.AtomicLong

/**
 * [BleCentral] over MeshCoreBle.exe (ble-helper/, the Windows Bluetooth API): one JSON object per line both ways.
 * The helper is started on first use and again after it ended.
 */
class HelperCentral(private val log: (String) -> Unit = {}) : BleCentral {
    private var proc: Process? = null
    private var out: BufferedWriter? = null
    private val ids = AtomicLong(0)
    private val pending = ConcurrentHashMap<Long, CompletableDeferred<JSONObject>>()
    private val scans = ConcurrentHashMap<Long, (BleAdvert) -> Unit>()
    // notifications by "address/char", and who to tell when a link drops
    private val notify = ConcurrentHashMap<String, (ByteArray) -> Unit>()
    private val links = ConcurrentHashMap<String, Link>()

    /** Where MeshCoreBle.exe is: next to the installed program, or MESHCORE_BLE_HELPER (development). */
    private fun helperPath(): File {
        System.getenv("MESHCORE_BLE_HELPER")?.let { return File(it) }
        val res = System.getProperty("compose.application.resources.dir")
        return if (res != null) File(res, "MeshCoreBle.exe") else File("MeshCoreBle.exe")
    }

    @Synchronized
    private fun ensure(): BufferedWriter {
        out?.let { if (proc?.isAlive == true) return it }
        val exe = helperPath()
        if (!exe.exists()) throw BleFailed(tr("Липсва Bluetooth помощникът ($exe)", "The Bluetooth helper is missing ($exe)"))
        // the helper's errors and crashes go to helper.log (kept small: started anew past 1 MB)
        val errLog = File(AppDirs.base, "helper.log")
        if (errLog.length() > 1_000_000) errLog.delete()
        val p = ProcessBuilder(exe.absolutePath).redirectError(ProcessBuilder.Redirect.appendTo(errLog)).start()
        proc = p
        val w = p.outputStream.bufferedWriter(Charsets.UTF_8)
        out = w
        Thread({ readLoop(p) }, "ble-helper").apply { isDaemon = true }.start()
        return w
    }

    private fun readLoop(p: Process) {
        try {
            p.inputStream.bufferedReader(Charsets.UTF_8).forEachLine { line -> runCatching { dispatch(JSONObject(line)) } }
        } finally {
            p.waitFor()
            log("[ble] Bluetooth helper stopped (exit ${p.exitValue()}; details in helper.log)")
            // the helper is gone: every request fails, every link is down (unless a new helper already runs)
            clearAfterStop(p)
        }
    }

    @Synchronized
    private fun clearAfterStop(p: Process) {
        if (proc !== p) return
        pending.values.forEach { it.completeExceptionally(BleFailed("Bluetooth helper stopped")) }
        pending.clear()
        links.values.toList().forEach { it.dropped() }
    }

    private fun dispatch(o: JSONObject) {
        if (o.has("id")) {
            pending.remove(o.getLong("id"))?.complete(o)
            return
        }
        when (o.optString("ev")) {
            "adv" -> scans[o.optLong("scan")]?.invoke(BleAdvert(o.getString("address"), o.optString("name"), o.optInt("rssi"),
                o.optJSONArray("services")?.let { a -> (0 until a.length()).map { a.getString(it) } }.orEmpty()))
            "notify" -> notify["${o.getString("address")}/${o.getString("char")}"]?.invoke(b64Decode(o.getString("data")))
            "disconnected" -> links[o.getString("address")]?.dropped()
            "error" -> log("[ble] ${o.optString("error")}")
        }
    }

    private suspend fun call(op: String, timeoutMs: Long = 30_000, register: (Long) -> Unit = {},
                             fill: JSONObject.() -> Unit = {}): JSONObject {
        val id = ids.incrementAndGet()
        val req = JSONObject().put("id", id).put("op", op).apply(fill)
        val d = CompletableDeferred<JSONObject>()
        pending[id] = d
        register(id)
        try {
            val w = ensure()
            synchronized(w) {
                w.write(req.toString())
                w.newLine()
                w.flush()
            }
            val r = withTimeoutOrNull(timeoutMs) { d.await() } ?: throw BleFailed("Bluetooth: no answer to $op")
            if (!r.optBoolean("ok")) throw BleFailed(r.optString("error", "Bluetooth error"))
            return r
        } finally {
            pending.remove(id)
        }
    }

    suspend fun hello(): JSONObject = call("hello", 10_000)

    override suspend fun scan(ms: Long, onAdvert: (BleAdvert) -> Unit) {
        var sid = 0L
        try {
            call("scan", ms + 10_000, register = { sid = it; scans[it] = onAdvert }) { put("ms", ms) }
        } finally {
            scans.remove(sid)
        }
    }

    override suspend fun connect(address: String, timeoutMs: Long): GattLink {
        val a = address.uppercase()
        val r = call("connect", timeoutMs + 5_000) { put("address", a).put("timeoutMs", timeoutMs) }
        val l = Link(a, r.optInt("mtu", 23))
        links[a] = l
        return l
    }

    override suspend fun pair(address: String, pin: String): Boolean =
        call("pair", 60_000) { put("address", address.uppercase()).put("pin", pin) }.optBoolean("paired")

    override suspend fun unpair(address: String) { call("unpair", 20_000) { put("address", address.uppercase()) } }

    override suspend fun isPaired(address: String): Boolean =
        call("paired", 10_000) { put("address", address.uppercase()) }.optBoolean("paired")

    fun stop() {
        runCatching { out?.close() }
        proc?.destroy()
    }

    private inner class Link(override val address: String, override val mtu: Int) : GattLink {
        @Volatile override var isConnected = true
        @Volatile override var onDisconnect: (() -> Unit)? = null
        private val subscribed = ArrayList<String>()

        fun dropped() {
            if (!isConnected) return
            isConnected = false
            cleanup()
            onDisconnect?.invoke()
        }

        private fun cleanup() {
            links.remove(address, this)
            synchronized(subscribed) { subscribed.forEach { notify.remove(it) } }
        }

        private fun JSONObject.at(service: String, ch: String) = put("address", address).put("service", service).put("char", ch)

        override suspend fun has(service: String, characteristic: String) =
            call("has") { at(service, characteristic) }.optBoolean("has")

        override suspend fun read(service: String, characteristic: String): ByteArray =
            b64Decode(call("read") { at(service, characteristic) }.getString("data"))

        override suspend fun write(service: String, characteristic: String, data: ByteArray, withResponse: Boolean) {
            call("write", 15_000) { at(service, characteristic).put("data", b64Encode(data)).put("response", withResponse) }
        }

        override suspend fun subscribe(service: String, characteristic: String, onValue: (ByteArray) -> Unit) {
            val key = "$address/${characteristic.lowercase()}"
            notify[key] = onValue
            synchronized(subscribed) { subscribed.add(key) }
            call("subscribe") { at(service, characteristic) }
        }

        override suspend fun requestFast(): Boolean = runCatching { call("fast") { put("address", address) }.optBoolean("fast") }.getOrDefault(false)

        /** The helper runs disconnects of one address in order, so this also waits for an earlier [close]. */
        override suspend fun closeAndWait() {
            isConnected = false
            cleanup()
            if (proc?.isAlive == true) runCatching { call("disconnect", 10_000) { put("address", address) } }
        }

        override fun close() {
            if (!isConnected) return
            isConnected = false
            cleanup()
            val w = out ?: return
            runCatching {
                synchronized(w) {
                    w.write(JSONObject().put("id", ids.incrementAndGet()).put("op", "disconnect").put("address", address).toString())
                    w.newLine()
                    w.flush()
                }
            }
        }
    }
}

