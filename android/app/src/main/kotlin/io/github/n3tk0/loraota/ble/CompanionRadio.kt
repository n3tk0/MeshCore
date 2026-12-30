package io.github.n3tk0.loraota.ble

import io.github.n3tk0.loraota.ota.LinkTrace
import io.github.n3tk0.loraota.ota.NodeDiscover
import io.github.n3tk0.loraota.ota.SideRadio
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withTimeoutOrNull
import java.nio.ByteBuffer
import java.nio.ByteOrder

class Contact(val frame: ByteArray) {
    val publicKey: ByteArray get() = frame.copyOfRange(1, 33)
    val type: Int get() = frame[33].toInt() and 0xff
    val outPathLen: Int get() = frame[35].toInt() and 0xff
    val name: String
        get() {
            val raw = frame.copyOfRange(36 + 64, 36 + 64 + 32)
            val end = raw.indexOf(0).let { if (it < 0) raw.size else it }
            return String(raw, 0, end, Charsets.UTF_8)
        }
    val isRepeater: Boolean get() = type == 2
    /** Hops on the route the companion knows; null: no route yet (messages flood). */
    val hops: Int? get() = if (outPathLen == 0xFF) null else outPathLen and 63
    /** Bytes per hop hash of the route (the path length byte's top 2 bits: 1..4). */
    val outHashSize: Int get() = LinkTrace.outHashSize(outPathLen)
    /** The route's hop hashes (the companion's out_path, as learned), or null: no route, or the frame has no path. */
    val outPath: ByteArray?
        get() {
            val h = hops ?: return null
            val n = h * outHashSize
            return if (h == 0 || 36 + n > frame.size) null else frame.copyOfRange(36, 36 + n)
        }
    /** Advertised GPS coordinates `[gps_lat, gps_lon]` in decimal degrees, or null when unset/missing. */
    val coords: Pair<Double, Double>?
        get() {
            if (frame.size < 144) return null
            val b = ByteBuffer.wrap(frame, 136, 8).order(ByteOrder.LITTLE_ENDIAN)
            val lat = b.getInt(136) / 1_000_000.0
            val lon = b.getInt(140) / 1_000_000.0
            if (lat !in -90.0..90.0 || lon !in -180.0..180.0) return null
            if (lat == 0.0 && lon == 0.0) return null
            return lat to lon
        }
}

/** [errCode]: the ERR byte of a RESP_ERR frame (the firmware said no); null for everything else (no reply, a short frame...). */
open class CompanionError(msg: String, val errCode: Int? = null) : Exception(msg)

/**
 * The companion said BAD_STATE (4) to a command that transmits: its radio is receive-only (our UI keeps it so after
 * power on until "Antenna fitted?" is answered Yes on its screen, or it was answered No / turned off in the Quick menu).
 */
class TxOffError : CompanionError("transmit is off on the companion", 4)

/** Commands that send something over the air (examples/companion_radio/MyMesh.cpp isTransmitCmd). */
private val TRANSMIT_CMDS = setOf(2, 3, 7, 25, 26, 27, 36, 39, 50, 52, 55, 57, 62, 65)

internal fun errorFor(cmd: Int, err: ByteArray): CompanionError {
    val code = if (err.size > 1) err[1].toInt() and 0xFF else 0
    return if (code == 4 && cmd in TRANSMIT_CMDS) TxOffError() else CompanionError("companion error $code", code)
}

/** The repeater did not answer a login in time (the route may be the cause). */
class NoAnswerError : CompanionError("no answer from the repeater")

