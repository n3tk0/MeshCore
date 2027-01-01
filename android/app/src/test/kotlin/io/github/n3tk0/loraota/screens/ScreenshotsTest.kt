package io.github.n3tk0.loraota.screens

import androidx.activity.result.ActivityResultRegistry
import androidx.activity.result.ActivityResultRegistryOwner
import androidx.activity.result.contract.ActivityResultContract
import androidx.activity.compose.LocalActivityResultRegistryOwner
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.MutableState
import androidx.core.app.ActivityOptionsCompat
import app.cash.paparazzi.DeviceConfig
import app.cash.paparazzi.Paparazzi
import androidx.compose.material3.ColorScheme
import io.github.n3tk0.loraota.AppTypography
import io.github.n3tk0.loraota.DarkColors
import io.github.n3tk0.loraota.appColorScheme
import io.github.n3tk0.loraota.theme.AccentTheme
import io.github.n3tk0.loraota.LightColors
import io.github.n3tk0.loraota.ThemeMode
import io.github.n3tk0.loraota.backup.Backup
import io.github.n3tk0.loraota.backup.BackupItem
import io.github.n3tk0.loraota.backup.BackupStore
import io.github.n3tk0.loraota.backup.DeviceKind
import io.github.n3tk0.loraota.ble.Contact
import io.github.n3tk0.loraota.ota.FirmwareFile
import io.github.n3tk0.loraota.ota.HealthStore
import io.github.n3tk0.loraota.ota.HealthWarning
import io.github.n3tk0.loraota.ota.OtaProtocol
import io.github.n3tk0.loraota.ota.LinkSample
import io.github.n3tk0.loraota.ota.LinkTrace
import io.github.n3tk0.loraota.ui.LinkRouteView
import io.github.n3tk0.loraota.ota.RepeaterStatus
import io.github.n3tk0.loraota.ota.RepeaterTelemetry
import io.github.n3tk0.loraota.tools.ConfigProfile
import io.github.n3tk0.loraota.tools.KnownRepeaters
import io.github.n3tk0.loraota.tools.NeighborEntry
import io.github.n3tk0.loraota.tools.PingSample
import io.github.n3tk0.loraota.ui.AppScreen
import io.github.n3tk0.loraota.ui.AppViewModel
import io.github.n3tk0.loraota.ui.BackupCompareContent
import io.github.n3tk0.loraota.ui.AppIcons
import io.github.n3tk0.loraota.ui.BatteryChem
import io.github.n3tk0.loraota.ui.CachedFirmwareItem
import io.github.n3tk0.loraota.ui.CliLine
import io.github.n3tk0.loraota.ui.CliLineKind
import io.github.n3tk0.loraota.ui.ProfileBatchContent
import io.github.n3tk0.loraota.ui.LinkState
import io.github.n3tk0.loraota.ui.RepeaterTab
import io.github.n3tk0.loraota.ui.Step
import io.github.n3tk0.loraota.ui.SweepEntry
import io.github.n3tk0.loraota.ui.SweepStatus
import androidx.compose.foundation.layout.Box
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.ui.unit.dp
import org.junit.Rule
import androidx.lifecycle.viewModelScope
import kotlinx.coroutines.cancel
import org.junit.rules.RuleChain
import org.junit.rules.TestRule
import org.junit.runners.model.Statement
import org.junit.Test
import java.io.File
import java.nio.file.Files
import org.json.JSONArray
import org.json.JSONObject

/**
 * Renders the real screens of the app (the real [AppViewModel], filled with made-up demo data) to PNG files
 * for the docs gallery. Run `./gradlew :app:recordPaparazziDebug`, then `tools/android-screens.sh`.
 * Every name below is invented; nothing here is data of a real repeater.
 */
class ScreenshotsTest {
    val paparazzi = Paparazzi(
        deviceConfig = DeviceConfig.PIXEL_5.copy(locale = "bg"),   // Bulgarian: the app's default language
        showSystemUi = false,
        useDeviceResolution = true,   // full 1080 px wide pictures (the default shrinks them to 1000 px high)
    )

    /**
     * A background thread left by an earlier test (map tile loaders) can call Resources.getSystem() after the
     * renderer was torn down; that makes a new system Resources object and the next test's set-up then fails
     * with "Resources_Delegate.initSystem called twice before disposeSystem was called". Clear it before each test.
     */
    private val clearStraySystemResources = TestRule { base, _ ->
        object : Statement() {
            override fun evaluate() {
                runCatching {
                    val f = android.content.res.Resources::class.java.getDeclaredField("mSystem")
                    f.isAccessible = true
                    if (f.get(null) != null) {
                        val threads = Thread.getAllStackTraces().keys.filter { it.isAlive }.joinToString { it.name }
                        System.err.println("ScreenshotsTest: stray system Resources between tests, cleared; threads: $threads")
                        f.set(null, null)
                    }
                }
                base.evaluate()
            }
        }
    }

    @get:Rule
    val rules: RuleChain = RuleChain.outerRule(clearStraySystemResources).around(paparazzi)

    private val now = System.currentTimeMillis()
    private fun hoursAgo(h: Int) = now - h * 3_600_000L

    // ---- the demo fleet ----

    private class Demo(
        val name: String,
        val seed: Int,
        val hops: Int?,
        val lat: Double? = null,
        val lon: Double? = null,
    ) {
        val key = ByteArray(32) { (seed * 37 + it * 11 + 5).toByte() }
        val keyHex = key.joinToString("") { "%02x".format(it) }
    }

    private val r1 = Demo("Vitosha-Peak-R1", 1, 0, 42.5636, 23.2750)
    private val r2 = Demo("Plana-Solar-R2", 2, 0, 42.4820, 23.4350)
    private val r3 = Demo("Balkan-West-R3", 3, 2, 42.3400, 23.5600)
    private val r4 = Demo("Rila-North-R4", 4, 1, 42.2100, 23.3800)
    private val fleet = listOf(r1, r2, r3, r4)

    private fun contact(d: Demo, lat: Double? = d.lat, lon: Double? = d.lon): Contact {
        val frame = ByteArray(144)
        frame[0] = 3
        d.key.copyInto(frame, 1)
        frame[33] = 2   // a repeater
        frame[35] = (d.hops ?: 0xFF).toByte()
        d.name.toByteArray().copyInto(frame, 100)
        if (lat != null && lon != null) {
            java.nio.ByteBuffer.wrap(frame, 136, 8)
                .order(java.nio.ByteOrder.LITTLE_ENDIAN)
                .putInt(136, (lat * 1_000_000).toInt())
                .putInt(140, (lon * 1_000_000).toInt())
        }
        return Contact(frame)
    }

