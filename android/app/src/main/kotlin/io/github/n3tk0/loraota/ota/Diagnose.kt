package io.github.n3tk0.loraota.ota

import io.github.n3tk0.loraota.R
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.util.Locale
import kotlin.math.roundToInt

/** The kinds of run the firmware has: `diagnose start quick|full|trace` (trace = the quick steps and the link test, no A/B). */
enum class DiagMode(val word: String, val code: Char) {
    QUICK("quick", 'q'), FULL("full", 'f'), TRACE("trace", 't');

    companion object {
        fun fromWord(w: String?) = entries.firstOrNull { it.word == w }
        fun fromCode(c: String?) = entries.firstOrNull { it.code.toString() == c }
    }
}

/**
 * The reply to `diagnose`: `run quick 3/6 noise 25s`, `done quick 2w 1h`, `idle`, `stopped`.
 * Anything else is [Unsupported] (an older firmware: "unknown command") or [Error] ("Err - ...").
 */
sealed class DiagStatus {
    object Idle : DiagStatus()
    object Stopped : DiagStatus()
    /** [step] of [steps] is going, [stepName] is the firmware's word for it, [secsLeft] of that step (null: not told). */
    data class Run(val mode: DiagMode?, val step: Int, val steps: Int, val stepName: String, val secsLeft: Int?, val percent: Int? = null) : DiagStatus()
    /** [warnings] it found (null: not told), finished [ageSecs] ago (null: not told) with the rounding of [ageUnitSecs]. */
    data class Done(val mode: DiagMode?, val warnings: Int?, val ageSecs: Long?, val ageUnitSecs: Long) : DiagStatus()
    object Unsupported : DiagStatus()
    data class Error(val text: String) : DiagStatus()

    companion object {
        const val COMMAND = "diagnose"
        const val STOP = "diagnose stop"
        const val RESULT = "diagnose result"
        /** [confirm]: the full run's `... full confirm` (the firmware refuses the plain one with a "Warn - ..." line). */
        fun start(mode: DiagMode, confirm: Boolean = false) =
            "diagnose start ${mode.word}" + if (confirm && mode == DiagMode.FULL) " confirm" else ""

        /** Seconds between status requests: a local companion is quick; over the air a full run is asked less often. */
        fun pollIntervalMs(local: Boolean, mode: DiagMode) =
            if (local) 3_000L else if (mode == DiagMode.FULL) 45_000L else 20_000L

        /** "Warn - ...": the firmware did not start the run and wants `confirm` after the person agreed. */
        fun needsConfirm(reply: String) = clean(reply).startsWith("Warn", ignoreCase = true)

        /** "Err - usage ...": the firmware does not know the word it was sent (one from before `confirm`). */
        fun isUsageError(reply: String) = clean(reply).startsWith("Err - usage", ignoreCase = true)
        fun resultPage(page: Int) = if (page <= 1) RESULT else "$RESULT $page"

        private fun clean(line: String) = line.trim().removePrefix("> ").trim()

        /** "45s", "12m", "1h", "3d" as seconds and the size of one unit; null when it is not a duration. */
        internal fun duration(w: String): Pair<Long, Long>? {
            if (w.length < 2) return null
            val n = w.dropLast(1).toLongOrNull() ?: return null
            val unit = when (w.last()) { 's' -> 1L; 'm' -> 60L; 'h' -> 3600L; 'd' -> 86400L; else -> return null }
            return n * unit to unit
        }

        fun parse(reply: String): DiagStatus {
            val l = clean(reply)
            val w = l.split(' ').filter { it.isNotEmpty() }
            if (w.isEmpty()) return Unsupported
            return when {
                w[0] == "idle" -> Idle
                w[0] == "stopped" -> Stopped
                w[0] == "run" -> {
                    val frac = w.getOrNull(2)?.split('/')
                    val secs = w.getOrNull(4)?.let { duration(it)?.first?.toInt() }
                    // newer firmware ends the line with how far the whole run is: "run quick 4/6 noise 25s 42%"
                    val pct = w.getOrNull(5)?.takeIf { it.endsWith('%') }?.dropLast(1)?.toIntOrNull()?.coerceIn(0, 100)
                    Run(DiagMode.fromWord(w.getOrNull(1)), frac?.getOrNull(0)?.toIntOrNull() ?: 0, frac?.getOrNull(1)?.toIntOrNull() ?: 0,
                        w.getOrNull(3) ?: "", secs, pct)
                }
                w[0] == "done" -> {
                    val warn = w.firstOrNull { it.length > 1 && it.last() == 'w' && it.dropLast(1).toIntOrNull() != null }?.dropLast(1)?.toInt()
                    val age = w.drop(2).firstNotNullOfOrNull { duration(it)?.takeIf { _ -> it.last() != 'w' } }
                    Done(DiagMode.fromWord(w.getOrNull(1)), warn, age?.first, age?.second ?: 1L)
                }
                w[0].equals("Err", true) || w[0].equals("Err:", true) || w[0].equals("ERR", true) -> Error(l)
                else -> Unsupported
            }
        }

        /** The reply to `diagnose start ...`: true started (`OK - quick ~80 s`), else the reason in [startError]. */
        fun started(reply: String) = clean(reply).startsWith("OK")
        fun alreadyRunning(reply: String) = clean(reply).contains("running", ignoreCase = true) && clean(reply).startsWith("Err")
        fun notNow(reply: String) = clean(reply).contains("not now", ignoreCase = true)

        /** Is a stored result older than the run the device says it finished? Then it is read again. */
        fun isStale(storedAtMs: Long?, d: Done, nowMs: Long): Boolean {
            if (storedAtMs == null) return true
            val age = d.ageSecs ?: return false
            val finished = nowMs - age * 1000
            return storedAtMs < finished - d.ageUnitSecs * 1000
        }
    }
}