/** Companion radio commands the OTA needs (see examples/companion_radio/MyMesh.cpp). */
class CompanionRadio(private val link: CompanionLink) {
    private companion object {
        const val CMD_APP_START = 1
        const val CMD_SET_DEVICE_TIME = 6
        const val CMD_SEND_TXT_MSG = 2
        const val CMD_GET_CONTACTS = 4
        const val CMD_GET_BATT_AND_STORAGE = 20
        const val CMD_DEVICE_QUERY = 22
        const val CMD_ADD_UPDATE_CONTACT = 9
        const val CMD_RESET_PATH = 13
        const val CMD_REMOVE_CONTACT = 15
        const val CMD_GET_CONTACT_BY_KEY = 30
        const val CMD_SEND_LOGIN = 26
        const val CMD_SEND_BINARY_REQ = 50
        const val CMD_RUN_CLI_COMMAND = 66
        // the companion's own settings (backup and restore)
        const val CMD_SET_ADVERT_NAME = 8
        const val CMD_SET_RADIO_PARAMS = 11
        const val CMD_SET_RADIO_TX_POWER = 12
        const val CMD_SET_ADVERT_LATLON = 14
        const val CMD_SET_TUNING_PARAMS = 21
        const val CMD_EXPORT_PRIVATE_KEY = 23
        const val CMD_IMPORT_PRIVATE_KEY = 24
        const val CMD_GET_CHANNEL = 31
        const val CMD_SET_CHANNEL = 32
        const val CMD_SET_OTHER_PARAMS = 38
        const val CMD_GET_CUSTOM_VARS = 40
        const val CMD_SET_CUSTOM_VAR = 41
        const val CMD_GET_TUNING_PARAMS = 43
        const val CMD_SET_AUTOADD_CONFIG = 58
        const val CMD_GET_AUTOADD_CONFIG = 59
        const val CMD_SET_DEFAULT_FLOOD_SCOPE = 63
        const val CMD_GET_DEFAULT_FLOOD_SCOPE = 64
        const val CMD_SET_DEVICE_PIN = 37
        const val CMD_SET_PATH_HASH_MODE = 61
        const val CMD_CAPTURE_CLI_REPLIES = 120   // our companion firmware only
        const val CMD_GET_TELEMETRY_HISTORY = 121 // our companion firmware only
        const val CMD_OTA_REQUEST = 122           // our companion firmware: a LoRa OTA request to the companion itself

        const val CMD_UI_FRAME = 123              // our companion firmware: for the device's own interface (see L2Link)
        const val CMD_SEND_OTA_DATA = 124         // our companion firmware: a LoRa OTA DATA to a 6-byte key prefix, no reply frame

        const val TXT_TYPE_CLI_DATA = 1

        const val RESP_OK = 0
        const val RESP_ERR = 1
        const val RESP_CONTACTS_START = 2
        const val RESP_CONTACT = 3
        const val RESP_END_OF_CONTACTS = 4

        const val ERR_CODE_NOT_FOUND = 2
        const val RESP_SELF_INFO = 5
        const val RESP_SENT = 6
        const val RESP_DEVICE_INFO = 13
        const val RESP_BATT_AND_STORAGE = 12
        const val RESP_CLI_REPLY = 29
        const val RESP_PRIVATE_KEY = 14
        const val RESP_DISABLED = 15
        const val RESP_CHANNEL_INFO = 18
        const val RESP_CUSTOM_VARS = 21
        const val RESP_TUNING_PARAMS = 23
        const val RESP_AUTOADD_CONFIG = 25
        const val RESP_DEFAULT_FLOOD_SCOPE = 28
        const val PUSH_LOGIN_SUCCESS = 0x85
        const val PUSH_LOGIN_FAIL = 0x86
        const val PUSH_BINARY_RESPONSE = 0x8C
        const val PUSH_TRACE_DATA = LinkTrace.PUSH_TRACE_DATA
        const val PUSH_CONTROL_DATA = NodeDiscover.PUSH_CONTROL_DATA
        const val PUSH_CLI_REPLY_CAPTURED = 0xC0   // [code][sender prefix 6][timestamp 4][text]
        const val RESP_TELEMETRY_HISTORY = 0xC1    // [code] + a history piece (see HistorySeries)
        const val RESP_OTA_REPLY = 0xC2            // [code] + a LoRa OTA reply
        const val RESP_UI_FRAME = 0xC3             // [code] + what the interface answers
    }

    var nodeName: String = ""
        private set

    /** The companion's answer to the app's start: its own settings (see [SelfInfo]). */
    var selfInfo: ByteArray = ByteArray(0)
        private set

    /** The device query's answer: PIN, client repeat and path hash mode are in it (see [deviceInfo]). */
    var deviceInfoRaw: ByteArray = ByteArray(0)
        private set

    /** The most channels it has (from the device query). */
    var maxChannels: Int = 0
        private set

    /**
     * A repeater next to the phone, reached over Bluetooth (`start ble`): its requests and console commands go
     * there instead of over LoRa, with the same calls ([sendRequest] / [awaitResponse], [sendRemoteCli]).
     */
    @Volatile var bleRoute: RepeaterBleLink? = null

    /** The Bluetooth link to [contact] when there is one that works. */
    fun bleLink(contact: Contact): RepeaterBleLink? =
        bleRoute?.takeIf { it.alive && it.publicKey.contentEquals(contact.publicKey) }

    // replies that came over Bluetooth, under the tag [sendRequest] made up for them (null: none came)
    private val bleReplies = java.util.Collections.synchronizedMap(LinkedHashMap<Int, java.util.Optional<ByteArray>>())
    private val bleTag = java.util.concurrent.atomic.AtomicInteger(0)

    // frames that came while waiting for something else (a late response, a push)
    private val pending = ArrayDeque<ByteArray>()
    // one command and its reply at a time: a second caller would take the first one's reply
    private val lock = Mutex()

    private suspend fun await(timeoutMs: Long, match: (ByteArray) -> Boolean): ByteArray? {
        val it = pending.iterator()
        while (it.hasNext()) {
            val f = it.next()
            if (match(f)) {
                it.remove()
                return f
            }
        }
        // null on a timeout: a TimeoutCancellationException would look like the user's Stop
        return withTimeoutOrNull(timeoutMs) {
            while (true) {
                val f = link.frames.receive()
                if (match(f)) return@withTimeoutOrNull f
                val c = code(f)
                if (kept(c)) {
                    pending.addLast(f)
                    while (pending.size > 32) pending.removeFirst()
                }
            }
            @Suppress("UNREACHABLE_CODE")
            ByteArray(0)
        }
    }

