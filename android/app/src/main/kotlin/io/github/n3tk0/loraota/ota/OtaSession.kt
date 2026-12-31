package io.github.n3tk0.loraota.ota

import io.github.n3tk0.loraota.R
import io.github.n3tk0.loraota.ble.CompanionRadio
import io.github.n3tk0.loraota.ble.Contact
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.NonCancellable
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.isActive
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext
import kotlin.math.ceil

/** An error for the user: a string resource and its arguments; [resumable]: the repeater keeps what it has. */
class OtaFailed(val res: Int, val args: List<Any> = emptyList(), val resumable: Boolean = false,
                /** The backup before the data could not be made: the update is paused, the user decides. */
                val backupFailed: Boolean = false) : Exception("OtaFailed($res)")

/** Thrown by the backup step of [OtaSession.run] (before the data): [message] says why. */
class BackupFailed(why: String) : Exception(why)

/** WAIT_AIR: our own limit of time on air. FALLBACK: GFSK is given up, the repeater has to come back to the normal channel. */
enum class Phase { START, SWITCH, FALLBACK, BACKUP, SEND, WAIT_AIR, FINISH, RESTART }

/**
 * One update: BEGIN on the normal channel, then both sides go to the side channel, DATA in windows
 * with a STATUS after each (lost packets are sent again from where the repeater is), END.
 * The same BEGIN again goes on with an update the repeater paused.
 */
