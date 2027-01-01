package io.github.n3tk0.loraota.ota

import io.github.n3tk0.loraota.tools.CliCommands
import io.github.n3tk0.loraota.tools.CliHelper
import java.nio.file.Files
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

class DiagnoseTest {
    private fun r(body: String) = DiagResult.parse(body)
    private fun codes(body: String, ctx: DiagContext = DiagContext()) = DiagRules.analyze(r(body), ctx).map { it.code }
    private fun find(body: String, code: String, ctx: DiagContext = DiagContext()) =
        DiagRules.analyze(r(body), ctx).firstOrNull { it.code == code }

    private val QUIET = "v=1 m=q up=90000 clk=1 bm=4000 btx=3900 sag=100 de=0 txr=0 nfa=-110 rx=200 ce=5 nb=4 sb=40 sm=20"

    // ---- parser ----

    @Test
    fun parsesPagesAndAssemblesThem() {
        val p1 = DiagResult.parsePage("> d1/2|v=1 m=f t=1765000000 up=3600 rr=power clk=1 fs=120")!!
        val p2 = DiagResult.parsePage("d2/2|bm=3950 btx=3700 sag=250 de=0a txr=2 txp=22 rxg=0 agc=0 it=-90")!!
        assertEquals(1, p1.page); assertEquals(2, p1.pages)
        // pages in any order, one twice
        val res = DiagResult.fromPages(listOf(p2, p1, p2))!!
        assertEquals(DiagMode.FULL, res.mode)
        assertEquals(1765000000L, res.time)
        assertEquals(3600L, res.uptimeS)
        assertEquals("power", res.resetReason)
        assertEquals(true, res.clockValid)
        assertEquals(120, res.fsFreeKb)
        assertEquals(250, res.sagMv)
        assertEquals(0x0a, res.deviceErrors)
        assertEquals(2, res.txRepairs)
        assertEquals(false, res.rxGain)
        assertEquals(0, res.agcSecs)
        assertEquals(-90, res.intThresh)
    }

    @Test
    fun badPagesAreNull() {
        assertNull(DiagResult.parsePage("Err - no result"))
        assertNull(DiagResult.parsePage("Unknown command"))
        assertNull(DiagResult.parsePage("d3/2|v=1"))
        assertNull(DiagResult.parsePage("d0/2|v=1"))
        assertNull(DiagResult.fromPages(emptyList()))
    }

    @Test
    fun missingAndUnknownKeysAreTolerated() {
        val res = r("v=2 zz=7 nfa=-101 junk rx=")
        assertEquals(2, res.version)
        assertEquals(-101, res.noiseAvg)
        assertNull(res.rx)
        assertNull(res.sagMv)
        assertNull(res.deviceErrors)
        assertNull(res.clockValid)
        assertNull(res.agcA)
        assertTrue(res.traces.isEmpty())
        assertTrue(res.extra.isEmpty())
        assertTrue(res.flags.isEmpty())
        assertEquals("7", res.values["zz"])
        // a partial result gives nothing wrong, only nothing
        assertTrue(DiagRules.analyze(DiagResult(emptyMap())).isEmpty())
    }

    @Test
    fun parsesTracesArmsExtraAndFlags() {
        val res = r("tr=1a:-24:-8,2b:-:-,3c:12:16 abA=0:50:3:-108 abB=8:70:2:-109 gA=0:40:1:-100 gB=1:41:1:-101 x=i2c:ok,qspi:bad,mail:3,ota:on w=noise,power")
        assertEquals(listOf(DiagTraceRow("1a", -24, -8), DiagTraceRow("2b", null, null), DiagTraceRow("3c", 12, 16)), res.traces)
        assertEquals(DiagArm(0, 50, 3, -108), res.agcA)
        assertEquals(DiagArm(8, 70, 2, -109), res.agcB)
        assertEquals(DiagArm(1, 41, 1, -101), res.gainB)
        assertEquals("bad", res.extra["qspi"])
        assertEquals("3", res.extra["mail"])
        assertEquals(setOf("noise", "power"), res.flags)
        assertTrue(r("tr=skip w=-").tracesSkipped)
        assertTrue(r("tr=none").tracesNone)
        assertTrue(r("w=-").flags.isEmpty())
        assertEquals(DiagArm(0, null, null, null), r("abA=0:-:-:-").agcA)
    }