    /** Pushes that may come while waiting for something else: kept for whoever waits for them. */
    private fun kept(c: Int) = c == PUSH_BINARY_RESPONSE || c == PUSH_CLI_REPLY_CAPTURED || c == PUSH_LOGIN_SUCCESS ||
        c == PUSH_LOGIN_FAIL || c == PUSH_TRACE_DATA

    private fun code(f: ByteArray) = if (f.isEmpty()) -1 else f[0].toInt() and 0xff

    private suspend fun command(frame: ByteArray, timeoutMs: Long = 5000, vararg codes: Int): ByteArray = lock.withLock {
        link.send(frame)
        val f = await(timeoutMs) { code(it) in codes || code(it) == RESP_ERR } ?: throw CompanionError("no reply from the companion")
        if (code(f) == RESP_ERR) throw errorFor(code(frame), f)
        f
    }

    suspend fun start() {
        pending.clear()
        while (link.frames.tryReceive().isSuccess) { }
        val name = "LoRa OTA".toByteArray()
        val f = command(byteArrayOf(CMD_APP_START.toByte(), 3, 0, 0, 0, 0, 0, 0) + name, 5000, RESP_SELF_INFO)
        selfInfo = f
        // self info: ... name at the end (after the fixed fields)
        nodeName = if (f.size > 58) String(f, 58, f.size - 58, Charsets.UTF_8).trimEnd('\u0000') else ""
    }

    /** The companion's board (manufacturer name) and firmware version; empty when it does not say. */
    suspend fun deviceInfo(): Pair<String, String> {
        val f = command(byteArrayOf(CMD_DEVICE_QUERY.toByte(), 3), 5000, RESP_DEVICE_INFO)
        // [code][ver][contacts/2][channels][pin 4][build date 12][manufacturer 40][version 20]
        deviceInfoRaw = f
        if (f.size > 3) maxChannels = f[3].toInt() and 0xff
        fun text(from: Int, len: Int): String {
            if (f.size <= from) return ""
            val raw = f.copyOfRange(from, minOf(f.size, from + len))
            val end = raw.indexOf(0).let { if (it < 0) raw.size else it }
            return String(raw, 0, end, Charsets.UTF_8)
        }
        return text(20, 40) to text(60, 20)
    }

    suspend fun contacts(): List<Contact> = lock.withLock {
        link.send(byteArrayOf(CMD_GET_CONTACTS.toByte()))
        val out = ArrayList<Contact>()
        var started = false
        var end = false
        try {
            while (!end) {
                val f = await(10_000) {
                    val c = code(it)
                    c == RESP_CONTACTS_START || c == RESP_ERR ||
                        (started && (c == RESP_CONTACT || c == RESP_END_OF_CONTACTS))
                } ?: throw CompanionError("contacts")
                when (code(f)) {
                    RESP_CONTACTS_START -> {
                        started = true
                        out.clear()
                    }
                    RESP_CONTACT -> if (f.size >= 148) out.add(Contact(f))
                    RESP_END_OF_CONTACTS -> end = true
                    RESP_ERR -> throw errorFor(CMD_GET_CONTACTS, f).let { CompanionError("contacts: ${it.message}", it.errCode) }
                }
            }
            out
        } finally {
            if (!end) {
                while (true) {
                    val f = link.frames.tryReceive().getOrNull() ?: break
                    val c = code(f)
                    if (kept(c)) {
                        pending.addLast(f)
                        while (pending.size > 32) pending.removeFirst()
                    }
                }
            }
        }
    }

    /** Admin login; true when the repeater accepted it with admin rights. */
    suspend fun login(contact: Contact, password: String): Boolean {
        command(byteArrayOf(CMD_SEND_LOGIN.toByte()) + contact.publicKey + password.toByteArray(), 5000, RESP_SENT)
        val prefix = contact.publicKey.copyOfRange(0, 6)
        val f = lock.withLock { await(30_000) {
            (code(it) == PUSH_LOGIN_SUCCESS || code(it) == PUSH_LOGIN_FAIL) && it.size >= 8 &&
                it.copyOfRange(2, 8).contentEquals(prefix)
        } } ?: throw NoAnswerError()
        // byte 1 is 'is admin'; newer repeaters also send the permissions (byte 7 of their reply, here 12)
        return code(f) == PUSH_LOGIN_SUCCESS &&
            (f[1].toInt() == 1 || (f.size > 12 && (f[12].toInt() and 0x03) == 3))
    }

    /** Forgets the route to the contact: the next message (the login) floods, and the route is learned again. */
    suspend fun resetPath(contact: Contact) {
        command(byteArrayOf(CMD_RESET_PATH.toByte()) + contact.publicKey, 5000, RESP_OK)
    }