/** One traced neighbour: the SNR it heard us with ([there]) and we heard it with ([back]), both in 1/4 dB; null: no answer. */
data class DiagTraceRow(val hash: String, val there: Int?, val back: Int?)

/** One arm of an A/B test: the setting tried, packets received, CRC errors, average noise floor (dBm). */
data class DiagArm(val setting: Int?, val rx: Int?, val ce: Int?, val nfa: Int?)

/** One page of `diagnose result`: `d2/3|k=v k=v`. */
class DiagPage(val page: Int, val pages: Int, val body: String)

/**
 * A finished run, as `diagnose result` sends it (key=value, v=1). Every key may be missing and unknown keys are kept
 * in [values]: a newer firmware must not break an older app.
 */
class DiagResult(val values: Map<String, String>) {
    private fun int(k: String) = values[k]?.toIntOrNull()
    private fun long(k: String) = values[k]?.toLongOrNull()

    val version: Int? get() = int("v")
    val mode: DiagMode? get() = DiagMode.fromCode(values["m"])
    /** The device's own clock at the end (unix); 0 or null when it had none. */
    val time: Long? get() = long("t")?.takeIf { it > 0 }
    val uptimeS: Long? get() = long("up")
    val resetReason: String? get() = values["rr"]
    val clockValid: Boolean? get() = int("clk")?.let { it != 0 }
    val fsFreeKb: Int? get() = int("fs")

    val battIdleMv: Int? get() = int("bm")?.takeIf { it > 0 }
    val battTxMv: Int? get() = int("btx")?.takeIf { it > 0 }
    /** The voltage sag in TX: as the firmware says, else idle minus lowest. */
    val sagMv: Int? get() = int("sag") ?: if (battIdleMv != null && battTxMv != null) battIdleMv!! - battTxMv!! else null

    /** The radio chip's error bits (hex in the line), 0 for none. */
    val deviceErrors: Int? get() = values["de"]?.toIntOrNull(16)
    val txRepairs: Int? get() = int("txr")
    /** The BUSY line between the radio and the processor: false = it does not work, null = not checked. */
    val busyWorks: Boolean? get() = int("busy")?.let { it != 0 }
    val txPowerDbm: Int? get() = int("txp")
    val rxGain: Boolean? get() = int("rxg")?.let { it != 0 }
    val agcSecs: Int? get() = int("agc")
    val intThresh: Int? get() = int("it")

    val noiseMin: Int? get() = int("nfn")
    val noiseAvg: Int? get() = int("nfa")
    val noiseMax: Int? get() = int("nfx")
    val rx: Int? get() = int("rx")
    val ce: Int? get() = int("ce")
    val dup: Int? get() = int("dup")
    val windowS: Int? get() = int("win")
    val rxTotal: Long? get() = long("rxT")
    val ceTotal: Long? get() = long("ceT")