    @Test
    fun sagFallsBackToIdleMinusTx() {
        assertEquals(120, r("bm=4000 btx=3880").sagMv)
        assertNull(r("bm=0 btx=0").sagMv)
        assertEquals(10, r("bm=4000 btx=3000 sag=10").sagMv)
        assertEquals(20.0, r("rx=80 ce=20").crcPercent!!, 0.001)
        assertNull(r("rx=0 ce=0").crcPercent)
    }

    @Test
    fun bodyRoundTrips() {
        val res = r("v=1 m=q nfa=-100 tr=1a:2:3")
        assertEquals(res.values, r(res.toBody()).values)
    }

    @Test
    fun statusLines() {
        assertEquals(DiagStatus.Idle, DiagStatus.parse("idle"))
        assertEquals(DiagStatus.Stopped, DiagStatus.parse("> stopped"))
        val run = DiagStatus.parse("run quick 3/6 noise 25s") as DiagStatus.Run
        assertEquals(DiagMode.QUICK, run.mode); assertEquals(3, run.step); assertEquals(6, run.steps)
        assertEquals("noise", run.stepName); assertEquals(25, run.secsLeft)
        val short = DiagStatus.parse("run full 2/8") as DiagStatus.Run
        assertNull(short.secsLeft); assertEquals("", short.stepName)
        assertNull(run.percent); assertNull(short.percent)
        val pct = DiagStatus.parse("run full 8/8 agcB 120s 42%") as DiagStatus.Run
        assertEquals(42, pct.percent); assertEquals(120, pct.secsLeft); assertEquals("agcB", pct.stepName)
        assertTrue(DiagStatus.alreadyRunning("Err - running (progress 42%)"))
        val done = DiagStatus.parse("done quick 2w 1h") as DiagStatus.Done
        assertEquals(2, done.warnings); assertEquals(3600L, done.ageSecs); assertEquals(3600L, done.ageUnitSecs)
        assertEquals(0, (DiagStatus.parse("done full 0w 45s") as DiagStatus.Done).warnings)
        assertEquals(DiagStatus.Unsupported, DiagStatus.parse("Unknown command"))
        assertEquals(DiagStatus.Unsupported, DiagStatus.parse(""))
        assertTrue(DiagStatus.parse("Err - running") is DiagStatus.Error)
        assertTrue(DiagStatus.started("OK - quick ~80 s"))
        assertTrue(DiagStatus.alreadyRunning("Err - running"))
        assertTrue(DiagStatus.notNow("Err - not now"))
        assertEquals("diagnose result 2", DiagStatus.resultPage(2))
        assertEquals("diagnose result", DiagStatus.resultPage(1))
        assertEquals("diagnose start full", DiagStatus.start(DiagMode.FULL))
    }

    @Test
    fun fullRunNeedsConfirmWord() {
        assertEquals("diagnose start full confirm", DiagStatus.start(DiagMode.FULL, confirm = true))
        assertEquals("diagnose start quick", DiagStatus.start(DiagMode.QUICK, confirm = true))
        assertEquals("diagnose start trace", DiagStatus.start(DiagMode.TRACE, confirm = true))
        assertTrue(DiagStatus.needsConfirm("> Warn - receive is degraded ~6 min, send: diagnose start full confirm"))
        assertTrue(!DiagStatus.needsConfirm("OK - full ~15 min"))
        assertTrue(!DiagStatus.needsConfirm("Err - not now"))
        assertTrue(DiagStatus.isUsageError("Err - usage: diagnose start quick|full|trace"))
        assertTrue(!DiagStatus.isUsageError("Err - running"))
    }

    @Test
    fun pollIntervals() {
        assertEquals(45_000L, DiagStatus.pollIntervalMs(local = false, mode = DiagMode.FULL))
        assertEquals(20_000L, DiagStatus.pollIntervalMs(local = false, mode = DiagMode.QUICK))
        assertEquals(20_000L, DiagStatus.pollIntervalMs(local = false, mode = DiagMode.TRACE))
        assertEquals(3_000L, DiagStatus.pollIntervalMs(local = true, mode = DiagMode.FULL))
    }