    /** Removes the contact from the companion; false: it did not have it (ERR_CODE_NOT_FOUND). */
    suspend fun removeContact(publicKey: ByteArray): Boolean = lock.withLock {
        link.send(byteArrayOf(CMD_REMOVE_CONTACT.toByte()) + publicKey)
        val f = await(5000) { code(it) == RESP_OK || code(it) == RESP_ERR } ?: throw CompanionError("no reply from the companion")
        if (code(f) == RESP_ERR) {
            val err = errorFor(CMD_REMOVE_CONTACT, f)
            if (err.errCode == ERR_CODE_NOT_FOUND) return@withLock false
            throw err
        }
        true
    }

    /**
     * Looks up [publicKey] on the companion, returning `null` ONLY when it explicitly answers
     * `RESP_ERR` with [ERR_CODE_NOT_FOUND]. Timeouts, other errors, and cancellation throw.
     */
    internal suspend fun lookupContact(publicKey: ByteArray): Contact? = lock.withLock {
        link.send(byteArrayOf(CMD_GET_CONTACT_BY_KEY.toByte()) + publicKey)
        val f = await(5000) {
            (code(it) == RESP_CONTACT && it.size >= 148 && Contact(it).publicKey.contentEquals(publicKey)) ||
                code(it) == RESP_ERR
        } ?: throw CompanionError("no reply from the companion")
        if (code(f) == RESP_ERR) {
            val err = errorFor(CMD_GET_CONTACT_BY_KEY, f)
            if (err.errCode == ERR_CODE_NOT_FOUND) return@withLock null
            throw err
        }
        Contact(f)
    }

    /** The contact as the companion has it now (with the route it learned). */
    suspend fun contact(publicKey: ByteArray): Contact? = try {
        lookupContact(publicKey)
    } catch (e: CompanionError) {
        null
    }

    /**
     * Restores the path the contact had before. Sent without its last 4 bytes (lastmod): the companion then stamps
     * the change with its own time, so apps that sync contacts 'since' a time see the new path.
     */
    suspend fun restorePath(contact: Contact) {
        val f = contact.frame.copyOf(minOf(contact.frame.size, 144))
        f[0] = CMD_ADD_UPDATE_CONTACT.toByte()
        command(f, 5000, RESP_OK)
    }

    /**
     * A LoRa OTA DATA piece with CMD_SEND_OTA_DATA (our companion from 2026-12-30, `tempradio caps` says "data6"): the
     * contact by its 6-byte key prefix, a write without response, and no reply frame at all (the repeater's STATUS says
     * what got there). Only while the companion is on the side channel.
     */
    suspend fun sendOtaData(contact: Contact, data: ByteArray) {
        bleLink(contact)?.let { b ->
            b.otaData(data)
            return
        }
        lock.withLock {
            link.send(byteArrayOf(CMD_SEND_OTA_DATA.toByte()) + contact.publicKey.copyOfRange(0, 6) + data, noResponse = true)
        }
    }

    /** Sends a request; returns its tag (to match the response with). */
    suspend fun sendRequest(contact: Contact, data: ByteArray): Int {
        bleLink(contact)?.let { b ->
            // the companion's tags are its clock or random: these count down from the bottom, apart from them
            val tag = Int.MIN_VALUE + (bleTag.incrementAndGet() and 0xffffff)
            val isOta = data.size >= 2 && (data[0].toInt() and 0xff) == io.github.n3tk0.loraota.ota.OtaProtocol.REQ_TYPE
            if (isOta && (data[1].toInt() and 0xff) == io.github.n3tk0.loraota.ota.OtaProtocol.OP_DATA) {
                b.otaData(data)
                return tag
            }
            val r = if (isOta) b.ota(data) else b.request(data)
            synchronized(bleReplies) {
                bleReplies[tag] = java.util.Optional.ofNullable(r)
                // the oldest first: replies nobody waited for
                val it = bleReplies.keys.iterator()
                while (bleReplies.size > 16 && it.hasNext()) { it.next(); it.remove() }
            }
            return tag
        }
        val f = command(byteArrayOf(CMD_SEND_BINARY_REQ.toByte()) + contact.publicKey + data, 5000, RESP_SENT)
        if (f.size < 6) throw CompanionError("short reply")
        return ByteBuffer.wrap(f, 2, 4).order(ByteOrder.LITTLE_ENDIAN).int
    }

    /**
     * An anonymous request ([NodeDiscover.CMD_SEND_ANON_REQ]) to a node, also one not in the contacts
     * (companion firmware v13+): returns its tag and the companion's estimated timeout in ms.
     */
    suspend fun anonRequest(pubKey: ByteArray, data: ByteArray): Pair<Int, Int> {
        val f = command(byteArrayOf(NodeDiscover.CMD_SEND_ANON_REQ.toByte()) + pubKey + data, 5000, RESP_SENT)
        if (f.size < 10) throw CompanionError("short reply")
        val b = ByteBuffer.wrap(f, 2, 8).order(ByteOrder.LITTLE_ENDIAN)
        return b.int to b.int
    }