    private fun demoMapDirectory() = io.github.n3tk0.loraota.tools.MapDirectory.DirectoryIndex(
        listOf(
            io.github.n3tk0.loraota.tools.MapDirectory.Entry(r1.keyHex, r1.name, 42.5636, 23.2750),
            io.github.n3tk0.loraota.tools.MapDirectory.Entry(r2.keyHex, r2.name, 42.4820, 23.4350),
            io.github.n3tk0.loraota.tools.MapDirectory.Entry(r3.keyHex, r3.name, 42.3400, 23.5600),
            io.github.n3tk0.loraota.tools.MapDirectory.Entry(r4.keyHex, r4.name, 42.2100, 23.3800),
        ),
        hoursAgo(1),
    )

    private val radioMain = "869.525,250,11,5"

    private fun settings(d: Demo, radio: String = radioMain, lat: String = "42.5636", lon: String = "23.2750",
                         repeat: String = "on", allowRo: String = "on") = listOf(
        BackupItem(BackupItem.GROUP_SETTING, "name", "name", d.name),
        BackupItem(BackupItem.GROUP_SETTING, "radio", "radio", radio),
        BackupItem(BackupItem.GROUP_SETTING, "tx", "tx", "14"),
        BackupItem(BackupItem.GROUP_SETTING, "lat", "lat", lat),
        BackupItem(BackupItem.GROUP_SETTING, "lon", "lon", lon),
        BackupItem(BackupItem.GROUP_SETTING, "repeat", "repeat", repeat),
        BackupItem(BackupItem.GROUP_SETTING, "allow.read.only", "allow.read.only", allowRo),
        BackupItem(BackupItem.GROUP_SETTING, "guest.password", "guest.password", "guest"),
    )

    private fun backup(d: Demo, firmware: String, time: Long, items: List<BackupItem>) =
        Backup(DeviceKind.REPEATER, d.keyHex, d.name, time, false, firmware, items)

    private val fwBoard = "Xiao_nrf52_repeater"
    private val fwOld = "v1.2.1-b83d0e7"
    private val fwNew = "v1.3.0-4f2a9c1"

    private fun firmware(version: String, published: String) = FirmwareFile(
        release = version.substringBefore('-'), env = fwBoard, version = version,
        file = "$fwBoard-$version.bin", size = 412_160, sha256 = "a1".repeat(32), url = "",
        dfu = "$fwBoard-$version.zip", dfuSize = 455_680, dfuSha256 = "b2".repeat(32), dfuUrl = "",
        published = published,
    )

    private val fwFiles = listOf(firmware(fwNew, "2026-10-20T08:00:00Z"), firmware(fwOld, "2026-09-02T09:30:00Z"))

    private fun healthLine(mv: Int, pct: Int) =
        "ok radio=ok rx=120 tx=40 nf=-112 i2c=ok qspi=ok batt=${mv}mV/$pct% left=41h day=+420/-310 mail=3 ota=on ps=normal up=3d04h"

    // ---- building the view model ----

    private fun newVm(extraPrefs: Map<String, Map<String, Any?>> = emptyMap(), prepare: (File) -> Unit = {}): AppViewModel {
        val dir = Files.createTempDirectory("meshcore-shots").toFile().also { it.deleteOnExit() }
        val prefs = mapOf<String, Map<String, Any?>>(
            "settings" to mapOf("lang" to "bg", "auto_update_check" to false),   // no update check over the network
        ) + extraPrefs
        lastDir = dir
        val app = FakeApp(paparazzi.context, dir, prefs)
        prepare(dir)
        return AppViewModel(app).also { vms += it }
    }

    private var lastDir: File? = null

    /** Every view model of this test: its background work stops before the renderer is torn down. */
    private val vms = mutableListOf<AppViewModel>()

    // A view model's coroutines (Dispatchers.IO/Default) read strings through the renderer's context; still
    // running after the teardown they recreate the system Resources, and the next test fails to set up
    // ("initSystem called twice"). @After runs inside the Paparazzi rule, so before its teardown.
    @org.junit.After fun stopViewModels() {
        vms.forEach { it.viewModelScope.cancel() }
        vms.clear()
        Thread.sleep(200)   // let work already inside a blocking call finish against the live renderer
    }

    /** Sets a state of the view model that has a private setter. */
    @Suppress("UNCHECKED_CAST")
    private fun force(vm: AppViewModel, name: String, value: Any?) {
        val f = AppViewModel::class.java.getDeclaredField("$name\$delegate")
        f.isAccessible = true
        (f.get(vm) as MutableState<Any?>).value = value
    }

    private val registryOwner = object : ActivityResultRegistryOwner {
        override val activityResultRegistry = object : ActivityResultRegistry() {
            override fun <I, O> onLaunch(requestCode: Int, contract: ActivityResultContract<I, O>, input: I, options: ActivityOptionsCompat?) {}
        }
    }

    /** One phone width (1080 px), the height each screen needs to show its content. */
    private fun phone(heightPx: Int) =
        paparazzi.unsafeUpdateConfig(DeviceConfig.PIXEL_5.copy(locale = "bg", screenHeight = heightPx))

    private fun shot(dark: Boolean = false, scheme: ColorScheme? = null, content: @Composable () -> Unit) {
        paparazzi.snapshot {
            CompositionLocalProvider(LocalActivityResultRegistryOwner provides registryOwner) {
                MaterialTheme(colorScheme = scheme ?: if (dark) DarkColors else LightColors, typography = AppTypography) { io.github.n3tk0.loraota.ui.ProvideUiText { content() }}
            }
        }
    }

    private fun app(vm: AppViewModel, dark: Boolean = false, accent: Int? = null, black: Boolean = false) =
        shot(dark || black, accent?.let { appColorScheme(it, dark || black, black) }) {
            AppScreen(
                vm = vm,
                themeMode = if (black) ThemeMode.BLACK else if (dark) ThemeMode.DARK else ThemeMode.LIGHT,
                setThemeMode = {}, setLang = {},
                accent = accent ?: AccentTheme.DEFAULT_SEED,
            )
        }