    @Test
    fun staleStoredResult() {
        val now = 10_000_000_000L
        val d = DiagStatus.Done(DiagMode.QUICK, 1, 3600, 3600)
        assertTrue(DiagStatus.isStale(null, d, now))
        assertFalse(DiagStatus.isStale(now - 1000, d, now))                     // read after it finished
        assertFalse(DiagStatus.isStale(now - 2 * 3600_000L, d, now))            // inside the rounding of "1h"
        assertTrue(DiagStatus.isStale(now - 5 * 3600_000L, d, now))             // read before it finished
        assertFalse(DiagStatus.isStale(now - 5 * 3600_000L, DiagStatus.Done(null, null, null, 1), now))
    }

    // ---- rules ----

    @Test
    fun healthyDeviceHasOnlyGoodFindings() {
        val f = DiagRules.analyze(r(QUIET))
        assertTrue(f.all { it.severity == DiagSeverity.OK })
        assertEquals(0, DiagRules.problems(f))
        assertTrue(codes(QUIET).containsAll(listOf("power_ok", "noise_ok", "antenna_ok")))
        assertTrue(DiagRules.recommendations(f).isEmpty())
    }

    @Test
    fun sagOver300IsBad() {
        val f = find("sag=301 bm=4000 btx=3699", "sag")!!
        assertEquals(DiagSeverity.BAD, f.severity); assertEquals(DiagGroup.POWER, f.group)
        assertNull(find("sag=300", "sag"))
        assertNotNull(find("bm=4000 btx=3600", "sag"))       // sag from the two voltages
        assertNull(f.recommendation)
    }

    @Test
    fun brownoutResetIsBad() {
        assertEquals(DiagSeverity.BAD, find("rr=brownout", "brownout")!!.severity)
        assertNotNull(find("rr=BrownOut", "brownout"))
        assertNull(find("rr=power", "brownout"))
    }

    @Test
    fun deadBusyLineIsHardware() {
        val f = find("busy=0", "busy")!!
        assertEquals(DiagGroup.HARDWARE, f.group); assertEquals(DiagSeverity.BAD, f.severity)
        assertNull(find("busy=1", "busy"))
        assertNull(find("txr=0", "busy"))
    }

    @Test
    fun txRepairsPointToSupply() {
        val f = find("txr=3", "txr")!!
        assertEquals(DiagGroup.POWER, f.group); assertEquals(listOf<Any>(3), f.args)
        assertNull(find("txr=0", "txr"))
        assertNull(find("txr=2 sag=10", "power_ok"))
    }

    @Test
    fun lowBatteryFlag() {
        assertEquals(DiagGroup.POWER, find("w=batt", "batt")!!.group)
        assertNull(find("w=noise", "batt"))
    }

    @Test
    fun agcAbTestRecommendsWhenItGives20PercentMore() {
        val f = find("agc=0 abA=0:100:5:-100 abB=8:120:5:-100", "agc")!!
        assertEquals("set agc.reset.interval 8", f.recommendation!!.command)
        assertEquals(DiagGroup.RADIO, f.group)
        // 19 % is not enough
        assertNull(find("agc=0 abA=0:100:5:-100 abB=8:119:5:-100", "agc"))
        assertNotNull(find("agc=0 abA=0:100:5:-100 abB=8:119:5:-100", "agc_ok"))
        // the arms the other way round (current 8 s, alternative 0): agc on is the A arm
        assertNull(find("agc=0 abA=0:100:5:-100 abB=8:100:5:-100", "agc"))
    }

    @Test
    fun agcAlreadyOnGivesNoRecommendation() {
        val f = find("agc=8 abA=8:150:5:-100 abB=0:100:5:-100", "agc_on")!!
        assertNull(f.recommendation)
        assertNull(find("agc=8 abA=8:150:5:-100 abB=0:100:5:-100", "agc"))
        // off was better: nothing to do
        assertNotNull(find("agc=8 abA=8:100:5:-100 abB=0:150:5:-100", "agc_ok"))
    }

    @Test
    fun agcWithTooFewPacketsIsNotEnoughData() {
        val f = find("agc=0 abA=0:3:0:-100 abB=8:9:0:-100", "agc_nodata")!!   // both arms small
        assertEquals(DiagSeverity.OK, f.severity)
        assertNull(f.recommendation)
        assertNull(find("agc=0 abA=0:3:0:-100 abB=8:9:0:-100", "agc"))
        assertNotNull(find("agc=0 abA=0:9:0:-100 abB=8:3:0:-100", "agc_nodata"))
        assertNotNull(find("agc=0 abA=0:10:0:-100 abB=8:11:0:-100", "agc_ok"))   // exactly 10 is enough
        assertNotNull(find("agc=0 abA=0:- abB=8:50", "agc_nodata"))
    }