    /**
     * Queries a node's owner/advert name (`ANON_REQ_TYPE_OWNER`) over LoRa directly or along an explicit
     * multi-hop [outRoute] and [replyRoute]. Restores any existing contact's path afterwards (reporting a failed restore through [onRestoreFailed]), and uses
     * a transient `ADV_TYPE_NONE` entry when the node is not yet in contacts.
     */
    suspend fun askOwnerAlong(
        pubKey: ByteArray,
        outRoute: io.github.n3tk0.loraota.tools.ManualRoute?,
        replyRoute: io.github.n3tk0.loraota.tools.ManualRoute?,
        onRestoreFailed: (() -> Unit)? = null,
    ): Pair<String, String?>? {
        require(pubKey.size == NodeDiscover.FULL_KEY_LEN) { "full 32-byte public key required" }
        val targetRoute = outRoute ?: io.github.n3tk0.loraota.tools.ManualRoute(1, emptyList())
        val existing = lookupContact(pubKey)
        val targetExisting = existing?.takeIf { io.github.n3tk0.loraota.tools.ManualRoutes.differs(it.frame, targetRoute) }
        val installedTransient = existing == null && !targetRoute.direct
        if (targetExisting != null) {
            addContact(io.github.n3tk0.loraota.tools.ManualRoutes.applyTo(targetExisting.frame, targetRoute))
        } else if (installedTransient) {
            addContact(NodeDiscover.transientAnonContactFrame(pubKey, targetRoute))
        }
        return try {
            val (tag, est) = anonRequest(pubKey, NodeDiscover.ownerRequestData(replyRoute))
            val waitMs = (est.toLong() + 2000L + targetRoute.hops.size * 1500L).coerceIn(3000L, 14000L)
            val data = awaitResponse(tag, waitMs) ?: return null
            NodeDiscover.parseOwnerReply(data)
        } finally {
            if (targetExisting != null || installedTransient) {
                kotlinx.coroutines.withContext(kotlinx.coroutines.NonCancellable) {
                    if (targetExisting != null) {
                        // the caller re-applies the saved (possibly locked) route when this fails
                        if (runCatching { restorePath(targetExisting) }.isFailure) onRestoreFailed?.invoke()
                    } else {
                        val direct = io.github.n3tk0.loraota.tools.ManualRoute(1, emptyList())
                        runCatching { addContact(NodeDiscover.transientAnonContactFrame(pubKey, direct)) }
                    }
                }
            }
        }
    }

    /** The response to a request: the data after its tag, or null if none came in time. */
    suspend fun awaitResponse(tag: Int, timeoutMs: Long): ByteArray? {
        bleReplies.remove(tag)?.let { return it.orElse(null) }
        val f = lock.withLock {
            await(timeoutMs) {
                code(it) == PUSH_BINARY_RESPONSE && it.size >= 6 &&
                    ByteBuffer.wrap(it, 2, 4).order(ByteOrder.LITTLE_ENDIAN).int == tag
            }
        } ?: return null
        return f.copyOfRange(6, f.size)
    }

    /** The radio settings the companion runs on now (from its self info: frequency, bandwidth, SF, CR); null when it did not say. */
    fun mainRadio(): SideRadio? {
        val s = selfInfo
        if (s.size < 58) return null
        val b = ByteBuffer.wrap(s).order(ByteOrder.LITTLE_ENDIAN)
        return SideRadio(b.getInt(48), b.getInt(52), s[56].toInt() and 0xff, s[57].toInt() and 0xff)
    }

    /** GPS coordinates reported in companion self info (lat, lon in degrees); null when absent or zero. */
    fun selfCoords(): Pair<Double, Double>? {
        val s = selfInfo
        if (s.size < 44) return null
        val b = ByteBuffer.wrap(s).order(ByteOrder.LITTLE_ENDIAN)
        val lat = b.getInt(36) / 1e6
        val lon = b.getInt(40) / 1e6
        if (lat !in -90.0..90.0 || lon !in -180.0..180.0) return null
        if (lat == 0.0 && lon == 0.0) return null
        return lat to lon
    }

    /** The companion's path hash mode (0: one byte per hop), from the device query; 0 when it did not say. */
    fun pathHashMode(): Int = if (deviceInfoRaw.size > 81) (deviceInfoRaw[81].toInt() and 0xff).coerceIn(0, 2) else 0

    /** The hash size (1, 2 or 4 bytes) a trace uses with this companion. */
    fun traceHashSize(): Int = LinkTrace.hashSizeForMode(pathHashMode())

    /**
     * A trace along the first [hashSize] (1, 2 or 4) bytes of [publicKey] (log2 of it goes in the flags): the companion
     * sends it direct, and its push comes when the packet has been through the path and was heard again. A push with other
     * hashes (another node with the same short hash) is not waited for. Null when no trace came back in time.
     */
    suspend fun trace(publicKey: ByteArray, hashSize: Int): LinkTrace.Data? = tracePath(publicKey.copyOf(hashSize), hashSize)