    val neighbours: Int? get() = int("nb")
    val bestSnrX4: Int? get() = int("sb")
    val medianSnrX4: Int? get() = int("sm")

    /** `tr=skip` (no airtime for it): the traces were not done. */
    val tracesSkipped: Boolean get() = values["tr"] == "skip"
    /** `tr=none`: no neighbour heard directly to trace. */
    val tracesNone: Boolean get() = values["tr"] == "none"
    val traces: List<DiagTraceRow>
        get() {
            val t = values["tr"] ?: return emptyList()
            if (t == "skip" || t == "none") return emptyList()
            return t.split(',').mapNotNull { e ->
                val p = e.split(':')
                if (p.isEmpty() || p[0].isEmpty()) return@mapNotNull null
                DiagTraceRow(p[0], p.getOrNull(1)?.toIntOrNull(), p.getOrNull(2)?.toIntOrNull())
            }
        }

    /** The best (strongest) answered trace, how the neighbour heard us, 1/4 dB. */
    val bestTraceX4: Int? get() = traces.mapNotNull { it.there }.maxOrNull()

    private fun arm(k: String): DiagArm? {
        val v = values[k] ?: return null
        val p = v.split(':')
        return DiagArm(p.getOrNull(0)?.toIntOrNull(), p.getOrNull(1)?.toIntOrNull(), p.getOrNull(2)?.toIntOrNull(), p.getOrNull(3)?.toIntOrNull())
    }
    val agcA: DiagArm? get() = arm("abA")
    val agcB: DiagArm? get() = arm("abB")
    val gainA: DiagArm? get() = arm("gA")
    val gainB: DiagArm? get() = arm("gB")

    /** `x=i2c:ok,qspi:ok,mail:3` as a map. */
    val extra: Map<String, String>
        get() = values["x"]?.split(',')?.filter { it.isNotEmpty() }?.associate { it.substringBefore(':') to it.substringAfter(':', "") }.orEmpty()

    /** The firmware's own short verdict flags (`w=noise,power`); empty for `-` or none. */
    val flags: Set<String>
        get() = values["w"]?.split(',')?.filter { it.isNotEmpty() && it != "-" }?.toSet().orEmpty()

    /** CRC errors in percent of all frames heard in the window; null when too few were heard to say. */
    val crcPercent: Double?
        get() {
            val r = rx ?: return null
            val c = ce ?: return null
            return if (r + c > 0) c * 100.0 / (r + c) else null
        }

    /** The line as it is kept: the keys of all pages in one. */
    fun toBody(): String = values.entries.joinToString(" ") { "${it.key}=${it.value}" }

    companion object {
        private val PAGE = Regex("^d(\\d+)/(\\d+)\\|(.*)$", RegexOption.DOT_MATCHES_ALL)
        /** More pages than this are not asked for: a node that says 500 pages is broken. */
        const val MAX_PAGES = 12

        /** `d1/3|v=1 m=q ...`; null for `Err - no result`, an old firmware's reply or garbage. */
        fun parsePage(line: String): DiagPage? {
            val m = PAGE.find(line.trim().removePrefix("> ").trim()) ?: return null
            val page = m.groupValues[1].toIntOrNull() ?: return null
            val pages = m.groupValues[2].toIntOrNull() ?: return null
            if (page < 1 || pages < 1 || page > pages) return null
            return DiagPage(page, pages, m.groupValues[3])
        }

        /** The words `k=v` of a body; a word without `=` is skipped, a later key wins. */
        fun parse(body: String): DiagResult {
            val m = LinkedHashMap<String, String>()
            for (w in body.split(' ', '\n')) {
                val i = w.indexOf('=')
                if (i > 0) m[w.substring(0, i)] = w.substring(i + 1)
            }
            return DiagResult(m)
        }

        /** The pages (any order, a page may be missing or twice) as one result; null when there is nothing in them. */
        fun fromPages(pages: List<DiagPage>): DiagResult? {
            val body = pages.sortedBy { it.page }.distinctBy { it.page }.joinToString(" ") { it.body }
            return parse(body).takeIf { it.values.isNotEmpty() }
        }
    }
}