    /** A repeater logged in, as the repeater tabs show it. */
    private fun loggedIn(vm: AppViewModel, d: Demo = r1, tab: RepeaterTab = RepeaterTab.OVERVIEW) {
        vm.companionName = "MeshCore-Companion"
        vm.repeaters.addAll(fleet.map { contact(it) })
        vm.repeater = contact(d)
        vm.step = Step.UPDATE
        vm.repeaterTab = tab
        vm.routeHops = d.hops
        vm.canReadRepeater = true
        vm.companionOta = true
        vm.status = RepeaterStatus(
            battMv = 3987, txQueue = 0, noiseFloor = -112, lastRssi = -78,
            packetsRecv = 18_452, packetsSent = 7_310, airTimeSecs = 5_400, upTimeSecs = 9 * 86_400L + 4 * 3_600L, lastSnr = 7.5,
        )
        vm.info = OtaProtocol.Info(
            platform = OtaProtocol.PLATFORM_NRF52, state = OtaProtocol.STATE_IDLE, flags = OtaProtocol.FLAG_ENABLED,
            imageSize = 412_160, imageSha = ByteArray(32), maxNew = 450_000, maxInPlace = 800_000,
            ident = "$fwBoard|$fwNew|2026-10-20",
        )
        vm.otaChecked = true
        // the link, as a trace and a minute of following measured it (fixed numbers: the picture stays the same)
        val outs = listOf(6.5, 7.0, 7.5, 6.0, 7.25, 8.0, 7.0, 6.75)
        val ins = listOf(3.0, 2.5, 4.0, 1.5, -0.5, 2.0, 2.75, 3.25)
        vm.linkSamples = outs.indices.map { LinkSample(1_782_000_000_000L + it * 10_000L, outs[it], ins[it]) }
        vm.linkOut = outs.last()
        vm.linkIn = ins.last()
        vm.linkTime = 1_782_000_070_000L
        vm.linkState = LinkState.OK
    }

    // ---- the screens ----

    private fun overview(dark: Boolean, accent: Int? = null, black: Boolean = false) {
        phone(2600)
        val vm = newVm()
        loggedIn(vm)
        vm.repeater = contact(r1, 42.5636, 23.2750)
        vm.repeaters.clear()
        vm.repeaters.addAll(
            listOf(
                contact(r1, 42.5636, 23.2750),
                contact(r2, 42.4820, 23.4350),
                contact(r3, 42.3400, 23.5600),
                contact(r4, 42.2100, 23.3800),
            ),
        )
        // right after the login: the firmware is the last backup's until the Firmware tab asks the repeater
        vm.info = null
        vm.otaChecked = false
        vm.backupFirmware = "$fwBoard $fwNew 2026-10-20" to hoursAgo(30)
        vm.pausedUpdate = true
        vm.sensorBattery = RepeaterTelemetry.Battery(volts = 4.02, amps = -0.142, signed = true)   // solar charging
        for ((i, rtt) in listOf(412L, 388L, 455L, 401L, 379L).withIndex()) {
            vm.toolsState.pingSamples.add(PingSample(i + 1, true, rtt, ""))
        }
        vm.toolsState.lastClockReply = "Часовникът е синхронизиран"
        vm.toolsState.neighborsExpanded = true
        vm.toolsState.neighbors.addAll(
            listOf(
                NeighborEntry(r2.keyHex.take(8), 95, 9.5f, r2.name),
                NeighborEntry(r4.keyHex.take(8), 180, 3.0f, r4.name),
                NeighborEntry(r3.keyHex.take(8), 740, -7.5f, r3.name),
                NeighborEntry("deadbeef", 310, -4.0f, null),
            ),
        )
        vm.toolsState.neighborsLoaded = true
        app(vm, dark, accent, black)
    }

    @Test fun repeaterOverview() = overview(dark = false)
    @Test fun repeaterOverviewDark() = overview(dark = true)
    // not docs images: the accent colour (purple) in the black (AMOLED) mode
    @Test fun repeaterOverviewPurpleBlack() = overview(dark = true, accent = 0xFF7E57C2.toInt(), black = true)

    /** A repeater two hops away: the trace goes along the learned route and back, a direct check found no direct link. */
    @Test fun repeaterOverviewMultihop() {
        phone(2600)
        val vm = newVm()
        loggedIn(vm, r3)
        vm.linkSamples = emptyList()
        val route = LinkTrace.Route(listOf(LinkTrace.Hop(8.0, 6.5), LinkTrace.Hop(4.5, -2.0), LinkTrace.Hop(-3.0, 1.5)))
        vm.linkRoute = LinkRouteView(listOf(r4.name, r2.name, r3.name), route)
        vm.linkOut = route.weakestOut
        vm.linkIn = route.weakestIn
        vm.directState = LinkState.NO_REPLY
        vm.linkCardExpanded = true
        app(vm)
    }

    /** The mini map of the Path card in schematic mode (no tiles): one hop without a known place, dashed, with the trace colours. */
    @Test fun pathMapMiniSchematic() {
        phone(700)
        val vm = newVm()
        loggedIn(vm, r3)
        val rep = vm.repeater!!
        val model = io.github.n3tk0.loraota.tools.RouteMapLogic.build(
            selfLabel = "Аз", selfCoords = 42.55 to 23.20,
            hops = listOf(
                io.github.n3tk0.loraota.tools.PathHopInput("a4", "Витоша", 42.60 to 23.30),
                io.github.n3tk0.loraota.tools.PathHopInput("7f", null, null),
            ),
            targetLabel = rep.name, targetCoords = 42.70 to 23.55,
            snr = listOf(8.0 to 6.5, 4.5 to -2.0, -9.0 to 1.5),
        )
        shot {
            MaterialTheme {
                androidx.compose.material3.Card(Modifier.padding(12.dp)) {
                    Box(Modifier.padding(8.dp)) { io.github.n3tk0.loraota.ui.PathMapMini(vm, rep, online = false, previewModel = model) }
                }
            }
        }
    }

    @Test fun repeaterSettings() {
        phone(2700)
        val vm = newVm()
        loggedIn(vm, tab = RepeaterTab.TOOLS)
        vm.toolsState.toolSection = 1
        val s = mapOf(
            "name" to r1.name, "owner.info" to "MeshCore Sofia", "repeat" to "on", "tx" to "14",
            "advert.interval" to "240", "flood.advert.interval" to "12", "lat" to "42.5636", "lon" to "23.2750",
            "guest.password" to "", "allow.read.only" to "on", "multi.acks" to "on", "cad" to "on",
            "radio" to radioMain, "af" to "1.0", "flood.max" to "64",
        )
        vm.toolsState.settings.putAll(s)
        vm.toolsState.settingsDraft.putAll(s)
        vm.toolsState.settingsLoaded = true
        vm.toolsState.configProfiles.addAll(
            listOf(
                ConfigProfile("Планински (EU 869.525)", mapOf("radio" to radioMain, "tx" to "14", "repeat" to "on", "af" to "1.0", "flood.max" to "64")),
                ConfigProfile("Градски (малка мощност)", mapOf("radio" to radioMain, "tx" to "8", "repeat" to "on")),
            ),
        )
        app(vm)
    }