    /** The same along [path] (hashes of [hashSize] bytes each; a multi-hop one comes back through the same nodes). */
    suspend fun tracePath(path: ByteArray, hashSize: Int): LinkTrace.Data? {
        val tag = java.util.concurrent.ThreadLocalRandom.current().nextInt().let { if (it == 0) 1 else it }
        val flags = LinkTrace.flagsForHashSize(hashSize)
        val sent = LinkTrace.parseSent(
            command(LinkTrace.command(tag, 0, flags, path), 5000, RESP_SENT),
        ) ?: throw CompanionError("short reply")
        val f = lock.withLock {
            await(LinkTrace.waitMs(sent.estTimeoutMs)) { LinkTrace.isAnswer(it, tag, path) }
        } ?: return null
        return LinkTrace.parseData(f)
    }

    /**
     * Broadcasts a zero-hop `DISCOVER_REQ` for repeaters (`CMD_SEND_CONTROL_DATA`, v8+) and calls
     * [onReply] for each matching repeater reply received over the next [listenMs] milliseconds.
     * [onListening] runs once the companion has accepted the request, when the listening window starts.
     */
    suspend fun discoverRepeaters(
        listenMs: Long = NodeDiscover.LISTEN_MS,
        prefixOnly: Boolean = false,
        onListening: () -> Unit = {},
        onReply: (NodeDiscover.Reply) -> Unit,
    ) {
        val tag = java.util.concurrent.ThreadLocalRandom.current().nextInt().let { if (it == 0) 1 else it }
        lock.withLock {
            pending.removeAll { code(it) == PUSH_CONTROL_DATA }
            link.send(NodeDiscover.command(tag, prefixOnly = prefixOnly))
            val early = ArrayList<ByteArray>()
            val ack = await(5000) { f ->
                val c = code(f)
                if (c == PUSH_CONTROL_DATA) {
                    early.add(f)
                    false
                } else {
                    c == RESP_OK || c == RESP_ERR
                }
            } ?: throw CompanionError("no reply from the companion")
            if (code(ack) == RESP_ERR) {
                throw errorFor(NodeDiscover.CMD_SEND_CONTROL_DATA, ack)
            }
            for (f in early) {
                val r = NodeDiscover.parsePush(f)
                if (r != null && r.tag == tag && r.nodeType == NodeDiscover.ADV_TYPE_REPEATER) {
                    onReply(r)
                }
            }
            onListening()
            val deadlineNs = System.nanoTime() + listenMs * 1_000_000L
            while (true) {
                val remMs = (deadlineNs - System.nanoTime()) / 1_000_000L
                if (remMs <= 0L) break
                val f = await(remMs) { code(it) == PUSH_CONTROL_DATA } ?: break
                val r = NodeDiscover.parsePush(f)
                if (r != null && r.tag == tag && r.nodeType == NodeDiscover.ADV_TYPE_REPEATER) {
                    onReply(r)
                }
            }
        }
    }

    /**
     * A command for the repeater's console (as an admin). Its reply goes to the companion's message
     * queue like any console reply, so the caller checks the result another way.
     */
    suspend fun sendRemoteCli(contact: Contact, text: String) {
        bleLink(contact)?.let { b ->
            b.cli(text)   // the reply is not waited for over LoRa either
            return
        }
        // the companion puts its own time on console commands
        val f = byteArrayOf(CMD_SEND_TXT_MSG.toByte(), TXT_TYPE_CLI_DATA.toByte(), 0, 0, 0, 0, 0) +
            contact.publicKey.copyOfRange(0, 6) + text.toByteArray()
        command(f, 5000, RESP_SENT)
    }

    /** The companion's clock from [epochSecs] (it has no `clock sync` console command); an error when that would set it back. */
    suspend fun setDeviceTime(epochSecs: Long) = ok(byteArrayOf(CMD_SET_DEVICE_TIME.toByte()) + le(epochSecs.toInt()))

    /** The battery in millivolts (RESP_BATT_AND_STORAGE: [12][mv u16 LE]...); null when it does not say. */
    suspend fun batteryMv(): Int? {
        val f = command(byteArrayOf(CMD_GET_BATT_AND_STORAGE.toByte()), 5000, RESP_BATT_AND_STORAGE)
        if (f.size < 3) return null
        return ((f[1].toInt() and 0xff) or ((f[2].toInt() and 0xff) shl 8)).takeIf { it > 0 }
    }

    suspend fun cli(command: String): String {
        val f = command(byteArrayOf(CMD_RUN_CLI_COMMAND.toByte()) + command.toByteArray(), 5000, RESP_CLI_REPLY)
        return String(f, 1, f.size - 1, Charsets.UTF_8)
    }

    /**
     * Console replies straight to the app for [secs] (0: back to the message queue), so reading a
     * repeater's settings leaves the user's unread messages alone. False: the companion has no such
     * command (stock firmware).
     */
    suspend fun captureCli(secs: Int): Boolean = try {
        command(byteArrayOf(CMD_CAPTURE_CLI_REPLIES.toByte(), secs.coerceIn(0, 120).toByte()), 5000, RESP_OK)
        true
    } catch (e: CompanionError) {
        false
    }

