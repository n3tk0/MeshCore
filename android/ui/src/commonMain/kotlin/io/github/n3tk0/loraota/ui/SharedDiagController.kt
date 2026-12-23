package io.github.n3tk0.loraota.ui

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import io.github.n3tk0.loraota.backup.DeviceKind
import io.github.n3tk0.loraota.ota.AgcTrend
import io.github.n3tk0.loraota.ota.DiagContext
import io.github.n3tk0.loraota.ota.DiagMode
import io.github.n3tk0.loraota.ota.DiagPage
import io.github.n3tk0.loraota.ota.DiagResult
import io.github.n3tk0.loraota.ota.DiagRules
import io.github.n3tk0.loraota.ota.DiagStatus
import io.github.n3tk0.loraota.ota.DiagStore
import io.github.n3tk0.loraota.ota.DiagTrend
import io.github.n3tk0.loraota.ota.HistorySeries
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

enum class DiagPhase { IDLE, STARTING, RUNNING, FETCHING, DONE }

/** The companion's own one-hop test of the repeater, a second test point beside the repeater's run. */
enum class DiagPhoneState { NONE, MEASURING, OK, NO_REPLY }

/** [outDb]: what the repeater hears of us, [inDb]: what we hear of it. */
class DiagPhone(val state: DiagPhoneState, val outDb: Double?, val inDb: Double?)

/** A gated request was not sent: the LoRa airtime budget is used up. */
class DiagBudgetException : Exception()

/** What the diagnose run and its card need: the Android app's AppViewModel and the Windows program's model. */
interface DiagHost {
    val diagScope: CoroutineScope
    val diagStore: DiagStore
    val healthKind: DeviceKind
    val healthDeviceName: String
    val busy: Boolean
    /** Other work (or a reconnect) is on the air: the card waits for it. */
    val diagBusy: Boolean get() = busy
    val historyMissing: Boolean
    val historyCache: Map<Pair<Int, Int>, HistorySeries>
    /** null: not a repeater page with a logged-in repeater (no phone test button). */
    val diagPhone: DiagPhone?
    fun diagPhoneTest()
    /** The key (hex) of the device of the Health page, "" when not connected. */
    fun diagDeviceKey(kind: DeviceKind): String
    fun diagText(name: String, vararg args: Any): String
    /** "5 minutes ago". */
    fun diagAgo(ms: Long): String
    /** One console command and its reply; null: no answer. Throws [DiagBudgetException] when [gate] and no airtime. */
    suspend fun diagExchange(kind: DeviceKind, cmd: String, gate: Boolean): String?
    /** Can this companion read a repeater's console replies? */
    suspend fun diagCanRead(): Boolean
    suspend fun diagLoadSeries(ring: Int, field: Int): HistorySeries?
    /** A run is about to start (a live link follow is stopped). */
    fun diagBeforeStart() {}
    fun diagStoreFailed(e: Throwable) {}
}

/**
 * The device's own test run (`diagnose`): started, polled while the card is on screen, its result read page by page
 * and kept, and a recommendation's command applied. The card ([DiagnoseCard]) shows this.
 */
class DiagController(val host: DiagHost) {
    private val diagStore get() = host.diagStore
    var diagPhase by mutableStateOf(DiagPhase.IDLE)
    var diagMode by mutableStateOf(DiagMode.QUICK)
    var diagStatus by mutableStateOf<DiagStatus.Run?>(null)
    var diagResult by mutableStateOf<DiagResult?>(null)
    var diagResultTime by mutableStateOf(0L)
    var diagRuns by mutableStateOf<List<DiagStore.Run>>(emptyList())
    /** The run to compare the next result with (set by "Check again"); null: no comparison. */
    var diagBefore by mutableStateOf<DiagResult?>(null)
    var diagNote by mutableStateOf("")
    var diagNoteError by mutableStateOf(false)
    var diagUnsupported by mutableStateOf(false)
    var diagTrend by mutableStateOf(AgcTrend.NONE)
    var diagApplying by mutableStateOf(false)
    /** A console exchange of the diagnose card is on the air: other work waits (and this waits for other work). */
    var diagIo by mutableStateOf(false)
        private set
    /** Set when a gated diagnose request was not sent because the LoRa airtime budget is used up. */
    private var diagBudgetHit = false
    /** The full run waits for the person's yes (its A/B tests degrade receiving); the value is "compare" of the start. */
    var diagConfirmFull by mutableStateOf<Boolean?>(null)
    private var diagJob: Job? = null
    private var diagKey = ""