enum class DiagGroup { POWER, RADIO, ANTENNA, INTERFERENCE, HARDWARE }

/** OK: fine (or "not enough data"); WARN: worth a look; BAD: the device cannot do its job well like this. */
enum class DiagSeverity { BAD, WARN, OK }

class DiagRecommendation(val command: String, val label: Int)

class DiagFinding(
    val code: String,
    val group: DiagGroup,
    val severity: DiagSeverity,
    val title: Int,
    val text: Int,
    val args: List<Any> = emptyList(),
    val recommendation: DiagRecommendation? = null,
)

/** Whether the rx per hour of the telemetry history falls over the uptime (and was back up after the restart before). */
enum class AgcTrend { NONE, FALLING, FALLING_RECOVERED }

/** What the app knows besides the result: the phone's companion's trace to the repeater, and the history's trend. */
class DiagContext(
    /** What the repeater hears of the phone's companion, dB (null: no such test). */
    val appOutDb: Double? = null,
    /** What the phone's companion hears of the repeater, dB. */
    val appInDb: Double? = null,
    val agcTrend: AgcTrend = AgcTrend.NONE,
)

object DiagRules {
    const val NOISE_HIGH_DBM = -95
    const val NOISE_VERY_HIGH_DBM = -85
    const val SAG_MV = 300
    const val CRC_PERCENT = 20.0
    const val CRC_MIN_FRAMES = 20
    const val MIN_ARM_PACKETS = 10
    const val ASYMMETRY_X4 = 40             // 10 dB
    const val WEAK_SNR_X4 = -20             // -5 dB
    const val FEW_NEIGHBOURS = 1

    const val CMD_AGC = "set agc.reset.interval 8"
    const val CMD_RXGAIN = "set radio.rxgain on"
    const val CMD_CLOCK = "clock sync"
    /** Not a setting: the button that runs it starts a trace run (no confirmation, no `Apply`). */
    val CMD_TRACE = DiagStatus.start(DiagMode.TRACE)
    /** Is this recommendation the start of a run, not a command that changes a setting? */
    fun isRun(rec: DiagRecommendation) = rec.command == CMD_TRACE

    private fun db(x4: Int) = String.format(Locale.ROOT, "%.1f", x4 / 4.0)

    fun analyze(r: DiagResult, ctx: DiagContext = DiagContext()): List<DiagFinding> {
        val out = ArrayList<DiagFinding>()
        power(r, out)
        radio(r, ctx, out)
        antenna(r, ctx, out)
        interference(r, out)
        hardware(r, out)
        return out.sortedWith(compareBy({ it.group.ordinal }, { it.severity.ordinal }))
    }

    /** Problems and recommendations only, the summary line of the collapsed card. */
    fun problems(f: List<DiagFinding>) = f.count { it.severity != DiagSeverity.OK }
    fun recommendations(f: List<DiagFinding>) = f.mapNotNull { it.recommendation }.distinctBy { it.command }

    private fun power(r: DiagResult, out: MutableList<DiagFinding>) {
        var bad = false
        val sag = r.sagMv
        if (sag != null && sag > SAG_MV) {
            bad = true
            out += DiagFinding("sag", DiagGroup.POWER, DiagSeverity.BAD, R.string.diag_f_sag_t, R.string.diag_f_sag_x,
                listOf(sag, r.battIdleMv ?: 0, r.battTxMv ?: 0))
        }
        if (r.resetReason?.contains("brown", ignoreCase = true) == true) {
            bad = true
            out += DiagFinding("brownout", DiagGroup.POWER, DiagSeverity.BAD, R.string.diag_f_brownout_t, R.string.diag_f_brownout_x)
        }
        val txr = r.txRepairs
        if (txr != null && txr > 0) {
            bad = true
            out += DiagFinding("txr", DiagGroup.POWER, DiagSeverity.WARN, R.string.diag_f_txr_t, R.string.diag_f_txr_x, listOf(txr))
        }
        if ("batt" in r.flags) {
            out += DiagFinding("batt", DiagGroup.POWER, DiagSeverity.WARN, R.string.diag_f_batt_t, R.string.diag_f_batt_x)
        } else if (!bad && sag != null) {
            out += DiagFinding("power_ok", DiagGroup.POWER, DiagSeverity.OK, R.string.diag_f_power_ok_t, R.string.diag_f_power_ok_x, listOf(maxOf(sag, 0)))
        }
    }