    @Test
    fun aDeafAgcOffArmStillGivesTheVerdict() {
        // agc=0 hears 0-3, agc=8 hears 30: enough data (one arm has 10), and a clear gain
        assertNotNull(find("agc=0 abA=0:2:0:-100 abB=8:30:0:-100", "agc")?.recommendation)
        assertNull(find("agc=0 abA=0:2:0:-100 abB=8:30:0:-100", "agc_nodata"))
        // 20 % AND 10 packets more, as in the firmware: 100 vs 105 is no gain
        assertNotNull(find("agc=0 abA=0:100:0:-100 abB=8:105:0:-100", "agc_ok"))
        assertNotNull(find("rxg=0 gA=0:0:2:-100 gB=1:12:2:-100", "rxgain"))
    }

    @Test
    fun agcFromTheHistoryTrend() {
        val rec = find("agc=0 up=200000", "agc_trend", DiagContext(agcTrend = AgcTrend.FALLING_RECOVERED))!!
        assertEquals("set agc.reset.interval 8", rec.recommendation!!.command)
        val weak = find("agc=0 up=200000", "agc_trend_weak", DiagContext(agcTrend = AgcTrend.FALLING))!!
        assertEquals("set agc.reset.interval 8", weak.recommendation!!.command)
        assertNull(find("agc=8", "agc_trend", DiagContext(agcTrend = AgcTrend.FALLING_RECOVERED)))
        assertNull(find("agc=0", "agc_trend", DiagContext(agcTrend = AgcTrend.NONE)))
        // a test wins over the trend
        assertNull(find("agc=0 abA=0:100:0:-100 abB=8:100:0:-100", "agc_trend", DiagContext(agcTrend = AgcTrend.FALLING_RECOVERED)))
    }

    @Test
    fun trendFallsOverUptimeAndRecoversAfterRestart() {
        // hourly rx: a previous boot ending low (10), then a restart: 60 falling to 20 over 36 h
        val before = List(12) { 10 }
        val up = List(36) { 60 - it * 40 / 35 }
        assertEquals(AgcTrend.FALLING_RECOVERED, DiagTrend.agc(before + up, 36 * 3600L))
        // no earlier boot in the history: only falling
        assertEquals(AgcTrend.FALLING, DiagTrend.agc(up, 36 * 3600L))
        // steady, rising or too short
        assertEquals(AgcTrend.NONE, DiagTrend.agc(List(36) { 50 }, 36 * 3600L))
        assertEquals(AgcTrend.NONE, DiagTrend.agc(List(36) { 10 + it }, 36 * 3600L))
        assertEquals(AgcTrend.NONE, DiagTrend.agc(up, 10 * 3600L))
        assertEquals(AgcTrend.NONE, DiagTrend.agc(up, null))
        assertEquals(AgcTrend.NONE, DiagTrend.agc(List(36) { null }, 36 * 3600L))
        // a quiet network (under 5 an hour) says nothing
        assertEquals(AgcTrend.NONE, DiagTrend.agc(List(36) { if (it < 12) 4 else 0 }, 36 * 3600L))
        // gaps are skipped
        assertEquals(AgcTrend.FALLING, DiagTrend.agc(up.mapIndexed { i, v -> if (i % 5 == 0) null else v }, 36 * 3600L))
    }

    @Test
    fun rxGainRule() {
        val f = find("rxg=0 gA=0:100:2:-100 gB=1:130:2:-100", "rxgain")!!
        assertEquals("set radio.rxgain on", f.recommendation!!.command)
        assertNull(find("rxg=0 gA=0:100:2:-100 gB=1:110:2:-100", "rxgain"))
        assertNotNull(find("rxg=0 gA=0:100:2:-100 gB=1:110:2:-100", "rxgain_ok"))
        // already on and better: fine
        assertNotNull(find("rxg=1 gA=1:130:2:-100 gB=0:100:2:-100", "rxgain_on"))
        assertNull(find("rxg=1 gA=1:130:2:-100 gB=0:100:2:-100", "rxgain"))
        // not enough packets
        val nd = find("rxg=0 gA=0:3:2:-100 gB=1:9:2:-100", "rxgain_nodata")!!
        assertEquals(DiagSeverity.OK, nd.severity); assertNull(nd.recommendation)
        // a board without the gain has no such keys: nothing at all
        assertTrue(codes(QUIET).none { it.startsWith("rxgain") })
        // the firmware's own flag when the arms are missing
        assertNotNull(find("rxg=0 w=rxgain", "rxgain")?.recommendation)
    }