    /** The companion's own test of the repeater (the one-hop trace) in a form the rules take. */
    val diagContext: DiagContext get() {
        val p = host.diagPhone.takeIf { it?.state == DiagPhoneState.OK && host.healthKind == DeviceKind.REPEATER }
        return DiagContext(appOutDb = p?.outDb, appInDb = p?.inDb, agcTrend = diagTrend)
    }

    private fun setDiagNote(text: String, error: Boolean = false) {
        diagNote = text
        diagNoteError = error
    }

    /** Waits for other work, then one exclusive piece of talking to the device; null when it never got its turn. */
    private suspend fun <T> diagExclusive(block: suspend () -> T): T? {
        var waited = 0
        while (host.diagBusy || diagIo) {
            if (waited++ > 60) return null
            delay(250)
        }
        diagIo = true
        try {
            return block()
        } finally {
            diagIo = false
        }
    }

    /** One console command and its reply (without "> "); null: no answer, or the LoRa airtime is used up ([gate]). */
    private suspend fun diagAsk(kind: DeviceKind, cmd: String, gate: Boolean = false): String? = diagExclusive {
        try {
            host.diagExchange(kind, cmd, gate)
        } catch (e: CancellationException) {
            throw e
        } catch (e: DiagBudgetException) {
            diagBudgetHit = true
            null
        } catch (e: Exception) {
            null   // a failed exchange (Bluetooth, radio) is no answer: not a firmware "Err" reply
        }
    }

    /** The card came on screen (or the device changed): what is stored, then what the device says. */
    fun diagEnter() {
        val kind = host.healthKind
        val key = host.diagDeviceKey(kind)
        if (key.isEmpty()) return
        diagJob?.cancel()
        if (key != diagKey) {
            diagKey = key
            diagPhase = DiagPhase.IDLE
            diagStatus = null
            diagResult = null
            diagResultTime = 0
            diagBefore = null
            diagTrend = AgcTrend.NONE
            diagUnsupported = false
            setDiagNote("")
        }
        diagJob = host.diagScope.launch {
            diagRuns = withContext(Dispatchers.IO) { diagStore.runs(key) }
            if (diagResult == null) diagRuns.lastOrNull()?.let { diagResult = it.result; diagResultTime = it.time }
            if (kind == DeviceKind.REPEATER && !host.diagCanRead()) { diagUnsupported = true; return@launch }
            diagBudgetHit = false
            val st = diagAsk(kind, DiagStatus.COMMAND, gate = true)?.let { DiagStatus.parse(it) }
            when (st) {
                // no answer now (a transport failure, retryable): the stored result stays, not "unsupported"
                null -> {
                    diagResult?.let { diagLoadTrend(kind, it) }
                    setDiagNote(if (diagBudgetHit) host.diagText("diag_budget") else host.diagText("health_no_answer"), true)
                }
                is DiagStatus.Unsupported, is DiagStatus.Error -> diagUnsupported = true
                is DiagStatus.Run -> { diagUnsupported = false; diagPoll(kind, key, st) }
                is DiagStatus.Done -> {
                    diagUnsupported = false
                    val stored = diagRuns.lastOrNull()?.time
                    if (diagResult == null || DiagStatus.isStale(stored, st, System.currentTimeMillis())) diagFetch(kind, key)
                    else { diagPhase = DiagPhase.DONE; diagResult?.let { diagLoadTrend(kind, it) } }   // a current stored result: the trend too
                }
                else -> { diagUnsupported = false; if (diagResult != null) { diagPhase = DiagPhase.DONE; diagLoadTrend(kind, diagResult!!) } }
            }
        }
    }

    /** The card left the screen (or Health closed): polling ends, the run goes on in the device, the result stays there. */
    fun diagLeave() {
        diagJob?.cancel()
        diagJob = null
        if (diagPhase != DiagPhase.DONE) diagPhase = if (diagResult != null) DiagPhase.DONE else DiagPhase.IDLE
        diagStatus = null
    }