    @Test fun repeaterCli() {
        phone(2340)
        val vm = newVm()
        loggedIn(vm, tab = RepeaterTab.TOOLS)
        vm.toolsState.toolSection = 0
        vm.toolsState.customCliSnippets.add("get radio")
        val t = vm.toolsState
        // the console shows the logged-in repeater's saved transcript: bound first, so the lines below stay
        kotlinx.coroutines.runBlocking { t.bindRepeaterCli(vm.repeater?.publicKey?.joinToString("") { "%02x".format(it) } ?: "") }
        var clock = 1_782_000_000_000L   // fixed, so the picture does not change from run to run
        fun line(text: String, kind: CliLineKind, ms: Long? = null) {
            clock += 4_000
            t.repeaterCliLog.add(CliLine(clock, text, kind, ms))
        }
        line("", CliLineKind.SESSION)
        line("ver", CliLineKind.COMMAND)
        line("v1.3.0-4f2a9c1 (Build: 20 Oct 2026)", CliLineKind.REPLY, 640)
        line("get radio", CliLineKind.COMMAND)
        line("> $radioMain", CliLineKind.REPLY, 590)
        line("neighbors", CliLineKind.COMMAND)
        line("a1b2c3d4:95:38\nc4d5e6f7:180:12", CliLineKind.REPLY, 1_240)
        t.addCliHistory(false, "get tx")
        t.addCliHistory(false, "neighbors")
        t.repeaterCliInput = "set t"   // typing: the command suggestions show under the console
        app(vm)
    }

    @Test fun offlineFirmware() {
        phone(3400)
        val vm = newVm()
        vm.step = Step.OFFLINE
        force(vm, "offlineFocusTab", 2)
        vm.fleetState.offlineFirmwares.addAll(
            fwFiles.map { CachedFirmwareItem(it, hasCachedOta = true, hasCachedDfu = true) },
        )
        vm.fleetState.mapDirectory = demoMapDirectory()
        vm.cacheFileCount = 4
        vm.cacheBytes = 4 * 430_000L
        app(vm)
    }

    @Test fun offlineAudit() {
        phone(2340)
        val vm = newVm()
        vm.step = Step.OFFLINE
        force(vm, "offlineFocusTab", 3)
        val f = vm.fleetState
        f.offlineFirmwares.addAll(fwFiles.map { CachedFirmwareItem(it, hasCachedOta = true, hasCachedDfu = true) })
        f.offlineBackups.addAll(
            listOf(
                backup(r1, "$fwBoard|$fwOld", hoursAgo(30), settings(r1)),
                backup(r2, "$fwBoard|$fwNew", hoursAgo(50), settings(r2, lat = "42.5012", lon = "23.4890")),
                backup(r3, "$fwBoard|v1.1.0-0c1d2e3", hoursAgo(70), settings(r3, lat = "0", lon = "0", allowRo = "off")),
                backup(r4, "RAK_4631_repeater|v1.2.0-77aa11b", hoursAgo(90), settings(r4, radio = "868.0,125,9,5", lat = "42.2891", lon = "23.4012")),
            ),
        )
        f.offlineHealth[r1.keyHex] = listOf(HealthStore.Record(hoursAgo(2), healthLine(3987, 72)))
        f.offlineHealth[r2.keyHex] = listOf(HealthStore.Record(hoursAgo(3), healthLine(3480, 12)))
        for (d in fleet) f.knownDeviceNames[d.keyHex] = d.name
        f.observedNeighbors[r1.keyHex] = listOf(
            NeighborEntry(r2.keyHex.take(8), 60, 9.0f, r2.name),
            NeighborEntry(r4.keyHex.take(8), 200, 2.5f, r4.name),
        )
        f.observedNeighbors[r2.keyHex] = listOf(
            NeighborEntry(r1.keyHex.take(8), 80, 1.5f, r1.name),
            NeighborEntry(r4.keyHex.take(8), 120, 6.0f, r4.name),
        )
        f.observedNeighbors[r4.keyHex] = listOf(NeighborEntry(r1.keyHex.take(8), 300, 3.0f, r1.name))
        app(vm)
    }

    @Test fun fleetSweep() {
        phone(1900)
        val vm = newVm()
        vm.companionName = "MeshCore-Companion"
        vm.repeaters.addAll(fleet.map { contact(it) })
        vm.step = Step.SWEEP
        vm.canReadRepeater = true
        vm.fleetState.sweepEntries.addAll(
            listOf(
                SweepEntry(r1.keyHex, r1.name, SweepStatus.OK, "Всичко е наред · 3д 04ч", "3.99 V · 72%", batteryPercent = 72),
                SweepEntry(r2.keyHex, r2.name, SweepStatus.WARN, "I²C сензор изключен", "3.48 V · 12%",
                    listOf(HealthWarning.I2C_OFF), 12),
                SweepEntry(r3.keyHex, r3.name, SweepStatus.DANGER, "Радиото не отговаря", "3.71 V · 32%",
                    listOf(HealthWarning.RADIO), 32),
                SweepEntry(r4.keyHex, r4.name, SweepStatus.FAILED, "Няма отговор"),
            ),
        )
        vm.fleetState.sweepFinished = true
        app(vm)
    }

    @Test fun startMyRepeaters() {
        phone(3100)
        val vm = newVm(
            extraPrefs = mapOf(
                "companion" to mapOf("address" to "AA:BB:CC:DD:EE:01", "name" to "MeshCore-Companion"),
                "pins" to mapOf(r1.keyHex to true),
                "device_names" to fleet.associate { it.keyHex to it.name },
                "passwords" to mapOf(r1.keyHex to "demo", r2.keyHex to "demo"),   // the legacy store: only the keys matter here
                "battery_chem" to mapOf(r1.keyHex to "LI_ION", r2.keyHex to "LI_ION"),
            ),
            prepare = { dir ->
                val health = HealthStore(dir)
                health.add(r1.keyHex, healthLine(3987, 72), hoursAgo(2))
                health.add(r2.keyHex, "WARN i2c batt=3480mV/12% left=6h", hoursAgo(5))
                health.add(r3.keyHex, "WARN radio batt=3710mV/48%", hoursAgo(26))
            },
        )
        // what loadKnownRepeaters builds from the same data (it runs in the background of the real screen)
        val rows = KnownRepeaters.build(
            health = mapOf(
                r1.keyHex to listOf(HealthStore.Record(hoursAgo(2), healthLine(3987, 72))),
                r2.keyHex to listOf(HealthStore.Record(hoursAgo(5), "WARN i2c batt=3480mV/12% left=6h")),
                r3.keyHex to listOf(HealthStore.Record(hoursAgo(26), "WARN radio batt=3710mV/48%")),
            ),
            backups = listOf(
                backup(r1, "$fwBoard|$fwNew", hoursAgo(2), settings(r1)),
                backup(r4, "$fwBoard|$fwOld", hoursAgo(80), settings(r4)),
            ),
            pinned = listOf(r1.keyHex),
            names = fleet.associate { it.keyHex to it.name },
            chems = mapOf(r1.keyHex to BatteryChem.LI_ION, r2.keyHex to BatteryChem.LI_ION),
            passwordKeys = listOf(r1.keyHex, r2.keyHex),
        )
        force(vm, "knownRepeaters", rows)
        app(vm)
    }