    @Test
    fun noiseAbove95IsHighAbove85Bad() {
        assertEquals(DiagSeverity.WARN, find("nfa=-94", "noise")!!.severity)
        assertEquals(DiagSeverity.BAD, find("nfa=-80", "noise")!!.severity)
        assertEquals(DiagGroup.INTERFERENCE, find("nfa=-94", "noise")!!.group)
        assertNull(find("nfa=-95", "noise"))
        assertNull(find("nfa=-94", "noise")!!.recommendation)
    }

    @Test
    fun crcOver20PercentWithQuietBandIsCollisions() {
        val f = find("nfa=-110 rx=70 ce=30", "crc")!!
        assertEquals(DiagGroup.INTERFERENCE, f.group)
        assertNull(find("nfa=-110 rx=80 ce=20", "crc"))        // exactly 20 %
        assertNull(find("nfa=-90 rx=70 ce=30", "crc"))         // noise explains it
        assertNull(find("nfa=-110 rx=10 ce=9", "crc"))         // too few frames
    }

    @Test
    fun txLinkAsymmetryNeedsMostTracesTenDbWorse() {
        // there = -10 dB (-40), back = 5 dB (20): 15 dB worse
        assertNotNull(find("tr=1a:-40:20", "txlink"))
        assertNotNull(find("tr=1a:-40:20,2b:0:0,3c:-30:30", "txlink"))     // 2 of 3
        assertNull(find("tr=1a:-40:20,2b:0:0,3c:0:0", "txlink"))           // 1 of 3
    }

    @Test
    fun txLinkTenDbBoundary() {
        assertNotNull(find("tr=1a:0:40", "txlink"))     // 10 dB worse: flagged
        assertNull(find("tr=1a:0:39", "txlink"))        // 9.75 dB: not
        assertNull(find("tr=1a:-:-", "txlink"))         // a timeout is no measurement
        assertNull(find("tr=skip", "txlink"))
    }

    @Test
    fun phoneTraceCountsAsAnotherTracePoint() {
        // the phone hears the repeater at -8 dB and the repeater hears the phone at 6 dB: the repeater's TX is weak
        val ctx = DiagContext(appOutDb = 6.0, appInDb = -8.0)
        assertNotNull(find("nb=3 sm=0", "txlink", ctx))
        assertNull(find("nb=3 sm=0", "txlink", DiagContext(appOutDb = 6.0, appInDb = 2.0)))
        // only one direction known: no verdict
        assertNull(find("nb=3 sm=0", "txlink", DiagContext(appOutDb = 6.0)))
        // one firmware trace fine + the phone bad = half: not "most"
        assertNull(find("nb=3 tr=1a:0:0", "txlink", ctx))
    }

    @Test
    fun fewNeighboursAndWeakSignal() {
        val one = find("nb=1 sm=20", "weak_nb")!!
        assertEquals(DiagGroup.ANTENNA, one.group)
        assertNotNull(find("nb=0", "weak_nb"))
        assertNull(find("nb=2 sm=20", "weak_nb"))
    }

    @Test
    fun weakMedianNeedsWeakTracesToo() {
        assertNull(find("nb=3 sm=-21", "weak_snr"))                          // no traces: only a maybe (below)
        assertNull(find("nb=3 sm=-20", "weak_snr_maybe"))                    // exactly -5 dB
        assertNotNull(find("nb=3 sm=-24 tr=1a:-24:-30", "weak_snr"))
        assertNull(find("nb=3 sm=-24 tr=1a:-24:8", "weak_snr"))              // one direction is fine
        assertNull(find("nb=3 sm=-24 tr=skip", "weak_nb"))
        assertTrue(codes("nb=3 sm=-24 tr=1a:-24:-30").contains("weak_snr"))
    }

