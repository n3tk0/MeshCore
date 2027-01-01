package io.github.n3tk0.loraota.ui

import android.annotation.SuppressLint
import android.app.Application
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothManager
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanFilter
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.Context
import android.net.Uri
import android.os.Build
import android.os.ParcelUuid
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import io.github.n3tk0.loraota.AppPrefs
import io.github.n3tk0.loraota.BuildConfig
import io.github.n3tk0.loraota.Lang
import io.github.n3tk0.loraota.OtaService
import io.github.n3tk0.loraota.R
import io.github.n3tk0.loraota.ota.BackupFailed
import io.github.n3tk0.loraota.ota.AirtimeBudget
import io.github.n3tk0.loraota.ota.LinkFollow
import io.github.n3tk0.loraota.ota.LinkSample
import io.github.n3tk0.loraota.ota.LinkTrace
import io.github.n3tk0.loraota.ota.NodeDiscover
import io.github.n3tk0.loraota.ota.OtaFailed
import io.github.n3tk0.loraota.ota.PausedUpdates
import io.github.n3tk0.loraota.ota.Phase
import io.github.n3tk0.loraota.ota.SavedRadio
import io.github.n3tk0.loraota.ota.SavedRadios
import io.github.n3tk0.loraota.ota.SideProfiles
import io.github.n3tk0.loraota.ota.SideSwitch
import io.github.n3tk0.loraota.ota.StockRadioSwitch
import io.github.n3tk0.loraota.ota.TempRadioSwitch
import io.github.n3tk0.loraota.ota.estimateMinutes
import io.github.n3tk0.loraota.backup.Backup
import io.github.n3tk0.loraota.backup.BackupDiff
import io.github.n3tk0.loraota.backup.BackupItem
import io.github.n3tk0.loraota.backup.BackupStore
import io.github.n3tk0.loraota.backup.CompanionBackup
import io.github.n3tk0.loraota.backup.DeviceKind
import io.github.n3tk0.loraota.backup.DiffRow
import io.github.n3tk0.loraota.backup.NoAnswer
import io.github.n3tk0.loraota.backup.PasswordBox
import io.github.n3tk0.loraota.backup.BackupItem.Companion.GROUP_SETTING
import io.github.n3tk0.loraota.backup.RepeaterBackup
import io.github.n3tk0.loraota.backup.SettingsCache
import io.github.n3tk0.loraota.backup.RestoreResult
import io.github.n3tk0.loraota.backup.WrongPassword
import io.github.n3tk0.loraota.ble.CompanionRadio
import io.github.n3tk0.loraota.ble.CompanionLink
import io.github.n3tk0.loraota.ble.scanNeedsLocation
import io.github.n3tk0.loraota.ble.scanNeedsLocationPermission
import io.github.n3tk0.loraota.ble.scanPermissionMessage
import io.github.n3tk0.loraota.ble.Contact
import io.github.n3tk0.loraota.delta.DeltaGenerator
import io.github.n3tk0.loraota.delta.DetoolsPatch
import io.github.n3tk0.loraota.flash.BleDfu
import io.github.n3tk0.loraota.flash.BoardCheck
import io.github.n3tk0.loraota.flash.FlashFailed
import io.github.n3tk0.loraota.flash.PickedImage
import io.github.n3tk0.loraota.flash.Role
import io.github.n3tk0.loraota.flash.SoftDevice
import io.github.n3tk0.loraota.flash.WifiOta
import io.github.n3tk0.loraota.github.AppRelease
import io.github.n3tk0.loraota.github.AppUpdater
import io.github.n3tk0.loraota.github.BuildJob
import io.github.n3tk0.loraota.github.BuildPhase
import io.github.n3tk0.loraota.github.BuildWatcher
import io.github.n3tk0.loraota.github.GitHubApi
import io.github.n3tk0.loraota.github.TokenStore
import io.github.n3tk0.loraota.github.WorkflowInput
import io.github.n3tk0.loraota.github.WorkflowInputs
import io.github.n3tk0.loraota.ota.FirmwareFile
import io.github.n3tk0.loraota.ota.OtaProtocol
import io.github.n3tk0.loraota.ota.OtaSession
import io.github.n3tk0.loraota.ota.RunningBoard
import io.github.n3tk0.loraota.ota.Releases
import io.github.n3tk0.loraota.ota.RepeaterStatus
import io.github.n3tk0.loraota.ota.SideRadio
import io.github.n3tk0.loraota.ota.hex
import io.github.n3tk0.loraota.ota.BattCapacity
import io.github.n3tk0.loraota.ota.BattSave
import io.github.n3tk0.loraota.ota.AgcTrend
import io.github.n3tk0.loraota.ota.DiagContext
import io.github.n3tk0.loraota.ota.DiagMode
import io.github.n3tk0.loraota.ota.DiagPage
import io.github.n3tk0.loraota.ota.DiagResult
import io.github.n3tk0.loraota.ota.DiagRules
import io.github.n3tk0.loraota.ota.DiagStatus
import io.github.n3tk0.loraota.ota.DiagStore
import io.github.n3tk0.loraota.ota.DiagTrend
import io.github.n3tk0.loraota.ota.HealthCheck
import io.github.n3tk0.loraota.ota.OtaQueueState
import io.github.n3tk0.loraota.ota.QueueEntry
import io.github.n3tk0.loraota.ota.QueueResult
import io.github.n3tk0.loraota.ota.HealthStore
import io.github.n3tk0.loraota.ota.HealthWarning
import io.github.n3tk0.loraota.ota.HistorySeries
import io.github.n3tk0.loraota.ota.SelfTest
import io.github.n3tk0.loraota.ota.BootloaderInfo
import io.github.n3tk0.loraota.security.PasswordStore
import io.github.n3tk0.loraota.tools.CliHelper
import io.github.n3tk0.loraota.tools.ManualRoute
import io.github.n3tk0.loraota.tools.RescueCheck
import io.github.n3tk0.loraota.tools.ManualRoutes
import io.github.n3tk0.loraota.tools.ReturnPath
import io.github.n3tk0.loraota.ble.NoAnswerError
import kotlinx.coroutines.CompletableDeferred
import io.github.n3tk0.loraota.tools.DiagnosticReport
import io.github.n3tk0.loraota.tools.FilterConfig
import io.github.n3tk0.loraota.tools.FilterList
import io.github.n3tk0.loraota.tools.NeighborEntry
import io.github.n3tk0.loraota.tools.NeighborsNamesParser
import io.github.n3tk0.loraota.tools.PathNameResolver
import io.github.n3tk0.loraota.tools.RepeaterFilter
import io.github.n3tk0.loraota.tools.NeighborsParser
import io.github.n3tk0.loraota.ota.RepeaterNeighbors
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.NonCancellable
import kotlinx.coroutines.async
import kotlinx.coroutines.cancelAndJoin
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeoutOrNull
import kotlinx.coroutines.sync.withLock

enum class Step { COMPANION, REPEATER, UPDATE, FLASH, BACKUP, HEALTH, QUEUE, SETTINGS, CLI, SWEEP, NEARBY, OFFLINE, DFU }

/** Bottom navigation tabs inside a logged-in repeater (Step.UPDATE). */
enum class RepeaterTab { OVERVIEW, HEALTH, FIRMWARE, TOOLS }

/** What the link card says: the last trace's outcome. */
enum class LinkState { NONE, MEASURING, OK, NO_REPLY, NOT_DIRECT, NO_BUDGET, FAILED }

/** A traced route for the card: [names] are the nodes after us (the repeater last), [route] its links in the same order. */
class LinkRouteView(val names: List<String>, val route: LinkTrace.Route)

/**
 * The login along a set route got no answer, or ([returnPath]) the repeater still answers along an old path with a hop:
 * the dialog waits for [answer] (true: log in with flood).
 */
class FloodAsk(val contact: Contact, val answer: CompletableDeferred<Boolean>, val returnPath: Boolean = false)

/** A trace along a route from the Route sheet: [names] are the nodes after us (the repeater last), [route] its links in the same order. */
class RouteTraceView(val state: LinkState, val names: List<String>, val route: LinkTrace.Route?, val tracedHopsHex: String? = null)

/** A known repeater that can be a hop: its name and full public key (hex). */
class HopChoice(val name: String, val keyHex: String)

/** One line in the interactive CLI console transcript (durationMs set on replies to show link RTT). */
enum class CliLineKind { COMMAND, REPLY, INFO, ERROR, SESSION }
data class CliLine(val timeMs: Long, val text: String, val kind: CliLineKind, val durationMs: Long? = null)

/** Status of one repeater inside a batch Health Sweep. */
enum class SweepStatus { PENDING, RUNNING, OK, WARN, DANGER, FAILED }
data class SweepEntry(
    val key: String,
    val name: String,
    val status: SweepStatus = SweepStatus.PENDING,
    val detail: String = "",
    val batteryText: String = "",
    val warnings: List<HealthWarning> = emptyList(),
    /** the battery percent (the repeater's own, else from the volts by the chemistry), for the colour of the chip */
    val batteryPercent: Int? = null,
)

/** What the flash screen writes: the repeater the app is logged in to, or the companion itself. */
enum class FlashTarget { REPEATER, COMPANION }

/** A file to flash: a DFU .zip (nRF52, Bluetooth) or an app image .bin (ESP32, Wi-Fi); [env] null: from a file. */
class FlashImage(val name: String, val data: ByteArray, val env: String?, val version: String = "",
                 val uf2Start: Int? = null,   // made from a .uf2: where its application starts (the SoftDevice it needs)
                 val release: FirmwareFile? = null) {   // from a release or a build: its board name and description
    val isZip get() = name.endsWith(".zip", ignoreCase = true)
    /** For people: "Xiao nrf52 repeater v1.3.0" (a file: its name). */
    val label get() = if (env == null) name else "${env.replace('_', ' ')} $version".trim()
}

/** The 'are you sure' before a flash: where it goes and what did not check out. */
class FlashPlan(val image: FlashImage, val device: String, val address: String?, val warnings: List<String>,
                val name: String = device,   // the plain Bluetooth name, for the DFU library
                val fromLora: Boolean = true,   // put into DFU mode by `start ota` (a Cancel restarts it); false: found waiting
                val stockBootloader: Boolean = false)   // a broken write leaves it for USB only: link to our bootloader

/** Where the firmware to write comes from: a release (or a build made before), a new build, a file. */
enum class Source { RELEASES, BUILD, FILE }

/** A firmware image the user has: from a release or from a file. */
class Image(val name: String, val data: ByteArray, val env: String? = null) {
    val sha: String = hex(DetoolsPatch.sha256(data))
}

private const val OTA_CHECK_MS = 15_000L

/** The box the group APK does not show: its builds would pile up as pre-releases of the repository. */
const val GROUP_HIDDEN = "release"

@SuppressLint("MissingPermission")
class AppViewModel(app: Application) : AndroidViewModel(app) {
    private val ctx: Context get() = getApplication()
    private fun str(res: Int, vararg args: Any): String = Lang.wrap(ctx).getString(res, *args)
    private val link = CompanionLink(app)
    private val companion = CompanionRadio(link)

    var step by mutableStateOf(Step.COMPANION)
    var busy by mutableStateOf(false)
    var message by mutableStateOf("")
    var messageIsError by mutableStateOf(false)
    var working by mutableStateOf("")   // what a long step does now, under the progress bar
    var backupProgress by mutableStateOf<Pair<Int, Int>?>(null)   // the backup step of an update: requests done, of all
    val log = mutableStateListOf<String>()

    // companion
    val devices = mutableStateListOf<BluetoothDevice>()
    val deviceRssi = mutableStateMapOf<String, Int>()
    private val companionPrefs get() = ctx.getSharedPreferences("companion", Context.MODE_PRIVATE)
    var lastCompanionAddress by mutableStateOf(companionPrefs.getString("address", null))
    var lastCompanionName by mutableStateOf(companionPrefs.getString("name", null))
    var scanning by mutableStateOf(false)
    /** A scan ran to its end (not cut short): only then "no companions found" is a finding, not the state before the first search. */
    var scanFinished by mutableStateOf(false)
    var companionName by mutableStateOf("")
    /** The companion's `ota status` at connect (our nRF52 firmware with rollback); null: it did not say. */
    var otaStatus by mutableStateOf<io.github.n3tk0.loraota.flash.OtaStatus?>(null)
    var companionOta by mutableStateOf(true)   // our companion firmware: it can go to the side channel
    var companionFsk by mutableStateOf(false)  // and its radio can run it in GFSK / SF5-6 (`tempradio caps`)
    var companionData6 by mutableStateOf(false) // and it takes CMD_SEND_OTA_DATA (`tempradio caps` "data6"): 160 B pieces
    // stock companion firmware: the app moves it to the side channel with the standard radio command (no auto return)
    var companionStockSide by mutableStateOf(false)
    /** The companion can take part in a LoRa update (ours with `tempradio`, or stock with [companionStockSide]). */
    val companionCanOta get() = companionOta || companionStockSide
    private val savedRadios by lazy { SavedRadios(ctx.getSharedPreferences("stock_side_radio", Context.MODE_PRIVATE)) }
    var radioRestored by mutableStateOf(false)   // a stock companion left on the side channel was put back at connect

    // repeater
    val repeaters = mutableStateListOf<Contact>()
    var repeater by mutableStateOf<Contact?>(null)
    var info by mutableStateOf<OtaProtocol.Info?>(null)   // null: the repeater has no LoRa OTA (stock firmware)
    var status by mutableStateOf<RepeaterStatus?>(null)
    /** The battery from a current sensor (INA219) in the repeater's telemetry; null without one. */
    var sensorBattery by mutableStateOf<io.github.n3tk0.loraota.ota.RepeaterTelemetry.Battery?>(null)
    var routeHops by mutableStateOf<Int?>(null)   // hops on the route the login learned; null: none learned
    val direct get() = routeHops == 0   // only then the update can go

    // ---- the repeater over Bluetooth, when the phone is next to it (`start ble`, our firmware) ----

    /** The repeater's requests, console and update go over Bluetooth now. */
    var bleActive by mutableStateOf(false)
    /** Why the last try did not give a link (shown small under the link card); null: none tried / it worked. */
    var bleNote by mutableStateOf<String?>(null)

    private fun closeBle(sayStop: Boolean) {
        val b = companion.bleRoute ?: return
        companion.bleRoute = null
        bleActive = false
        if (sayStop && b.alive) {
            // the window would close by itself in 10 min; this saves the repeater's battery now
            viewModelScope.launch { runCatching { withTimeoutOrNull(2_000) { b.cli("stop ble") } }; b.close() }
        } else b.close()
    }

    /**
     * Opens the repeater's Bluetooth with `start ble` over LoRa and connects when the phone is near (our firmware,
     * no hop, a companion that hands over console replies); otherwise everything stays on LoRa. Silent: a stock
     * repeater just answers that it does not know the command.
     */
    private suspend fun tryBle(r: Contact, manual: Boolean = false) {
        closeBle(sayStop = false)
        bleNote = null
        if (routeHops != 0 && !manual) return
        if (canReadRepeater == null) canReadRepeater = probeCanReadRepeater()
        if (canReadRepeater != true) {
            if (manual) bleNote = str(R.string.ble_note_stock_companion)
            return
        }
        val adapter = (ctx.getSystemService(Context.BLUETOOTH_SERVICE) as android.bluetooth.BluetoothManager).adapter
        if (adapter == null || !adapter.isEnabled) return
        working = str(R.string.working_ble)
        val reply = try {
            RepeaterBackup.ask(companion, r, "start ble")
        } finally {
            withContext(NonCancellable) { runCatching { companion.captureCli(0) } }
        }
        val opened = reply?.let { io.github.n3tk0.loraota.ble.RepeaterBleFrames.parseOpened(it) }
        if (opened == null) {
            if (manual) bleNote = str(if (reply == null) R.string.health_no_answer else R.string.ble_note_not_ours)
            return
        }
        val b = io.github.n3tk0.loraota.ble.RepeaterBleLink(ctx, opened.address, r.publicKey)
        try {
            b.connect(opened.code, scanMs = if (manual) 8_000 else 5_000)
        } catch (e: io.github.n3tk0.loraota.ble.RepeaterBleFailed) {
            b.close()
            bleNote = str(R.string.ble_note_far, e.message ?: "")
            // nobody near: close the window again over LoRa, no Bluetooth left open for 10 min
            runCatching { companion.sendRemoteCli(r, "stop ble") }
            return
        }
        b.onLost = {
            viewModelScope.launch {
                if (companion.bleRoute === b) {
                    companion.bleRoute = null
                    bleActive = false
                    bleNote = if (b.updated) "" else str(R.string.ble_note_lost)
                }
            }
        }
        companion.bleRoute = b
        bleActive = true
    }

    /** 'Connect over Bluetooth' on the overview. */
    fun connectBle() = work {
        val r = repeater ?: return@work
        tryBle(r, manual = true)
    }
    var otaChecked by mutableStateOf(false)   // the OTA check got to its end (an answer or none)
    /** No OTA answer, but the phone has seen our firmware on it: the answer got lost, it is not a stock one. */
    val otaKnownOurs get() = otaKnownOursKey != null && otaKnownOursKey == repeater?.let { hex(it.publicKey) }
    private var otaKnownOursKey by mutableStateOf<String?>(null)   // the repeater it is about: never said of another one
    var otaTried by mutableStateOf(false)     // it was started once for this login (a failed one is not repeated by itself)
    /** The firmware label of this repeater's last backup: the Overview shows it until the OTA check says it live. */
    var backupFirmware by mutableStateOf<Pair<String, Long>?>(null)
    /** The app paused or stopped a LoRa update on this repeater and the repeater may still keep it. */
    var pausedUpdate by mutableStateOf(false)

    // the link to the repeater, measured with a trace (both directions, in dB SNR)
    var linkOut by mutableStateOf<Double?>(null)    // what the repeater hears of us
    var linkIn by mutableStateOf<Double?>(null)     // what we hear of the repeater
    var linkState by mutableStateOf(LinkState.NONE)
    /** With hops on the route: each link of the traced route, both ways ([linkOut] / [linkIn] are the weakest of them). */
    var linkRoute by mutableStateOf<LinkRouteView?>(null)
    /** A one-hop check straight to the repeater, whatever the route is (null readings: nothing came back). */
    var directState by mutableStateOf(LinkState.NONE)
    var directOut by mutableStateOf<Double?>(null)
    var directIn by mutableStateOf<Double?>(null)
    var linkTime by mutableStateOf(0L)
    var linkSamples by mutableStateOf<List<LinkSample>>(emptyList())
    var following by mutableStateOf(false)
    /** The signal card on the overview shows only its bars row until opened; kept for the session. */
    var linkCardExpanded by mutableStateOf(false)
    var followLeft by mutableStateOf(0)             // traces left of the two minutes
    private val linkFollow = LinkFollow()
    private var followJob: Job? = null

    // firmware
    var releases by mutableStateOf<List<FirmwareFile>>(emptyList())
    var oldImage by mutableStateOf<Image?>(null)
    var newImage by mutableStateOf<Image?>(null)
    var patch by mutableStateOf<ByteArray?>(null)
    var repo by mutableStateOf(Releases.DEFAULT_REPO)
    var loraSource by mutableStateOf(Source.RELEASES)
    var flashSource by mutableStateOf(Source.RELEASES)
    var builds by mutableStateOf(Releases.builds(app.filesDir))   // made by the app's builds, kept on the phone
    var upstream by mutableStateOf<List<FirmwareFile>>(emptyList())   // stock MeshCore releases (flash only)
    /** Firmware found in releases after the first page of the list (what the repeater runs), kept on the phone. */
    var olderFound by mutableStateOf(Releases.olderCached(Releases.DEFAULT_REPO, app.filesDir))
    /** The repeater's running image is in no release (all pages looked through) and no build of the app. */
    var runningUnknown by mutableStateOf(false)
    /** The search for the running image ended early (page cap or a failed fetch): it may still be in a release. */
    var runningNotChecked by mutableStateOf(false)
    /** The page of older releases being read now, 0 when no search runs. */
    var olderPage by mutableStateOf(0)
    var flashUpstream by mutableStateOf(false)

    /** Our releases and the app's builds, the builds first (one file once: a build with `release` is both). */
    val allFirmware: List<FirmwareFile>
        get() = (builds + releases + olderFound).distinctBy { it.env + it.sha256 + it.dfuSha256 }

    // a new build on GitHub ("Build Firmware for Boards")
    private val tokens = TokenStore(app)
    var hasToken by mutableStateOf(tokens.has)
    var groupToken by mutableStateOf(tokens.usesGroup)   // the group APK's own or preserved token: nothing to enter
    var hasOwnToken by mutableStateOf(tokens.hasOwn)
    var hasBuiltInGroupToken by mutableStateOf(tokens.hasBuiltInGroup)
    var hasSavedGroupToken by mutableStateOf(tokens.hasSavedGroup)
    var buildInputs by mutableStateOf<List<WorkflowInput>>(emptyList())
    private var buildInputsRole = ""   // the board list the form shows: repeater or companion
    private var buildFormFor = ""      // the device the board was picked for
    var buildBoard by mutableStateOf("")
    var buildBoardAuto by mutableStateOf(false)   // picked by the app from the device, not by the user
    val buildOptions = mutableStateMapOf<String, Boolean>()
    var buildJob by mutableStateOf<BuildJob?>(null)

    // side channel
    var freqMhz by mutableStateOf("869.470")
    var bwKhz by mutableStateOf("125")
    var sf by mutableStateOf("7")
    var cr by mutableStateOf("5")
    var dutyPercent by mutableStateOf("10")
    var ignoreAirLimit by mutableStateOf(false)   // not kept: each start of the app is back within the limit
    private val budget = AirtimeBudget(0.1)   // the companion's time on air over the last hour

    var sent by mutableStateOf(0)
    var total by mutableStateOf(0)
    var done by mutableStateOf(false)
    var phase by mutableStateOf<Phase?>(null)
    var waitUntil by mutableStateOf(0L)
    var confirmUpdate by mutableStateOf(false)   // the 'are you sure' dialog
    var resumable by mutableStateOf(false)       // the repeater keeps an update cut short: 'Continue'
    private var job: Job? = null

    // flash over Bluetooth (nRF52 DFU) or Wi-Fi (ESP32)
    var flashTarget by mutableStateOf(FlashTarget.REPEATER)
    var flashImage by mutableStateOf<FlashImage?>(null)
    var flashPlan by mutableStateOf<FlashPlan?>(null)
    var flashPercent by mutableStateOf(-1)   // -1: not writing
    /** The bootloader may copy the running app to QSPI before it advertises (up to ~15 s): the screen says so. */
    var flashSavingBackup by mutableStateOf(false)

    /** A LoRa update, a flash or a build running: the screen stays on (MainActivity). */
    val keepScreenOn get() = phase != null || flashPercent >= 0 || buildJob?.finished == false
    var flashDone by mutableStateOf(false)
    /** The DFU library's steps of the last Bluetooth flash, seconds from its start first: kept after a failure. */
    var flashLog by mutableStateOf<List<String>>(emptyList())
    /**
     * The Bluetooth flash that broke off: its device may wait in DFU mode (OTAFIX bootloader), 'Try again' goes there.
     * Kept on the phone (the image too), so it is still offered after the app was closed.
     */
    var flashRetry by mutableStateOf<FlashPlan?>(null)
        private set

    private val retryPrefs get() = ctx.getSharedPreferences("flash_retry", Context.MODE_PRIVATE)
    /** Bluetooth address -> the build env last written there: picks it again on the DFU screen. */
    private val flashedPrefs get() = ctx.getSharedPreferences("flashed_envs", Context.MODE_PRIVATE)

    private fun rememberFlashed(address: String, env: String) {
        runCatching { flashedPrefs.edit().putString(address.uppercase(), env).apply() }
    }

    /** What was written to [address], or to the app / bootloader address next to it (the bootloader is on + 1). */
    private fun flashedEnv(address: String): String? {
        val a = address.uppercase()
        if (a.length != 17) return null
        val last = a.substring(15).toIntOrNull(16) ?: return null
        val prefs = runCatching { flashedPrefs }.getOrNull() ?: return null
        for (d in listOf(0, -1, 1)) {
            val key = a.substring(0, 15) + "%02X".format(java.util.Locale.US, (last + d) and 0xFF)
            prefs.getString(key, null)?.let { return it }
        }
        return null
    }
    private val retryFile get() = java.io.File(ctx.filesDir, "flash_retry.img")

    private fun keepRetry(p: FlashPlan?) {
        flashRetry = p
        viewModelScope.launch(Dispatchers.IO) {
            runCatching {
                if (p == null) {
                    retryFile.delete()
                    retryPrefs.edit().clear().apply()
                } else {
                    retryFile.writeBytes(p.image.data)
                    retryPrefs.edit().putString("device", p.device).putString("address", p.address).putString("name", p.name)
                        .putString("image", p.image.name).putString("env", p.image.env).putString("version", p.image.version)
                        .putLong("at", System.currentTimeMillis()).apply()
                }
            }
        }
    }

    /** The broken flash kept from an earlier run of the app; dropped after 30 days. */
    private fun loadRetry() = viewModelScope.launch(Dispatchers.IO) {
        runCatching {
            val pr = retryPrefs
            val address = pr.getString("address", null) ?: return@runCatching
            if (System.currentTimeMillis() - pr.getLong("at", 0) > 30L * 24 * 3600 * 1000 || !retryFile.exists()) {
                keepRetry(null)
                return@runCatching
            }
            val img = FlashImage(pr.getString("image", "flash.zip") ?: "flash.zip", retryFile.readBytes(), pr.getString("env", null),
                pr.getString("version", "") ?: "")
            val device = pr.getString("device", address) ?: address
            val plan = FlashPlan(img, device, address, emptyList(), pr.getString("name", device) ?: device, fromLora = false)
            withContext(Dispatchers.Main) { if (flashRetry == null) flashRetry = plan }
        }
    }

    /** 'Forget' on the card of a broken flash. */
    fun forgetRetry() = keepRetry(null)

    /** The card on the start screen: opens the flash screen with that image, its 'Try again' goes to the device. */
    fun openRetryFlash() {
        val p = flashRetry ?: return
        dfuTarget = null
        flashReturn = step
        flashStandalone = true
        flashTarget = FlashTarget.COMPANION
        flashSource = Source.FILE
        flashPlan = null
        flashPercent = -1
        flashDone = false
        flashImage = p.image
        step = Step.FLASH
    }
    /** Devices found waiting in Bluetooth DFU mode ('Find devices in DFU'), the strongest first. */
    val dfuDevices = mutableStateListOf<io.github.n3tk0.loraota.flash.DfuDevice>()
    var dfuScanned by mutableStateOf(false)
    /** The device picked on the Bluetooth DFU screen (⋮ menu): the flash screen then writes there, no LoRa, no scan. */
    var dfuTarget by mutableStateOf<io.github.n3tk0.loraota.flash.DfuDevice?>(null)
    /** What the firmware list offers for [dfuTarget]: its name says the board, not whether it is a repeater. */
    var dfuRole by mutableStateOf(Role.REPEATER)
        private set
    private var dfuReturn = Step.COMPANION
    var loginSheet by mutableStateOf<Contact?>(null)   // the repeater whose login sheet is open
    // zero-hop nearby repeater discovery (CMD_SEND_CONTROL_DATA / DISCOVER_REQ)
    val nearbyRepeaters = mutableStateListOf<NodeDiscover.DiscoveredRepeater>()
    var nearbyListening by mutableStateOf(false)
    var nearbySearched by mutableStateOf(false)
    var nearbySecondsLeft by mutableStateOf(0)
    var nearbyError by mutableStateOf("")
    var nearbyAddingKey by mutableStateOf<String?>(null)
    var nearbyNaming by mutableStateOf(false)   // asking the found repeaters for their names
    /**
     * Repeaters added from the nearby screen, by key: a companion that answered a name request keeps
     * the key in a hidden temporary slot and a stock one lists it only after a restart, so the list
     * keeps them until the companion lists them itself.
     */
    private val nearbyAdded = HashMap<String, Contact>()
    var firmwareTab by mutableStateOf(0)   // the repeater's firmware: 0 over LoRa, 1 over Bluetooth / Wi-Fi
    var companionModel by mutableStateOf("")
    var companionVersion by mutableStateOf("")
    private var companionDevice: BluetoothDevice? = null
    val hasCompanionConnection: Boolean get() = companionDevice != null
    /** Offline flash of another device while a companion stays connected: flashCheck/flashBle ignore the companion. */
    private var flashStandalone by mutableStateOf(false)
    val isStandaloneFlash: Boolean get() = flashStandalone
    /** What the flash screen calls the device: the companion, or (another device) the plan's name / the board. */
    val flashDeviceName: String
        get() = if (flashStandalone) flashPlan?.name?.takeIf { it.isNotEmpty() } ?: dfuTarget?.name
            ?: flashImage?.env?.replace('_', ' ') ?: ""
        else companionName.ifEmpty { flashImage?.env?.replace('_', ' ') ?: "" }
    private val flashCompanionDevice: BluetoothDevice? get() = if (flashStandalone) null else companionDevice
    private var flashingCompanion = false   // its link drops on purpose

    // backups of the settings (the companion's or the repeater's), kept on the phone
    private val backupStore = BackupStore(app)
    /** The last read of each repeater's settings: a restore and the settings editor use it for 30 minutes. */
    private val settingsCache = SettingsCache()
    /** Minutes since the settings a restore compares with were read; null: they were read just now. */
    var restoreCachedMin by mutableStateOf<Int?>(null)
    /** The same for the settings editor. */
    var settingsCachedMin by mutableStateOf<Int?>(null)
    var backupKind by mutableStateOf(DeviceKind.COMPANION)   // whose backups the backup screen shows
    var backups by mutableStateOf<List<Backup>>(emptyList())
    var canReadRepeater by mutableStateOf<Boolean?>(null)   // false: a stock companion cannot read its console
    var restoreFrom by mutableStateOf<Backup?>(null)        // the backup whose differences are shown
    var restoreRows by mutableStateOf<List<DiffRow>>(emptyList())
    val restoreChecked = mutableStateMapOf<String, Boolean>()
    var importText by mutableStateOf<String?>(null)         // an encrypted file: asks for its password
    var importPassword by mutableStateOf("")
    var exportingBackup by mutableStateOf<Backup?>(null)
    var exportPassword by mutableStateOf("")
    var updateBackupNote by mutableStateOf<String?>(null)   // in the update's 'are you sure': no backup, and why
    private var backupReturn = Step.REPEATER
    private var scanJob: Job? = null

    // settings & app self-update
    private var settingsReturn = Step.COMPANION
    var autoUpdateCheck by mutableStateOf(AppPrefs.autoUpdateCheck(app))
    var checkingAppUpdate by mutableStateOf(false)
    var appUpdateChecked by mutableStateOf(false)
    var latestAppRelease by mutableStateOf<AppRelease?>(null)
    var availableUpdate by mutableStateOf<AppRelease?>(null)
    var updateBannerDismissed by mutableStateOf(false)
    var appUpdateError by mutableStateOf<String?>(null)
    var appUpdateDownloading by mutableStateOf(false)
    var appUpdateProgress by mutableStateOf(0)
    var downloadedApk by mutableStateOf<java.io.File?>(null)
    var cacheFileCount by mutableStateOf(0)
    var cacheBytes by mutableStateOf(0L)
    // BLE auto-reconnect
    var reconnecting by mutableStateOf(false)
    var reconnectAttempt by mutableStateOf(0)
    private var reconnectJob: Job? = null
    private var disconnectingIntentionally = false

    // repeater 4-tab navigation & modular tools/fleet state holders
    var repeaterTab by mutableStateOf(RepeaterTab.OVERVIEW)
    private var repeaterHealthLoadedFor: String? = null
    var cliKind by mutableStateOf(DeviceKind.REPEATER)
    private var cliReturn = Step.REPEATER
    private var offlineReturn = Step.COMPANION
    private val allContactsByKey = HashMap<String, String>()
    private val repeaterContactsByKey = HashMap<String, String>()
    private val nonChatContactsByKey = HashMap<String, String>()

    val toolsState = RepeaterToolsState(app)
    val fleetState = FleetToolsState(app)

    val repeaterCliLog get() = toolsState.repeaterCliLog
    val companionCliLog get() = toolsState.companionCliLog
    fun cliHistory(isCompanion: Boolean) = toolsState.cliHistory(isCompanion)
    val customCliSnippets get() = toolsState.customCliSnippets
    val neighbors get() = toolsState.neighbors
    val neighborsLoaded get() = toolsState.neighborsLoaded
    val neighborsError get() = toolsState.neighborsError
    val neighborsTotal get() = toolsState.neighborsTotal
    val lastClockReply get() = toolsState.lastClockReply
    var needsRelogin: Boolean
        get() = toolsState.needsRelogin
        set(v) { toolsState.needsRelogin = v }
    val repeaterSettings get() = toolsState.settings
    val repeaterSettingsDraft get() = toolsState.settingsDraft
    val repeaterSettingsLoaded get() = toolsState.settingsLoaded
    val repeaterSettingsProgress get() = toolsState.settingsProgress
    val configProfiles get() = toolsState.configProfiles
    val pingSamples get() = toolsState.pingSamples
    val pingRunning get() = toolsState.pingRunning

    val pinnedKeys get() = fleetState.pinnedKeys
    val fleetHealth get() = fleetState.fleetHealth
    val knownDeviceNames get() = fleetState.knownDeviceNames
    val observedNeighbors get() = fleetState.observedNeighbors
    val sweepPicked get() = fleetState.sweepPicked
    val sweepEntries get() = fleetState.sweepEntries
    val sweepRunning get() = fleetState.sweepRunning
    val sweepFinished get() = fleetState.sweepFinished
    var sweepSyncClock: Boolean
        get() = fleetState.sweepSyncClock
        set(v) { fleetState.sweepSyncClock = v }
    val offlineHealth get() = fleetState.offlineHealth
    val offlineBackups get() = fleetState.offlineBackups
    val offlineFirmwares get() = fleetState.offlineFirmwares
    val offlineLoading get() = fleetState.offlineLoading
    val offlineBuildRole get() = fleetState.offlineBuildRole
    var exportingFirmware: Pair<FirmwareFile, Boolean>?
        get() = fleetState.exportingFirmware
        set(v) { fleetState.exportingFirmware = v }
    var workspaceArchivePassword: String
        get() = fleetState.workspaceArchivePassword
        set(v) { fleetState.workspaceArchivePassword = v }
    var pendingWorkspaceImportJson: String?
        get() = fleetState.pendingWorkspaceImportJson
        set(v) { fleetState.pendingWorkspaceImportJson = v }
    val fieldPrepProgress get() = fleetState.fieldPrepProgress
    val fieldPrepCandidates get() = fleetState.fieldPrepCandidates
    val fieldPrepPicked get() = fleetState.fieldPrepPicked
    val fieldPrepAlreadyCached get() = fleetState.fieldPrepAlreadyCached
    var showFieldPrepDialog: Boolean
        get() = fleetState.showFieldPrepDialog
        set(v) { fleetState.showFieldPrepDialog = v }
    val mapDirectoryCount get() = fleetState.mapDirectory.size
    val mapDirectoryUpdatedAt get() = fleetState.mapDirectory.updatedAtMs
    val mapDirectorySyncing get() = fleetState.mapDirectorySyncing
    private var mapDirectoryTouched = false

    /** One-shot APK ready to hand to Android's package installer using the live Activity Context. */
    var pendingInstallApk by mutableStateOf<java.io.File?>(null)
        private set

    fun consumePendingInstallApk() {
        pendingInstallApk = null
    }

    /** Survives configuration changes while the system CSV file picker is open. */
    var pendingCsvExport: Pair<HistorySeries, String>? = null

    /** Guards against concurrent onDisconnect coroutines during job.join() / cancelAndJoin(). */
    private var handlingDisconnect = false

    // ---- a Wio Tracker L2 Pro: it updates repeaters by itself, this phone prepares or downloads for it ----

    /** A small map for it, over Wi-Fi. */
    val mapArea by lazy {
        MapAreaController(ctx, viewModelScope, { id, args -> str(id, *args) }) { on, text ->
            areaText = if (on) text else null
            if (phase == null && !busy && l2Job?.isActive != true) endService() else serviceLater = true   // whoever works now does it at the end
        }
    }
    private var areaText: String? = null
    private var serviceLater = false

    /** The notification is not needed by the work that ends: the map area may still need it. */
    private fun endService() {
        serviceLater = false
        val t = areaText
        if (t != null) OtaService.start(ctx, str(R.string.area_title), t) else OtaService.stop(ctx)
    }

    /** The connected companion is an L2 Pro whose interface takes prepared updates. */
    var l2pro by mutableStateOf(false)
        private set

    /** What is under way for it, for the card ("" = nothing), and its thousandths. */
    var l2Note by mutableStateOf("")
        private set
    var l2Progress by mutableStateOf(0)
        private set
    var l2SheetOpen by mutableStateOf(false)

    private var l2Wish: io.github.n3tk0.loraota.ota.L2Wish? = null
    private var l2Job: Job? = null
    private val l2Upload = kotlinx.coroutines.sync.Mutex()   // the device takes one file at a time
    // a frame that went is waited for even when the work is stopped: its answer must not reach the next one
    private val l2Link get() = io.github.n3tk0.loraota.ota.L2Link(companion.uiFrameMax) {
        kotlin.coroutines.coroutineContext.ensureActive()
        withContext(kotlinx.coroutines.NonCancellable) { companion.uiFrame(it) }
    }

    /** After every connection: is it one, and did it want something while the phone was away? */
    private suspend fun checkL2() {
        val l2 = l2Link
        l2pro = try {
            l2.known()
        } catch (e: CancellationException) {
            throw e
        } catch (_: Exception) {
            false
        }
        if (l2pro) runCatching { l2.poll() }.onFailure { if (it is CancellationException) throw it }.getOrNull()?.let { serveL2(it) }
    }

    /** The device asks for a firmware (or, [w] null, does not want it any more). */
    private fun serveL2(w: io.github.n3tk0.loraota.ota.L2Wish?) {
        if (w != null && w.same(l2Wish) && l2Job?.isActive == true) return
        l2Job?.cancel()
        l2Wish = w
        if (w == null) return
        l2Job = viewModelScope.launch {
            val L = io.github.n3tk0.loraota.ota.L2Link
            val l2 = l2Link
            // an update of this app's own has the notification already
            val own = phase == null && !busy
            if (own) OtaService.start(ctx, str(R.string.l2_notif), w.name)
            l2Note = str(R.string.l2_serving, w.name)
            l2Progress = 0
            try {
                kotlinx.coroutines.coroutineScope {
                    // the device gives up when it hears nothing for a minute
                    val alive = launch {
                        while (true) {
                            if (!l2.progress(l2Progress)) this@coroutineScope.coroutineContext[Job]?.cancel()
                            delay(4_000)
                        }
                    }
                    val why = try {
                        answerL2(l2, w) { alive.cancelAndJoin() }
                    } catch (e: java.io.IOException) {
                        L.NO_INTERNET
                    }
                    alive.cancelAndJoin()
                    if (why >= 0) l2.fail(why)
                }
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) {
                runCatching { l2.fail(L.NO_OTHER) }
            } finally {
                if (l2Job === coroutineContext[Job]) {   // else a newer wish has them
                    l2Note = ""
                    if ((own || serviceLater) && phase == null && !busy) endService()
                }
            }
        }
    }

    /** -1: it has what it wanted; else why not (L2Link.NO_...). [quiet] ends the reports before the file goes. */
    private suspend fun answerL2(l2: io.github.n3tk0.loraota.ota.L2Link, w: io.github.n3tk0.loraota.ota.L2Wish, quiet: suspend () -> Unit): Int {
        val L = io.github.n3tk0.loraota.ota.L2Link
        if (releases.isEmpty() || Releases.isStale(releasesLoadedAt)) loadReleases().join()
        val offline = releasesError != null
        val running = allFirmware.firstOrNull { it.hasLoraOta && it.sha256.equals(w.sha, ignoreCase = true) }
            ?: (if (offline) return L.NO_INTERNET else findOlderL2(w.sha)) ?: return L.NOT_OURS
        if (w.list) {
            val tags = io.github.n3tk0.loraota.ota.L2Choice.versions(running, releases).map { it.release }
            quiet()
            l2.versions(tags.take(40))
            return -1
        }
        val target = io.github.n3tk0.loraota.ota.L2Choice.target(w, running, releases) ?: return if (offline) L.NO_INTERNET else L.NO_VERSION
        if (target.sha256.equals(running.sha256, ignoreCase = true)) return L.NEWEST
        val file = packageL2(w.key, w.name, running, target) { l2Progress = it }
        l2Upload.withLock {
            quiet()
            l2.upload(file) { l2Progress = (it * 1000L / file.size).toInt() }
        }
        return -1
    }

    /** The file with this checksum in the releases that are not in the list any more. */
    private suspend fun findOlderL2(sha: String): FirmwareFile? =
        (withContext(Dispatchers.IO) { Releases.findOlder(repo, sha, ctx.filesDir) } as? Releases.SearchResult.Found)?.file?.also { addOlderFound(it) }

    private suspend fun packageL2(key: ByteArray, name: String, running: FirmwareFile, target: FirmwareFile, at: (Int) -> Unit): ByteArray {
        at(100)
        val new = withContext(Dispatchers.IO) { Releases.download(target, ctx.filesDir) }
        at(450)
        val old = withContext(Dispatchers.IO) { Releases.download(running, ctx.filesDir) }
        at(800)
        val p = withContext(Dispatchers.Default) { DeltaGenerator.create(old, new) }
        at(1000)
        val c = io.github.n3tk0.loraota.ota.L2Choice
        val platform = if (Releases.isEsp32Image(new)) OtaProtocol.PLATFORM_ESP32 else OtaProtocol.PLATFORM_NRF52
        return io.github.n3tk0.loraota.ota.L2Package.build(key, name, platform, old, new, p, running.env, c.label(running), c.label(target),
            System.currentTimeMillis() / 1000)
    }

    /** Prepared for later, with no internet there: the newest version for each of [updates], kept in the device. */
    fun prepareL2(updates: List<io.github.n3tk0.loraota.tools.RepeaterUpdate>) = work {
        l2SheetOpen = false
        val l2 = l2Link
        var done = 0
        val left = ArrayList<String>()
        OtaService.start(ctx, str(R.string.l2_notif), "")
        try {
            for (u in updates) {
                working = str(R.string.l2_preparing, u.name)
                try {
                    val run = runningAll()[u.key]
                    val running = run?.let { io.github.n3tk0.loraota.tools.RepeaterUpdates.fileOf(it, allFirmware) }
                        ?: run?.sha?.ifEmpty { null }?.let { findOlderL2(it) }
                    if (running == null) {
                        left.add(str(R.string.l2_unknown, u.name))
                        continue
                    }
                    val key = ByteArray(6) { u.key.substring(2 * it, 2 * it + 2).toInt(16).toByte() }
                    val file = packageL2(key, u.name, running, u.target) { }
                    working = str(R.string.l2_sending, u.name, (file.size + 1023) / 1024)
                    l2Upload.withLock { l2.upload(file) }
                    done++
                } catch (e: java.io.IOException) {
                    left.add(str(R.string.l2_failed, u.name, e.message ?: ""))
                } catch (e: io.github.n3tk0.loraota.ota.L2Error) {
                    left.add(str(R.string.l2_failed, u.name, str(if (e.status == io.github.n3tk0.loraota.ota.L2Link.SPACE) R.string.l2_no_space else R.string.l2_refused)))
                }
            }
        } finally {
            endService()
        }
        message = (listOfNotNull(if (done > 0) str(R.string.l2_done, done) else null) + left).joinToString("\n")
        messageIsError = done == 0
    }

    private fun clearDeviceSession() {
        l2pro = false
        l2SheetOpen = false
        l2Job?.cancel()
        l2Wish = null
        l2Note = ""
        stopFollow()
        settingsCache.clear()
        resetLink()
        companionDevice = null
        companionName = ""
        companionModel = ""
        companionVersion = ""
        companionOta = false
        otaStatus = null
        companionFsk = false
        companionData6 = false
        companionStockSide = false
        radioRestored = false
        canReadRepeater = null
        closeBle(sayStop = false)
        bleNote = null
        repeater = null
        info = null
        status = null
        sensorBattery = null
        otaChecked = false
        otaTried = false
        backupFirmware = null
        pausedUpdate = false
        oldImage = null
        newImage = null
        patch = null
        flashImage = null
        repeaterHealthLoadedFor = null
        repeaters.clear()   // that companion's contacts: nothing may act on them without it
        allContactsByKey.clear()
        repeaterContactsByKey.clear()
        nonChatContactsByKey.clear()
        peopleContacts.clear()
        nearbyRepeaters.clear()
        nearbyListening = false
        nearbySearched = false
        nearbySecondsLeft = 0
        nearbyError = ""
        nearbyAddingKey = null
        nearbyNaming = false
        nearbyAdded.clear()
        profileBatchAsk = false
        if (profileBatchCurrent == null) profileBatchOpen = false   // a running batch shows its own end first
    }

    private fun finishDisconnect(flashMsg: String?) {
        reconnecting = false
        reconnectAttempt = 0
        patchJob?.cancel()
        calculatingPatch = false
        confirmUpdate = false
        flashPlan = null
        queueAsk = false
        loginSheet = null
        clearRouteUiState()
        fleetState.sweepRunning = false
        clearDeviceSession()
        message = if (flashMsg != null) "$flashMsg · ${str(R.string.msg_disconnected)}" else str(R.string.msg_disconnected)
        messageIsError = true
        when (step) {
            Step.SETTINGS -> settingsReturn = Step.COMPANION
            Step.OFFLINE -> offlineReturn = Step.COMPANION
            Step.DFU -> dfuReturn = Step.COMPANION   // the DFU screen needs no companion
            // writing to a device picked on the DFU screen needs no companion either
            Step.FLASH -> if (dfuTarget != null) dfuReturn = Step.COMPANION else step = Step.COMPANION
            else -> step = Step.COMPANION
        }
    }

    fun cancelReconnect() {
        reconnectJob?.cancel()
        reconnectJob = null
        if (reconnecting) finishDisconnect(null)
    }

    init {
        loadRetry()
        // transcripts of repeaters unused for 90 days, and the unused global "repeater" history key
        viewModelScope.launch(Dispatchers.IO) { runCatching { toolsState.cleanupOldCli() } }
        BuildWatcher.resume(app)
        viewModelScope.launch {
            val cached = withContext(Dispatchers.IO) {
                io.github.n3tk0.loraota.tools.MapDirectory.loadCache(ctx.filesDir)
            }
            if (!mapDirectoryTouched && fleetState.mapDirectory.size == 0 && !fleetState.mapDirectorySyncing && cached.size > 0) {
                fleetState.mapDirectory = cached
                refreshLoadedNeighborNames()
            }
        }
        viewModelScope.launch {
            AppUpdater.installResults.collect { r ->
                if (!r.success) appUpdateError = r.message ?: ""
            }
        }
        viewModelScope.launch {
            BuildWatcher.state.collect { j ->
                val before = buildJob
                buildJob = j
                if (j?.finished == true && before != null && !before.finished) {
                    buildFinished(j)
                } else if (j?.finished == true) {
                    builds = withContext(Dispatchers.IO) { Releases.builds(ctx.filesDir) }
                }
            }
        }
        if (autoUpdateCheck && System.currentTimeMillis() - AppPrefs.lastUpdateCheck(app) > AppUpdater.AUTO_CHECK_INTERVAL_MS) {
            checkAppUpdate(manual = false)
        }
        link.onUiPush = { f -> viewModelScope.launch { serveL2(io.github.n3tk0.loraota.ota.L2Wish.parse(f)) } }
        link.onDisconnect = {
            viewModelScope.launch {
                stopFollow()
                l2Job?.cancel()
                fun isActiveConnection() = step != Step.COMPANION &&
                    !(step == Step.OFFLINE && offlineReturn == Step.COMPANION) &&
                    !(step == Step.SETTINGS && settingsReturn == Step.COMPANION)

                if (!isActiveConnection() || flashingCompanion || disconnectingIntentionally || reconnecting || handlingDisconnect) {
                    return@launch
                }
                handlingDisconnect = true
                stopFollow()
                try {
                    val wasUpdating = phase != null
                    val wasFlashingRepeater = flashPercent >= 0
                    // a repeater's Bluetooth / Wi-Fi flash does not need the companion: let it finish on screen first;
                    // a LoRa update (even while sleeping in WAIT_AIR / PAUSE / RESTART) or other work is cancelled now
                    // (the link is already gone so no ABORT is sent, and resumable is kept below)
                    if (wasFlashingRepeater) job?.join() else job?.cancelAndJoin()
                    // Re-check after suspension in case user intentionally disconnected while we waited
                    if (!isActiveConnection() || disconnectingIntentionally) return@launch
                    if (wasUpdating) {
                        resumable = true
                        markPaused(repeater)
                    }
                    val flashMsg = if (wasFlashingRepeater) message.takeIf { it.isNotEmpty() } else null
                    val dev = companionDevice
                    val btOn = (ctx.getSystemService(Context.BLUETOOTH_SERVICE) as? BluetoothManager)?.adapter?.isEnabled == true
                    if (dev != null && btOn) {
                        reconnecting = true
                        reconnectJob = viewModelScope.launch {
                            var ok = false
                            try {
                                for (attempt in 1..2) {
                                    reconnectAttempt = attempt
                                    delay(if (attempt == 1) 1200L else 2200L)
                                    val connected = try {
                                        link.connect(dev)
                                    } catch (e: CancellationException) {
                                        throw e
                                    } catch (_: Exception) {
                                        false
                                    }
                                    if (connected) {
                                        val started = try {
                                            companion.start()
                                            companionOta = try {
                                                tempRadioReply(companion.cli("tempradio off"))
                                            } catch (e: CancellationException) {
                                                throw e
                                            } catch (_: Exception) {
                                                false
                                            }
                                            probeCompanionFsk()
                                            afterCompanionStart(dev.address)
                                            canReadRepeater = try {
                                                RepeaterBackup.supported(companion)
                                            } catch (e: CancellationException) {
                                                throw e
                                            } catch (_: Exception) {
                                                false
                                            }
                                            true
                                        } catch (e: CancellationException) {
                                            throw e
                                        } catch (_: Exception) {
                                            false
                                        }
                                        if (started) {
                                            ok = true
                                            checkTxOff()
                                            checkOtaStatus()
                                            break
                                        } else {
                                            withContext(NonCancellable) { link.closeAndRefresh() }
                                        }
                                    }
                                }
                            } catch (e: CancellationException) {
                                throw e
                            } finally {
                                reconnectJob = null
                            }
                            if (ok) {
                                reconnecting = false
                                reconnectAttempt = 0
                                message = listOfNotNull(
                                    flashMsg, str(R.string.msg_reconnected),
                                    if (radioRestored) str(R.string.stock_radio_restored) else null,
                                ).joinToString(" · ")
                                messageIsError = false
                            } else {
                                finishDisconnect(flashMsg)
                            }
                        }
                    } else {
                        finishDisconnect(flashMsg)
                    }
                } finally {
                    handlingDisconnect = false
                }
            }
        }
    }

    private fun work(block: suspend () -> Unit) {
        if (diagIo && !busy && !reconnecting) {
            // a console exchange of the diagnose card is on the air: say so, not nothing
            message = str(R.string.busy_try_again)
            messageIsError = false
            return
        }
        if (busy || reconnecting || diagIo) return
        stopFollow()   // a trace is not run beside other work
        busy = true
        message = ""
        messageIsError = false
        job = viewModelScope.launch {
            try {
                block()
            } catch (e: kotlinx.coroutines.CancellationException) {
                message = str(R.string.msg_stopped)
                messageIsError = false
            } catch (e: OtaFailed) {
                message = str(e.res, *e.args.toTypedArray())
                messageIsError = true
            } catch (e: io.github.n3tk0.loraota.ble.TxOffError) {
                message = str(R.string.err_tx_off)
                messageIsError = true
                txOffAsk = true
            } catch (e: io.github.n3tk0.loraota.ble.CompanionError) {
                message = str(R.string.err_companion, e.message ?: "")
                messageIsError = true
            } catch (e: Exception) {
                message = e.message ?: e.toString()
                messageIsError = true
            } finally {
                busy = false
                if (serviceLater && phase == null && l2Job?.isActive != true) endService()
                working = ""
                job = null
            }
        }
    }

    fun stop() {
        stopFollow()
        cancelMapDirectorySync()
        job?.cancel()
    }

    /** A job that Stop (or Back) can end; a disconnect's own clean-up is not one. */
    val canStop get() = busy && job != null

    // ---- companion ----

    private val scanCallback = object : ScanCallback() {
        override fun onScanResult(callbackType: Int, result: ScanResult) {
            val dev = result.device
            val rssi = result.rssi
            viewModelScope.launch(Dispatchers.Main) {
                if (!scanning) return@launch
                deviceRssi[dev.address] = rssi
                if (devices.none { it.address == dev.address }) devices.add(dev)
            }
        }

        override fun onScanFailed(errorCode: Int) {
            viewModelScope.launch(Dispatchers.Main) {
                scanJob?.cancel()
                scanning = false
                message = str(R.string.msg_scan_failed, errorCode)
                messageIsError = true
            }
        }
    }

    /** Called by MainActivity after the user grants Bluetooth / Location permissions. */
    fun onPermissionsGranted() {
        if (step == Step.COMPANION && !busy && !scanning) {
            message = ""
            messageIsError = false
            scan()
        }
    }

    fun scan() {
        val adapter = (ctx.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager).adapter
        val scanner = if (adapter?.isEnabled == true) adapter.bluetoothLeScanner else null
        if (scanner == null) {
            message = str(R.string.msg_bluetooth_off)
            messageIsError = true
            return
        }
        if (scanNeedsLocationPermission(ctx)) {
            message = str(R.string.msg_no_location_permission)
            messageIsError = true
            return
        }
        if (scanNeedsLocation(ctx)) {
            message = str(R.string.msg_location_off)
            messageIsError = true
            return
        }
        scanJob?.cancel()
        runCatching { scanner.stopScan(scanCallback) }
        devices.clear()
        deviceRssi.clear()
        scanFinished = false
        val filter = ScanFilter.Builder().setServiceUuid(ParcelUuid(CompanionLink.SERVICE)).build()
        try {
            scanner.startScan(listOf(filter), ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build(), scanCallback)
        } catch (e: SecurityException) {   // 'Nearby devices' (12+) or Location (7-11) not allowed
            message = str(scanPermissionMessage())
            messageIsError = true
            return
        }
        scanning = true
        scanJob = viewModelScope.launch {
            try {
                delay(10_000)
            } finally {
                runCatching { scanner.stopScan(scanCallback) }
                scanning = false
                if (isActive) scanFinished = true
            }
        }
    }

    fun connectByAddress(address: String) {
        val adapter = (ctx.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager).adapter
        if (adapter == null || !adapter.isEnabled) {
            cancelPendingOpen()
            message = str(R.string.msg_bluetooth_off)
            messageIsError = true
            return
        }
        val dev = devices.firstOrNull { it.address.equals(address, ignoreCase = true) }
            ?: runCatching { adapter.getRemoteDevice(address) }.getOrNull()
            ?: run {
                cancelPendingOpen()
                message = str(R.string.msg_connect_failed)
                messageIsError = true
                return
            }
        connect(dev)
    }

    /** Whether the companion can capture repeater CLI replies; a Stop is not cached as "no". */
    private suspend fun probeCanReadRepeater(): Boolean = try {
        RepeaterBackup.supported(companion)
    } catch (e: CancellationException) {
        throw e
    } catch (e: Exception) {
        false
    }

    fun connect(device: BluetoothDevice) = work {
        try {
            connectInner(device)
        } catch (e: Throwable) {
            cancelPendingOpen()   // "connect and open" must not fire on a later, unrelated connect
            throw e
        }
    }

    private suspend fun connectInner(device: BluetoothDevice) {
        val adapter = (ctx.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager).adapter
        if (adapter == null || !adapter.isEnabled) throw Exception(str(R.string.msg_bluetooth_off))
        if (scanning) {
            scanJob?.cancel()
            runCatching { adapter.bluetoothLeScanner?.stopScan(scanCallback) }
            scanning = false
            // let the BLE controller finish tearing down the low-latency scan before connectGatt (avoids GATT 133)
            delay(250)
        }
        working = str(R.string.working_connect)
        companionModel = ""
        companionVersion = ""
        canReadRepeater = null   // another companion: asked again
        val connectedOk = try {
            link.connect(device)
        } catch (e: SecurityException) {
            throw Exception(str(scanPermissionMessage()))
        }
        if (!connectedOk) {
            val detail = link.lastError
            throw Exception(
                if (detail.isNotEmpty()) str(R.string.msg_connect_failed_detail, detail)
                else str(R.string.msg_connect_failed)
            )
        }
        try {
            companion.start()
            companionDevice = device
            // left on the side channel by an update cut short; a stock companion has no such command
            companionOta = runCatching { tempRadioReply(companion.cli("tempradio off")) }.getOrDefault(false)
            probeCompanionFsk()
            afterCompanionStart(device.address)
            canReadRepeater = probeCanReadRepeater()
            companionName = companion.nodeName.ifEmpty {
                runCatching { device.name }.getOrNull() ?: device.address
            }
            lastCompanionAddress = device.address
            lastCompanionName = companionName
            companionPrefs.edit().putString("address", device.address).putString("name", companionName).apply()
            deviceKey(DeviceKind.COMPANION).takeIf { it.isNotEmpty() }?.let { rememberDeviceName(it, companionName) }
            runCatching { companion.deviceInfo() }.onSuccess { (model, version) ->
                companionModel = model
                companionVersion = version
                rememberCompanion(device.address)
            }
            loadRepeaters()
            checkTxOff()
            checkOtaStatus()
            step = Step.REPEATER
            schedulePendingOpen()
            schedulePendingCompanionUpdate()
        } catch (e: Throwable) {
            // do not leave a half-open GATT link behind (the companion stops advertising while connected)
            withContext(NonCancellable) { link.closeAndRefresh() }
            throw e
        }
    }

    fun refreshRepeaters() = work { loadRepeaters() }

    private fun rememberDeviceName(keyHex: String, name: String) = fleetState.rememberDeviceName(keyHex, name)

    fun refreshFleetHealth() {
        viewModelScope.launch {
            val latest = withContext(Dispatchers.IO) { healthStore.allLatest() }
            fleetState.fleetHealth.clear()
            fleetState.fleetHealth.putAll(latest)
        }
    }

    private suspend fun loadRepeaters() {
        var all = enforceLockedRoutes(companion.contacts())
        if (removePendingPrefs.all.isNotEmpty() && removePendingFromCompanion(all)) all = enforceLockedRoutes(companion.contacts())
        allContactsByKey.clear()
        repeaterContactsByKey.clear()
        nonChatContactsByKey.clear()
        for (c in all) {
            val k = hex(c.publicKey)
            if (c.name.isNotBlank()) {
                allContactsByKey[k] = c.name
                if (c.isRepeater) repeaterContactsByKey[k] = c.name
                if (c.type != 1) nonChatContactsByKey[k] = c.name
            }
        }
        peopleContacts.clear()
        peopleContacts.addAll(all.filter { it.type == 1 }.map { hex(it.publicKey) to it.name.ifBlank { hex(it.publicKey).take(8) } }
            .sortedBy { it.second.lowercase() })
        refreshMailboxSummaries()
        val listed = all.filter { it.isRepeater }
        nearbyAdded.keys.removeAll { it in allContactsByKey || listed.any { c -> hex(c.publicKey) == it } }
        for (c in nearbyAdded.values) {
            val k = hex(c.publicKey)
            if (c.name.isNotBlank()) {
                allContactsByKey[k] = c.name
                repeaterContactsByKey[k] = c.name
                nonChatContactsByKey[k] = c.name
            }
        }
        fleetState.rememberDeviceNames(allContactsByKey)
        fleetState.rememberRepeaterNames(repeaterContactsByKey)
        val list = (listed + nearbyAdded.values)
            .sortedWith(compareBy<Contact>({ it.hops ?: Int.MAX_VALUE }, { it.name.lowercase() }))
        repeaters.clear()
        // the ones next to us first: only those can be updated
        repeaters.addAll(list)
        pausedKeys = pausedUpdates.keys()
        val latest = withContext(Dispatchers.IO) { healthStore.allLatest() }
        fleetState.fleetHealth.clear()
        fleetState.fleetHealth.putAll(latest)
    }

    /** An update or a flash is writing: the screen shows only its progress, Back asks first. */
    val running get() = busy && (phase != null || flashPercent >= 0)

    /** The phone's Back and the arrow in the top bar. */
    fun back() {
        when (step) {
            Step.SETTINGS -> closeSettings()
            Step.OFFLINE -> closeOffline()
            Step.CLI -> closeCli()
            Step.SWEEP -> closeSweep()
            Step.NEARBY -> closeNearby()
            Step.FLASH -> closeFlash()
            Step.DFU -> closeDfu()
            Step.BACKUP -> closeBackup()
            Step.HEALTH -> closeHealth()
            Step.QUEUE -> closeQueue()
            Step.UPDATE -> backToRepeaters()
            Step.REPEATER -> disconnect()
            Step.COMPANION -> {}
        }
    }

    fun disconnect() {
        loginSheet = null
        clearRouteUiState()
        pendingUpdate = null
        pendingCompanionUpdate = false
        val rj = reconnectJob
        reconnectJob = null
        reconnecting = false
        reconnectAttempt = 0
        disconnectingIntentionally = true
        busy = true
        step = Step.COMPANION
        devices.clear()   // a new connect waits for a new scan, after the clean-up
        scanFinished = false
        viewModelScope.launch {
            try {
                rj?.cancelAndJoin()    // wait for any in-flight reconnect attempt before closing GATT
                job?.cancelAndJoin()   // the update's own clean-up (ABORT, normal radio) goes first
                busy = true
                restorePath()
                link.closeAndRefresh()
            } finally {
                clearDeviceSession()
                busy = false
                if (serviceLater && phase == null && l2Job?.isActive != true) endService()
                disconnectingIntentionally = false
            }
            if (step == Step.COMPANION && !scanning && devices.isEmpty()) scan()
        }
    }


    // ---- the companion's transmit is off (antenna question not answered): the app can turn it on ----

    /** A send failed with TX off: the dialog offers 'Turn TX on' (our companion firmware's `tx on`). */
    var txOffAsk by mutableStateOf(false)

    /** Our companion with its antenna question still open: say so at (re)connect, not at the first failed send. */
    private suspend fun checkTxOff() {
        if (!companionOta) return
        val off = try {
            companion.cli("tx").trim().endsWith("> off")
        } catch (e: CancellationException) {
            throw e
        } catch (_: Exception) {
            false
        }
        if (off) txOffAsk = true
    }

    /** `ota status` once at connect: our firmware with rollback answers it; stock firmware and errors are ignored. */
    private suspend fun checkOtaStatus() {
        otaStatus = null
        if (!companionOta) return
        otaStatus = try {
            io.github.n3tk0.loraota.flash.OtaStatus.parse(companion.cli("ota status"))
        } catch (e: CancellationException) {
            throw e
        } catch (_: Exception) {
            null
        }
    }

    /** 'Restore previous firmware' on the companion (its own backup): `ota rollback` restarts it into the old one. */
    fun otaRollback() = work {
        val r = companion.cli("ota rollback").trim()
        if (r.removePrefix(">").trim().startsWith("Err", ignoreCase = true)) throw Exception(str(R.string.ota_rollback_failed, r))
        // the device restarts: the link goes, back to the start
        step = Step.COMPANION
        withContext(NonCancellable) { runCatching { link.closeAndRefresh() } }
        clearDeviceSession()
        devices.clear()
        scanFinished = false
        message = str(R.string.ota_rollback_sent)
    }

    fun turnTxOn() {
        txOffAsk = false
        work {
            val r = companion.cli("tx on").trim()
            if (!r.endsWith("OK")) throw Exception(str(R.string.tx_on_failed, r))
            message = str(R.string.tx_on_done)
        }
    }

    // ---- routes set by hand (Route sheet): the companion keeps the path, the phone remembers which ones are ours ----

    private val routeStore by lazy { ManualRoutes.Store(ctx.getSharedPreferences("manual_routes", Context.MODE_PRIVATE)) }

    /** The saved routes by key (hex). */
    var savedRoutes by mutableStateOf(routeStore.keys().associateWith { routeStore.get(it)!! })
        private set
    var routeSheet by mutableStateOf<Contact?>(null)   // the repeater whose Route sheet is open (with its path as the companion has it)
    var routeMapOpen by mutableStateOf(false)
    /** The picker was opened straight from the Path card: leaving it without applying closes the sheet too. */
    var routeMapFromCard by mutableStateOf(false)
    /** The repeater whose path is shown on the read-only full-screen map (nothing is sent to show it). */
    var pathMapFor by mutableStateOf<Contact?>(null)
    private var routeDraftKey by mutableStateOf("")
    private var routeDraftNowHex by mutableStateOf("")
    private var routeDraftValue by mutableStateOf("")

    fun currentRouteDraft(key: String, nowHex: String, defaultText: String): String =
        if (routeDraftKey == key && routeDraftNowHex == nowHex) routeDraftValue else defaultText

    fun updateRouteDraft(key: String, nowHex: String, newText: String) {
        routeDraftKey = key
        routeDraftNowHex = nowHex
        routeDraftValue = newText
    }
    var routeTrace by mutableStateOf<RouteTraceView?>(null)
    var routeFloodAsk by mutableStateOf<FloodAsk?>(null)
        private set
    var routeResetAsk by mutableStateOf<Contact?>(null)   // a locked route: unlock and reset?
    private var routeRefreshJob: Job? = null

    private fun clearRouteUiState() {
        routeRefreshJob?.cancel()
        routeRefreshJob = null
        routeSheet = null
        routeMapOpen = false
        routeMapFromCard = false
        pathMapFor = null
        routeDraftKey = ""
        routeDraftNowHex = ""
        routeDraftValue = ""
        routeTrace = null
        routeResetAsk = null
        routeFloodAsk?.answer?.complete(false)
        routeFloodAsk = null
    }

    fun savedRoute(c: Contact): ManualRoute? = savedRoutes[hex(c.publicKey)]
    fun isRouteLocked(c: Contact) = savedRoute(c)?.locked == true

    /** Bytes per hop for a new route: from the companion's path hash mode. */
    val routeHashSize get() = ManualRoutes.hashSizeForMode(companion.pathHashMode())

    private fun saveRoute(c: Contact, r: ManualRoute?) {
        val k = hex(c.publicKey)
        if (r == null) routeStore.remove(k) else routeStore.put(k, r)
        savedRoutes = if (r == null) savedRoutes - k else savedRoutes + (k to r)
    }

    /** The contact as the sheet and the lists should show it now. */
    private fun patchContact(c: Contact) {
        val i = repeaters.indexOfFirst { it.publicKey.contentEquals(c.publicKey) }
        if (i >= 0) repeaters[i] = c
        if (routeSheet?.publicKey?.contentEquals(c.publicKey) == true) routeSheet = c
        // the read-only path map follows the path the companion has now, not the one it was opened with
        if (pathMapFor?.publicKey?.contentEquals(c.publicKey) == true) pathMapFor = c
        if (routeDraftKey == ManualRoutes.hex(c.publicKey)) {
            val newNowHex = ManualRoutes.routeOf(c.frame)?.hopsHex() ?: "-"
            if (routeDraftNowHex != newNowHex) routeDraftNowHex = newNowHex
        }
        val r = repeater
        if (r != null && r.publicKey.contentEquals(c.publicKey)) {
            val changed = !ManualRoutes.sameRoute(ManualRoutes.routeOf(r.frame), ManualRoutes.routeOf(c.frame))
            repeater = c
            // requests now go along the new path: the Path card's old readings are of another route
            if (changed) { stopFollow(); routeHops = c.hops; resetLink() }
        }
    }

    private fun repeaterNamePool(): Map<String, String> {
        val out = LinkedHashMap<String, String>()
        for (b in fleetState.offlineBackups) {
            if (b.kind == DeviceKind.REPEATER && b.deviceKey.isNotBlank() && b.deviceName.isNotBlank()) {
                out[b.deviceKey.lowercase(java.util.Locale.ROOT)] = b.deviceName
            }
        }
        for (k in knownRepeaters) {
            if (k.key.isNotBlank() && k.name.isNotBlank()) {
                out[k.key.lowercase(java.util.Locale.ROOT)] = k.name
            }
        }
        for (k in fleetState.knownRepeaterKeys) {
            val low = k.lowercase(java.util.Locale.ROOT)
            fleetState.knownDeviceNames[low]?.takeIf { it.isNotBlank() }?.let { out[low] = it }
        }
        for (list in fleetState.observedNeighbors.values) {
            for (n in list) {
                val rn = n.resolvedName?.takeIf { it.isNotBlank() && !it.equals(n.prefixHex, ignoreCase = true) } ?: continue
                val nk = (n.pubKeyHex ?: n.prefixHex).lowercase(java.util.Locale.ROOT)
                if (nk.length >= 8 && nk !in out) out[nk] = rn
            }
        }
        for ((k, v) in repeaterContactsByKey) {
            if (v.isNotBlank()) out[k.lowercase(java.util.Locale.ROOT)] = v
        }
        return out
    }

    private fun nonChatDevicePool(): Map<String, String> {
        val chatKeys = peopleContacts.map { it.first.lowercase(java.util.Locale.ROOT) }.toHashSet()
        val out = LinkedHashMap<String, String>()
        for ((k, v) in fleetState.knownDeviceNames) {
            val low = k.lowercase(java.util.Locale.ROOT)
            if (low !in chatKeys && v.isNotBlank()) out[low] = v
        }
        for ((k, v) in nonChatContactsByKey) {
            if (v.isNotBlank()) out[k.lowercase(java.util.Locale.ROOT)] = v
        }
        return out
    }

    private fun companionDirectRepeaterKeys(): Set<String> {
        val out = LinkedHashSet<String>()
        for (c in repeaters) if (c.hops == 0) out.add(hex(c.publicKey).lowercase(java.util.Locale.ROOT))
        for (n in nearbyRepeaters) out.add(n.pubKeyHex.lowercase(java.util.Locale.ROOT))
        return out
    }

    private fun referenceCoords(target: Contact? = null): Pair<Double, Double>? {
        fun valid(lat: Double?, lon: Double?): Pair<Double, Double>? =
            if (lat != null && lon != null && lat.isFinite() && lon.isFinite() &&
                lat in -90.0..90.0 && lon in -180.0..180.0 && (lat != 0.0 || lon != 0.0)
            ) lat to lon else null

        val focus = target ?: repeater
        if (repeaterSettingsLoaded && (focus == null || sameRepeater(focus))) {
            valid(
                repeaterSettings["lat"]?.replace(',', '.')?.toDoubleOrNull(),
                repeaterSettings["lon"]?.replace(',', '.')?.toDoubleOrNull(),
            )?.let { return it }
        }
        val backupCoords = if (offlineBackups.isEmpty()) {
            emptyMap()
        } else {
            io.github.n3tk0.loraota.tools.MeshGeoTopology.extractCoordsFromBackups(offlineBackups)
        }
        if (focus != null) {
            focus.coords?.let { return it }
            val focusKey = hex(focus.publicKey).lowercase(java.util.Locale.ROOT)
            backupCoords.entries.firstOrNull { (k, _) ->
                k.startsWith(focusKey) || focusKey.startsWith(k)
            }?.value?.let { return it }
            fleetState.mapDirectory.lookupCoords(focusKey)?.let { return it }
        }
        if (repeaterSettingsLoaded && focus != null && !sameRepeater(focus)) {
            valid(
                repeaterSettings["lat"]?.replace(',', '.')?.toDoubleOrNull(),
                repeaterSettings["lon"]?.replace(',', '.')?.toDoubleOrNull(),
            )?.let { return it }
        }
        myCoords()?.let { return it }
        for (c in repeaters) {
            c.coords?.let { return it }
        }
        return backupCoords.values.firstOrNull()
    }

    fun lookupMapCoords(keyOrPrefixHex: String, refCoords: Pair<Double, Double>? = null): Pair<Double, Double>? {
        val dir = fleetState.mapDirectory
        if (dir.size == 0) return null
        val ref = refCoords ?: referenceCoords()
        return dir.lookupCoords(keyOrPrefixHex, ref?.first, ref?.second)
    }

    private fun fallbackNameLookup(prefixHex: String, target: Contact? = null): String? {
        val dir = fleetState.mapDirectory
        if (dir.size == 0) return null
        val ref = referenceCoords(target)
        val m = dir.findEntryDetailed(prefixHex, ref?.first, ref?.second) ?: return null
        // another directory repeater with the same hash, or a lone match far away: show it as a guess
        return if (m.ambiguous) PathNameResolver.markAmbiguous(m.entry.name, prefixHex) else m.entry.name
    }

    /** True when the public directory has a different repeater with the same hash prefix as a pool hit. */
    private fun directoryAmbiguity(): ((String, String?) -> Boolean)? {
        val dir = fleetState.mapDirectory
        if (dir.size == 0) return null
        return { prefix, key -> dir.hasOtherMatch(prefix, key) }
    }

    /** A hop's or a repeater's name for the Route sheet: its contact name, else the hash in hex. */
    fun routeHopName(hash: ByteArray): String = hopName(hash)

    /** Resolves every hop of a route toward [target] using repeater priority and neighbor-graph disambiguation. */
    fun routeHopNames(target: Contact, hops: List<ByteArray>): List<String> =
        PathNameResolver.resolveRoute(
            hops = hops,
            targetKeyHex = hex(target.publicKey),
            observedNeighbors = fleetState.observedNeighbors,
            repeatersByKey = repeaterNamePool(),
            knownDevicesByKey = nonChatDevicePool(),
            companionDirectKeys = companionDirectRepeaterKeys(),
            fallbackLookup = { fallbackNameLookup(it, target) },
            ambiguityCheck = directoryAmbiguity(),
        )

    /** True when at least one hop in [hops] has not been resolved to a human-readable repeater name. */
    fun hasUnresolvedHops(target: Contact, hops: List<ByteArray>): Boolean =
        unresolvedIn(routeHopNames(target, hops), hops)

    /** The same check on names already worked out (so the UI can reuse its cached [routeHopNames]). */
    fun unresolvedIn(names: List<String>, hops: List<ByteArray>): Boolean {
        if (hops.isEmpty()) return false
        return hops.indices.any { i ->
            PathNameResolver.isUnresolved(names.getOrElse(i) { "" }, hex(hops[i]))
        }
    }

    private fun radioAirtime(bytes: Int): Double = (companion.mainRadio() ?: SideRadio.DEFAULT).airtime(bytes)

    private fun fitsLoRaBudget(secs: Double): Boolean {
        budget.duty = duty()
        return ignoreAirLimit || LinkTrace.fitsBudget(budget, secs)
    }

    private fun chargeLoRaBudget(secs: Double) {
        budget.duty = duty()
        budget.add(secs)
    }

    /**
     * Actively resolves unknown repeater hop names along [hops] (or [c]'s current companion path) over LoRa:
     * 1) If currently logged into [c], pulls its 32-byte neighbor list (`REQ_TYPE_GET_NEIGHBOURS` v0).
     * 2) If hop 0 has no known 32B key candidate, runs a brief zero-hop `DISCOVER_REQ`.
     * 3) Queries any 32B candidates matching unresolved hops via multi-hop `ANON_REQ_TYPE_OWNER`.
     */
    fun resolveRouteHops(c: Contact, hops: List<ByteArray>? = null) = work {
        val target = companion.contact(c.publicKey) ?: c
        patchContact(target)
        val activeHops = hops?.takeIf { it.isNotEmpty() } ?: ManualRoutes.routeOf(target.frame)?.hops.orEmpty()
        if (activeHops.isEmpty()) {
            message = str(R.string.route_resolved_count, 0)
            return@work
        }
        val names0 = routeHopNames(target, activeHops)
        val unresolvedIndices = activeHops.indices.filter { i ->
            PathNameResolver.isUnresolved(names0.getOrElse(i) { "" }, hex(activeHops[i]))
        }
        if (unresolvedIndices.isEmpty()) {
            message = str(R.string.route_resolved_count, 0)
            return@work
        }

        val knownFullKeys = LinkedHashSet<String>()
        fun collectKnownKeys() {
            knownFullKeys.clear()
            for (k in repeaterNamePool().keys) if (k.length == 64) knownFullKeys.add(k)
            for (k in fleetState.knownRepeaterKeys) if (k.length == 64) knownFullKeys.add(k.lowercase(java.util.Locale.ROOT))
            for (r in repeaters) if (r.isRepeater) knownFullKeys.add(hex(r.publicKey).lowercase(java.util.Locale.ROOT))
            for (k in knownRepeaters) if (k.key.length == 64) knownFullKeys.add(k.key.lowercase(java.util.Locale.ROOT))
            for (b in fleetState.offlineBackups) if (b.kind == DeviceKind.REPEATER && b.deviceKey.length == 64) {
                knownFullKeys.add(b.deviceKey.lowercase(java.util.Locale.ROOT))
            }
            for (list in fleetState.observedNeighbors.values) {
                for (n in list) n.pubKeyHex?.takeIf { it.length == 64 }?.let { knownFullKeys.add(it.lowercase(java.util.Locale.ROOT)) }
            }
        }
        collectKnownKeys()

        var budgetExhausted = false
        val targetObs = fleetState.observedNeighbors[hex(target.publicKey)]
        if (repeater?.publicKey?.contentEquals(target.publicKey) == true &&
            (targetObs == null || targetObs.any { it.pubKeyHex == null }) &&
            resolveTried.add("nbr/${hex(target.publicKey)}")
        ) {
            fetchBinaryNeighbors32(target, onBudgetExhausted = { budgetExhausted = true })?.let { fetched ->
                fleetState.recordObservedNeighbors(hex(target.publicKey), fetched)
                collectKnownKeys()
            }
        }

        val firstHex = hex(activeHops[0]).lowercase(java.util.Locale.ROOT)
        if (!budgetExhausted && 0 in unresolvedIndices && knownFullKeys.none { it.startsWith(firstHex) } &&
            "discover/$firstHex" !in resolveTried
        ) {
            val secs = radioAirtime(32)
            if (!fitsLoRaBudget(secs)) {
                budgetExhausted = true
            } else {
                resolveTried.add("discover/$firstHex")
                working = str(R.string.working_resolve_hops, firstHex.uppercase(java.util.Locale.ROOT))
                var txOff = false
                try {
                    companion.discoverRepeaters(listenMs = 4000L) { rep ->
                        if (rep.hasFullKey) knownFullKeys.add(rep.pubKeyHex.lowercase(java.util.Locale.ROOT))
                    }
                } catch (e: CancellationException) {
                    throw e
                } catch (_: io.github.n3tk0.loraota.ble.TxOffError) {
                    txOff = true
                    txOffAsk = true
                    return@work
                } catch (_: Exception) {
                } finally {
                    if (!txOff) chargeLoRaBudget(secs)
                }
            }
        }

        val hashSize = activeHops[0].size.coerceIn(1, 3)
        var resolvedCount = 0
        var queries = 0
        if (!budgetExhausted) {
            for (idx in unresolvedIndices) {
                if (queries >= 6 || budgetExhausted) break
                val prefix = hex(activeHops[idx]).lowercase(java.util.Locale.ROOT)
                val candidates = knownFullKeys.filter { it.startsWith(prefix) }.take(2)
                for (candHex in candidates) {
                    if (queries >= 6 || budgetExhausted) break
                    // a contact with a locked route is never the target whose path is rewritten for a while
                    if (savedRoutes[candHex]?.locked == true) continue
                    if ("route/$candHex" in resolveTried) continue
                    val pubBytes = ManualRoutes.unhex(candHex) ?: continue
                    if (pubBytes.size != 32) continue
                    val prefixHops = activeHops.subList(0, idx)
                    val outRoute = if (prefixHops.isEmpty()) null else ManualRoute(hashSize, prefixHops)
                    val replyRoute = if (prefixHops.isEmpty()) null else ManualRoute(hashSize, prefixHops.reversed())
                    val secs = radioAirtime(64 + prefixHops.size * hashSize) + radioAirtime(64)
                    if (!fitsLoRaBudget(secs)) {
                        budgetExhausted = true
                        break
                    }
                    queries++
                    resolveTried.add("route/$candHex")
                    working = str(R.string.working_resolve_hops, prefix.uppercase(java.util.Locale.ROOT))
                    var txOff = false
                    var restoreFailed = false
                    val reply = try {
                        companion.askOwnerAlong(pubBytes, outRoute, replyRoute, onRestoreFailed = { restoreFailed = true })
                    } catch (_: io.github.n3tk0.loraota.ble.TxOffError) {
                        txOff = true
                        txOffAsk = true
                        return@work
                    } catch (_: io.github.n3tk0.loraota.ble.CompanionError) {
                        null
                    } finally {
                        if (!txOff) chargeLoRaBudget(secs)
                        if (restoreFailed) reapplySavedRoute(pubBytes)
                    }
                    if (reply != null) {
                        fleetState.rememberRepeaterName(candHex, reply.first)
                        resolvedCount++
                    }
                }
            }
        }
        patchContact(target)
        if (budgetExhausted) {
            message = str(R.string.link_state_budget)
            messageIsError = true
        } else {
            message = if (resolvedCount > 0) {
                str(R.string.route_resolved_count, resolvedCount)
            } else {
                str(R.string.route_resolve_none)
            }
        }
    }

    /** After a failed path restore: puts the saved (locked or not) route of that contact back on the companion. */
    private suspend fun reapplySavedRoute(pubKey: ByteArray) {
        val saved = savedRoutes[hex(pubKey)] ?: return
        withContext(NonCancellable) {
            runCatching {
                val cur = companion.contact(pubKey) ?: return@runCatching
                reapplyRoute(cur, saved)
            }
        }
    }

    /** Repeaters that can be a hop (not [target]), by name: the companion's repeaters and known repeaters with a full key. */
    fun hopChoices(target: Contact): List<HopChoice> {
        val me = hex(target.publicKey)
        val out = LinkedHashMap<String, HopChoice>()
        for (c in repeaters) if (c.isRepeater) out[hex(c.publicKey)] = HopChoice(c.name.ifBlank { hex(c.publicKey).take(8) }, hex(c.publicKey))
        for (k in knownRepeaters) if (k.key.length == 64 && k.key !in out) out[k.key] = HopChoice(k.name.ifBlank { k.key.take(8) }, k.key)
        for ((k, name) in repeaterNamePool()) {
            if (k.length == 64 && k !in out && name.isNotBlank()) out[k] = HopChoice(name, k)
        }
        out.remove(me)
        return out.values.sortedBy { it.name.lowercase() }
    }

    private fun routeCandidates(): List<io.github.n3tk0.loraota.tools.CandidateNode> {
        val out = LinkedHashMap<String, io.github.n3tk0.loraota.tools.CandidateNode>()
        for (c in repeaters) {
            if (!c.isRepeater) continue
            val k = hex(c.publicKey).lowercase(java.util.Locale.ROOT)
            out[k] = io.github.n3tk0.loraota.tools.CandidateNode(
                keyHex = k,
                name = c.name.ifBlank { k.take(8) },
                coords = c.coords,
            )
        }
        for (k in knownRepeaters) {
            val key = k.key.trim().lowercase(java.util.Locale.ROOT)
            if (key.length == 64 && key !in out) {
                out[key] = io.github.n3tk0.loraota.tools.CandidateNode(
                    keyHex = key,
                    name = k.name.ifBlank { key.take(8) },
                )
            }
        }
        for ((k, name) in repeaterNamePool()) {
            val key = k.trim().lowercase(java.util.Locale.ROOT)
            if (key.length == 64 && key !in out && name.isNotBlank()) {
                out[key] = io.github.n3tk0.loraota.tools.CandidateNode(
                    keyHex = key,
                    name = name,
                )
            }
        }
        val backupCoords = if (offlineBackups.isEmpty()) {
            emptyMap()
        } else {
            io.github.n3tk0.loraota.tools.MeshGeoTopology.extractCoordsFromBackups(offlineBackups)
        }
        val ref = referenceCoords()
        return out.values.map { node ->
            val resolvedCoords = node.coords
                ?: backupCoords[node.keyHex]
                ?: backupCoords[node.name.lowercase(java.util.Locale.ROOT)]
                ?: lookupMapCoords(node.keyHex, ref)
            val directSnr = node.directInSnrDb ?: nearbyRepeaters.firstOrNull {
                NodeDiscover.sameNode(it.pubKeyHex, node.keyHex) ||
                    (minOf(it.pubKeyHex.length, node.keyHex.length) >= 8 &&
                        (it.pubKeyHex.startsWith(node.keyHex, ignoreCase = true) ||
                            node.keyHex.startsWith(it.pubKeyHex, ignoreCase = true)))
            }?.inSnr?.toFloat()
            node.copy(coords = resolvedCoords, directInSnrDb = directSnr)
        }
    }

    fun smartNextHops(target: Contact, currentHops: List<ByteArray>): List<io.github.n3tk0.loraota.tools.NextHopSuggestion> =
        io.github.n3tk0.loraota.tools.RoutePlanner.rankNextHops(
            currentHopHexes = currentHops.map { hex(it).lowercase(java.util.Locale.ROOT) },
            targetKeyHex = hex(target.publicKey),
            candidates = routeCandidates(),
            companionDirectKeys = companionDirectRepeaterKeys(),
            observedNeighbors = fleetState.observedNeighbors,
            companionCoords = myCoords(),
        )

    fun suggestedRoutes(target: Contact): List<io.github.n3tk0.loraota.tools.SuggestedRoute> {
        val targetHex = hex(target.publicKey)
        return io.github.n3tk0.loraota.tools.RoutePlanner.suggestRoutes(
            targetKeyHex = targetHex,
            candidates = routeCandidates(),
            companionDirectKeys = companionDirectRepeaterKeys(),
            observedNeighbors = fleetState.observedNeighbors,
            companionCoords = myCoords(),
            targetCoords = target.coords ?: lookupMapCoords(targetHex),
            hashBytes = routeHashSize,
        )
    }

    /**
     * A cheap number that changes when something the route/map computations read changes; UI code keys its
     * background computations on it (the computations themselves run off the main thread).
     */
    val routeInputsStamp: Int
        get() = java.util.Objects.hash(
            fleetState.observedVersion, repeaters.size, nearbyRepeaters.size, knownRepeaters.size,
            fleetState.mapDirectory.updatedAtMs, fleetState.mapDirectory.size, fleetState.offlineBackups.size,
            fleetState.knownDeviceNames.size, myCoords(),
        )

    suspend fun suggestedRoutesAsync(target: Contact): List<io.github.n3tk0.loraota.tools.SuggestedRoute> =
        withContext(kotlinx.coroutines.Dispatchers.Default) { runCatching { suggestedRoutes(target) }.getOrDefault(emptyList()) }

    suspend fun smartNextHopsAsync(
        target: Contact,
        currentHops: List<ByteArray>,
    ): List<io.github.n3tk0.loraota.tools.NextHopSuggestion> =
        withContext(kotlinx.coroutines.Dispatchers.Default) { runCatching { smartNextHops(target, currentHops) }.getOrDefault(emptyList()) }

    suspend fun buildNetworkMapDataAsync(
        focusTarget: Contact? = null,
        snippets: Map<String, String> = emptyMap(),
    ): io.github.n3tk0.loraota.tools.NetworkMapData =
        withContext(kotlinx.coroutines.Dispatchers.Default) {
            runCatching { buildNetworkMapData(focusTarget, snippets) }
                .getOrDefault(io.github.n3tk0.loraota.tools.NetworkMapData(emptyList(), emptyList()))
        }

    fun directRepeaterKeys(): Set<String> = companionDirectRepeaterKeys()

    fun companionCoords(): Pair<Double, Double>? = myCoords()

    /**
     * Our own position for the map and the distances: the phone's (a fix up to 30 min old, also when the
     * companion has none), else the companion's advertised one.
     */
    fun myCoords(): Pair<Double, Double>? = phoneCoords ?: companion.selfCoords()

    /** The phone's place for the map and the distances; kept while we stand still, so that lists and maps are not rebuilt. */
    private var phoneCoords by mutableStateOf<Pair<Double, Double>?>(null)
    /** The last good phone fix ([android.os.SystemClock.elapsedRealtime] time) and its accuracy, for the Settings card. */
    var phoneFixAt by mutableStateOf(0L)
        private set
    var phoneFixAccM by mutableStateOf(0)
        private set
    /** Accuracy of a fix that was too poor to use, while there is no good one. */
    var phoneFixPoorM by mutableStateOf<Int?>(null)
        private set
    var phoneFixSearching by mutableStateOf(false)
        private set
    /** The place in use is the phone's; false: the companion's, or none. */
    val myCoordsFromPhone: Boolean get() = phoneCoords != null

    /** Asks the phone where it is (the activity calls this again and again while the app is on screen). */
    suspend fun refreshPhoneFix() {
        val gps = io.github.n3tk0.loraota.gps.PhoneGps
        if (phoneFixSearching) return
        if (!gps.hasPermission(ctx)) {
            phoneCoords = null
            phoneFixPoorM = null
            return
        }
        dropOldPhoneFix()   // back after hours in the background: not the old place while the search runs
        phoneFixSearching = true
        try {
            // what the phone already knows, at once; then a new fix (up to about 50 s indoors)
            runCatching { gps.lastKnown(ctx, PHONE_FIX_MAX_AGE_MS) }.getOrNull()?.let { takePhoneFix(it) }
            val l = try {
                gps.current(ctx, 60_000L)
            } catch (e: SecurityException) {
                null
            }
            if (l != null) takePhoneFix(l)
        } finally {
            phoneFixSearching = false
        }
        dropOldPhoneFix()
    }

    private fun dropOldPhoneFix() {
        if (phoneCoords != null && android.os.SystemClock.elapsedRealtime() - phoneFixAt > PHONE_FIX_MAX_AGE_MS) phoneCoords = null
    }

    private fun takePhoneFix(l: android.location.Location) {
        val gps = io.github.n3tk0.loraota.gps.PhoneGps
        if (!gps.usable(l)) {
            phoneFixPoorM = if (l.hasAccuracy()) l.accuracy.toInt() else null
            return
        }
        val at = android.os.SystemClock.elapsedRealtime() - gps.ageMs(l)
        if (phoneCoords != null && at < phoneFixAt) return   // older than the one in use
        phoneFixAt = at
        phoneFixAccM = l.accuracy.toInt()
        phoneFixPoorM = null
        val old = phoneCoords
        val movedKm = old?.let {
            io.github.n3tk0.loraota.tools.MeshGeoTopology.distanceAndBearing(it.first, it.second, l.latitude, l.longitude)?.distanceKm
        }
        if (movedKm == null || movedKm >= 0.03) phoneCoords = l.latitude to l.longitude
    }

    /** Distance and direction from us (see [myCoords]) to a contact that advertises its position. */
    fun distanceFromMe(c: Contact): io.github.n3tk0.loraota.tools.GeoDistanceBearing? {
        val me = myCoords() ?: return null
        val t = c.coords ?: return null
        return io.github.n3tk0.loraota.tools.MeshGeoTopology.distanceAndBearing(me.first, me.second, t.first, t.second)
    }

    fun buildNetworkMapData(
        focusTarget: Contact? = null,
        snippets: Map<String, String> = emptyMap(),
    ): io.github.n3tk0.loraota.tools.NetworkMapData {
        val extraNodes = ArrayList<io.github.n3tk0.loraota.tools.MapNode>()
        for (c in repeaters) {
            if (!c.isRepeater) continue
            val coords = c.coords ?: continue
            val k = hex(c.publicKey).lowercase(java.util.Locale.ROOT)
            val name = c.name.ifBlank { k.take(8).uppercase(java.util.Locale.ROOT) }
            extraNodes.add(io.github.n3tk0.loraota.tools.MapNode(k, name, coords.first, coords.second, snippets[k] ?: ""))
        }
        if (focusTarget != null) {
            val fk = hex(focusTarget.publicKey).lowercase(java.util.Locale.ROOT)
            val fc = focusTarget.coords ?: lookupMapCoords(fk)
            if (fc != null) {
                val fn = focusTarget.name.ifBlank { fk.take(8).uppercase(java.util.Locale.ROOT) }
                extraNodes.add(io.github.n3tk0.loraota.tools.MapNode(fk, fn, fc.first, fc.second, snippets[fk] ?: ""))
            }
        }
        val ref = referenceCoords(focusTarget)
        if (ref != null) {
            val validEntries = fleetState.mapDirectory.entriesList.mapNotNull { e ->
                val lat = e.lat ?: return@mapNotNull null
                val lon = e.lon ?: return@mapNotNull null
                if (!lat.isFinite() || !lon.isFinite() || lat !in -90.0..90.0 || lon !in -180.0..180.0 || (lat == 0.0 && lon == 0.0)) {
                    return@mapNotNull null
                }
                val dist = io.github.n3tk0.loraota.tools.MeshGeoTopology.distanceAndBearing(ref.first, ref.second, lat, lon)?.distanceKm
                    ?: return@mapNotNull null
                if (dist > io.github.n3tk0.loraota.tools.MapDirectory.MAX_REGIONAL_KM) return@mapNotNull null
                e to dist
            }
            for ((e, _) in validEntries.sortedBy { it.second }.take(120)) {
                val lat = e.lat ?: continue
                val lon = e.lon ?: continue
                extraNodes.add(io.github.n3tk0.loraota.tools.MapNode(e.pubKeyHex, e.name, lat, lon, ""))
            }
        } else if (fleetState.mapDirectory.size > 0) {
            // no own position: the directory's first entries could be anywhere, so only my own repeaters
            // (contacts, neighbors, known) are placed from it, by their exact key
            val have = extraNodes.map { it.key }.toHashSet()
            val keys = LinkedHashSet<String>()
            for (k in repeaterNamePool().keys) if (k.length >= 16) keys.add(k.lowercase(java.util.Locale.ROOT))
            for (list in fleetState.observedNeighbors.values) {
                for (n in list) n.pubKeyHex?.takeIf { it.length >= 16 }?.let { keys.add(it.lowercase(java.util.Locale.ROOT)) }
            }
            for (k in keys) {
                if (k in have) continue
                val e = fleetState.mapDirectory.findEntry(k) ?: continue
                val lat = e.lat ?: continue
                val lon = e.lon ?: continue
                extraNodes.add(io.github.n3tk0.loraota.tools.MapNode(e.pubKeyHex, e.name, lat, lon, ""))
            }
        }
        val built = io.github.n3tk0.loraota.tools.NetworkMapLogic.build(
            backups = offlineBackups.toList(),
            observed = fleetState.observedNeighbors,
            knownNames = fleetState.knownDeviceNames.toMap() + repeaterNamePool(),
            snippetByKeyOrName = snippets,
            extraNodes = extraNodes,
        ).copy(needsPosition = ref == null && fleetState.mapDirectory.size > 0)
        if (focusTarget == null) return built
        val approx = approxPathNodes(focusTarget, built.nodes)
        return if (approx.isEmpty()) built else built.copy(nodes = built.nodes + approx)
    }

    /**
     * The path picker's repeaters without a position: the target's own neighbours (a ring round the target) and the
     * companion's direct repeaters (a ring round the companion, else a wider one round the target). Without them a
     * target whose neighbours send no GPS showed nothing to pick.
     */
    private fun approxPathNodes(
        target: Contact,
        placed: List<io.github.n3tk0.loraota.tools.MapNode>,
    ): List<io.github.n3tk0.loraota.tools.MapNode> {
        val tKey = hex(target.publicKey).lowercase(java.util.Locale.ROOT)
        val center = placed.firstOrNull { it.key == tKey || (it.key.length >= 8 && tKey.startsWith(it.key)) }
            ?.let { it.lat to it.lon } ?: referenceCoords(target) ?: return emptyList()
        val minLen = routeHashSize * 2
        val names = fleetState.knownDeviceNames.toMap() + repeaterNamePool()
        val taken = placed.map { it.key }.toMutableSet()
        taken.add(tKey)
        fun known(k: String) = taken.any { e ->
            e == k || (minOf(e.length, k.length) >= 8 && (e.startsWith(k) || k.startsWith(e)))
        }
        fun nameOf(k: String, given: String?) = given?.takeIf { it.isNotBlank() }
            ?: names[k] ?: names.entries.firstOrNull { k.length >= 8 && it.key.startsWith(k) }?.value
            ?: k.take(8).uppercase(java.util.Locale.ROOT)
        val nbrs = ArrayList<Pair<String, String>>()
        val nbrList = fleetState.observedNeighbors[tKey]
            ?: fleetState.observedNeighbors.entries.firstOrNull { it.key.equals(tKey, ignoreCase = true) }?.value
            ?: emptyList()
        for (n in nbrList.sortedByDescending { it.snrDb }) {
            val k = (n.pubKeyHex ?: n.prefixHex).lowercase(java.util.Locale.ROOT)
            if (k.length < minLen || known(k)) continue
            taken.add(k)
            nbrs.add(k to nameOf(k, n.resolvedName))
        }
        val direct = ArrayList<Pair<String, String>>()
        for (k in companionDirectRepeaterKeys()) {
            if (k.length < minLen || known(k)) continue
            taken.add(k)
            direct.add(k to nameOf(k, null))
        }
        val me = myCoords()
        val out = ArrayList<io.github.n3tk0.loraota.tools.MapNode>()
        out += io.github.n3tk0.loraota.tools.ApproxPlacement.ring(center, nbrs, 1.2)
        out += if (me != null) io.github.n3tk0.loraota.tools.ApproxPlacement.ring(me, direct, 0.8)
        else io.github.n3tk0.loraota.tools.ApproxPlacement.ring(center, direct, 2.2)
        // the middle of a longer path: the unplaced neighbours of every other repeater whose list we read and whose
        // place we have (real or on a ring), on a small ring round it
        val all = placed + out
        var extra = 0
        for ((obsRaw, list) in fleetState.observedNeighbors.toMap()) {
            if (extra >= APPROX_EXTRA_MAX) break
            val obs = obsRaw.lowercase(java.util.Locale.ROOT)
            if (obs == tKey) continue
            val at = all.firstOrNull { it.key == obs || (minOf(it.key.length, obs.length) >= 8 && (it.key.startsWith(obs) || obs.startsWith(it.key))) }
                ?: continue
            val items = ArrayList<Pair<String, String>>()
            for (n in list.sortedByDescending { it.snrDb }) {
                if (extra + items.size >= APPROX_EXTRA_MAX) break
                val k = (n.pubKeyHex ?: n.prefixHex).lowercase(java.util.Locale.ROOT)
                if (k.length < minLen || known(k)) continue
                taken.add(k)
                items.add(k to nameOf(k, n.resolvedName))
            }
            extra += items.size
            out += io.github.n3tk0.loraota.tools.ApproxPlacement.ring(at.lat to at.lon, items, 0.6)
        }
        return out
    }

    /** True when [c] is the repeater that is open (logged in) now: only it can be asked for its neighbours. */
    fun isOpenRepeater(c: Contact): Boolean = sameRepeater(c)

    private var mapDirAutoTried = false

    /** The path picker opened online with no repeater directory: fetch it once, so repeaters get real positions. */
    fun autoSyncMapDirectoryOnce() {
        if (mapDirAutoTried || fleetState.mapDirectory.size > 0 || fleetState.mapDirectorySyncing) return
        mapDirAutoTried = true
        syncMapDirectory()
    }

    fun openRoute(c: Contact) {
        if (busy || reconnecting) return
        routeRefreshJob?.cancel()
        message = ""
        routeTrace = null
        routeMapOpen = false
        routeMapFromCard = false
        routeDraftKey = ""
        routeDraftNowHex = ""
        routeDraftValue = ""
        routeSheet = c
        routeRefreshJob = viewModelScope.launch {
            val fresh = try { companion.contact(c.publicKey) } catch (e: CancellationException) { throw e } catch (e: Exception) { null }
            if (isActive && fresh != null) patchContact(fresh)
        }
    }

    /** 'Set path' on the Path card: the same state as the sheet (draft, refresh), but the map picker opens straight away. */
    fun openRoutePicker(c: Contact) {
        if (busy || reconnecting) return
        openRoute(c)
        if (routeSheet?.publicKey?.contentEquals(c.publicKey) == true) {
            routeMapFromCard = true
            routeMapOpen = true
        }
    }

    /** The picker's Back / Cancel: from the card it closes everything, from the sheet it returns to the sheet. */
    fun leaveRoutePicker() {
        if (routeMapFromCard) closeRoute() else routeMapOpen = false
    }

    /** The picker handed its hops over (Apply, Save, List): the sheet is where the route is set from now on. */
    fun routePickerApplied(key: String, nowHex: String, text: String) {
        updateRouteDraft(key, nowHex, text)
        routeMapFromCard = false
    }

    /** The traced SNR (out, in) per link of [c]'s path, only while [c] is the repeater that trace belongs to. */
    fun pathSnrFor(c: Contact): List<Pair<Double?, Double?>>? {
        if (!sameRepeater(c)) return null
        val n = ManualRoutes.routeOf(c.frame)?.hops?.size ?: return null
        if (n == 0) return if (linkOut != null || linkIn != null) listOf(linkOut to linkIn) else null
        return linkRoute?.route?.hops?.map { it.out to it.inn }
    }

    /** The target's place from the same sources as [referenceCoords]: its settings (when it is the open repeater), contact, backups, directory. */
    private fun pathTargetCoords(c: Contact, keyHex: String): Pair<Double, Double>? {
        if (repeaterSettingsLoaded && sameRepeater(c)) {
            val lat = repeaterSettings["lat"]?.replace(',', '.')?.toDoubleOrNull()
            val lon = repeaterSettings["lon"]?.replace(',', '.')?.toDoubleOrNull()
            if (lat != null && lon != null) {
                io.github.n3tk0.loraota.tools.RouteMapLogic.validCoords(lat to lon)?.let { return it }
            }
        }
        c.coords?.let { return it }
        if (offlineBackups.isNotEmpty()) {
            io.github.n3tk0.loraota.tools.MeshGeoTopology.extractCoordsFromBackups(offlineBackups).entries
                .firstOrNull { (k, _) -> k.startsWith(keyHex) || keyHex.startsWith(k) }?.value?.let { return it }
        }
        return lookupMapCoords(keyHex)
    }

    suspend fun buildPathMapAsync(c: Contact, snr: List<Pair<Double?, Double?>>?): io.github.n3tk0.loraota.tools.PathMapModel? =
        withContext(kotlinx.coroutines.Dispatchers.Default) { runCatching { buildPathMap(c, snr) }.getOrNull() }

    /** The path the companion has for [c] as map points; null: no route (flood). Coordinates from contacts, else the directory. */
    fun buildPathMap(c: Contact, snr: List<Pair<Double?, Double?>>?): io.github.n3tk0.loraota.tools.PathMapModel? {
        val route = ManualRoutes.routeOf(c.frame) ?: return null
        val ref = referenceCoords(c)
        val names = routeHopNames(c, route.hops)
        val hops = route.hops.mapIndexed { i, h ->
            val hh = hex(h).lowercase(java.util.Locale.ROOT)
            val name = names.getOrNull(i)?.takeUnless { PathNameResolver.isUnresolved(it, hh) }
            // my own repeaters first (their advertised position), then the public directory near me; a hash that
            // several own repeaters share, or that matches several directory repeaters, has no place (shown as "? A4")
            val mine = repeaters.filter { it.isRepeater && hex(it.publicKey).lowercase(java.util.Locale.ROOT).startsWith(hh) }
            val coords = io.github.n3tk0.loraota.tools.RouteMapLogic.resolveHopCoords(mine.map { it.coords }) {
                val dir = fleetState.mapDirectory
                if (dir.size == 0) null
                else dir.findEntryDetailed(hh, ref?.first, ref?.second)?.let { m ->
                    (m.entry.lat?.let { la -> m.entry.lon?.let { lo -> la to lo } }) to m.ambiguous
                }
            }
            io.github.n3tk0.loraota.tools.PathHopInput(hh, name, coords)
        }
        val key = hex(c.publicKey).lowercase(java.util.Locale.ROOT)
        return io.github.n3tk0.loraota.tools.RouteMapLogic.build(
            selfLabel = str(R.string.route_me),
            selfCoords = myCoords(),
            hops = hops,
            targetLabel = c.name.ifBlank { key.take(8).uppercase(java.util.Locale.ROOT) },
            targetCoords = pathTargetCoords(c, key),
            snr = snr,
        )
    }

    fun closeRoute() {
        clearRouteUiState()   // also answers a pending flood question and drops a reset question
        message = ""
    }

    /** Writes [route] to the companion and checks that it took it; the contact as it is now. */
    private suspend fun applyRouteNow(c: Contact, route: ManualRoute): Contact {
        val cur = companion.contact(c.publicKey) ?: throw Exception(str(R.string.route_no_contact))
        companion.addContact(ManualRoutes.applyTo(cur.frame, route))
        val fresh = companion.contact(c.publicKey) ?: throw Exception(str(R.string.route_not_applied))
        if (ManualRoutes.differs(fresh.frame, route)) throw Exception(str(R.string.route_not_applied))
        saveRoute(fresh, route)
        patchContact(fresh)
        return fresh
    }

    private suspend fun reapplyRoute(c: Contact, saved: ManualRoute): Contact = applyRouteNow(c, saved)

    /** Locked routes the companion lost or changed are put back, silently, once per reading (no retry loop). */
    private suspend fun enforceLockedRoutes(contacts: List<Contact>): List<Contact> {
        val locked = savedRoutes.filterValues { it.locked }
        if (locked.isEmpty()) return contacts
        return contacts.map { c ->
            val r = locked[hex(c.publicKey)]
            if (r == null || !c.isRepeater || c.frame.size < 100 || !ManualRoutes.differs(c.frame, r)) return@map c
            try {
                val f = ManualRoutes.applyTo(c.frame, r)
                companion.addContact(f)
                f[0] = 3   // the contact reply's code
                Contact(f)
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                c
            }
        }
    }

    /** 'Set route': the hops (nearest to us first), with the lock the route already has. */
    fun setRoute(c: Contact, hops: List<ByteArray>) = work {
        working = str(R.string.route_working_set)
        val route = ManualRoute(if (hops.isEmpty()) 1 else hops[0].size, hops, savedRoute(c)?.locked == true)
        applyRouteNow(c, route)
        routeDraftKey = ""
        routeTrace = null
        message = str(R.string.route_set_done)
    }

    /** 'Apply again': the saved route back onto the companion. */
    fun reapplySaved(c: Contact) = work {
        working = str(R.string.route_working_set)
        applyRouteNow(c, savedRoute(c) ?: return@work)
        routeDraftKey = ""
        routeTrace = null
        message = str(R.string.route_set_done)
    }

    /** 'Reset (flood)': a locked route asks first. */
    fun resetRoute(c: Contact) {
        if (busy || reconnecting) return
        if (isRouteLocked(c)) routeResetAsk = c else doResetRoute(c)
    }

    fun confirmResetLocked() {
        val c = routeResetAsk ?: return
        routeResetAsk = null
        doResetRoute(c, unlock = true)
    }

    private fun doResetRoute(c: Contact, unlock: Boolean = false) = work {
        working = str(R.string.route_working_set)
        companion.resetPath(c)
        if (unlock) savedRoute(c)?.let { saveRoute(c, it.withLocked(false)) }
        companion.contact(c.publicKey)?.let { patchContact(it) }
        routeDraftKey = ""
        routeTrace = null
        message = str(R.string.route_reset_done)
    }

    /** Lock / unlock the saved route; locking also puts it back when the companion has another one. */
    fun toggleRouteLock(c: Contact) = work {
        val saved = savedRoute(c) ?: return@work
        if (saved.locked) {
            saveRoute(c, saved.withLocked(false))
            message = str(R.string.route_unlocked)
        } else {
            val locked = saved.withLocked(true)
            val cur = companion.contact(c.publicKey) ?: c
            if (ManualRoutes.differs(cur.frame, locked)) applyRouteNow(cur, locked) else saveRoute(cur, locked)
            message = str(R.string.route_locked)
        }
    }

    /** 'Forget': drops what the phone remembers (the path stays in the companion until it learns another). */
    fun forgetRoute(c: Contact) {
        saveRoute(c, null)
    }

    /**
     * 'Check': one trace along the route the companion has for [c] now (no login needed: the trace goes from the companion
     * itself, direct or along the out path and back), with the SNR of every link. Counts toward the hour's airtime.
     */
    fun traceRoute(c: Contact) = work {
        working = str(R.string.route_working_trace)
        val cur = companion.contact(c.publicKey) ?: c
        patchContact(cur)
        val hops = cur.hops
        val plan = LinkTrace.plan(cur.publicKey, hops, cur.outPath.takeIf { cur.hops == hops }, cur.outHashSize, companion.traceHashSize())
        val tracedHex = plan?.hopHashes()?.joinToString(",") { hex(it).lowercase(java.util.Locale.ROOT) }
        if (plan == null) {
            routeTrace = RouteTraceView(LinkState.NOT_DIRECT, emptyList(), null, tracedHopsHex = tracedHex)
            return@work
        }
        routeTrace = RouteTraceView(LinkState.MEASURING, emptyList(), null, tracedHopsHex = tracedHex)
        val res = traceOnce(plan)
        val names = routeHopNames(cur, plan.hopHashes()) + cur.name.ifEmpty { hex(plan.target()).uppercase() }
        routeTrace = RouteTraceView(res.state, names, res.route, tracedHopsHex = tracedHex)
    }

    fun traceDraftRoute(c: Contact, draftHops: List<ByteArray>) = work {
        working = str(R.string.route_working_trace)
        val cur = companion.contact(c.publicKey) ?: c
        patchContact(cur)
        val draftHex = draftHops.joinToString(",") { hex(it).lowercase(java.util.Locale.ROOT) }
        val plan = if (draftHops.isEmpty()) {
            LinkTrace.plan(cur.publicKey, 0, null, 1, companion.traceHashSize())
        } else {
            val hs = draftHops[0].size
            if (!draftHops.all { it.size == hs }) {
                null
            } else {
                val raw = ByteArray(draftHops.size * hs)
                for (i in draftHops.indices) {
                    draftHops[i].copyInto(raw, i * hs)
                }
                LinkTrace.plan(cur.publicKey, draftHops.size, raw, hs, companion.traceHashSize())
            }
        }
        if (plan == null) {
            routeTrace = RouteTraceView(LinkState.NOT_DIRECT, emptyList(), null, tracedHopsHex = draftHex)
            return@work
        }
        routeTrace = RouteTraceView(LinkState.MEASURING, emptyList(), null, tracedHopsHex = draftHex)
        val res = traceOnce(plan)
        val names = routeHopNames(cur, plan.hopHashes()) + cur.name.ifEmpty { hex(plan.target()).uppercase() }
        routeTrace = RouteTraceView(res.state, names, res.route, tracedHopsHex = draftHex)
    }


    // ---- repeater ----

    /**
     * Admin login. A route the user set by hand (and the companion still has) is used as it is: no reset, no flood.
     * Otherwise by flood, so both sides learn the route (the update only goes when it has no hop);
     * the contact with the route just learned, null when the companion does not say.
     */
    private suspend fun signIn(contact: Contact, password: String, interactive: Boolean = true): Contact? {
        val saved = savedRoutes[hex(contact.publicKey)]
        if (saved != null) {
            var cur = companion.contact(contact.publicKey) ?: contact
            // a locked route is put back first, and never floods around
            if (saved.locked && ManualRoutes.differs(cur.frame, saved)) cur = reapplyRoute(cur, saved)
            if (!ManualRoutes.differs(cur.frame, saved)) return signInAlong(cur, password, saved, interactive)
        }
        return signInFlood(contact, password)
    }

    private suspend fun signInFlood(contact: Contact, password: String): Contact? {
        companion.resetPath(contact)
        working = str(R.string.working_login)
        return try {
            if (!companion.login(contact, password)) throw Exception(str(R.string.msg_not_admin))
            delay(4000)   // the companion sends its route back to the repeater
            companion.contact(contact.publicKey)
        } catch (e: Exception) {
            withContext(NonCancellable) { runCatching { restoreRoute(contact) } }
            throw e
        }
    }

    /** Login along the route set by hand; no answer: locked stops, else the user decides on flood. */
    private suspend fun signInAlong(contact: Contact, password: String, saved: ManualRoute, interactive: Boolean): Contact? {
        working = str(R.string.working_login)
        try {
            if (!companion.login(contact, password)) throw Exception(str(R.string.msg_not_admin))
        } catch (e: NoAnswerError) {
            if (saved.locked) throw Exception(str(R.string.route_locked_no_answer))
            // a queue, sweep or batch asks no one: it floods, as without a set path
            if (interactive && !askFlood(contact)) throw Exception(str(R.string.route_no_answer_stopped))
            return signInFlood(contact, password)   // a failure puts this route back
        }
        var now = companion.contact(contact.publicKey)
        if (saved.locked && now != null && ManualRoutes.differs(now.frame, saved)) now = reapplyRoute(now, saved)
        return now
    }

    /**
     * The repeater answers along its own path to us, and learns that one anew only from a flood login. After a login along
     * a set (locked) path it may still hold an old one with a hop: then it refuses LoRa OTA however near it is, and its
     * answers come slowly or not at all. One flood login, if the user agrees, and the set path is put back.
     * The contact as it is then; null when it cannot be done or the user does not want it.
     */
    private suspend fun relearnReturnPath(r: Contact): Contact? {
        val password = savedPassword(r) ?: return null
        val saved = ReturnPath.activeRoute(r.frame, savedRoute(r))
        if (!askFlood(r, returnPath = true)) return null
        val learned = signInFlood(r, password) ?: r   // a failure or a Stop puts the path back
        if (saved == null || !ManualRoutes.differs(learned.frame, saved)) return learned
        return withContext(NonCancellable) { reapplyRoute(learned, saved) }
    }

    /** Bluetooth update: the bootloader keeps reading Android's old cache; may the pairing go? */
    var removeBondAsk by mutableStateOf<CompletableDeferred<Boolean>?>(null)

    private suspend fun askRemoveBond(): Boolean {
        val d = CompletableDeferred<Boolean>()
        removeBondAsk = d
        try {
            return d.await()
        } finally {
            removeBondAsk = null
        }
    }

    fun answerRemoveBond(yes: Boolean) {
        removeBondAsk?.complete(yes)
    }

    private suspend fun askFlood(c: Contact, returnPath: Boolean = false): Boolean {
        val ask = FloodAsk(c, CompletableDeferred(), returnPath)
        routeFloodAsk = ask
        try {
            return ask.answer.await()
        } finally {
            routeFloodAsk = null
        }
    }

    fun answerFlood(yes: Boolean) {
        routeFloodAsk?.answer?.complete(yes)
    }

    fun login(contact: Contact, password: String, initialTab: RepeaterTab = RepeaterTab.OVERVIEW) = work {
        val learned = try {
            signIn(contact, password)
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            if ((step == Step.REPEATER || step == Step.NEARBY) && loginSheet == null) loginSheet = contact
            throw e
        }
        savePassword(contact, password)
        // logged in again after a removal made offline: it is wanted, the next connect must not take it off the companion
        removePendingPrefs.edit().remove(hex(contact.publicKey)).apply()
        // the route just learned is the one to keep afterwards, not the older (longer) one
        closeBle(sayStop = true)
        bleNote = null
        repeater = learned ?: contact
        loadBatteryChem(repeater)
        info = null
        status = null
        sensorBattery = null
        otaChecked = false
        otaTried = false
        stopFollow()
        resetLink()
        backupFirmware = null
        pausedUpdate = pausedUpdates.has(hex((learned ?: contact).publicKey))
        // a paused update waits on the Firmware tab: open it straight away
        // the start screen's "newer firmware" card asked for this one: straight to its Firmware tab
        val forUpdate = pendingUpdate?.key == hex(contact.publicKey)
        val tab = if ((initialTab == RepeaterTab.OVERVIEW && pausedUpdate) || forUpdate) RepeaterTab.FIRMWARE else initialTab
        patchJob?.cancel()
        calculatingPatch = false
        oldImage = null
        runningUnknown = false
        runningNotChecked = false
        newImage = null
        patch = null
        done = false
        confirmUpdate = false
        sent = 0
        total = 0
        phase = null
        log.clear()
        repeaterTab = tab
        repeaterHealthLoadedFor = null
        toolsState.clearForNewRepeater()
        // the console's saved lines follow the repeater at once (not only when the console is shown)
        val cliFor = hex((learned ?: contact).publicKey)
        viewModelScope.launch { toolsState.bindRepeaterCli(cliFor) }
        settingsCachedMin = null
        restoreCachedMin = null
        firmwareTab = 0
        flashTarget = FlashTarget.REPEATER
        flashImage = null
        flashDone = false
        loginSheet = null
        step = Step.UPDATE
        loadBackupFirmware(repeater)
        if (initialTab == RepeaterTab.HEALTH) {
            resetHealthState(DeviceKind.REPEATER)
            val target = learned ?: contact
            inspect(target, learned?.hops, withOta = false)
            val dev = deviceKey(DeviceKind.REPEATER)
            healthRecords = withContext(Dispatchers.IO) { healthStore.records(dev) }
            val latestRec = healthRecords.lastOrNull()
            if (latestRec != null) {
                val parsed = SelfTest.parse(latestRec.line)
                val prev = healthRecords.getOrNull(healthRecords.size - 2)?.let { SelfTest.parse(it.line) }
                selfTest = parsed
                healthWarnings = parsed?.let { HealthCheck.warnings(it, prev) }.orEmpty()
                if (parsed != null && canReadRepeater == true) {
                    try {
                        readBattery(target, hasGauge = "day" in parsed.values)
                    } finally {
                        withContext(NonCancellable) { runCatching { companion.captureCli(0) } }
                    }
                }
                repeaterHealthLoadedFor = dev
            } else if (canReadRepeater == true) {
                // No prior health record (e.g. opened a failed Sweep row): fetch live selftest + battery
                working = str(R.string.working_selftest)
                val line = try {
                    val l = RepeaterBackup.ask(companion, target, SelfTest.COMMAND)?.removePrefix("> ")?.trim()
                    SelfTest.parse(l ?: "")?.let { readBattery(target, hasGauge = "day" in it.values) }
                    l
                } finally {
                    withContext(NonCancellable) { runCatching { companion.captureCli(0) } }
                }
                val parsed = line?.let { SelfTest.parse(it) }
                if (line != null && parsed != null) {
                    selfTest = parsed
                    healthRecords = withContext(Dispatchers.IO) {
                        healthStore.add(dev, line)
                        healthStore.records(dev)
                    }
                    healthRecords.lastOrNull()?.let { fleetState.fleetHealth[dev] = it }
                    healthWarnings = HealthCheck.warnings(parsed, null)
                } else if (line != null) {
                    selfTestMissing = true
                    historyMissing = true
                }
                repeaterHealthLoadedFor = dev
            }
        } else {
            // not read back: the pre-login route (reset for the login) says nothing about now
            inspect(learned ?: contact, learned?.hops, withOta = false)
        }
        // next to it? then the rest goes over Bluetooth (also the OTA check of the Firmware tab)
        runCatching { tryBle(learned ?: contact) }.onFailure { if (it is CancellationException) throw it }
        if (initialTab != RepeaterTab.HEALTH && tab == RepeaterTab.FIRMWARE) runOtaCheck(learned ?: contact)
    }

    /** Again the status, the link and the OTA check, e.g. when an answer got lost. */
    fun recheck() = work {
        val old = repeater ?: return@work
        patchJob?.cancel()
        calculatingPatch = false
        oldImage = null
        patch = null
        val now = companion.contact(old.publicKey)
        if (now != null) repeater = now
        inspect(now ?: old, now?.hops, withOta = true)
    }

    /**
     * The status (any repeater answers it), the battery from a sensor and the link (one trace); with [withOta] also
     * whether the repeater has LoRa OTA. A login does not: that check waits for the Firmware tab (see [checkOta]).
     */
    private suspend fun inspect(r: Contact, hops: Int?, withOta: Boolean) {
        routeHops = hops
        if (withOta) otaChecked = false else if (otaChecked) {
            // read again (after a restart, say): what it runs may be another firmware, the Firmware tab asks anew
            otaChecked = false
            otaTried = false
            info = null
        }
        working = str(R.string.working_status)
        status = readStatus(r)
        // the battery from a sensor: a stock repeater reports its board's own reading (0.45 V on a Xiao without
        // its battery pins) also when an INA219 measures the battery
        if (status != null) sensorBattery = readSensorBattery(r)
        status?.let { rememberStatus(r, it, sensorBattery) }
        measureLink(r)
        if (withOta) runOtaCheck(r)
    }

    /** INFO for [runOtaCheck]; null: no answer. A repeater next to us that says "not direct" may need its path to us renewed. */
    private suspend fun otaInfo(r: Contact): OtaProtocol.Info? = ReturnPath.ask(
        r,
        floodLogin = ReturnPath.activeRoute(r.frame, savedRoute(r)) == null,
        direct = { it.hops == 0 },
        notDirect = { it is OtaFailed && it.res == R.string.st_not_direct },
        wait = { delay(it) },
        relearn = { c ->
            relearnReturnPath(c)?.also { now ->
                patchContact(now)   // the lists, the path sheet and the link card follow the path it has now
                routeHops = now.hops
                working = str(R.string.working_ota)
            }
        },
    ) { c ->
        try {
            session(c).info(OTA_CHECK_MS, 2)
        } catch (e: OtaFailed) {
            if (e.res != R.string.err_no_answer) throw e
            null
        }
    }

    /**
     * A stock MeshCore repeater does not answer the OTA request at all, so two short tries (one answer may get lost),
     * and 'Check again' on the screen. Also keeps what the app knows of a paused update in step with what the repeater says.
     */
    private suspend fun runOtaCheck(r: Contact) {
        otaTried = true
        otaChecked = false
        otaKnownOursKey = null
        working = str(R.string.working_ota)
        val i = otaInfo(r)
        otaKnownOursKey = hex(r.publicKey).takeIf { i == null && runningAll()[it] != null }
        info = i
        if (i != null) rememberRunning(r, i) else pendingUpdate = null   // no OTA answer: nothing to pick
        // the rescue firmware runs: the update is the whole image, a delta from no bytes, for the board it names
        if (i != null && i.rescue) oldImage = rescueOld(i)
        otaChecked = true
        resumable = i?.state == OtaProtocol.STATE_PAUSED
        if (i != null) { if (i.state == OtaProtocol.STATE_PAUSED) markPaused(r) else clearPaused(r) }
        if (i != null) loadReleases()   // a route with hops is shown on the screen (and keeps Update off)
    }

    /** What needs the OTA answer (a flash, an update, `set ota on`) asks for it first, if it has not been asked yet. */
    private suspend fun ensureOtaChecked(r: Contact) {
        if (!otaChecked) runOtaCheck(r)
    }

    /** The Firmware tab is open: the OTA check, once for this login (a failed one waits for 'Check again'). */
    fun checkOtaOnce() {
        if (otaChecked || otaTried || busy || reconnecting || step != Step.UPDATE) return
        val r = repeater ?: return
        work { runOtaCheck(r) }
    }

    private suspend fun readSensorBattery(r: Contact): io.github.n3tk0.loraota.ota.RepeaterTelemetry.Battery? = runCatching {
        val tag = companion.sendRequest(r, io.github.n3tk0.loraota.ota.RepeaterTelemetry.request())
        companion.awaitResponse(tag, 12_000)?.let { io.github.n3tk0.loraota.ota.RepeaterTelemetry.parse(it).battery() }
    }.getOrNull()

    /** One try: 'Check again' asks again, and a slow link should not hold the OTA check back. */
    private suspend fun readStatus(r: Contact): RepeaterStatus? {
        val tag = companion.sendRequest(r, RepeaterStatus.request())
        return companion.awaitResponse(tag, 12_000)?.let { RepeaterStatus.parse(it) }
    }

    /** Status, battery and link again (the Overview's 'refresh'); the OTA check stays for the Firmware tab. */
    fun refreshStatus() = work {
        val old = repeater ?: return@work
        val now = companion.contact(old.publicKey)
        if (now != null) repeater = now
        inspect(now ?: old, now?.hops, withOta = false)
    }

    // ---- the link to the repeater: a trace both ways ----

    private fun resetLink() {
        linkOut = null
        linkIn = null
        linkState = LinkState.NONE
        linkTime = 0
        linkRoute = null
        directState = LinkState.NONE
        directOut = null
        directIn = null
        linkFollow.clear()
        linkSamples = emptyList()
    }

    /** The trace for [r] along the route the login learned: direct, along its out path, or null (flood, a path too long). */
    private fun planFor(r: Contact): LinkTrace.Plan? {
        val hops = routeHops
        return LinkTrace.plan(
            r.publicKey, hops, r.outPath.takeIf { r.hops == hops }, r.outHashSize, companion.traceHashSize(),
        )
    }

    private class TraceResult(val state: LinkState, val route: LinkTrace.Route?)

    /**
     * One trace along [plan]. It counts toward the hour's time on air like the update's packets (our packet, scaled with
     * the path's length), and is not sent when that has no room for it. A reply counts only when its tag and its path
     * hashes are the ones sent.
     */
    private suspend fun traceOnce(plan: LinkTrace.Plan): TraceResult {
        val secs = (companion.mainRadio() ?: SideRadio.DEFAULT).airtime(LinkTrace.packetBytes(plan.path.size))
        budget.duty = duty()
        if (!LinkTrace.fitsBudget(budget, secs)) return TraceResult(LinkState.NO_BUDGET, null)
        val data = try {
            companion.tracePath(plan.path, plan.hashSize)
        } catch (e: CancellationException) {
            throw e
        } catch (e: io.github.n3tk0.loraota.ble.TxOffError) {
            txOffAsk = true   // not 'the trace failed': the companion's TX is off, the dialog says so
            return TraceResult(LinkState.FAILED, null)
        } catch (e: Exception) {
            return TraceResult(LinkState.FAILED, null)   // nothing was sent: no airtime to count
        }
        budget.add(secs)
        val route = data?.let { LinkTrace.route(it, plan) }
        return TraceResult(if (route != null) LinkState.OK else LinkState.NO_REPLY, route)
    }

    /** A hop's name when its hash fits one repeater (or non-chat device), else the hash in hex. */
    private fun hopName(hash: ByteArray): String =
        PathNameResolver.resolveSingle(hex(hash), repeaterNamePool(), nonChatDevicePool(), ambiguityCheck = directoryAmbiguity(), fallbackLookup = { fallbackNameLookup(it) })

    private fun sameRepeater(r: Contact) = repeater?.publicKey?.contentEquals(r.publicKey) == true

    /**
     * One trace to the repeater: direct, or along the learned route and back (see [LinkTrace.plan]); the SNR it heard
     * us with and the SNR we heard it with, per hop. With a route that has no usable path (flood, too long) none is sent.
     */
    private suspend fun measureLink(r: Contact) {
        val plan = planFor(r)
        if (plan == null) {
            linkOut = null
            linkIn = null
            linkRoute = null
            linkState = LinkState.NOT_DIRECT
            return
        }
        val before = linkState
        linkState = LinkState.MEASURING
        try {
            val res = traceOnce(plan)
            if (!sameRepeater(r)) return   // another repeater (or none) by now: nothing of this is its
            val route = res.route
            val now = System.currentTimeMillis()
            // a lost trace keeps the last good measurement on screen (with the note that this one got no reply)
            if (route != null) {
                linkOut = route.weakestOut
                linkIn = route.weakestIn
                linkTime = now
                linkRoute = if (plan.hops > 0) LinkRouteView(routeHopNames(r, plan.hopHashes()) + r.name.ifEmpty { hex(plan.target()).uppercase() }, route) else null
            }
            linkState = res.state
            if (res.state == LinkState.OK || res.state == LinkState.NO_REPLY) {
                linkFollow.add(LinkSample(now, route?.weakestOut, route?.weakestIn))
                linkSamples = linkFollow.samples.toList()
            }
        } finally {
            if (linkState == LinkState.MEASURING) linkState = before   // stopped
        }
    }

    /** 'Measure again'. */
    fun measureLinkNow() = work {
        val r = repeater ?: return@work
        working = str(R.string.working_link)
        measureLink(r)
    }

    /** 'Check direct': a one-hop trace [repeater hash] whatever the route says, to see if it hears us straight. */
    fun checkDirectNow() = work {
        val r = repeater ?: return@work
        working = str(R.string.working_link)
        val plan = LinkTrace.plan(r.publicKey, 0, null, 1, companion.traceHashSize()) ?: return@work
        val before = directState
        directState = LinkState.MEASURING
        try {
            val res = traceOnce(plan)
            if (!sameRepeater(r)) return@work
            directState = res.state
            directOut = res.route?.weakestOut
            directIn = res.route?.weakestIn
        } finally {
            if (directState == LinkState.MEASURING) directState = before   // stopped
        }
    }

    fun toggleFollow() {
        if (following) stopFollow() else startFollow()
    }

    /** One trace every 5 s for 2 minutes; a tick while other work runs is skipped, and the budget ends it. */
    private fun startFollow() {
        val r = repeater ?: return
        if (busy || reconnecting || following || planFor(r) == null) return
        following = true
        followLeft = LinkFollow.TICKS
        followJob = viewModelScope.launch {
            val me = coroutineContext[Job]
            try {
                for (i in 0 until LinkFollow.TICKS) {
                    if (i > 0) delay(LinkFollow.INTERVAL_MS)
                    followLeft = LinkFollow.TICKS - i
                    if (busy || reconnecting) continue
                    measureLink(r)
                    if (linkState == LinkState.FAILED) break
                    if (linkState == LinkState.NO_BUDGET) break
                }
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                linkState = LinkState.FAILED
            } finally {
                // a Stop and a new start can come before this runs: then it is not this one's to reset
                if (followJob === me || followJob == null) {
                    following = false
                    followLeft = 0
                    followJob = null
                }
            }
        }
    }

    private fun stopFollow() {
        followJob?.cancel()
        followJob = null
        following = false
        followLeft = 0
    }

    // ---- what the app knows about the repeater without asking it ----

    private val pausedUpdates by lazy { PausedUpdates(ctx.getSharedPreferences("paused_updates", Context.MODE_PRIVATE)) }

    /** Repeaters with a paused update (for the list's badge: read once with the contacts, kept in step by mark / clear). */
    var pausedKeys by mutableStateOf<Set<String>>(emptySet())
        private set

    fun isUpdatePaused(c: Contact): Boolean = hex(c.publicKey) in pausedKeys

    /** The repeater may keep an update the app cut short (a Stop that dropped it is not one). */
    private fun markPaused(r: Contact?) {
        val c = r ?: return
        pausedUpdates.mark(hex(c.publicKey))
        pausedKeys = pausedKeys + hex(c.publicKey)
        if (repeater?.publicKey?.contentEquals(c.publicKey) == true) pausedUpdate = true
    }

    private fun clearPaused(r: Contact?) {
        val c = r ?: return
        pausedUpdates.clear(hex(c.publicKey))
        pausedKeys = pausedKeys - hex(c.publicKey)
        if (repeater?.publicKey?.contentEquals(c.publicKey) == true) pausedUpdate = false
    }

    /** The firmware of this repeater's newest backup (label, time), for the Overview until the OTA check says it live. */
    private fun loadBackupFirmware(r: Contact?) {
        val key = r?.let { hex(it.publicKey) } ?: return
        viewModelScope.launch {
            val b = withContext(Dispatchers.IO) {
                runCatching { backupStore.all() }.getOrDefault(emptyList())
                    .filter { it.kind == DeviceKind.REPEATER && it.deviceKey == key && it.firmware.isNotBlank() }
                    .maxByOrNull { it.time }
            }
            if (repeater?.let { hex(it.publicKey) } == key) backupFirmware = b?.let { it.firmware to it.time }
        }
    }

    // admin passwords, per repeater, encrypted at rest with Android Keystore (migrating legacy plaintext automatically)
    private val passwordStore by lazy { PasswordStore(ctx) }

    // which repeaters have one, read once: the list asks for every row
    private val savedKeys = mutableStateListOf<String>().apply { addAll(passwordStore.keys()) }

    fun hasSavedPassword(contact: Contact) = hex(contact.publicKey) in savedKeys

    fun savedPassword(contact: Contact): String? {
        val key = hex(contact.publicKey)
        val pw = passwordStore.get(key)
        if (pw == null && key !in passwordStore.keys()) savedKeys.remove(key)
        return pw
    }

    private fun savePassword(contact: Contact, password: String) {
        val key = hex(contact.publicKey)
        val secure = passwordStore.set(key, password)
        if (key !in savedKeys) savedKeys.add(key)
        if (!secure) message = str(R.string.msg_password_not_secure)
    }

    fun forgetPassword(contact: Contact) {
        val key = hex(contact.publicKey)
        passwordStore.remove(key)
        savedKeys.remove(key)
    }

    /** `set ota on` in the repeater's console, then INFO to see that it took. */
    fun enableOta() = work {
        val r = repeater ?: return@work
        ensureOtaChecked(r)
        companion.sendRemoteCli(r, "set ota on")
        settingsCache.invalidate(hex(r.publicKey))   // `ota` is among the cached settings: read it again
        var i: OtaProtocol.Info? = null
        for (attempt in 1..3) {
            delay(3000)
            i = runCatching { session(r).info() }
                .also { it.exceptionOrNull()?.let { e -> if (e is CancellationException) throw e } }
                .getOrNull()
            if (i?.enabled == true) break
        }
        if (i != null) { info = i; rememberRunning(r, i) }
        if (i?.enabled != true) throw Exception(str(R.string.msg_ota_on_failed))
        message = str(R.string.msg_ota_on)
    }

    /**
     * Our companion answers `tempradio off` with OK. Stock firmware v14+ has the same console command but answers
     * "Unknown command" (older ones have no console command at all: an error).
     */
    private fun tempRadioReply(reply: String): Boolean = reply.trim() == "OK"

    /** Our companion firmware from 2026-12 says whether its radio can do GFSK; older firmware answers an error. */
    private suspend fun probeCompanionFsk() {
        val caps = if (!companionOta) "" else try {
            companion.cli("tempradio caps").trim()
        } catch (e: CancellationException) {
            throw e
        } catch (_: Exception) {
            ""
        }
        companionFsk = caps.startsWith("OK") && caps.contains("fsk")
        companionData6 = caps.startsWith("OK") && caps.split(' ').contains("data6")
    }

    /**
     * Right after the companion's start: a stock one the app left on the side channel (connection lost during an
     * update) goes back to its saved settings; then whether a stock one can do an update (its settings are known).
     */
    private suspend fun afterCompanionStart(address: String) {
        val restored = try {
            StockRadioSwitch.restoreSaved(address, savedRadios) { r, rep -> companion.setRadio(r.freqKhz, r.bwHz, r.sf, r.cr, rep) }
        } catch (e: CancellationException) {
            throw e
        } catch (_: Exception) {
            false   // tried again at the next connection
        }
        // its self info again, now with the normal settings; without it the side channel could pass for them
        val fresh = !restored || runCatching { companion.start() }.isSuccess
        radioRestored = restored
        if (restored) message = str(R.string.stock_radio_restored)
        // still saved (the restore failed): no update until a connection puts them back
        companionStockSide = !companionOta && fresh && savedRadios.get(address) == null && companion.mainRadio() != null
        checkL2()
    }

    /** How the companion gets to the side channel: `tempradio` on ours, the standard radio command on stock firmware. */
    private fun sideSwitch(): SideSwitch {
        if (companionOta) return TempRadioSwitch { companion.cli(it) }
        val address = companionDevice?.address ?: ""
        return StockRadioSwitch(address, {
            // its self info again: the settings may have changed since the connection (e.g. a backup restore)
            companion.start()
            val main = companion.mainRadio() ?: throw Exception(str(R.string.q_stock_companion))
            // its client repeat is in the device query (v9+); asked again so a stale answer does not turn it off
            runCatching { companion.deviceInfo() }
            val raw = companion.deviceInfoRaw
            val repeat = if (raw.size > 80 && (raw[1].toInt() and 0xff) >= 9) raw[80].toInt() and 1 else 0
            SavedRadio(main, repeat)
        }, savedRadios) { r, rep -> companion.setRadio(r.freqKhz, r.bwHz, r.sf, r.cr, rep) }
    }

    /** The piece size over LoRa and whether it goes with CMD_SEND_OTA_DATA (see [OtaSession.loraChunk]). */
    private fun loraChunk(): Pair<Int, Boolean> = OtaSession.loraChunk(companionOta && companionData6, companion.mtu)

    /** Our companion on the side channel: no airtime factor there (firmware from 2026-12-30 says "data6" too). */
    private fun fastGap(): Boolean = companionOta && companionData6

    private fun session(contact: Contact, beforeData: (suspend (suspend () -> Unit, SideRadio) -> Unit)? = null): OtaSession {
        val picked = sideRadio()
        // GFSK picked, but this companion cannot run it: the repeater would switch and wait in vain, so LoRa from the
        // start (a repeater without GFSK refuses the BEGIN and the session goes on with the fallback by itself)
        val r = if (picked.isFsk && !(companionOta && companionFsk))
            SideProfiles.fallback(sideOptions())?.also { log.add("this companion has no GFSK: ${it.label()} instead") } ?: picked
        else picked
        return OtaSession(companion, contact, r, sideSwitch(), budget.also { it.duty = duty() },
            { log.add(it) }, { p, until -> phase = p; waitUntil = until; notifyProgress() }, { s, t ->
            sent = s
            total = t
            notifyProgress()
        }, companion.bleLink(contact), fallback = if (r.isFsk) SideProfiles.fallback(sideOptions()) else null,
            chunkMax = loraChunk().first, shortData = loraChunk().second, fastGap = fastGap(), beforeData = beforeData,
            sackOn = info?.sack == true, fskReport = { logFskReport(contact) })
    }

    /** What the companion and [r] counted on GFSK (`get gfsk`, firmware from 2026-12-31): tells which direction was lost. */
    private suspend fun logFskReport(r: Contact) {
        suspend fun line(who: String, ask: suspend () -> String?) {
            val a = try { ask() } catch (e: CancellationException) { throw e } catch (_: Exception) { null }
            if (a != null && a.startsWith("> ")) log.add("GFSK $who: ${a.drop(2)}")
        }
        if (!companionOta) return
        line("companion") { companion.cli("get gfsk") }
        line("repeater") {
            if (!companion.captureCli(30)) return@line null
            try {
                companion.sendRemoteCli(r, "gf|get gfsk")
                companion.awaitCliReply(r, "gf", 12_000)
            } finally {
                withContext(NonCancellable) { runCatching { companion.captureCli(0) } }
            }
        }
    }

    private fun notifyTitle() = str(R.string.notif_title, repeater?.name ?: "")

    /** The phase in the notification, for when the app is not on screen. */
    private fun notifyProgress() {
        val text = when (phase) {
            Phase.START -> str(R.string.phase_start)
            Phase.SWITCH -> str(R.string.phase_switch)
            Phase.BACKUP -> str(R.string.phase_backup)
            Phase.SEND -> str(R.string.phase_send, if (total > 0) sent * 100 / total else 0, remainingMinutes())
            Phase.FALLBACK -> str(R.string.phase_fallback)
            Phase.WAIT_AIR -> str(R.string.phase_wait_air, ((waitUntil - System.currentTimeMillis()).coerceAtLeast(0) + 59_999) / 60_000)
            Phase.FINISH -> str(R.string.phase_finish)
            Phase.RESTART -> str(R.string.phase_restart)
            null -> return
        }
        OtaService.update(ctx, notifyTitle(), text, if (phase == Phase.RESTART) 0 else sent, if (phase == Phase.RESTART) 0 else total)
    }

    private suspend fun restorePath(r: Contact? = repeater) {
        if (r == null) return
        runCatching { restoreRoute(r) }
    }

    /** The path [c] had before, but a locked path stays: [c] may hold the one the companion had before it was put back. */
    private suspend fun restoreRoute(c: Contact) {
        val locked = savedRoutes[hex(c.publicKey)]?.takeIf { it.locked }
        if (locked != null && c.frame.size >= 100) companion.addContact(ManualRoutes.applyTo(c.frame, locked)) else companion.restorePath(c)
    }

    fun backToRepeaters() {
        val oldRepeater = repeater
        pendingUpdate = null
        closeBle(sayStop = true)
        bleNote = null
        stopFollow()
        resetLink()
        patchJob?.cancel()
        calculatingPatch = false
        repeater = null
        info = null
        status = null
        sensorBattery = null
        otaChecked = false
        otaTried = false
        backupFirmware = null
        pausedUpdate = false
        confirmUpdate = false
        step = Step.REPEATER
        if (searching) releasesJob?.cancel()   // the search of the old repeater's firmware is of no use now
        leaveJob = viewModelScope.launch {
            job?.cancelAndJoin()
            restorePath(oldRepeater)
        }
    }

    /** The path put back after leaving a repeater: a removal of that repeater waits for it (it re-adds the contact). */
    private var leaveJob: Job? = null

    // ---- firmware ----

    /** Why the list of releases could not be fetched (the list kept on the phone is shown): null when it was. */
    var releasesError by mutableStateOf<String?>(null)

    /** Releases whose manifest did not download (shown from GitHub's file list): count and reason, null when none. */
    var releasesWarning by mutableStateOf<Pair<Int, String>?>(null)

    /** The same for the Upstream list of the flash screen. */
    var upstreamError by mutableStateOf<String?>(null)

    private fun releasesWhy(e: Throwable?): String =
        if ((e as? io.github.n3tk0.loraota.ota.HttpError)?.rateLimited == true) str(R.string.msg_releases_rate_limit, e.code)
        // no network (DNS, no route, timeout): a plain sentence, not the system's exception text
        else if (e is java.net.UnknownHostException || e is java.net.ConnectException || e is java.net.SocketTimeoutException ||
            e is java.net.NoRouteToHostException) str(R.string.msg_no_internet)
        else e?.message ?: ""

    private var releasesLoadedAt = 0L
    private var upstreamLoadedAt = 0L

    private fun refreshOursIfStale() { if (releases.isEmpty() || Releases.isStale(releasesLoadedAt)) loadReleases() }
    private fun refreshUpstreamIfStale() { if (upstream.isEmpty() || Releases.isStale(upstreamLoadedAt)) loadUpstream() }

    private var releasesJob: Job? = null
    private var upstreamJob: Job? = null

    /** Loads our releases; a load that is already running (double Refresh, tab switch) is not started twice: its Job is returned. */
    fun loadReleases(): Job {
        releasesJob?.takeIf { it.isActive }?.let { return it }
        return doLoadReleases().also { releasesJob = it }
    }

    private fun doLoadReleases() = viewModelScope.launch {
        Releases.apiToken = tokens.get()
        releasesError = null
        releasesWarning = null
        // finds of earlier searches first: the queue needs them with no running repeater (and no internet) too
        olderFound = withContext(Dispatchers.IO) { Releases.olderCached(repo, ctx.filesDir) }
        val list = runCatching { withContext(Dispatchers.IO) { Releases.listDetailed(repo, ctx.filesDir) } }
        list.getOrNull()?.let { l -> if (l.manifestFailed > 0) releasesWarning = l.manifestFailed to l.lastError }
        releases = list.getOrNull()?.files ?: withContext(Dispatchers.IO) { Releases.cached(repo, ctx.filesDir) }
        if (list.isSuccess) {
            releasesLoadedAt = System.currentTimeMillis()
            runCatching { updatePrefs.edit().putLong(KEY_RELEASES_CHECKED, releasesLoadedAt).apply() }
        }
        recomputeUpdates()
        // why it failed is shown once, in the card above the list (ReleasesErrorCard), not again in the bottom bar
        if (list.isFailure) releasesError = releasesWhy(list.exceptionOrNull())
        // the firmware the repeater runs, if a release has it
        val i = info ?: return@launch
        searchRunning(hex(i.imageSha), Releases.MAX_PAGES, list.isSuccess, list.getOrNull()?.releaseCount ?: -1)
        pickPendingUpdate()
    }

    /** "Search again" on the card of an incomplete search: more pages. */
    fun searchAgain(): Job {
        releasesJob?.takeIf { it.isActive }?.let { return it }
        return viewModelScope.launch {
            val i = info ?: return@launch
            searchRunning(hex(i.imageSha), Releases.MAX_PAGES_RETRY, true, -1)
        }.also { releasesJob = it }
    }

    /**
     * Looks for the firmware with [sha] (what the repeater runs) in the loaded lists and then in the older
     * releases, sets the cards' state and the old image. "Not from GitHub" only when every page was looked
     * through ([listOk]: no internet proves nothing).
     */
    private suspend fun searchRunning(sha: String, maxPages: Int, listOk: Boolean, firstPageReleases: Int) {
        // another repeater may be picked while this runs: the results are for the one the search started with
        fun stale() = info?.let { hex(it.imageSha) } != sha
        var found = allFirmware.firstOrNull { it.sha256 == sha }
        var result: Releases.SearchResult? = null
        var olderFailed = false
        // offline: nothing to search (the find kept from earlier is read below); a short first page: no page 2
        val kept = found == null && !listOk &&
            withContext(Dispatchers.IO) { Releases.olderCached(repo, ctx.filesDir).any { it.sha256 == sha } }
        if (found == null && (listOk || kept) && Releases.hasOlderPages(firstPageReleases)) {
            // not in the first page: the older pages of releases (a find is kept for no internet)
            olderPage = 2
            searching = true
            val older = try {
                runCatching {
                    // the page callback comes from the IO thread: the state is written on the main one
                    withContext(Dispatchers.IO) {
                        Releases.findOlder(repo, sha, ctx.filesDir, maxPages) { p ->
                            viewModelScope.launch(Dispatchers.Main) { if (searching) olderPage = p }
                        }
                    }
                }.also { it.exceptionOrNull()?.let { e -> if (e is CancellationException) throw e } }
            } finally {
                searching = false
                olderPage = 0
            }
            if (stale()) return
            olderFailed = older.isFailure
            result = older.getOrNull()
            if (result is Releases.SearchResult.Found) {
                found = result.file
                addOlderFound(result.file)
            }
        }
        if (stale()) return
        runningUnknown = found == null && listOk && oldImage == null &&
            (result is Releases.SearchResult.NotFound || (result == null && !olderFailed && !Releases.hasOlderPages(firstPageReleases)))
        runningNotChecked = found == null && listOk && oldImage == null && (result is Releases.SearchResult.Incomplete || olderFailed)
        val running = found
        if (running != null && oldImage == null) {
            try {
                val data = withContext(Dispatchers.IO) { Releases.download(running, ctx.filesDir) }
                if (!stale() && oldImage == null) {
                    oldImage = Image(running.file, data, running.env)
                    refreshPatchPreview()
                }
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                // found, but the file did not come: say it (the old firmware can still be picked by hand)
                if (!stale()) {
                    message = str(R.string.msg_running_download_failed, running.file, releasesWhy(e))
                    messageIsError = true
                }
            }
        }
    }

    private var searching = false

    private suspend fun addOlderFound(f: FirmwareFile) {
        olderFound = withContext(Dispatchers.IO) { Releases.olderCached(repo, ctx.filesDir) }
            .let { if (it.any { o -> o.sha256 == f.sha256 }) it else listOf(f) + it }
    }

    /** The one entry of [newCandidates] to suggest: the newest for the board (the choice stays the user's). */
    fun recommended(): FirmwareFile? = Releases.recommended(newCandidates())

    /** The build env the repeater runs: of its image, else what the repeater itself says (INFO); null when neither tells. */
    fun runningEnv(): String? = oldImage?.env ?: allFirmware.firstOrNull { it.sha256 == oldImage?.sha }?.env
        ?: info?.let { RunningBoard.ofIdent(it.ident, allFirmware.map { f -> f.env }) }

    /** The picked firmware is for another board than the one that runs: running to picked, for the warning; else null. */
    fun otherBoardPicked(): Pair<String, String>? {
        val new = newImage ?: return null
        val running = runningEnv() ?: return null
        val picked = new.env ?: allFirmware.firstOrNull { it.sha256 == new.sha }?.env
            ?: RunningBoard.ofFileName(new.name, allFirmware.map { it.env }) ?: return null
        return if (picked.equals(running, ignoreCase = true)) null else running to picked
    }

    /** Releases for the same board as the one the repeater runs (all when that is not known). */
    fun newCandidates(): List<FirmwareFile> {
        val env = runningEnv()
        val nrf = info?.platform == OtaProtocol.PLATFORM_NRF52
        return allFirmware.filter {
            // unknown board: at least the same chip family (the repeater also refuses an image for another chip)
            it.hasLoraOta &&
            (if (env != null) it.env == env else it.env.contains("nrf52", ignoreCase = true) == nrf) &&
                it.sha256 != oldImage?.sha
        }
    }

    var calculatingPatch by mutableStateOf(false)
    private var patchJob: Job? = null

    private fun refreshPatchPreview() {
        patchJob?.cancel()
        val old = oldImage
        val new = newImage
        val i = info
        if (old == null || new == null || (i != null && !i.fits(new.data.size))) {
            patch = null
            calculatingPatch = false
            return
        }
        calculatingPatch = true
        patchJob = viewModelScope.launch {
            try {
                val p = withContext(Dispatchers.Default) { DeltaGenerator.create(old.data, new.data) }
                if (oldImage === old && newImage === new) patch = p
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) {
            } catch (_: OutOfMemoryError) {
                // a small phone (Android 7, 2-3 GB): no preview; 'Update' tries again and says why
            } finally {
                if (oldImage === old && newImage === new) calculatingPatch = false
            }
        }
    }

    fun pickRelease(f: FirmwareFile) = work {
        val data = withContext(Dispatchers.IO) { Releases.download(f, ctx.filesDir) }
        newImage = Image(f.file, data, f.env)
        patch = null
        refreshPatchPreview()
    }

    fun pickFile(uri: Uri, isOld: Boolean) = work {
        val name = fileName(uri)
        val i = info
        // read and parse (unzip, SHA-256) off the main thread, once; an invalid .zip / .uf2 says why (not its size)
        val picked = withContext(Dispatchers.IO) {
            val data = ctx.contentResolver.openInputStream(uri)!!.use { it.readBytes() }
            val app = PickedImage.app(data)
            if (!isOld) return@withContext app
            if (i == null) return@withContext app
            // an image padded past what the repeater runs (a .uf2): its first imageSize bytes
            PickedImage.runningOf(app, i.imageSize, hex(i.imageSha)) ?: throw Exception(
                str(R.string.msg_not_running_firmware) + " " + str(R.string.msg_not_running_detail,
                    OtaProtocol.parseIdent(i.ident).commit ?: "?", i.imageSize, app.size))
        }
        if (isOld) {
            oldImage = Image(name, picked)
            runningUnknown = false
            runningNotChecked = false
        } else {
            newImage = Image(name, picked)
        }
        patch = null
        refreshPatchPreview()
    }

    /** The name the file has for the user (a content URI's last segment can be just an id). */
    private fun fileName(uri: Uri): String =
        runCatching {
            ctx.contentResolver.query(uri, arrayOf(android.provider.OpenableColumns.DISPLAY_NAME), null, null, null)?.use {
                if (it.moveToFirst()) it.getString(0) else null
            }
        }.getOrNull() ?: uri.lastPathSegment?.substringAfterLast('/') ?: "file"

    /** The side channel as set; SF 0 is GFSK, with the BW field its bit rate in kbps. */
    fun sideRadio(): SideRadio {
        val fsk = sf.trim() == "0"
        return SideRadio(
            ((freqMhz.replace(',', '.').toDoubleOrNull() ?: 869.47) * 1000).toInt().coerceIn(137_000, 1_020_000),
            ((bwKhz.replace(',', '.').toDoubleOrNull() ?: 125.0) * 1000).toInt().let { if (fsk) it.coerceIn(4_800, 250_000) else it.coerceIn(7_800, 500_000) },
            if (fsk) 0 else (sf.trim().toIntOrNull() ?: 7).coerceIn(5, 12),
            if (fsk) 0 else (cr.trim().toIntOrNull() ?: 5).coerceIn(5, 8),
        )
    }

    /** Both ends can run the side channel in GFSK / SF5-6: the repeater (INFO) and our companion (`tempradio caps`). */
    val canFastSide get() = info?.fsk == true && companionOta && companionFsk

    /** The weaker direction of the measured link, in dBm (null: not measured yet), see [SideProfiles.linkDbm]. */
    fun sideLinkDbm(): Double? = SideProfiles.linkDbm(status?.lastRssi?.takeIf { it < 0 }, linkOut, linkIn, companion.mainRadio()?.bwHz)

    /** The side channel choices for this network, each with its margin on the measured link. */
    fun sideOptions(): List<SideProfiles.Option> =
        SideProfiles.options(SideProfiles.profiles(companion.mainRadio()?.freqKhz, sideRadio().freqKhz), sideLinkDbm(), canFastSide)

    fun applySideRadio(r: SideRadio) {
        freqMhz = "%.3f".format(java.util.Locale.ROOT, r.freqMhz)
        bwKhz = java.math.BigDecimal(r.bwHz).movePointLeft(3).stripTrailingZeros().toPlainString()
        sf = r.sf.toString()
        cr = r.cr.toString()
    }

    /** The new image only goes "in place" on this repeater: a power cut while it copies needs a visit. */
    fun inPlace(): Boolean {
        val n = newImage?.data?.size ?: return false
        return info?.inPlace(n) == true
    }

    /** Any other nRF52 update: the same final copy, so the same (smaller) risk note. */
    fun nrfCopy(): Boolean = newImage != null && info?.platform == OtaProtocol.PLATFORM_NRF52 && !inPlace()

    fun duty(): Double = if (ignoreAirLimit) 1.0 else ((dutyPercent.replace(',', '.').toDoubleOrNull() ?: 10.0) / 100.0).coerceIn(0.01, 1.0)

    fun estimateMinutes(): Double? {
        val p = patch ?: return null
        // over Bluetooth: the transfer, then the restart and the bootloader's copy (~40 s)
        if (bleActive) return (p.size.toDouble() / OtaSession.BLE_BYTES_PER_SEC + 40) / 60.0
        return transferMinutes(p.size)
    }

    fun remainingMinutes(): Int {
        val p = patch ?: return 0
        budget.duty = duty()
        if (bleActive) {
            val leftBle = ((total - sent).coerceAtLeast(0) * io.github.n3tk0.loraota.ble.RepeaterBleLink.OTA_CHUNK).coerceAtMost(p.size)
            return kotlin.math.ceil((leftBle.toDouble() / OtaSession.BLE_BYTES_PER_SEC + 40) / 60.0).toInt()
        }
        val chunk = loraChunk().first
        val left = ((total - sent).coerceAtLeast(0) * chunk).coerceAtMost(p.size)
        return kotlin.math.ceil(estimateMinutes(sideRadio(), budget, left, chunk, fastGap(),
            if (info?.sack == true) OtaSession.WINDOW_MAX_SACK else OtaSession.WINDOW_MAX_PLAIN)).toInt()
    }

    // ---- the rescue firmware (nRF52 repeaters without QSPI flash, our bootloader mcota3 or newer) ----

    /** The rescue firmware, its whole image and the delta from no bytes that carries it. */
    class RescuePlan(val file: FirmwareFile, val data: ByteArray, val patch: ByteArray, val refresh: Boolean = false)

    enum class RescueStage { PREPARE, INSTALL }

    /** A rescue firmware that could not be prepared (download) or installed: the update waits for the answer. */
    class RescueIssue(val stage: RescueStage, val reason: String)

    /** Shown as a question ("continue without it?") while not null; see [rescueContinue] and [rescueCancel]. */
    var rescueIssue by mutableStateOf<RescueIssue?>(null)

    /** 'Continue' (the rescue firmware could not be prepared) / 'Update without rescue firmware' (it failed to install). */
    fun rescueContinue() {
        val issue = rescueIssue ?: return
        rescueIssue = null
        rescuePlan = null
        if (issue.stage == RescueStage.PREPARE) confirmUpdate = true else send()
    }

    fun rescueCancel() {
        rescueIssue = null
        rescuePlan = null
    }

    /** Put on the repeater before the update in the 'are you sure' (null: nothing to put first). */
    var rescuePlan by mutableStateOf<RescuePlan?>(null)
    /** The repeater takes a rescue firmware and has none, but no release has one for its board. */
    var rescueMissing by mutableStateOf(false)
    /** The rescue firmware is being sent (before the update itself). */
    var installingRescue by mutableStateOf(false)

    /**
     * The rescue firmware to send before an update to [env]: the repeater ([i]) takes one (bootloader mcota3 or newer, no QSPI
     * flash) and has none. The one of the release with the new image ([newSha]), else the newest for the board.
     */
    fun rescueFile(i: OtaProtocol.Info?, env: String?, newSha: String?, refresh: Boolean = false): FirmwareFile? {
        // refresh: the repeater has a rescue firmware (flag OK) and the release offers one: is it the same?
        if (i == null || i.rescue || !i.rescueCan || i.rescueOk != refresh || env == null) return null
        val all = allFirmware.filter { it.env == env && it.hasRescue }
        return all.firstOrNull { it.sha256 == newSha } ?: all.maxByOrNull { it.publishedMillis }
    }

    private suspend fun prepareRescue(f: FirmwareFile): RescuePlan {
        val data = withContext(Dispatchers.IO) { Releases.downloadRescue(f, ctx.filesDir) }
        val p = withContext(Dispatchers.Default) { DeltaGenerator.create(ByteArray(0), data) }
        return RescuePlan(f, data, p)
    }

    /** Sends the rescue firmware (to its own place, the repeater runs on); returns the repeater's INFO after. */
    private suspend fun installRescue(r: Contact, plan: RescuePlan,
                                      beforeData: (suspend (suspend () -> Unit, SideRadio) -> Unit)? = null): OtaProtocol.Info {
        log.add("rescue firmware first: ${plan.file.rescue} (${plan.data.size} B, ${plan.patch.size} B on air)")
        return session(r, beforeData).run(ByteArray(0), plan.data, plan.patch, rescue = true)
    }

    /** What the rescue firmware "runs": no bytes, for the board its ident names (its env). */
    private fun rescueOld(i: OtaProtocol.Info): Image {
        val env = OtaProtocol.parseIdent(i.ident).board.substringBefore(' ').takeIf { it.isNotEmpty() }
        return Image(str(R.string.rescue_running_name), ByteArray(0), env)
    }

    /**
     * The rescue firmware of the release against the one on the repeater ([r]; `rescue info` over the CLI, charged to the
     * LoRa airtime budget): a plan to install the new one when they differ or the old one is damaged, else null.
     * Only called when the release has a rescue file for this board; any failure leaves the old rescue firmware alone.
     */
    private suspend fun rescueRefreshPlan(r: Contact, i: OtaProtocol.Info, env: String?, newSha: String?): RescuePlan? {
        val rf = rescueFile(i, env, newSha, refresh = true) ?: return null
        val data = try {
            withContext(Dispatchers.IO) { Releases.downloadRescue(rf, ctx.filesDir) }
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            log.add("rescue firmware check skipped: ${e.message ?: e}")
            return null
        }
        val overLora = companion.bleLink(r) == null
        val secs = if (overLora) requestAirtime(r) else 0.0
        if (overLora && !fitsLoRaBudget(secs)) {
            log.add("rescue firmware check skipped: LoRa airtime budget")
            return null
        }
        var txOff = false
        val raw = try {
            RepeaterBackup.ask(companion, r, "rescue info")
        } catch (e: CancellationException) {
            throw e
        } catch (e: io.github.n3tk0.loraota.ble.TxOffError) {
            txOff = true
            null
        } catch (e: Exception) {
            null
        } finally {
            if (overLora && !txOff) chargeLoRaBudget(secs)
            withContext(NonCancellable) { runCatching { companion.captureCli(0) } }
        }
        if (!RescueCheck.needsRefresh(RescueCheck.parse(raw), RescueCheck.isNotInstalled(raw), data)) return null
        log.add("rescue firmware on the repeater differs from ${rf.rescue}: replacing it")
        val patch = withContext(Dispatchers.Default) { DeltaGenerator.create(ByteArray(0), data) }
        return RescuePlan(rf, data, patch, refresh = true)
    }

    /** Minutes for [bytes] on air (or over Bluetooth) to the repeater, without its restart. */
    private fun transferMinutes(bytes: Int): Double {
        if (bleActive) return bytes.toDouble() / OtaSession.BLE_BYTES_PER_SEC / 60.0
        budget.duty = duty()
        return estimateMinutes(sideRadio(), budget, bytes, loraChunk().first, fastGap(),
            if (info?.sack == true) OtaSession.WINDOW_MAX_SACK else OtaSession.WINDOW)
    }

    /** Minutes for the rescue firmware on the side channel as set. */
    fun rescueMinutes(): Double? {
        val plan = rescuePlan ?: return null
        return transferMinutes(plan.patch.size)
    }

    /** The update and, when it goes first, the rescue firmware: what the 'are you sure' shows as the time. */
    fun totalMinutes(): Double? {
        val update = estimateMinutes() ?: return null
        return update + (rescueMinutes() ?: 0.0)
    }

    /** 'Update' / 'Continue': makes the delta if needed, then asks before it starts. */
    fun update() = work {
        val old = oldImage ?: return@work
        val new = newImage ?: return@work
        repeater?.let { ensureOtaChecked(it) }
        val i = info
        if (i != null && !i.fits(new.data.size)) throw Exception(str(R.string.msg_too_big))
        patchJob?.join()
        if (patch == null) {
            patch = withContext(Dispatchers.Default) { DeltaGenerator.create(old.data, new.data) }
        }
        rescuePlan = null
        rescueMissing = false
        rescueIssue = null
        val env = new.env ?: old.env
        val rf = rescueFile(i, env, new.sha)
        if (rf != null) {
            // a rescue firmware that cannot be had (no internet) must not block the update: the user decides
            try {
                rescuePlan = prepareRescue(rf)
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                rescueIssue = RescueIssue(RescueStage.PREPARE, e.message ?: e.toString())
            }
        } else if (i != null && env != null) {
            val r = repeater
            if (i.rescueOk && r != null) rescuePlan = rescueRefreshPlan(r, i, env, new.sha)
            else rescueMissing = i.rescueCan && !i.rescueOk && !i.rescue
        }
        // the backup goes after 'Start', on the side channel (see send()): fast there, and the normal channel stays free.
        // A stock companion does not hand console replies over: no backup, said in the 'are you sure'
        updateBackupNote = if (companionOta) null else str(R.string.warn_no_backup, str(R.string.backup_no_capture))
        if (rescueIssue == null) confirmUpdate = true
    }

    /** An update makes a backup of the repeater first (our companion hands console replies over). */
    fun canBackupRepeater(): Boolean = canReadRepeater != false && companionOta

    /** The backup before the data could not be made (why): the update is paused, 'go on without it' or 'cancel'. */
    var backupFailedAsk by mutableStateOf<String?>(null)

    fun backupFailedContinue() {
        backupFailedAsk = null
        send(skipBackup = true)
    }

    /** 'Cancel' after a failed backup: the paused update is dropped on the repeater (it waits on the normal channel). */
    fun backupFailedCancel() {
        backupFailedAsk = null
        val r = repeater ?: return
        if (!resumable) return   // over Bluetooth the backup goes first: nothing began on the repeater
        work {
            try {
                session(r).abortPaused()
            } finally {
                resumable = false
                clearPaused(r)
            }
        }
    }

    /**
     * The backup step of an update, on the side channel ([keepAlive] keeps the repeater in the update): [makeBackup] with the
     * waits of the side channel the session is on ([radio]: after a fall back from GFSK a slower one). Any failure but a lost companion or Stop is a [BackupFailed].
     */
    private suspend fun backupOnSide(keepAlive: suspend () -> Unit, radio: SideRadio) {
        if (deviceKey(DeviceKind.REPEATER).isEmpty()) return
        backupProgress = null
        if (!companionOta || !RepeaterBackup.supported(companion)) {
            log.add("no backup: the companion does not hand console replies over")
            return
        }
        try {
            // over Bluetooth (next to the phone) the normal waits; on the side channel short ones
            makeBackup(DeviceKind.REPEATER, true, if (companion.bleLink(repeater ?: return) != null) RepeaterBackup.REPLY_MS else sideReplyMs(radio), keepAlive)
        } catch (e: CancellationException) {
            throw e
        } catch (e: io.github.n3tk0.loraota.ble.CompanionError) {
            throw e
        } catch (e: OtaFailed) {
            throw e
        } catch (e: BackupFailed) {
            throw e
        } catch (e: Exception) {
            throw BackupFailed(e.message ?: e.toString())
        }
    }

    /** The wait for a console reply on the side channel: both ways on air, the repeater's 50 ms, Bluetooth. */
    private fun sideReplyMs(r: SideRadio = sideRadio()): Long = ((r.airtime(60) + r.airtime(170)) * 1000).toLong() + 2500

    fun send(skipBackup: Boolean = false) {
        confirmUpdate = false
        work {
            val r = repeater ?: return@work
            val p = patch ?: return@work
            val old = oldImage ?: return@work
            val new = newImage ?: return@work
            done = false
            log.clear()
            OtaService.start(ctx, notifyTitle(), str(R.string.phase_start))
            // the backup once, in the first session (the rescue firmware's, when it goes first) on the side channel
            var backupDone = skipBackup
            val backup: (suspend (suspend () -> Unit, SideRadio) -> Unit) = { ka, radio -> backupOnSide(ka, radio); backupDone = true }
            val after = try {
                rescuePlan?.let { plan ->
                    installingRescue = true
                    try {
                        info = installRescue(r, plan, if (backupDone) null else backup)
                        rescuePlan = null
                    } catch (e: OtaFailed) {
                        if (e.resumable || e.backupFailed) throw e   // it can go on where it stopped, or the backup question
                        rescuePlan = null
                        rescueIssue = RescueIssue(RescueStage.INSTALL, str(e.res, *e.args.toTypedArray()))
                        return@work
                    } catch (e: CancellationException) {
                        throw e
                    } catch (e: io.github.n3tk0.loraota.ble.CompanionError) {
                        throw e
                    } catch (e: Exception) {
                        rescuePlan = null
                        rescueIssue = RescueIssue(RescueStage.INSTALL, e.message ?: e.toString())
                        return@work
                    } finally {
                        installingRescue = false
                    }
                }
                // the settings may change with the firmware: what the backup read stays in the cache until here
                settingsCache.invalidate(hex(r.publicKey))
                session(r, if (backupDone) null else backup).run(old.data, new.data, p, inPlace())
            } catch (e: OtaFailed) {
                resumable = e.resumable
                if (e.resumable) markPaused(r) else clearPaused(r)
                if (e.backupFailed) {   // asked as a question, not shown as an error
                    backupFailedAsk = e.args.firstOrNull()?.toString().orEmpty()
                    return@work
                }
                throw e
            } catch (e: kotlinx.coroutines.CancellationException) {
                // a Stop drops the update on the repeater too (the session sends ABORT)
                resumable = false
                clearPaused(r)
                throw e
            } finally {
                phase = null
                endService()
                settingsCache.invalidate(hex(r.publicKey))   // what the backup read was the old firmware's
            }
            resumable = false
            clearPaused(r)
            done = true
            info = after
            rememberRunning(r, after)
            // the repeater runs the image without the .uf2 padding: the next delta must start from that
            val n = after.imageSize
            oldImage = if (n in 1 until new.data.size && new.data.size - n < 256) Image(new.name, new.data.copyOf(n), new.env) else new
            newImage = null
            patch = null
            message = str(R.string.msg_verified, after.ident.replace('|', ' '))
        }
    }

    // ---- flash ----

    /** The companion's own flash screen, or (repeater) the Bluetooth / Wi-Fi tab of the repeater's screen. */
    fun openFlash(target: FlashTarget) {
        flashStandalone = false
        dfuTarget = null
        if (target == FlashTarget.COMPANION) flashReturn = step
        flashTarget = target
        flashImage = null
        flashPlan = null
        flashPercent = -1
        flashDone = false
        message = ""
        if (target == FlashTarget.COMPANION) step = Step.FLASH
        if (flashUpstream) refreshUpstreamIfStale() else refreshOursIfStale()
    }

    private var flashReturn = Step.REPEATER   // where the companion's flash screen was opened from

    /** The repeater's LoRa tab: the list of releases is refreshed when it is old, as when the page opens. */
    fun showLoraTab() {
        firmwareTab = 0
        refreshOursIfStale()
    }

    /** The repeater's Bluetooth / Wi-Fi tab. */
    fun showFlashTab() {
        firmwareTab = 1
        if (flashTarget != FlashTarget.REPEATER) openFlash(FlashTarget.REPEATER)
        else if (flashUpstream) refreshUpstreamIfStale() else refreshOursIfStale()
    }

    fun closeFlash() {
        if (flashTarget == FlashTarget.COMPANION) {
            // after a flash (or a failed one) the companion is gone: back to the start (or back to Offline if opened from there)
            if (flashDone || flashingCompanion) {
                flashingCompanion = false
                // its link is gone after the flash: no stale connected-companion state behind Back
                if (!flashStandalone) clearDeviceSession()
                devices.clear()
                step = if (flashReturn == Step.OFFLINE || flashReturn == Step.DFU) flashReturn else Step.COMPANION
                scanFinished = false   // the list was cleared above: no scan found nothing
            } else {
                // back where it was opened: the repeater's screen keeps its login and route
                flashTarget = FlashTarget.REPEATER
                flashImage = null
                step = flashReturn
            }
            if (step == Step.OFFLINE) loadOfflineData()
            if (step == Step.DFU) {
                // back to the list: what waits in DFU now (the written one has restarted into its app)
                dfuTarget = null
                dfuScanned = false
                dfuDevices.clear()
            }
        } else if (flashDone) {
            backToRepeaters()   // it restarted with other firmware: log in again
        }
    }

    /**
     * Launches the DFU / Wi-Fi Flash screen directly from `Offline -> Firmware` with [f] preloaded,
     * allowing field flashing of any nRF52 (in bootloader `*_OTA`) or ESP32 (`MeshCore-OTA` AP)
     * without requiring a connected companion.
     */
    fun startDirectOfflineFlash(f: FirmwareFile, standalone: Boolean = false) = work {
        // the DFU file when there is one; the LoRa-OTA .bin only as a Wi-Fi image of an ESP32
        if (!f.hasDfu && !f.hasLoraOta) throw Exception(str(R.string.err_flash_need_dfu))
        val bytes = withContext(Dispatchers.IO) {
            Releases.readCachedFile(f, dfu = f.hasDfu, cache = ctx.filesDir)
                ?: if (f.hasDfu) Releases.downloadDfu(f, ctx.filesDir) else Releases.download(f, ctx.filesDir)
        }
        // the target is not the logged-in repeater, so the image itself decides (ESP32 magic byte)
        if (!f.hasDfu && !f.plainBinFlashable(null, Releases.isEsp32Image(bytes))) {
            throw Exception(str(R.string.err_flash_need_dfu))
        }
        val name = (if (f.hasDfu) f.dfu else f.file).ifEmpty { "${f.env}.bin" }
        dfuTarget = null
        flashReturn = step
        flashStandalone = standalone
        flashTarget = FlashTarget.COMPANION
        flashSource = Source.RELEASES
        flashUpstream = false
        flashPlan = null
        flashPercent = -1
        flashDone = false
        flashImage = FlashImage(name, bytes, f.env, f.version.ifEmpty { f.release }, release = f)
        step = Step.FLASH
    }

    /** How many firmware with LoRa OTA are for other boards than the one the repeater runs (hidden from the list); 0 if its board is unknown. */
    fun otherBoardCount(): Int {
        val env = runningEnv() ?: return 0
        return allFirmware.count { it.hasLoraOta && it.env != env }
    }

    /** The release (else the version) the logged-in repeater runs, for "What's new"; null when it did not say. */
    fun repeaterRunningLabel(): String? = info?.let { i ->
        val u = io.github.n3tk0.loraota.tools.RepeaterUpdates
        u.fromIdent(i.ident, hex(i.imageSha), 0L)?.let { u.currentLabel(it, releases) }
    }

    /** The same for the device the flash screen writes to; null for one found in DFU mode (it does not say). */
    fun flashRunningLabel(): String? = when {
        dfuTarget != null || isStandaloneFlash -> null
        flashTarget == FlashTarget.COMPANION -> flashCompanionDevice?.address?.let { companionRunning(it) }?.takeIf { !it.stock }?.let { c ->
            val u = io.github.n3tk0.loraota.tools.RepeaterUpdates
            val env = u.companionEnv(c.model, c.env.ifEmpty { null }, releases) ?: c.env
            u.currentLabel(c.copy(env = env).asRunning(), releases, needOta = false)
        }
        else -> repeaterRunningLabel()
    }

    /** Releases that fit: the right role, and for a repeater whose chip is known the right file type. */
    fun flashCandidates(): List<FirmwareFile> {
        dfuTarget?.let { return dfuCandidates(it) }
        val platform = info?.platform
        val running = runningEnv()
        val offlineFlash = flashTarget == FlashTarget.COMPANION && flashCompanionDevice == null
        val selectedEnv = flashImage?.env
        return (if (flashUpstream) upstream else allFirmware).filter {
            if (offlineFlash) {
                it.hasDfu || it.plainBinFlashable(platform)
            } else {
                it.hasDfu && when (flashTarget) {
                    FlashTarget.COMPANION -> BoardCheck.fitsCompanion(it.env) && it.dfuIsZip
                    FlashTarget.REPEATER -> BoardCheck.role(it.env) == Role.REPEATER && when (platform) {
                        OtaProtocol.PLATFORM_NRF52 -> it.dfuIsZip
                        OtaProtocol.PLATFORM_ESP32 -> !it.dfuIsZip
                        else -> true
                    }
                }
            }
        }.sortedBy {
            // the board it runs now (or the preselected board in offline flash) first
            val same = when {
                offlineFlash -> selectedEnv != null && it.env == selectedEnv
                flashTarget == FlashTarget.COMPANION -> BoardCheck.matches(it.env, companionModel) == true
                else -> it.env == running
            }
            if (same) 0 else 1
        }
    }

    /**
     * For a device picked on the Bluetooth DFU screen: DFU .zip files of the chosen role, sorted, none hidden (a
     * name may not tell every board it can be: L1 1W / E-Ink, Ikoka with the XIAO's name). First the build last
     * written there, then its board, then the ones its name cannot tell, then the rest; newest first in each.
     */
    private fun dfuCandidates(d: io.github.n3tk0.loraota.flash.DfuDevice): List<FirmwareFile> {
        val remembered = flashedEnv(d.address)
        return (if (flashUpstream) upstream else allFirmware).filter {
            it.hasDfu && it.dfuIsZip && BoardCheck.role(it.env) == dfuRole &&
                (dfuRole != Role.COMPANION || BoardCheck.fitsCompanion(it.env))
        }.sortedBy {
            when {
                it.env == remembered -> 0
                else -> when (BoardCheck.fitsDfuName(it.env, d.name)) { true -> 1; null -> 2; false -> 3 }
            }
        }
    }

    /** The Bluetooth DFU screen (⋮ menu): devices waiting in DFU mode near by, the strongest first. */
    fun openDfu() {
        // from the flash screen of a DFU device: back where the DFU screen was opened from; from another flash screen: there
        // (a flash screen that was itself opened from the DFU mode must not make the DFU mode return to itself)
        val from = if (step == Step.FLASH) flashReturn else step
        if (step != Step.DFU && !(step == Step.FLASH && dfuTarget != null) && from != Step.DFU) dfuReturn = from
        dfuTarget = null
        dfuScanned = false
        dfuDevices.clear()
        message = ""
        step = Step.DFU
        refreshOursIfStale()
        scanDfu()
    }

    /** The unified flash screen's "Connected device" in its DFU mode: there is a repeater or a companion to write to. */
    val canShowConnectedFlash: Boolean get() = hasCompanionConnection || dfuReturn == Step.UPDATE

    /**
     * "Connected device" while the screen is in DFU mode: back to the repeater's Firmware tab it was opened from,
     * else the connected companion's flash screen.
     */
    fun showConnectedFlash() {
        if (busy) return
        if (dfuReturn != Step.UPDATE && hasCompanionConnection) openFlash(FlashTarget.COMPANION) else closeDfu()
    }

    fun closeDfu() {
        dfuTarget = null
        step = dfuReturn
        if (step == Step.OFFLINE) loadOfflineData()
    }

    /** A device on the Bluetooth DFU screen: the flash screen for it, with the newest firmware for its board picked. */
    fun pickDfuDevice(d: io.github.n3tk0.loraota.flash.DfuDevice) {
        if (busy) return
        dfuTarget = d
        // a write that broke off on this device: the same image again, and its role
        val retry = flashRetry?.takeIf { sameOrPlusOne(it.address, d.address) }
        // its role: what broke off there, else what was written there last
        val known = retry?.image?.env ?: flashedEnv(d.address)
        dfuRole = known?.let { BoardCheck.role(it) }?.takeIf { it != Role.OTHER } ?: dfuRole
        flashReturn = Step.DFU
        flashStandalone = true
        flashTarget = FlashTarget.COMPANION
        flashSource = Source.RELEASES
        flashUpstream = false
        flashPlan = null
        flashPercent = -1
        flashDone = false
        flashImage = retry?.image
        message = ""
        step = Step.FLASH
        if (flashImage == null) autoPickDfu()
    }

    /** Repeater / Companion / Room server above the list for a DFU device: the newest for its board is picked again. */
    fun chooseDfuRole(r: Role) {
        if (dfuRole == r) return
        dfuRole = r
        flashImage = null
        autoPickDfu()
    }

    // the newest release of the build last written to this device, once the list is there; nothing remembered:
    // nothing picked (one bootloader name can be several boards: Xiao / Ikoka, ProMicro / Faketec, L1 / L1 1W / E-Ink)
    private fun autoPickDfu() {
        val d = dfuTarget ?: return
        val env = flashedEnv(d.address) ?: return
        viewModelScope.launch {
            if (!flashUpstream && (releases.isEmpty() || Releases.isStale(releasesLoadedAt))) loadReleases().join()
            if (dfuTarget !== d || flashImage != null || busy) return@launch
            val f = dfuCandidates(d).firstOrNull { it.env == env } ?: return@launch
            pickFlashRelease(f)
        }
    }

    private fun sameOrPlusOne(a: String?, b: String): Boolean {
        if (a == null || a.length != 17 || b.length != 17) return false
        if (a.equals(b, ignoreCase = true)) return true
        if (!a.substring(0, 15).equals(b.substring(0, 15), ignoreCase = true)) return false
        val x = a.substring(15).toIntOrNull(16) ?: return false
        val y = b.substring(15).toIntOrNull(16) ?: return false
        return (x + 1) and 0xFF == y || (y + 1) and 0xFF == x
    }

    /** 'Ours' / 'Upstream' above the releases of the flash screen. */
    fun showUpstream(on: Boolean) {
        flashUpstream = on
        if (on) refreshUpstreamIfStale() else refreshOursIfStale()
    }

    /** The same for the upstream list: one load at a time. */
    fun loadUpstream(): Job {
        upstreamJob?.takeIf { it.isActive }?.let { return it }
        return doLoadUpstream().also { upstreamJob = it }
    }

    private fun doLoadUpstream() = viewModelScope.launch {
        Releases.apiToken = tokens.get()
        upstreamError = null
        val list = runCatching { withContext(Dispatchers.IO) { Releases.list(Releases.UPSTREAM_REPO, ctx.filesDir) } }
        upstream = list.getOrNull() ?: withContext(Dispatchers.IO) { Releases.cached(Releases.UPSTREAM_REPO, ctx.filesDir) }
        if (list.isSuccess) upstreamLoadedAt = System.currentTimeMillis()
        if (list.isFailure) upstreamError = releasesWhy(list.exceptionOrNull())   // shown in ReleasesErrorCard
    }

    fun pickFlashRelease(f: FirmwareFile) = work {
        if (!f.hasDfu && !f.plainBinFlashable(info?.platform)) throw Exception(str(R.string.err_flash_need_dfu))
        val data = withContext(Dispatchers.IO) {
            if (f.hasDfu) Releases.downloadDfu(f, ctx.filesDir) else Releases.download(f, ctx.filesDir)
        }
        flashImage = FlashImage(if (f.hasDfu) f.dfu else f.file, data, f.env, f.version.ifEmpty { f.release }, release = f)
    }

    fun pickFlashFile(uri: Uri) = work {
        val data = withContext(Dispatchers.IO) { ctx.contentResolver.openInputStream(uri)!!.use { it.readBytes() } }
        val name = fileName(uri)
        flashImage = if (name.endsWith(".uf2", ignoreCase = true)) {
            // the USB drive's file: made into the Bluetooth DFU .zip here
            val (zip, start) = runCatching {
                withContext(Dispatchers.Default) {
                    io.github.n3tk0.loraota.flash.Uf2.toDfuZip(data) to io.github.n3tk0.loraota.flash.Uf2.appStart(data)
                }
            }
                .getOrElse {
                    if (it is CancellationException) throw it
                    throw Exception(str(R.string.err_flash_uf2, it.message ?: ""))
                }
            FlashImage(name.dropLast(4) + ".zip", zip, null, uf2Start = start)
        } else FlashImage(name, data, null)
    }

    /** 'Flash': checks the file, wakes the repeater's DFU mode (or scans directly if offline) and asks before writing. */
    fun flashCheck() = work {
        val img = flashImage ?: return@work
        val warnings = ArrayList<String>()
        val zipData = img.data.size > 2 && img.data[0] == 'P'.code.toByte() && img.data[1] == 'K'.code.toByte()
        if (img.isZip != zipData) throw Exception(str(R.string.err_flash_bad_file))
        if (img.name.endsWith("-merged.bin", ignoreCase = true)) throw Exception(str(R.string.err_flash_need_bin))
        val env = img.env
        if (env == null) warnings.add(str(R.string.warn_board_unknown))

        if (flashTarget == FlashTarget.COMPANION) {
            val dev = flashCompanionDevice
            if (dev != null) {
                if (!img.isZip) throw Exception(str(R.string.err_flash_need_zip))
                requireBattery(try {
                    companion.batteryMv()
                } catch (e: CancellationException) {
                    throw e
                } catch (_: Exception) {
                    null   // does not say: allowed
                })
                if (env != null && !BoardCheck.fitsCompanion(env)) warnings.add(str(R.string.warn_not_companion, env))
                boardWarning(env, companionModel)?.let { warnings.add(it) }
                autoBackup(DeviceKind.COMPANION)?.let { warnings.add(it) }
                working = str(R.string.working_bootloader)
                val bl = checkBootloader { companion.cli(it) }
                if (bl.gdfu) throw Exception(str(R.string.err_flash_gdfu))   // no Bluetooth DFU in it: nothing to send to
                val stock = bl.stock
                if (stock) warnings.add(str(R.string.warn_stock_bootloader))
                checkSoftDevice(img, bl.softDevice, companionModel)
                flashPlan = FlashPlan(img, "$companionName (${dev.address})", dev.address, warnings, companionName,
                    stockBootloader = stock)
                return@work
            }
            // Standalone offline flash (no companion connected):
            // - ESP32 .bin -> connects directly to the device's "MeshCore-OTA" Wi-Fi access point
            // - nRF52 .zip -> scans directly over BLE for a device advertising in DFU mode (*_OTA / DfuTarg)
            dfuTarget?.let { d ->
                // picked on the Bluetooth DFU screen: it already waits there, nothing to wake and no scan
                if (!img.isZip) throw Exception(str(R.string.err_flash_need_zip))
                checkSoftDevice(img, null, d.name)
                boardWarning(env, d.name)?.let { warnings.add(it) }
                if (BoardCheck.isBootloaderName(d.name)) warnings.add(str(R.string.warn_dfu_waiting, d.name))
                flashPlan = FlashPlan(img, "${d.name} (${d.address})", d.address, warnings, d.name, fromLora = false)
                return@work
            }
            if (!img.isZip) {
                warnings.add(str(R.string.warn_wifi))
                flashPlan = FlashPlan(img, WifiOta.SSID, null, warnings)
                return@work
            }
            working = str(R.string.working_scan)
            val devices = BleDfu.scan(ctx, 12_000)
            val d = devices.firstOrNull() ?: throw Exception(str(R.string.err_no_dfu))
            if (devices.size > 1) warnings.add(str(R.string.warn_many_dfu, devices.size, d.name))
            checkSoftDevice(img, null, d.name)
            boardWarning(env, d.name)?.let { warnings.add(it) }
            flashPlan = FlashPlan(img, "${d.name} (${d.address})", d.address, warnings, d.name)
            return@work
        }

        val r = repeater ?: return@work
        ensureOtaChecked(r)   // the chip (nRF52 / ESP32) is what the OTA answer says
        when (info?.platform) {
            OtaProtocol.PLATFORM_NRF52 -> if (!img.isZip) throw Exception(str(R.string.err_flash_need_zip))
            OtaProtocol.PLATFORM_ESP32 -> if (img.isZip) throw Exception(str(R.string.err_flash_need_bin))
        }
        if (env != null && BoardCheck.role(env) != Role.REPEATER) warnings.add(str(R.string.warn_not_repeater, env))
        val running = runningEnv()
        if (env != null && running != null && env != running) warnings.add(str(R.string.warn_not_running, running, env))
        if (img.isZip) {
            // the battery from a sensor when there is one (a stock board's own reading can be bogus), else the status;
            // a sensor current that says it charges lets it through
            val sb = sensorBattery
            val charging = sb != null && sb.signed && sb.amps > 0
            if (!charging) requireBattery(sb?.let { (it.volts * 1000).toInt() } ?: status?.battMv)
        }
        // before `start ota`: afterwards the repeater is in its bootloader
        autoBackup(DeviceKind.REPEATER)?.let { warnings.add(it) }

        if (!img.isZip) {
            // ESP32: nothing tells the board before the write
            if (running == null) warnings.add(str(R.string.warn_wifi))
            flashPlan = FlashPlan(img, WifiOta.SSID, null, warnings)
            return@work
        }
        // nRF52: a stock bootloader cannot take a broken write again over Bluetooth (USB only): say so first
        working = str(R.string.working_bootloader)
        val bl = try {
            checkBootloader { RepeaterBackup.ask(companion, r, it) }
        } finally {
            withContext(NonCancellable) { runCatching { companion.captureCli(0) } }
        }
        // GDFU: `start ota` would reboot it into its GFSK bootloader and Bluetooth DFU would wait in vain
        if (bl.gdfu) throw Exception(str(R.string.err_flash_gdfu_repeater))
        val stock = bl.stock
        if (stock) warnings.add(str(R.string.warn_stock_bootloader))
        // before `start ota`: what the bootloader says, else the board of the firmware it runs
        checkSoftDevice(img, bl.softDevice, running)
        // nRF52: `start ota` over LoRa, then the repeater shows up over Bluetooth as <BOARD>_OTA
        var devices = emptyList<io.github.n3tk0.loraota.flash.DfuDevice>()
        // the repeater takes one Bluetooth connection: ours would keep the DFU client out
        closeBle(sayStop = false)
        try {
            for (attempt in 1..2) {
                working = str(R.string.working_start_ota)
                companion.sendRemoteCli(r, "start ota")
                working = str(R.string.working_scan)
                devices = BleDfu.scan(ctx, if (attempt == 1) 12_000 else 15_000)
                if (devices.isNotEmpty()) break
            }
        } catch (e: kotlinx.coroutines.CancellationException) {
            leaveDfuMode()   // Stop or Back while it may already be in DFU mode
            throw e
        }
        val d = devices.firstOrNull() ?: run {
            leaveDfuMode()   // it may have got the command and only be out of Bluetooth range
            throw Exception(str(R.string.err_no_dfu))
        }
        if (devices.size > 1) warnings.add(str(R.string.warn_many_dfu, devices.size, d.name))
        try {
            checkSoftDevice(img, bl.softDevice, running, d.name)
        } catch (e: Exception) {
            leaveDfuMode()   // nothing was written: let it start its firmware again
            throw e
        }
        boardWarning(env, d.name, variantKnown = env == running)?.let { warnings.add(it) }
        flashPlan = FlashPlan(img, "${d.name} (${d.address})", d.address, warnings, d.name, stockBootloader = stock)
    }

    /**
     * What the device says of its bootloader. [stock]: a stock Adafruit one (or another not OTAFIX-based), which after
     * a broken Bluetooth write waits on USB only (OTAFIX and ours wait in Bluetooth DFU). [softDevice]: "S140 7.3.0",
     * null when it did not say.
     */
    private class BootloaderCheck(val stock: Boolean, val softDevice: String?, val gdfu: Boolean = false)

    /** `bootloader` first (our firmware), else `get bootloader.ver` (upstream); not stock when neither tells. */
    private suspend fun checkBootloader(ask: suspend (String) -> String?): BootloaderCheck {
        suspend fun line(cmd: String): String? = try {
            ask(cmd)
        } catch (e: CancellationException) {
            throw e
        } catch (_: Exception) {
            null
        }
        line(BootloaderInfo.COMMAND)?.let { BootloaderInfo.parse(it) }?.let {
            return BootloaderCheck(it.kind == BootloaderInfo.Kind.ADAFRUIT || it.kind == BootloaderInfo.Kind.OTHER, it.softDevice, it.gdfu)
        }
        val ver = line("get bootloader.ver")?.trim()?.removePrefix(">")?.trim() ?: return BootloaderCheck(false, null)
        if (ver.isEmpty() || ver.equals("unknown", true) || ver.contains("unknown", true) || ver.startsWith("Err", true)) {
            return BootloaderCheck(false, null)
        }
        if (BootloaderInfo.isGdfuVersion(ver)) return BootloaderCheck(false, null, gdfu = true)
        return BootloaderCheck(!ver.contains("OTAFIX", ignoreCase = true), null)
    }

    /**
     * Stops before anything is written when the image needs the other SoftDevice: the bootloader would erase
     * the firmware first and refuse the image after (the device is left with none). [names]: the device's
     * board names, best first, for when the bootloader did not say.
     */
    private fun checkSoftDevice(img: FlashImage, bootloaderSd: String?, vararg names: String?) {
        if (!img.isZip) return
        SoftDevice.mismatch(img.data, img.uf2Start, img.env, bootloaderSd, names.toList())?.let { (device, image) ->
            throw Exception(str(R.string.err_flash_softdevice, device, image))
        }
    }

    /** 'Try again' after a broken Bluetooth flash: to the same device (or its bootloader on address + 1), no LoRa. */
    fun flashRetryNow() {
        val p = flashRetry ?: return
        flashPlan = p
        flashStart()
    }

    /** 'Find devices in DFU': a repeater left in its bootloader by a broken update does not answer over LoRa. */
    fun scanDfu() = work {
        working = str(R.string.working_scan)
        dfuDevices.clear()
        dfuDevices.addAll(BleDfu.scan(ctx, 10_000))
        dfuScanned = true
    }

    /** A device from that list: the 'are you sure' for the picked firmware, nothing sent over LoRa. */
    fun flashToDfuDevice(d: io.github.n3tk0.loraota.flash.DfuDevice) = work {
        val img = flashImage ?: throw Exception(str(R.string.dfu_pick_first))
        if (!img.isZip) throw Exception(str(R.string.err_flash_need_zip))
        val warnings = ArrayList<String>()
        val env = img.env
        checkSoftDevice(img, null, d.name)
        if (env == null) warnings.add(str(R.string.warn_board_unknown))
        else boardWarning(env, d.name)?.let { warnings.add(it) }
        if (BoardCheck.isBootloaderName(d.name)) warnings.add(str(R.string.warn_dfu_waiting, d.name))
        flashPlan = FlashPlan(img, "${d.name} (${d.address})", d.address, warnings, d.name, fromLora = false)
    }

    /**
     * A clear mismatch, or a variant build (E-Ink, 1W) that the device's name cannot confirm.
     * [variantKnown]: the board already runs this very env, so its variant is not in doubt.
     */
    private fun boardWarning(env: String?, device: String, variantKnown: Boolean = false): String? {
        if (env == null || device.isBlank()) return null
        val variant = if (!variantKnown && BoardCheck.variantOf(env) != null) str(R.string.warn_board_variant, device, env) else null
        // a bootloader's "<BOARD>_DFU" name by its own table (one name for several boards: the variant is not known)
        return when (BoardCheck.fitsDfuName(env, device)) {
            false -> str(R.string.warn_board, device, env)
            null -> variant
            true -> if (BoardCheck.isBootloaderName(device)) variant else null
        }
    }

    /** Refuses a Bluetooth DFU below 3.7 V; an unknown ([mv] null or 0) battery is allowed. */
    private fun requireBattery(mv: Int?) {
        if (mv != null && mv in 1 until 3700) throw Exception(str(R.string.err_battery_low))
    }

    /** 'Cancel' on the dialog: an nRF52 repeater already advertises its DFU mode, a restart ends that. */
    fun flashCancel() {
        val p = flashPlan ?: return
        flashPlan = null
        if (flashTarget == FlashTarget.REPEATER && p.address != null && p.fromLora) leaveDfuMode()
    }

    private fun leaveDfuMode() {
        val r = repeater ?: return
        viewModelScope.launch { runCatching { companion.sendRemoteCli(r, "reboot") } }
    }

    // ---- the phone's own firmware history of a device (DFU .zip files), for 'Restore previous firmware' ----

    /** The history's key: the connected companion's / the logged-in repeater's public key, else the BLE [address]. */
    private fun historyKey(address: String?, fromLora: Boolean = true): String? {
        if (flashTarget == FlashTarget.COMPANION && flashCompanionDevice != null) {
            deviceKey(DeviceKind.COMPANION).takeIf { it.isNotEmpty() }?.let { return it }
        }
        if (flashTarget == FlashTarget.REPEATER && fromLora) deviceKey(DeviceKind.REPEATER).takeIf { it.isNotEmpty() }?.let { return it }
        return address?.takeIf { it.isNotEmpty() }
    }

    /** The key of the device the flash screen is on now (null: nothing known to key by). */
    private fun screenHistoryKey(): String? = dfuTarget?.let { historyKey(it.address, fromLora = false) }
        ?: if (flashTarget == FlashTarget.COMPANION && flashCompanionDevice == null) null else historyKey(null)

    /** The previous firmware kept for the device of the flash screen, if any. */
    fun dfuPrevious(): io.github.n3tk0.loraota.flash.DfuHistory.Entry? {
        val dir = previousDir() ?: return null
        return io.github.n3tk0.loraota.flash.DfuHistory.read(dir).previous
    }

    /** The history folder with a previous firmware for the flash screen's device: its key, or the bootloader's address
     *  next to it (app address + 1, or the other way round). */
    private fun previousDir(): java.io.File? {
        val key = screenHistoryKey() ?: return null
        return io.github.n3tk0.loraota.flash.DfuHistory.lookupKeys(key)
            .map { io.github.n3tk0.loraota.flash.DfuHistory.dirFor(ctx.filesDir, it) }
            .firstOrNull { io.github.n3tk0.loraota.flash.DfuHistory.read(it).previous != null }
    }

    var restorePrevAsk by mutableStateOf(false)

    /** After the confirmation: the kept zip as the chosen image, then the usual flash check and its dialog. */
    fun restorePrevious() {
        restorePrevAsk = false
        val dir = previousDir() ?: return
        val e = io.github.n3tk0.loraota.flash.DfuHistory.read(dir).previous ?: return
        val data = runCatching { io.github.n3tk0.loraota.flash.DfuHistory.previousZip(dir).readBytes() }.getOrNull() ?: return
        flashImage = FlashImage(e.name, data, e.env, e.version)
        flashCheck()
    }

    private fun recordDfuHistory(p: FlashPlan) {
        val key = historyKey(p.address, p.fromLora) ?: return
        val dir = io.github.n3tk0.loraota.flash.DfuHistory.dirFor(ctx.filesDir, key)
        runCatching {
            io.github.n3tk0.loraota.flash.DfuHistory.record(dir, p.image.data, p.image.label, p.image.env, p.image.version,
                p.image.name, System.currentTimeMillis())
        }
    }

    fun flashStart() {
        val p = flashPlan ?: return
        flashPlan = null
        repeater?.let { settingsCache.invalidate(hex(it.publicKey)) }   // the settings may change with the firmware
        work {
            flashPercent = 0
            try {
                if (p.address != null) flashBle(p) else flashWifi(p.image)
                if (flashRetry != null) keepRetry(null)
                p.address?.let { a -> p.image.env?.let { rememberFlashed(a, it) } }
            } catch (e: StagedFailed) {
                throw Exception(str(R.string.err_flash_staged, e.message ?: ""))
            } catch (e: FlashFailed) {
                // its bootloader may now wait in DFU mode (an OTAFIX one does, also after a restart): straight there next time
                if (p.address != null) keepRetry(FlashPlan(p.image, p.device, p.address, emptyList(), p.name, fromLora = false))
                throw Exception(str(R.string.err_flash, e.message ?: ""))
            } finally {
                flashPercent = -1
            }
            flashDone = true
            if (flashTarget == FlashTarget.REPEATER) repeater?.let { settingsCache.invalidate(hex(it.publicKey)) }
            message = str(if (flashTarget == FlashTarget.COMPANION && flashCompanionDevice != null) R.string.msg_flash_done_companion else R.string.msg_flash_done)
        }
    }

    private suspend fun flashBle(p: FlashPlan) {
        val address = p.address ?: return
        val zip = java.io.File(ctx.cacheDir, "flash.zip")
        withContext(Dispatchers.IO) { zip.writeBytes(p.image.data) }
        // the connected companion itself (bond kept), not a device picked from 'Find devices in DFU'
        val isConnectedCompanion = flashTarget == FlashTarget.COMPANION && flashCompanionDevice != null &&
            address.equals(flashCompanionDevice?.address, ignoreCase = true)
        working = str(R.string.working_flash)
        val t0 = System.currentTimeMillis()
        flashLog = emptyList()
        val log = { m: String ->
            val line = "%.1f %s".format(java.util.Locale.ROOT, (System.currentTimeMillis() - t0) / 1000.0, m)
            viewModelScope.launch { flashLog = (flashLog + line).takeLast(300) }
            Unit
        }
        log("${p.name} $address, ${p.image.data.size} B")
        if (isConnectedCompanion) {
            // our firmware with room: staged over its own link, the old firmware runs until the new one is checked
            if (stagedCompanion(p, log)) return
            // the DFU library needs the device to itself
            flashingCompanion = true
            link.closeAndRefresh()
            delay(1500)
        }
        flashSavingBackup = false
        try {
            BleDfu.flash(
                ctx, address, p.name, zip, isConnectedCompanion, log, { flashPercent = it },
                savingBackup = { flashSavingBackup = it },
                confirmRemoveBond = { askRemoveBond() },
            )
        } finally {
            flashSavingBackup = false
        }
        withContext(Dispatchers.IO) { recordDfuHistory(p) }
    }

    /** A staged update that broke after the companion took it: its old firmware still runs, no DFU retry card. */
    private class StagedFailed(msg: String) : Exception(msg)

    /**
     * Our companion with room for the new image next to the running one: the image goes over its own link as LoRa
     * OTA packets, staged and checked, the old firmware runs until then (a cut link changes nothing). False when it
     * has no such command or no room: the caller goes on with the Bluetooth DFU.
     */
    private suspend fun stagedCompanion(p: FlashPlan, log: (String) -> Unit): Boolean {
        val dev = flashCompanionDevice ?: return false
        val ota = io.github.n3tk0.loraota.ota.CompanionOtaLink(companion)
        val new = try {
            io.github.n3tk0.loraota.flash.PickedImage.app(p.image.data)
        } catch (_: IllegalArgumentException) {
            return false
        }
        val i = ota.ota(OtaProtocol.info(), 15_000)?.let { OtaProtocol.parse(it) }
            ?.takeIf { it.op == OtaProtocol.OP_INFO && it.status == 0 }?.let { OtaProtocol.parseInfo(it) }
        if (i == null || i.platform != OtaProtocol.PLATFORM_NRF52) {
            log("no staged update in this companion firmware: Bluetooth DFU")
            return false
        }
        // the patch is made from nothing (the whole image, compressed): no copy of the running firmware needed
        val patch = try {
            withContext(Dispatchers.Default) { DeltaGenerator.create(ByteArray(0), new) }
        } catch (e: CancellationException) {
            throw e
        } catch (_: Throwable) {
            return false
        }
        val inPlace = i.inPlace(new.size)
        if (!i.fits(new.size)) {
            log("no room for a staged update (${new.size} B, room ${i.maxNew} B): Bluetooth DFU")
            return false
        }
        log("staged update over the companion's link: ${patch.size} B")
        var begun = false
        try {
            io.github.n3tk0.loraota.ota.runLinkUpdate(ota, i.imageSha, new, patch, inPlace, "companion", log,
                { ph, _ -> if (ph == Phase.RESTART) { flashingCompanion = true; working = str(R.string.working_restart_companion) } },
                { sent, total -> flashPercent = if (total > 0) sent * 100 / total else 0 },
                { begun = it }) {
                // it restarts and the bootloader copies: connect again and ask what runs
                var after: OtaProtocol.Info? = null
                for (attempt in 1..4) {
                    val ok = try {
                        link.connect(dev) && run { companion.start(); true }
                    } catch (e: CancellationException) {
                        throw e
                    } catch (_: Exception) {
                        false
                    }
                    if (ok) {
                        after = ota.ota(OtaProtocol.info(), 15_000)?.let { OtaProtocol.parse(it) }
                            ?.takeIf { it.op == OtaProtocol.OP_INFO && it.status == 0 }?.let { OtaProtocol.parseInfo(it) }
                        if (after != null) break
                    }
                    delay(10_000)
                }
                after ?: throw io.github.n3tk0.loraota.ota.OtaFailed(R.string.err_after_restart)
            }
        } catch (e: io.github.n3tk0.loraota.ota.OtaFailed) {
            if (!begun) {   // it did not take the BEGIN (no room in the end, battery...): the DFU way
                log("staged update refused: Bluetooth DFU")
                return false
            }
            // the texts are a repeater's: the same holds for the companion
            val why = str(e.res, *e.args.toTypedArray()).replace("Repeater-ът", "Companion-ът").replace("repeater-а", "companion-а")
                .replace("The repeater", "The companion").replace("the repeater", "the companion")
            flashingCompanion = true
            withContext(NonCancellable) { runCatching { link.closeAndRefresh() } }
            throw StagedFailed(why)
        } catch (e: Throwable) {
            flashingCompanion = true   // broken after the BEGIN: the screen forgets this link (connect again)
            withContext(NonCancellable) { runCatching { link.closeAndRefresh() } }
            throw e
        }
        flashingCompanion = true   // done: back to the start, connect again
        withContext(NonCancellable) { runCatching { link.closeAndRefresh() } }
        return true
    }

    private suspend fun flashWifi(img: FlashImage) {
        val r = repeater
        if (r != null) {
            working = str(R.string.working_start_ota)
            companion.sendRemoteCli(r, "start ota")
            if (info == null) {
                // a stock repeater does not say its chip: an nRF52 shows up over Bluetooth instead of Wi-Fi
                working = str(R.string.working_scan)
                if (BleDfu.scan(ctx, 8_000).isNotEmpty()) {
                    leaveDfuMode()
                    throw Exception(str(R.string.err_flash_is_nrf))
                }
            } else delay(5000)   // the access point comes up
        }
        working = str(R.string.working_wifi)
        val (network, release) = WifiOta.join(ctx, 60_000)
            ?: throw Exception(str(if (Build.VERSION.SDK_INT < 29) R.string.err_no_wifi_manual else R.string.err_no_wifi))
        try {
            working = str(R.string.working_flash)
            WifiOta.upload(network, img.data) { flashPercent = it }
        } finally {
            release()
        }
    }

    // ---- a queue: several repeaters updated one after another ----

    private val queuePrefs get() = ctx.getSharedPreferences("ota_queue", Context.MODE_PRIVATE)
    /** The queue being run or cut short (kept on the phone), or the last one finished (its report). */
    var queue by mutableStateOf(OtaQueueState.fromJson(queuePrefs.getString("state", null)))
    val queuePicked = mutableStateMapOf<String, Boolean>()   // repeaters ticked for a new queue, by key
    var queueRelease by mutableStateOf<String?>(null)
    var queueCurrent by mutableStateOf<QueueEntry?>(null)
    private var queueReturn = Step.REPEATER

    private fun saveQueue() {
        val q = queue
        queuePrefs.edit().apply { if (q == null) remove("state") else putString("state", q.toJson()) }.apply()
    }

    fun openQueue() {
        queueReturn = step
        message = ""
        step = Step.QUEUE
        refreshOursIfStale()
    }

    fun closeQueue() {
        job?.cancel()
        queueAsk = false   // the confirmation must not come back by itself when the page is opened again
        step = queueReturn
    }

    /** The queue's choices: releases with LoRa OTA files, (release, label). */
    fun queueReleases() = OtaQueueState.releases(allFirmware)

    /** Repeaters the queue can take: those with a password kept from an earlier login, nearest first. */
    fun queueCandidates(): List<Contact> = OtaQueueState.order(repeaters.filter { hasSavedPassword(it) }, { it.hops }, { it.name })

    /** Repeaters it cannot take yet (no kept password): shown greyed, with how to fix it. */
    fun queueNoPassword(): List<Contact> = repeaters.filter { !hasSavedPassword(it) }.sortedBy { it.name.lowercase() }

    /** The confirmation before a new queue starts (the list, the release, that it takes hours). */
    var queueAsk by mutableStateOf(false)

    fun startQueue() {
        queueAsk = false
        val rel = queueRelease ?: return
        val label = queueReleases().firstOrNull { it.first == rel }?.second ?: rel
        val picked = queueCandidates().filter { queuePicked[hex(it.publicKey)] == true }
        if (picked.isEmpty()) return
        queue = OtaQueueState(rel, label, picked.map { QueueEntry(hex(it.publicKey), it.name) })
        saveQueue()
        runQueue()
    }

    fun retryQueue() {
        val q = queue ?: return
        q.retryFailed()
        queue = OtaQueueState(q.release, q.label, q.entries)
        saveQueue()
        runQueue()
    }

    /** A finished (or unwanted) queue: gone, the screen is back to picking. */
    fun clearQueue() {
        queue = null
        saveQueue()
    }

    fun runQueue() = work {
        val q = queue ?: return@work
        if (!companionCanOta) throw Exception(str(R.string.q_stock_companion))
        if (releases.isEmpty()) loadReleases().join()
        // one foreground service (and wake lock) for the whole queue: the next repeater's login, download and
        // backup run with the screen off too, and Android does not let an app in the background start one again
        OtaService.start(ctx, notifyTitle(), str(R.string.phase_start))
        try {
            while (true) {
                val e = q.next ?: break
                queueCurrent = e
                val (result, note) = queueOne(q, e)
                e.result = result
                e.note = note
                queue = OtaQueueState(q.release, q.label, q.entries)   // a new object: the screen redraws
                saveQueue()
            }
        } finally {
            queueCurrent = null
            repeater = null
            info = null
            phase = null
            endService()
        }
        message = str(R.string.q_report, q.count(QueueResult.DONE), q.count(QueueResult.CURRENT),
            q.count(QueueResult.SKIPPED), q.count(QueueResult.FAILED))
        messageIsError = q.count(QueueResult.FAILED) > 0
    }

    /** One repeater: log in, check, back up, update. Stop (a cancel) leaves it pending, to go on with later. */
    private suspend fun queueOne(q: OtaQueueState, e: QueueEntry): Pair<QueueResult, String> {
        val c = repeaters.firstOrNull { hex(it.publicKey) == e.key } ?: return QueueResult.SKIPPED to str(R.string.q_not_found)
        val pw = savedPassword(c) ?: return QueueResult.SKIPPED to str(R.string.q_no_password)
        repeater = c
        info = null
        sent = 0
        total = 0
        log.clear()
        val learned = try {
            signIn(c, pw, interactive = false)
        } catch (x: kotlinx.coroutines.CancellationException) {
            throw x
        } catch (x: Exception) {
            return QueueResult.FAILED to (x.message ?: x.toString())
        }
        val r = learned ?: c
        repeater = r
        try {
            if (learned?.hops != 0) return QueueResult.SKIPPED to str(R.string.q_not_direct)
            working = str(R.string.working_ota)
            val i = try {
                session(r).info(OTA_CHECK_MS, 2)
            } catch (x: OtaFailed) {
                return QueueResult.SKIPPED to if (x.res == R.string.err_no_answer) str(R.string.q_no_ota) else str(x.res, *x.args.toTypedArray())
            }
            info = i
            rememberRunning(r, i)
            if (i.state == OtaProtocol.STATE_PAUSED) markPaused(r) else clearPaused(r)
            if (!i.enabled) return QueueResult.SKIPPED to str(R.string.q_ota_off)
            val sha = hex(i.imageSha)
            // not in the loaded lists: the older releases too (the find is kept for the next repeater)
            val running = allFirmware.firstOrNull { it.sha256 == sha } ?: run {
                val older = runCatching { withContext(Dispatchers.IO) { Releases.findOlder(repo, sha, ctx.filesDir) } }
                    .also { it.exceptionOrNull()?.let { ex -> if (ex is CancellationException) throw ex } }
                    .getOrNull()
                (older as? Releases.SearchResult.Found)?.file?.also { addOlderFound(it) }
            } ?: return QueueResult.SKIPPED to str(R.string.q_unknown_firmware)
            val target = OtaQueueState.target(allFirmware, q.release, running)
                ?: return QueueResult.SKIPPED to str(R.string.q_no_file, running.env)
            if (target.sha256 == running.sha256) return QueueResult.CURRENT to running.label
            val old = withContext(Dispatchers.IO) { Releases.download(running, ctx.filesDir) }
            val new = withContext(Dispatchers.IO) { Releases.download(target, ctx.filesDir) }
            if (!i.fits(new.size)) return QueueResult.SKIPPED to str(R.string.msg_too_big)
            // a power cut while it copies in place needs a visit: only one at a time, by hand
            if (i.inPlace(new.size)) return QueueResult.SKIPPED to str(R.string.q_in_place)
            oldImage = Image(running.file, old, running.env)
            newImage = Image(target.file, new, target.env)
            val p = withContext(Dispatchers.Default) { DeltaGenerator.create(old, new) }
            patch = p
            val noBackup = autoBackup(DeviceKind.REPEATER)
            settingsCache.invalidate(hex(r.publicKey))
            val after = try {
                installingRescue = true
                try {
                    val f = rescueFile(i, target.env, target.sha256)
                    val plan = if (f != null) prepareRescue(f) else rescueRefreshPlan(r, i, target.env, target.sha256)
                    if (plan != null) info = installRescue(r, plan)
                } catch (x: CancellationException) {
                    throw x
                } catch (x: io.github.n3tk0.loraota.ble.CompanionError) {
                    throw x
                } catch (x: OtaFailed) {
                    // stopped half way (link lost, low battery...): the repeater is paused with a part of the rescue
                    // image, so no new BEGIN for the update now; it is resumed like any paused update
                    if (x.resumable) throw x
                    log.add(str(R.string.rescue_skipped_log, str(x.res, *x.args.toTypedArray())))
                } catch (x: Exception) {
                    // no one to ask: the update goes on without the rescue firmware, and the log says so
                    val why = if (x is OtaFailed) str(x.res, *x.args.toTypedArray()) else (x.message ?: x.toString())
                    log.add(str(R.string.rescue_skipped_log, why))
                } finally {
                    installingRescue = false
                }
                session(r).run(old, new, p, false)
            } catch (x: OtaFailed) {
                val why = str(x.res, *x.args.toTypedArray())
                if (x.resumable) markPaused(r) else clearPaused(r)
                return QueueResult.FAILED to if (x.resumable) str(R.string.q_failed_resumable, why) else why
            } catch (x: kotlinx.coroutines.CancellationException) {
                clearPaused(r)
                throw x
            } finally {
                phase = null
            }
            clearPaused(r)
            val ident = after.ident.replace('|', ' ').ifEmpty { target.label }
            return QueueResult.DONE to (if (noBackup != null) "$ident · $noBackup" else ident)
        } catch (x: kotlinx.coroutines.CancellationException) {
            throw x
        } catch (x: io.github.n3tk0.loraota.ble.CompanionError) {
            throw x   // the companion is gone: the queue stops here and goes on later
        } catch (x: Exception) {
            // a download that broke off, a repeater that answered oddly: this one failed, the next one goes on
            return QueueResult.FAILED to (x.message ?: x.toString())
        } finally {
            withContext(NonCancellable) { runCatching { restoreRoute(r) } }
            oldImage = null
            newImage = null
            patch = null
        }
    }

    // ---- health: the repeater's self test, and the telemetry history of either device ----

    private val healthStore by lazy { HealthStore(ctx.filesDir) }
    var healthKind by mutableStateOf(DeviceKind.REPEATER)
    var selfTest by mutableStateOf<SelfTest?>(null)
    var selfTestMissing by mutableStateOf(false)   // the repeater's firmware has no `selftest`
    var bootloaderInfo by mutableStateOf<BootloaderInfo?>(null)   // `bootloader`: null when the firmware has no such command
    var healthWarnings by mutableStateOf<List<HealthWarning>>(emptyList())
    var healthRecords by mutableStateOf<List<HealthStore.Record>>(emptyList())
    var historyField by mutableStateOf(HistorySeries.F_BATT_PCT)
    var historyRing by mutableStateOf(HistorySeries.RING_DAY)
    /** Series read since the page opened, by (ring, field); a field the node does not measure has only nulls. */
    val historyCache = mutableStateMapOf<Pair<Int, Int>, HistorySeries>()
    /** Currently loading (ring, field) pair, null when idle. */
    var loadingHistoryKey by mutableStateOf<Pair<Int, Int>?>(null)
    /** Pending (ring, field) pairs queued while another chart is loading. */
    val queuedHistoryKeys = mutableStateListOf<Pair<Int, Int>>()
    /** Series the device did not answer: not asked again until an explicit refresh. */
    private val failedHistoryKeys = HashSet<Pair<Int, Int>>()
    /** Incremented on openHealth/refreshHealth so UI resets expanded chart cards. */
    var healthGeneration by mutableStateOf(0)
    var historyMissing by mutableStateOf(false)    // the node keeps no history (stock or older firmware)
    var battSave by mutableStateOf<BattSave?>(null)        // the repeater's `battsave` (null: not read / older firmware)
    var battCapacity by mutableStateOf<BattCapacity?>(null)
    var battGauge by mutableStateOf(false)                  // an INA219 counts the charge: capacity matters, voltage is exact
    var battChecked by mutableStateOf(false)                // the person says the voltage reading was checked
    private var healthReturn = Step.UPDATE

    val healthDeviceName get() = if (healthKind == DeviceKind.COMPANION) companionName else repeater?.name ?: ""

    private fun resetHealthState(kind: DeviceKind) {
        healthKind = kind
        selfTest = null
        selfTestMissing = false
        bootloaderInfo = null
        healthWarnings = emptyList()
        historyCache.clear()
        failedHistoryKeys.clear()
        queuedHistoryKeys.clear()
        loadingHistoryKey = null
        healthGeneration++
        historyMissing = false
        historyField = HistorySeries.F_BATT_PCT
        historyRing = HistorySeries.RING_DAY
        battSave = null
        battCapacity = null
        battGauge = false
        battChecked = false
        message = ""
        healthRecords = emptyList()
    }

    fun openHealth(kind: DeviceKind) {
        healthReturn = step
        resetHealthState(kind)
        step = Step.HEALTH
        refreshHealth()
    }

    fun closeHealth() {
        job?.cancel()
        diagLeave()
        queuedHistoryKeys.clear()
        loadingHistoryKey = null
        if (step == Step.UPDATE) {
            repeaterTab = RepeaterTab.FIRMWARE
        } else {
            step = healthReturn
        }
    }

    /** The self test and battery config (for a repeater); telemetry charts are fetched on demand when opened. */
    fun refreshHealth() = work {
        val kind = healthKind
        val dev = deviceKey(kind)
        healthRecords = withContext(Dispatchers.IO) { healthStore.records(dev) }
        val warnings = ArrayList<HealthWarning>()
        var companionNoHistory = false
        if (kind == DeviceKind.REPEATER) {
            val r = repeater ?: return@work
            if (!RepeaterBackup.supported(companion)) {
                canReadRepeater = false
            } else {
                canReadRepeater = true
                working = str(R.string.working_selftest)
                val line = try {
                    val l = RepeaterBackup.ask(companion, r, SelfTest.COMMAND)?.removePrefix("> ")?.trim()
                    // "day=" (mAh in/out) only comes with an INA219: no capacity to ask for without one
                    SelfTest.parse(l ?: "")?.let {
                        readBattery(r, hasGauge = "day" in it.values)
                        // what INFO_UF2.TXT says (firmware with `selftest` from 2026-11-28 on)
                        working = str(R.string.working_bootloader)
                        bootloaderInfo = try {
                            RepeaterBackup.ask(companion, r, BootloaderInfo.COMMAND)?.let { b -> BootloaderInfo.parse(b) }
                        } catch (e: CancellationException) {
                            throw e   // Health closed: stop here
                        } catch (_: Exception) {
                            null
                        }
                    }
                    l
                } finally {
                    withContext(NonCancellable) { runCatching { companion.captureCli(0) } }
                }
                val t = line?.let { SelfTest.parse(it) }
                if (line == null) throw Exception(str(R.string.health_no_answer))
                if (t == null) {
                    selfTestMissing = true
                } else {
                    val before = healthRecords.lastOrNull()?.let { SelfTest.parse(it.line) }
                    healthRecords = withContext(Dispatchers.IO) {
                        healthStore.add(dev, line)
                        healthStore.records(dev)
                    }
                    healthRecords.lastOrNull()?.let { fleetHealth[dev] = it }
                    selfTest = t
                    warnings.addAll(HealthCheck.warnings(t, before))
                }
            }
            repeaterHealthLoadedFor = dev
        } else {
            // the companion's own console; a stock one has no `bootloader` (or no console at all)
            bootloaderInfo = try {
                BootloaderInfo.parse(companion.cli(BootloaderInfo.COMMAND))
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) {
                null
            }
            // only companions built with TELEMETRY_HISTORY keep one (the Faketec): asked once here, so the charts
            // say so instead of each one ending in "Not read"
            companionNoHistory = companion.hasHistory() == false
        }
        healthWarnings = warnings.toList()
        historyCache.clear()
        failedHistoryKeys.clear()
        queuedHistoryKeys.clear()
        loadingHistoryKey = null
        healthGeneration++
        // a repeater without `selftest` (older or stock firmware) has no history either
        historyMissing = selfTestMissing || companionNoHistory
    }

    /** `battsave` and `battery capacity`, with the console capture already on. */
    private suspend fun readBattery(r: Contact, hasGauge: Boolean) {
        working = str(R.string.working_battery)
        val b = RepeaterBackup.ask(companion, r, BattSave.COMMAND)?.let { BattSave.parse(it) }
        battSave = b
        battCapacity = if (hasGauge) RepeaterBackup.ask(companion, r, BattCapacity.COMMAND)?.let { BattCapacity.parse(it) } else null
        battGauge = battCapacity != null
        // the INA219 measures the cell itself; an 'off' step set before means the reading was checked then
        if (battGauge || (b?.off ?: 0) > 0) battChecked = true
    }

    /**
     * Commands to the repeater's console, then what they changed read again (`battsave` only; the
     * capacity is known from the command); a reply other than OK is shown.
     */
    private fun battCommands(vararg commands: String, capacity: Int? = null) = work {
        val r = repeater ?: return@work
        try {
            for (c in commands) {
                working = c
                val reply = RepeaterBackup.ask(companion, r, c)?.removePrefix("> ")?.trim()
                    ?: throw Exception(str(R.string.health_no_answer))
                if (!reply.startsWith("OK")) throw Exception(reply)
            }
            if (capacity != null) {
                battCapacity = BattCapacity(capacity, learnt = false)
            } else {
                working = str(R.string.working_battery)
                RepeaterBackup.ask(companion, r, BattSave.COMMAND)?.let { BattSave.parse(it) }?.let { battSave = it }
            }
        } finally {
            withContext(NonCancellable) { runCatching { companion.captureCli(0) } }
        }
        message = str(R.string.batt_saved)
    }

    fun applyBattSave() {
        val set = BattSave.command(BattSave.recommended(battChecked))
        if (battSave?.enabled == true) battCommands(set) else battCommands(set, "${BattSave.COMMAND} on")
    }
    fun setBattSave(on: Boolean) = battCommands("${BattSave.COMMAND} ${if (on) "on" else "off"}")
    fun setBattCapacity(mah: Int) = battCommands("${BattCapacity.COMMAND} $mah", capacity = mah)

    fun showHistory(ring: Int, field: Int) {
        historyRing = ring
        historyField = field
        failedHistoryKeys.remove(ring to field)
        loadHistoryField(ring, field)
    }

    /** Enqueues a chart series to be fetched from the device; runs sequentially if another chart is already loading. */
    fun loadHistoryField(ring: Int, field: Int) {
        val key = ring to field
        if (historyMissing || historyCache.containsKey(key) || loadingHistoryKey == key || key in failedHistoryKeys) return
        if (busy && loadingHistoryKey == null) return
        if (key !in queuedHistoryKeys) queuedHistoryKeys.add(key)
        if (!busy) drainHistoryQueue()
    }

    /** Writes a telemetry CSV export on Dispatchers.IO with truncate mode ("wt"), failing explicitly on null stream. */
    fun exportHistoryCsv(series: HistorySeries, label: String, unit: String, uri: android.net.Uri) = work {
        val csv = io.github.n3tk0.loraota.tools.TelemetryCsv.export(healthDeviceName, label, unit, series)
        withContext(Dispatchers.IO) {
            ctx.contentResolver.openOutputStream(uri, "wt")?.use { it.write(csv.toByteArray(Charsets.UTF_8)) }
                ?: throw Exception(str(R.string.offline_fw_export_failed))
        }
        message = str(R.string.health_csv_saved)
    }

    /** Switches 24h / week ring and fetches any currently expanded charts that are not yet cached. */
    fun setHistoryRing(ring: Int, openFields: Collection<Int>) {
        historyRing = ring
        if (historyMissing) return
        queuedHistoryKeys.removeAll { it.first != ring }
        for (f in openFields) {
            val key = ring to f
            if (!historyCache.containsKey(key) && loadingHistoryKey != key && key !in queuedHistoryKeys && key !in failedHistoryKeys) {
                queuedHistoryKeys.add(key)
            }
        }
        if (queuedHistoryKeys.isNotEmpty() && !busy) drainHistoryQueue()
    }

    private fun drainHistoryQueue() = work {
        working = str(R.string.working_history)
        try {
            while (queuedHistoryKeys.isNotEmpty() && !historyMissing) {
                val key = queuedHistoryKeys.removeAt(0)
                if (historyCache.containsKey(key)) continue
                loadingHistoryKey = key
                val s = loadSeries(key.first, key.second)
                if (s != null) checkFasterDrain() else failedHistoryKeys.add(key)
            }
        } finally {
            loadingHistoryKey = null
            queuedHistoryKeys.clear()
        }
    }

    private fun checkFasterDrain() {
        if (HealthWarning.FAST_DRAIN in healthWarnings) return
        val day = historyCache[HistorySeries.RING_DAY to HistorySeries.F_BATT_PCT] ?: return
        val week = historyCache[HistorySeries.RING_WEEK to HistorySeries.F_BATT_PCT] ?: return
        if (HealthCheck.fasterDrain(day.values, week.values)) {
            healthWarnings = healthWarnings + HealthWarning.FAST_DRAIN
        }
    }

    private suspend fun loadSeries(ring: Int, field: Int): HistorySeries? {
        historyCache[ring to field]?.let { return it }
        val kind = healthKind
        val s = HistorySeries.load(ring, field) { start, max ->
            when (kind) {
                DeviceKind.COMPANION -> companion.history(HistorySeries.args(ring, field, start, max))
                DeviceKind.REPEATER -> {
                    val r = repeater ?: return@load null
                    // a piece lost on the air is asked for once more
                    var reply: ByteArray? = null
                    for (attempt in 1..2) {
                        val tag = companion.sendRequest(r, HistorySeries.request(ring, field, start, max))
                        reply = companion.awaitResponse(tag, 12_000)
                        if (reply != null) break
                    }
                    reply
                }
            }
        } ?: return null
        historyCache[ring to field] = s
        return s
    }


    // ---- diagnose: the device's own test run (`diagnose`), polled while the card is on screen ----

    private val diagStore by lazy { DiagStore(ctx.filesDir) }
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
    private var diagIo by mutableStateOf(false)
    /** Set when a gated diagnose request was not sent because the LoRa airtime budget is used up. */
    private var diagBudgetHit = false
    /** The full run waits for the person's yes (its A/B tests degrade receiving); the value is "compare" of the start. */
    var diagConfirmFull by mutableStateOf<Boolean?>(null)
    private var diagJob: Job? = null
    private var diagKey = ""

    enum class DiagPhase { IDLE, STARTING, RUNNING, FETCHING, DONE }

    /** The phone's companion's own test of the repeater (the link card's one-hop trace) in a form the rules take. */
    val diagContext get() = DiagContext(
        appOutDb = directOut.takeIf { directState == LinkState.OK && healthKind == DeviceKind.REPEATER },
        appInDb = directIn.takeIf { directState == LinkState.OK && healthKind == DeviceKind.REPEATER },
        agcTrend = diagTrend,
    )

    private fun setDiagNote(text: String, error: Boolean = false) {
        diagNote = text
        diagNoteError = error
    }

    /** Waits for other work, then one exclusive piece of talking to the device; null when it never got its turn. */
    private suspend fun <T> diagExclusive(block: suspend () -> T): T? {
        var waited = 0
        while (busy || reconnecting || diagIo) {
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

    /**
     * One console command to the device of the Health page and its reply (without the "> "); null: no answer.
     * The local companion answers at once over Bluetooth, a repeater over the air.
     */
    private suspend fun diagAsk(kind: DeviceKind, cmd: String, gate: Boolean = false): String? = diagExclusive {
        try {
            if (kind == DeviceKind.COMPANION && cmd == DiagRules.CMD_CLOCK) {
                // the companion's console has no `clock sync`: its clock is set by its own command, from the phone
                try {
                    companion.setDeviceTime(System.currentTimeMillis() / 1000L)
                    "OK - clock set"
                } catch (e: io.github.n3tk0.loraota.ble.CompanionError) {
                    // the firmware's own refusal (an error code): a time behind its clock; same text as a repeater.
                    // No reply, a short one, TX off...: not that, so "no answer" as before
                    if (e.errCode == null || e is io.github.n3tk0.loraota.ble.TxOffError) throw e
                    "Err - cannot go backwards"
                }
            } else if (kind == DeviceKind.COMPANION) {
                companion.cli(cmd).removePrefix("> ").trim()
            } else {
                val r = repeater ?: return@diagExclusive null
                // a remote node gets the phone's own time as the Tools page's clock button sends it (`time <epoch>`, syncRepeaterClock)
                val sent = if (cmd == DiagRules.CMD_CLOCK) "time ${System.currentTimeMillis() / 1000L}" else cmd
                // over the air every exchange costs airtime: charged like the neighbours code does; [gate]: refused when it does not fit
                val overLora = companion.bleLink(r) == null
                val secs = if (overLora) requestAirtime(r) else 0.0
                if (gate && overLora && !fitsLoRaBudget(secs)) {
                    diagBudgetHit = true
                    return@diagExclusive null
                }
                var txOff = false
                try {
                    RepeaterBackup.ask(companion, r, sent)?.removePrefix("> ")?.trim()?.also { noteCliCommand(r, sent) }
                } catch (e: io.github.n3tk0.loraota.ble.TxOffError) {
                    txOff = true
                    throw e
                } finally {
                    if (overLora && !txOff) chargeLoRaBudget(secs)
                    withContext(NonCancellable) { runCatching { companion.captureCli(0) } }
                }
            }
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            null   // a failed exchange (Bluetooth, radio) is no answer: not a firmware "Err" reply
        }
    }

    /** The card came on screen (or the device changed): what is stored, then what the device says. */
    fun diagEnter() {
        val kind = healthKind
        val key = deviceKey(kind)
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
        diagJob = viewModelScope.launch {
            diagRuns = withContext(Dispatchers.IO) { diagStore.runs(key) }
            if (diagResult == null) diagRuns.lastOrNull()?.let { diagResult = it.result; diagResultTime = it.time }
            if (kind == DeviceKind.REPEATER) {
                if (canReadRepeater == null) canReadRepeater = probeCanReadRepeater()
                if (canReadRepeater == false) { diagUnsupported = true; return@launch }
            }
            diagBudgetHit = false
            val st = diagAsk(kind, DiagStatus.COMMAND, gate = true)?.let { DiagStatus.parse(it) }
            when (st) {
                // no answer now (a transport failure, retryable): the stored result stays, not "unsupported"
                null -> {
                    diagResult?.let { diagLoadTrend(kind, it) }
                    setDiagNote(if (diagBudgetHit) str(R.string.diag_budget) else str(R.string.health_no_answer), true)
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
        val kind = healthKind
        val key = deviceKey(kind)
        if (key.isEmpty()) return
        if (busy || reconnecting || diagApplying) { setDiagNote(str(R.string.busy_try_again)); return }
        // the full run's A/B tests degrade receiving for minutes: only after the person said yes
        if (mode == DiagMode.FULL && !confirmed) { diagConfirmFull = compare; return }
        diagJob?.cancel()
        stopFollow()
        diagMode = mode
        diagBefore = if (compare) diagResult else null
        setDiagNote("")
        diagPhase = DiagPhase.STARTING
        diagJob = viewModelScope.launch {
            diagBudgetHit = false
            var reply = diagAsk(kind, DiagStatus.start(mode, confirm = confirmed), gate = true)
            // a firmware from before `confirm`: it takes the plain command (the person has said yes already)
            if (confirmed && mode == DiagMode.FULL && reply != null && DiagStatus.isUsageError(reply)) {
                reply = diagAsk(kind, DiagStatus.start(mode), gate = true)
            }
            when {
                reply == null -> {
                    diagPhase = if (diagResult != null) DiagPhase.DONE else DiagPhase.IDLE
                    setDiagNote(if (diagBudgetHit) str(R.string.diag_budget) else str(R.string.health_no_answer), true)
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
                DiagStatus.notNow(reply) -> { diagPhase = if (diagResult != null) DiagPhase.DONE else DiagPhase.IDLE; setDiagNote(str(R.string.diag_not_now), true) }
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
                setDiagNote(str(R.string.diag_budget), true)
                return
            }
            if (st == null || st is DiagStatus.Unsupported) {
                if (++lost >= 3) {
                    diagPhase = if (diagResult != null) DiagPhase.DONE else DiagPhase.IDLE
                    setDiagNote(str(R.string.diag_lost), true)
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
                    setDiagNote(str(R.string.diag_stopped))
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
                setDiagNote(str(R.string.diag_lost), true)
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
            setDiagNote(str(R.string.diag_no_result), true)
            return
        }
        if (pages.size < total) setDiagNote(str(R.string.diag_partial), true) else setDiagNote("")
        val now = System.currentTimeMillis()
        diagRuns = withContext(Dispatchers.IO) {
            // a disk error must not crash the app: the result is still shown
            runCatching { diagStore.add(key, res.toBody(), now) }
                .onFailure { android.util.Log.w("AppViewModel", "diagStore.add failed", it) }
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
        if (res.agcSecs != 0 || (res.uptimeS ?: 0) < DiagTrend.MIN_UPTIME_H * 3600L || historyMissing || healthKind != kind) return
        val key = HistorySeries.RING_WEEK to HistorySeries.F_RX
        val s = historyCache[key] ?: diagExclusive {
            try { loadSeries(key.first, key.second) } catch (e: CancellationException) { throw e } catch (_: Exception) { null }
        } ?: return
        diagTrend = DiagTrend.agc(s.values, res.uptimeS, s.intervalMinutes)
    }

    /** Stop: the run ends and the device puts back what it tried. */
    fun diagStop() {
        val kind = healthKind
        diagJob?.cancel()
        diagJob = viewModelScope.launch {
            val reply = diagAsk(kind, DiagStatus.STOP)
            diagStatus = null
            diagPhase = if (diagResult != null) DiagPhase.DONE else DiagPhase.IDLE
            if (reply == null) setDiagNote(str(R.string.health_no_answer), true) else setDiagNote(str(R.string.diag_stopped))
        }
    }

    /** A recommendation's command, after the person confirmed it: the reply is shown, then "Check again" is the next step. */
    fun diagApply(command: String) {
        val kind = healthKind
        if (diagApplying || busy || reconnecting) { setDiagNote(str(R.string.busy_try_again)); return }
        if (diagPhase != DiagPhase.DONE && diagPhase != DiagPhase.IDLE) return
        diagApplying = true
        diagJob?.cancel()
        diagJob = viewModelScope.launch {
            try {
                val reply = diagAsk(kind, command)
                when {
                    reply == null -> setDiagNote(str(R.string.health_no_answer), true)
                    reply.contains("cannot go backwards", ignoreCase = true) -> setDiagNote(str(R.string.qa_clock_already_ahead))
                    reply.startsWith("Err", ignoreCase = true) -> setDiagNote(reply, true)
                    else -> setDiagNote(str(R.string.diag_applied, command, reply.ifEmpty { "OK" }))
                }
            } finally {
                diagApplying = false
            }
        }
    }

    // ---- backups of the settings ----

    /** The device the backup screen is for: its public key (hex), "" when not connected. */
    private fun deviceKey(kind: DeviceKind): String = when (kind) {
        DeviceKind.COMPANION -> companion.selfInfo.takeIf { it.size >= 36 }?.let { hex(it.copyOfRange(4, 36)) } ?: ""
        DeviceKind.REPEATER -> repeater?.let { hex(it.publicKey) } ?: ""
    }

    val backupDevice get() = deviceKey(backupKind)

    val backupDeviceName get() = if (backupKind == DeviceKind.COMPANION) companionName else repeater?.name ?: ""

    fun openBackup(kind: DeviceKind) {
        backupReturn = step
        backupKind = kind
        restoreFrom = null
        message = ""
        step = Step.BACKUP
        loadBackups()
    }

    fun closeBackup() {
        restoreFrom = null
        importText = null
        exportingBackup = null
        exportPassword = ""
        step = backupReturn
    }

    private var backupsJob: Job? = null

    /** This device's backups first, then those of others of its kind (e.g. for a board that replaces one). */
    private fun loadBackups() {
        val dev = backupDevice
        val kind = backupKind
        backupsJob?.cancel()
        backupsJob = viewModelScope.launch {
            // the keys are decrypted as they are read: not on the main thread
            val all = withContext(Dispatchers.IO) { backupStore.all() }
            if (backupKind == kind) {
                backups = all.filter { it.kind == kind }.sortedBy { if (it.deviceKey == dev) 0 else 1 }
            }
        }
    }

    fun backupNow() = work {
        val saved = makeBackup(backupKind, false)
        message = str(R.string.msg_backup_done)
        // a filter list the repeater's replies did not give whole: saved as far as it was read, and said so
        if (saved.hasIncomplete) {
            message = str(R.string.backup_filter_incomplete)
            messageIsError = true
        }
    }

    private suspend fun makeBackup(kind: DeviceKind, auto: Boolean, replyMs: Long = RepeaterBackup.REPLY_MS,
                                   keepAlive: (suspend () -> Unit)? = null): Backup {
        val b = when (kind) {
            DeviceKind.COMPANION -> {
                working = str(R.string.working_backup_companion)
                val items = CompanionBackup.read(companion)
                Backup(kind, deviceKey(kind), companionName, System.currentTimeMillis(), auto,
                    listOf(companionModel, companionVersion).filter { it.isNotEmpty() }.joinToString(" · "),
                    items, CompanionBackup.privateKey(companion))
            }
            DeviceKind.REPEATER -> {
                val r = repeater ?: throw Exception(str(R.string.msg_disconnected))
                if (!RepeaterBackup.supported(companion)) {
                    canReadRepeater = false
                    throw Exception(str(R.string.backup_no_capture))
                }
                canReadRepeater = true
                val (items, hash) = readRepeaterOrSame(r, replyMs, keepAlive)
                // no OTA INFO (stock firmware, or the profile batch, which skips it): ask `ver` for the label
                val fw = info?.ident?.replace('|', ' ')
                    ?: try {
                        RepeaterBackup.ask(companion, r, "ver", replyMs)?.trim()?.lineSequence()?.firstOrNull()?.take(80)
                    } catch (e: CancellationException) {
                        throw e
                    } catch (e: io.github.n3tk0.loraota.ble.CompanionError) {
                        throw e
                    } catch (e: Exception) {
                        null
                    }
                Backup(kind, deviceKey(kind), r.name, System.currentTimeMillis(), auto, fw.orEmpty(), items, cfgHash = hash)
            }
        }
        val saved = withContext(Dispatchers.IO) { backupStore.save(b) }
        if (step == Step.BACKUP) loadBackups()
        // the Overview's "running" fallback follows the newest backup until the OTA check says it live
        if (kind == DeviceKind.REPEATER && b.firmware.isNotBlank() && repeater?.let { hex(it.publicKey) } == b.deviceKey)
            backupFirmware = b.firmware to b.time
        return saved
    }

    /** Its console settings, and the admin password the app logged in with (the repeater does not give it). */
    private suspend fun readRepeater(r: Contact, replyMs: Long = RepeaterBackup.REPLY_MS,
                                     keepAlive: (suspend () -> Unit)? = null,
                                     progress: (Int, Int) -> Unit = { i, n ->
                                         working = str(R.string.working_backup_repeater, i, n)
                                         backupProgress = i to n
                                     },
    ): RepeaterBackup.Read {
        val withOta = wantOta()
        val read = try {
            RepeaterBackup.readFull(companion, r, withOta, withFilter = true, replyMs = replyMs, keepAlive = keepAlive, progress = progress)
        } catch (e: NoAnswer) {
            throw Exception(str(R.string.backup_no_answer))
        }
        settingsCache.put(hex(r.publicKey), read.items, withOta, withFilter = true, hash = read.hash)
        return RepeaterBackup.Read(withPassword(r, read.items), read.hash)
    }

    /**
     * The settings for a restore or the editor: `get cfghash` first (one request on the normal channel). The same hash as a
     * read kept in memory or a backup: those values, with no read. Else a whole read, on the side channel when it can go
     * there ([readOnSide]). The admin password the app has is added.
     */
    private suspend fun readRepeaterQuick(r: Contact, progress: ((Int, Int) -> Unit)? = null,
                                          old: (suspend () -> List<BackupItem>)? = null): List<BackupItem> {
        val key = hex(r.publicKey)
        working = str(R.string.working_backup_hash)
        val hash = if (companion.bleLink(r) != null) null else RepeaterBackup.cfgHash(companion, r)
        if (hash != null) {
            val wantOta = wantOta()
            settingsCache.sameHash(key, hash)?.takeIf { it.withFilter && (it.withOta || !wantOta) }?.let {
                log.add("settings unchanged since the last read (hash $hash)")
                return withPassword(r, it.items)
            }
            lastHashedBackup(key)?.takeIf { it.cfgHash == hash }?.let { b ->
                val items = b.items.filter { it.id != RepeaterBackup.PASSWORD }
                log.add("settings unchanged since the backup of ${java.text.DateFormat.getDateTimeInstance().format(java.util.Date(b.time))}")
                settingsCache.put(key, items, items.any { it.id == RepeaterBackup.OTA }, withFilter = true, hash = hash)
                return withPassword(r, items)
            }
            return readOnSide(r) { ms -> readRepeater(r, ms, progress = progress ?: { i, n -> working = str(R.string.working_backup_repeater, i, n) }).items }
        }
        // firmware without the hash (or over Bluetooth): as before, [old] when the caller reads less than a backup
        old?.let { return it() }
        return readRepeater(r, progress = progress ?: { i, n -> working = str(R.string.working_backup_repeater, i, n) }).items
    }

    /**
     * [block] with the repeater and the companion on the LoRa side channel for a moment: `tempradio` to the repeater (it
     * goes there 2 s after its reply and comes back by itself after [SIDE_READ_MINS]), then the companion, the reads with
     * the side channel's short waits, `tempradio off` to both. On the normal channel instead when it cannot go there:
     * a stock companion, the repeater over Bluetooth or not direct, or it did not take the `tempradio`.
     */
    private suspend fun <T> readOnSide(r: Contact, block: suspend (replyMs: Long) -> T): T {
        val pick = sideRadio()
        // a read wants a sure link more than speed: GFSK (shorter reach) only for the update itself
        val side = if (pick.isFsk) SideProfiles.fallback(sideOptions()) ?: SideRadio.DEFAULT else pick
        if (!companionOta || companion.bleLink(r) != null || r.hops != 0) return block(RepeaterBackup.REPLY_MS)
        working = str(R.string.working_side_switch)
        val reply = try {
            RepeaterBackup.ask(companion, r, "tempradio ${side.cliArgs()},$SIDE_READ_MINS")
        } finally {
            withContext(NonCancellable) { runCatching { companion.captureCli(0) } }
        }
        if (reply != null && !reply.trim().startsWith("OK")) {
            log.add("the repeater did not go to the side channel (${reply.trim()}): reading on the normal channel")
            return block(RepeaterBackup.REPLY_MS)
        }
        val sw = sideSwitch()
        var onSide = false
        try {
            delay(SIDE_READ_SWITCH_MS)   // the repeater switches 2 s after its reply
            onSide = true   // also when enter fails: its reply may be what got lost, and leave() undoes only what was set
            sw.enter(side, SIDE_READ_MINS)
            if (reply == null) {
                // its OK may be what got lost: the repeater may be on the side channel already. One question there
                // tells; else back to the normal channel (where it answers again at once or after SIDE_READ_MINS)
                if (RepeaterBackup.cfgHash(companion, r, sideReplyMs(side)) == null &&
                    RepeaterBackup.ask(companion, r, "ver", sideReplyMs(side)) == null) {
                    log.add("the repeater did not answer the switch nor on the side channel: reading on the normal channel")
                    onSide = false
                    withContext(NonCancellable) { runCatching { companion.captureCli(0) }; runCatching { sw.leave() } }
                    return block(RepeaterBackup.REPLY_MS)
                }
            }
            log.add("reading on the side channel ${side.cliArgs()}")
            return block(sideReplyMs(side))
        } finally {
            if (onSide) withContext(NonCancellable) {
                // the repeater back now (else by itself after SIDE_READ_MINS), then the companion
                runCatching { RepeaterBackup.ask(companion, r, "tempradio off", sideReplyMs(side)) }
                runCatching { companion.captureCli(0) }
                runCatching { sw.leave() }
            }
        }
    }

    /** The newest backup of repeater [key] (hex) that says its `get cfghash`. */
    private suspend fun lastHashedBackup(key: String): Backup? = withContext(Dispatchers.IO) {
        runCatching { backupStore.all() }.getOrDefault(emptyList())
            .filter { it.kind == DeviceKind.REPEATER && it.deviceKey == key && it.cfgHash != null && !it.hasIncomplete }
            .maxByOrNull { it.time }
    }

    /**
     * The repeater's settings for a backup and their hash: first `get cfghash` (one request); when a backup of this
     * repeater has the same hash, nothing changed since, and its items are taken (the admin password the app has now).
     * Else a whole read. Firmware without the hash: a whole read, no hash.
     */
    private suspend fun readRepeaterOrSame(r: Contact, replyMs: Long, keepAlive: (suspend () -> Unit)?): Pair<List<BackupItem>, String?> {
        val key = hex(r.publicKey)
        working = str(R.string.working_backup_hash)
        keepAlive?.invoke()
        val hash = RepeaterBackup.cfgHash(companion, r, replyMs)
        val same = hash?.let { h -> lastHashedBackup(key)?.takeIf { it.cfgHash == h } }
        if (same != null) {
            val items = same.items.filter { it.id != RepeaterBackup.PASSWORD }
            val withOta = items.any { it.id == RepeaterBackup.OTA }
            log.add("settings unchanged since the backup of ${java.text.DateFormat.getDateTimeInstance().format(java.util.Date(same.time))} (hash $hash)")
            settingsCache.put(key, items, withOta, withFilter = true, hash = hash)
            return withPassword(r, items) to hash
        }
        val read = readRepeater(r, replyMs, keepAlive)
        // a hash read before the settings: the same as the pages' when nothing changed in between
        return read.items to (read.hash?.takeIf { hash == null || it == hash })
    }

    /**
     * Writes settings to a repeater's console. The repeater may store a rounded or normalized value, so what it keeps is
     * read back with `get <key>` for just the written keys (at most [READ_BACK_MAX]) and put into the cache; when that
     * fails, or the write is bigger (a restore, a profile batch) or not a plain setting, the cache of the repeater is
     * dropped (and read again when next needed).
     */
    private suspend fun applyToRepeater(r: Contact, items: List<BackupItem>, progress: (Int, Int) -> Unit): RestoreResult {
        val key = hex(r.publicKey)
        var kept = false
        try {
            val res = RepeaterBackup.apply(companion, r, items, progress)
            val plain = items.isNotEmpty() && items.size <= READ_BACK_MAX && items.all {
                it.group == GROUP_SETTING && it.id != RepeaterBackup.PASSWORD && it.id != RepeaterBackup.OTA &&
                    !RepeaterFilter.isBackupId(it.id) && it.id != RepeaterFilter.INCOMPLETE_ID
            }
            if (plain && settingsCache.has(key)) {
                val values = RepeaterBackup.readBack(companion, r, items.map { it.id }.distinct())
                if (values != null) {
                    settingsCache.update(key, values)
                    kept = true
                }
            }
            return res
        } finally {
            if (!kept) settingsCache.invalidate(key)   // also on Stop or an error: not sure what the repeater has now
        }
    }

    /** `ota status` is asked too unless the OTA check found a repeater without LoRa OTA (stock firmware). */
    private fun wantOta() = info != null || !otaChecked

    /** The admin password the app logged in with goes into a backup or a restore's list (the repeater does not give it). */
    private fun withPassword(r: Contact, items: List<BackupItem>): List<BackupItem> {
        val pw = savedPassword(r) ?: return items
        return items + BackupItem(GROUP_SETTING, RepeaterBackup.PASSWORD, RepeaterBackup.PASSWORD, pw)
    }

    /**
     * Before every flash or update: a backup. Null when it is made; else why not (it goes on the
     * 'are you sure', the flash itself still can go).
     */
    private suspend fun autoBackup(kind: DeviceKind): String? {
        if (deviceKey(kind).isEmpty()) return null
        return try {
            makeBackup(kind, true)
            null
        } catch (e: kotlinx.coroutines.CancellationException) {
            throw e
        } catch (e: Exception) {
            str(R.string.warn_no_backup, e.message ?: "")
        }
    }

    /** 'Restore': reads the device now and shows what differs, all ticked. */
    fun startRestore(b: Backup, force: Boolean = false) = work {
        restoreCachedMin = null
        var cached: SettingsCache.Entry? = null
        val now = when (b.kind) {
            DeviceKind.COMPANION -> {
                working = str(R.string.working_backup_companion)
                CompanionBackup.read(companion)
            }
            DeviceKind.REPEATER -> {
                val r = repeater ?: return@work
                if (!RepeaterBackup.supported(companion)) throw Exception(str(R.string.backup_no_capture))
                // what a read of the last half hour saw (an edit of the app is in it too): no 25 requests over LoRa
                val wantFilter = b.items.any { RepeaterFilter.isBackupId(it.id) }
                cached = if (force) null else settingsCache.fresh(hex(r.publicKey))
                    ?.takeIf { (it.withOta || !wantOta()) && (!wantFilter || it.withFilter) }
                val c = cached
                if (c != null) {
                    restoreCachedMin = settingsCache.ageMinutes(c)
                    withPassword(r, c.items)
                } else readRepeaterQuick(r)
            }
        }
        // the identity only with its private key (a file imported without its password has none)
        val rows = BackupDiff.diff(b.items, now)
            .filter { it.item.group != BackupItem.GROUP_KEY || b.privateKey != null }
            // a read that did not ask `ota status` says nothing about it
            .filter { cached?.withOta != false || it.item.id != RepeaterBackup.OTA }
            .filter { it.item.id != RepeaterFilter.INCOMPLETE_ID }   // a note about the backup, not a setting
        restoreChecked.clear()
        // the identity only when the user ticks it: it changes who the device is for the network
        for (r in rows) restoreChecked[r.item.ref] = r.item.group != BackupItem.GROUP_KEY
        restoreRows = rows
        restoreFrom = b
        if (rows.isEmpty()) message = str(R.string.restore_same)
    }

    fun closeRestore() {
        restoreCachedMin = null
        restoreFrom = null
        restoreRows = emptyList()
    }

    fun applyRestore() = work {
        val b = restoreFrom ?: return@work
        val items = restoreRows.map { it.item }.filter { restoreChecked[it.ref] == true }
        if (items.isEmpty()) return@work
        working = str(R.string.working_restore)
        val res: RestoreResult = when (b.kind) {
            DeviceKind.COMPANION -> {
                val r = CompanionBackup.apply(companion, items, b.privateKey)
                // a new identity or name: the companion as it is now
                runCatching {
                    companion.start()
                    companionName = companion.nodeName.ifEmpty { companionName }
                    loadRepeaters()
                }
                r
            }
            DeviceKind.REPEATER -> {
                val r = repeater ?: return@work
                val res = applyToRepeater(r, items) { i, n -> working = str(R.string.working_restore_repeater, i, n) }
                // the next login is with the restored admin password
                items.firstOrNull { it.id == RepeaterBackup.PASSWORD && res.failed.none { f -> f.first.id == it.id } }
                    ?.let { savePassword(r, it.value) }
                res
            }
        }
        restoreFrom = null
        restoreRows = emptyList()
        restoreCachedMin = null
        loadBackups()   // a restored identity makes other backups this device's
        val restart = b.kind == DeviceKind.REPEATER && items.any { it.id in RepeaterBackup.NEEDS_RESTART } &&
            res.failed.none { it.first.id in RepeaterBackup.NEEDS_RESTART }
        message = if (res.failed.isEmpty()) str(R.string.restore_done, res.done)
            else str(R.string.restore_partly, res.done, res.failed.joinToString(", ") { it.first.label.ifEmpty { it.first.id } })
        if (restart) message += "\n" + str(R.string.restore_restart)
        messageIsError = res.failed.isNotEmpty()
    }

    fun deleteBackup(b: Backup) {
        backupStore.delete(b)
        loadBackups()
    }

    /** 'Save as file': with a [password] all of it encrypted; without one no key, channels or passwords. */
    fun exportBackup(b: Backup, uri: Uri, password: String) = work {
        val text = withContext(Dispatchers.Default) { PasswordBox.export(b, password) }
        withContext(Dispatchers.IO) {
            ctx.contentResolver.openOutputStream(uri, "wt")!!.use { it.write(text.toByteArray()) }
        }
        message = str(if (password.isEmpty()) R.string.msg_export_no_key else R.string.msg_export_done)
    }

    /** A backup file: an encrypted one waits for its password ([importText]). */
    fun pickImport(uri: Uri) = work {
        val text = withContext(Dispatchers.IO) { ctx.contentResolver.openInputStream(uri)!!.use { String(it.readBytes()) } }
        val locked = try {
            PasswordBox.needsPassword(text)
        } catch (e: Exception) {
            throw Exception(str(R.string.err_backup_file))
        }
        if (locked) importText = text else importBackup(text, "")
    }

    fun importWithPassword(password: String) = work {
        val text = importText ?: return@work
        importBackup(text, password)
        importText = null
    }

    private suspend fun importBackup(text: String, password: String) {
        val b = try {
            withContext(Dispatchers.Default) { PasswordBox.import(text, password) }
        } catch (e: WrongPassword) {
            throw Exception(str(R.string.err_backup_password))
        } catch (e: Exception) {
            throw Exception(str(R.string.err_backup_file))
        }
        if (b.kind != backupKind) throw Exception(str(R.string.err_backup_kind))
        withContext(Dispatchers.IO) { backupStore.save(b) }
        loadBackups()
        message = str(R.string.msg_import_done, b.deviceName)
    }

    // ---- a new build on GitHub ----

    /** The workflow input the board is picked in: Offline lets the user pick any role (repeater/companion/room_server). */
    val buildRole get() = when {
        step == Step.OFFLINE -> fleetState.offlineBuildRole
        // a device picked on the Bluetooth DFU screen: the role chosen above its list
        step == Step.FLASH && dfuTarget != null -> when (dfuRole) {
            Role.COMPANION -> "companion"
            Role.ROOM_SERVER -> "room_server"
            else -> "repeater"
        }
        step == Step.FLASH && flashTarget == FlashTarget.COMPANION -> "companion"
        else -> "repeater"
    }

    /** Switches target device role in the Offline -> Firmware custom GitHub build panel. */
    fun selectOfflineBuildRole(role: String) {
        if (fleetState.offlineBuildRole == role) return
        fleetState.offlineBuildRole = role
        buildBoard = ""
        buildBoardAuto = false
        if (buildInputs.any { it.name == role }) {
            buildInputsRole = role
            pickAutoBoard()
        } else if (hasToken) {
            loadBuildForm()
        }
    }

    private fun api(): GitHubApi = GitHubApi(tokens.get() ?: run {
        hasToken = false
        throw Exception(str(R.string.build_err_token))
    }, repo)

    private fun syncTokenFlags() {
        hasToken = tokens.has
        groupToken = tokens.usesGroup
        hasOwnToken = tokens.hasOwn
        hasBuiltInGroupToken = tokens.hasBuiltInGroup
        hasSavedGroupToken = tokens.hasSavedGroup
    }

    /** Checks the token with GitHub (it must read the workflow and its runs), then keeps it encrypted. */
    fun saveToken(token: String) = work {
        val t = token.trim()
        if (t.isEmpty()) return@work
        working = str(R.string.working_token)
        val a = GitHubApi(t, repo)
        try {
            withContext(Dispatchers.IO) {
                a.file(GitHubApi.WORKFLOW_PATH, a.defaultBranch())
                a.runs(GitHubApi.WORKFLOW)
            }
        } catch (e: io.github.n3tk0.loraota.github.GitHubError) {
            throw Exception(str(R.string.build_err_access, e.message ?: ""))
        }
        tokens.set(t)
        syncTokenFlags()
        message = str(R.string.msg_token_saved)
        if (step != Step.SETTINGS) readBuildForm()
    }

    fun forgetToken() {
        tokens.clear()
        syncTokenFlags()
        buildInputs = emptyList()
    }

    fun forgetSavedGroupToken() {
        tokens.clearSavedGroup()
        syncTokenFlags()
        buildInputs = emptyList()
    }

    /** The device the form is for: another repeater (or the companion) gets its own board. */
    private fun buildDevice() = when {
        step == Step.OFFLINE -> "offline:${fleetState.offlineBuildRole}"
        step == Step.FLASH && dfuTarget != null -> "dfu:${dfuTarget?.address}:$buildRole"
        buildRole == "companion" -> companionDevice?.address ?: ""
        else -> repeater?.let { hex(it.publicKey) } ?: ""
    }

    /**
     * The boards and boxes of the workflow on GitHub, once per screen (repeater or companion); the board
     * again for another device, and when the running firmware (which names it) is found later.
     */
    fun loadBuildForm() {
        if (!hasToken) return
        if (buildInputs.isEmpty() || buildInputsRole != buildRole) {
            if (buildInputs.any { it.name == buildRole }) {
                buildInputsRole = buildRole
                pickAutoBoard()
            } else {
                work { readBuildForm() }
            }
        } else if (buildFormFor != buildDevice() || buildBoard.isEmpty() || buildBoardAuto) {
            pickAutoBoard()
        }
    }

    private fun pickAutoBoard() {
        buildFormFor = buildDevice()
        buildBoard = autoBoard(boardChoices())
        buildBoardAuto = buildBoard.isNotEmpty()
    }

    fun reloadBuildForm() = work { readBuildForm() }

    /** A GitHub call of the build form: a refusal says what to do about the token. */
    private suspend fun <T> github(block: () -> T): T = try {
        withContext(Dispatchers.IO) { block() }
    } catch (e: io.github.n3tk0.loraota.github.GitHubError) {
        if (e.code != 401 && e.code != 403 && e.code != 404) throw e
        throw Exception(BuildWatcher.accessError(ctx, e, tokens.usesGroup))
    }

    private suspend fun readBuildForm() {
        working = str(R.string.working_build_form)
        val a = api()
        val inputs = github { WorkflowInputs.parse(a.file(GitHubApi.WORKFLOW_PATH, a.defaultBranch())) }
        if (inputs.none { it.name == buildRole }) throw Exception(str(R.string.build_err_workflow))
        buildInputs = inputs
        buildInputsRole = buildRole
        buildOptions.clear()
        for (i in inputs) if (i.isBoolean) buildOptions[i.name] = i.defaultOn
        pickAutoBoard()
    }

    /** The boards of the workflow's list for this screen. */
    fun boardChoices(): List<String> =
        buildInputs.firstOrNull { it.name == buildRole }?.options.orEmpty().filter { it != "-" }

    /** The board the device is: the one its firmware was built for, or the companion's model. */
    private fun autoBoard(choices: List<String>): String {
        // a DFU device: only the build last written there (its name may be several boards)
        dfuTarget?.takeIf { step == Step.FLASH }?.let { d -> return flashedEnv(d.address)?.takeIf { it in choices } ?: "" }
        if (buildRole == "room_server") return ""
        if (buildRole == "companion") {
            if (companionModel.isEmpty()) return ""
            return choices.firstOrNull { BoardCheck.fitsCompanion(it) && BoardCheck.matches(it, companionModel) == true } ?: ""
        }
        val sha = info?.imageSha?.let { hex(it) }
        val env = oldImage?.env ?: allFirmware.firstOrNull { it.sha256 == sha }?.env ?: runningEnv()
        return env?.takeIf { it in choices } ?: ""
    }

    fun pickBuildBoard(board: String) {
        buildBoard = board
        buildBoardAuto = false
    }

    /** 'Build on GitHub': starts the workflow for the board with the boxes as ticked, then follows it. */
    fun startBuild() = work {
        val board = buildBoard
        if (board.isEmpty()) throw Exception(str(R.string.build_no_board))
        if (buildJob?.finished == false) throw Exception(str(R.string.build_busy_other))
        working = str(R.string.working_dispatch)
        val a = api()
        val withId = buildInputs.any { it.name == "request_id" }
        val id = if (withId) hex(kotlin.random.Random.nextBytes(4)) else ""
        val inputs = HashMap<String, String>()
        inputs[buildRole] = board
        for ((k, v) in buildOptions) inputs[k] = v.toString()
        if (tokens.usesGroup) inputs.remove(GROUP_HIDDEN)   // the workflow's default: no pre-release
        if (withId) inputs["request_id"] = id
        val at = System.currentTimeMillis()
        github { a.dispatch(GitHubApi.WORKFLOW, a.defaultBranch(), inputs) }
        BuildWatcher.begin(ctx, BuildJob(repo, buildRole, board, id, at))
    }

    fun closeBuild() = BuildWatcher.dismiss(ctx)

    fun forgetBuild() = BuildWatcher.forget(ctx)

    /** Its files are on the phone now: in the releases list, and chosen when this screen asked for them. */
    private suspend fun buildFinished(j: BuildJob) {
        builds = withContext(Dispatchers.IO) { Releases.builds(ctx.filesDir) }
        refreshCacheStats()
        if (step == Step.OFFLINE) loadOfflineData()
        val made = builds.filter { it.release == FirmwareFile.BUILD_PREFIX + j.runNumber && it.env == j.board }
        if (busy || j.role != buildRole) return
        if (step == Step.UPDATE && firmwareTab == 0 && loraSource == Source.BUILD) {
            val f = made.firstOrNull { it.hasLoraOta && it in newCandidates() } ?: return
            loraSource = Source.RELEASES
            pickRelease(f)
        } else if (flashSource == Source.BUILD && (step == Step.FLASH || (step == Step.UPDATE && firmwareTab == 1))) {
            val f = made.firstOrNull { it.hasDfu } ?: return
            flashSource = Source.RELEASES
            flashUpstream = false
            if (f in flashCandidates()) pickFlashRelease(f)
        }
    }

    // ---- settings, app self-update, and cache ----

    fun openSettings(checkNow: Boolean = false) {
        if (step != Step.SETTINGS) settingsReturn = step
        message = ""
        step = Step.SETTINGS
        refreshCacheStats()
        if (checkNow) checkAppUpdate(manual = true)
    }

    fun closeSettings() {
        fleetState.showFieldPrepDialog = false
        step = settingsReturn
        if (step == Step.OFFLINE) loadOfflineData()
    }

    fun updateAutoCheck(enabled: Boolean) {
        autoUpdateCheck = enabled
        AppPrefs.setAutoUpdateCheck(ctx, enabled)
    }

    private var updateCheckJob: Job? = null
    private var updateDownloadJob: Job? = null

    fun checkAppUpdate(manual: Boolean = true) {
        if (checkingAppUpdate) return
        updateCheckJob?.cancel()
        checkingAppUpdate = true
        if (manual) appUpdateError = null
        updateCheckJob = viewModelScope.launch {
            try {
                val rel = withContext(Dispatchers.IO) { AppUpdater.checkLatest(repo, tokens.get(), includePrerelease = BuildConfig.IS_PRERELEASE) }
                val prevTag = availableUpdate?.tag
                latestAppRelease = rel
                val newer = rel != null && AppUpdater.isNewer(rel.version, BuildConfig.VERSION_NAME)
                availableUpdate = if (newer) rel else null
                if (rel?.tag != prevTag) downloadedApk = null
                if (newer) updateBannerDismissed = false
                appUpdateChecked = true
                appUpdateError = null
                AppPrefs.setLastUpdateCheck(ctx)
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                if (manual) appUpdateError = releasesWhy(e)
            } finally {
                checkingAppUpdate = false
            }
        }
    }

    /**
     * Downloads the available APK into cache/updates/, verifies its versionCode is not a downgrade,
     * synchronously flushes the group token preference on IO, and sets [pendingInstallApk] so
     * SettingsScreen launches the installer with the live Activity Context (safe across rotation).
     */
    fun downloadAppUpdate(keepGroupToken: Boolean) {
        val rel = availableUpdate ?: latestAppRelease ?: return
        if (appUpdateDownloading) return
        updateDownloadJob?.cancel()
        appUpdateDownloading = true
        appUpdateProgress = 0
        appUpdateError = null
        downloadedApk = null
        pendingInstallApk = null
        updateDownloadJob = viewModelScope.launch {
            try {
                val dir = java.io.File(ctx.cacheDir, "updates")
                val safeName = rel.apkName.replace(Regex("[^A-Za-z0-9._-]"), "_").ifEmpty { "LoraOta-update.apk" }
                val dest = java.io.File(dir, safeName)
                withContext(Dispatchers.IO) {
                    AppUpdater.downloadApk(rel, dest, tokens.get(), { isActive }) { pct ->
                        viewModelScope.launch(Dispatchers.Main) { appUpdateProgress = pct }
                    }
                    @Suppress("DEPRECATION")
                    val pkgInfo = ctx.packageManager.getPackageArchiveInfo(dest.absolutePath, 0)
                    if (pkgInfo == null || pkgInfo.packageName != ctx.packageName) {
                        dest.delete()
                        throw Exception(str(R.string.err_update_bad_apk))
                    }
                    val archiveCode = androidx.core.content.pm.PackageInfoCompat.getLongVersionCode(pkgInfo)
                    if (archiveCode < BuildConfig.VERSION_CODE.toLong()) {
                        dest.delete()
                        throw Exception("APK versionCode ($archiveCode) < installed (${BuildConfig.VERSION_CODE})")
                    }
                    if (tokens.hasBuiltInGroup || tokens.hasSavedGroup) {
                        if (keepGroupToken) {
                            if (!tokens.persistGroupToken()) {
                                dest.delete()
                                throw Exception(str(R.string.err_update_token))
                            }
                        } else tokens.clearSavedGroup()
                    }
                }
                syncTokenFlags()
                downloadedApk = dest
                pendingInstallApk = dest
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                appUpdateError = releasesWhy(e)
            } finally {
                appUpdateDownloading = false
            }
        }
    }

    /** Installs [apk] via a PackageInstaller session; the outcome comes back through [AppUpdater.installResults]. */
    fun installAppUpdate(apk: java.io.File) {
        viewModelScope.launch {
            try {
                withContext(Dispatchers.IO) { AppUpdater.installApk(ctx, apk) }
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                appUpdateError = e.message ?: e.toString()
            }
        }
    }

    fun refreshCacheStats() {
        viewModelScope.launch {
            val (count, bytes) = withContext(Dispatchers.IO) { Releases.cacheStats(ctx.filesDir) }
            cacheFileCount = count
            cacheBytes = bytes
        }
    }

    fun clearFirmwareCache() = work {
        withContext(Dispatchers.IO) {
            Releases.clearCache(ctx.filesDir)
            java.io.File(ctx.cacheDir, "updates").deleteRecursively()
        }
        downloadedApk = null
        pendingInstallApk = null
        builds = emptyList()
        releases = emptyList()
        olderFound = emptyList()
        releasesLoadedAt = 0L
        upstreamLoadedAt = 0L
        refreshCacheStats()
        message = str(R.string.settings_cache_cleared)
    }

    // ---- repeater 4-tab navigation ----

    fun selectRepeaterTab(tab: RepeaterTab) {
        if ((busy || reconnecting) && tab != repeaterTab) return
        repeaterTab = tab
        if (tab == RepeaterTab.HEALTH) {
            val dev = deviceKey(DeviceKind.REPEATER)
            if (repeaterHealthLoadedFor != dev || healthKind != DeviceKind.REPEATER) {
                resetHealthState(DeviceKind.REPEATER)
                refreshHealth()
            }
        }
    }

    // ---- interactive CLI console (repeater remote & companion local) ----

    fun openCompanionCli() {
        cliReturn = step
        cliKind = DeviceKind.COMPANION
        message = ""
        step = Step.CLI
    }

    fun closeCli() {
        step = cliReturn
    }

    fun clearCliLog(isCompanion: Boolean) = toolsState.clearCliLog(isCompanion)

    /** Shows the logged-in repeater's saved console transcript and commands (none when no one is logged in). */
    suspend fun bindRepeaterCli() = toolsState.bindRepeaterCli(repeater?.let { hex(it.publicKey) } ?: "")

    suspend fun loadCompanionCli() = toolsState.loadCompanionCli()

    /** The repeater console's lines, only while they are the logged-in repeater's own. */
    val shownRepeaterCliLog: List<CliLine>
        get() = if (toolsState.repeaterCliShows(repeater?.let { hex(it.publicKey) } ?: "")) repeaterCliLog else emptyList()

    fun addCliSnippet(cmd: String) = toolsState.addSnippet(cmd)

    fun removeCliSnippet(cmd: String) = toolsState.removeSnippet(cmd)

    /**
     * A console command that may change what the cached settings say: anything but a known read-only one (what the
     * repeater stores can differ from what was typed). The cache is dropped before it goes, whatever the reply
     * (`password` is no setting of the cache: the admin password is never in it).
     */
    private fun noteCliCommand(r: Contact, cmd: String) {
        if (!CliHelper.keepsSettings(cmd)) settingsCache.invalidate(hex(r.publicKey))
    }

    fun sendCliCommand(rawCommand: String, isCompanion: Boolean) = work {
        val cmd = rawCommand.trim()
        if (cmd.isEmpty()) return@work
        // the repeater the command goes to: its replies are saved for it even if another one is open by then
        val target = if (isCompanion) null else repeater?.let { hex(it.publicKey) } ?: return@work
        if (target != null) toolsState.bindRepeaterCli(target) else toolsState.loadCompanionCli()
        toolsState.addCliHistory(isCompanion, cmd)
        toolsState.appendCli(isCompanion, cmd, CliLineKind.COMMAND)
        working = cmd
        val t0 = System.currentTimeMillis()

        if (isCompanion) {
            if (CliHelper.expectsNoReply(cmd)) {
                try {
                    companion.cli(cmd)
                } catch (e: CancellationException) {
                    throw e
                } catch (_: Exception) {
                    // no-reply commands (reboot/poweroff) disconnect before answering
                }
                toolsState.appendCli(true, str(R.string.cli_sent_no_reply), CliLineKind.INFO)
                return@work
            }
            try {
                val reply = companion.cli(cmd).trim()
                val rtt = (System.currentTimeMillis() - t0).coerceAtLeast(1L)
                toolsState.appendCli(true, reply.ifEmpty { "OK" }, CliLineKind.REPLY, durationMs = rtt)
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                toolsState.appendCli(true, e.message ?: e.toString(), CliLineKind.ERROR)
            }
            return@work
        }

        val r = repeater ?: return@work
        if (canReadRepeater == null) {
            canReadRepeater = probeCanReadRepeater()
        }
        noteCliCommand(r, cmd)
        if (CliHelper.expectsNoReply(cmd)) {
            companion.sendRemoteCli(r, cmd)
            if (cmd.equals("reboot", ignoreCase = true) || cmd.equals("clkreboot", ignoreCase = true)) {
                toolsState.needsRelogin = true
            }
            toolsState.appendCli(false, str(R.string.cli_sent_no_reply), CliLineKind.INFO, device = target)
            return@work
        }
        if (canReadRepeater != true) {
            // Stock companion firmware: fire-and-forget command without captured reply
            companion.sendRemoteCli(r, cmd)
            toolsState.appendCli(false, str(R.string.cli_sent_stock_companion), CliLineKind.INFO, device = target)
            return@work
        }
        val reply = try {
            RepeaterBackup.ask(companion, r, cmd)
        } finally {
            withContext(NonCancellable) { runCatching { companion.captureCli(0) } }
        }
        val rtt = (System.currentTimeMillis() - t0).coerceAtLeast(1L)
        if (reply == null) {
            toolsState.appendCli(false, str(R.string.cli_timeout), CliLineKind.ERROR, durationMs = rtt, device = target)
        } else {
            toolsState.appendCli(false, reply.trim(), CliLineKind.REPLY, durationMs = rtt, device = target)
            // the repeater took the new admin password: keep the saved one in step with it
            val newPw = CliHelper.newPasswordOf(cmd)
            if (newPw != null && reply.trim().removePrefix("> ").startsWith("password now", ignoreCase = true) &&
                hasSavedPassword(r)) {
                savePassword(r, newPw)
            }
        }
    }

    // ---- repeater quick actions, relogin & neighbors ----

    /** Re-authenticates to the currently open repeater using its saved Keystore password (e.g. after reboot). */
    fun reloginCurrentRepeater() = work {
        val r = repeater ?: return@work
        val pw = savedPassword(r)
        if (pw.isNullOrEmpty()) throw Exception(str(R.string.relogin_no_password))
        val learned = signIn(r, pw)
        if (learned != null) repeater = learned
        toolsState.needsRelogin = false
        inspect(learned ?: r, learned?.hops, withOta = repeaterTab == RepeaterTab.FIRMWARE)
        message = str(R.string.relogin_done)
    }

    /**
     * From the Health history: the clock of the page's device (a repeater over the air, the companion by its own
     * command), then a word on when its history gets real times.
     */
    fun syncHistoryClock() {
        if (healthKind != DeviceKind.COMPANION) { syncRepeaterClock(forHistory = true); return }
        work {
            working = str(R.string.qa_clock_sync)
            try {
                companion.setDeviceTime(System.currentTimeMillis() / 1000L)
                message = str(R.string.history_clock_set)
            } catch (e: io.github.n3tk0.loraota.ble.CompanionError) {
                // its own refusal: a time behind its clock (already set)
                if (e.errCode == null || e is io.github.n3tk0.loraota.ble.TxOffError) throw e
                message = str(R.string.qa_clock_already_ahead)
            }
        }
    }

    /** Sets repeater UTC clock directly from the phone's epoch time (`time <epoch>`), independent of companion RTC drift. */
    fun syncRepeaterClock(forHistory: Boolean = false) = work {
        val r = repeater ?: return@work
        if (canReadRepeater == null) {
            canReadRepeater = probeCanReadRepeater()
        }
        val cmd = "time ${System.currentTimeMillis() / 1000L}"
        working = str(R.string.qa_clock_sync)
        if (canReadRepeater != true) {
            companion.sendRemoteCli(r, cmd)
            toolsState.lastClockReply = str(R.string.cli_sent_stock_companion)
            // no reply to check: still say when the history gets its times
            message = if (forHistory) str(R.string.qa_clock_sent) + " " + str(R.string.history_clock_set_unconfirmed) else str(R.string.qa_clock_sent)
            return@work
        }
        val reply = try {
            RepeaterBackup.ask(companion, r, cmd)?.trim()
        } finally {
            withContext(NonCancellable) { runCatching { companion.captureCli(0) } }
        }
        when {
            reply == null -> throw Exception(str(R.string.health_no_answer))
            reply.contains("cannot go backwards", ignoreCase = true) -> {
                toolsState.lastClockReply = reply
                message = str(R.string.qa_clock_already_ahead)
            }
            reply.startsWith("OK", ignoreCase = true) -> {
                toolsState.lastClockReply = reply
                message = if (forHistory) str(R.string.history_clock_set) else reply
            }
            else -> {
                toolsState.lastClockReply = reply
                throw Exception(reply)
            }
        }
    }

    fun sendRepeaterAdvert(flood: Boolean = true) = work {
        val r = repeater ?: return@work
        val cmd = if (flood) "advert" else "advert.zerohop"
        if (canReadRepeater == null) {
            canReadRepeater = probeCanReadRepeater()
        }
        working = str(R.string.qa_advert)
        if (canReadRepeater != true) {
            companion.sendRemoteCli(r, cmd)
            message = str(R.string.qa_advert_sent)
            return@work
        }
        val reply = try {
            RepeaterBackup.ask(companion, r, cmd)?.trim()
        } finally {
            withContext(NonCancellable) { runCatching { companion.captureCli(0) } }
        }
        message = reply ?: str(R.string.qa_advert_sent)
    }

    fun rebootRepeater() = work {
        val r = repeater ?: return@work
        working = str(R.string.qa_reboot)
        settingsCache.invalidate(hex(r.publicKey))
        companion.sendRemoteCli(r, "reboot")
        toolsState.needsRelogin = true
        message = str(R.string.qa_reboot_sent)
    }

    /** Lets the neighbors card ask again after an error. */
    fun clearNeighborsError() { toolsState.neighborsError = null }

    /** How a repeater's neighbor list was read successfully this session (so airtime is not wasted on dead ends). */
    private enum class NeighborMethod { V1, V0, CLI_NAMES, CLI_PLAIN }
    private val neighborMethods = HashMap<String, NeighborMethod>()

    /** Keys the "resolve names" actions already asked over LoRa this session (cleared by an explicit refresh). */
    private val resolveTried = HashSet<String>()

    /** Airtime in seconds of one CLI/binary request and its reply to [r]; 0 when [r] is reached over BLE. */
    private fun requestAirtime(r: Contact): Double {
        if (companion.bleLink(r) != null) return 0.0
        val pathBytes = r.outPath?.size ?: 0
        return radioAirtime(64 + pathBytes) + radioAirtime(64)
    }

    /**
     * Fetches up to [maxTotal] neighbors with full 32-byte public keys via `REQ_TYPE_GET_NEIGHBOURS`: v1 (with names)
     * first, then v0 when v1 gets no usable answer; the method that worked is remembered per repeater.
     * The LoRa airtime budget is always checked; [onBudgetExhausted] is only for reporting.
     * Returns null on transport/timeout failure (so caller may fall back to CLI `neighbors`).
     */
    private suspend fun fetchBinaryNeighbors32(
        r: Contact,
        maxTotal: Int = NEIGHBORS_MAX,
        onBudgetExhausted: (() -> Unit)? = null,
        startOffset: Int = 0,
        already: List<NeighborEntry> = emptyList(),
        progressLabel: String? = null,
    ): List<NeighborEntry>? {
        val overLora = companion.bleLink(r) == null
        val rKey = hex(r.publicKey)
        var useV1 = neighborMethods[rKey] != NeighborMethod.V0
        val repPool = repeaterNamePool()
        val devPool = nonChatDevicePool()
        val out = ArrayList<NeighborEntry>(already)
        val seenKeys = HashSet<String>()
        for (e in already) (e.pubKeyHex ?: e.prefixHex).lowercase(java.util.Locale.ROOT).let { seenKeys.add(it) }
        var offset = startOffset
        var retried = false
        binaryNeighborsTotal = 0
        while (offset < maxTotal) {
            val secs = if (overLora) requestAirtime(r) else 0.0
            if (overLora && !fitsLoRaBudget(secs)) {
                onBudgetExhausted?.invoke()
                return if (offset == 0) null else out.sortedBy { it.secsAgo }
            }
            val req = if (useV1) {
                RepeaterNeighbors.buildRequestV1(
                    count = RepeaterNeighbors.MAX_FULL_KEY_PER_PAGE,
                    offset = offset,
                    orderBy = RepeaterNeighbors.ORDER_NEWEST,
                    pubKeyPrefixLen = RepeaterNeighbors.FULL_PUBKEY_LEN,
                )
            } else {
                RepeaterNeighbors.buildRequest(
                    count = RepeaterNeighbors.MAX_FULL_KEY_PER_PAGE,
                    offset = offset,
                    orderBy = RepeaterNeighbors.ORDER_NEWEST,
                    pubKeyPrefixLen = RepeaterNeighbors.FULL_PUBKEY_LEN,
                )
            }
            var txOff = false
            val raw = try {
                val tag = companion.sendRequest(r, req)
                companion.awaitResponse(tag, 7000L)
            } catch (e: kotlinx.coroutines.CancellationException) {
                throw e
            } catch (e: io.github.n3tk0.loraota.ble.TxOffError) {
                txOff = true
                throw e
            } catch (_: Exception) {
                null
            } finally {
                if (overLora && !txOff) chargeLoRaBudget(secs)
            }
            var page: RepeaterNeighbors.Page? = null
            if (raw != null) {
                if (useV1) {
                    page = RepeaterNeighbors.parseReplyV1(raw, RepeaterNeighbors.FULL_PUBKEY_LEN)
                    if (page == null) {
                        // an older firmware answers in the v0 layout: no second request needed
                        page = RepeaterNeighbors.parseReply(raw, RepeaterNeighbors.FULL_PUBKEY_LEN)
                        if (page != null) {
                            useV1 = false
                            neighborMethods[rKey] = NeighborMethod.V0
                        }
                    }
                } else {
                    page = RepeaterNeighbors.parseReply(raw, RepeaterNeighbors.FULL_PUBKEY_LEN)
                }
            }
            if (page == null) {
                if (useV1 && offset == 0 && neighborMethods[rKey] == null) {
                    useV1 = false   // no answer or unsupported: try v0
                    continue
                }
                // a lost packet on a busy channel: ask for the same page once more before giving up
                if (raw == null && !retried) {
                    retried = true
                    continue
                }
                return if (offset == 0) null else out.sortedBy { it.secsAgo }
            }
            retried = false
            neighborMethods[rKey] = if (useV1) NeighborMethod.V1 else NeighborMethod.V0
            binaryNeighborsTotal = page.totalCount
            if (offset == 0 && page.totalCount == 0) return emptyList()
            for (e in page.entries) {
                val keyHex = e.pubKeyHex.lowercase(java.util.Locale.ROOT)
                if (!seenKeys.add(keyHex)) continue
                val fwName = e.name?.takeIf { it.isNotBlank() }
                if (fwName != null) fleetState.rememberRepeaterName(keyHex, fwName)
                val resolved = fwName ?: PathNameResolver.resolveSingle(keyHex, repPool, devPool, fallbackLookup = { fallbackNameLookup(it, r) })
                val name = resolved.takeUnless { PathNameResolver.isUnresolved(it, keyHex) }
                out.add(NeighborEntry(e.prefix8Hex, e.secsAgo, e.snrDb, name, keyHex))
            }
            if (page.entries.isEmpty()) break
            offset += page.entries.size
            if (offset >= minOf(page.totalCount, maxTotal)) break
            working = (progressLabel?.let { "$it · " } ?: "") + str(R.string.working_neighbors_progress, out.size, page.totalCount)
        }
        return out.sortedBy { it.secsAgo }
    }

    /** The repeater's own neighbour count from the last binary page (0: unknown, e.g. CLI). */
    private var binaryNeighborsTotal = 0

    /** 'Load the rest': asks for the pages after the ones the list already has (a page was lost or the budget ran out). */
    fun loadMoreNeighbors() = work {
        val r = repeater ?: return@work
        val have = toolsState.neighbors.toList()
        working = str(R.string.working_neighbors_progress, have.size, toolsState.neighborsTotal)
        var budgetExhausted = false
        val more = try {
            fetchBinaryNeighbors32(r, onBudgetExhausted = { budgetExhausted = true }, startOffset = have.size, already = have)
        } catch (_: io.github.n3tk0.loraota.ble.TxOffError) {
            txOffAsk = true
            message = str(R.string.err_tx_off)
            messageIsError = true
            return@work
        }
        if (more == null) {
            message = str(if (budgetExhausted) R.string.link_state_budget else R.string.health_no_answer)
            messageIsError = true
            return@work
        }
        // the repeater's count now (some may have expired since the first read); nothing new: the list is all there is
        if (binaryNeighborsTotal > 0) toolsState.neighborsTotal = binaryNeighborsTotal
        if (more.size <= have.size) {
            if (!budgetExhausted) toolsState.neighborsTotal = minOf(toolsState.neighborsTotal, have.size)
            message = str(if (budgetExhausted) R.string.link_state_budget else R.string.neighbors_no_more)
            messageIsError = budgetExhausted
            return@work
        }
        toolsState.neighbors.clear()
        toolsState.neighbors.addAll(more)
        fleetState.recordObservedNeighbors(hex(r.publicKey), more)
        if (budgetExhausted) {
            message = str(R.string.link_state_budget)
            messageIsError = true
        }
    }

    /**
     * Queries paginated `neighbors.names [offset]` CLI output from upgraded repeater firmware.
     * Returns null immediately (without extra timeout) on stock repeaters that answer `Unknown command`
     * or send an empty answer without the `-none-` marker. Every page checks and charges the airtime budget.
     */
    private suspend fun fetchCliNeighborNames(
        r: Contact,
        lookupPool: Map<String, String>,
        maxTotal: Int = CLI_NAMES_MAX,
        onBudgetExhausted: (() -> Unit)? = null,
    ): List<NeighborEntry>? {
        val out = ArrayList<NeighborEntry>()
        val seenPrefix = HashSet<String>()
        var offset = 0
        val overLora = companion.bleLink(r) == null
        try {
            while (offset < maxTotal) {
                val secs = if (overLora) requestAirtime(r) else 0.0
                if (overLora && !fitsLoRaBudget(secs)) {
                    onBudgetExhausted?.invoke()
                    return if (offset == 0) null else out.sortedBy { it.secsAgo }
                }
                val cmd = if (offset == 0) "neighbors.names" else "neighbors.names $offset"
                var txOff = false
                val rawOrNull = try {
                    RepeaterBackup.ask(companion, r, cmd)
                } catch (e: io.github.n3tk0.loraota.ble.TxOffError) {
                    txOff = true
                    throw e
                } finally {
                    if (overLora && !txOff) chargeLoRaBudget(secs)
                }
                val raw = rawOrNull ?: return if (offset == 0) null else out
                val trimmed = raw.trim().removePrefix("> ").trim()
                if (trimmed.startsWith("Unknown", ignoreCase = true) || trimmed.startsWith("Err", ignoreCase = true)) {
                    return if (offset == 0) null else out
                }
                val page = NeighborsNamesParser.parsePage(raw, lookupPool) { fallbackNameLookup(it, r) }
                if (page.unsupported) return if (offset == 0) null else out
                for (e in page.entries) {
                    if (seenPrefix.add(e.prefixHex.lowercase(java.util.Locale.ROOT))) {
                        out.add(e)
                    }
                }
                // advance by the rows the firmware returned, so a row we could not parse is not asked again
                if (!page.hasMore || page.returnedLines == 0) break
                offset += page.returnedLines
            }
        } finally {
            withContext(NonCancellable) { runCatching { companion.captureCli(0) } }
        }
        return out.sortedBy { it.secsAgo }
    }

    fun loadNeighbors() = work {
        val r = repeater ?: return@work
        val rKey = hex(r.publicKey)
        // an explicit refresh may ask again about keys an earlier "resolve names" gave up on
        resolveTried.removeAll { it.startsWith("$rKey/") }
        working = str(R.string.working_neighbors)
        var budgetExhausted = false
        val onBudget = { budgetExhausted = true }
        fun budgetError() {
            toolsState.neighborsError = str(R.string.link_state_budget)
            toolsState.neighborsLoaded = true
        }
        val known = neighborMethods[rKey]
        val cliOnly = known == NeighborMethod.CLI_NAMES || known == NeighborMethod.CLI_PLAIN
        val binary = if (cliOnly) null else try {
            fetchBinaryNeighbors32(r, onBudgetExhausted = onBudget)
        } catch (_: io.github.n3tk0.loraota.ble.TxOffError) {
            txOffAsk = true
            toolsState.neighborsError = str(R.string.err_tx_off)
            return@work
        }
        if (binary != null) {
            var enriched = binary
            if (binary.any { it.resolvedName == null } && neighborMethods[rKey] != NeighborMethod.V1) {
                if (canReadRepeater == null) {
                    canReadRepeater = runCatching { probeCanReadRepeater() }.getOrDefault(false)
                }
                if (canReadRepeater == true) {
                    val lookupPool = nonChatDevicePool() + repeaterNamePool()
                    val cliNamed = runCatching { fetchCliNeighborNames(r, lookupPool, onBudgetExhausted = onBudget) }.getOrNull()
                    if (!cliNamed.isNullOrEmpty()) {
                        val prefixCounts = binary.groupingBy { it.prefixHex.lowercase(java.util.Locale.ROOT) }.eachCount()
                        val byUniquePrefix = cliNamed
                            .filter { !it.resolvedName.isNullOrBlank() && prefixCounts[it.prefixHex.lowercase(java.util.Locale.ROOT)] == 1 }
                            .associateBy { it.prefixHex.lowercase(java.util.Locale.ROOT) }
                        enriched = binary.map { b ->
                            val hit = byUniquePrefix[b.prefixHex.lowercase(java.util.Locale.ROOT)]
                            val advertName = hit?.resolvedName
                            if (b.resolvedName == null && !advertName.isNullOrBlank()) {
                                b.pubKeyHex?.let { fleetState.rememberRepeaterName(it, advertName) }
                                b.copy(resolvedName = advertName)
                            } else {
                                b
                            }
                        }
                    }
                }
            }
            toolsState.neighborsError = null
            toolsState.neighborsTotal = binaryNeighborsTotal
            toolsState.neighbors.clear()
            toolsState.neighbors.addAll(enriched)
            toolsState.neighborsLoaded = true
            fleetState.recordObservedNeighbors(hex(r.publicKey), enriched)
            if (budgetExhausted) {
                message = str(R.string.link_state_budget)
                messageIsError = true
            }
            return@work
        }
        if (budgetExhausted) {
            budgetError()
            return@work
        }

        if (canReadRepeater == null) {
            canReadRepeater = probeCanReadRepeater()
        }
        if (canReadRepeater != true) {
            toolsState.neighborsError = str(R.string.health_no_answer)
            toolsState.neighborsLoaded = true
            return@work
        }
        val lookupPool = nonChatDevicePool() + repeaterNamePool()
        val namedCli = if (known == NeighborMethod.CLI_PLAIN) null else try {
            fetchCliNeighborNames(r, lookupPool, onBudgetExhausted = onBudget)
        } catch (e: kotlinx.coroutines.CancellationException) {
            throw e
        } catch (_: Exception) {
            null
        }
        if (namedCli != null) {
            neighborMethods[rKey] = NeighborMethod.CLI_NAMES
            toolsState.neighborsError = null
            toolsState.neighbors.clear()
            toolsState.neighborsTotal = 0
            toolsState.neighbors.addAll(namedCli)
            toolsState.neighborsLoaded = true
            fleetState.recordObservedNeighbors(hex(r.publicKey), namedCli)
            return@work
        }
        if (budgetExhausted) {
            budgetError()
            return@work
        }
        val plainSecs = requestAirtime(r)
        if (!fitsLoRaBudget(plainSecs)) {
            budgetError()
            return@work
        }
        var plainTxOff = false
        val reply = try {
            RepeaterBackup.ask(companion, r, "neighbors")
        } catch (e: kotlinx.coroutines.CancellationException) {
            throw e
        } catch (e: io.github.n3tk0.loraota.ble.TxOffError) {
            plainTxOff = true
            throw e
        } catch (e: Exception) {
            // set an error so the card does not ask again in a loop
            toolsState.neighborsError = e.message ?: e.toString()
            return@work
        } finally {
            if (!plainTxOff) chargeLoRaBudget(plainSecs)
            withContext(NonCancellable) { runCatching { companion.captureCli(0) } }
        }
        if (reply == null) {
            toolsState.neighborsError = str(R.string.health_no_answer)
            toolsState.neighborsLoaded = true
            return@work
        }
        neighborMethods[rKey] = NeighborMethod.CLI_PLAIN
        toolsState.neighborsError = null
        val parsedNeighbors = NeighborsParser.parse(reply, lookupPool) { fallbackNameLookup(it, r) }
        toolsState.neighbors.clear()
        toolsState.neighborsTotal = 0
        toolsState.neighbors.addAll(parsedNeighbors)
        toolsState.neighborsLoaded = true
        fleetState.recordObservedNeighbors(hex(r.publicKey), parsedNeighbors)
    }

    /** Queries unknown neighbors of the active repeater via `ANON_REQ_TYPE_OWNER` over LoRa. */
    fun resolveUnknownNeighbors() = work {
        val r = repeater ?: return@work
        var budgetExhausted = false
        if (toolsState.neighbors.any { it.resolvedName == null && it.pubKeyHex == null } &&
            resolveTried.add("nbr/${hex(r.publicKey)}")
        ) {
            working = str(R.string.working_neighbors)
            val upgraded = try {
                fetchBinaryNeighbors32(r, onBudgetExhausted = { budgetExhausted = true })
            } catch (_: io.github.n3tk0.loraota.ble.TxOffError) {
                txOffAsk = true
                return@work
            }
            if (upgraded != null) {
                toolsState.neighborsTotal = binaryNeighborsTotal
                toolsState.neighbors.clear()
                toolsState.neighbors.addAll(upgraded)
                fleetState.recordObservedNeighbors(hex(r.publicKey), upgraded)
            }
        }

        val rRoute = ManualRoutes.routeOf(r.frame)
        val directKeys = companionDirectRepeaterKeys()
        var resolvedCount = 0
        var asked = 0
        val current = toolsState.neighbors.toList()
        if (!budgetExhausted) {
            for (i in current.indices) {
                if (asked >= 8) break
                val n = current[i]
                if (n.resolvedName != null) continue
                val keyHex = n.pubKeyHex ?: continue
                val pubBytes = ManualRoutes.unhex(keyHex) ?: continue
                if (pubBytes.size != 32) continue
                // a contact with a locked route is never the target whose path is rewritten for a while
                if (savedRoutes[keyHex.lowercase(java.util.Locale.ROOT)]?.locked == true) continue
                if ("${hex(r.publicKey)}/$keyHex" in resolveTried) continue

                val outRoute: ManualRoute?
                val replyRoute: ManualRoute?
                if (rRoute != null) {
                    val hs = rRoute.hashSize.coerceIn(1, 3)
                    if (rRoute.hops.size + 1 > ManualRoutes.maxHops(hs)) continue
                    val hopsToN = rRoute.hops + listOf(r.publicKey.copyOf(hs))
                    outRoute = ManualRoute(hs, hopsToN)
                    replyRoute = ManualRoute(hs, hopsToN.reversed())
                } else if (directKeys.any { it.equals(keyHex, ignoreCase = true) }) {
                    outRoute = null
                    replyRoute = null
                } else {
                    continue
                }

                val pathBytes = outRoute?.let { it.hops.size * it.hashSize } ?: 0
                val secs = radioAirtime(64 + pathBytes) + radioAirtime(64)
                if (!fitsLoRaBudget(secs)) {
                    budgetExhausted = true
                    break
                }

                asked++
                resolveTried.add("${hex(r.publicKey)}/$keyHex")
                working = str(R.string.working_resolve_neighbor, n.prefixHex.uppercase(java.util.Locale.ROOT))
                var txOff = false
                var restoreFailed = false
                val reply = try {
                    companion.askOwnerAlong(pubBytes, outRoute, replyRoute, onRestoreFailed = { restoreFailed = true })
                } catch (_: io.github.n3tk0.loraota.ble.TxOffError) {
                    txOff = true
                    txOffAsk = true
                    return@work
                } catch (_: io.github.n3tk0.loraota.ble.CompanionError) {
                    null
                } finally {
                    if (!txOff) chargeLoRaBudget(secs)
                    if (restoreFailed) reapplySavedRoute(pubBytes)
                }
                if (reply != null) {
                    val (name, _) = reply
                    fleetState.rememberRepeaterName(keyHex, name)
                    val curIdx = toolsState.neighbors.indexOfFirst { it.pubKeyHex == keyHex || it.prefixHex == n.prefixHex }
                    if (curIdx >= 0) {
                        toolsState.neighbors[curIdx] = toolsState.neighbors[curIdx].copy(resolvedName = name)
                    }
                    resolvedCount++
                }
            }
        }
        fleetState.recordObservedNeighbors(hex(r.publicKey), toolsState.neighbors)
        if (budgetExhausted) {
            message = str(R.string.link_state_budget)
            messageIsError = true
        } else {
            message = if (resolvedCount > 0) {
                str(R.string.neighbors_resolved_count, resolvedCount)
            } else {
                str(R.string.neighbors_resolve_none)
            }
        }
    }

    /** Removes a stale neighbor entry from the repeater's neighbor table (`neighbor.remove <hex>`). */
    fun removeNeighbor(prefixHex: String) = work {
        val r = repeater ?: return@work
        val cmd = "neighbor.remove $prefixHex"
        working = cmd
        if (canReadRepeater != true) {
            companion.sendRemoteCli(r, cmd)
            if (toolsState.neighbors.removeAll { it.prefixHex == prefixHex } && toolsState.neighborsTotal > 0) toolsState.neighborsTotal--
            fleetState.recordObservedNeighbors(hex(r.publicKey), toolsState.neighbors)
            message = str(R.string.neighbors_removed)
            return@work
        }
        val reply = try {
            RepeaterBackup.ask(companion, r, cmd)?.trim()
        } finally {
            withContext(NonCancellable) { runCatching { companion.captureCli(0) } }
        }
        if (reply == null) throw Exception(str(R.string.health_no_answer))
        if (!reply.startsWith("OK", ignoreCase = true)) throw Exception(reply)
        if (toolsState.neighbors.removeAll { it.prefixHex == prefixHex } && toolsState.neighborsTotal > 0) toolsState.neighborsTotal--
        fleetState.recordObservedNeighbors(hex(r.publicKey), toolsState.neighbors)
        message = str(R.string.neighbors_removed)
    }

    /**
     * Runs a 5-probe live link/range test (`clock` CLI) against the current repeater,
     * measuring delivery success rate and min/avg/max RTT (ms).
     */
    fun runRepeaterPingTest(count: Int = 5) = work {
        val r = repeater ?: return@work
        if (canReadRepeater == null) {
            canReadRepeater = probeCanReadRepeater()
        }
        if (canReadRepeater != true) throw Exception(str(R.string.health_no_capture))
        toolsState.pingSamples.clear()
        toolsState.pingRunning = true
        try {
            for (seq in 1..count) {
                working = "${str(R.string.ping_title)} ($seq/$count)"
                val t0 = System.currentTimeMillis()
                val reply = try {
                    RepeaterBackup.ask(companion, r, "clock")?.removePrefix("> ")?.trim()
                } finally {
                    withContext(NonCancellable) { runCatching { companion.captureCli(0) } }
                }
                val rtt = (System.currentTimeMillis() - t0).coerceAtLeast(1L)
                if (reply != null) {
                    toolsState.pingSamples.add(io.github.n3tk0.loraota.tools.PingSample(seq, true, rtt, reply))
                } else {
                    toolsState.pingSamples.add(io.github.n3tk0.loraota.tools.PingSample(seq, false, null, str(R.string.cli_timeout)))
                }
                if (seq < count) delay(350L)
            }
        } finally {
            toolsState.pingRunning = false
        }
    }

    // ---- visual repeater settings editor, config profiles & tempradio ----

    fun saveConfigProfile(name: String, settingsSource: Map<String, String> = toolsState.settingsDraft) {
        if (toolsState.saveProfile(name, settingsSource)) {
            message = str(R.string.profile_saved, name.trim())
            messageIsError = false
        }
    }

    fun saveBackupAsProfile(name: String, b: Backup) {
        val map = b.items.filter { it.group == BackupItem.GROUP_SETTING }.associate { it.id to it.value }
        saveConfigProfile(name, map)
    }

    fun applyConfigProfile(profile: io.github.n3tk0.loraota.tools.ConfigProfile) {
        var applied = 0
        for ((k, v) in profile.settings) {
            if (k in io.github.n3tk0.loraota.tools.ConfigProfileLogic.EXCLUDED_KEYS) continue
            if (k in toolsState.settings) {
                toolsState.settingsDraft[k] = v
                applied++
            }
        }
        message = str(R.string.profile_applied, profile.name, applied)
        messageIsError = false
    }

    fun deleteConfigProfile(name: String) = toolsState.deleteProfile(name)

    // ---- the repeater's packet filter (Filter card in Settings) ----

    /** The filter shown in the card; read with [loadFilter], changed with [filterCommand]. */
    val filterConfig get() = toolsState.filter
    val filterLoaded get() = toolsState.filterLoaded
    val filterUnsupported get() = toolsState.filterUnsupported
    val filterStatsStatus get() = toolsState.filterStatsStatus
    val filterStatsAir get() = toolsState.filterStatsAir

    /** One CLI command to the repeater and its reply (null: none came); the capture is switched off again by the caller. */
    private suspend fun filterAsk(r: Contact, cmd: String): String? = RepeaterBackup.ask(companion, r, cmd)

    private suspend fun filterCaptureOff() = withContext(NonCancellable) { runCatching { companion.captureCli(0) } }

    /** Reads the filter: `filter` first (no filter in the firmware: stop), then each setting and list. */
    fun loadFilter() = work {
        val r = repeater ?: return@work
        if (canReadRepeater == null) canReadRepeater = probeCanReadRepeater()
        if (canReadRepeater != true) throw Exception(str(R.string.health_no_capture))
        val queries = RepeaterFilter.LOAD_QUERIES
        var cfg = FilterConfig()
        var missed = 0
        try {
            for ((i, q) in queries.withIndex()) {
                working = "${str(R.string.filter_working_read)} (${i + 1}/${queries.size})"
                val list = RepeaterFilter.listOfQuery(q)
                if (list != null) {
                    // all pages (a reply holds only as many entries as fit the repeater's buffer)
                    val read = RepeaterFilter.readList(list, full = false) { filterAsk(r, it) }
                    if (read == null) { if (++missed >= 3) throw Exception(str(R.string.health_no_answer)); continue }
                    missed = 0
                    cfg = RepeaterFilter.withList(cfg, list, read)
                    continue
                }
                val reply = filterAsk(r, q)
                if (reply == null) {
                    if (i == 0 || ++missed >= 3) throw Exception(str(R.string.health_no_answer))
                    continue
                }
                missed = 0
                if (i == 0 && RepeaterFilter.isUnsupported(reply)) {
                    toolsState.clearFilter()
                    toolsState.filterUnsupported = true
                    toolsState.filterLoaded = true
                    return@work
                }
                cfg = RepeaterFilter.apply(cfg, q, reply)
            }
        } finally {
            filterCaptureOff()
        }
        toolsState.filter = cfg
        toolsState.filterUnsupported = false
        toolsState.filterLoaded = true
        message = str(R.string.filter_loaded)
    }

    /**
     * Sends one changing command (`filter hash 2`, `filter block add ...`); when it took (`> Filter: OK`), reads
     * back [refresh] (the commands that show the changed setting) so the card shows what the repeater has now.
     */
    fun filterCommand(cmd: String, refresh: List<String>) = work {
        val r = repeater ?: return@work
        if (canReadRepeater != true) throw Exception(str(R.string.health_no_capture))
        working = cmd
        settingsCache.invalidate(hex(r.publicKey))   // filter.* are among the cached settings
        try {
            val reply = filterAsk(r, cmd) ?: throw Exception(str(R.string.health_no_answer))
            if (!RepeaterFilter.isOk(reply)) {
                if (RepeaterFilter.isUnsupported(reply)) toolsState.filterUnsupported = true
                message = str(R.string.filter_failed, RepeaterFilter.errorText(reply))
                messageIsError = true
                return@work
            }
            var cfg = toolsState.filter
            for (q in refresh) {
                working = q
                val list = RepeaterFilter.listOfQuery(q)
                if (list != null) {
                    RepeaterFilter.readList(list, full = false) { filterAsk(r, it) }?.let { cfg = RepeaterFilter.withList(cfg, list, it) }
                    continue
                }
                val back = filterAsk(r, q) ?: continue
                cfg = RepeaterFilter.apply(cfg, q, back)
            }
            toolsState.filter = cfg
            message = str(R.string.filter_saved)
        } finally {
            filterCaptureOff()
        }
    }

    /** The statistics: the status line with its drop totals and the airtime the drops saved. */
    fun loadFilterStats() = work {
        val r = repeater ?: return@work
        if (canReadRepeater != true) throw Exception(str(R.string.health_no_capture))
        try {
            working = RepeaterFilter.STATUS
            val status = filterAsk(r, RepeaterFilter.STATUS) ?: throw Exception(str(R.string.health_no_answer))
            working = RepeaterFilter.STATS_AIR
            val air = filterAsk(r, RepeaterFilter.STATS_AIR)
            toolsState.filterStatsStatus = RepeaterFilter.clean(status).ifEmpty { status.trim() }
            toolsState.filterStatsAir = air?.let { RepeaterFilter.clean(it).ifEmpty { it.trim() } }
        } finally {
            filterCaptureOff()
        }
    }

    // ---- the repeater's mailbox (Mailbox card in Settings) ----

    private val mailboxCache by lazy { io.github.n3tk0.loraota.tools.MailboxCache(ctx.getSharedPreferences("mailbox_owners", Context.MODE_PRIVATE)) }

    /** Every repeater's recipients from its last read, by key (hex): the ✉ marks in the repeater lists. */
    var mailboxSummaries by mutableStateOf<Map<String, io.github.n3tk0.loraota.tools.MailboxSummary>>(emptyMap())
        private set

    /** The companion's contacts that are people (type 1): key (hex) to name, for the recipient picker. */
    val peopleContacts = mutableStateListOf<Pair<String, String>>()

    val mailboxStatus get() = toolsState.mailboxStatus
    val mailboxLoaded get() = toolsState.mailboxLoaded
    val mailboxUnsupported get() = toolsState.mailboxUnsupported

    /** The connected companion's own public key (hex), "" when it did not say. */
    val selfKeyHex get() = deviceKey(DeviceKind.COMPANION)

    /** The companion's key for the ✉ marks: "" when none is connected (the start screen then shows what was read). */
    val badgeSelfKey get() = if (hasCompanionConnection) selfKeyHex else ""

    /** The owners with the companion's contact names and "you". */
    val mailboxRecipients get() = io.github.n3tk0.loraota.tools.RepeaterMailbox.recipients(toolsState.mailboxOwners, allContactsByKey, selfKeyHex)

    fun isMailboxOwner(keyHex: String) = io.github.n3tk0.loraota.tools.RepeaterMailbox.isOwner(toolsState.mailboxOwners, keyHex)

    /** The mail is handed over only to an owner heard with no hop: false when the companion has no direct route to this repeater. */
    val mailboxDirect get() = repeater?.hops == 0

    fun refreshMailboxSummaries() {
        viewModelScope.launch { mailboxSummaries = withContext(Dispatchers.IO) { mailboxCache.all() } }
    }

    /** `mailbox` and `mailbox list` into the card; false: the firmware has no mailbox. Remembers the recipients on the phone. */
    private suspend fun readMailbox(r: Contact): Boolean {
        working = io.github.n3tk0.loraota.tools.RepeaterMailbox.STATUS
        val reply = filterAsk(r, io.github.n3tk0.loraota.tools.RepeaterMailbox.STATUS) ?: throw Exception(str(R.string.health_no_answer))
        if (io.github.n3tk0.loraota.tools.RepeaterMailbox.isUnsupported(reply)) {
            toolsState.clearMailbox()
            toolsState.mailboxUnsupported = true
            toolsState.mailboxLoaded = true
            // flashed without a mailbox: no ✉ from an older read
            val key = hex(r.publicKey)
            withContext(Dispatchers.IO) { mailboxCache.remove(key) }
            mailboxSummaries = mailboxSummaries - key
            return false
        }
        val status = io.github.n3tk0.loraota.tools.RepeaterMailbox.parseStatus(reply)
            ?: throw Exception(str(R.string.mailbox_bad_reply, reply.trim().take(80)))
        working = io.github.n3tk0.loraota.tools.RepeaterMailbox.LIST
        val owners = if (status.owners == 0) emptyList() else {
            val l = filterAsk(r, io.github.n3tk0.loraota.tools.RepeaterMailbox.LIST) ?: throw Exception(str(R.string.health_no_answer))
            io.github.n3tk0.loraota.tools.RepeaterMailbox.parseList(l) ?: throw Exception(str(R.string.mailbox_bad_reply, l.trim().take(80)))
        }
        toolsState.mailboxStatus = status
        toolsState.mailboxOwners = owners
        toolsState.mailboxUnsupported = false
        toolsState.mailboxLoaded = true
        val key = hex(r.publicKey)
        val summary = io.github.n3tk0.loraota.tools.MailboxSummary(status.enabled, mailboxRecipients, System.currentTimeMillis())
        withContext(Dispatchers.IO) { mailboxCache.put(key, summary) }
        mailboxSummaries = if (!summary.enabled && summary.recipients.isEmpty()) mailboxSummaries - key else mailboxSummaries + (key to summary)
        return true
    }

    fun loadMailbox() = work {
        val r = repeater ?: return@work
        if (canReadRepeater == null) canReadRepeater = probeCanReadRepeater()
        if (canReadRepeater != true) throw Exception(str(R.string.health_no_capture))
        try {
            if (readMailbox(r)) message = str(R.string.mailbox_loaded)
        } finally {
            filterCaptureOff()
        }
    }

    /**
     * Sends [cmds] in turn (stopping at the first that does not take, whose error is shown), then reads the mailbox back
     * so the card shows what the repeater has now.
     */
    fun mailboxCommand(vararg cmds: String) = work {
        val r = repeater ?: return@work
        if (canReadRepeater != true) throw Exception(str(R.string.health_no_capture))
        try {
            for (cmd in cmds) {
                working = cmd
                val reply = filterAsk(r, cmd) ?: throw Exception(str(R.string.health_no_answer))
                if (!io.github.n3tk0.loraota.tools.RepeaterMailbox.isOk(reply)) {
                    if (io.github.n3tk0.loraota.tools.RepeaterMailbox.isUnsupported(reply)) toolsState.mailboxUnsupported = true
                    message = str(R.string.mailbox_failed, io.github.n3tk0.loraota.tools.RepeaterMailbox.errorText(reply))
                    messageIsError = true
                    runCatching { readMailbox(r) }
                    return@work
                }
            }
            readMailbox(r)
            message = str(R.string.mailbox_saved)
        } finally {
            filterCaptureOff()
        }
    }

    /** The editor from the last read of the half hour, with no request over the air; false when there is none. */
    fun loadCachedSettings(): Boolean {
        val r = repeater ?: return false
        if (busy || toolsState.settingsLoaded || canReadRepeater == false) return false
        val c = settingsCache.fresh(hex(r.publicKey)) ?: return false
        showSettings(c.items, settingsCache.ageMinutes(c))
        return true
    }

    private fun showSettings(items: List<BackupItem>, cachedMin: Int?) {
        toolsState.settings.clear()
        toolsState.settingsDraft.clear()
        for (item in items) {
            if (RepeaterFilter.isBackupId(item.id)) continue   // the Filter card has its own state
            toolsState.settings[item.id] = item.value
            toolsState.settingsDraft[item.id] = item.value
        }
        toolsState.settingsLoaded = true
        settingsCachedMin = cachedMin
    }

    /** [force]: read the repeater again even when the last read is not 30 minutes old. */
    fun loadRepeaterSettings(force: Boolean = false) = work {
        val r = repeater ?: return@work
        if (canReadRepeater == null) {
            canReadRepeater = probeCanReadRepeater()
        }
        if (canReadRepeater != true) throw Exception(str(R.string.health_no_capture))
        val c = if (force) null else settingsCache.fresh(hex(r.publicKey))
        if (c != null) {
            showSettings(c.items, settingsCache.ageMinutes(c))
            message = str(R.string.rset_loaded, toolsState.settings.size)
            return@work
        }
        working = str(R.string.working_read_settings)
        val items = try {
            // with the filter and `ota` too (a backup's whole read): a hash check or the side channel makes it cheap
            val progress: (Int, Int) -> Unit = { i, total ->
                toolsState.settingsProgress = i to total
                working = "${str(R.string.working_read_settings)} ($i/$total)"
            }
            readRepeaterQuick(r, progress) {
                // older firmware: only the settings, key by key (no filter, no `ota`), as the editor always read them
                RepeaterBackup.read(companion, r, withOta = false, progress = progress)
                    .also { settingsCache.put(hex(r.publicKey), it, withOta = false, withFilter = false) }
            }.filter { it.id != RepeaterBackup.PASSWORD }
        } catch (e: NoAnswer) {
            throw Exception(str(R.string.backup_no_answer))
        } finally {
            toolsState.settingsProgress = null
        }
        showSettings(items, null)
        message = str(R.string.rset_loaded, toolsState.settings.size)
    }

    fun updateRepeaterSettingDraft(key: String, value: String) {
        toolsState.settingsDraft[key] = value
    }

    fun resetRepeaterSettingsDraft() {
        toolsState.settingsDraft.clear()
        toolsState.settingsDraft.putAll(toolsState.settings)
    }

    fun changedRepeaterSettings(): Map<String, String> =
        toolsState.settingsDraft.filter { (k, v) -> toolsState.settings[k] != v }

    fun saveRepeaterSettings() = work {
        val r = repeater ?: return@work
        val changed = changedRepeaterSettings()
        if (changed.isEmpty()) return@work
        val normalized = changed.mapValues { (k, v) ->
            io.github.n3tk0.loraota.tools.RepeaterSettingsValidator.normalizeForSave(k, v)
        }
        val items = normalized.map { (k, v) -> BackupItem(GROUP_SETTING, k, k, v) }
        val result = try {
            applyToRepeater(r, items) { i, total ->
                toolsState.settingsProgress = i to total
                working = "${str(R.string.working_save_settings)} ($i/$total)"
            }
        } finally {
            toolsState.settingsProgress = null
        }
        val failedKeys = result.failed.map { it.first.id }.toSet()
        for ((k, v) in normalized) {
            if (k !in failedKeys) {
                toolsState.settings[k] = v
                toolsState.settingsDraft[k] = v
            }
        }
        if (result.failed.isEmpty()) {
            val needsRestart = changed.keys.any { it in RepeaterBackup.NEEDS_RESTART }
            message = if (needsRestart) str(R.string.rset_saved_restart, result.done)
            else str(R.string.rset_saved, result.done)
        } else {
            val firstErr = result.failed.first()
            message = str(R.string.rset_partial, result.done, result.failed.size, "${firstErr.first.id}: ${firstErr.second}")
            messageIsError = true
        }
    }

    /** Sends `tempradio <freq>,<bw>,<sf>,<cr>,<mins>` so the repeater tests new radio params safely and reverts automatically. */
    fun applyTempRadio(command: String) = work {
        val r = repeater ?: return@work
        if (canReadRepeater == null) {
            canReadRepeater = probeCanReadRepeater()
        }
        working = command
        settingsCache.invalidate(hex(r.publicKey))   // the radio is another one for a while
        if (canReadRepeater != true) {
            companion.sendRemoteCli(r, command)
            message = str(R.string.tempradio_sent)
            return@work
        }
        val reply = try {
            RepeaterBackup.ask(companion, r, command)?.trim()
        } finally {
            withContext(NonCancellable) { runCatching { companion.captureCli(0) } }
        }
        if (reply == null) throw Exception(str(R.string.health_no_answer))
        if (!reply.startsWith("OK", ignoreCase = true)) throw Exception(reply)
        message = reply
    }

    // ---- fleet view (pins) & batch health sweep ----

    fun isPinned(contact: Contact) = hex(contact.publicKey) in fleetState.pinnedKeys

    fun togglePin(contact: Contact) = fleetState.togglePin(hex(contact.publicKey))

    fun openSweep() {
        message = ""
        fleetState.sweepEntries.clear()
        fleetState.sweepFinished = false
        fleetState.sweepRunning = false
        for (c in repeaters) {
            // only direct repeaters are pre-ticked: a flood login to a far one costs much more airtime
            if (hasSavedPassword(c) && c.hops == 0) {
                val k = hex(c.publicKey)
                if (k !in fleetState.sweepPicked) fleetState.sweepPicked[k] = true
            }
        }
        step = Step.SWEEP
    }

    fun closeSweep() {
        job?.cancel()
        fleetState.sweepRunning = false
        step = Step.REPEATER
    }

    fun resetSweep() {
        fleetState.sweepEntries.clear()
        fleetState.sweepFinished = false
        fleetState.sweepRunning = false
    }

    /** Opens a repeater directly on the Health tab from a finished Health Sweep row. */
    fun openRepeaterFromSweep(keyHex: String) {
        if (busy || fleetState.sweepRunning) return
        val contact = repeaters.firstOrNull { hex(it.publicKey) == keyHex } ?: return
        val pw = savedPassword(contact)
        if (pw.isNullOrEmpty()) {
            step = Step.REPEATER
            loginSheet = contact
        } else {
            login(contact, pw, initialTab = RepeaterTab.HEALTH)
        }
    }

    // ---- nearby repeaters (zero-hop DISCOVER_REQ) ----

    fun openNearby() {
        message = ""
        nearbyError = ""
        step = Step.NEARBY
        if (!nearbyListening && !busy && !reconnecting) {
            searchNearby()
        }
    }

    fun closeNearby() {
        // Back ends a search or the name requests, not an Add that is under way
        if (nearbyListening || nearbyNaming) job?.cancel()
        nearbyListening = false
        nearbySecondsLeft = 0
        loginSheet = null
        step = Step.REPEATER
    }

    private fun resolveKnownName(reply: NodeDiscover.Reply): String? {
        val prefix = reply.pubKeyHex
        val known = fleetState.knownDeviceNames
        known[prefix]?.takeIf { it.isNotBlank() }?.let { return it }
        return known.entries.firstOrNull { (k, v) ->
            v.isNotBlank() && NodeDiscover.sameNode(k, prefix)
        }?.value
    }

    fun searchNearby() = work {
        nearbyRepeaters.clear()
        nearbyError = ""
        nearbySearched = false
        nearbyListening = true
        val totalSec = (NodeDiscover.LISTEN_MS / 1000L).toInt().coerceAtLeast(1)
        nearbySecondsLeft = totalSec
        working = str(R.string.nearby_searching, totalSec)
        // the countdown starts once the companion has accepted the request (that can take a few seconds)
        var ticker: kotlinx.coroutines.Job? = null
        try {
            companion.discoverRepeaters(
                listenMs = NodeDiscover.LISTEN_MS,
                onListening = {
                    ticker = viewModelScope.launch {
                        for (s in totalSec downTo 1) {
                            nearbySecondsLeft = s
                            working = str(R.string.nearby_searching, s)
                            delay(1000L)
                        }
                        nearbySecondsLeft = 0
                    }
                },
            ) { reply ->
                val contact = repeaters.firstOrNull { reply.matchesKey(it.publicKey) }
                val name = contact?.name?.takeIf { it.isNotBlank() } ?: resolveKnownName(reply)
                val item = NodeDiscover.DiscoveredRepeater(
                    pubKey = reply.pubKey,
                    pubKeyHex = reply.pubKeyHex,
                    outSnr = reply.outSnr,
                    inSnr = reply.inSnr,
                    rssi = reply.rssi,
                    name = name,
                    inContacts = contact != null,
                    contactKeyHex = contact?.let { hex(it.publicKey) },
                    contactHops = contact?.hops,
                )
                NodeDiscover.mergeInOrder(nearbyRepeaters, item)
            }
            ticker?.cancel()
            nearbyListening = false
            nearbySecondsLeft = 0
            sortNearby()
            askNearbyNames()
        } catch (e: CancellationException) {
            throw e
        } catch (e: io.github.n3tk0.loraota.ble.TxOffError) {
            nearbyError = str(R.string.err_tx_off)
            txOffAsk = true
        } catch (e: io.github.n3tk0.loraota.ble.CompanionError) {
            // shown once, in the screen's own card (not again in the bottom status)
            nearbyError = str(R.string.nearby_err_companion, e.message ?: "")
        } catch (e: Exception) {
            nearbyError = e.message ?: e.toString()
        } finally {
            ticker?.cancel()
            nearbyListening = false
            nearbyNaming = false
            nearbySecondsLeft = 0
            nearbySearched = true
            sortNearby()
        }
    }

    private fun sortNearby() {
        if (nearbyRepeaters.size > 1) {
            val sorted = NodeDiscover.sortStrongest(nearbyRepeaters.toList())
            nearbyRepeaters.clear()
            nearbyRepeaters.addAll(sorted)
        }
    }

    /**
     * Asks each found repeater with no known name for its name and owner (anonymous `ANON_REQ_TYPE_OWNER`,
     * direct zero-hop, no login), one at a time: the companion follows one request at a time.
     */
    private suspend fun askNearbyNames() {
        // a contact without a name only on a zero-hop route: the repeater answers this request only direct
        val todo = nearbyRepeaters.filter { it.name == null && it.hasFullKey && (!it.inContacts || it.contactHops == 0) }
            .map { it.pubKeyHex }
        if (todo.isEmpty()) return
        nearbyNaming = true
        try {
            for (keyHex in todo) {
                val item = nearbyRepeaters.firstOrNull { it.pubKeyHex == keyHex } ?: continue
                working = str(R.string.nearby_naming, item.shortId)
                val (tag, est) = try {
                    companion.anonRequest(item.pubKey, NodeDiscover.ownerRequestData())
                } catch (e: io.github.n3tk0.loraota.ble.TxOffError) {
                    txOffAsk = true
                    return
                } catch (e: io.github.n3tk0.loraota.ble.CompanionError) {
                    return   // an older companion firmware (no requests to keys outside its contacts): names stay unknown
                }
                val data = companion.awaitResponse(tag, (est.toLong() + 1500L).coerceIn(2500L, 8000L)) ?: continue
                val (name, owner) = NodeDiscover.parseOwnerReply(data) ?: continue
                fleetState.rememberRepeaterName(keyHex, name)
                val idx = nearbyRepeaters.indexOfFirst { it.pubKeyHex == keyHex }
                if (idx >= 0) {
                    val cur = nearbyRepeaters[idx]
                    nearbyRepeaters[idx] = NodeDiscover.DiscoveredRepeater(
                        pubKey = cur.pubKey,
                        pubKeyHex = cur.pubKeyHex,
                        outSnr = cur.outSnr,
                        inSnr = cur.inSnr,
                        rssi = cur.rssi,
                        name = name,
                        inContacts = cur.inContacts,
                        contactKeyHex = cur.contactKeyHex,
                        contactHops = cur.contactHops,
                        owner = owner,
                    )
                }
            }
        } finally {
            nearbyNaming = false
        }
    }

    fun openNearbyRepeater(item: NodeDiscover.DiscoveredRepeater) {
        if (busy || nearbyListening) return
        val contact = findContactForNearby(item) ?: return
        message = ""
        val saved = savedPassword(contact)
        if (!saved.isNullOrEmpty()) login(contact, saved) else loginSheet = contact
    }

    fun editNearbyRepeaterPassword(item: NodeDiscover.DiscoveredRepeater) {
        if (busy || nearbyListening) return
        val contact = findContactForNearby(item) ?: return
        message = ""
        loginSheet = contact
    }

    private fun findContactForNearby(item: NodeDiscover.DiscoveredRepeater): Contact? {
        val byHex = item.contactKeyHex?.let { k -> repeaters.firstOrNull { hex(it.publicKey) == k } }
        if (byHex != null) return byHex
        return repeaters.firstOrNull { NodeDiscover.sameNode(hex(it.publicKey), item.pubKeyHex) }
    }

    fun addNearbyRepeater(item: NodeDiscover.DiscoveredRepeater) = work {
        if (!item.hasFullKey) throw Exception(str(R.string.nearby_err_prefix_only))
        nearbyAddingKey = item.pubKeyHex
        working = str(R.string.nearby_adding)
        try {
            val contactName = item.name?.takeIf { it.isNotBlank() } ?: "Repeater ${item.shortId}"
            val frame = NodeDiscover.newRepeaterContactFrame(item.pubKey, contactName)
            companion.addContact(frame)
            nearbyAdded[item.pubKeyHex] = Contact(frame.copyOf(NodeDiscover.LISTED_CONTACT_LEN))
            loadRepeaters()
            val added = repeaters.firstOrNull { NodeDiscover.sameNode(hex(it.publicKey), item.pubKeyHex) }
            val finalName = added?.name?.takeIf { it.isNotBlank() } ?: contactName
            val idx = nearbyRepeaters.indexOfFirst { NodeDiscover.sameNode(it.pubKeyHex, item.pubKeyHex) }
            if (idx >= 0) {
                val cur = nearbyRepeaters[idx]
                nearbyRepeaters[idx] = NodeDiscover.DiscoveredRepeater(
                    pubKey = cur.pubKey,
                    pubKeyHex = cur.pubKeyHex,
                    outSnr = cur.outSnr,
                    inSnr = cur.inSnr,
                    rssi = cur.rssi,
                    name = finalName,
                    inContacts = true,
                    contactKeyHex = added?.let { hex(it.publicKey) } ?: cur.pubKeyHex,
                    contactHops = added?.hops ?: 0,
                    owner = cur.owner,
                )
            }
            message = str(R.string.nearby_added, finalName)
        } finally {
            nearbyAddingKey = null
        }
    }

    // ---- far repeaters: out of direct range, from what the app already knows ----

    suspend fun farRepeatersAsync(): List<io.github.n3tk0.loraota.tools.FarRepeater> =
        withContext(kotlinx.coroutines.Dispatchers.Default) { runCatching { farRepeaters() }.getOrDefault(emptyList()) }

    private fun farRepeaters(): List<io.github.n3tk0.loraota.tools.FarRepeater> {
        val contacts = repeaters.toList().filter { it.isRepeater }.map {
            io.github.n3tk0.loraota.tools.FarRepeaters.KnownContact(hex(it.publicKey), it.name, it.hops, it.coords)
        }
        return io.github.n3tk0.loraota.tools.FarRepeaters.build(
            contacts = contacts,
            observed = fleetState.observedNeighbors.toMap(),
            directory = fleetState.mapDirectory.entriesList,
            names = fleetState.knownDeviceNames.toMap() + repeaterNamePool(),
            exclude = nearbyRepeaters.toList().map { it.pubKeyHex },
            self = myCoords(),
            reference = referenceCoords(),
        )
    }

    /** A far repeater in contacts: log in (saved password) or ask for the password, as the nearby ones. */
    fun openFarRepeater(item: io.github.n3tk0.loraota.tools.FarRepeater) {
        if (busy || nearbyListening) return
        val contact = item.contactKeyHex?.let { k -> repeaters.firstOrNull { hex(it.publicKey).equals(k, ignoreCase = true) } } ?: return
        message = ""
        val saved = savedPassword(contact)
        if (!saved.isNullOrEmpty()) login(contact, saved) else loginSheet = contact
    }

    /**
     * Adds a far repeater to the companion's contacts. A neighbour of a repeater we can reach gets the path to that
     * repeater plus one hop; anything else stays on flood until the companion learns a path.
     */
    fun addFarRepeater(item: io.github.n3tk0.loraota.tools.FarRepeater) = work {
        if (!item.hasFullKey) throw Exception(str(R.string.nearby_err_prefix_only))
        nearbyAddingKey = item.keyHex
        working = str(R.string.nearby_adding)
        try {
            val pubKey = ManualRoutes.unhex(item.keyHex) ?: throw Exception(str(R.string.nearby_err_prefix_only))
            val frame = NodeDiscover.newRepeaterContactFrame(pubKey, item.name.ifBlank { "Repeater ${item.shortId}" })
            companion.addContact(frame)
            loadRepeaters()
            val added = repeaters.firstOrNull { NodeDiscover.sameNode(hex(it.publicKey), item.keyHex) }
                ?: throw Exception(str(R.string.route_no_contact))
            val via = item.viaKeyHex?.let { v -> repeaters.firstOrNull { NodeDiscover.sameNode(hex(it.publicKey), v) } }
            val viaRoute = via?.let { ManualRoutes.routeOf(it.frame) }
            var viaName: String? = null
            if (via != null && viaRoute != null) {
                val hashSize = if (viaRoute.hops.isNotEmpty()) viaRoute.hashSize else routeHashSize
                val hops = io.github.n3tk0.loraota.tools.FarRepeaters.pathVia(
                    viaRoute.hops, via.publicKey, hashSize, ManualRoutes.maxHops(hashSize),
                )
                if (hops != null) {
                    applyRouteNow(added, ManualRoute(hashSize, hops))
                    viaName = via.name.ifBlank { hex(via.publicKey).take(8).uppercase(java.util.Locale.ROOT) }
                }
            }
            message = if (viaName != null) str(R.string.far_added_via, added.name.ifBlank { item.name }, viaName)
            else str(R.string.far_added_flood, added.name.ifBlank { item.name })
        } finally {
            nearbyAddingKey = null
        }
    }

    /**
     * 'Search further': the open repeater and the other repeaters with a saved password and a known path (at most
     * [FAR_SCAN_MAX]) are asked for their neighbours, within the LoRa airtime budget; every list widens 'Far'.
     */
    fun searchFarther() = work {
        val open = repeater ?: throw Exception(str(R.string.far_need_login))
        val others = repeaters.toList().filter {
            it.isRepeater && !sameRepeater(it) && it.hops != null && hasSavedPassword(it)
        }.sortedBy { it.hops ?: 99 }
        val list = (listOf(open) + others).take(FAR_SCAN_MAX)
        var read = 0
        var budgetOut = false
        for ((i, c) in list.withIndex()) {
            val label = str(R.string.far_scanning, c.name.ifBlank { hex(c.publicKey).take(8).uppercase(java.util.Locale.ROOT) }, i + 1, list.size)
            working = label
            val overLora = companion.bleLink(c) == null
            if (overLora && !fitsLoRaBudget(requestAirtime(c) * 2)) { budgetOut = true; break }
            if (!sameRepeater(c)) {
                // along the path the companion already has: no path reset and no flood login (that would load the
                // whole mesh); a repeater that does not answer this way is skipped
                val pw = savedPassword(c) ?: continue
                val loginSecs = if (overLora) requestAirtime(c) else 0.0
                val ok = try {
                    companion.login(c, pw)
                } catch (e: CancellationException) {
                    throw e
                } catch (e: io.github.n3tk0.loraota.ble.TxOffError) {
                    throw e
                } catch (_: Exception) {
                    false
                } finally {
                    if (overLora) chargeLoRaBudget(loginSecs)
                }
                if (!ok) continue
            }
            val got = fetchBinaryNeighbors32(c, onBudgetExhausted = { budgetOut = true }, progressLabel = label)
            if (got != null) {
                fleetState.recordObservedNeighbors(hex(c.publicKey), got)
                if (sameRepeater(c)) {
                    toolsState.neighborsTotal = binaryNeighborsTotal
                    toolsState.neighbors.clear()
                    toolsState.neighbors.addAll(got)
                    toolsState.neighborsLoaded = true
                    toolsState.neighborsError = null
                }
                read++
            }
            if (budgetOut) break
        }
        message = if (budgetOut) str(R.string.far_scan_budget, read) else str(R.string.far_scan_done, read)
        messageIsError = budgetOut
    }

    fun startSweep() = work {
        if (canReadRepeater == null) {
            canReadRepeater = probeCanReadRepeater()
        }
        if (canReadRepeater != true) throw Exception(str(R.string.health_no_capture))
        val selected = repeaters.filter { hasSavedPassword(it) && fleetState.sweepPicked[hex(it.publicKey)] == true }
        if (selected.isEmpty()) return@work
        fleetState.sweepEntries.clear()
        for (c in selected) fleetState.sweepEntries.add(SweepEntry(hex(c.publicKey), c.name))
        runSweepIndices(fleetState.sweepEntries.indices.toList())
    }

    /** Re-runs Health Sweep on entries that failed or remained pending after a stopped sweep. */
    fun retryFailedSweep() = work {
        if (canReadRepeater != true) throw Exception(str(R.string.health_no_capture))
        val failedIndices = fleetState.sweepEntries.indices.filter {
            val st = fleetState.sweepEntries[it].status
            st == SweepStatus.FAILED || st == SweepStatus.PENDING
        }
        if (failedIndices.isEmpty()) return@work
        for (i in failedIndices) {
            fleetState.sweepEntries[i] = fleetState.sweepEntries[i].copy(status = SweepStatus.PENDING, detail = "")
        }
        runSweepIndices(failedIndices)
    }

    private suspend fun runSweepIndices(indices: List<Int>) {
        fleetState.sweepRunning = true
        fleetState.sweepFinished = false
        try {
            for ((stepNum, idx) in indices.withIndex()) {
                val existing = fleetState.sweepEntries.getOrNull(idx) ?: continue
                val c = repeaters.firstOrNull { hex(it.publicKey) == existing.key }
                if (c == null) {
                    fleetState.sweepEntries[idx] = existing.copy(status = SweepStatus.FAILED, detail = str(R.string.health_no_answer))
                    continue
                }
                val pw = savedPassword(c)
                if (pw.isNullOrEmpty()) {
                    fleetState.sweepEntries[idx] = existing.copy(status = SweepStatus.FAILED, detail = str(R.string.q_login_once))
                    continue
                }
                fleetState.sweepEntries[idx] = existing.copy(status = SweepStatus.RUNNING, detail = str(R.string.working_login))
                working = "${c.name} (${stepNum + 1}/${indices.size})"
                val entry = try {
                    val learned = signIn(c, pw, interactive = false) ?: c
                    var syncedClock = false
                    val line = try {
                        if (fleetState.sweepSyncClock) {
                            val epoch = System.currentTimeMillis() / 1000L
                            val clkReply = RepeaterBackup.ask(companion, learned, "time $epoch")?.trim()
                            syncedClock = clkReply != null && (clkReply.startsWith("OK", ignoreCase = true) ||
                                clkReply.contains("cannot go backwards", ignoreCase = true))
                        }
                        RepeaterBackup.ask(companion, learned, SelfTest.COMMAND)?.removePrefix("> ")?.trim()
                    } finally {
                        withContext(NonCancellable) { runCatching { companion.captureCli(0) } }
                    }
                    if (line == null) {
                        SweepEntry(existing.key, c.name, SweepStatus.FAILED, str(R.string.health_no_answer))
                    } else {
                        val parsed = SelfTest.parse(line)
                        if (parsed == null) {
                            SweepEntry(existing.key, c.name, SweepStatus.WARN, str(R.string.health_no_selftest))
                        } else {
                            val before = withContext(Dispatchers.IO) { healthStore.records(existing.key) }.lastOrNull()?.let { SelfTest.parse(it.line) }
                            val updated = withContext(Dispatchers.IO) {
                                healthStore.add(existing.key, line)
                                healthStore.records(existing.key)
                            }
                            updated.lastOrNull()?.let { fleetState.fleetHealth[existing.key] = it }
                            val warns = HealthCheck.warnings(parsed, before)
                            val probs = HealthCheck.problems(warns)
                            val st = when {
                                probs.any { it.severity == io.github.n3tk0.loraota.ota.HealthSeverity.DANGER } -> SweepStatus.DANGER
                                probs.any { it.severity == io.github.n3tk0.loraota.ota.HealthSeverity.WARN } || !parsed.ok -> SweepStatus.WARN
                                else -> SweepStatus.OK
                            }
                            val batt = buildList {
                                parsed.batteryMv?.let { add(String.format(java.util.Locale.ROOT, "%.2f V", it / 1000.0)) }
                                parsed.batteryPercent?.let { add("$it%") }
                            }.joinToString(" · ")
                            val baseDetail = if (st == SweepStatus.OK) str(R.string.health_ok)
                            else parsed.problems.joinToString(", ").ifEmpty { str(R.string.sweep_check_warnings) }
                            val detail = if (syncedClock) "$baseDetail · ${str(R.string.sweep_clock_synced)}" else baseDetail
                            // the repeater's own percent, else from its volts by ITS chemistry (not the logged-in repeater's)
                            val chem = BatteryChem.byName(chemPrefs.getString(existing.key, null))
                            val pct = parsed.batteryPercent
                                ?: parsed.batteryMv?.let { StatusFormat.percent(it / 1000.0, chem) }
                            SweepEntry(existing.key, c.name, st, detail, batt, warns, pct)
                        }
                    }
                } catch (e: CancellationException) {
                    throw e
                } catch (e: io.github.n3tk0.loraota.ble.CompanionError) {
                    throw e
                } catch (e: Exception) {
                    SweepEntry(existing.key, c.name, SweepStatus.FAILED, e.message ?: e.toString())
                } finally {
                    withContext(NonCancellable) { runCatching { restoreRoute(c) } }
                }
                fleetState.sweepEntries[idx] = entry
            }
            fleetState.sweepFinished = true
        } finally {
            for (i in fleetState.sweepEntries.indices) {
                if (fleetState.sweepEntries[i].status == SweepStatus.RUNNING) {
                    fleetState.sweepEntries[i] = fleetState.sweepEntries[i].copy(status = SweepStatus.FAILED, detail = str(R.string.msg_stopped))
                }
            }
            fleetState.sweepRunning = false
        }
    }

    // ---- start screen: "My repeaters" from what is kept on the phone ----

    var knownRepeaters by mutableStateOf<List<io.github.n3tk0.loraota.tools.KnownRepeaterRow>>(emptyList())
        private set
    /** The repeater to open once the companion is connected and its contacts are loaded. */
    var pendingOpenKey by mutableStateOf<String?>(null)
        private set
    var pendingOpenName by mutableStateOf("")
        private set
    /** Offline hub opened for one repeater: the tab (0 health, 1 backups) and the search it starts with. */
    var offlineFocusTab by mutableStateOf(0)
        private set
    var offlineFocusQuery by mutableStateOf("")
        private set
    private var knownJob: Job? = null

    fun loadKnownRepeaters() {
        knownJob?.cancel()
        knownJob = viewModelScope.launch {
            val (health, backups) = withContext(Dispatchers.IO) { healthStore.allRecords() to backupStore.all() }
            fleetState.offlineHealth.clear()
            fleetState.offlineHealth.putAll(health)
            fleetState.offlineBackups.clear()
            fleetState.offlineBackups.addAll(backups)
            val names = HashMap(fleetState.knownDeviceNames.toMap())
            for (b in backups) if (b.deviceKey.isNotEmpty() && b.deviceName.isNotBlank() && b.deviceKey !in names) names[b.deviceKey] = b.deviceName
            val chems = chemPrefs.all.mapNotNull { (k, v) ->
                (v as? String)?.let { n -> BatteryChem.entries.firstOrNull { it.name == n } }?.let { k to it }
            }.toMap()
            val mail = withContext(Dispatchers.IO) { mailboxCache.all() }
            mailboxSummaries = mail
            knownRepeaters = io.github.n3tk0.loraota.tools.KnownRepeaters.build(
                health, backups, fleetState.pinnedKeys.toList(), names, chems, savedKeys.toList(),
                statusAll(), runningAll(), removedAll(),
            )
            recomputeUpdates()
        }
    }

    // ---- newer firmware for the repeaters the phone knows (the amber card on the start screens) ----

    private val updatePrefs get() = ctx.getSharedPreferences("repeater_updates", Context.MODE_PRIVATE)
    private val runningPrefs get() = ctx.getSharedPreferences("repeater_running", Context.MODE_PRIVATE)

    /** Known repeaters that have a newer full release for their board (see [RepeaterUpdates.find]). */
    var repeaterUpdates by mutableStateOf<List<io.github.n3tk0.loraota.tools.RepeaterUpdate>>(emptyList())
        private set

    /** When "Hide for 7 days" was pressed (0: never); the row chips stay either way. */
    var updatesSnoozedAt by mutableStateOf(0L)
        private set

    /** The list of several repeaters to update (a bottom sheet). */
    var updatesSheetOpen by mutableStateOf(false)

    /**
     * The card's update, asked for until its repeater's Firmware tab has the release picked. It is dropped when
     * that way ends any other way (the login sheet closed, a failed connect or OTA check, Back, a disconnect),
     * and it holds 3 minutes at most, so a later plain login is never sent to the Firmware tab by it.
     */
    private var pendingUpdateValue: io.github.n3tk0.loraota.tools.RepeaterUpdate? = null
    private var pendingUpdateAt = 0L
    private var pendingUpdate: io.github.n3tk0.loraota.tools.RepeaterUpdate?
        get() = pendingUpdateValue?.takeIf { System.currentTimeMillis() - pendingUpdateAt in 0..PENDING_UPDATE_MS }
        set(v) { pendingUpdateValue = v; pendingUpdateAt = System.currentTimeMillis() }

    fun dropPendingUpdate() { pendingUpdate = null }

    val updatesCardVisible: Boolean
        get() = io.github.n3tk0.loraota.tools.RepeaterUpdates.cardVisible(repeaterUpdates, updatesSnoozedAt, System.currentTimeMillis())

    fun updateFor(key: String) = repeaterUpdates.firstOrNull { it.key == key }

    /** What the repeater runs, kept per repeater from its LoRa OTA answer (a backup is not needed for the card). */
    private fun rememberRunning(r: Contact?, i: OtaProtocol.Info) {
        val key = r?.let { hex(it.publicKey) } ?: return
        val run = io.github.n3tk0.loraota.tools.RepeaterUpdates.fromIdent(i.ident, hex(i.imageSha), System.currentTimeMillis()) ?: return
        runCatching { runningPrefs.edit().putString(key, run.toJson().toString()).apply() }
        loadKnownRepeaters()   // the card in the list shows what it runs now (also recomputes the updates)
    }

    private val statusPrefs get() = ctx.getSharedPreferences("repeater_last_status", Context.MODE_PRIVATE)

    /** What a login (or the Overview's refresh) read: the card in the list shows this battery and time, not only Health's. */
    private fun rememberStatus(r: Contact, s: RepeaterStatus, sb: io.github.n3tk0.loraota.ota.RepeaterTelemetry.Battery?) {
        val volts = sb?.volts ?: s.battMv.takeIf { it > 0 }?.let { it / 1000.0 }
        val st = io.github.n3tk0.loraota.tools.LastStatus(System.currentTimeMillis(), volts)
        runCatching { statusPrefs.edit().putString(hex(r.publicKey), st.toJson().toString()).apply() }
        loadKnownRepeaters()
    }

    // ---- removing a repeater from the lists ----

    /** Asked before a repeater is removed (the dialog): its key, its name, and the contact when the companion is on. */
    class RemoveAsk(val key: String, val name: String, val contact: Contact?)

    var removeAsk by mutableStateOf<RemoveAsk?>(null)

    /** When each repeater was removed: the start screen's list leaves it out until something newer is learned. */
    private val removedPrefs get() = ctx.getSharedPreferences("repeater_removed", Context.MODE_PRIVATE)
    /** Removed while no companion was connected: taken off the companion at its next contacts load. */
    private val removePendingPrefs get() = ctx.getSharedPreferences("repeater_remove_pending", Context.MODE_PRIVATE)

    fun askRemove(c: Contact) { removeAsk = RemoveAsk(hex(c.publicKey), c.name.ifBlank { hex(c.publicKey).take(8) }, c) }

    fun askRemove(row: io.github.n3tk0.loraota.tools.KnownRepeaterRow) {
        removeAsk = RemoveAsk(row.key, row.name, repeaters.firstOrNull { hex(it.publicKey) == row.key })
    }

    fun confirmRemove() {
        val ask = removeAsk ?: return
        removeAsk = null
        // the open repeater is the one: back to the list first (its BLE, follow and patch work stop)
        val leaving = step == Step.UPDATE && repeater?.let { hex(it.publicKey) } == ask.key
        if (leaving) backToRepeaters()
        // always: a Back just before leaves a path restore running that would re-add the contact
        val left = leaveJob
        viewModelScope.launch {
            left?.join()
            var waited = 0
            while ((busy || reconnecting || diagIo) && waited++ < 100) delay(50)
            if (busy || reconnecting || diagIo) {
                message = str(R.string.busy_try_again)
                messageIsError = false
                return@launch
            }
            removeNow(ask)
        }
    }

    private fun removeNow(ask: RemoveAsk) {
        work {
            working = str(R.string.remove_working)
            // a contact is in the list only while its companion is connected (the list is cleared without it)
            val onCompanion = ask.contact != null
            if (ask.contact != null) {
                companion.removeContact(ask.contact.publicKey)
            } else {
                removePendingPrefs.edit().putBoolean(ask.key, true).apply()
            }
            forgetRepeater(ask.key)
            repeaters.removeAll { hex(it.publicKey) == ask.key }
            nearbyAdded.remove(ask.key)
            allContactsByKey.remove(ask.key)
            repeaterContactsByKey.remove(ask.key)
            nonChatContactsByKey.remove(ask.key)
            message = str(if (onCompanion) R.string.remove_done else R.string.remove_done_later, ask.name)
        }
    }

    /** What the app keeps of it that is not history: password, pin, route, battery type, last status, running fw. */
    private fun forgetRepeater(key: String) {
        passwordStore.remove(key)
        savedKeys.remove(key)
        if (key in fleetState.pinnedKeys) fleetState.togglePin(key)
        routeStore.remove(key)
        savedRoutes = savedRoutes - key
        chemPrefs.edit().remove(key).apply()
        runningPrefs.edit().remove(key).apply()
        statusPrefs.edit().remove(key).apply()
        pausedUpdates.clear(key)
        pausedKeys = pausedKeys - key
        removedPrefs.edit().putLong(key, System.currentTimeMillis()).apply()
        loadKnownRepeaters()
    }

    /** Removals made with no companion connected: done now that its contacts are read (one try each). */
    private suspend fun removePendingFromCompanion(all: List<Contact>): Boolean {
        val pending = removePendingPrefs.all.keys
        if (pending.isEmpty()) return false
        var removed = false
        val ed = removePendingPrefs.edit()
        for (key in pending) {
            val c = all.firstOrNull { hex(it.publicKey) == key }
            if (c != null) {
                try { removed = companion.removeContact(c.publicKey) || removed } catch (e: CancellationException) { throw e } catch (_: Exception) { continue }
            }
            ed.remove(key)
        }
        ed.apply()
        return removed
    }

    private fun removedAll(): Map<String, Long> = runCatching {
        removedPrefs.all.mapNotNull { (k, v) -> (v as? Long)?.let { k to it } }.toMap()
    }.getOrDefault(emptyMap())

    private fun statusAll(): Map<String, io.github.n3tk0.loraota.tools.LastStatus> = runCatching {
        statusPrefs.all.mapNotNull { (k, v) ->
            (v as? String)?.let { runCatching { io.github.n3tk0.loraota.tools.LastStatus.fromJson(org.json.JSONObject(it)) }.getOrNull() }
                ?.let { k to it }
        }.toMap()
    }.getOrDefault(emptyMap())

    private fun runningAll(): Map<String, io.github.n3tk0.loraota.tools.RunningFirmware> = runCatching {
        runningPrefs.all.mapNotNull { (k, v) ->
            (v as? String)?.let { runCatching { io.github.n3tk0.loraota.tools.RunningFirmware.fromJson(org.json.JSONObject(it)) }.getOrNull() }
                ?.let { k to it }
        }.toMap()
    }.getOrDefault(emptyMap())

    private fun recomputeUpdates() {
        repeaterUpdates = io.github.n3tk0.loraota.tools.RepeaterUpdates.find(
            knownRepeaters, runningAll(), fleetState.offlineBackups.toList(), releases,
        )
        if (repeaterUpdates.isEmpty()) updatesSheetOpen = false
        val addr = companionDevice?.address ?: lastCompanionAddress
        companionUpdate = addr?.let { a ->
            io.github.n3tk0.loraota.tools.RepeaterUpdates.companionUpdate(companionRunning(a), releases)
        }
    }

    // ---- the same for the companion (its card on the list, the last companion's card on the start screen) ----

    private val companionRunningPrefs get() = ctx.getSharedPreferences("companion_running", Context.MODE_PRIVATE)

    /** The newer release for the connected (else the last) companion; null when it runs the newest or we cannot tell. */
    var companionUpdate by mutableStateOf<io.github.n3tk0.loraota.tools.CompanionUpdate?>(null)
        private set

    var companionSnoozedAt by mutableStateOf(0L)
        private set

    val companionUpdateVisible: Boolean
        get() = io.github.n3tk0.loraota.tools.RepeaterUpdates.cardVisible(companionUpdate != null, companionSnoozedAt, System.currentTimeMillis())

    /**
     * The start screen's "Update": connect first, then the flash screen. Only for that companion's address and
     * for 2 minutes; a failed connect drops it ([cancelPendingOpen]).
     */
    private var pendingCompanionAddr: String? = null
    private var pendingCompanionAt = 0L
    private var pendingCompanionUpdate: Boolean
        get() = pendingCompanionAddr != null && System.currentTimeMillis() - pendingCompanionAt in 0..PENDING_COMPANION_MS
        set(v) { if (!v) pendingCompanionAddr = null }

    private fun companionRunning(address: String): io.github.n3tk0.loraota.tools.CompanionRunning? = runCatching {
        companionRunningPrefs.getString(address.uppercase(), null)
            ?.let { io.github.n3tk0.loraota.tools.CompanionRunning.fromJson(org.json.JSONObject(it)) }
    }.getOrNull()

    /** What the companion just said it runs (model, version, build date; stock = no `tempradio`), kept per address. */
    private fun rememberCompanion(address: String) {
        if (companionModel.isEmpty() && companionVersion.isEmpty()) return
        val raw = companion.deviceInfoRaw
        val date = if (raw.size >= 20) String(raw, 8, 12, Charsets.UTF_8).substringBefore('\u0000') else ""
        val u = io.github.n3tk0.loraota.tools.RepeaterUpdates
        val c = io.github.n3tk0.loraota.tools.CompanionRunning(
            address.uppercase(), companionName, flashedEnv(address).orEmpty(), companionModel,
            u.versionCommit(companionVersion), u.buildDateMs(date), companionVersion.trim(), !companionOta,
            System.currentTimeMillis(),
        )
        runCatching { companionRunningPrefs.edit().putString(c.address, c.toJson().toString()).apply() }
        recomputeUpdates()
    }

    fun snoozeCompanionUpdate() {
        val now = System.currentTimeMillis()
        companionSnoozedAt = now
        runCatching { updatePrefs.edit().putLong(KEY_COMPANION_SNOOZED, now).apply() }
    }

    /** "Update" on the companion's card: the flash screen of the companion with the release picked (it writes only on its button). */
    fun startCompanionUpdate() {
        val u = companionUpdate ?: return
        if (busy || reconnecting) return
        if (step == Step.COMPANION) {
            val addr = lastCompanionAddress ?: return
            pendingCompanionAddr = addr.uppercase()
            pendingCompanionAt = System.currentTimeMillis()
            connectByAddress(addr)
            return
        }
        // our releases before the screen opens: no needless fetch of the upstream list
        flashUpstream = false
        flashSource = Source.RELEASES
        openFlash(FlashTarget.COMPANION)
        viewModelScope.launch {
            loadReleases().join()
            var waited = 0
            while (busy && waited++ < 200) delay(50)
            if (step != Step.FLASH || flashTarget != FlashTarget.COMPANION || busy) return@launch
            val f = allFirmware.firstOrNull { it.env == u.target.env && it.release == u.target.release } ?: u.target
            pickFlashRelease(f)
        }
    }

    private fun schedulePendingCompanionUpdate() {
        if (!pendingCompanionUpdate) return
        viewModelScope.launch {
            var waited = 0
            while (busy && waited++ < 100) delay(50)
            // the companion the card asked for, not another one picked from the list after a failed try
            val go = pendingCompanionUpdate && companionDevice?.address?.uppercase() == pendingCompanionAddr
            pendingCompanionUpdate = false
            if (go && step == Step.REPEATER && !busy) startCompanionUpdate()
        }
    }

    /**
     * The start screens: the release list kept on the phone at once, a fresh one from GitHub when the last is
     * older than 6 hours (no repeater, no companion needed).
     */
    fun checkRepeaterUpdatesIfDue() {
        viewModelScope.launch {
            val (snoozed, compSnoozed) = withContext(Dispatchers.IO) {
                runCatching { updatePrefs.getLong(KEY_SNOOZED, 0L) to updatePrefs.getLong(KEY_COMPANION_SNOOZED, 0L) }
                    .getOrDefault(0L to 0L)
            }
            updatesSnoozedAt = snoozed
            companionSnoozedAt = compSnoozed
            if (releases.isEmpty()) {
                val kept = withContext(Dispatchers.IO) { Releases.cached(repo, ctx.filesDir) }
                if (releases.isEmpty()) releases = kept
                recomputeUpdates()
            }
            val last = runCatching { updatePrefs.getLong(KEY_RELEASES_CHECKED, 0L) }.getOrDefault(0L)
            val now = System.currentTimeMillis()
            if (last == 0L || now - last > io.github.n3tk0.loraota.tools.RepeaterUpdates.CHECK_EVERY_MS || now < last) loadReleases()
        }
    }

    fun snoozeUpdates() {
        val now = System.currentTimeMillis()
        updatesSnoozedAt = now
        updatesSheetOpen = false
        runCatching { updatePrefs.edit().putLong(KEY_SNOOZED, now).apply() }
    }

    /** The card's "Update" (or the sheet's row): log in to that repeater, its Firmware tab with the release picked. */
    fun startRepeaterUpdate(u: io.github.n3tk0.loraota.tools.RepeaterUpdate) {
        if (busy || reconnecting) return
        updatesSheetOpen = false
        message = ""
        pendingUpdate = u
        when (step) {
            Step.REPEATER -> {
                val c = repeaters.firstOrNull { hex(it.publicKey) == u.key }
                if (c == null) {
                    pendingUpdate = null
                    message = str(R.string.known_not_in_contacts, u.name)
                    messageIsError = true
                    return
                }
                val pw = savedPassword(c)
                if (!pw.isNullOrEmpty()) login(c, pw, RepeaterTab.FIRMWARE) else loginSheet = c
            }
            else -> {
                val row = knownRepeaters.firstOrNull { it.key == u.key }
                if (row == null) { pendingUpdate = null; return }
                connectAndOpen(row)
            }
        }
    }

    /** After the Firmware tab's release list: the card's release is picked for its repeater (the update still waits for the button). */
    private fun pickPendingUpdate() {
        val u = pendingUpdate ?: return
        val r = repeater
        if (r == null || hex(r.publicKey) != u.key) { if (r != null) pendingUpdate = null; return }
        pendingUpdate = null
        // what it runs now (the OTA answer of this login), not what the card was built from: another phone may
        // have updated it, so only a release still newer than that is picked (never the same one, or a downgrade)
        val i = info ?: return
        val live = io.github.n3tk0.loraota.tools.RepeaterUpdates.fromIdent(i.ident, hex(i.imageSha), System.currentTimeMillis()) ?: return
        val newer = io.github.n3tk0.loraota.tools.RepeaterUpdates.newerFor(live, releases) ?: return
        val f = allFirmware.firstOrNull { it.sha256 == newer.sha256 && it.env == newer.env } ?: newer
        if (f.sha256 == hex(i.imageSha) || f.sha256 == oldImage?.sha) return
        viewModelScope.launch {
            var waited = 0
            while (busy && waited++ < 200) delay(50)
            if (busy || repeater?.let { hex(it.publicKey) } != u.key) return@launch
            loraSource = Source.RELEASES
            pickRelease(f)
        }
    }

    /** A row's details: the Offline hub, on its health (or else its backups), searching for that repeater. */
    fun openKnownOffline(row: io.github.n3tk0.loraota.tools.KnownRepeaterRow) {
        offlineFocusTab = if (fleetState.offlineHealth.containsKey(row.key)) 0 else 1
        offlineFocusQuery = if (fleetState.knownDeviceNames[row.key] == row.name) row.name else row.key
        openOffline()
    }

    /** Connects the way the start screen does (the last companion) and opens this repeater's login after. */
    fun connectAndOpen(row: io.github.n3tk0.loraota.tools.KnownRepeaterRow) {
        if (busy || reconnecting) return
        pendingOpenKey = row.key
        pendingOpenName = row.name
        val addr = lastCompanionAddress
        if (addr != null) connectByAddress(addr)
        else {
            message = str(R.string.known_pick_companion)
            messageIsError = false
        }
    }

    fun cancelPendingOpen() {
        pendingOpenKey = null
        pendingOpenName = ""
        pendingUpdate = null
        pendingCompanionUpdate = false
    }

    /** After a connect: when the work that did it has ended (a login cannot start inside it), the repeater's login. */
    private fun schedulePendingOpen() {
        if (pendingOpenKey == null) return
        viewModelScope.launch {
            var waited = 0
            while (busy && waited++ < 100) delay(50)
            val key = pendingOpenKey ?: return@launch
            val name = pendingOpenName
            pendingOpenKey = null
            pendingOpenName = ""
            if (step != Step.REPEATER || busy) { pendingUpdate = null; return@launch }
            val c = repeaters.firstOrNull { hex(it.publicKey) == key }
            if (c == null) {
                pendingUpdate = null
                message = str(R.string.known_not_in_contacts, name)
                messageIsError = true
                return@launch
            }
            val pw = savedPassword(c)
            if (!pw.isNullOrEmpty()) login(c, pw) else loginSheet = c
        }
    }

    // ---- one settings profile applied to several repeaters, one after another ----

    var profileBatchOpen by mutableStateOf(false)
    var profileBatchProfile by mutableStateOf<io.github.n3tk0.loraota.tools.ConfigProfile?>(null)
    val profileBatchPicked = mutableStateMapOf<String, Boolean>()
    var profileBatchAsk by mutableStateOf(false)
    var profileBatch by mutableStateOf<io.github.n3tk0.loraota.tools.ProfileBatchState?>(null)
        private set
    var profileBatchCurrent by mutableStateOf<io.github.n3tk0.loraota.tools.BatchEntry?>(null)
        private set

    /** Repeaters it can take: those with a kept password, nearest first. */
    fun profileBatchCandidates(): List<Contact> =
        OtaQueueState.order(repeaters.filter { hasSavedPassword(it) }, { it.hops }, { it.name })

    fun openProfileBatch(profile: io.github.n3tk0.loraota.tools.ConfigProfile?) {
        if (profileBatch?.finished != false) profileBatch = null
        profileBatchProfile = profile ?: configProfiles.firstOrNull()
        profileBatchAsk = false
        // the way of the sweep: only the ones next to us ticked at first
        profileBatchPicked.clear()
        for (c in repeaters) if (hasSavedPassword(c)) profileBatchPicked[hex(c.publicKey)] = c.hops == 0
        profileBatchOpen = true
    }

    fun closeProfileBatch() {
        if (busy && profileBatchCurrent != null) return   // Stop first
        profileBatchOpen = false
        profileBatchAsk = false
    }

    fun newProfileBatch() {
        if (busy) return
        profileBatch = null
        openProfileBatch(profileBatchProfile)
    }

    fun startProfileBatch() {
        profileBatchAsk = false
        if (busy || reconnecting || !hasCompanionConnection) return
        val p = profileBatchProfile ?: return
        val picked = profileBatchCandidates().filter { profileBatchPicked[hex(it.publicKey)] == true }
        if (picked.isEmpty()) return
        profileBatch = io.github.n3tk0.loraota.tools.ProfileBatchState(
            p.name, picked.map { io.github.n3tk0.loraota.tools.BatchEntry(hex(it.publicKey), it.name) },
        )
        runProfileBatch()
    }

    /** The ones that failed or were left (stopped) go once more. */
    fun retryProfileBatch() {
        if (busy || reconnecting || !hasCompanionConnection) return
        val b = profileBatch ?: return
        b.retryFailed()
        profileBatch = b.refreshed()
        runProfileBatch()
    }

    fun runProfileBatch() = work {
        val b0 = profileBatch ?: return@work
        val profile = configProfiles.firstOrNull { it.name == b0.profileName }
            ?: throw Exception(str(R.string.pbatch_profile_gone, b0.profileName))
        if (canReadRepeater == null) {
            canReadRepeater = probeCanReadRepeater()
        }
        if (canReadRepeater != true) throw Exception(str(R.string.health_no_capture))
        // the repeater the app is logged in to (if any) is the user's: it is put back after the batch
        val prevRepeater = repeater
        val prevInfo = info
        val prevHops = routeHops
        val prevOtaChecked = otaChecked
        OtaService.start(ctx, str(R.string.pbatch_notif, b0.profileName), str(R.string.phase_start))
        try {
            while (true) {
                val e = b0.next ?: break
                profileBatchCurrent = e
                working = e.name
                try {
                    profileApplyOne(profile, e)   // a Stop leaves e pending: nothing half-done is recorded
                } finally {
                    profileBatch = b0.refreshed()
                }
            }
        } finally {
            profileBatchCurrent = null
            repeater = prevRepeater
            info = prevInfo
            otaChecked = prevOtaChecked
            routeHops = prevHops
            endService()
            if (prevRepeater != null && b0.entries.any { it.key == hex(prevRepeater.publicKey) && it.result == io.github.n3tk0.loraota.tools.BatchResult.APPLIED }) {
                toolsState.settingsLoaded = false   // what the editor shows is no longer what the repeater has
                settingsCachedMin = null
            }
        }
        message = str(R.string.pbatch_report, b0.count(io.github.n3tk0.loraota.tools.BatchResult.APPLIED),
            b0.count(io.github.n3tk0.loraota.tools.BatchResult.UNCHANGED),
            b0.count(io.github.n3tk0.loraota.tools.BatchResult.SKIPPED), b0.count(io.github.n3tk0.loraota.tools.BatchResult.FAILED))
        messageIsError = b0.count(io.github.n3tk0.loraota.tools.BatchResult.FAILED) > 0
    }

    /**
     * One repeater: log in, back up (the automatic one), read what it has now, write only what the profile
     * changes. Cancellation is rethrown and records nothing; the writes already made are the same ones a
     * retry would make (it reads again and diffs again).
     */
    private suspend fun profileApplyOne(profile: io.github.n3tk0.loraota.tools.ConfigProfile, e: io.github.n3tk0.loraota.tools.BatchEntry) {
        fun finish(r: io.github.n3tk0.loraota.tools.BatchResult, note: String, keys: Int = 0) {
            e.result = r
            e.note = note
            e.keys = keys
        }
        val c = repeaters.firstOrNull { hex(it.publicKey) == e.key } ?: return finish(io.github.n3tk0.loraota.tools.BatchResult.SKIPPED, str(R.string.q_not_found))
        val pw = savedPassword(c) ?: return finish(io.github.n3tk0.loraota.tools.BatchResult.SKIPPED, str(R.string.q_no_password))
        repeater = c
        info = null
        otaChecked = true   // the batch does not ask for LoRa OTA: its backup then asks no `ota status` either
        val learned = try {
            signIn(c, pw, interactive = false)
        } catch (x: CancellationException) {
            throw x
        } catch (x: io.github.n3tk0.loraota.ble.CompanionError) {
            throw x
        } catch (x: Exception) {
            return finish(io.github.n3tk0.loraota.tools.BatchResult.FAILED, x.message ?: x.toString())
        }
        val r = learned ?: c
        repeater = r
        try {
            // the automatic backup first (the same one before an update); it is also what the repeater has now
            val backup = try {
                makeBackup(DeviceKind.REPEATER, true)
            } catch (x: CancellationException) {
                throw x
            } catch (x: io.github.n3tk0.loraota.ble.CompanionError) {
                throw x
            } catch (x: Exception) {
                return finish(io.github.n3tk0.loraota.tools.BatchResult.FAILED, str(R.string.warn_no_backup, x.message ?: ""))
            }
            val current = backup.items.filter { it.group == GROUP_SETTING && it.id != RepeaterBackup.PASSWORD }
                .associate { it.id to it.value }
            val plan = io.github.n3tk0.loraota.tools.ProfilePlanner.plan(profile.settings, current)
            val skippedNote = buildList {
                if (plan.invalid.isNotEmpty()) add(str(R.string.pbatch_invalid, plan.invalid.joinToString(", ") { it.first }))
                if (plan.unsupported.isNotEmpty()) add(str(R.string.pbatch_unsupported, plan.unsupported.size))
            }.joinToString(" · ")
            if (plan.changes.isEmpty()) {
                return if (plan.invalid.isNotEmpty()) finish(io.github.n3tk0.loraota.tools.BatchResult.FAILED, skippedNote)
                else finish(io.github.n3tk0.loraota.tools.BatchResult.UNCHANGED, skippedNote)
            }
            val items = plan.changes.map { (k, v) -> BackupItem(GROUP_SETTING, k, k, v) }
            val res = applyToRepeater(r, items) { i, n -> working = "${e.name}: ${str(R.string.working_save_settings)} ($i/$n)" }
            if (res.failed.isNotEmpty()) {
                val first = res.failed.first()
                finish(io.github.n3tk0.loraota.tools.BatchResult.FAILED,
                    str(R.string.rset_partial, res.done, res.failed.size, "${first.first.id}: ${first.second.ifEmpty { str(R.string.health_no_answer) }}"),
                    res.done)
            } else {
                val note = listOfNotNull(
                    str(R.string.pbatch_applied_keys, res.done, plan.changes.keys.joinToString(", ")),
                    if (io.github.n3tk0.loraota.tools.ProfilePlanner.needsRestart(plan)) str(R.string.pbatch_restart) else null,
                    skippedNote.ifEmpty { null },
                ).joinToString(" · ")
                finish(io.github.n3tk0.loraota.tools.BatchResult.APPLIED, note, res.done)
            }
        } catch (x: CancellationException) {
            throw x
        } catch (x: io.github.n3tk0.loraota.ble.CompanionError) {
            throw x
        } catch (x: Exception) {
            finish(io.github.n3tk0.loraota.tools.BatchResult.FAILED, x.message ?: x.toString())
        } finally {
            withContext(NonCancellable) { runCatching { restoreRoute(r) } }
        }
    }

    // ---- offline viewer (saved backups, past health checks & offline firmware hub without companion) ----

    private var offlineLoadJob: Job? = null

    /** The Offline hub took its starting tab and search: later openings (menu, back from Settings) start clean. */
    fun consumeOfflineFocus() {
        offlineFocusTab = 0
        offlineFocusQuery = ""
    }

    fun openOffline() {
        if (step != Step.OFFLINE) offlineReturn = step
        message = ""
        step = Step.OFFLINE
        loadOfflineData()
    }

    fun closeOffline() {
        fleetState.showFieldPrepDialog = false
        offlineFocusTab = 0
        offlineFocusQuery = ""
        step = offlineReturn
        if (step == Step.COMPANION) loadKnownRepeaters()
    }

    fun loadOfflineData() {
        offlineLoadJob?.cancel()
        fleetState.offlineLoading = true
        offlineLoadJob = viewModelScope.launch {
            try {
                val (healthMap, allBackups, cachedFw) = withContext(Dispatchers.IO) {
                    val h = healthStore.allRecords()
                    val b = backupStore.all()
                    val fw = Releases.cachedFirmwares(repo, ctx.filesDir).map { f ->
                        CachedFirmwareItem(
                            firmware = f,
                            hasCachedOta = Releases.isFileCached(f, ctx.filesDir),
                            hasCachedDfu = Releases.isDfuCached(f, ctx.filesDir),
                            otaIsEsp32 = Releases.cachedOtaIsEsp32(f, ctx.filesDir),
                        )
                    }
                    Triple(h, b, fw)
                }
                fleetState.offlineHealth.clear()
                fleetState.offlineHealth.putAll(healthMap)
                fleetState.offlineBackups.clear()
                fleetState.offlineBackups.addAll(allBackups)
                fleetState.offlineFirmwares.clear()
                fleetState.offlineFirmwares.addAll(cachedFw)
                for (b in allBackups) {
                    if (b.deviceKey.isNotEmpty() && b.deviceName.isNotBlank() && b.deviceKey !in fleetState.knownDeviceNames) {
                        fleetState.knownDeviceNames[b.deviceKey] = b.deviceName
                    }
                }
                refreshCacheStats()
            } finally {
                if (offlineLoadJob === coroutineContext[Job]) fleetState.offlineLoading = false
            }
        }
    }

    fun deleteOfflineBackup(b: Backup) {
        offlineLoadJob?.cancel()
        viewModelScope.launch {
            withContext(Dispatchers.IO) { backupStore.delete(b) }
            fleetState.offlineBackups.remove(b)
            loadOfflineData()
        }
    }

    /** Imports an external `.json` backup file directly into `Offline -> Backups` without needing a connected device. */
    fun importOfflineBackup(uri: Uri) = work {
        val text = withContext(Dispatchers.IO) {
            ctx.contentResolver.openInputStream(uri)?.use { String(it.readBytes(), Charsets.UTF_8) }
        } ?: throw Exception(str(R.string.err_backup_file))
        if (runCatching { PasswordBox.needsPassword(text) }.getOrElse { throw Exception(str(R.string.err_backup_file)) }) {
            importText = text
            importPassword = ""
            return@work
        }
        finishOfflineBackupImport(text, "")
    }

    fun importOfflineBackupWithPassword() = work {
        val text = importText ?: return@work
        finishOfflineBackupImport(text, importPassword)
    }

    private suspend fun finishOfflineBackupImport(text: String, password: String) {
        val b = try {
            withContext(Dispatchers.Default) { PasswordBox.import(text, password) }
        } catch (_: io.github.n3tk0.loraota.backup.WrongPassword) {
            throw Exception(str(R.string.err_backup_password))
        } catch (_: Exception) {
            importText = null
            throw Exception(str(R.string.err_backup_file))
        }
        importText = null
        importPassword = ""
        withContext(Dispatchers.IO) { backupStore.save(b) }
        if (b.deviceKey.isNotEmpty() && b.deviceName.isNotBlank()) {
            if (b.kind == DeviceKind.REPEATER) fleetState.rememberRepeaterName(b.deviceKey, b.deviceName)
            else fleetState.rememberDeviceName(b.deviceKey, b.deviceName)
        }
        loadOfflineData()
        message = str(R.string.msg_import_done, b.deviceName)
    }

    /** Exports the entire user workspace (backups, health, encrypted passwords, pins, snippets, profiles, neighbors) to [uri]. */
    fun exportWorkspaceArchive(uri: Uri, password: String) = work {
        val json = withContext(Dispatchers.IO) {
            val allBackups = backupStore.all()
            val allHealth = healthStore.allRecords()
            val pwMap = LinkedHashMap<String, String>()
            for (k in passwordStore.keys()) {
                passwordStore.get(k)?.let { pwMap[k] = it }
            }
            val data = io.github.n3tk0.loraota.tools.WorkspaceData(
                backups = allBackups,
                healthRecords = allHealth,
                passwords = pwMap,
                pinnedKeys = fleetState.pinnedKeys.toList(),
                cliSnippets = toolsState.customCliSnippets.toList(),
                profiles = toolsState.configProfiles.toList(),
                deviceNames = fleetState.knownDeviceNames.toMap(),
                observedNeighbors = fleetState.observedNeighbors.toMap(),
            )
            io.github.n3tk0.loraota.tools.WorkspaceBundle.export(data, password)
        }
        withContext(Dispatchers.IO) {
            ctx.contentResolver.openOutputStream(uri, "wt")?.use { it.write(json.toByteArray(Charsets.UTF_8)) }
                ?: throw Exception(str(R.string.offline_fw_export_failed))
        }
        message = str(R.string.workspace_exported)
    }

    /** Reads a workspace archive file; prompts for password if encrypted, or restores immediately if unencrypted. */
    fun importWorkspaceArchive(uri: Uri) = work {
        val text = withContext(Dispatchers.IO) {
            ctx.contentResolver.openInputStream(uri)?.use { String(it.readBytes(), Charsets.UTF_8) }
        } ?: throw Exception(str(R.string.err_backup_file))
        val encrypted = runCatching { io.github.n3tk0.loraota.tools.WorkspaceBundle.needsPassword(text) }
            .getOrElse { throw Exception(str(R.string.err_backup_file)) }
        if (encrypted) {
            fleetState.pendingWorkspaceImportJson = text
            fleetState.workspaceArchivePassword = ""
            return@work
        }
        finishWorkspaceImport(text, "")
    }

    fun confirmEncryptedWorkspaceImport() = work {
        val text = fleetState.pendingWorkspaceImportJson ?: return@work
        finishWorkspaceImport(text, fleetState.workspaceArchivePassword)
    }

    private suspend fun finishWorkspaceImport(text: String, password: String) {
        val data = try {
            withContext(Dispatchers.Default) { io.github.n3tk0.loraota.tools.WorkspaceBundle.import(text, password) }
        } catch (_: io.github.n3tk0.loraota.backup.WrongPassword) {
            throw Exception(str(R.string.err_backup_password))
        } catch (_: Exception) {
            fleetState.pendingWorkspaceImportJson = null
            throw Exception(str(R.string.err_backup_file))
        }
        fleetState.pendingWorkspaceImportJson = null
        fleetState.workspaceArchivePassword = ""
        val unsavedPasswords = withContext(Dispatchers.IO) {
            for (b in data.backups) runCatching { backupStore.save(b) }
            for ((devKey, records) in data.healthRecords) {
                val existingTimes = healthStore.records(devKey).map { it.time }.toHashSet()
                for (r in records) {
                    if (r.time !in existingTimes) healthStore.add(devKey, r.line, r.time)
                }
            }
            data.passwords.count { (k, pw) -> !passwordStore.set(k, pw) }
        }
        savedKeys.clear()
        savedKeys.addAll(passwordStore.keys())
        fleetState.mergePins(data.pinnedKeys)
        fleetState.rememberDeviceNames(data.deviceNames)
        for (b in data.backups) {
            if (b.kind == DeviceKind.REPEATER && b.deviceKey.isNotEmpty() && b.deviceName.isNotBlank()) {
                fleetState.rememberRepeaterName(b.deviceKey, b.deviceName)
            }
        }
        fleetState.mergeObservedNeighbors(data.observedNeighbors)
        toolsState.replaceSnippets((toolsState.customCliSnippets + data.cliSnippets).distinct())
        toolsState.mergeProfiles(data.profiles)
        val latest = withContext(Dispatchers.IO) { healthStore.allLatest() }
        fleetState.fleetHealth.clear()
        fleetState.fleetHealth.putAll(latest)
        loadOfflineData()
        message = str(
            R.string.workspace_imported,
            data.backups.size,
            data.healthRecords.size,
            data.passwords.size,
            data.profiles.size,
        ) + if (unsavedPasswords > 0) "\n" + str(R.string.workspace_passwords_not_saved, unsavedPasswords) else ""
    }

    fun deleteOfflineFirmware(f: FirmwareFile) {
        offlineLoadJob?.cancel()
        viewModelScope.launch {
            withContext(Dispatchers.IO) { Releases.removeCachedFirmware(ctx.filesDir, f) }
            builds = withContext(Dispatchers.IO) { Releases.builds(ctx.filesDir) }
            loadOfflineData()
            message = str(R.string.offline_fw_deleted)
            messageIsError = false
        }
    }

    /** Exports an already-cached firmware binary (.bin or DFU .zip/.bin) to a user-chosen SAF file. */
    fun exportCachedFirmware(f: FirmwareFile, dfu: Boolean, uri: android.net.Uri) = work {
        val bytes = withContext(Dispatchers.IO) { Releases.readCachedFile(f, dfu, ctx.filesDir) }
            ?: throw Exception(str(R.string.offline_fw_export_failed))
        withContext(Dispatchers.IO) {
            ctx.contentResolver.openOutputStream(uri, "wt")?.use { it.write(bytes) }
                ?: throw Exception(str(R.string.offline_fw_export_failed))
        }
        message = str(R.string.offline_fw_exported)
    }

    // ---- offline public map repeater directory (map.meshcore.io / regional JSON) ----

    /** The directory download/import runs on its own: it neither sets [busy] nor stops the live trace, so BLE actions stay usable. */
    private var mapDirJob: Job? = null
    private val mapDirConn = java.util.concurrent.atomic.AtomicReference<java.net.HttpURLConnection?>(null)

    /** Stops a running directory sync/import and closes its connection. */
    fun cancelMapDirectorySync() {
        mapDirConn.get()?.let { c -> runCatching { c.disconnect() } }
        mapDirJob?.cancel()
    }

    private fun mapDirectoryErrorText(e: Throwable): String = when (e) {
        is io.github.n3tk0.loraota.tools.MapDirectory.DownloadException -> when (e.kind) {
            io.github.n3tk0.loraota.tools.MapDirectory.DownloadException.Kind.HTTPS_REQUIRED -> str(R.string.map_dir_err_https)
            io.github.n3tk0.loraota.tools.MapDirectory.DownloadException.Kind.TOO_MANY_REDIRECTS -> str(R.string.map_dir_err_redirects)
            io.github.n3tk0.loraota.tools.MapDirectory.DownloadException.Kind.HTTP_ERROR -> str(R.string.map_dir_err_http, e.httpCode)
        }
        is java.io.IOException -> str(R.string.map_dir_err_network, e.message ?: e.javaClass.simpleName)
        else -> e.message ?: e.toString()
    }

    private fun launchMapDirectoryJob(block: suspend () -> Unit) {
        if (fleetState.mapDirectorySyncing) return
        fleetState.mapDirectorySyncing = true
        message = ""
        messageIsError = false
        mapDirJob = viewModelScope.launch {
            try {
                block()
            } catch (e: CancellationException) {
                message = str(R.string.map_dir_stopped)
                messageIsError = false
            } catch (e: Exception) {
                message = mapDirectoryErrorText(e)
                messageIsError = true
            } finally {
                mapDirConn.set(null)
                fleetState.mapDirectorySyncing = false
                mapDirJob = null
            }
        }
    }

    fun syncMapDirectory() {
        launchMapDirectoryJob {
            val index = kotlinx.coroutines.coroutineScope {
                val dl = async(Dispatchers.IO) {
                    val downloaded = io.github.n3tk0.loraota.tools.MapDirectory.download(
                        onConnection = { mapDirConn.set(it) },
                    )
                    io.github.n3tk0.loraota.tools.MapDirectory.saveCache(ctx.filesDir, downloaded)
                    downloaded
                }
                try {
                    dl.await()
                } catch (e: CancellationException) {
                    mapDirConn.get()?.let { c -> runCatching { c.disconnect() } }
                    dl.cancel()
                    throw e
                }
            }
            mapDirectoryTouched = true
            fleetState.mapDirectory = index
            refreshLoadedNeighborNames()
            message = if (index.size > 0) str(R.string.map_dir_synced, index.size) else str(R.string.map_dir_empty_file)
            messageIsError = index.size == 0
        }
    }

    fun importMapDirectory(uri: Uri) {
        launchMapDirectoryJob {
            val index = withContext(Dispatchers.IO) {
                val entries = ctx.contentResolver.openInputStream(uri)?.use { raw ->
                    java.io.BufferedReader(java.io.InputStreamReader(raw, Charsets.UTF_8)).use { reader ->
                        io.github.n3tk0.loraota.tools.MapDirectory.parseJson(reader)
                    }
                } ?: throw IllegalStateException(str(R.string.map_dir_empty_file))
                val built = io.github.n3tk0.loraota.tools.MapDirectory.DirectoryIndex(entries, System.currentTimeMillis())
                if (built.size == 0) throw IllegalStateException(str(R.string.map_dir_empty_file))
                io.github.n3tk0.loraota.tools.MapDirectory.saveCache(ctx.filesDir, built)
                built
            }
            mapDirectoryTouched = true
            fleetState.mapDirectory = index
            refreshLoadedNeighborNames()
            message = str(R.string.map_dir_synced, index.size)
            messageIsError = false
        }
    }

    fun clearMapDirectory() {
        if (fleetState.mapDirectorySyncing) return
        work {
            mapDirectoryTouched = true
            withContext(Dispatchers.IO) {
                io.github.n3tk0.loraota.tools.MapDirectory.clearCache(ctx.filesDir)
            }
            fleetState.mapDirectory = io.github.n3tk0.loraota.tools.MapDirectory.DirectoryIndex(emptyList(), 0L)
            refreshLoadedNeighborNames()
            message = str(R.string.map_dir_cleared)
            messageIsError = false
        }
    }

    private fun refreshLoadedNeighborNames() {
        val r = repeater
        val pool = repeaterNamePool()
        val nonChat = nonChatDevicePool()
        var changed = false
        for (i in toolsState.neighbors.indices) {
            val n = toolsState.neighbors[i]
            if (n.resolvedName != null) continue
            val keyOrPrefix = (n.pubKeyHex ?: n.prefixHex).lowercase(java.util.Locale.ROOT)
            if (keyOrPrefix.isEmpty()) continue
            val name = PathNameResolver.resolveSingle(keyOrPrefix, pool, nonChat, ambiguityCheck = directoryAmbiguity(), fallbackLookup = { fallbackNameLookup(it, r) })
            if (!PathNameResolver.isUnresolved(name, keyOrPrefix)) {
                toolsState.neighbors[i] = n.copy(resolvedName = name)
                changed = true
            }
        }
        if (changed && r != null) {
            fleetState.recordObservedNeighbors(hex(r.publicKey), toolsState.neighbors)
        }
    }

    // ---- field preparation ("Подготви за терен" with board picker) & shareable diagnostics ----

    /** Fetches the release catalog and opens the board selection dialog with known boards pre-selected. */
    fun openFieldPrepPicker() = work {
        fleetState.fieldPrepProgress = str(R.string.field_prep_listing)
        working = str(R.string.field_prep_listing)
        try {
            Releases.apiToken = tokens.get()
            val listing = withContext(Dispatchers.IO) { Releases.listDetailed(repo, ctx.filesDir) }
            releases = listing.files
            releasesLoadedAt = System.currentTimeMillis()
            val all = listing.files
            if (all.isEmpty()) throw Exception(str(R.string.field_prep_empty))

            // Keep newest firmware entry per unique board env
            val latestByEnv = LinkedHashMap<String, FirmwareFile>()
            for (f in all) {
                if (f.env !in latestByEnv && (f.hasLoraOta || f.hasDfu)) latestByEnv[f.env] = f
            }
            if (latestByEnv.isEmpty()) throw Exception(str(R.string.field_prep_empty))

            val knownEnvs = LinkedHashSet<String>()
            builds.mapTo(knownEnvs) { it.env }
            oldImage?.env?.let { knownEnvs.add(it) }
            newImage?.env?.let { knownEnvs.add(it) }
            flashImage?.env?.let { knownEnvs.add(it) }
            // the boards of the saved backups (repeaters are the ones that get a delta)
            withContext(Dispatchers.IO) { backupStore.all() }
                .filter { it.kind == DeviceKind.REPEATER }
                .mapNotNull { it.firmware.takeIf { f -> f.isNotBlank() } }
                .forEach { f ->
                    // as OfflineDeltaInspector reads it: "<env>|<version>", else the last word of the label
                    val env = if ('|' in f) f.substringBefore('|').trim() else f.trim().substringAfterLast(' ')
                    latestByEnv.keys.firstOrNull { it.equals(env, ignoreCase = true) }?.let { knownEnvs.add(it) }
                }
            if (companionModel.isNotEmpty()) {
                latestByEnv.keys.firstOrNull { BoardCheck.fitsCompanion(it) && BoardCheck.matches(it, companionModel) == true }
                    ?.let { knownEnvs.add(it) }
            }

            val cachedStatus = withContext(Dispatchers.IO) {
                latestByEnv.mapValues { (_, f) -> Releases.isAnyCached(f, ctx.filesDir) }
            }

            fleetState.fieldPrepCandidates.clear()
            fleetState.fieldPrepCandidates.addAll(latestByEnv.values.sortedBy { it.env })
            fleetState.fieldPrepAlreadyCached.clear()
            fleetState.fieldPrepAlreadyCached.putAll(cachedStatus)
            fleetState.fieldPrepPicked.clear()
            val preChecked = knownEnvs.filter { it in latestByEnv }
            if (preChecked.isNotEmpty()) {
                for (env in preChecked) fleetState.fieldPrepPicked[env] = true
            } else {
                for (f in fleetState.fieldPrepCandidates.filter { it.hasLoraOta }.take(6)) {
                    fleetState.fieldPrepPicked[f.env] = true
                }
            }
            fleetState.showFieldPrepDialog = true
        } finally {
            fleetState.fieldPrepProgress = null
        }
    }

    /** Downloads the user-selected boards from the Field Preparation dialog into the local offline cache. */
    fun runFieldPrepDownload() = work {
        fleetState.showFieldPrepDialog = false
        val toDownload = fleetState.fieldPrepCandidates.filter { fleetState.fieldPrepPicked[it.env] == true }
        if (toDownload.isEmpty()) return@work
        try {
            Releases.apiToken = tokens.get()
            var downloaded = 0
            var failed = 0
            var boardsDone = 0
            for ((i, f) in toDownload.withIndex()) {
                val before = downloaded
                val stepText = str(R.string.field_prep_downloading, i + 1, toDownload.size, f.env.replace('_', ' '))
                fleetState.fieldPrepProgress = stepText
                working = stepText
                withContext(Dispatchers.IO) {
                    if (f.hasLoraOta) {
                        runCatching { Releases.download(f, ctx.filesDir) }
                            .onSuccess { downloaded++ }
                            .onFailure { if (it is CancellationException) throw it else failed++ }
                    }
                    // ESP32 repeaters share the same .bin for LoRa OTA and Wi-Fi DFU (sha256 == dfuSha256)
                    if (f.hasDfu && (!f.hasLoraOta || f.dfuSha256 != f.sha256)) {
                        runCatching { Releases.downloadDfu(f, ctx.filesDir) }
                            .onSuccess { downloaded++ }
                            .onFailure { if (it is CancellationException) throw it else failed++ }
                    }
                    // the rescue firmware the bootloader falls back to (nRF52 without QSPI flash)
                    if (f.hasRescue) {
                        runCatching { Releases.downloadRescue(f, ctx.filesDir) }
                            .onSuccess { downloaded++ }
                            .onFailure { if (it is CancellationException) throw it else failed++ }
                    }
                }
                if (downloaded > before) boardsDone++
            }
            message = if (failed == 0) str(R.string.field_prep_done, downloaded, boardsDone)
            else str(R.string.field_prep_done_partial, downloaded, boardsDone, failed)
            messageIsError = failed > 0
        } finally {
            fleetState.fieldPrepProgress = null
            refreshCacheStats()
            if (step == Step.OFFLINE) loadOfflineData()
        }
    }

    fun buildDiagnosticReport(): String = DiagnosticReport.build(
        appVersion = BuildConfig.VERSION_NAME,
        versionCode = BuildConfig.VERSION_CODE,
        isGroupApk = BuildConfig.IS_GROUP_APK,
        androidVersion = "${Build.VERSION.RELEASE} (API ${Build.VERSION.SDK_INT})",
        deviceModel = "${Build.MANUFACTURER} ${Build.MODEL}",
        companionName = companionName,
        companionModel = companionModel,
        companionVersion = companionVersion,
        companionOta = companionOta,
        bleLastError = link.lastError,
        repeaterName = repeater?.name,
        repeaterIdent = info?.ident,
        logs = log.toList(),
        cliHistory = (CliLogCodec.redactForStorage(companionCliLog) + CliLogCodec.redactForStorage(shownRepeaterCliLog))
            .filter { it.kind != CliLineKind.SESSION }
            .map { "[${it.kind}] ${it.text}" },
    )

    companion object {
        private const val KEY_SNOOZED = "card_snoozed_at"
        private const val PENDING_UPDATE_MS = 3 * 60 * 1000L
        private const val PENDING_COMPANION_MS = 2 * 60 * 1000L
        private const val KEY_COMPANION_SNOOZED = "companion_snoozed_at"
        private const val KEY_RELEASES_CHECKED = "releases_checked_at"
        /** A save that wrote at most this many settings reads them back (`get`) instead of dropping the repeater's cache. */
        const val READ_BACK_MAX = 5
        const val SIDE_READ_MINS = 3            // a read on the side channel: the repeater comes back by itself after this
        const val SIDE_READ_SWITCH_MS = 2500L   // the repeater switches 2 s after its `tempradio` reply
        /** `neighbors.names` pages are fetched until the firmware sends no more marker, but at most this many rows. */
        const val CLI_NAMES_MAX = 100
        /** Binary neighbour pages are read up to this many entries (firmware keeps 8..50). */
        const val NEIGHBORS_MAX = 64
        /** 'Search further' asks at most this many repeaters for their neighbours. */
        const val FAR_SCAN_MAX = 8
        /** The path picker places at most this many neighbours of other repeaters on rings. */
        const val APPROX_EXTRA_MAX = 60
        /** An older phone fix is not used for the map and the distances. */
        private const val PHONE_FIX_MAX_AGE_MS = 30 * 60_000L
    }

    // ---- the repeater's battery chemistry, for the status card's bar (kept per repeater) ----
    private val chemPrefs get() = ctx.getSharedPreferences("battery_chem", Context.MODE_PRIVATE)
    var batteryChem by mutableStateOf(BatteryChem.LI_ION)
        private set

    fun loadBatteryChem(r: Contact?) {
        batteryChem = r?.let { BatteryChem.byName(chemPrefs.getString(hex(it.publicKey), null)) } ?: BatteryChem.LI_ION
    }

    fun chooseBatteryChem(c: BatteryChem) {
        batteryChem = c
        repeater?.let { chemPrefs.edit().putString(hex(it.publicKey), c.name).apply() }
    }

    override fun onCleared() {
        closeBle(sayStop = false)
        scanJob?.cancel()
        reconnectJob?.cancel()
        updateCheckJob?.cancel()
        updateDownloadJob?.cancel()
        runCatching {
            (ctx.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager).adapter?.bluetoothLeScanner?.stopScan(scanCallback)
        }
        OtaService.stop(ctx)
        link.close()
    }
}