    @Test fun backupCompare() {
        phone(1900)
        val old = backup(r1, "$fwBoard|$fwOld", 1_777_000_000_000L, settings(r1) +
            listOf(
                BackupItem(BackupItem.GROUP_CHANNEL, "0", "Public", "00".repeat(48)),
                BackupItem(BackupItem.GROUP_CONTACT, r2.keyHex, r2.name, "00"),
                BackupItem(BackupItem.GROUP_CONTACT, r3.keyHex, r3.name, "00"),
            ))
        val new = backup(r1, "$fwBoard|$fwNew", 1_779_600_000_000L,
            settings(r1, radio = "869.618,62.5,8,8").filter { it.id != "guest.password" } +
                listOf(
                    BackupItem(BackupItem.GROUP_SETTING, "af", "af", "1.0"),
                    BackupItem(BackupItem.GROUP_SETTING, "password", "password", "new-secret"),
                    BackupItem(BackupItem.GROUP_CHANNEL, "0", "Public", "00".repeat(48)),
                    BackupItem(BackupItem.GROUP_CHANNEL, "1", "Планина", "11".repeat(48)),
                    BackupItem(BackupItem.GROUP_CONTACT, r2.keyHex, r2.name, "00"),
                    BackupItem(BackupItem.GROUP_CONTACT, r4.keyHex, r4.name, "00"),
                ))
        shot { BackupCompareContent(old, new, onClose = {}) }
    }

    @Test fun profileBatch() {
        phone(1900)
        val vm = newVm(extraPrefs = mapOf("passwords" to mapOf(r1.keyHex to "demo", r2.keyHex to "demo", r4.keyHex to "demo")))
        vm.repeaters.addAll(fleet.map { contact(it) })
        vm.toolsState.configProfiles.add(
            ConfigProfile("Планински (EU 869.525)", mapOf("radio" to radioMain, "tx" to "14", "repeat" to "on", "af" to "1.0")),
        )
        vm.openProfileBatch(null)
        shot { ProfileBatchContent(vm) }
    }

    /** Not for the docs: the icons the app draws itself (ui/AppIcons.kt), large, to see that they look right. */
    @Test fun appIconsCheck() {
        phone(600)
        shot {
            androidx.compose.foundation.layout.Row(androidx.compose.ui.Modifier.padding(24.dp)) {
                for (icon in listOf(AppIcons.SystemUpdate, AppIcons.Terminal, AppIcons.CloudOff)) {
                    androidx.compose.material3.Icon(icon, null, androidx.compose.ui.Modifier.size(64.dp).padding(8.dp))
                }
            }
        }
    }

    // ---- design review 2026-12: the screens of the second round (start, lists, tabs, flash, DFU, ...) ----

    /** The demo fleet as the screen after a companion connects shows it: contacts, health checks, backups, pins. */
    private fun fleetVm(lastCompanion: Boolean = false, more: Map<String, Map<String, Any?>> = emptyMap()): AppViewModel {
        val vm = newVm(
            extraPrefs = more + (if (lastCompanion) mapOf("companion" to mapOf("address" to "AA:BB:CC:DD:EE:01", "name" to "MeshCore-Companion")) else emptyMap()) + mapOf(
                "pins" to mapOf(r1.keyHex to true),
                "device_names" to fleet.associate { it.keyHex to it.name },
                "passwords" to mapOf(r1.keyHex to "demo", r2.keyHex to "demo", r3.keyHex to "demo"),
                "battery_chem" to mapOf(r1.keyHex to "LI_ION", r2.keyHex to "LI_ION", r3.keyHex to "LI_ION"),
            ),
            prepare = { dir ->
                val health = HealthStore(dir)
                health.add(r1.keyHex, healthLine(3987, 72), hoursAgo(2))
                health.add(r2.keyHex, "WARN i2c batt=3480mV/12% left=6h", hoursAgo(5))
                health.add(r3.keyHex, "WARN radio batt=3710mV/32%", hoursAgo(26))
            },
        )
        vm.companionName = "MeshCore-Companion"
        vm.companionModel = "Xiao nRF52 Companion"
        vm.companionVersion = "v1.3.0"
        vm.companionOta = true
        vm.repeaters.addAll(fleet.map { contact(it) })
        val health = mapOf(
            r1.keyHex to listOf(HealthStore.Record(hoursAgo(2), healthLine(3987, 72))),
            r2.keyHex to listOf(HealthStore.Record(hoursAgo(5), "WARN i2c batt=3480mV/12% left=6h")),
            r3.keyHex to listOf(HealthStore.Record(hoursAgo(26), "WARN radio batt=3710mV/32%")),
        )
        for ((k, v) in health) vm.fleetState.fleetHealth[k] = v.last()
        force(
            vm, "knownRepeaters",
            KnownRepeaters.build(
                health = health,
                backups = listOf(
                    backup(r1, "$fwBoard|$fwNew", hoursAgo(2), settings(r1)),
                    backup(r2, "$fwBoard|$fwOld", hoursAgo(40), settings(r2)),
                    backup(r4, "$fwBoard|$fwOld", hoursAgo(80), settings(r4)),
                ),
                pinned = listOf(r1.keyHex),
                names = fleet.associate { it.keyHex to it.name },
                chems = mapOf(r1.keyHex to BatteryChem.LI_ION, r2.keyHex to BatteryChem.LI_ION, r3.keyHex to BatteryChem.LI_ION),
                passwordKeys = listOf(r1.keyHex, r2.keyHex, r3.keyHex),
            ),
        )
        return vm
    }

    // two full releases for the demo board: r3 (what the repeaters run) and r4 (the newer one)
    private val relR3 = firmware("v1.18.0-aaaaaaa", "2026-11-29T01:17:52Z").copy(release = "repeaters-v1.18.0-r3", sha256 = "c3".repeat(32))
    private val relR4 = firmware("v1.18.0-bbbbbbb", "2026-12-03T13:47:08Z").copy(release = "repeaters-v1.18.0-r4", sha256 = "c4".repeat(32))

    /** What the OTA answers said, kept per repeater (the prefs the card reads). */
    private fun running(vararg ds: Demo) = mapOf("repeater_running" to ds.associate {
        it.keyHex to io.github.n3tk0.loraota.tools.RunningFirmware(fwBoard, "aaaaaaa", "", 0L, "v1.18.0-aaaaaaa", hoursAgo(3)).toJson().toString()
    })


