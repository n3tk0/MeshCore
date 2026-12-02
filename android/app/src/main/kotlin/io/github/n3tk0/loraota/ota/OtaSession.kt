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
class OtaFailed(val res: Int, val args: List<Any> = emptyList(), val resumable: Boolean = false) : Exception("OtaFailed($res)")

enum class Phase { START, SWITCH, SEND, WAIT_AIR, FINISH, RESTART }

/**
 * One update: BEGIN on the normal channel, then both sides go to the side channel, DATA in windows
 * with a STATUS after each (lost packets are sent again from where the repeater is), END.
 * The same BEGIN again goes on with an update the repeater paused.
 */
class OtaSession(
    private val companion: CompanionRadio,
    private val repeater: Contact,
    private val radio: SideRadio,
    private val side: SideSwitch,
    private val budget: AirtimeBudget,
    private val log: (String) -> Unit,
    private val phase: (Phase, waitUntil: Long) -> Unit,
    private val progress: (sent: Int, total: Int) -> Unit,
    /** The repeater over Bluetooth (`start ble`): the update goes there, no side channel, no time-on-air limit. */
    private val ble: io.github.n3tk0.loraota.ble.RepeaterBleLink? = null,
) {
    companion object {
        const val CHUNK = 128
        const val WINDOW = 8
        const val SESSION_TIMEOUT_SECS = 90           // repeater pauses the session after this much silence
        const val SIDE_RADIO_DELAY_MS = 3500L         // repeater switches 2.5 s after its BEGIN reply
        const val MIN_LEASE_MINS = 2                  // renewed with every window; back by itself if the app is gone
        const val PAUSE_AFTER_MS = 45_000L            // a longer wait for time on air goes back to the normal channel
        const val KEEP_PAUSED_EVERY_MS = 15 * 60_000L // the repeater keeps a paused update 30 min from the last request
        const val STALL_MS = 10 * 60_000L             // sending this long with no packet getting there: stop (resumable)
        const val PACKET_GAP = 2.0                    // the companion waits as long as a packet took (airtime factor 1)
        const val BLE_WINDOW = 8                      // DATA over Bluetooth before a STATUS (the repeater queues 12 frames)
        const val BLE_BYTES_PER_SEC = 6_000           // a guess for the estimate, with the flash writes
    }

    private var onSide = false
    private var sideTried = false   // a switch was asked: its reply may be lost while the companion did switch
    private var begun = false   // the repeater took the BEGIN: a Stop drops the update there too

    private suspend fun request(data: ByteArray, timeoutMs: Long, tries: Int): OtaProtocol.Reply? {
        repeat(tries) {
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

    private suspend fun sideLease() {
        sideTried = true
        try {
            side.enter(radio, leaseMins())
        } catch (e: SideSwitchFailed) {
            throw OtaFailed(R.string.err_side_channel, listOf(e.detail), resumable = onSide)
        }
    }

    private suspend fun normalRadio() {
        withContext(NonCancellable) { runCatching { side.leave() } }
        onSide = false
        sideTried = false
    }

    /** Long enough for a whole window and its STATUS tries, also with slow side channel settings. */
    private fun leaseMins(): Int {
        val windowSecs = WINDOW * radio.airtime(requestPacketSize(4 + CHUNK)) * PACKET_GAP + 4 * statusTimeoutMs() / 1000.0
        return ceil((windowSecs + 30) / 60).toInt().coerceIn(MIN_LEASE_MINS, 60)
    }

    private fun statusTimeoutMs(): Long = (radio.airtime(40) * 2 * 1000).toLong() + 4000

    suspend fun info(timeoutMs: Long = 20_000, tries: Int = 2): OtaProtocol.Info {
        val r = request(OtaProtocol.info(), timeoutMs, tries) ?: throw OtaFailed(R.string.err_no_answer)
        if (r.status != 0) throw OtaFailed(OtaProtocol.statusRes(r.status))
        return OtaProtocol.parseInfo(r)
    }

    /** BEGIN (a new update or the paused one), then both on the side channel; where the repeater is. */
    private suspend fun start(begin: ByteArray): OtaProtocol.Status {
        phase(Phase.START, 0)
        log("BEGIN")
        var r = request(begin, 20_000, 2)
        if (r != null && r.status != 0) throw OtaFailed(OtaProtocol.statusRes(r.status))
        // a paused update that went over Bluetooth has pieces too big for LoRa: drop it, start this one anew
        val c = r?.let { OtaProtocol.beginChunk(it) }
        if (c != null && c != CHUNK) {
            log("the paused update has $c B pieces (Bluetooth): starting again")
            request(OtaProtocol.abort(), 20_000, 2)
            r = request(begin, 20_000, 2)
            if (r != null && r.status != 0) throw OtaFailed(OtaProtocol.statusRes(r.status))
        }
        begun = true
        // no reply may only mean the reply was lost, or the repeater is still on the side channel
        phase(Phase.SWITCH, 0)
        delay(SIDE_RADIO_DELAY_MS)
        sideLease()
        onSide = true
        log("side channel ${radio.cliArgs()}")
        val st = status() ?: throw OtaFailed(if (r == null) R.string.err_no_answer else R.string.err_no_side, resumable = true)
        if (st.state != OtaProtocol.STATE_RECEIVING) throw OtaFailed(R.string.err_not_started)
        return st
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

    /** The whole update; returns what the repeater says after its restart (it runs the new image). */
    suspend fun run(old: ByteArray, new: ByteArray, patch: ByteArray, inPlace: Boolean = false): OtaProtocol.Info {
        if (ble != null && ble.alive) return runBle(ble, old, new, patch, inPlace)
        val oldSha = io.github.n3tk0.loraota.delta.DetoolsPatch.sha256(old)
        val newSha = io.github.n3tk0.loraota.delta.DetoolsPatch.sha256(new)
        val total = (patch.size + CHUNK - 1) / CHUNK
        val begin = OtaProtocol.begin(patch.size, new.size, newSha, oldSha, CHUNK, radio, SESSION_TIMEOUT_SECS, inPlace)
        var stopped = false
        var after: OtaProtocol.Info? = null
        try {
            var st = start(begin)
            var next = st.nextSeq
            var stalledMs = 0L   // time spent sending with no progress (waits for time on air not counted)
            progress(next, total)
            while (next < total) {
                val all = (next until minOf(total, next + WINDOW)).map { seq -> patch.copyOfRange(seq * CHUNK, minOf(patch.size, (seq + 1) * CHUNK)) }
                fun needFor(n: Int) = all.take(n).sumOf { radio.airtime(requestPacketSize(4 + it.size)) } + radio.airtime(requestPacketSize(2))
                // a window must fit in one hour's budget, or the wait for it never ends
                var count = all.size
                while (count > 1 && needFor(count) > budget.limitSecs) count--
                val need = needFor(count)
                if (need > budget.limitSecs) throw OtaFailed(R.string.err_air_too_small)
                val packets = all.take(count)
                val wait = budget.waitMs(need)
                if (wait > PAUSE_AFTER_MS) {
                    pauseFor(wait)
                    st = start(begin)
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
                sideLease()
                packets.forEachIndexed { i, bytes ->
                    val t = radio.airtime(requestPacketSize(4 + bytes.size))
                    budget.add(t)
                    companion.sendRequest(repeater, OtaProtocol.data(next + i, bytes))
                    delay((t * PACKET_GAP * 1000).toLong())
                }
                st = status() ?: lost()
                if (st.state != OtaProtocol.STATE_RECEIVING) throw OtaFailed(R.string.err_dropped)
                if (st.nextSeq <= next) {
                    stalledMs += System.currentTimeMillis() - windowStart
                    if (stalledMs >= STALL_MS) throw OtaFailed(R.string.err_no_progress, resumable = true)
                } else {
                    stalledMs = 0
                }
                if (st.nextSeq < next + packets.size) log("resending from ${st.nextSeq}")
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
            phase(Phase.RESTART, System.currentTimeMillis() + 30_000)
            normalRadio()
            if (e == null) log("no answer to END, asking the repeater on the normal channel")
            // the repeater restarts 10 s after END; ask which firmware it runs (this also confirms it on ESP32)
            delay(30_000)
            val i = runCatching { info(30_000) }.getOrNull() ?: runCatching { info(30_000) }.getOrNull()
                ?: throw OtaFailed(R.string.err_after_restart)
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

    private suspend fun runBle(b: io.github.n3tk0.loraota.ble.RepeaterBleLink, old: ByteArray, new: ByteArray,
                               patch: ByteArray, inPlace: Boolean): OtaProtocol.Info {
        try {
            return runBleImpl(b, old, new, patch, inPlace, log, phase, progress, { begun = it }) {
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
        val s = OtaProtocol.parseStatus(r)
        if (s.state == OtaProtocol.STATE_FAILED) throw OtaFailed(OtaProtocol.statusRes(r.status))
        return s
    }
}

/**
 * The same update over Bluetooth: the same packets (BEGIN, DATA in windows with a STATUS after each, END), bigger
 * chunks, no side channel and no waits for time on air. The repeater stages and checks the image as over LoRa: its
 * old firmware runs until the new one is whole and checked, a cut link only pauses the update.
 */
private suspend fun OtaSession.runBleImpl(
    b: io.github.n3tk0.loraota.ble.RepeaterBleLink, old: ByteArray, new: ByteArray, patch: ByteArray, inPlace: Boolean,
    log: (String) -> Unit, phase: (Phase, Long) -> Unit, progress: (Int, Int) -> Unit,
    setBegun: (Boolean) -> Unit, infoAfter: suspend () -> OtaProtocol.Info,
): OtaProtocol.Info {
    val asked = io.github.n3tk0.loraota.ble.RepeaterBleLink.OTA_CHUNK
    val oldSha = io.github.n3tk0.loraota.delta.DetoolsPatch.sha256(old)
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
    log("BEGIN over Bluetooth, ${patch.size} B")
    // the repeater hashes its image first: seconds
    val r = req(OtaProtocol.begin(patch.size, new.size, newSha, oldSha, asked, null, 60, inPlace), 30_000)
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
        } catch (e: io.github.n3tk0.loraota.ble.RepeaterBleFailed) {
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
    phase(Phase.RESTART, System.currentTimeMillis() + 30_000)
    // it restarts 10 s after END (the Bluetooth link goes with it) and the bootloader copies; then ask over LoRa
    b.close()
    kotlinx.coroutines.delay(30_000)
    val i = infoAfter()
    // the END never got there: paused, or still waiting for it (its 60 s timeout not over yet)
    if (i.state == OtaProtocol.STATE_PAUSED || i.state == OtaProtocol.STATE_RECEIVING)
        throw OtaFailed(R.string.err_end_lost, resumable = true)
    val padded = i.imageSize in 1 until new.size && new.size - i.imageSize < 256 &&
        io.github.n3tk0.loraota.delta.DetoolsPatch.sha256(new.copyOf(i.imageSize)).contentEquals(i.imageSha)
    if (!i.imageSha.contentEquals(newSha) && !padded) throw OtaFailed(R.string.err_old_still_runs, listOf(i.ident))
    log("the repeater runs the new firmware")
    return i
}

/** Estimated minutes for a delta of [patchSize] bytes, with the hourly limit on time on air. */
fun estimateMinutes(radio: SideRadio, budget: AirtimeBudget, patchSize: Int): Double {
    val packets = (patchSize + OtaSession.CHUNK - 1) / OtaSession.CHUNK
    val perPacket = radio.airtime(requestPacketSize(4 + OtaSession.CHUNK))
    val statuses = (packets / OtaSession.WINDOW + 1) * radio.airtime(requestPacketSize(2))
    val onAir = packets * perPacket + statuses
    val sending = packets * perPacket * OtaSession.PACKET_GAP + (packets / OtaSession.WINDOW + 1) * 3.0 + 40
    val free = (budget.limitSecs - budget.usedSecs()).coerceAtLeast(0.0)
    val extraHours = if (onAir <= free) 0.0 else ceil((onAir - free) / budget.limitSecs)
    return (sending + extraHours * 3600) / 60.0
}