class OtaSession(
    private val companion: CompanionRadio,
    private val repeater: Contact,
    radio: SideRadio,
    private val side: SideSwitch,
    private val budget: AirtimeBudget,
    private val log: (String) -> Unit,
    private val phase: (Phase, waitUntil: Long) -> Unit,
    private val progress: (sent: Int, total: Int) -> Unit,
    /** The repeater over Bluetooth (`start ble`): the update goes there, no side channel, no time-on-air limit. */
    private val ble: io.github.n3tk0.loraota.ble.RepeaterBleLink? = null,
    /**
     * The LoRa side channel to go on with when [radio] is GFSK and that does not work: refused by the repeater
     * (older firmware), or lost half way (out of its shorter reach). Null: such an error stops the update.
     */
    private val fallback: SideRadio? = null,
    /** The biggest piece this companion can send (see [loraChunk]); a paused update may go on with a smaller one. */
    private val chunkMax: Int = CHUNK,
    /** DATA goes with CMD_SEND_OTA_DATA (our companion from 2026-12-30): no reply frame per piece. */
    private val shortData: Boolean = false,
    /** Our companion: no airtime factor while on the side channel, so the pieces may go nearly back to back. */
    private val fastGap: Boolean = false,
    /**
     * Once on the side channel, before the first DATA: the backup of the repeater's settings (they go fast there). It gets
     * a keep-alive to call between its requests (the repeater pauses a silent update). A [BackupFailed] pauses the update.
     */
    private var beforeData: (suspend (keepAlive: suspend () -> Unit, radio: SideRadio) -> Unit)? = null,
    /** The repeater's INFO has FLAG_SACK: it keeps pieces out of order (older firmware's STATUS has padding there). */
    private val sackOn: Boolean = false,
    /** After a lost GFSK, both back on the normal channel: what each end counted there (`get gfsk`), into the log. */
    private val fskReport: suspend () -> Unit = {},
) {
    /** The side channel in use: [fallback] once GFSK gave up. */
    var radio: SideRadio = radio
        private set

    companion object {
        /** Stock companion with a small link MTU: CMD_SEND_BINARY_REQ with the whole 32-byte key, 9 AES blocks. */
        const val CHUNK = 128
        /** The same 9 AES blocks hold 8 more bytes (4 timestamp + 4 header + 136): the same time on air. */
        const val CHUNK_FULL_KEY = 136
        /** CMD_SEND_OTA_DATA (6-byte key prefix): 11 AES blocks, the most a 176-byte companion frame carries. */
        const val CHUNK_SHORT = 160
        const val WINDOW = 8                          // the first window; then it grows while nothing is lost
        const val WINDOW_MIN = 4
        const val WINDOW_STEP = 8
        const val WINDOW_MAX_SACK = 31                // the repeater keeps pieces up to 31 ahead (OTA_SACK_SLOTS - 1)
        const val WINDOW_MAX_PLAIN = 16               // older firmware drops what comes out of order: a loss costs the rest
        const val PACKET_GAP_FAST = 1.15              // our companion on the side channel sends with no airtime factor
        const val STATUS_SLACK_MS = 1500L             // on top of the time on air of STATUS and its reply (and a DATA still queued)
        const val BACKUP_LEASE_MINS = 5               // the companion's lease while the backup reads the settings
        const val KEEP_ALIVE_MS = 30_000L             // a STATUS this often while the backup reads (the repeater pauses after 90 s)
        const val RESTART_FIRST_ASK_MS = 12_000L      // the repeater restarts 10 s after END: ask from then on
        const val RESTART_ASK_EVERY_MS = 5_000L
        const val RESTART_ASK_FOR_MS = 90_000L        // the in-place copy of a big nRF image takes ~20 s, a slow boot more
        const val RESTART_INFO_TIMEOUT_MS = 6_000L    // one INFO on the normal channel (at least; see restartInfoTimeoutMs)

        /**
         * The piece size and whether it goes as CMD_SEND_OTA_DATA: [data6] our companion says it takes that command; [mtu]
         * the link's ATT MTU (one frame is one write of mtu - 3 bytes).
         */
        fun loraChunk(data6: Boolean, mtu: Int): Pair<Int, Boolean> = when {
            data6 && mtu - 3 >= 1 + 6 + 4 + CHUNK_SHORT -> CHUNK_SHORT to true
            mtu - 3 >= 1 + 32 + 4 + CHUNK_FULL_KEY -> CHUNK_FULL_KEY to false
            else -> CHUNK to false
        }

        /**
         * The pieces for the next window: [next] (always missing) and the ones after it the repeater does not keep yet
         * ([sack] bit i: piece next + 1 + i is there), at most [window]; without [hasSack] simply the next ones in a row.
         */
        fun pendingSeqs(next: Int, sack: Int, hasSack: Boolean, total: Int, window: Int): List<Int> {
            if (next >= total) return emptyList()
            if (!hasSack) return (next until minOf(total, next + window)).toList()
            val out = arrayListOf(next)
            var i = 0
            while (out.size < window && i < 31) {
                val seq = next + 1 + i
                if (seq >= total) break
                if (sack and (1 shl i) == 0) out.add(seq)
                i++
            }
            return out
        }

        /** Whether piece [seq] got there by this STATUS. */
        fun delivered(seq: Int, st: OtaProtocol.Status): Boolean =
            seq < st.nextSeq || (st.hasSack && seq > st.nextSeq && seq - st.nextSeq - 1 < 31 && st.sack and (1 shl (seq - st.nextSeq - 1)) != 0)

        /** The next window's size: bigger after one with no loss, half after one with loss. */
        fun nextWindow(window: Int, lost: Int, max: Int): Int =
            if (lost == 0) minOf(window + WINDOW_STEP, max) else maxOf(WINDOW_MIN, window / 2)
        const val SESSION_TIMEOUT_SECS = 90           // repeater pauses the session after this much silence
        const val SIDE_RADIO_DELAY_MS = 3500L         // repeater switches 2.5 s after its BEGIN reply
        const val MIN_LEASE_MINS = 2                  // renewed with every window; back by itself if the app is gone
        const val PAUSE_AFTER_MS = 45_000L            // a longer wait for time on air goes back to the normal channel
        const val KEEP_PAUSED_EVERY_MS = 15 * 60_000L // the repeater keeps a paused update 30 min from the last request
        const val STALL_MS = 10 * 60_000L             // sending this long with no packet getting there: stop (resumable)
        const val PACKET_GAP = 2.0                    // the companion waits as long as a packet took (airtime factor 1)
        const val BLE_WINDOW = 8                      // DATA over Bluetooth before a STATUS (the repeater queues 12 frames)
        const val BLE_BYTES_PER_SEC = 6_000           // a guess for the estimate, with the flash writes
        // fast settings (GFSK: ~13 ms a packet): the repeater still needs time for the patch and a flash page erase
        const val MIN_PACKET_GAP_SECS = 0.04
        private const val ST_BAD_ARG = 9
        const val FSK_FALLBACK_WAIT_MS = 150_000L     // a repeater lost on GFSK pauses after SESSION_TIMEOUT_SECS
        const val RESCUE_SETTLE_MS = 20_000L          // the repeater puts the rescue firmware in place 10 s after END

        /**
         * The wait after a DATA packet of [airtimeSecs]: as long again as it took (a companion with its airtime factor 1),
         * a little more than it took with our companion on the side channel ([fast]), never under [MIN_PACKET_GAP_SECS].
         */
        fun packetDelaySecs(airtimeSecs: Double, fast: Boolean = false): Double =
            maxOf(airtimeSecs * (if (fast) PACKET_GAP_FAST else PACKET_GAP), MIN_PACKET_GAP_SECS)

        /** The STATUS after each window: request and reply on air (and the repeater's wait before it answers), plus the phone-companion round trips. */
        fun windowOverheadSecs(radio: SideRadio, fast: Boolean = false): Double = (if (fast) 0.35 else 0.8) + 4 * radio.airtime(40)
    }

    private var onSide = false
    private var sideTried = false   // a switch was asked: its reply may be lost while the companion did switch
    private var begun = false   // the repeater took the BEGIN: a Stop drops the update there too
    /** The piece size of this update: [chunkMax], or the smaller one of a paused update that goes on. */
    private var chunk = chunkMax
    private var leaseUntil = 0L      // when the companion goes back by itself (its last `tempradio` lease)
    private var lastRequest = 0L     // the last OTA request to the repeater (it pauses a silent update)

    private suspend fun request(data: ByteArray, timeoutMs: Long, tries: Int): OtaProtocol.Reply? {
        repeat(tries) {
            lastRequest = System.currentTimeMillis()
            if (onSide) budget.add(radio.airtime(requestPacketSize(data.size)))
            val tag = companion.sendRequest(repeater, data)
            val resp = companion.awaitResponse(tag, timeoutMs)
            if (resp != null) {
                val r = OtaProtocol.parse(resp)
                if (r != null && r.op == (data[1].toInt() and 0xff)) return r
            }
        }
        return null
    }

    private suspend fun sideLease(mins: Int = leaseMins()) {
        sideTried = true
        try {
            side.enter(radio, mins)
            leaseUntil = System.currentTimeMillis() + mins * 60_000L
        } catch (e: SideSwitchFailed) {
            throw OtaFailed(R.string.err_side_channel, listOf(e.detail), resumable = onSide)
        }
    }

    /**
     * The lease again only when it is near its end: each `tempradio` sets the companion's radio up again (a reply that
     * comes in just then is lost), and a Bluetooth round trip per window is time too.
     */
    private suspend fun keepLease() {
        val need = leaseMins()
        // a whole window and its STATUS must fit in what is left; a lease twice that long renews every other window or so
        if (leaseUntil - System.currentTimeMillis() < need * 60_000L) sideLease(minOf(need * 2, 60))
    }

    /** While the backup reads: the repeater must not take the update for given up, nor the companion its lease. */
    private suspend fun keepAlive() {
        if (System.currentTimeMillis() - lastRequest >= KEEP_ALIVE_MS) {
            val r = request(OtaProtocol.status(), statusTimeoutMs(), 1)
            if (r != null && OtaProtocol.parseStatus(r).state != OtaProtocol.STATE_RECEIVING) throw BackupFailed("the repeater left the update")
        }
        if (leaseUntil - System.currentTimeMillis() < 60_000L) sideLease(maxOf(BACKUP_LEASE_MINS, leaseMins()))
    }

    /**
     * [beforeData] once: the backup on the side channel. When it fails the update is paused (the repeater back on the normal
     * channel, all kept) and the user is asked whether to go on without it.
     */
    private suspend fun backupStep() {
        val hook = beforeData ?: return
        beforeData = null
        phase(Phase.BACKUP, 0)
        try {
            // start() has just set a lease: a new one only when that is shorter than the backup may take
            if (leaseUntil - System.currentTimeMillis() < BACKUP_LEASE_MINS * 60_000L) sideLease(maxOf(BACKUP_LEASE_MINS, leaseMins()))
            lastRequest = System.currentTimeMillis()
            hook({ keepAlive() }, radio)
        } catch (e: BackupFailed) {
            log("backup failed: ${e.message}; the update is paused")
            request(OtaProtocol.pause(), statusTimeoutMs(), 2)
            normalRadio()
            throw OtaFailed(R.string.err_backup_failed, listOf(e.message ?: ""), resumable = true, backupFailed = true)
        }
    }

    private suspend fun normalRadio() {
        withContext(NonCancellable) { runCatching { side.leave() } }
        onSide = false
        sideTried = false
    }

    /** Long enough for a whole window and its STATUS tries, also with slow side channel settings. */
    private fun leaseMins(): Int {
        val windowSecs = WINDOW_MAX_SACK * radio.airtime(requestPacketSize(4 + chunk)) * PACKET_GAP + 4 * statusTimeoutMs() / 1000.0
        return ceil((windowSecs + 30) / 60).toInt().coerceIn(MIN_LEASE_MINS, 60)
    }

    /**
     * STATUS and its reply on air, a DATA that may still be in the companion's queue, the repeater's wait (50 ms on the
     * side channel with firmware from 2026-12-30, 300 ms before) and the Bluetooth round trips.
     */
    /**
     * One INFO after END, on the normal channel: request and reply on air there (about 20 and 90 bytes, the repeater's
     * 300 ms, the companion's airtime factor) and slack; 6 s at least. A late reply is lost when the next ask goes.
     */
    private val restartInfoTimeoutMs: Long
        get() {
            val main = companion.mainRadio() ?: return 12_000L
            val air = main.airtime(requestPacketSize(5)) + main.airtime(requestPacketSize(90))
            return maxOf(RESTART_INFO_TIMEOUT_MS, ((air * 2 + 0.3) * 1000).toLong() + 3_000L)
        }

    private fun statusTimeoutMs(): Long =
        ((radio.airtime(40) * 2 + radio.airtime(requestPacketSize(4 + chunk))) * 1000).toLong() + STATUS_SLACK_MS

    suspend fun info(timeoutMs: Long = 20_000, tries: Int = 2): OtaProtocol.Info {
        val r = request(OtaProtocol.info(), timeoutMs, tries) ?: throw OtaFailed(R.string.err_no_answer)
        if (r.status != 0) throw OtaFailed(OtaProtocol.statusRes(r.status))
        return OtaProtocol.parseInfo(r)
    }

    private var makeBegin: (SideRadio) -> ByteArray = { ByteArray(0) }

    /** GFSK is given up: the rest goes on [fallback]. */
    private fun useFallback(why: String) {
        val fb = fallback ?: return
        log("$why: going on with ${fb.label()} (${fb.cliArgs()})")
        radio = fb
    }

    /** BEGIN (a new update or the paused one), then both on the side channel; where the repeater is. */
    private suspend fun start(): OtaProtocol.Status {
        phase(Phase.START, 0)
        log("BEGIN ${radio.label()}")
        var begin = makeBegin(radio)
        var r = request(begin, 20_000, 2)
        if (r != null && r.status == ST_BAD_ARG && radio.isFsk && fallback != null) {
            // firmware before GFSK (or a radio that cannot) refuses sf 0: the same BEGIN on LoRa
            useFallback("the repeater refused GFSK")
            begin = makeBegin(radio)
            r = request(begin, 20_000, 2)
        }
        if (r != null && r.status != 0) throw OtaFailed(OtaProtocol.statusRes(r.status))
        // a paused update goes on with its own pieces when they fit (an older app's 128 B); bigger ones (Bluetooth):
        // drop it, start this one anew
        val c = r?.let { OtaProtocol.beginChunk(it) }
        if (c != null && c != chunk && c in 16..chunk) {
            log("the paused update goes on with its $c B pieces")
            chunk = c
        } else if (c != null && c != chunk) {
            log("the paused update has $c B pieces (Bluetooth): starting again")
            request(OtaProtocol.abort(), 20_000, 2)
            r = request(begin, 20_000, 2)
            if (r != null && r.status != 0) throw OtaFailed(OtaProtocol.statusRes(r.status))
        }
        begun = true
        // no reply may only mean the reply was lost, or the repeater is still on the side channel
        phase(Phase.SWITCH, 0)
        delay(SIDE_RADIO_DELAY_MS)
        try {
            sideLease()
        } catch (e: OtaFailed) {
            // our companion's radio refused GFSK (it says so with firmware from 2026-12-31): the repeater is there alone
            if (!radio.isFsk || fallback == null || e.args.none { "GFSK" in it.toString() }) throw e
            return fskLost("the companion's radio refused GFSK")
        }
        onSide = true
        log("side channel ${radio.cliArgs()}")
        // GFSK too weak from the first STATUS on: the repeater pauses on its own, go on on LoRa as in the DATA loop
        val st = status() ?: if (radio.isFsk && fallback != null) return fskLost()
                 else throw OtaFailed(if (r == null) R.string.err_no_answer else R.string.err_no_side, resumable = true)
        if (st.state != OtaProtocol.STATE_RECEIVING) throw OtaFailed(R.string.err_not_started)
        return st
    }

    /** Drops an update the repeater keeps paused (it waits on the normal channel). */
    suspend fun abortPaused() {
        request(OtaProtocol.abort(), 20_000, 2)
    }

    /** Waits for time on air on the normal channel; the repeater keeps what it has. */
    private suspend fun pauseFor(waitMs: Long) {
        log("pause ${waitMs / 60_000} min for time on air")
        request(OtaProtocol.pause(), statusTimeoutMs(), 2)
        normalRadio()
        val until = System.currentTimeMillis() + waitMs
        phase(Phase.WAIT_AIR, until)
        while (true) {
            val left = until - System.currentTimeMillis()
            if (left <= 0) break
            delay(minOf(left, KEEP_PAUSED_EVERY_MS))
            if (until - System.currentTimeMillis() > 0) request(OtaProtocol.status(), 20_000, 1)   // keep it
        }
    }

    /**
     * The whole update; returns what the repeater says after its restart (it runs the new image).
     * [rescue]: [new] is the rescue firmware ([patch] made from no bytes, [old] empty): it goes to its own place on
     * the repeater (BEGIN_RESCUE), which runs on with its firmware; returns its INFO once it says the rescue is in place.
     */
    suspend fun run(old: ByteArray, new: ByteArray, patch: ByteArray, inPlace: Boolean = false,
                    rescue: Boolean = false): OtaProtocol.Info {
        if (ble != null && ble.alive) {
            // next to the phone: the backup over Bluetooth first (fast there), before anything starts on the repeater
            beforeData?.let { hook ->
                beforeData = null
                phase(Phase.BACKUP, 0)
                try {
                    hook({ }, radio)
                } catch (e: BackupFailed) {
                    throw OtaFailed(R.string.err_backup_failed, listOf(e.message ?: ""), backupFailed = true)
                }
            }
            return runBle(ble, old, new, patch, inPlace, rescue)
        }
        val oldSha = if (rescue) OtaProtocol.NOTHING_SHA else io.github.n3tk0.loraota.delta.DetoolsPatch.sha256(old)
        val newSha = io.github.n3tk0.loraota.delta.DetoolsPatch.sha256(new)
        chunk = chunkMax
        // always asks for the biggest: the repeater goes on with a paused update's own (smaller) pieces and says so
        makeBegin = { r -> OtaProtocol.begin(patch.size, new.size, newSha, oldSha, chunkMax, r, SESSION_TIMEOUT_SECS,
            inPlace && !rescue, rescue) }
        fun total() = (patch.size + chunk - 1) / chunk
        var stopped = false
        var after: OtaProtocol.Info? = null
        try {
            var st = start()
            backupStep()
            if (st.state == OtaProtocol.STATE_RECEIVING && System.currentTimeMillis() - lastRequest > 1000) {
                st = status() ?: (if (radio.isFsk && fallback != null) fskLost() else lost())
                if (st.state != OtaProtocol.STATE_RECEIVING) throw OtaFailed(R.string.err_dropped)
            }
            var next = st.nextSeq
            var total = total()
            var window = WINDOW
            val gapFast = fastGap
            var stalledMs = 0L   // time spent sending with no progress (waits for time on air not counted)
            progress(next, total)
            while (next < total) {
                val maxWindow = if (st.hasSack) WINDOW_MAX_SACK else WINDOW_MAX_PLAIN
                val seqs = pendingSeqs(next, st.sack, st.hasSack, total, window)
                val all = seqs.map { seq -> seq to patch.copyOfRange(seq * chunk, minOf(patch.size, (seq + 1) * chunk)) }
                fun needFor(n: Int) = all.take(n).sumOf { radio.airtime(requestPacketSize(4 + it.second.size)) } + radio.airtime(requestPacketSize(2))
                // a window must fit in one hour's budget, or the wait for it never ends
                var count = all.size
                while (count > 1 && needFor(count) > budget.limitSecs) count--
                val need = needFor(count)
                if (need > budget.limitSecs) throw OtaFailed(R.string.err_air_too_small)
                val packets = all.take(count)
                val wait = budget.waitMs(need)
                if (wait > PAUSE_AFTER_MS) {
                    pauseFor(wait)
                    st = start()
                    total = total()
                    if (st.nextSeq > next) stalledMs = 0
                    next = st.nextSeq
                    continue
                }
                if (wait > 0) {
                    phase(Phase.WAIT_AIR, System.currentTimeMillis() + wait)
                    delay(wait)
                }
                phase(Phase.SEND, 0)
                val windowStart = System.currentTimeMillis()
                val before = next + Integer.bitCount(if (st.hasSack) st.sack else 0)
                keepLease()
                for ((seq, bytes) in packets) {
                    val t = radio.airtime(requestPacketSize(4 + bytes.size))
                    budget.add(t)
                    val d = OtaProtocol.data(seq, bytes)
                    if (shortData) companion.sendOtaData(repeater, d) else companion.sendRequest(repeater, d)
                    delay((packetDelaySecs(t, gapFast) * 1000).toLong())
                }
                st = status() ?: (if (radio.isFsk && fallback != null) fskLost() else lost())
                if (st.state != OtaProtocol.STATE_RECEIVING) throw OtaFailed(R.string.err_dropped)
                total = total()
                val lost = packets.count { !delivered(it.first, st) }
                window = nextWindow(window, lost, maxWindow)
                val after = st.nextSeq + Integer.bitCount(if (st.hasSack) st.sack else 0)
                if (after <= before) {
                    stalledMs += System.currentTimeMillis() - windowStart
                    if (stalledMs >= STALL_MS) throw OtaFailed(R.string.err_no_progress, resumable = true)
                } else {
                    stalledMs = 0
                }
                if (lost > 0) log("${packets.size - lost} of ${packets.size} got there, next ${st.nextSeq}, window $window")
                next = st.nextSeq
                progress(next, total)
            }

            phase(Phase.FINISH, 0)
            sideLease()
            log("END")
            var e: OtaProtocol.Reply? = null
            var ready = false
            for (attempt in 1..3) {
                e = request(OtaProtocol.end(), statusTimeoutMs(), 2)
                if (e != null) break
                // the END or its reply was lost: READY means it got there, RECEIVING means send it again
                val s = status() ?: break
                if (s.state == OtaProtocol.STATE_READY) ready = true
                if (s.state != OtaProtocol.STATE_RECEIVING) break
                log("END again")
            }
            // too little battery for the copy: the repeater paused it and keeps everything
            if (e != null && e.status == OtaProtocol.ERR_LOW_BATTERY)
                throw OtaFailed(R.string.st_low_battery, resumable = true)
            if (e != null && e.status != 0) {
                stopped = true   // the repeater gave up on this one
                throw OtaFailed(OtaProtocol.statusRes(e.status))
            }
            if (e != null || ready) begun = false   // the repeater has the new image: a Stop now must not drop it
            if (rescue) {
                // no restart: the repeater writes the rescue firmware's info 10 s after END and stays on its firmware
                phase(Phase.RESTART, System.currentTimeMillis() + RESTART_FIRST_ASK_MS)
                normalRadio()
                val i = infoAfterEnd() ?: throw OtaFailed(R.string.err_after_restart)
                if (!i.rescueOk) throw OtaFailed(R.string.err_rescue_not_in_place)
                log("the rescue firmware is in place")
                return i
            }
            phase(Phase.RESTART, System.currentTimeMillis() + RESTART_FIRST_ASK_MS)
            normalRadio()
            if (e == null) log("no answer to END, asking the repeater on the normal channel")
            // the repeater restarts 10 s after END; ask which firmware it runs (this also confirms it on ESP32)
            val i = infoAfterEnd() ?: throw OtaFailed(R.string.err_after_restart)
            // the END never got there: the repeater paused the update and keeps it
            if (i.state == OtaProtocol.STATE_PAUSED) throw OtaFailed(R.string.err_end_lost, resumable = true)
            // a .uf2 image is padded to 256 B; the repeater hashes only the bytes it runs (imageSize)
            val padded = i.imageSize in 1 until new.size && new.size - i.imageSize < 256 &&
                io.github.n3tk0.loraota.delta.DetoolsPatch.sha256(new.copyOf(i.imageSize)).contentEquals(i.imageSha)
            if (!i.imageSha.contentEquals(newSha) && !padded) throw OtaFailed(R.string.err_old_still_runs, listOf(i.ident))
            log("the repeater runs the new firmware")
            after = i
        } catch (e: Throwable) {
            // stopped by the user (the job is cancelled, not a timeout): drop it on the repeater too
            if (e is CancellationException && !currentCoroutineContext().isActive && begun) {
                withContext(NonCancellable) {
                    runCatching {
                        // a paused repeater is on the normal channel; one that is switching is on the side channel
                        if (request(OtaProtocol.abort(), if (onSide) statusTimeoutMs() else 20_000, 2) == null && !onSide) {
                            sideLease()
                            onSide = true
                            request(OtaProtocol.abort(), statusTimeoutMs(), 2)
                        }
                    }
                }
                stopped = true
            }
            throw if (e is OtaFailed || e is CancellationException || stopped) e
                  else OtaFailed(R.string.err_paused, listOf(e.message ?: e.toString()), resumable = true)
        } finally {
            if (onSide || sideTried) normalRadio()
        }
        return after!!
    }

    /**
     * After END, on the normal channel: INFO from [RESTART_FIRST_ASK_MS] on, every [RESTART_ASK_EVERY_MS], until the
     * repeater has left READY (it restarted, or put the rescue firmware in place) or [RESTART_ASK_FOR_MS] are over.
     * The last answer (maybe still READY), or null when none came.
     */
    private suspend fun infoAfterEnd(): OtaProtocol.Info? {
        delay(RESTART_FIRST_ASK_MS)
        val end = System.currentTimeMillis() + RESTART_ASK_FOR_MS
        var last: OtaProtocol.Info? = null
        while (true) {
            val t0 = System.currentTimeMillis()
            val i = try {
                info(restartInfoTimeoutMs, 1)
            } catch (e: CancellationException) {
                throw e
            } catch (e: io.github.n3tk0.loraota.ble.CompanionError) {
                throw e
            } catch (e: Exception) {
                null
            }
            if (i != null) {
                last = i
                if (i.state != OtaProtocol.STATE_READY) return i
            }
            if (System.currentTimeMillis() >= end) return last
            delay((RESTART_ASK_EVERY_MS - (System.currentTimeMillis() - t0)).coerceAtLeast(0))
        }
    }

    private suspend fun runBle(b: io.github.n3tk0.loraota.ble.RepeaterBleLink, old: ByteArray, new: ByteArray,
                               patch: ByteArray, inPlace: Boolean, rescue: Boolean): OtaProtocol.Info {
        try {
            val oldSha = if (rescue) OtaProtocol.NOTHING_SHA else io.github.n3tk0.loraota.delta.DetoolsPatch.sha256(old)
            return runLinkUpdate(b, oldSha, new, patch, inPlace && !rescue, "repeater", log, phase, progress, { begun = it },
                rescue) {
                runCatching { info(30_000) }.getOrNull() ?: runCatching { info(30_000) }.getOrNull()
                    ?: throw OtaFailed(R.string.err_after_restart)
            }
        } catch (e: Throwable) {
            // stopped by the user: drop it on the repeater too, while the link is there
            if (e is CancellationException && !currentCoroutineContext().isActive && begun) {
                withContext(NonCancellable) {
                    runCatching { b.ota(OtaProtocol.abort(), 3_000) }
                }
            }
            throw if (e is OtaFailed || e is CancellationException) e
                  else OtaFailed(R.string.err_paused, listOf(e.message ?: e.toString()), resumable = true)
        }
    }

    /**
     * No answer on GFSK: the link is too weak for it (or someone stood in the way). The repeater pauses the update
     * after [SESSION_TIMEOUT_SECS] and goes back to the normal channel; once it says PAUSED there, the same BEGIN
     * goes on from where it stopped on [fallback].
     */
    private suspend fun fskLost(why: String = "no answer on GFSK"): OtaProtocol.Status {
        normalRadio()
        useFallback(why)
        log("waiting for the repeater to pause the update on the normal channel")
        phase(Phase.FALLBACK, System.currentTimeMillis() + FSK_FALLBACK_WAIT_MS)
        val until = System.currentTimeMillis() + FSK_FALLBACK_WAIT_MS
        while (System.currentTimeMillis() < until) {
            // a short wait per ask (by the normal channel): the repeater comes back on its own (55 s with firmware from
            // 2026-12-30, ~90 s before), and the first asks go while it is still away
            val r = request(OtaProtocol.status(), restartInfoTimeoutMs, 1)
            if (r != null) {
                val s = OtaProtocol.parseStatus(r)
                if (s.state == OtaProtocol.STATE_FAILED) throw OtaFailed(OtaProtocol.statusRes(r.status))
                // PAUSED: go on from where it stopped. IDLE: it never got the BEGIN, or restarted: BEGIN on LoRa
                if (s.state == OtaProtocol.STATE_PAUSED || s.state == OtaProtocol.STATE_IDLE) {
                    fskReport()
                    return start()
                }
            }
            delay(5_000)   // also after an answer: still on GFSK for a while (RECEIVING), do not ask in a tight loop
        }
        throw OtaFailed(R.string.err_lost, resumable = true)
    }

    /**
     * No answer on the side channel. A repeater that gave up (patch or flash error) is back on the
     * normal channel: ask there, so such an error is not offered as one to go on with.
     */
    private suspend fun lost(): Nothing {
        normalRadio()
        val r = request(OtaProtocol.status(), 20_000, 1)
        if (r != null && OtaProtocol.parseStatus(r).state == OtaProtocol.STATE_FAILED)
            throw OtaFailed(OtaProtocol.statusRes(r.status))
        throw OtaFailed(R.string.err_lost, resumable = true)
    }

    private suspend fun status(): OtaProtocol.Status? {
        val r = request(OtaProtocol.status(), statusTimeoutMs(), 4) ?: return null
        val s = OtaProtocol.parseStatus(r).let { if (sackOn) it else it.copy(sack = 0, hasSack = false) }
        if (s.state == OtaProtocol.STATE_FAILED) throw OtaFailed(OtaProtocol.statusRes(r.status))
        return s
    }
}