    // the companion's releases: c4 runs on it, c5 is newer
    private fun compRel(tag: String, commit: String, published: String) = FirmwareFile(tag, "Faketec_v5_companion_radio_ble",
        tag.substringAfter("companions-"), "", 0, "", "", dfu = "Faketec_v5_companion_radio_ble-${tag.substringAfter("companions-")}-$commit.zip",
        dfuSize = 1, dfuSha256 = "d$commit", dfuUrl = "", published = published)

    /** What the last companion said at its last connect (the prefs its strip reads). */
    private val companionSeen = mapOf("companion_running" to mapOf("AA:BB:CC:DD:EE:01" to
        io.github.n3tk0.loraota.tools.CompanionRunning("AA:BB:CC:DD:EE:01", "MeshCore-Companion", "", "Faketec v5",
            "aaaaaaa", 0L, "v1.18.0-c4-aaaaaaa", false, hoursAgo(1)).toJson().toString()))

    /** Builds the cards from the demo data the way the app does (releases + what the devices said). */
    private fun withUpdates(vm: AppViewModel) {
        fun news(part: String, version: String, before: String, vararg bg: String) = JSONObject().put(part, JSONArray()
            .put(JSONObject().put("version", version).put("changes", JSONArray().apply { bg.forEach { put(JSONObject().put("bg", it)) } }))
            .put(JSONObject().put("version", before)))
        io.github.n3tk0.loraota.ota.WhatsNew.put(listOf(
            news("repeater", "v1.18.0-r4", "v1.18.0-r3", "Repeater-ът сам оценява капацитета на батерията през нощта (команда `battery`).",
                "По-бърз ъпдейт по LoRa.", "Зарядното се пробва отново след I2C грешка.", "Mailbox пази всяко съобщение."),
            news("companion", "v1.18.0-c5", "v1.18.0-c4", "Companion без GPS може да ползва позицията на телефона."),
        ))
        vm.releases = listOf(relR4, relR3,
            compRel("companions-v1.18.0-c5", "011bc81", "2026-12-03T20:58:33Z"),
            compRel("companions-v1.18.0-c4", "aaaaaaa", "2026-12-03T13:44:59Z"))
        val m = AppViewModel::class.java.getDeclaredMethod("recomputeUpdates")
        m.isAccessible = true
        m.invoke(vm)
    }

    /** The amber card for one repeater: under Connect, above "My repeaters"; the row has the same ↑ chip. */
    @Test fun startUpdateCard() {
        phone(2700)
        val vm = fleetVm(lastCompanion = true, more = running(r2) + companionSeen)
        withUpdates(vm)
        app(vm)
    }

    /** Several repeaters: the card counts them, the list after a companion. */
    @Test fun repeaterListUpdates() {
        phone(2900)
        val vm = fleetVm(lastCompanion = true, more = running(r1, r2) + companionSeen)
        vm.step = Step.REPEATER
        withUpdates(vm)
        app(vm)
    }

    /** With a Wio Tracker L2 Pro: updates prepared for it to send by itself. */
    @Test fun repeaterListL2Pro() {
        phone(3200)
        val vm = fleetVm(lastCompanion = true, more = running(r1, r2) + companionSeen)
        vm.step = Step.REPEATER
        withUpdates(vm)
        force(vm, "l2pro", true)
        app(vm)
    }

    @Test fun repeaterListUpdatesDark() {
        phone(2600)
        val vm = fleetVm(lastCompanion = true, more = running(r1, r2) + companionSeen)
        vm.step = Step.REPEATER
        withUpdates(vm)
        app(vm, dark = true)
    }

    /** The start screen: only "Connect" (the last companion) is filled, no "none found" before the first scan. */
    @Test fun companionStart() {
        phone(2000)
        val vm = newVm(extraPrefs = mapOf("companion" to mapOf("address" to "AA:BB:CC:DD:EE:01", "name" to "MeshCore-Companion")))
        app(vm)
    }

    /** The list after a companion: its name folded, chips and filters in one row each, the same row as "My repeaters". */
    @Test fun repeaterList() { phone(2400); val vm = fleetVm(); vm.step = Step.REPEATER; app(vm) }
    @Test fun repeaterListDark() { phone(2400); val vm = fleetVm(); vm.step = Step.REPEATER; app(vm, dark = true) }

    /** The Firmware tab with the readiness card amber (the running .bin is not found yet) and a paused update. */
    @Test fun firmwareTab() {
        phone(3000)
        val vm = newVm()
        loggedIn(vm, tab = RepeaterTab.FIRMWARE)
        vm.releases = fwFiles
        vm.runningUnknown = false
        app(vm)
    }

    @Test fun healthTab() {
        phone(2600)
        val vm = newVm()
        loggedIn(vm, tab = RepeaterTab.HEALTH)
        vm.fleetState.fleetHealth[r1.keyHex] = HealthStore.Record(hoursAgo(1), healthLine(3987, 72))
        vm.healthRecords = listOf(HealthStore.Record(hoursAgo(1), healthLine(3987, 72)))
        vm.selfTest = io.github.n3tk0.loraota.ota.SelfTest.parse(healthLine(3987, 72))
        app(vm)
        vm.diagLeave()   // the card asked the (absent) device: stop it, or it times out during a later test
    }

    @Test fun toolsTab() { phone(3000); val vm = newVm(); loggedIn(vm, tab = RepeaterTab.TOOLS); app(vm) }

    @Test fun flash() {
        phone(2600)
        val vm = fleetVm()
        vm.repeater = contact(r1)
        vm.releases = fwFiles
        vm.step = Step.FLASH
        app(vm)
    }

    /** The flash screen of a repeater that has a previous firmware kept on the phone: the restore button. */
    @Test fun flashRestorePrevious() {
        phone(2600)
        val vm = fleetVm()
        vm.repeater = contact(r1)
        vm.releases = fwFiles
        val dir = io.github.n3tk0.loraota.flash.DfuHistory.dirFor(lastDir!!, r1.keyHex)
        io.github.n3tk0.loraota.flash.DfuHistory.record(dir, "old".toByteArray(), "Xiao nrf52 repeater v1.2.0", "Xiao_nrf52_repeater", "v1.2.0", "a.zip", hoursAgo(48))
        io.github.n3tk0.loraota.flash.DfuHistory.record(dir, "new".toByteArray(), "Xiao nrf52 repeater v1.3.0", "Xiao_nrf52_repeater", "v1.3.0", "b.zip", hoursAgo(1))
        vm.step = Step.FLASH
        app(vm)
    }

    /** The companion's own rollback: on trial, went back, and the button for its backup. */
    @Test fun companionRollback() {
        phone(900)
        val vm = newVm()
        vm.otaStatus = io.github.n3tk0.loraota.flash.OtaStatus(previousKept = true, onTrial = true, rolledBack = true)
        shot { androidx.compose.foundation.layout.Column(Modifier.padding(16.dp), verticalArrangement = androidx.compose.foundation.layout.Arrangement.spacedBy(8.dp)) { io.github.n3tk0.loraota.ui.OtaStatusNotes(vm) } }
    }