    /** The same test of one setting: the arm that has the setting on and the one with it off, at least one of them with enough packets (a deaf arm may hear next to nothing). */
    private class Ab(val on: DiagArm, val off: DiagArm, val enoughData: Boolean) {
        /** As the firmware's flag: 20 % and at least 10 packets more with the setting on. */
        val gives: Boolean get() = on.rx!! >= off.rx!! + MIN_ARM_PACKETS && on.rx!! * 5L >= off.rx!! * 6L
    }

    /** [isOn] says whether an arm's setting is the "on" one. Null when the run had no such test. */
    private fun ab(a: DiagArm?, b: DiagArm?, isOn: (Int) -> Boolean): Ab? {
        if (a == null || b == null || a.setting == null || b.setting == null) return null
        val on = listOf(a, b).firstOrNull { isOn(it.setting!!) } ?: return null
        val off = listOf(a, b).firstOrNull { !isOn(it.setting!!) } ?: return null
        val enough = maxOf(a.rx ?: 0, b.rx ?: 0) >= MIN_ARM_PACKETS
        return Ab(on, off, enough && on.rx != null && off.rx != null)
    }

    private fun radio(r: DiagResult, ctx: DiagContext, out: MutableList<DiagFinding>) {
        // AGC: the A/B test says it best, the history's trend is the second best, the firmware's own flag the last
        val agcOff = r.agcSecs == 0
        val test = ab(r.agcA, r.agcB) { it > 0 }
        val agcRec = DiagRecommendation(CMD_AGC, R.string.diag_rec_agc)
        when {
            test != null && !test.enoughData ->
                out += DiagFinding("agc_nodata", DiagGroup.RADIO, DiagSeverity.OK, R.string.diag_f_agc_nodata_t, R.string.diag_f_nodata_x)
            test != null && test.gives && agcOff ->
                out += DiagFinding("agc", DiagGroup.RADIO, DiagSeverity.WARN, R.string.diag_f_agc_t, R.string.diag_f_agc_x,
                    listOf(test.off.rx ?: 0, test.on.rx ?: 0, test.on.setting ?: 8), agcRec)
            test != null && test.gives ->
                out += DiagFinding("agc_on", DiagGroup.RADIO, DiagSeverity.OK, R.string.diag_f_agc_on_t, R.string.diag_f_agc_on_x)
            test != null ->
                out += DiagFinding("agc_ok", DiagGroup.RADIO, DiagSeverity.OK, R.string.diag_f_agc_ok_t, R.string.diag_f_agc_ok_x)
            "agc" in r.flags && agcOff ->
                out += DiagFinding("agc", DiagGroup.RADIO, DiagSeverity.WARN, R.string.diag_f_agc_flag_t, R.string.diag_f_agc_flag_x, emptyList(), agcRec)
            agcOff && ctx.agcTrend == AgcTrend.FALLING_RECOVERED ->
                out += DiagFinding("agc_trend", DiagGroup.RADIO, DiagSeverity.WARN, R.string.diag_f_agc_trend_t, R.string.diag_f_agc_trend_x, emptyList(), agcRec)
            agcOff && ctx.agcTrend == AgcTrend.FALLING ->
                out += DiagFinding("agc_trend_weak", DiagGroup.RADIO, DiagSeverity.WARN, R.string.diag_f_agc_trend_weak_t, R.string.diag_f_agc_trend_weak_x, emptyList(), agcRec)
        }
        // receiver gain: boosted vs normal (only a board that has it runs the test)
        val gTest = ab(r.gainA, r.gainB) { it != 0 }
        val gainRec = DiagRecommendation(CMD_RXGAIN, R.string.diag_rec_rxgain)
        val gainOff = r.rxGain == false || (r.rxGain == null && gTest?.let { r.gainA?.setting == 0 } == true)
        when {
            gTest != null && !gTest.enoughData ->
                out += DiagFinding("rxgain_nodata", DiagGroup.RADIO, DiagSeverity.OK, R.string.diag_f_rxgain_nodata_t, R.string.diag_f_nodata_x)
            gTest != null && gTest.gives && gainOff ->
                out += DiagFinding("rxgain", DiagGroup.RADIO, DiagSeverity.WARN, R.string.diag_f_rxgain_t, R.string.diag_f_rxgain_x,
                    listOf(gTest.off.rx ?: 0, gTest.on.rx ?: 0), gainRec)
            gTest != null && gTest.gives ->
                out += DiagFinding("rxgain_on", DiagGroup.RADIO, DiagSeverity.OK, R.string.diag_f_rxgain_on_t, R.string.diag_f_rxgain_on_x)
            gTest != null ->
                out += DiagFinding("rxgain_ok", DiagGroup.RADIO, DiagSeverity.OK, R.string.diag_f_rxgain_ok_t, R.string.diag_f_rxgain_ok_x)
            "rxgain" in r.flags && gainOff ->
                out += DiagFinding("rxgain", DiagGroup.RADIO, DiagSeverity.WARN, R.string.diag_f_rxgain_flag_t, R.string.diag_f_rxgain_flag_x, emptyList(), gainRec)
        }
    }