    /**
     * The contact's console reply that starts with "[tag]|" (a repeater sends back the 2-letter tag a
     * command starts with), while [captureCli] is on; without the tag. Null if none came in time.
     */
    suspend fun awaitCliReply(contact: Contact, tag: String, timeoutMs: Long): String? {
        val prefix = contact.publicKey.copyOfRange(0, 6)
        val head = "$tag|".toByteArray()
        val f = lock.withLock {
            await(timeoutMs) {
                code(it) == PUSH_CLI_REPLY_CAPTURED && it.size >= 11 + head.size && it.copyOfRange(1, 7).contentEquals(prefix) &&
                    it.copyOfRange(11, 11 + head.size).contentEquals(head)
            }
        } ?: return null
        return String(f, 11 + head.size, f.size - 11 - head.size, Charsets.UTF_8)
    }

    /** Console replies that came late (to a command that timed out): dropped, they would only pile up. */
    suspend fun dropCliReplies(contact: Contact) = lock.withLock {
        val prefix = contact.publicKey.copyOfRange(0, 6)
        fun his(f: ByteArray) = code(f) == PUSH_CLI_REPLY_CAPTURED && f.size >= 11 && f.copyOfRange(1, 7).contentEquals(prefix)
        while (true) {
            val f = link.frames.tryReceive().getOrNull() ?: break
            val c = code(f)
            if (kept(c) && !(c == PUSH_CLI_REPLY_CAPTURED && his(f))) {
                pending.addLast(f)
                while (pending.size > 32) pending.removeFirst()   // as in await()
            }
        }
        pending.removeAll { his(it) }
    }

    /**
     * A piece of the companion's own telemetry history ([args]: see HistorySeries.args); null when its
     * firmware keeps none (stock, or built without it).
     */
    suspend fun history(args: ByteArray): ByteArray? = try {
        val f = command(byteArrayOf(CMD_GET_TELEMETRY_HISTORY.toByte()) + args, 5000, RESP_TELEMETRY_HISTORY, RESP_DISABLED)
        if (code(f) == RESP_TELEMETRY_HISTORY) f.copyOfRange(1, f.size) else null
    } catch (e: CompanionError) {
        null
    }

    /**
     * Whether this companion keeps a telemetry history: false when its firmware says it has none (built without
     * TELEMETRY_HISTORY: "disabled"; stock: "unsupported command"), null when it did not answer.
     */
    suspend fun hasHistory(): Boolean? = try {
        val f = command(byteArrayOf(CMD_GET_TELEMETRY_HISTORY.toByte(), 0, 0, 0, 0, 0), 5000, RESP_TELEMETRY_HISTORY, RESP_DISABLED)
        code(f) == RESP_TELEMETRY_HISTORY
    } catch (e: CompanionError) {
        if (e.errCode != null) false else null
    }

    /** The link's ATT MTU (a frame is one write of at most mtu - 3 bytes). */
    val mtu: Int get() = link.mtu

    /** A LoRa OTA request to the companion itself (staged update over this link); null when its firmware has none. */
    suspend fun ownOta(req: ByteArray, timeoutMs: Long = 8_000): ByteArray? = try {
        val f = command(byteArrayOf(CMD_OTA_REQUEST.toByte()) + req, timeoutMs, RESP_OTA_REPLY, RESP_DISABLED)
        if (code(f) == RESP_OTA_REPLY) f.copyOfRange(1, f.size) else null
    } catch (e: CompanionError) {
        null
    }

    /** A LoRa OTA DATA to the companion itself: no reply, a write without response (STATUS says what got there). */
    suspend fun ownOtaData(req: ByteArray) = lock.withLock {
        link.send(byteArrayOf(CMD_OTA_REQUEST.toByte()) + req, noResponse = true)
    }

    /** The most a frame of ours can carry after its code: the firmware's 176 bytes, or less with a small MTU. */
    val uiFrameMax: Int get() = minOf(175, link.mtu - 4)

    /** To the device's own interface and its answer; null: it has none that knows this. */
    suspend fun uiFrame(data: ByteArray): ByteArray? = try {
        command(byteArrayOf(CMD_UI_FRAME.toByte()) + data, 12_000, RESP_UI_FRAME).let { it.copyOfRange(1, it.size) }
    } catch (e: CompanionError) {
        if (e.errCode == null) throw e
        null
    }

    // ---- the companion's own settings: backup and restore ----

    /** A command that answers OK (or an error). */
    private suspend fun ok(frame: ByteArray) {
        command(frame, 5000, RESP_OK)
    }

    private fun le(v: Int) = ByteBuffer.allocate(4).order(ByteOrder.LITTLE_ENDIAN).putInt(v).array()

    /** [rx delay, airtime factor], each x1000. */
    suspend fun tuning(): Pair<Int, Int> {
        val f = command(byteArrayOf(CMD_GET_TUNING_PARAMS.toByte()), 5000, RESP_TUNING_PARAMS)
        if (f.size < 9) throw CompanionError("short reply")
        val b = ByteBuffer.wrap(f, 1, 8).order(ByteOrder.LITTLE_ENDIAN)
        return b.int to b.int
    }