    /** The flash screen in its second mode: a device waiting in DFU mode. */
    @Test fun dfu() { phone(2000); val vm = newVm(); vm.dfuScanned = true; vm.step = Step.DFU; app(vm) }

    @Test fun settings() {
        phone(3750)
        val vm = newVm()
        vm.fleetState.mapDirectory = demoMapDirectory()
        vm.step = Step.SETTINGS
        app(vm)
    }
    // not a docs image: the accent colour (blue)
    @Test fun settingsBlueAccent() {
        phone(3750)
        val vm = newVm()
        vm.fleetState.mapDirectory = demoMapDirectory()
        vm.step = Step.SETTINGS
        app(vm, accent = 0xFF1E6FD9.toInt())
    }

    /** The Route sheet (drawn by itself: a bottom sheet is a window, which the pictures do not take). */
    private fun routeSheetShot(dark: Boolean, locked: Boolean, withTrace: Boolean) {
        phone(3600)
        val vm = newVm()
        vm.repeaters.addAll(fleet.map { contact(it) })
        for (d in fleet) vm.fleetState.rememberRepeaterName(d.keyHex, d.name)
        vm.nearbyRepeaters.addAll(
            listOf(
                io.github.n3tk0.loraota.ota.NodeDiscover.DiscoveredRepeater(r1.key, r1.keyHex, 8.5, 7.0, -76, r1.name, true, r1.keyHex, 0),
                io.github.n3tk0.loraota.ota.NodeDiscover.DiscoveredRepeater(r4.key, r4.keyHex, 6.0, 4.5, -84, r4.name, true, r4.keyHex, 0),
            ),
        )
        vm.fleetState.observedNeighbors[r4.keyHex] = listOf(
            NeighborEntry(r2.keyHex.take(8), 45, 9.0f, r2.name, pubKeyHex = r2.keyHex),
            NeighborEntry(r3.keyHex.take(8), 120, -1.5f, r3.name, pubKeyHex = r3.keyHex),
        )
        vm.fleetState.observedNeighbors[r1.keyHex] = listOf(
            NeighborEntry(r2.keyHex.take(8), 60, 7.5f, r2.name, pubKeyHex = r2.keyHex),
        )
        vm.fleetState.observedNeighbors[r2.keyHex] = listOf(
            NeighborEntry(r3.keyHex.take(8), 50, 5.5f, r3.name, pubKeyHex = r3.keyHex),
        )
        // r3: when withTrace == false, companion has 1 hop (r4) while saved is r4, r2; when withTrace == true, 2 hops (r4, r2)
        val c = Contact(contact(r3).frame.copyOf().also {
            if (withTrace) {
                it[35] = 2
                it[36] = r4.key[0]
                it[37] = r2.key[0]
            } else {
                it[35] = 1
                it[36] = r4.key[0]
            }
        })
        vm.routeSheet = c
        force(vm, "savedRoutes", mapOf(r3.keyHex to io.github.n3tk0.loraota.tools.ManualRoute(
            1, listOf(byteArrayOf(r4.key[0]), byteArrayOf(r2.key[0])), locked)))
        if (withTrace) {
            vm.routeTrace = io.github.n3tk0.loraota.ui.RouteTraceView(
                LinkState.OK, listOf(r4.name, r2.name, r3.name),
                LinkTrace.Route(listOf(LinkTrace.Hop(8.0, 6.5), LinkTrace.Hop(4.5, -2.0), LinkTrace.Hop(-3.0, 1.5))),
                tracedHopsHex = "%02x,%02x".format(r4.key[0], r2.key[0]),
            )
            vm.message = "Пътят е зададен."
        }
        shot(dark) {
            androidx.compose.material3.Surface(color = MaterialTheme.colorScheme.surfaceContainerLow) {
                io.github.n3tk0.loraota.ui.RouteSheet(vm, c)
            }
        }
    }

    @Test fun routeSheet() = routeSheetShot(dark = false, locked = false, withTrace = false)
    @Test fun routeSheetLockedTrace() = routeSheetShot(dark = true, locked = true, withTrace = true)

    @Test fun routeSheetResolve() {
        phone(3300)
        val vm = newVm()
        vm.repeaters.addAll(fleet.map { contact(it) })
        for (d in fleet) vm.fleetState.rememberRepeaterName(d.keyHex, d.name)
        vm.nearbyRepeaters.addAll(
            listOf(
                io.github.n3tk0.loraota.ota.NodeDiscover.DiscoveredRepeater(r1.key, r1.keyHex, 8.5, 7.0, -76, r1.name, true, r1.keyHex, 0),
                io.github.n3tk0.loraota.ota.NodeDiscover.DiscoveredRepeater(r4.key, r4.keyHex, 6.0, 4.5, -84, r4.name, true, r4.keyHex, 0),
            ),
        )
        val c = Contact(contact(r3).frame.copyOf().also {
            it[35] = 2
            it[36] = r1.key[0]
            it[37] = 0xA7.toByte()
        })
        vm.routeSheet = c
        shot(dark = false) {
            androidx.compose.material3.Surface(color = MaterialTheme.colorScheme.surfaceContainerLow) {
                io.github.n3tk0.loraota.ui.RouteSheet(vm, c)
            }
        }
    }

    private fun demoMapData(): io.github.n3tk0.loraota.tools.NetworkMapData {
        val vm = newVm()
        vm.repeaters.addAll(fleet.map { contact(it) })
        vm.fleetState.mapDirectory = demoMapDirectory()
        vm.fleetState.observedNeighbors[r4.keyHex] = listOf(
            NeighborEntry(r2.keyHex.take(8), 45, 9.0f, r2.name, pubKeyHex = r2.keyHex),
            NeighborEntry(r3.keyHex.take(8), 120, -1.5f, r3.name, pubKeyHex = r3.keyHex),
        )
        vm.fleetState.observedNeighbors[r1.keyHex] = listOf(
            NeighborEntry(r2.keyHex.take(8), 60, 7.5f, r2.name, pubKeyHex = r2.keyHex),
            NeighborEntry(r4.keyHex.take(8), 110, 2.5f, r4.name, pubKeyHex = r4.keyHex),
        )
        vm.fleetState.observedNeighbors[r2.keyHex] = listOf(
            NeighborEntry(r1.keyHex.take(8), 80, 1.5f, r1.name, pubKeyHex = r1.keyHex),
            NeighborEntry(r3.keyHex.take(8), 50, 5.5f, r3.name, pubKeyHex = r3.keyHex),
        )
        return vm.buildNetworkMapData(contact(r3, 42.3400, 23.5600))
    }