    @Test
    fun weakMedianAloneIsAWarnWithATraceButton() {
        val f = find("nb=3 sm=-21", "weak_snr_maybe")!!   // a quick run: no traces
        assertEquals(DiagSeverity.WARN, f.severity)
        assertEquals(DiagGroup.ANTENNA, f.group)
        assertNotNull(f.recommendation)
        assertEquals("diagnose start trace", f.recommendation!!.command)
        assertTrue(DiagRules.isRun(f.recommendation!!))
        // the trace was tried but nobody answered (or skipped / none): still a maybe, but no second button
        for (tr in listOf("tr=1a:-:-", "tr=skip", "tr=none")) {
            val g = find("nb=3 sm=-24 $tr", "weak_snr_maybe")!!
            assertEquals(DiagSeverity.WARN, g.severity)
            assertNull(g.recommendation)
        }
        // with traces the existing rules decide: weak both ways = the sure finding, one good direction = nothing
        assertNull(find("nb=3 sm=-24 tr=1a:-24:-30", "weak_snr_maybe"))
        assertNotNull(find("nb=3 sm=-24 tr=1a:-24:-30", "weak_snr"))
        assertNull(find("nb=3 sm=-24 tr=1a:-24:8", "weak_snr_maybe"))
        // the phone's own trace counts as one too
        assertNull(find("nb=3 sm=-24", "weak_snr_maybe", DiagContext(appOutDb = -8.0, appInDb = -9.0)))
        // a trace is not a setting: the card does not ask to apply it
        assertTrue(DiagRules.recommendations(DiagRules.analyze(r("nb=3 sm=-21"))).any { DiagRules.isRun(it) })
    }

    @Test
    fun traceModeParsesAndCompares() {
        assertEquals(DiagMode.TRACE, r("v=1 m=t nb=3 tr=1a:-20:-12").mode)
        val run = DiagStatus.parse("run trace 7/7 trace 8s") as DiagStatus.Run
        assertEquals(DiagMode.TRACE, run.mode); assertEquals(7, run.steps); assertEquals("trace", run.stepName)
        assertEquals(DiagMode.TRACE, (DiagStatus.parse("done trace 1w 2m") as DiagStatus.Done).mode)
        assertEquals("diagnose start trace", DiagStatus.start(DiagMode.TRACE))
        assertTrue(DiagStatus.started("OK - trace ~2 min"))
        val rows = DiagCompare.rows(r("v=1 m=q nb=3 sm=-24"), r("v=1 m=t nb=3 sm=-24 tr=1a:-20:-12,1b:-8:-4"))
        val tr = rows.first { it.label == io.github.n3tk0.loraota.R.string.diag_c_trace }
        assertEquals("-", tr.before); assertEquals("-2.0", tr.after)
    }

    @Test
    fun chipErrorsAreHardwareBad() {
        val f = find("de=4", "chip")!!
        assertEquals(DiagGroup.HARDWARE, f.group); assertEquals(DiagSeverity.BAD, f.severity)
        assertEquals(listOf<Any>("4"), f.args)
        assertNull(find("de=0", "chip"))
        assertNull(find("nfa=-100", "chip"))
    }

    @Test
    fun clockNotSetRecommendsSync() {
        assertEquals("clock sync", find("clk=0", "clock")!!.recommendation!!.command)
        assertNotNull(find("w=clock", "clock"))
        assertNull(find("clk=1", "clock"))
        assertNull(find("nfa=-100", "clock"))
    }

    @Test
    fun i2cAndQspiPointToTheExistingCards() {
        assertEquals(DiagGroup.HARDWARE, find("x=i2c:off,qspi:ok", "i2c")!!.group)
        assertNotNull(find("x=i2c:stuck", "i2c"))
        assertNull(find("x=i2c:ok,qspi:ok", "i2c"))
        assertNull(find("x=i2c:ok,qspi:ok", "qspi"))
        assertNotNull(find("x=i2c:ok,qspi:bad", "qspi"))
        assertNotNull(find("w=qspi", "qspi"))
        assertNull(find("x=i2c:ok,qspi:bad", "qspi")!!.recommendation)
    }