    /** [compare]: "Check again" - the shown result is what the new one is set against. */
    fun diagStart(mode: DiagMode, compare: Boolean = false, confirmed: Boolean = false) {
        if (diagPhase == DiagPhase.STARTING || diagPhase == DiagPhase.RUNNING || diagPhase == DiagPhase.FETCHING) return
        val kind = host.healthKind
        val key = host.diagDeviceKey(kind)
        if (key.isEmpty()) return
        if (host.diagBusy || diagApplying) { setDiagNote(host.diagText("busy_try_again")); return }
        // the full run's A/B tests degrade receiving for minutes: only after the person said yes
        if (mode == DiagMode.FULL && !confirmed) { diagConfirmFull = compare; return }
        diagJob?.cancel()
        host.diagBeforeStart()
        diagMode = mode
        diagBefore = if (compare) diagResult else null
        setDiagNote("")
        diagPhase = DiagPhase.STARTING
        diagJob = host.diagScope.launch {
            diagBudgetHit = false
            var reply = diagAsk(kind, DiagStatus.start(mode, confirm = confirmed), gate = true)
            // a firmware from before `confirm`: it takes the plain command (the person has said yes already)
            if (confirmed && mode == DiagMode.FULL && reply != null && DiagStatus.isUsageError(reply)) {
                reply = diagAsk(kind, DiagStatus.start(mode), gate = true)
            }
            when {
                reply == null -> {
                    diagPhase = if (diagResult != null) DiagPhase.DONE else DiagPhase.IDLE
                    setDiagNote(if (diagBudgetHit) host.diagText("diag_budget") else host.diagText("health_no_answer"), true)
                }
                // "Warn - ...": the firmware wants the confirmation: ask, then send `... confirm`
                DiagStatus.needsConfirm(reply) -> {
                    diagPhase = if (diagResult != null) DiagPhase.DONE else DiagPhase.IDLE
                    if (confirmed) setDiagNote(reply, true) else diagConfirmFull = compare
                }
                DiagStatus.started(reply) || DiagStatus.alreadyRunning(reply) -> {
                    diagUnsupported = false
                    diagPoll(kind, key, null)
                }
                DiagStatus.notNow(reply) -> { diagPhase = if (diagResult != null) DiagPhase.DONE else DiagPhase.IDLE; setDiagNote(host.diagText("diag_not_now"), true) }
                else -> { diagPhase = if (diagResult != null) DiagPhase.DONE else DiagPhase.IDLE; setDiagNote(reply, true) }
            }
        }
    }

    /** The full run's confirmation dialog: Start. */
    fun diagConfirmFullStart() {
        val compare = diagConfirmFull ?: return
        diagConfirmFull = null
        diagStart(DiagMode.FULL, compare, confirmed = true)
    }

    fun diagConfirmFullCancel() {
        diagConfirmFull = null
    }

    /** `diagnose` every 3 s from the local companion, every 20 s over the air (45 s in a full run), until it is done; gives up after 3 lost answers. */
    private suspend fun diagPoll(kind: DeviceKind, key: String, first: DiagStatus.Run?) {
        diagPhase = DiagPhase.RUNNING
        diagStatus = first
        first?.mode?.let { diagMode = it }
        val t0 = System.currentTimeMillis()
        var lost = 0
        while (true) {
            delay(DiagStatus.pollIntervalMs(kind == DeviceKind.COMPANION, diagMode))
            diagBudgetHit = false
            val st = diagAsk(kind, DiagStatus.COMMAND, gate = true)?.let { DiagStatus.parse(it) }
            if (st == null && diagBudgetHit) {
                // the airtime limit is used up: polling stops (the run goes on in the device)
                diagStatus = null
                diagPhase = if (diagResult != null) DiagPhase.DONE else DiagPhase.IDLE
                setDiagNote(host.diagText("diag_budget"), true)
                return
            }
            if (st == null || st is DiagStatus.Unsupported) {
                if (++lost >= 3) {
                    diagPhase = if (diagResult != null) DiagPhase.DONE else DiagPhase.IDLE
                    setDiagNote(host.diagText("diag_lost"), true)
                    return
                }
                continue
            }
            lost = 0
            when (st) {
                is DiagStatus.Run -> { diagStatus = st; st.mode?.let { diagMode = it } }
                is DiagStatus.Done -> { diagFetch(kind, key); return }
                is DiagStatus.Stopped, is DiagStatus.Idle -> {
                    diagStatus = null
                    diagPhase = if (diagResult != null) DiagPhase.DONE else DiagPhase.IDLE
                    setDiagNote(host.diagText("diag_stopped"))
                    return
                }
                is DiagStatus.Error -> {
                    diagStatus = null
                    diagPhase = if (diagResult != null) DiagPhase.DONE else DiagPhase.IDLE
                    setDiagNote(st.text, true)
                    return
                }
                else -> {}
            }
            // the mode the device says it runs (an already running full run may be what "Run quick" met)
            val limit = when (diagMode) { DiagMode.FULL -> 40 * 60_000L; DiagMode.TRACE -> 4 * 60_000L; DiagMode.QUICK -> 6 * 60_000L }
            if (System.currentTimeMillis() - t0 > limit) {
                diagPhase = if (diagResult != null) DiagPhase.DONE else DiagPhase.IDLE
                setDiagNote(host.diagText("diag_lost"), true)
                return
            }
        }
    }