/**
 * The same update over Bluetooth: the same packets (BEGIN, DATA in windows with a STATUS after each, END), bigger
 * chunks, no side channel and no waits for time on air. The repeater stages and checks the image as over LoRa: its
 * old firmware runs until the new one is whole and checked, a cut link only pauses the update.
 */
suspend fun runLinkUpdate(
    b: OtaLink, oldSha: ByteArray, new: ByteArray, patch: ByteArray, inPlace: Boolean, what: String,
    log: (String) -> Unit, phase: (Phase, Long) -> Unit, progress: (Int, Int) -> Unit,
    setBegun: (Boolean) -> Unit, rescue: Boolean = false, infoAfter: suspend () -> OtaProtocol.Info,
): OtaProtocol.Info {
    val asked = b.otaChunk
    val newSha = io.github.n3tk0.loraota.delta.DetoolsPatch.sha256(new)
    suspend fun req(d: ByteArray, timeoutMs: Long = 8_000): OtaProtocol.Reply? =
        b.ota(d, timeoutMs)?.let { OtaProtocol.parse(it) }?.takeIf { it.op == (d[1].toInt() and 0xff) }
    suspend fun status(): OtaProtocol.Status? {
        repeat(3) {
            val r = req(OtaProtocol.status()) ?: return@repeat
            val s = OtaProtocol.parseStatus(r)
            if (s.state == OtaProtocol.STATE_FAILED) throw OtaFailed(OtaProtocol.statusRes(r.status))
            return s
        }
        return null
    }

    phase(Phase.START, 0)
    log("BEGIN over Bluetooth to the $what, ${patch.size} B")
    // the repeater hashes its image first: seconds
    val r = req(OtaProtocol.begin(patch.size, new.size, newSha, oldSha, asked, null, 60, inPlace, rescue), 30_000)
        ?: throw OtaFailed(R.string.err_no_answer)
    if (r.status != 0) throw OtaFailed(OtaProtocol.statusRes(r.status))
    // an update paused over LoRa goes on with its own (smaller) pieces: the repeater says which
    val chunk = OtaProtocol.beginChunk(r)?.takeIf { it in 16..asked } ?: asked
    val total = (patch.size + chunk - 1) / chunk
    if (chunk != asked) log("going on with $chunk B pieces")
    setBegun(true)
    var st = status() ?: throw OtaFailed(R.string.err_lost, resumable = true)
    if (st.state != OtaProtocol.STATE_RECEIVING) throw OtaFailed(R.string.err_not_started)
    var next = st.nextSeq
    var stuck = 0
    phase(Phase.SEND, 0)
    progress(next, total)
    while (next < total) {
        val end = minOf(total, next + OtaSession.BLE_WINDOW)
        try {
            for (seq in next until end) {
                b.otaData(OtaProtocol.data(seq, patch.copyOfRange(seq * chunk, minOf(patch.size, (seq + 1) * chunk))))
            }
        } catch (e: OtaLinkLost) {
            throw OtaFailed(R.string.err_lost, resumable = true)
        }
        st = status() ?: throw OtaFailed(R.string.err_lost, resumable = true)
        if (st.state != OtaProtocol.STATE_RECEIVING) throw OtaFailed(R.string.err_dropped)
        if (st.nextSeq <= next) {
            if (++stuck >= 20) throw OtaFailed(R.string.err_no_progress, resumable = true)
        } else {
            stuck = 0
        }
        if (st.nextSeq < end) log("resending from ${st.nextSeq}")
        next = st.nextSeq
        progress(next, total)
    }

    phase(Phase.FINISH, 0)
    log("END")
    var e: OtaProtocol.Reply? = null
    for (attempt in 1..3) {
        e = req(OtaProtocol.end(), 15_000)
        if (e != null) break
        val s = status() ?: break
        if (s.state != OtaProtocol.STATE_RECEIVING) break
    }
    if (e != null && e.status == OtaProtocol.ERR_LOW_BATTERY) throw OtaFailed(R.string.st_low_battery, resumable = true)
    if (e != null && e.status != 0) throw OtaFailed(OtaProtocol.statusRes(e.status))
    setBegun(false)   // the repeater has the new image: a Stop now must not drop it
    if (rescue) {
        // the rescue firmware goes to its own place 10 s after END: no restart, the link stays
        phase(Phase.RESTART, System.currentTimeMillis() + OtaSession.RESCUE_SETTLE_MS)
        kotlinx.coroutines.delay(OtaSession.RESCUE_SETTLE_MS)
        val ri = (req(OtaProtocol.info(), 10_000) ?: req(OtaProtocol.info(), 10_000))
            ?.takeIf { it.status == 0 }?.let { OtaProtocol.parseInfo(it) } ?: infoAfter()
        if (!ri.rescueOk) throw OtaFailed(R.string.err_rescue_not_in_place)
        log("the rescue firmware is in place")
        return ri
    }
    phase(Phase.RESTART, System.currentTimeMillis() + 30_000)
    // it restarts after END (the Bluetooth link goes with it) and the bootloader copies; then ask again
    b.closeAfterUpdate()
    kotlinx.coroutines.delay(30_000)
    val i = infoAfter()
    // the END never got there: paused, or still waiting for it (its 60 s timeout not over yet)
    if (i.state == OtaProtocol.STATE_PAUSED || i.state == OtaProtocol.STATE_RECEIVING)
        throw OtaFailed(R.string.err_end_lost, resumable = true)
    val padded = i.imageSize in 1 until new.size && new.size - i.imageSize < 256 &&
        io.github.n3tk0.loraota.delta.DetoolsPatch.sha256(new.copyOf(i.imageSize)).contentEquals(i.imageSha)
    if (!i.imageSha.contentEquals(newSha) && !padded) throw OtaFailed(R.string.err_old_still_runs, listOf(i.ident))
    log("the $what runs the new firmware")
    return i
}

/**
 * Estimated minutes for a delta of [patchSize] bytes, with the hourly limit on time on air. [chunk], [fast] (our companion:
 * no airtime factor, short replies) and [window] (the usual window size once it has grown) as the session will run.
 */
fun estimateMinutes(radio: SideRadio, budget: AirtimeBudget, patchSize: Int, chunk: Int = OtaSession.CHUNK,
                    fast: Boolean = false, window: Int = OtaSession.WINDOW): Double {
    val packets = (patchSize + chunk - 1) / chunk
    val perPacket = radio.airtime(requestPacketSize(4 + chunk))
    val statuses = (packets / window + 1) * radio.airtime(requestPacketSize(2))
    val onAir = packets * perPacket + statuses
    val sending = packets * OtaSession.packetDelaySecs(perPacket, fast) + (packets / window + 1) * OtaSession.windowOverheadSecs(radio, fast) +
        (if (fast) 20 else 40)
    val free = (budget.limitSecs - budget.usedSecs()).coerceAtLeast(0.0)
    val extraHours = if (onAir <= free) 0.0 else ceil((onAir - free) / budget.limitSecs)
    return (sending + extraHours * 3600) / 60.0
}