    @Test
    fun findingsAreGroupedAndWorstFirst() {
        val f = DiagRules.analyze(r("sag=400 txr=1 nfa=-80 de=1 clk=0 nb=1 w=batt"))
        assertEquals(f.map { it.group.ordinal }, f.map { it.group.ordinal }.sorted())
        val power = f.filter { it.group == DiagGroup.POWER }
        assertEquals(DiagSeverity.BAD, power.first().severity)
        assertEquals(setOf(DiagGroup.POWER, DiagGroup.ANTENNA, DiagGroup.INTERFERENCE, DiagGroup.HARDWARE), f.map { it.group }.toSet())
        assertEquals(listOf("clock sync"), DiagRules.recommendations(f).map { it.command })
        // the same command twice is one recommendation
        val two = DiagRules.analyze(r("agc=0 abA=0:100:0:-100 abB=8:150:0:-100"), DiagContext(agcTrend = AgcTrend.FALLING))
        assertEquals(1, DiagRules.recommendations(two).size)
    }

    // ---- compare, store, commands ----

    @Test
    fun beforeAfterRows() {
        val rows = DiagCompare.rows(r("nfa=-90 rx=50 ce=50 sag=350 nb=1 agc=0"), r("nfa=-105 rx=90 ce=10 sag=100 nb=3 agc=8"))
        val noise = rows.first { it.label == io.github.n3tk0.loraota.R.string.diag_c_noise }
        assertEquals("-90", noise.before); assertEquals("-105", noise.after); assertEquals(true, noise.better)
        val crc = rows.first { it.label == io.github.n3tk0.loraota.R.string.diag_c_crc }
        assertEquals("50", crc.before); assertEquals("10", crc.after); assertEquals(true, crc.better)
        assertEquals(true, rows.first { it.label == io.github.n3tk0.loraota.R.string.diag_c_nb }.better)
        assertNull(rows.first { it.label == io.github.n3tk0.loraota.R.string.diag_c_agc }.better)
        // a number only one run has: shown with "-", no verdict; none in both: no row
        val half = DiagCompare.rows(r("nfa=-90"), r("nfa=-90 sag=10"))
        assertEquals("-", half.first { it.label == io.github.n3tk0.loraota.R.string.diag_c_sag }.before)
        assertNull(half.first { it.label == io.github.n3tk0.loraota.R.string.diag_c_sag }.better)
        assertTrue(half.none { it.label == io.github.n3tk0.loraota.R.string.diag_c_nb })
        // worse
        assertEquals(false, DiagCompare.rows(r("nfa=-100"), r("nfa=-90")).first().better)
    }

    @Test
    fun storeKeepsTheLastTenPerDevice() {
        val dir = Files.createTempDirectory("diag").toFile()
        try {
            val s = DiagStore(dir)
            assertTrue(s.runs("a").isEmpty())
            for (i in 1..13) s.add("a", "v=1 nfa=-$i", time = i.toLong())
            s.add("b", "v=1 nfa=-50", time = 99)
            val a = s.runs("a")
            assertEquals(10, a.size)
            assertEquals(4L, a.first().time); assertEquals(13L, a.last().time)
            assertEquals(-13, a.last().result.noiseAvg)
            assertEquals(1, s.runs("b").size)
            assertEquals(10, DiagStore(dir).runs("a").size)   // kept on disk
        } finally {
            dir.deleteRecursively()
        }
    }

    @Test
    fun diagnoseCommandsAreKnownAndReadOnlyWhereTheyRead() {
        for (list in listOf(CliCommands.REPEATER, CliCommands.COMPANION)) {
            val t = list.map { it.template }
            assertTrue(t.containsAll(listOf("diagnose", "diagnose result", "diagnose start quick", "diagnose start full", "diagnose stop")))
        }
        assertTrue(CliHelper.keepsSettings("diagnose"))
        assertTrue(CliHelper.keepsSettings("diagnose result"))
        assertTrue(CliHelper.keepsSettings("diagnose result 2"))
        assertTrue(CliHelper.keepsSettings("ab|diagnose result 3"))
        assertFalse(CliHelper.keepsSettings("diagnose start quick"))
        assertFalse(CliHelper.keepsSettings("diagnose start full"))
        assertFalse(CliHelper.keepsSettings("diagnose stop"))
        assertTrue(CliCommands.match("diagnose s", false).map { it.template }.contains("diagnose stop"))
    }
}