    suspend fun setTuning(rx: Int, af: Int) = ok(byteArrayOf(CMD_SET_TUNING_PARAMS.toByte()) + le(rx) + le(af))

    /** [config, max hops]. */
    suspend fun autoAdd(): Pair<Int, Int> {
        val f = command(byteArrayOf(CMD_GET_AUTOADD_CONFIG.toByte()), 5000, RESP_AUTOADD_CONFIG)
        if (f.size < 2) throw CompanionError("short reply")
        return (f[1].toInt() and 0xff) to (if (f.size > 2) f[2].toInt() and 0xff else 0)
    }

    suspend fun setAutoAdd(config: Int, maxHops: Int) =
        ok(byteArrayOf(CMD_SET_AUTOADD_CONFIG.toByte(), config.toByte(), maxHops.toByte()))

    /** The default flood scope: its name (31 bytes) and key (16), or empty for none. */
    suspend fun floodScope(): ByteArray {
        val f = command(byteArrayOf(CMD_GET_DEFAULT_FLOOD_SCOPE.toByte()), 5000, RESP_DEFAULT_FLOOD_SCOPE)
        return f.copyOfRange(1, f.size)
    }

    suspend fun setFloodScope(nameAndKey: ByteArray) = ok(byteArrayOf(CMD_SET_DEFAULT_FLOOD_SCOPE.toByte()) + nameAndKey)

    /** "name:value,name:value" (sensor and GPS settings). */
    suspend fun customVars(): String {
        val f = command(byteArrayOf(CMD_GET_CUSTOM_VARS.toByte()), 5000, RESP_CUSTOM_VARS)
        return String(f, 1, f.size - 1, Charsets.UTF_8)
    }

    suspend fun setCustomVar(name: String, value: String) =
        ok(byteArrayOf(CMD_SET_CUSTOM_VAR.toByte()) + "$name:$value".toByteArray())

    /** A channel slot: [idx][name 32][secret 16]; null when there is no such slot. */
    suspend fun channel(idx: Int): ByteArray? = try {
        val f = command(byteArrayOf(CMD_GET_CHANNEL.toByte(), idx.toByte()), 5000, RESP_CHANNEL_INFO)
        if (f.size < 50) throw CompanionError("short reply")
        f.copyOfRange(1, 50)
    } catch (e: CompanionError) {
        null
    }

    suspend fun setChannel(slot: ByteArray) = ok(byteArrayOf(CMD_SET_CHANNEL.toByte()) + slot)

    /** The 64-byte identity, or null when its firmware does not give it out. */
    suspend fun privateKey(): ByteArray? {
        val f = command(byteArrayOf(CMD_EXPORT_PRIVATE_KEY.toByte()), 5000, RESP_PRIVATE_KEY, RESP_DISABLED)
        return if (code(f) == RESP_PRIVATE_KEY && f.size >= 65) f.copyOfRange(1, 65) else null
    }

    suspend fun setPrivateKey(key: ByteArray) = ok(byteArrayOf(CMD_IMPORT_PRIVATE_KEY.toByte()) + key)

    suspend fun setName(name: String) = ok(byteArrayOf(CMD_SET_ADVERT_NAME.toByte()) + name.toByteArray())

    /** [repeat]: the client repeat goes with the radio settings (left out it would be turned off). */
    suspend fun setRadio(freqKhz: Int, bwHz: Int, sf: Int, cr: Int, repeat: Int) =
        ok(byteArrayOf(CMD_SET_RADIO_PARAMS.toByte()) + le(freqKhz) + le(bwHz) + byteArrayOf(sf.toByte(), cr.toByte(), repeat.toByte()))

    suspend fun setTxPower(dbm: Int) = ok(byteArrayOf(CMD_SET_RADIO_TX_POWER.toByte(), dbm.toByte()))

    suspend fun setLatLon(lat: Int, lon: Int) = ok(byteArrayOf(CMD_SET_ADVERT_LATLON.toByte()) + le(lat) + le(lon))

    /** [manual add, telemetry modes, advert location policy, multi acks]. */
    suspend fun setOther(manualAdd: Int, telemetry: Int, locPolicy: Int, multiAcks: Int) =
        ok(byteArrayOf(CMD_SET_OTHER_PARAMS.toByte(), manualAdd.toByte(), telemetry.toByte(), locPolicy.toByte(), multiAcks.toByte()))

    suspend fun setPin(pin: Int) = ok(byteArrayOf(CMD_SET_DEVICE_PIN.toByte()) + le(pin))

    suspend fun setHashMode(mode: Int) = ok(byteArrayOf(CMD_SET_PATH_HASH_MODE.toByte(), 0, mode.toByte()))

    /** Adds (or updates) a contact from its frame as [contacts] gives it. */
    suspend fun addContact(frame: ByteArray) = restorePath(Contact(frame))
}