    /** Traced pairs (there, back) in 1/4 dB: the firmware's neighbours, and the phone's companion when it was tried. */
    private fun pairs(r: DiagResult, ctx: DiagContext): List<Pair<Int, Int>> {
        val p = r.traces.mapNotNull { t -> if (t.there != null && t.back != null) t.there to t.back else null }.toMutableList()
        // the phone: what it hears of the repeater is the repeater's "there"; what the repeater hears of it is "back"
        if (ctx.appInDb != null && ctx.appOutDb != null) p += (ctx.appInDb * 4).roundToInt() to (ctx.appOutDb * 4).roundToInt()
        return p
    }

    private fun antenna(r: DiagResult, ctx: DiagContext, out: MutableList<DiagFinding>) {
        val pairs = pairs(r, ctx)
        var problem = false
        if (pairs.isNotEmpty()) {
            val worse = pairs.count { (there, back) -> there - back <= -ASYMMETRY_X4 }
            if (worse * 2 > pairs.size) {
                problem = true
                out += DiagFinding("txlink", DiagGroup.ANTENNA, DiagSeverity.WARN, R.string.diag_f_txlink_t, R.string.diag_f_txlink_x, listOf(worse, pairs.size))
            }
        }
        val nb = r.neighbours
        val median = r.medianSnrX4
        val allWeak = pairs.all { (there, back) -> there < WEAK_SNR_X4 && back < WEAK_SNR_X4 }
        if (nb != null && nb <= FEW_NEIGHBOURS) {
            problem = true
            out += DiagFinding("weak_nb", DiagGroup.ANTENNA, DiagSeverity.WARN, R.string.diag_f_weak_nb_t, R.string.diag_f_weak_nb_x, listOf(nb))
        } else if (median != null && median < WEAK_SNR_X4 && pairs.isEmpty()) {
            // the median alone (a quick run, no trace answered): a hint, not proof: only WARN, and a trace run to find out
            problem = true
            out += DiagFinding("weak_snr_maybe", DiagGroup.ANTENNA, DiagSeverity.WARN, R.string.diag_f_weak_snr_maybe_t, R.string.diag_f_weak_snr_maybe_x,
                listOf(db(median)), if ("tr" in r.values) null else DiagRecommendation(CMD_TRACE, R.string.diag_rec_trace))
        } else if (median != null && median < WEAK_SNR_X4 && allWeak) {
            problem = true
            out += DiagFinding("weak_snr", DiagGroup.ANTENNA, DiagSeverity.WARN, R.string.diag_f_weak_snr_t, R.string.diag_f_weak_snr_x, listOf(db(median)))
        }
        if (!problem && nb != null) {
            out += DiagFinding("antenna_ok", DiagGroup.ANTENNA, DiagSeverity.OK, R.string.diag_f_antenna_ok_t, R.string.diag_f_antenna_ok_x,
                listOf(nb, r.bestSnrX4?.let { db(it) } ?: "-"))
        }
    }