    /** `diagnose result [page]`, page by page (each asked for twice at most), kept on the phone. */
    private suspend fun diagFetch(kind: DeviceKind, key: String) {
        diagPhase = DiagPhase.FETCHING
        diagStatus = null
        val pages = ArrayList<DiagPage>()
        var total = 1
        var p = 1
        while (p <= total && p <= DiagResult.MAX_PAGES) {
            var page: DiagPage? = null
            for (attempt in 1..2) {
                val line = diagAsk(kind, DiagStatus.resultPage(p))
                page = line?.let { DiagResult.parsePage(it) }
                if (page != null || (line != null && p == 1 && line.startsWith("Err"))) break
            }
            if (page == null) break
            total = page.pages
            pages += page
            p++
        }
        val res = DiagResult.fromPages(pages)
        if (res == null) {
            diagPhase = if (diagResult != null) DiagPhase.DONE else DiagPhase.IDLE
            setDiagNote(host.diagText("diag_no_result"), true)
            return
        }
        if (pages.size < total) setDiagNote(host.diagText("diag_partial"), true) else setDiagNote("")
        val now = System.currentTimeMillis()
        diagRuns = withContext(Dispatchers.IO) {
            // a disk error must not crash the app: the result is still shown
            runCatching { diagStore.add(key, res.toBody(), now) }
                .onFailure { host.diagStoreFailed(it) }
            diagStore.runs(key)
        }
        diagResult = res
        diagResultTime = now
        res.mode?.let { diagMode = it }
        diagPhase = DiagPhase.DONE
        diagLoadTrend(kind, res)
    }

    /** The week's rx per hour from the telemetry history, only when AGC is off and the device has been up for a day. */
    private suspend fun diagLoadTrend(kind: DeviceKind, res: DiagResult) {
        diagTrend = AgcTrend.NONE
        if (res.agcSecs != 0 || (res.uptimeS ?: 0) < DiagTrend.MIN_UPTIME_H * 3600L || host.historyMissing || host.healthKind != kind) return
        val key = HistorySeries.RING_WEEK to HistorySeries.F_RX
        val s = host.historyCache[key] ?: diagExclusive {
            try { host.diagLoadSeries(key.first, key.second) } catch (e: CancellationException) { throw e } catch (_: Exception) { null }
        } ?: return
        diagTrend = DiagTrend.agc(s.values, res.uptimeS, s.intervalMinutes)
    }

    /** Stop: the run ends and the device puts back what it tried. */
    fun diagStop() {
        val kind = host.healthKind
        diagJob?.cancel()
        diagJob = host.diagScope.launch {
            val reply = diagAsk(kind, DiagStatus.STOP)
            diagStatus = null
            diagPhase = if (diagResult != null) DiagPhase.DONE else DiagPhase.IDLE
            if (reply == null) setDiagNote(host.diagText("health_no_answer"), true) else setDiagNote(host.diagText("diag_stopped"))
        }
    }

    /** A recommendation's command, after the person confirmed it: the reply is shown, then "Check again" is the next step. */
    fun diagApply(command: String) {
        val kind = host.healthKind
        if (diagApplying || host.diagBusy) { setDiagNote(host.diagText("busy_try_again")); return }
        if (diagPhase != DiagPhase.DONE && diagPhase != DiagPhase.IDLE) return
        diagApplying = true
        diagJob?.cancel()
        diagJob = host.diagScope.launch {
            try {
                val reply = diagAsk(kind, command)
                when {
                    reply == null -> setDiagNote(host.diagText("health_no_answer"), true)
                    reply.contains("cannot go backwards", ignoreCase = true) -> setDiagNote(host.diagText("qa_clock_already_ahead"))
                    reply.startsWith("Err", ignoreCase = true) -> setDiagNote(reply, true)
                    else -> setDiagNote(host.diagText("diag_applied", command, reply.ifEmpty { "OK" }))
                }
            } finally {
                diagApplying = false
            }
        }
    }
}