    @Test fun routeMapPicker() {
        phone(2200)
        val mapData = demoMapData()
        shot(dark = false) {
            androidx.compose.material3.Surface {
                io.github.n3tk0.loraota.ui.NetworkMapContent(
                    data = mapData,
                    onBack = {},
                    routePicker = io.github.n3tk0.loraota.ui.RouteMapPickerConfig(
                        targetKeyHex = r3.keyHex,
                        targetName = r3.name,
                        companionCoords = 42.6977 to 23.3219,
                        companionLabel = "Аз",
                        hashSize = 1,
                        initialHopsText = "%02x,%02x".format(r1.key[0], r2.key[0]),
                        directKeys = setOf(r1.keyHex, r4.keyHex),
                        onApplyHopsText = {},
                    ),
                    schematicPreview = true,
                )
            }
        }
    }

    @Test fun networkMap() {
        phone(2200)
        val mapData = demoMapData()
        shot(dark = false) {
            androidx.compose.material3.Surface {
                io.github.n3tk0.loraota.ui.NetworkMapContent(
                    data = mapData,
                    onBack = {},
                    schematicPreview = true,
                    initialSelectedLink = mapData.links.firstOrNull(),
                )
            }
        }
    }

    @Test fun queue() {
        phone(2400)
        val vm = fleetVm()
        vm.releases = fwFiles
        vm.step = Step.QUEUE
        app(vm)
    }

    @Test fun nearby() {
        phone(2000)
        val vm = fleetVm()
        vm.step = Step.NEARBY
        vm.nearbyRepeaters.addAll(
            listOf(
                io.github.n3tk0.loraota.ota.NodeDiscover.DiscoveredRepeater(r2.key, r2.keyHex, 9.5, 7.0, -71, r2.name, true, r2.keyHex, 0),
                io.github.n3tk0.loraota.ota.NodeDiscover.DiscoveredRepeater(ByteArray(32) { (it * 3).toByte() }, "0102030405060708", 3.0, -1.5, -104, "Musala-Peak-R7", false),
            ),
        )
        vm.nearbySearched = true
        app(vm)
    }

    @Test fun backup() {
        phone(2400)
        val vm = newVm()
        loggedIn(vm)
        vm.backupKind = DeviceKind.REPEATER
        vm.backups = listOf(
            backup(r1, "$fwBoard|$fwNew", hoursAgo(3), settings(r1)),
            backup(r1, "$fwBoard|$fwOld", hoursAgo(70), settings(r1, radio = "869.618,62.5,8,8")),
        )
        vm.step = Step.BACKUP
        app(vm)
    }

    @Test fun healthScreen() {
        phone(2400)
        val vm = newVm()
        loggedIn(vm)
        vm.step = Step.HEALTH
        vm.healthKind = DeviceKind.REPEATER
        vm.healthRecords = listOf(HealthStore.Record(hoursAgo(1), "WARN i2c batt=3480mV/12% left=6h"))
        vm.selfTest = io.github.n3tk0.loraota.ota.SelfTest.parse("WARN i2c batt=3480mV/12% left=6h")
        app(vm)
        vm.diagLeave()   // as in healthTab
    }

    @Test fun offlineHome() {
        phone(2400)
        val vm = fleetVm()
        vm.step = Step.OFFLINE
        val f = vm.fleetState
        f.offlineHealth[r1.keyHex] = listOf(HealthStore.Record(hoursAgo(2), healthLine(3987, 72)))
        f.offlineHealth[r2.keyHex] = listOf(HealthStore.Record(hoursAgo(5), "WARN i2c batt=3480mV/12% left=6h"))
        f.offlineBackups.addAll(listOf(backup(r1, "$fwBoard|$fwNew", hoursAgo(2), settings(r1)), backup(r2, "$fwBoard|$fwOld", hoursAgo(40), settings(r2))))
        f.offlineFirmwares.addAll(fwFiles.map { CachedFirmwareItem(it, hasCachedOta = true, hasCachedDfu = true) })
        for (d in fleet) f.knownDeviceNames[d.keyHex] = d.name
        app(vm)
    }

    // ---- the dialogs and the side channel (new in the 2026-12 critique) ----

    /** The Firmware tab with a rescue firmware that could not be installed: the dialog asks whether to update without it. */
    @Test fun rescueInstallDialog() {
        phone(3000)
        val vm = newVm()
        loggedIn(vm, tab = RepeaterTab.FIRMWARE)
        vm.releases = fwFiles
        vm.runningUnknown = false
        vm.rescueIssue = AppViewModel.RescueIssue(AppViewModel.RescueStage.INSTALL, "Рипитърът не потвърди rescue firmware-а")
        app(vm)
    }

    /** The Health tab asking before the full diagnosis (it keeps a remote repeater busy for about 15 minutes). */
    @Test fun diagnoseFullConfirmDialog() {
        phone(2600)
        val vm = newVm()
        loggedIn(vm, tab = RepeaterTab.HEALTH)
        vm.fleetState.fleetHealth[r1.keyHex] = HealthStore.Record(hoursAgo(1), healthLine(3987, 72))
        vm.healthRecords = listOf(HealthStore.Record(hoursAgo(1), healthLine(3987, 72)))
        vm.selfTest = io.github.n3tk0.loraota.ota.SelfTest.parse(healthLine(3987, 72))
        vm.diagConfirmFull = false
        app(vm)
        vm.diagLeave()
    }

    /** The side channel in the Firmware tab: the GFSK suggestion card and, in Advanced, the settings to pick from. */
    @Test fun sideChannelGfsk() {
        phone(1450)
        val vm = newVm()
        loggedIn(vm, tab = RepeaterTab.FIRMWARE)
        val i = vm.info!!
        vm.info = OtaProtocol.Info(i.platform, i.state, i.flags or OtaProtocol.FLAG_FSK, i.imageSize, i.imageSha, i.maxNew, i.maxInPlace, i.ident)
        vm.companionFsk = true
        shot {
            androidx.compose.material3.Surface(color = MaterialTheme.colorScheme.surface) {
                androidx.compose.foundation.layout.Column(
                    Modifier.padding(16.dp),
                    verticalArrangement = androidx.compose.foundation.layout.Arrangement.spacedBy(10.dp),
                ) {
                    io.github.n3tk0.loraota.ui.SideChannelSuggestion(vm)
                    androidx.compose.material3.Text(
                        stringResource(io.github.n3tk0.loraota.R.string.side_channel),
                        style = MaterialTheme.typography.titleSmall,
                    )
                    io.github.n3tk0.loraota.ui.SideChannelChips(vm)
                }
            }
        }
    }
}