    private fun interference(r: DiagResult, out: MutableList<DiagFinding>) {
        val nf = r.noiseAvg
        val high = nf != null && nf > NOISE_HIGH_DBM
        if (nf != null && high) {
            out += DiagFinding(
                "noise", DiagGroup.INTERFERENCE, if (nf > NOISE_VERY_HIGH_DBM) DiagSeverity.BAD else DiagSeverity.WARN,
                R.string.diag_f_noise_t, R.string.diag_f_noise_x, listOf(nf),
            )
        }
        val crc = r.crcPercent
        val frames = (r.rx ?: 0) + (r.ce ?: 0)
        var crcBad = false
        // many broken frames with a quiet band: a collision, not noise
        if (crc != null && crc > CRC_PERCENT && frames >= CRC_MIN_FRAMES && !high) {
            crcBad = true
            out += DiagFinding("crc", DiagGroup.INTERFERENCE, DiagSeverity.WARN, R.string.diag_f_crc_t, R.string.diag_f_crc_x, listOf(crc.roundToInt()))
        }
        if (nf != null && !high && !crcBad) {
            out += DiagFinding("noise_ok", DiagGroup.INTERFERENCE, DiagSeverity.OK, R.string.diag_f_noise_ok_t, R.string.diag_f_noise_ok_x, listOf(nf))
        }
    }

    private fun hardware(r: DiagResult, out: MutableList<DiagFinding>) {
        if (r.busyWorks == false) out += DiagFinding("busy", DiagGroup.HARDWARE, DiagSeverity.BAD, R.string.diag_f_busy_t, R.string.diag_f_busy_x)
        val de = r.deviceErrors
        if (de != null && de != 0) {
            out += DiagFinding("chip", DiagGroup.HARDWARE, DiagSeverity.BAD, R.string.diag_f_chip_t, R.string.diag_f_chip_x, listOf(Integer.toHexString(de)))
        }
        if (r.clockValid == false || "clock" in r.flags) {
            out += DiagFinding("clock", DiagGroup.HARDWARE, DiagSeverity.WARN, R.string.diag_f_clock_t, R.string.diag_f_clock_x, emptyList(),
                DiagRecommendation(CMD_CLOCK, R.string.diag_rec_clock))
        }
        val x = r.extra
        val i2c = x["i2c"]
        if ((i2c != null && i2c != "ok" && i2c != "none") || "i2c" in r.flags) {
            out += DiagFinding("i2c", DiagGroup.HARDWARE, DiagSeverity.WARN, R.string.diag_f_i2c_t, R.string.diag_f_i2c_x)
        }
        val qspi = x["qspi"]
        if ((qspi != null && qspi != "ok" && qspi != "none") || "qspi" in r.flags) {
            out += DiagFinding("qspi", DiagGroup.HARDWARE, DiagSeverity.WARN, R.string.diag_f_qspi_t, R.string.diag_f_qspi_x)
        }
    }
}

/** The history's rx per hour against the uptime: AGC drifts deaf over hours and a restart brings the packets back. */
object DiagTrend {
    const val MIN_UPTIME_H = 24
    const val MIN_SAMPLES = 12
    private const val FALL = 0.6
    private const val RECOVER = 1.5

    private fun avg(v: List<Int>) = if (v.isEmpty()) 0.0 else v.sum().toDouble() / v.size

    /**
     * [rx] one value per sample, oldest first ([intervalMinutes] apart, the last one now); [uptimeS] the uptime now.
     * The samples since the last start: the last third at most 60 % of the first third (and the last few hours too) is
     * "falling"; if the hours before that start had the same low ending and the new first third is 1.5 times
     * their end, it "recovered after the restart".
     */
    fun agc(rx: List<Int?>, uptimeS: Long?, intervalMinutes: Int = 60): AgcTrend {
        if (uptimeS == null || intervalMinutes <= 0) return AgcTrend.NONE
        val perHour = 60.0 / intervalMinutes
        if (uptimeS / 3600 < MIN_UPTIME_H) return AgcTrend.NONE
        val n = minOf(rx.size, (uptimeS / 3600.0 * perHour).toInt())
        val window = rx.takeLast(n).filterNotNull()
        if (window.size < MIN_SAMPLES) return AgcTrend.NONE
        val third = window.size / 3
        val first = avg(window.take(third))
        val last = avg(window.takeLast(third))
        val tail = avg(window.takeLast(maxOf(1, perHour.toInt() * 3)))
        if (first < 5 || last > FALL * first || tail > FALL * first) return AgcTrend.NONE
        val before = rx.take(rx.size - n).filterNotNull().takeLast(maxOf(3, perHour.toInt() * 3))
        if (before.size >= 3) {
            val end = avg(before)
            if (end <= FALL * first && first >= RECOVER * end) return AgcTrend.FALLING_RECOVERED
        }
        return AgcTrend.FALLING
    }
}

/** One line of the before/after table. [better]: true the number got better, false worse, null no verdict. */
class DiagCompareRow(val label: Int, val before: String, val after: String, val better: Boolean?)

object DiagCompare {
    private fun cmp(label: Int, b: Number?, a: Number?, higherIsBetter: Boolean?, fmt: (Number) -> String = { it.toString() }): DiagCompareRow? {
        if (b == null && a == null) return null
        val better = if (b == null || a == null || higherIsBetter == null || a.toDouble() == b.toDouble()) null
        else (a.toDouble() > b.toDouble()) == higherIsBetter
        return DiagCompareRow(label, b?.let(fmt) ?: "-", a?.let(fmt) ?: "-", better)
    }

    /** The key numbers of two runs side by side; rows where neither has the number are left out. */
    fun rows(before: DiagResult, after: DiagResult): List<DiagCompareRow> = listOfNotNull(
        cmp(R.string.diag_c_noise, before.noiseAvg, after.noiseAvg, false),
        cmp(R.string.diag_c_crc, before.crcPercent?.roundToInt(), after.crcPercent?.roundToInt(), false),
        cmp(R.string.diag_c_rx, before.rx, after.rx, null),
        cmp(R.string.diag_c_sag, before.sagMv, after.sagMv, false),
        cmp(R.string.diag_c_nb, before.neighbours, after.neighbours, true),
        cmp(R.string.diag_c_snr, before.medianSnrX4?.let { it / 4.0 }, after.medianSnrX4?.let { it / 4.0 }, true) {
            String.format(Locale.ROOT, "%.1f", it.toDouble())
        },
        cmp(R.string.diag_c_trace, before.bestTraceX4?.let { it / 4.0 }, after.bestTraceX4?.let { it / 4.0 }, true) {
            String.format(Locale.ROOT, "%.1f", it.toDouble())
        },
        cmp(R.string.diag_c_agc, before.agcSecs, after.agcSecs, null),
        cmp(R.string.diag_c_rxgain, before.rxGain?.let { if (it) 1 else 0 }, after.rxGain?.let { if (it) 1 else 0 }, null) { if (it.toInt() != 0) "on" else "off" },
    )
}

/** Diagnose runs kept on the phone, per device, newest last (the last [MAX]): the before/after of a change. */
class DiagStore(dir: File) {
    private val file = File(dir, "diag.json")

    class Run(val time: Long, val body: String) {
        val result: DiagResult get() = DiagResult.parse(body)
    }

    private fun readAll(): JSONObject = runCatching { JSONObject(file.readText()) }.getOrDefault(JSONObject())

    @Synchronized
    fun runs(device: String): List<Run> {
        val a = readAll().optJSONArray(device) ?: return emptyList()
        return (0 until a.length()).mapNotNull { runCatching { val o = a.getJSONObject(it); Run(o.getLong("t"), o.getString("b")) }.getOrNull() }
    }

    @Synchronized
    fun add(device: String, body: String, time: Long = System.currentTimeMillis()) {
        val all = readAll()
        val a = all.optJSONArray(device) ?: JSONArray()
        a.put(JSONObject().put("t", time).put("b", body))
        val keep = JSONArray()
        for (i in maxOf(0, a.length() - MAX) until a.length()) keep.put(a.get(i))
        all.put(device, keep)
        val dir = file.absoluteFile.parentFile ?: File(".")
        dir.mkdirs()
        val tmp = File(dir, "${file.name}.tmp")
        val text = all.toString()
        try {
            tmp.writeText(text)
            if (!tmp.renameTo(file)) {
                tmp.delete()
                file.writeText(text)
            }
        } catch (e: Exception) {
            tmp.delete()
            throw e
        }
    }

    companion object {
        const val MAX = 10
    }
}
