package io.github.n3tk0.loraota.desktop

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import io.github.n3tk0.loraota.backup.Backup
import io.github.n3tk0.loraota.backup.BackupItem
import io.github.n3tk0.loraota.backup.DeviceKind
import io.github.n3tk0.loraota.backup.PasswordBox
import io.github.n3tk0.loraota.backup.RepeaterBackup
import io.github.n3tk0.loraota.ble.BleAdvert
import io.github.n3tk0.loraota.ble.CompanionError
import io.github.n3tk0.loraota.ble.CompanionRadio
import io.github.n3tk0.loraota.ble.Contact
import io.github.n3tk0.loraota.ble.GattFrameLink
import io.github.n3tk0.loraota.delta.DeltaGenerator
import io.github.n3tk0.loraota.delta.DetoolsPatch
import io.github.n3tk0.loraota.flash.BoardCheck
import io.github.n3tk0.loraota.flash.DfuPackage
import io.github.n3tk0.loraota.flash.LegacyDfu
import io.github.n3tk0.loraota.flash.PickedImage
import io.github.n3tk0.loraota.flash.Role
import io.github.n3tk0.loraota.flash.Uf2
import io.github.n3tk0.loraota.ota.AirtimeBudget
import io.github.n3tk0.loraota.ota.BootloaderInfo
import io.github.n3tk0.loraota.ota.FirmwareFile
import io.github.n3tk0.loraota.ota.OtaFailed
import io.github.n3tk0.loraota.ota.OtaProtocol
import io.github.n3tk0.loraota.ota.OtaSession
import io.github.n3tk0.loraota.ota.Phase
import io.github.n3tk0.loraota.ota.Releases
import io.github.n3tk0.loraota.ota.RepeaterStatus
import io.github.n3tk0.loraota.ota.SavedRadio
import io.github.n3tk0.loraota.ota.SavedRadios
import io.github.n3tk0.loraota.ota.SideProfiles
import io.github.n3tk0.loraota.ota.SideRadio
import io.github.n3tk0.loraota.ota.SideSwitch
import io.github.n3tk0.loraota.ota.StockRadioSwitch
import io.github.n3tk0.loraota.ota.TempRadioSwitch
import io.github.n3tk0.loraota.ota.RunningBoard
import io.github.n3tk0.loraota.ota.BackupFailed
import io.github.n3tk0.loraota.tools.RepeaterUpdates
import io.github.n3tk0.loraota.backup.NoAnswer
import io.github.n3tk0.loraota.ota.estimateMinutes
import io.github.n3tk0.loraota.ota.hex
import io.github.n3tk0.loraota.ota.OtaQueueState
import io.github.n3tk0.loraota.ota.QueueEntry
import io.github.n3tk0.loraota.ota.QueueResult
import io.github.n3tk0.loraota.ui.QueueUi
import io.github.n3tk0.loraota.ui.FilterUi
import io.github.n3tk0.loraota.ui.MailboxUi
import io.github.n3tk0.loraota.tools.FilterConfig
import io.github.n3tk0.loraota.tools.MailboxOwner
import io.github.n3tk0.loraota.tools.MailboxStatus
import io.github.n3tk0.loraota.tools.MailboxSummary
import io.github.n3tk0.loraota.tools.RepeaterMailbox
import io.github.n3tk0.loraota.ui.SideChannelUi
import io.github.n3tk0.loraota.ui.ProfileBatchUi
import io.github.n3tk0.loraota.ble.NoAnswerError
import io.github.n3tk0.loraota.tools.BatchEntry
import io.github.n3tk0.loraota.tools.BatchResult
import io.github.n3tk0.loraota.tools.ConfigProfile
import io.github.n3tk0.loraota.tools.ConfigProfileLogic
import io.github.n3tk0.loraota.tools.ProfileBatchState
import io.github.n3tk0.loraota.tools.ProfilePlanner
import io.github.n3tk0.loraota.ui.DiagBudgetException
import io.github.n3tk0.loraota.ui.DiagController
import io.github.n3tk0.loraota.ui.DiagHost
import io.github.n3tk0.loraota.ui.DiagPhone
import io.github.n3tk0.loraota.ui.DiagPhoneState
import io.github.n3tk0.loraota.ble.TxOffError
import io.github.n3tk0.loraota.ota.DiagRules
import io.github.n3tk0.loraota.ota.DiagStore
import io.github.n3tk0.loraota.tools.RescueCheck
import io.github.n3tk0.loraota.ui.HealthUi
import io.github.n3tk0.loraota.ui.BatteryChem
import io.github.n3tk0.loraota.ota.HealthStore
import io.github.n3tk0.loraota.backup.BackupDiff
import io.github.n3tk0.loraota.backup.CompanionBackup
import io.github.n3tk0.loraota.backup.DiffRow
import io.github.n3tk0.loraota.backup.RestoreResult
import io.github.n3tk0.loraota.ota.SelfTest
import io.github.n3tk0.loraota.ota.HealthWarning
import io.github.n3tk0.loraota.ota.HealthCheck
import io.github.n3tk0.loraota.ota.HistorySeries
import io.github.n3tk0.loraota.ota.BattSave
import io.github.n3tk0.loraota.ota.BattCapacity
import io.github.n3tk0.loraota.ota.LinkTrace
import io.github.n3tk0.loraota.ui.CliUi
import io.github.n3tk0.loraota.ui.CliState
import io.github.n3tk0.loraota.ui.CliLogStore
import io.github.n3tk0.loraota.ui.CliHistoryStore
import io.github.n3tk0.loraota.ui.CliSnippetStore
import io.github.n3tk0.loraota.ui.CliLine
import io.github.n3tk0.loraota.ui.CliLineKind
import io.github.n3tk0.loraota.tools.CandidateNode
import io.github.n3tk0.loraota.tools.CliHelper
import io.github.n3tk0.loraota.tools.ManualRoute
import io.github.n3tk0.loraota.tools.ManualRoutes
import io.github.n3tk0.loraota.tools.NextHopSuggestion
import io.github.n3tk0.loraota.tools.PathNameResolver
import io.github.n3tk0.loraota.tools.RepeaterFilter
import io.github.n3tk0.loraota.tools.RoutePlanner
import io.github.n3tk0.loraota.tools.SuggestedRoute
import androidx.compose.runtime.mutableStateMapOf
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.NonCancellable
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File
import java.util.Locale

enum class Screen { COMPANION, REPEATERS, REPEATER, QUEUE, PROFILES, CLI, HEALTH, DFU, BACKUPS }

enum class DesktopTraceState { MEASURING, OK, NO_REPLY, FAILED, NO_BUDGET, NOT_DIRECT }

class DesktopRouteTrace(
    val state: DesktopTraceState,
    val names: List<String>,
    val route: LinkTrace.Route?,
    val tracedHopsHex: String? = null,
)

data class SavedWindowBounds(val x: Float?, val y: Float?, val width: Float, val height: Float) {
    fun format(): String = "${x?.toInt() ?: ""},${y?.toInt() ?: ""},${width.toInt()},${height.toInt()}"
    companion object {
        fun parse(s: String?): SavedWindowBounds? {
            val p = s?.split(',') ?: return null
            if (p.size != 4) return null
            val w = p[2].toFloatOrNull()?.takeIf { it in 640f..4000f } ?: return null
            val h = p[3].toFloatOrNull()?.takeIf { it in 480f..3000f } ?: return null
            val x = p[0].toFloatOrNull()?.takeIf { it in -3000f..6000f }
            val y = p[1].toFloatOrNull()?.takeIf { it in -2000f..4000f }
            return SavedWindowBounds(x, y, w, h)
        }
    }
}

/** A firmware image in memory: its name, bytes and board (env), when known. */
class Img(val name: String, val data: ByteArray, val env: String? = null) {
    val sha: String = hex(DetoolsPatch.sha256(data))
}

/** A .zip for Bluetooth DFU, picked from a release or a file. */
class DfuImage(val name: String, val zip: ByteArray, val env: String?) {
    /** A bootloader-only package: flashing it asks for a second confirmation (a bad one bricks the board). */
    val isBootloader: Boolean = runCatching { DfuPackage.read(zip).isBootloader }.getOrDefault(false)
}

/**
 * The program's state and what it does: the companion over Bluetooth, its repeaters, LoRa OTA (the same session
 * as the phone, :core), Bluetooth DFU (LegacyDfu over the helper), backups before every update.
 */
class DesktopModel(private val scope: CoroutineScope) : QueueUi, CliUi, HealthUi, DiagHost, SideChannelUi, ProfileBatchUi, FilterUi, MailboxUi {
    val central = HelperCentral { addLog(it) }
    private val settings = FileKeyValue(File(AppDirs.base, "settings.json"))
    private val passwords = PasswordStore(settings)
    private val savedRadios = SavedRadios(FileKeyValue(File(AppDirs.base, "stock_side_radio.json")))
    val backupFiles = BackupFiles()
    private val repo = Releases.DEFAULT_REPO
    val updater = UpdateController(scope, settings)

    var lang by mutableStateOf(settings.get("lang") ?: "bg")
        private set
    var theme by mutableStateOf(settings.get("theme")?.takeIf { it in setOf("system", "light", "dark") } ?: "system")
        private set
    var screen by mutableStateOf(Screen.COMPANION)
    var working by mutableStateOf<String?>(null)
    var error by mutableStateOf<String?>(null)
    var message by mutableStateOf<String?>(null)
    val log = mutableStateListOf<String>()
    private var job: Job? = null
    override var busy by mutableStateOf(false)
        private set

    init {
        Texts.bind()
        Texts.lang = lang
    }

    fun setLanguage(l: String) {
        lang = l
        Texts.lang = l
        settings.put("lang", l)
    }

    fun changeTheme(t: String) {
        theme = t
        settings.put("theme", t)
    }

    fun cycleTheme() = changeTheme(when (theme) { "system" -> "light"; "light" -> "dark"; else -> "system" })

    fun savedWindowBounds(): SavedWindowBounds? = SavedWindowBounds.parse(settings.get("window"))
    fun saveWindowBounds(b: SavedWindowBounds) = settings.put("window", b.format())

    fun addLog(s: String) {
        scope.launch {
            log.add(s)
            while (log.size > 500) log.removeAt(0)
        }
    }

    /** Set by the window: shows a [Notice] outside of it. */
    var notify: (Notice) -> Unit = {}
    var minimizeToTray by mutableStateOf(settings.get("tray.minimize") == "true")
        private set

    fun changeMinimizeToTray(on: Boolean) {
        minimizeToTray = on
        settings.put("tray.minimize", on.toString())
    }

    /**
     * One action at a time; an error shows in the bottom bar. With [failTitle], or after [LONG_WORK_MS], a
     * failure is also a notification.
     */
    internal fun work(failTitle: String? = null, block: suspend () -> Unit) {
        if (job != null) return
        // a console exchange of the diagnose card is on the air: say so, not nothing
        if (diag.diagIo) { message = Texts.app("busy_try_again"); return }
        error = null
        message = null
        busy = true
        val started = System.currentTimeMillis()
        job = scope.launch {
            var stopped = false
            try {
                block()
            } catch (e: CancellationException) {
                stopped = true   // Stop
            } catch (e: OtaFailed) {
                error = Texts.txt(e.res, e.args)
            } catch (e: Exception) {
                error = e.message ?: e.toString()
            } finally {
                working = null
                job = null
                busy = false
                val why = error
                if (!stopped && why != null && (failTitle != null || System.currentTimeMillis() - started >= LONG_WORK_MS)) {
                    notify(Notice(failTitle ?: tr("Неуспешно действие", "The action failed"), why, failed = true))
                }
            }
        }
    }

    override fun stop() { job?.cancel() }
    override val canStop get() = busy
    override val hasCompanionConnection get() = companion != null

    // ---- companion ----

    val companions = mutableStateListOf<BleAdvert>()
    var pinFor by mutableStateOf<BleAdvert?>(null)
    var helperOk by mutableStateOf<Boolean?>(null)
    var fastSupported by mutableStateOf(false)
    private var link: GattFrameLink? = null
    var companion by mutableStateOf<CompanionRadio?>(null)
        private set
    var companionName by mutableStateOf("")
    var companionAddress by mutableStateOf("")
    var companionModel by mutableStateOf("")
    var companionVersion by mutableStateOf("")
    private var companionOta by mutableStateOf(false)
    private var companionFsk = false
    private var companionData6 = false   // it takes CMD_SEND_OTA_DATA and has no airtime factor on the side channel
    private var leavingOnPurpose = false
    val repeaters = mutableStateListOf<Contact>()
    val lastCompanion: String? get() = settings.get("companion")

    fun checkHelper() = work {
        working = tr("Проверявам Bluetooth...", "Checking Bluetooth...")
        val h = central.hello()
        helperOk = h.optBoolean("adapter")
        fastSupported = h.optBoolean("fast")
        if (helperOk != true) error = tr("Няма Bluetooth LE адаптер или е изключен.", "No Bluetooth LE adapter, or it is off.")
    }

    fun scanCompanions() = work {
        companions.clear()
        working = tr("Търся companion-и (6 s)...", "Looking for companions (6 s)...")
        val seen = LinkedHashMap<String, BleAdvert>()
        central.scan(6_000) { a ->
            val nus = GattFrameLink.SERVICE in a.services
            if (nus || a.name.startsWith("MeshCore", ignoreCase = true)) synchronized(seen) {
                val old = seen[a.address]
                seen[a.address] = if (old != null && a.name.isEmpty()) a.copy(name = old.name) else a
            }
        }
        companions.addAll(synchronized(seen) { seen.values.sortedByDescending { it.rssi } })
        if (companions.isEmpty()) error = tr("Не намерих companion. Включен ли е и не е ли свързан с телефона?",
            "No companion found. Is it on and not connected to the phone?")
    }

    /** Connects; a companion the computer has no pairing with first asks for its PIN. */
    fun choose(a: BleAdvert) = work {
        working = tr("Проверявам сдвояването...", "Checking the pairing...")
        if (!central.isPaired(a.address)) {
            pinFor = a
            return@work
        }
        connectInner(a.address, a.name)
    }

    fun pairAndConnect(a: BleAdvert, pin: String) {
        pinFor = null
        work {
            working = tr("Сдвояване...", "Pairing...")
            central.pair(a.address, pin.trim())
            connectInner(a.address, a.name)
        }
    }

    fun connectLast() {
        val addr = lastCompanion ?: return
        work { connectInner(addr, settings.get("companion.name") ?: addr) }
    }

    private suspend fun connectInner(address: String, name: String) {
        working = tr("Свързване с $name...", "Connecting to $name...")
        val g = central.connect(address)
        try {
            val l = GattFrameLink.open(g)
            val c = CompanionRadio(l)
            c.start()
            link = l
            companion = c
            companionAddress = address
            canReadRepeater = null
            repeater = null
            g.onDisconnect = { scope.launch { lostCompanion() } }
            companionOta = runCatching { c.cli("tempradio off").trim() == "OK" }.getOrDefault(false)
            val caps = (if (companionOta) runCatching { c.cli("tempradio caps").trim() }.getOrNull() else null)?.takeIf { it.startsWith("OK") }.orEmpty()
            companionFsk = caps.contains("fsk")
            companionData6 = "data6" in caps.split(' ')
            // a stock companion left on the side channel by an update cut short goes back to its own settings
            if (!companionOta) runCatching {
                StockRadioSwitch.restoreSaved(address, savedRadios) { r, rep -> c.setRadio(r.freqKhz, r.bwHz, r.sf, r.cr, rep) }
            }
            companionName = c.nodeName.ifEmpty { name }
            runCatching { c.deviceInfo() }.onSuccess { (m, v) -> companionModel = m; companionVersion = v }
            settings.put("companion", address)
            settings.put("companion.name", companionName)
            loadRepeaters()
            screen = Screen.REPEATERS
        } catch (e: Throwable) {
            withContext(NonCancellable) { runCatching { g.close() } }
            link = null
            companion = null
            throw e
        }
    }

    private fun lostCompanion() {
        if (companion == null) return
        companion = null
        link = null
        companionOta = false
        canReadRepeater = null
        repeater = null
        routeSheet = null
        routeResetAsk = null
        closeRestore()
        if (leavingOnPurpose) return
        if (screen != Screen.DFU && screen != Screen.BACKUPS) screen = Screen.COMPANION
        error = tr("Връзката с companion-а прекъсна.", "The connection to the companion was lost.")
        // the action is cancelled, not failed: without this an update running unattended would end in silence
        if (job != null) notify(Notice(tr("Прекъснато действие", "Action interrupted"), error!!, failed = true))
        job?.cancel()
    }

    fun disconnect() {
        leavingOnPurpose = true
        runCatching { link?.close() }
        companion = null
        link = null
        companionOta = false
        canReadRepeater = null
        leavingOnPurpose = false
        repeaters.clear()
        repeater = null
        routeSheet = null
        routeResetAsk = null
        closeRestore()
        screen = Screen.COMPANION
    }

    private suspend fun loadRepeaters() {
        val c = companion ?: return
        working = tr("Чета контактите...", "Reading the contacts...")
        val all = c.contacts()
        contactNames = all.filter { it.name.isNotBlank() }.associate { hex(it.publicKey) to it.name }
        peopleContacts.clear()
        peopleContacts.addAll(all.filter { it.type == 1 }.map { hex(it.publicKey) to it.name.ifBlank { hex(it.publicKey).take(8) } }
            .sortedBy { it.second.lowercase() })
        val raw = all.filter { it.isRepeater }.sortedBy { it.name.lowercase() }
        val list = enforceLockedRoutes(c, raw)
        repeaters.clear()
        repeaters.addAll(list)
        routeInputsStamp++
    }

    fun refreshRepeaters() = work { loadRepeaters() }

    fun savedPassword(c: Contact): String = passwords.get(hex(c.publicKey)).orEmpty()

    // ---- repeater ----

    var repeater by mutableStateOf<Contact?>(null)
    var status by mutableStateOf<RepeaterStatus?>(null)
    var info by mutableStateOf<OtaProtocol.Info?>(null)
    var otaChecked by mutableStateOf(false)
    var releases by mutableStateOf<List<FirmwareFile>>(emptyList())
    var oldImage by mutableStateOf<Img?>(null)
    var newImage by mutableStateOf<Img?>(null)
    var runningUnknown by mutableStateOf(false)
    var sideRadio by mutableStateOf(SideRadio(SideProfiles.EU_NARROW_KHZ, 125_000, 7, 5))
    var sideOptions by mutableStateOf<List<SideProfiles.Option>>(emptyList())
    var ignoreAirLimit by mutableStateOf(false)
    var phase by mutableStateOf<Phase?>(null)
    var waitUntil by mutableStateOf(0L)
    var sent by mutableStateOf(0)
    var total by mutableStateOf(0)
    var confirm by mutableStateOf<UpdatePlan?>(null)
    private val budget = AirtimeBudget(0.1)

    class UpdatePlan(val patch: ByteArray, val minutes: Double, val inPlace: Boolean, val backupNote: String?)

    fun login(c: Contact, password: String, remember: Boolean) = work {
        val r = companion ?: return@work
        working = tr("Вход в ${c.name}...", "Logging in to ${c.name}...")
        r.resetPath(c)
        if (!r.login(c, password)) throw Exception(Texts.app("msg_not_admin"))
        delay(4_000)   // the companion sends its route back to the repeater
        // by flood, so the repeater learns its own path to us anew too; then a locked route goes back
        val now = (r.contact(c.publicKey) ?: c).let { cur ->
            savedRoute(c)?.takeIf { it.locked && ManualRoutes.differs(cur.frame, it) }?.let { applyRouteNow(cur, it) } ?: cur
        }
        if (remember) passwords.put(hex(c.publicKey), password) else passwords.remove(hex(c.publicKey))
        repeater = now
        status = null
        info = null
        otaChecked = false
        filterState = null
        mailboxState = null
        oldImage = null
        newImage = null
        runningUnknown = false
        confirm = null
        log.clear()
        screen = Screen.REPEATER
        working = tr("Чета състоянието...", "Reading the status...")
        status = runCatching {
            val tag = r.sendRequest(now, RepeaterStatus.request())
            r.awaitResponse(tag, 12_000)?.let { RepeaterStatus.parse(it) }
        }.getOrNull()
        updateSideOptions()
        checkOta(now)
    }

    fun checkOtaAgain() = work { repeater?.let { checkOta(it) } }

    private suspend fun checkOta(r: Contact) {
        working = Texts.app("working_ota")
        val i = try {
            session(r).info(15_000, 2)   // one answer may get lost
        } catch (e: OtaFailed) {
            null
        }
        info = i
        otaChecked = true
        if (i == null) return
        updateSideOptions()
        if (i.rescue) {
            val env = OtaProtocol.parseIdent(i.ident).board.substringBefore(' ').takeIf { it.isNotEmpty() }
            oldImage = Img(Texts.app("rescue_running_name"), ByteArray(0), env)
        }
        loadReleasesAndRunning(i)
    }

    private suspend fun loadReleasesAndRunning(i: OtaProtocol.Info) {
        working = tr("Чета изданията от GitHub...", "Reading the releases from GitHub...")
        val list = runCatching { withContext(Dispatchers.IO) { Releases.listDetailed(repo, AppDirs.cache) } }
        releases = list.getOrNull()?.files ?: withContext(Dispatchers.IO) { Releases.cached(repo, AppDirs.cache) }
        if (oldImage != null) return
        val sha = hex(i.imageSha)
        var found = (releases + withContext(Dispatchers.IO) { Releases.olderCached(repo, AppDirs.cache) })
            .firstOrNull { it.sha256 == sha }
        if (found == null && list.isSuccess) {
            working = tr("Търся работещия firmware в по-старите издания...", "Looking for the running firmware in older releases...")
            val r = runCatching { withContext(Dispatchers.IO) { Releases.findOlder(repo, sha, AppDirs.cache) } }.getOrNull()
            found = (r as? Releases.SearchResult.Found)?.file
        }
        if (found != null) {
            working = tr("Свалям работещия firmware...", "Downloading the running firmware...")
            val data = withContext(Dispatchers.IO) { Releases.download(found, AppDirs.cache) }
            oldImage = Img(found.file, data, found.env)
        } else {
            runningUnknown = true
        }
    }

    /** Releases for the board the repeater runs (same chip family when that is not known), newest first. */
    fun candidates(): List<FirmwareFile> {
        val old = oldImage
        val env = runningEnv()
        val nrf = info?.platform == OtaProtocol.PLATFORM_NRF52
        return releases.filter {
            it.hasLoraOta && (if (env != null) it.env == env else it.env.contains("nrf52", true) == nrf) && it.sha256 != old?.sha
        }.sortedByDescending { it.publishedMillis }
    }

    /** The build env the repeater runs: of its image, else what it says itself (INFO); null when neither tells. */
    fun runningEnv(): String? = oldImage?.env ?: info?.let { RunningBoard.ofIdent(it.ident, releases.map { f -> f.env }) }

    /** The picked firmware is for another board than the one that runs: running to picked, for the warning. */
    fun otherBoardPicked(): Pair<String, String>? {
        val new = newImage ?: return null
        val running = runningEnv() ?: return null
        val picked = new.env ?: releases.firstOrNull { it.sha256 == new.sha }?.env
            ?: RunningBoard.ofFileName(new.name, releases.map { it.env }) ?: return null
        return if (picked.equals(running, ignoreCase = true)) null else running to picked
    }

    /** What the repeater runs, for "What's new"; null when it did not say. */
    fun runningLabel(): String? = info?.let { i ->
        RepeaterUpdates.fromIdent(i.ident, hex(i.imageSha), 0L)?.let { RepeaterUpdates.currentLabel(it, releases) }
    }

    fun recommended(): FirmwareFile? = Releases.recommended(candidates())

    fun pickRelease(f: FirmwareFile) = work {
        working = tr("Свалям ${f.file}...", "Downloading ${f.file}...")
        newImage = Img(f.file, withContext(Dispatchers.IO) { Releases.download(f, AppDirs.cache) }, f.env)
    }

    fun pickFile(f: File, isOld: Boolean) = work {
        val data = withContext(Dispatchers.IO) { f.readBytes() }
        val app = PickedImage.app(data)
        val i = info
        if (isOld) {
            val running = if (i != null) PickedImage.runningOf(app, i.imageSize, hex(i.imageSha)) else app
            oldImage = Img(f.name, running ?: throw Exception(Texts.app("msg_not_running_firmware")))
            runningUnknown = false
        } else {
            newImage = Img(f.name, app)
        }
    }

    /** The choices for this network with their margin on the measured link (the login's RSSI, the direct test). */
    private fun refreshSideOptions() {
        val c = companion ?: return
        sideOptions = SideProfiles.options(SideProfiles.profiles(c.mainRadio()?.freqKhz, sideRadio.freqKhz), sideLinkDbm(), canFastSide)
    }

    private fun updateSideOptions() {
        refreshSideOptions()
        // the fastest that fits the measured link with its margin; with nothing measured the safe narrow one
        val opts = sideOptions
        sideRadio = opts.firstOrNull { it.fits }?.profile?.radio ?: SideProfiles.fallback(opts) ?: sideRadio
    }

    override val companionCanOta get() = companion != null
    override val canFastSide get() = info?.fsk == true && companionOta && companionFsk
    override fun sideRadio(): SideRadio = sideRadio
    override fun sideOptions(): List<SideProfiles.Option> = sideOptions
    override fun sideLinkDbm(): Double? {
        val direct = diagPhone?.takeIf { it.state == DiagPhoneState.OK }
        return SideProfiles.linkDbm(status?.lastRssi?.takeIf { it < 0 }, direct?.outDb, direct?.inDb, companion?.mainRadio()?.bwHz)
    }
    override fun applySideRadio(r: SideRadio) { sideRadio = r }
    override val sideMeasureHint get() = tr("Няма измерване на сигнала: влезте пак в repeater-а, за да предложа най-бързия страничен канал.",
        "The signal is not measured: log in to the repeater again for a side channel suggestion.")

    private fun sideSwitch(): SideSwitch {
        val c = companion!!
        if (companionOta) return TempRadioSwitch { c.cli(it) }
        return StockRadioSwitch(companionAddress, {
            c.start()
            val main = c.mainRadio() ?: throw Exception(Texts.app("q_stock_companion"))
            runCatching { c.deviceInfo() }
            val raw = c.deviceInfoRaw
            val repeat = if (raw.size > 80 && (raw[1].toInt() and 0xff) >= 9) raw[80].toInt() and 1 else 0
            SavedRadio(main, repeat)
        }, savedRadios) { r, rep -> c.setRadio(r.freqKhz, r.bwHz, r.sf, r.cr, rep) }
    }

    /** The piece size over LoRa and whether it goes with CMD_SEND_OTA_DATA (see [OtaSession.loraChunk]). */
    private fun loraChunk(): Pair<Int, Boolean> = OtaSession.loraChunk(companionData6, companion?.mtu ?: 23)

    private fun minutes(radio: SideRadio, bytes: Int): Double = estimateMinutes(radio,
        budget.also { it.duty = if (ignoreAirLimit) 1.0 else 0.1 }, bytes, loraChunk().first, companionData6,
        if (info?.sack == true) OtaSession.WINDOW_MAX_SACK else OtaSession.WINDOW)

    /** What the companion and [r] counted on GFSK (`get gfsk`), into the log: tells which direction was lost. */
    private suspend fun logFskReport(c: CompanionRadio, r: Contact) {
        suspend fun line(who: String, ask: suspend () -> String?) {
            val a = try { ask() } catch (e: CancellationException) { throw e } catch (_: Exception) { null }
            if (a != null && a.startsWith("> ")) addLog("GFSK $who: ${a.drop(2)}")
        }
        if (!companionOta) return
        line("companion") { c.cli("get gfsk") }
        line("repeater") {
            try {
                RepeaterBackup.ask(c, r, "get gfsk")
            } finally {
                withContext(NonCancellable) { runCatching { c.captureCli(0) } }
            }
        }
    }

    private fun session(r: Contact, beforeData: (suspend (suspend () -> Unit, SideRadio) -> Unit)? = null): OtaSession {
        val c = companion ?: throw Exception(tr("Няма връзка с companion-а.", "Not connected to the companion."))
        val picked = sideRadio
        val radio = if (picked.isFsk && !(companionOta && companionFsk)) SideProfiles.fallback(sideOptions) ?: picked else picked
        budget.duty = if (ignoreAirLimit) 1.0 else 0.1
        return OtaSession(c, r, radio, sideSwitch(), budget, { addLog(it) },
            { p, until -> phase = p; waitUntil = until }, { s, t -> sent = s; total = t },
            fallback = if (radio.isFsk) SideProfiles.fallback(sideOptions) else null,
            chunkMax = loraChunk().first, shortData = loraChunk().second, fastGap = companionData6, beforeData = beforeData,
            sackOn = info?.sack == true, fskReport = { logFskReport(c, r) })
    }

    /** The delta, then the confirmation with the estimate. The backup goes after it, on the side channel (see [send]). */
    fun prepareUpdate() = work {
        val r = repeater ?: return@work
        val old = oldImage ?: return@work
        val new = newImage ?: return@work
        val i = info ?: throw Exception(tr("Repeater-ът не отговори на OTA проверката.", "The repeater did not answer the OTA check."))
        if (!i.fits(new.data.size)) throw Exception(Texts.app("msg_too_big"))
        working = tr("Изчислявам делтата...", "Computing the delta...")
        val patch = withContext(Dispatchers.Default) { DeltaGenerator.create(old.data, new.data) }
        // a stock companion does not hand console replies over: no backup, said before the start
        val note = if (companionOta) null else Texts.app("warn_no_backup", Texts.app("backup_no_capture"))
        confirm = UpdatePlan(patch, minutes(sideRadio, patch.size), i.inPlace(new.data.size), note)
    }

    /** The backup before the data could not be made: why, and the update that waits paused for the answer. */
    var backupFailed by mutableStateOf<Pair<String, UpdatePlan>?>(null)
        private set

    fun backupFailedContinue() {
        val plan = backupFailed?.second ?: return
        backupFailed = null
        send(plan, skipBackup = true)
    }

    /** The paused update is dropped on the repeater too (it waits on the normal channel). */
    fun backupFailedCancel() {
        backupFailed = null
        val r = repeater ?: return
        work { session(r).abortPaused() }
    }

    /** The backup step of an update on the side channel; any failure but a lost companion or Stop is a [BackupFailed]. */
    private suspend fun backupOnSide(r: Contact, keepAlive: suspend () -> Unit, radio: SideRadio) {
        val c = companion ?: return
        // both ways on air, the repeater's 50 ms, Bluetooth
        val replyMs = ((radio.airtime(60) + radio.airtime(170)) * 1000).toLong() + 2500
        try {
            makeRepeaterBackup(c, r, withOta = true, replyMs = replyMs, keepAlive = keepAlive)
        } catch (e: CancellationException) {
            throw e
        } catch (e: CompanionError) {
            throw e
        } catch (e: OtaFailed) {
            throw e
        } catch (e: BackupFailed) {
            throw e
        } catch (e: Exception) {
            throw BackupFailed(e.message ?: e.toString())
        }
    }

    fun send() {
        val plan = confirm ?: return
        confirm = null
        send(plan, skipBackup = false)
    }

    private fun send(plan: UpdatePlan, skipBackup: Boolean) {
        work {
            val r = repeater ?: return@work
            val old = oldImage ?: return@work
            val new = newImage ?: return@work
            log.clear()
            val after = try {
                val backup: (suspend (suspend () -> Unit, SideRadio) -> Unit)? =
                    if (skipBackup || !companionOta) null else { ka, radio -> backupOnSide(r, ka, radio) }
                PowerKeeper.awake { session(r, backup).run(old.data, new.data, plan.patch, plan.inPlace) }
            } catch (e: OtaFailed) {
                if (!e.backupFailed) throw e
                backupFailed = e.args.firstOrNull()?.toString().orEmpty() to plan   // a question, not an error
                return@work
            } finally {
                phase = null
            }
            info = after
            val n = after.imageSize
            oldImage = if (n in 1 until new.data.size && new.data.size - n < 256) Img(new.name, new.data.copyOf(n), new.env) else new
            newImage = null
            message = Texts.app("msg_verified", after.ident.replace('|', ' '))
        }
    }

    /** Reads the repeater's settings and keeps them (with the password logged in with). */
    private suspend fun makeRepeaterBackup(c: CompanionRadio, r: Contact, withOta: Boolean,
                                           replyMs: Long = RepeaterBackup.REPLY_MS, keepAlive: (suspend () -> Unit)? = null): Backup {
        if (!RepeaterBackup.supported(c)) throw Exception(Texts.app("backup_no_capture"))
        // the same hash as a backup of this repeater: nothing changed since, its settings are taken with no read
        working = Texts.app("working_backup_hash")
        keepAlive?.invoke()
        var hash = RepeaterBackup.cfgHash(c, r, replyMs)
        val same = hash?.let { h ->
            withContext(Dispatchers.IO) { backupFiles.list() }.firstOrNull {
                it.kind == DeviceKind.REPEATER && it.deviceKey == hex(r.publicKey) && it.cfgHash == h && !it.hasIncomplete
            }
        }
        val items = if (same != null) {
            addLog("settings unchanged since the last backup (hash $hash)")
            same.items.filter { it.id != RepeaterBackup.PASSWORD }.toMutableList()
        } else {
            val read = try {
                RepeaterBackup.readFull(c, r, withOta = withOta, withFilter = true, replyMs = replyMs, keepAlive = keepAlive) { i, n ->
                    working = Texts.app("working_backup_repeater", i, n)
                }
            } catch (e: NoAnswer) {
                throw Exception(Texts.app("backup_no_answer"))
            }
            // the hash from before the read only when it is still the same after it
            hash = read.hash?.takeIf { hash == null || it == hash }
            read.items.toMutableList()
        }
        passwords.get(hex(r.publicKey))?.let {
            items.add(BackupItem(BackupItem.GROUP_SETTING, RepeaterBackup.PASSWORD, RepeaterBackup.PASSWORD, it))
        }
        val fw = info?.ident?.replace('|', ' ').orEmpty()
        val b = Backup(DeviceKind.REPEATER, hex(r.publicKey), r.name, System.currentTimeMillis(), true, fw, items, cfgHash = hash)
        withContext(Dispatchers.IO) { backupFiles.save(b) }
        return b
    }

    /** A backup of the repeater's settings before a change; the warning text when it could not be made. */
    private suspend fun backupRepeater(r: Contact): String? {
        val c = companion ?: return null
        return try {
            makeRepeaterBackup(c, r, withOta = true)
            null
        } catch (e: CancellationException) {
            throw e
        } catch (e: CompanionError) {
            throw e
        } catch (e: Exception) {
            Texts.app("warn_no_backup", e.message ?: "")
        }
    }

    // ---- CLI consoles (the shared screen, as on the phone) ----

    override val cli = CliState(
        CliLogStore(File(AppDirs.base, "cli_logs")),
        CliHistoryStore(FileKeyValue(File(AppDirs.base, "cli_history.json"))),
        CliSnippetStore(FileKeyValue(File(AppDirs.base, "cli_snippets.json"))),
    )
    override var canReadRepeater by mutableStateOf<Boolean?>(null)
    var cliCompanion by mutableStateOf(true)
    override val repeaterKey: String? get() = repeater?.publicKey?.let { hex(it) }
    override val shownRepeaterCliLog: List<CliLine>
        get() = if (cli.repeaterCliShows(repeaterKey ?: "")) cli.repeaterCliLog else emptyList()

    override suspend fun bindRepeaterCli() = cli.bindRepeaterCli(repeaterKey ?: "")

    fun openCli() {
        if (repeater == null) cliCompanion = true
        screen = Screen.CLI
    }

    override fun sendCliCommand(rawCommand: String, isCompanion: Boolean) = work {
        val c = companion ?: throw Exception(tr("Няма връзка с companion-а.", "Not connected to the companion."))
        val cmd = rawCommand.trim()
        if (cmd.isEmpty()) return@work
        // the repeater the command goes to: its replies are saved for it even if another one is open by then
        val target = if (isCompanion) null else repeaterKey ?: return@work
        if (target != null) cli.bindRepeaterCli(target) else cli.loadCompanionCli()
        cli.addCliHistory(isCompanion, cmd)
        cli.appendCli(isCompanion, cmd, CliLineKind.COMMAND)
        working = cmd
        val t0 = System.currentTimeMillis()
        if (isCompanion) {
            if (CliHelper.expectsNoReply(cmd)) {
                try {
                    c.cli(cmd)
                } catch (e: CancellationException) {
                    throw e
                } catch (_: Exception) {
                    // no-reply commands (reboot/poweroff) disconnect before answering
                }
                cli.appendCli(true, Texts.app("cli_sent_no_reply"), CliLineKind.INFO)
                return@work
            }
            try {
                val reply = c.cli(cmd).trim()
                cli.appendCli(true, reply.ifEmpty { "OK" }, CliLineKind.REPLY, durationMs = (System.currentTimeMillis() - t0).coerceAtLeast(1L))
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                cli.appendCli(true, e.message ?: e.toString(), CliLineKind.ERROR)
            }
            return@work
        }
        val r = repeater ?: return@work
        if (canReadRepeater == null) canReadRepeater = runCatching { RepeaterBackup.supported(c) }.getOrDefault(false)
        if (CliHelper.expectsNoReply(cmd)) {
            c.sendRemoteCli(r, cmd)
            cli.appendCli(false, Texts.app("cli_sent_no_reply"), CliLineKind.INFO, device = target)
            return@work
        }
        if (canReadRepeater != true) {
            c.sendRemoteCli(r, cmd)
            cli.appendCli(false, Texts.app("cli_sent_stock_companion"), CliLineKind.INFO, device = target)
            return@work
        }
        val reply = try {
            RepeaterBackup.ask(c, r, cmd)
        } finally {
            withContext(NonCancellable) { runCatching { c.captureCli(0) } }
        }
        val rtt = (System.currentTimeMillis() - t0).coerceAtLeast(1L)
        if (reply == null) {
            cli.appendCli(false, Texts.app("cli_timeout"), CliLineKind.ERROR, durationMs = rtt, device = target)
        } else {
            cli.appendCli(false, reply.trim(), CliLineKind.REPLY, durationMs = rtt, device = target)
            // the repeater took the new admin password: keep the saved one in step with it
            val newPw = CliHelper.newPasswordOf(cmd)
            if (newPw != null && reply.trim().removePrefix("> ").startsWith("password now", ignoreCase = true) &&
                passwords.get(hex(r.publicKey)) != null) {
                passwords.put(hex(r.publicKey), newPw)
            }
        }
    }

    // ---- Health: the self test, battery settings and the telemetry history (the shared screen, as on the phone) ----

    private val healthStore = HealthStore(AppDirs.base)
    override var healthKind by mutableStateOf(DeviceKind.REPEATER)
    override var selfTest by mutableStateOf<SelfTest?>(null)
    override var selfTestMissing by mutableStateOf(false)
    override var bootloaderInfo by mutableStateOf<BootloaderInfo?>(null)
    override var healthWarnings by mutableStateOf<List<HealthWarning>>(emptyList())
    override var healthRecords by mutableStateOf<List<HealthStore.Record>>(emptyList())
    override var batteryChem by mutableStateOf(BatteryChem.LI_ION)
    override var battSave by mutableStateOf<BattSave?>(null)
    override var battCapacity by mutableStateOf<BattCapacity?>(null)
    override var battGauge by mutableStateOf(false)
    override var battChecked by mutableStateOf(false)
    override var healthGeneration by mutableStateOf(0)
    override var historyMissing by mutableStateOf(false)
    override var historyRing by mutableStateOf(HistorySeries.RING_DAY)
    override val historyCache = mutableStateMapOf<Pair<Int, Int>, HistorySeries>()
    override var loadingHistoryKey by mutableStateOf<Pair<Int, Int>?>(null)
    override val queuedHistoryKeys = mutableStateListOf<Pair<Int, Int>>()
    private val failedHistoryKeys = HashSet<Pair<Int, Int>>()
    override val healthDeviceName get() = if (healthKind == DeviceKind.COMPANION) companionName else repeater?.name ?: ""

    private fun healthKey(kind: DeviceKind): String = when (kind) {
        DeviceKind.COMPANION -> companion?.selfInfo?.takeIf { it.size >= 36 }?.let { hex(it.copyOfRange(4, 36)) } ?: ""
        DeviceKind.REPEATER -> repeaterKey ?: ""
    }

    fun openHealth(kind: DeviceKind) {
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
        historyRing = HistorySeries.RING_DAY
        battSave = null
        battCapacity = null
        battGauge = false
        battChecked = false
        healthRecords = emptyList()
        screen = Screen.HEALTH
        if (companion != null) refreshHealth()
    }

    override fun closeHealth() {
        diag.diagLeave()
        screen = if (repeater != null) Screen.REPEATER else Screen.REPEATERS
    }

    override fun refreshHealth() = work {
        val c = companion ?: throw Exception(tr("Няма връзка с companion-а.", "Not connected to the companion."))
        val kind = healthKind
        val dev = healthKey(kind)
        healthRecords = withContext(Dispatchers.IO) { healthStore.records(dev) }
        val warnings = ArrayList<HealthWarning>()
        var companionNoHistory = false
        if (kind == DeviceKind.REPEATER) {
            val r = repeater ?: return@work
            if (!RepeaterBackup.supported(c)) {
                canReadRepeater = false
            } else {
                canReadRepeater = true
                working = Texts.app("working_selftest")
                val line = try {
                    val l = RepeaterBackup.ask(c, r, SelfTest.COMMAND)?.removePrefix("> ")?.trim()
                    SelfTest.parse(l ?: "")?.let {
                        readBattery(r, hasGauge = "day" in it.values)
                        working = Texts.app("working_bootloader")
                        bootloaderInfo = try {
                            RepeaterBackup.ask(c, r, BootloaderInfo.COMMAND)?.let { b -> BootloaderInfo.parse(b) }
                        } catch (e: CancellationException) {
                            throw e
                        } catch (_: Exception) {
                            null
                        }
                    }
                    l
                } finally {
                    withContext(NonCancellable) { runCatching { c.captureCli(0) } }
                }
                val t = line?.let { SelfTest.parse(it) }
                if (line == null) throw Exception(Texts.app("health_no_answer"))
                if (t == null) {
                    selfTestMissing = true
                } else {
                    val before = healthRecords.lastOrNull()?.let { SelfTest.parse(it.line) }
                    healthRecords = withContext(Dispatchers.IO) {
                        healthStore.add(dev, line)
                        healthStore.records(dev)
                    }
                    selfTest = t
                    warnings.addAll(HealthCheck.warnings(t, before))
                }
            }
        } else {
            bootloaderInfo = try {
                BootloaderInfo.parse(c.cli(BootloaderInfo.COMMAND))
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) {
                null
            }
            companionNoHistory = c.hasHistory() == false
        }
        healthWarnings = warnings.toList()
        historyCache.clear()
        failedHistoryKeys.clear()
        queuedHistoryKeys.clear()
        loadingHistoryKey = null
        healthGeneration++
        historyMissing = selfTestMissing || companionNoHistory
    }

    /** `battsave` and `battery capacity`, with the console capture already on. */
    private suspend fun readBattery(r: Contact, hasGauge: Boolean) {
        val c = companion ?: return
        working = Texts.app("working_battery")
        val b = RepeaterBackup.ask(c, r, BattSave.COMMAND)?.let { BattSave.parse(it) }
        battSave = b
        battCapacity = if (hasGauge) RepeaterBackup.ask(c, r, BattCapacity.COMMAND)?.let { BattCapacity.parse(it) } else null
        battGauge = battCapacity != null
        if (battGauge || (b?.off ?: 0) > 0) battChecked = true
    }

    private fun battCommands(vararg commands: String, capacity: Int? = null) = work {
        val c = companion ?: return@work
        val r = repeater ?: return@work
        try {
            for (cmd in commands) {
                working = cmd
                val reply = RepeaterBackup.ask(c, r, cmd)?.removePrefix("> ")?.trim()
                    ?: throw Exception(Texts.app("health_no_answer"))
                if (!reply.startsWith("OK")) throw Exception(reply)
            }
            if (capacity != null) {
                battCapacity = BattCapacity(capacity, learnt = false)
            } else {
                working = Texts.app("working_battery")
                RepeaterBackup.ask(c, r, BattSave.COMMAND)?.let { BattSave.parse(it) }?.let { battSave = it }
            }
        } finally {
            withContext(NonCancellable) { runCatching { c.captureCli(0) } }
        }
        message = Texts.app("batt_saved")
    }

    override fun applyBattSave() {
        val set = BattSave.command(BattSave.recommended(battChecked))
        if (battSave?.enabled == true) battCommands(set) else battCommands(set, "${BattSave.COMMAND} on")
    }
    override fun setBattSave(on: Boolean) = battCommands("${BattSave.COMMAND} ${if (on) "on" else "off"}")
    override fun setBattCapacity(mah: Int) = battCommands("${BattCapacity.COMMAND} $mah", capacity = mah)

    override fun loadHistoryField(ring: Int, field: Int) {
        val key = ring to field
        if (historyMissing || historyCache.containsKey(key) || loadingHistoryKey == key || key in failedHistoryKeys) return
        if (busy && loadingHistoryKey == null) return
        if (key !in queuedHistoryKeys) queuedHistoryKeys.add(key)
        if (!busy) drainHistoryQueue()
    }

    /** The clock of the page's device (older samples have no real times until it is set). */
    override fun syncHistoryClock() = work {
        val c = companion ?: throw Exception(tr("Няма връзка с companion-а.", "Not connected to the companion."))
        working = Texts.app("qa_clock_sync")
        val now = System.currentTimeMillis() / 1000
        if (healthKind == DeviceKind.COMPANION) {
            try {
                c.setDeviceTime(now)
                message = Texts.app("history_clock_set")
            } catch (e: CompanionError) {
                // its own refusal: a time behind its clock (already set)
                if (e.errCode == null || e is TxOffError) throw e
                message = Texts.app("qa_clock_already_ahead")
            }
            return@work
        }
        val r = repeater ?: return@work
        if (!RepeaterBackup.supported(c)) {
            c.sendRemoteCli(r, "time $now")
            message = Texts.app("qa_clock_sent") + " " + Texts.app("history_clock_set_unconfirmed")
            return@work
        }
        val reply = try {
            RepeaterBackup.ask(c, r, "time $now")?.trim()
        } finally {
            withContext(NonCancellable) { runCatching { c.captureCli(0) } }
        } ?: throw Exception(Texts.app("health_no_answer"))
        message = when {
            reply.contains("cannot go backwards", ignoreCase = true) -> Texts.app("qa_clock_already_ahead")
            reply.startsWith("OK", ignoreCase = true) -> Texts.app("history_clock_set")
            else -> throw Exception(reply)
        }
    }

    override fun setHistoryRing(ring: Int, openFields: Collection<Int>) {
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
        working = Texts.app("working_history")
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
        if (HealthCheck.fasterDrain(day.values, week.values)) healthWarnings = healthWarnings + HealthWarning.FAST_DRAIN
    }

    private suspend fun loadSeries(ring: Int, field: Int): HistorySeries? {
        historyCache[ring to field]?.let { return it }
        val c = companion ?: return null
        val kind = healthKind
        val s = HistorySeries.load(ring, field) { start, max ->
            when (kind) {
                DeviceKind.COMPANION -> c.history(HistorySeries.args(ring, field, start, max))
                DeviceKind.REPEATER -> {
                    val r = repeater ?: return@load null
                    var reply: ByteArray? = null
                    for (attempt in 1..2) {   // a piece lost on the air is asked for once more
                        val tag = c.sendRequest(r, HistorySeries.request(ring, field, start, max))
                        reply = c.awaitResponse(tag, 12_000)
                        if (reply != null) break
                    }
                    reply
                }
            }
        } ?: return null
        historyCache[ring to field] = s
        return s
    }

    /** A chart as CSV, where the user picked. */
    fun exportCsv(series: HistorySeries, label: String, unit: String, to: File) = work {
        val csv = io.github.n3tk0.loraota.tools.TelemetryCsv.export(healthDeviceName, label, unit, series)
        withContext(Dispatchers.IO) { writeAtomic(to, csv.toByteArray(Charsets.UTF_8)) }
        message = Texts.app("health_csv_saved")
    }

    // ---- a queue: several repeaters updated one after another (the shared screen, as on the phone) ----

    private val queueStore = FileKeyValue(File(AppDirs.base, "queue.json"))
    override var queue by mutableStateOf(OtaQueueState.fromJson(queueStore.get("state")))
    override val queuePicked = mutableStateMapOf<String, Boolean>()
    override var queueRelease by mutableStateOf<String?>(null)
    override var queueCurrent by mutableStateOf<QueueEntry?>(null)
    override var queueAsk by mutableStateOf(false)
    override val companionStockSide: Boolean get() = companion != null && !companionOta

    private fun saveQueue() {
        val q = queue
        if (q == null) queueStore.remove("state", now = true) else queueStore.put("state", q.toJson(), now = true)
    }

    fun openQueue() {
        screen = Screen.QUEUE
        if (releases.isEmpty()) loadReleases()
    }

    override fun queueReleases() = OtaQueueState.releases(releases)
    override fun queueCandidates(): List<Contact> =
        OtaQueueState.order(repeaters.filter { savedPassword(it).isNotEmpty() }, { it.hops }, { it.name })
    override fun queueNoPassword(): List<Contact> = repeaters.filter { savedPassword(it).isEmpty() }.sortedBy { it.name.lowercase() }

    override fun startQueue() {
        queueAsk = false
        val rel = queueRelease ?: return
        val label = queueReleases().firstOrNull { it.first == rel }?.second ?: rel
        val picked = queueCandidates().filter { queuePicked[hex(it.publicKey)] == true }
        if (picked.isEmpty()) return
        queue = OtaQueueState(rel, label, picked.map { QueueEntry(hex(it.publicKey), it.name) })
        saveQueue()
        runQueue()
    }

    override fun retryQueue() {
        val q = queue ?: return
        q.retryFailed()
        queue = OtaQueueState(q.release, q.label, q.entries)
        saveQueue()
        runQueue()
    }

    override fun clearQueue() {
        queue = null
        saveQueue()
    }

    override fun runQueue() = work(tr("Опашката спря", "The queue stopped")) {
        val q = queue ?: return@work
        if (companion == null) throw Exception(tr("Няма връзка с companion-а.", "Not connected to the companion."))
        if (!companionOta) throw Exception(Texts.app("q_stock_companion"))
        if (releases.isEmpty()) loadReleases().join()
        PowerKeeper.awake {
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
                phase = null
            }
        }
        message = Texts.app("q_report", q.count(QueueResult.DONE), q.count(QueueResult.CURRENT),
            q.count(QueueResult.SKIPPED), q.count(QueueResult.FAILED))
        notify(Notice(tr("Опашката приключи", "The queue finished"), message!!, q.count(QueueResult.FAILED) > 0))
    }

    // ---- the rescue firmware (nRF52 repeaters without QSPI flash, our bootloader mcota3 or newer), as on the phone ----

    private class RescuePlan(val file: FirmwareFile, val data: ByteArray, val patch: ByteArray)

    private suspend fun prepareRescue(f: FirmwareFile): RescuePlan {
        val data = withContext(Dispatchers.IO) { Releases.downloadRescue(f, AppDirs.cache) }
        return RescuePlan(f, data, withContext(Dispatchers.Default) { DeltaGenerator.create(ByteArray(0), data) })
    }

    /** Sends the rescue firmware (to its own place, the repeater runs on); returns the repeater's INFO after. */
    private suspend fun installRescue(r: Contact, plan: RescuePlan): OtaProtocol.Info {
        addLog("rescue firmware first: ${plan.file.rescue} (${plan.data.size} B, ${plan.patch.size} B on air)")
        return session(r).run(ByteArray(0), plan.data, plan.patch, rescue = true)
    }

    /**
     * A plan to replace the rescue firmware on the repeater when it differs from the release's one or is damaged
     * (`rescue info` over the CLI, charged to the LoRa airtime budget); any failure leaves the old one alone.
     */
    private suspend fun rescueRefreshPlan(r: Contact, all: List<FirmwareFile>, i: OtaProtocol.Info, env: String?, newSha: String?): RescuePlan? {
        val c = companion ?: return null
        val rf = RescueCheck.file(all, i, env, newSha, refresh = true) ?: return null
        val data = try {
            withContext(Dispatchers.IO) { Releases.downloadRescue(rf, AppDirs.cache) }
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            addLog("rescue firmware check skipped: ${e.message ?: e}")
            return null
        }
        val secs = requestAirtime(r)
        if (!fitsLoRaBudget(secs)) {
            addLog("rescue firmware check skipped: LoRa airtime budget")
            return null
        }
        var txOff = false
        val raw = try {
            RepeaterBackup.ask(c, r, "rescue info")
        } catch (e: CancellationException) {
            throw e
        } catch (e: TxOffError) {
            txOff = true
            null
        } catch (e: Exception) {
            null
        } finally {
            if (!txOff) chargeLoRaBudget(secs)
            withContext(NonCancellable) { runCatching { c.captureCli(0) } }
        }
        if (!RescueCheck.needsRefresh(RescueCheck.parse(raw), RescueCheck.isNotInstalled(raw), data)) return null
        addLog("rescue firmware on the repeater differs from ${rf.rescue}: replacing it")
        return RescuePlan(rf, data, withContext(Dispatchers.Default) { DeltaGenerator.create(ByteArray(0), data) })
    }

    // ---- airtime of single requests (the limit the OTA session keeps) ----

    private fun duty() = if (ignoreAirLimit) 1.0 else 0.1

    /** Airtime in seconds of one CLI/binary request and its reply to [r]. */
    private fun requestAirtime(r: Contact): Double {
        val main = companion?.mainRadio() ?: SideRadio.DEFAULT
        return main.airtime(64 + (r.outPath?.size ?: 0)) + main.airtime(64)
    }

    private fun fitsLoRaBudget(secs: Double): Boolean {
        budget.duty = duty()
        return ignoreAirLimit || LinkTrace.fitsBudget(budget, secs)
    }

    private fun chargeLoRaBudget(secs: Double) {
        budget.duty = duty()
        budget.add(secs)
    }

    // ---- diagnose: the device's own test run; the run and the card are the phone's (:ui) ----

    override val diagScope: CoroutineScope get() = scope
    override val diagStore = DiagStore(AppDirs.base)
    val diag = DiagController(this)
    private var phoneTest by mutableStateOf(DiagPhone(DiagPhoneState.NONE, null, null))
    private var phoneTestKey by mutableStateOf("")

    override val diagPhone: DiagPhone?
        get() = repeaterKey?.let { if (it == phoneTestKey) phoneTest else DiagPhone(DiagPhoneState.NONE, null, null) }

    /** 'Check direct': a one-hop trace whatever the route says, to see if the repeater hears us straight. */
    override fun diagPhoneTest() = work {
        val c = companion ?: return@work
        val r = repeater ?: return@work
        working = Texts.app("working_link")
        val plan = LinkTrace.plan(r.publicKey, 0, null, 1, c.traceHashSize()) ?: return@work
        val secs = (c.mainRadio() ?: SideRadio.DEFAULT).airtime(LinkTrace.packetBytes(plan.path.size))
        if (!fitsLoRaBudget(secs)) return@work
        val before = diagPhone ?: return@work
        phoneTestKey = hex(r.publicKey)
        phoneTest = DiagPhone(DiagPhoneState.MEASURING, null, null)
        try {
            val data = c.tracePath(plan.path, plan.hashSize)
            chargeLoRaBudget(secs)
            val route = data?.let { LinkTrace.route(it, plan) }
            phoneTest = if (route == null) DiagPhone(DiagPhoneState.NO_REPLY, null, null)
            else DiagPhone(DiagPhoneState.OK, route.weakestOut, route.weakestIn)
            refreshSideOptions()
        } finally {
            if (phoneTest.state == DiagPhoneState.MEASURING) phoneTest = before   // stopped or failed
        }
    }

    override fun diagDeviceKey(kind: DeviceKind) = healthKey(kind)
    override fun diagText(name: String, vararg args: Any) = Texts.app(name, *args)
    override fun diagAgo(ms: Long): String {
        val age = (System.currentTimeMillis() - ms).coerceAtLeast(0L)
        return when {
            age < 60_000L -> Texts.app("ago_just_now")
            age < 3_600_000L -> Texts.app("ago_mins", (age / 60_000L).toInt())
            age < 86_400_000L -> Texts.app("ago_hours", (age / 3_600_000L).toInt())
            else -> Texts.app("ago_days", (age / 86_400_000L).toInt())
        }
    }

    override suspend fun diagCanRead(): Boolean {
        val c = companion ?: return false
        if (canReadRepeater == null) canReadRepeater = runCatching { RepeaterBackup.supported(c) }.getOrDefault(false)
        return canReadRepeater != false
    }

    override suspend fun diagLoadSeries(ring: Int, field: Int) = loadSeries(ring, field)
    override fun diagStoreFailed(e: Throwable) = addLog("diagnose result not saved: ${e.message ?: e}")

    /** One console command of the diagnose card: the companion answers at once, a repeater over the air. */
    override suspend fun diagExchange(kind: DeviceKind, cmd: String, gate: Boolean): String? {
        val c = companion ?: return null
        if (kind == DeviceKind.COMPANION && cmd == DiagRules.CMD_CLOCK) {
            // the companion's console has no `clock sync`: its clock is set by its own command
            return try {
                c.setDeviceTime(System.currentTimeMillis() / 1000L)
                "OK - clock set"
            } catch (e: CompanionError) {
                if (e.errCode == null || e is TxOffError) throw e
                "Err - cannot go backwards"
            }
        }
        if (kind == DeviceKind.COMPANION) return c.cli(cmd).removePrefix("> ").trim()
        val r = repeater ?: return null
        val sent = if (cmd == DiagRules.CMD_CLOCK) "time ${System.currentTimeMillis() / 1000L}" else cmd
        val secs = requestAirtime(r)
        if (gate && !fitsLoRaBudget(secs)) throw DiagBudgetException()
        var txOff = false
        try {
            return RepeaterBackup.ask(c, r, sent)?.removePrefix("> ")?.trim()
        } catch (e: TxOffError) {
            txOff = true
            throw e
        } finally {
            if (!txOff) chargeLoRaBudget(secs)
            withContext(NonCancellable) { runCatching { c.captureCli(0) } }
        }
    }

    /** One repeater: log in, check, back up, update (with the rescue firmware first, as the phone). */
    private suspend fun queueOne(q: OtaQueueState, e: QueueEntry): Pair<QueueResult, String> {
        val c = companion ?: throw Exception(tr("Няма връзка с companion-а.", "Not connected to the companion."))
        val r0 = repeaters.firstOrNull { hex(it.publicKey) == e.key } ?: return QueueResult.SKIPPED to Texts.app("q_not_found")
        val pw = savedPassword(r0).ifEmpty { return QueueResult.SKIPPED to Texts.app("q_no_password") }
        repeater = r0
        info = null
        sent = 0
        total = 0
        log.clear()
        val r = try {
            working = Texts.app("working_login")
            c.resetPath(r0)
            if (!c.login(r0, pw)) throw Exception(Texts.app("msg_not_admin"))
            delay(4_000)   // the companion sends its route back to the repeater
            c.contact(r0.publicKey) ?: r0
        } catch (x: CancellationException) {
            throw x
        } catch (x: NoAnswerError) {
            return QueueResult.FAILED to (x.message ?: x.toString())
        } catch (x: CompanionError) {
            throw x
        } catch (x: Exception) {
            return QueueResult.FAILED to (x.message ?: x.toString())
        }
        repeater = r
        try {
            if (r.hops != 0) return QueueResult.SKIPPED to Texts.app("q_not_direct")
            status = runCatching {
                val tag = c.sendRequest(r, RepeaterStatus.request())
                c.awaitResponse(tag, 12_000)?.let { RepeaterStatus.parse(it) }
            }.getOrNull()
            updateSideOptions()
            working = Texts.app("working_ota")
            val i = try {
                session(r).info(15_000, 2)
            } catch (x: OtaFailed) {
                return QueueResult.SKIPPED to Texts.app("q_no_ota")
            }
            info = i
            updateSideOptions()
            if (!i.enabled) return QueueResult.SKIPPED to Texts.app("q_ota_off")
            val sha = hex(i.imageSha)
            val running = (releases + withContext(Dispatchers.IO) { Releases.olderCached(repo, AppDirs.cache) })
                .firstOrNull { it.sha256 == sha }
                ?: (runCatching { withContext(Dispatchers.IO) { Releases.findOlder(repo, sha, AppDirs.cache) } }
                    .getOrNull() as? Releases.SearchResult.Found)?.file
                ?: return QueueResult.SKIPPED to Texts.app("q_unknown_firmware")
            val target = OtaQueueState.target(releases, q.release, running)
                ?: return QueueResult.SKIPPED to Texts.app("q_no_file", running.env)
            if (target.sha256 == running.sha256) return QueueResult.CURRENT to running.label
            working = tr("Свалям ${target.file}...", "Downloading ${target.file}...")
            val old = withContext(Dispatchers.IO) { Releases.download(running, AppDirs.cache) }
            val new = withContext(Dispatchers.IO) { Releases.download(target, AppDirs.cache) }
            if (!i.fits(new.size)) return QueueResult.SKIPPED to Texts.app("msg_too_big")
            // a power cut while it copies in place needs a visit: only one at a time, by hand
            if (i.inPlace(new.size)) return QueueResult.SKIPPED to Texts.app("q_in_place")
            oldImage = Img(running.file, old, running.env)
            newImage = Img(target.file, new, target.env)
            val all = releases + running
            working = tr("Изчислявам делтата...", "Computing the delta...")
            val p = withContext(Dispatchers.Default) { DeltaGenerator.create(old, new) }
            val noBackup = backupRepeater(r)
            val after = try {
                try {
                    val f = RescueCheck.file(all, i, target.env, target.sha256)
                    val plan = if (f != null) prepareRescue(f) else rescueRefreshPlan(r, all, i, target.env, target.sha256)
                    if (plan != null) info = installRescue(r, plan)
                } catch (x: CancellationException) {
                    throw x
                } catch (x: CompanionError) {
                    throw x
                } catch (x: OtaFailed) {
                    // stopped half way (link lost, low battery...): the repeater is paused with a part of the rescue
                    // image, so no new BEGIN for the update now; it is resumed like any paused update
                    if (x.resumable) throw x
                    addLog(Texts.app("rescue_skipped_log", Texts.txt(x.res, x.args)))
                } catch (x: Exception) {
                    // no one to ask: the update goes on without the rescue firmware, and the log says so
                    addLog(Texts.app("rescue_skipped_log", x.message ?: x.toString()))
                }
                session(r).run(old, new, p, false)
            } catch (x: OtaFailed) {
                val why = Texts.txt(x.res, x.args)
                return QueueResult.FAILED to if (x.resumable) Texts.app("q_failed_resumable", why) else why
            } finally {
                phase = null
            }
            val ident = after.ident.replace('|', ' ').ifEmpty { target.label }
            return QueueResult.DONE to (if (noBackup != null) "$ident · $noBackup" else ident)
        } catch (x: CancellationException) {
            throw x
        } catch (x: CompanionError) {
            throw x   // the companion is gone: the queue stops here and goes on later
        } catch (x: Exception) {
            return QueueResult.FAILED to (x.message ?: x.toString())
        } finally {
            oldImage = null
            newImage = null
        }
    }

    // ---- settings profiles: one applied to several repeaters, one after another (as on the phone) ----

    private val profileStore = FileKeyValue(File(AppDirs.base, "config_profiles.json"))
    override val configProfiles = mutableStateListOf<ConfigProfile>().apply { addAll(ConfigProfileLogic.fromJson(profileStore.get("items"))) }
    override var profileBatchProfile by mutableStateOf<ConfigProfile?>(null)
    override val profileBatchPicked = mutableStateMapOf<String, Boolean>()
    override var profileBatchAsk by mutableStateOf(false)
    override var profileBatch by mutableStateOf<ProfileBatchState?>(null)
        private set
    override var profileBatchCurrent by mutableStateOf<BatchEntry?>(null)
        private set
    override val batchWorking get() = working.orEmpty()

    private fun saveProfiles() = profileStore.put("items", ConfigProfileLogic.toJson(configProfiles), now = true)

    /** A profile from the settings of a saved backup (without name, GPS and passwords). */
    fun saveBackupAsProfile(name: String, b: Backup) {
        val map = b.items.filter { it.group == BackupItem.GROUP_SETTING }.associate { it.id to it.value }
        if (!ConfigProfileLogic.upsert(configProfiles, name, map)) return
        saveProfiles()
        profileBatchProfile = configProfiles.firstOrNull { it.name.equals(name.trim(), ignoreCase = true) }
        message = Texts.app("profile_saved", name.trim())
    }

    fun deleteProfile(name: String) {
        if (!configProfiles.removeAll { it.name == name }) return
        saveProfiles()
        if (profileBatchProfile?.name == name) profileBatchProfile = configProfiles.firstOrNull()
    }

    fun openProfiles() {
        screen = Screen.PROFILES
        if (busy) return
        if (profileBatch?.finished != false) profileBatch = null
        pickProfileBatch(profileBatchProfile)
    }

    private fun pickProfileBatch(profile: ConfigProfile?) {
        profileBatchProfile = profile ?: configProfiles.firstOrNull()
        profileBatchAsk = false
        // only the ones next to us ticked at first
        profileBatchPicked.clear()
        for (c in repeaters) if (savedPassword(c).isNotEmpty()) profileBatchPicked[hex(c.publicKey)] = c.hops == 0
    }

    override fun profileBatchCandidates(): List<Contact> = queueCandidates()
    override fun profileBatchNoPassword(): List<String> = repeaters.filter { savedPassword(it).isEmpty() }.map { it.name }

    override fun newProfileBatch() {
        if (busy) return
        profileBatch = null
        pickProfileBatch(profileBatchProfile)
    }

    override fun startProfileBatch() {
        profileBatchAsk = false
        if (busy || companion == null) return
        val p = profileBatchProfile ?: return
        val picked = profileBatchCandidates().filter { profileBatchPicked[hex(it.publicKey)] == true }
        if (picked.isEmpty()) return
        profileBatch = ProfileBatchState(p.name, picked.map { BatchEntry(hex(it.publicKey), it.name) })
        runProfileBatch()
    }

    /** The ones that failed or were left (stopped) go once more. */
    override fun retryProfileBatch() {
        if (busy || companion == null) return
        val b = profileBatch ?: return
        b.retryFailed()
        profileBatch = b.refreshed()
        runProfileBatch()
    }

    private fun runProfileBatch() = work {
        val b0 = profileBatch ?: return@work
        val c = companion ?: throw Exception(tr("Няма връзка с companion-а.", "Not connected to the companion."))
        val profile = configProfiles.firstOrNull { it.name == b0.profileName }
            ?: throw Exception(Texts.app("pbatch_profile_gone", b0.profileName))
        if (canReadRepeater == null) canReadRepeater = runCatching { RepeaterBackup.supported(c) }.getOrDefault(false)
        if (canReadRepeater != true) throw Exception(Texts.app("health_no_capture"))
        // the repeater logged in to (if any) is the user's: it is put back after the batch
        val prevRepeater = repeater
        val prevInfo = info
        val prevOtaChecked = otaChecked
        PowerKeeper.awake {
            try {
                while (true) {
                    val e = b0.next ?: break
                    profileBatchCurrent = e
                    working = e.name
                    try {
                        profileApplyOne(c, profile, e)   // a Stop leaves e pending: nothing half-done is recorded
                    } finally {
                        profileBatch = b0.refreshed()
                    }
                }
            } finally {
                profileBatchCurrent = null
                repeater = prevRepeater
                info = prevInfo
                otaChecked = prevOtaChecked
            }
        }
        val report = Texts.app("pbatch_report", b0.count(BatchResult.APPLIED), b0.count(BatchResult.UNCHANGED),
            b0.count(BatchResult.SKIPPED), b0.count(BatchResult.FAILED))
        if (b0.count(BatchResult.FAILED) > 0) error = report else message = report
    }

    /** One repeater: log in, back up, read what it has now, write only what the profile changes. */
    private suspend fun profileApplyOne(c: CompanionRadio, profile: ConfigProfile, e: BatchEntry) {
        fun finish(r: BatchResult, note: String, keys: Int = 0) {
            e.result = r
            e.note = note
            e.keys = keys
        }
        val contact = repeaters.firstOrNull { hex(it.publicKey) == e.key } ?: return finish(BatchResult.SKIPPED, Texts.app("q_not_found"))
        val pw = savedPassword(contact).ifEmpty { return finish(BatchResult.SKIPPED, Texts.app("q_no_password")) }
        repeater = contact
        info = null
        otaChecked = true
        val r = try {
            signIn(c, contact, pw)
        } catch (x: CancellationException) {
            throw x
        } catch (x: NoAnswerError) {
            return finish(BatchResult.FAILED, x.message ?: x.toString())
        } catch (x: CompanionError) {
            throw x
        } catch (x: Exception) {
            return finish(BatchResult.FAILED, x.message ?: x.toString())
        }
        repeater = r
        try {
            // the automatic backup first; it is also what the repeater has now
            val backup = try {
                makeRepeaterBackup(c, r, withOta = false)
            } catch (x: CancellationException) {
                throw x
            } catch (x: CompanionError) {
                throw x
            } catch (x: Exception) {
                return finish(BatchResult.FAILED, Texts.app("warn_no_backup", x.message ?: ""))
            }
            val current = backup.items.filter { it.group == BackupItem.GROUP_SETTING && it.id != RepeaterBackup.PASSWORD }
                .associate { it.id to it.value }
            val plan = ProfilePlanner.plan(profile.settings, current)
            val skippedNote = buildList {
                if (plan.invalid.isNotEmpty()) add(Texts.app("pbatch_invalid", plan.invalid.joinToString(", ") { it.first }))
                if (plan.unsupported.isNotEmpty()) add(Texts.app("pbatch_unsupported", plan.unsupported.size))
            }.joinToString(" · ")
            if (plan.changes.isEmpty()) {
                return finish(if (plan.invalid.isNotEmpty()) BatchResult.FAILED else BatchResult.UNCHANGED, skippedNote)
            }
            val items = plan.changes.map { (k, v) -> BackupItem(BackupItem.GROUP_SETTING, k, k, v) }
            val res = try {
                RepeaterBackup.apply(c, r, items) { i, n -> working = "${e.name}: ${Texts.app("working_save_settings")} ($i/$n)" }
            } finally {
                withContext(NonCancellable) { runCatching { c.captureCli(0) } }
            }
            if (res.failed.isNotEmpty()) {
                val first = res.failed.first()
                finish(BatchResult.FAILED, Texts.app("rset_partial", res.done, res.failed.size,
                    "${first.first.id}: ${first.second.ifEmpty { Texts.app("health_no_answer") }}"), res.done)
            } else {
                val note = listOfNotNull(
                    Texts.app("pbatch_applied_keys", res.done, plan.changes.keys.joinToString(", ")),
                    if (ProfilePlanner.needsRestart(plan)) Texts.app("pbatch_restart") else null,
                    skippedNote.ifEmpty { null },
                ).joinToString(" · ")
                finish(BatchResult.APPLIED, note, res.done)
            }
        } catch (x: CancellationException) {
            throw x
        } catch (x: CompanionError) {
            throw x
        } catch (x: Exception) {
            finish(BatchResult.FAILED, x.message ?: x.toString())
        } finally {
            withContext(NonCancellable) { runCatching { restoreRoute(c, r) } }
        }
    }

    /** Admin login as the phone's: along a route set by hand (a locked one never floods), else by flood. */
    private suspend fun signIn(c: CompanionRadio, contact: Contact, password: String): Contact {
        working = Texts.app("working_login")
        val saved = savedRoute(contact)
        if (saved != null) {
            var cur = c.contact(contact.publicKey) ?: contact
            if (saved.locked && ManualRoutes.differs(cur.frame, saved)) cur = applyRouteNow(cur, saved)
            if (!ManualRoutes.differs(cur.frame, saved)) {
                try {
                    if (!c.login(cur, password)) throw Exception(Texts.app("msg_not_admin"))
                    val now = c.contact(cur.publicKey) ?: cur
                    return if (saved.locked && ManualRoutes.differs(now.frame, saved)) applyRouteNow(now, saved) else now
                } catch (e: NoAnswerError) {
                    if (saved.locked) throw Exception(Texts.app("route_locked_no_answer"))
                }
            }
        }
        c.resetPath(contact)
        return try {
            if (!c.login(contact, password)) throw Exception(Texts.app("msg_not_admin"))
            delay(4_000)   // the companion sends its route back to the repeater
            c.contact(contact.publicKey) ?: contact
        } catch (e: Exception) {
            withContext(NonCancellable) { runCatching { restoreRoute(c, contact) } }
            throw e
        }
    }

    /** The path [contact] had before, but a locked path stays. */
    private suspend fun restoreRoute(c: CompanionRadio, contact: Contact) {
        val locked = savedRoute(contact)?.takeIf { it.locked }
        if (locked != null && contact.frame.size >= 100) c.addContact(ManualRoutes.applyTo(contact.frame, locked)) else c.restorePath(contact)
    }

    // ---- the repeater's packet filter and mailbox cards (shared, as on the phone) ----

    /** What was read, and of which repeater: a queue or a batch moving on to another one must not show it. */
    private data class FilterState(
        val key: String, val config: FilterConfig = FilterConfig(), val unsupported: Boolean = false,
        val statsStatus: String? = null, val statsAir: String? = null, val loaded: Boolean = false,
    )
    private data class MailboxState(
        val key: String, val status: MailboxStatus? = null, val owners: List<MailboxOwner> = emptyList(), val unsupported: Boolean = false,
    )

    private var filterState by mutableStateOf<FilterState?>(null)
    private var mailboxState by mutableStateOf<MailboxState?>(null)
    private val filterNow get() = filterState?.takeIf { it.key == repeaterKey }
    private val mailboxNow get() = mailboxState?.takeIf { it.key == repeaterKey }

    override val filterConfig get() = filterNow?.config ?: FilterConfig()
    override val filterLoaded get() = filterNow?.loaded == true
    override val filterUnsupported get() = filterNow?.unsupported == true
    override val filterStatsStatus get() = filterNow?.statsStatus
    override val filterStatsAir get() = filterNow?.statsAir

    /** Runs [block] with one-command asks to the repeater, the console capture switched off after it. */
    private suspend fun repeaterConsole(probe: Boolean, block: suspend (Contact, suspend (String) -> String?) -> Unit) {
        val c = companion ?: return
        val r = repeater ?: return
        if (probe && canReadRepeater == null) canReadRepeater = runCatching { RepeaterBackup.supported(c) }.getOrDefault(false)
        if (canReadRepeater != true) throw Exception(Texts.app("health_no_capture"))
        try {
            block(r) { RepeaterBackup.ask(c, r, it) }
        } finally {
            withContext(NonCancellable) { runCatching { c.captureCli(0) } }
        }
    }

    override fun loadFilter() = work {
        repeaterConsole(probe = true) { r, ask ->
            val key = hex(r.publicKey)
            when (val res = RepeaterFilter.load({ i, n -> working = "${Texts.app("filter_working_read")} ($i/$n)" }, ask)) {
                is RepeaterFilter.Load.Read -> {
                    filterState = (filterNow ?: FilterState(key)).copy(config = res.config, unsupported = false, loaded = true)
                    message = Texts.app("filter_loaded")
                }
                RepeaterFilter.Load.NoAnswer -> throw Exception(Texts.app("health_no_answer"))
                RepeaterFilter.Load.Unsupported -> filterState = FilterState(key, unsupported = true, loaded = true)
            }
        }
    }

    override fun filterCommand(cmd: String, refresh: List<String>) = work {
        repeaterConsole(probe = false) { _, ask ->
            working = cmd
            val reply = ask(cmd) ?: throw Exception(Texts.app("health_no_answer"))
            val state = filterNow ?: return@repeaterConsole
            if (!RepeaterFilter.isOk(reply)) {
                if (RepeaterFilter.isUnsupported(reply)) filterState = state.copy(unsupported = true)
                error = Texts.app("filter_failed", RepeaterFilter.errorText(reply))
                return@repeaterConsole
            }
            val cfg = RepeaterFilter.reread(state.config, refresh, { working = it }, ask)
            filterState = state.copy(config = cfg)
            message = Texts.app("filter_saved")
        }
    }

    override fun loadFilterStats() = work {
        repeaterConsole(probe = false) { _, ask ->
            working = RepeaterFilter.STATUS
            val status = ask(RepeaterFilter.STATUS) ?: throw Exception(Texts.app("health_no_answer"))
            working = RepeaterFilter.STATS_AIR
            val air = ask(RepeaterFilter.STATS_AIR)
            filterState = filterNow?.copy(
                statsStatus = RepeaterFilter.clean(status).ifEmpty { status.trim() },
                statsAir = air?.let { RepeaterFilter.clean(it).ifEmpty { it.trim() } },
            )
        }
    }

    private val mailboxStore = FileKeyValue(File(AppDirs.base, "mailbox_owners.json"))
    /** Every repeater's recipients from its last read, by key (hex): the ✉ marks in the repeater list. */
    var mailboxSummaries by mutableStateOf<Map<String, MailboxSummary>>(
        mailboxStore.keys().mapNotNull { k -> RepeaterMailbox.fromJson(mailboxStore.get(k))?.let { k to it } }.toMap())
        private set
    private var contactNames by mutableStateOf<Map<String, String>>(emptyMap())
    override val peopleContacts = mutableStateListOf<Pair<String, String>>()

    override val mailboxStatus get() = mailboxNow?.status
    override val mailboxLoaded get() = mailboxNow != null
    override val mailboxUnsupported get() = mailboxNow?.unsupported == true
    override val selfKeyHex get() = healthKey(DeviceKind.COMPANION)
    override val mailboxRecipients get() = RepeaterMailbox.recipients(mailboxNow?.owners.orEmpty(), contactNames, selfKeyHex)
    override val mailboxDirect get() = repeater?.hops == 0
    override fun isMailboxOwner(keyHex: String) = RepeaterMailbox.isOwner(mailboxNow?.owners.orEmpty(), keyHex)

    private fun keepSummary(key: String, s: MailboxSummary?) {
        if (s == null || (!s.enabled && s.recipients.isEmpty())) {
            mailboxStore.remove(key)
            mailboxSummaries = mailboxSummaries - key
        } else {
            mailboxStore.put(key, RepeaterMailbox.toJson(s))
            mailboxSummaries = mailboxSummaries + (key to s)
        }
    }

    /** The mailbox into the card; false: the firmware has none. Remembers the recipients on the computer. */
    private suspend fun readMailbox(r: Contact, ask: suspend (String) -> String?): Boolean {
        val key = hex(r.publicKey)
        return when (val res = RepeaterMailbox.read({ working = it }, ask)) {
            RepeaterMailbox.Read.Unsupported -> {
                mailboxState = MailboxState(key, unsupported = true)
                keepSummary(key, null)   // flashed without a mailbox: no ✉ from an older read
                false
            }
            RepeaterMailbox.Read.NoAnswer -> throw Exception(Texts.app("health_no_answer"))
            is RepeaterMailbox.Read.BadReply -> throw Exception(Texts.app("mailbox_bad_reply", res.text))
            is RepeaterMailbox.Read.Ok -> {
                mailboxState = MailboxState(key, res.status, res.owners)
                keepSummary(key, MailboxSummary(res.status.enabled,
                    RepeaterMailbox.recipients(res.owners, contactNames, selfKeyHex), System.currentTimeMillis()))
                true
            }
        }
    }

    override fun loadMailbox() = work {
        repeaterConsole(probe = true) { r, ask -> if (readMailbox(r, ask)) message = Texts.app("mailbox_loaded") }
    }

    /** The commands in turn (stopping at the first that does not take), then the mailbox is read back. */
    override fun mailboxCommand(vararg cmds: String) = work {
        repeaterConsole(probe = false) { r, ask ->
            for (cmd in cmds) {
                working = cmd
                val reply = ask(cmd) ?: throw Exception(Texts.app("health_no_answer"))
                if (!RepeaterMailbox.isOk(reply)) {
                    if (RepeaterMailbox.isUnsupported(reply)) mailboxState = mailboxNow?.copy(unsupported = true)
                    error = Texts.app("mailbox_failed", RepeaterMailbox.errorText(reply))
                    runCatching { readMailbox(r, ask) }
                    return@repeaterConsole
                }
            }
            readMailbox(r, ask)
            message = Texts.app("mailbox_saved")
        }
    }

    // ---- Bluetooth DFU ----

    val dfuDevices = mutableStateListOf<BleAdvert>()
    var dfuTarget by mutableStateOf<BleAdvert?>(null)
    var dfuImage by mutableStateOf<DfuImage?>(null)
    var dfuSent by mutableStateOf(0)
    var dfuTotal by mutableStateOf(0)
    var dfuPrn by mutableStateOf(settings.get("dfu.prn")?.toIntOrNull() ?: LegacyDfu.PRN)
    /** The companion itself is the target (it disconnects; its pairing is removed for the bootloader). */
    var dfuCompanion by mutableStateOf(false)
    /** How the DFU screen writes; kept for the next start. */
    var dfuWay by mutableStateOf(DfuWay.entries.firstOrNull { it.name == settings.get("dfu.way") } ?: DfuWay.BLUETOOTH)
        private set
    /** The .uf2 copy (Uf2Flash.kt) and the DFU over the USB serial port (UsbDfuFlash.kt). */
    val uf2 = Uf2State()
    val usbDfu = UsbDfuState()

    fun pickWay(w: DfuWay) {
        if (w == dfuWay) return
        dfuWay = w
        dfuSent = 0
        dfuTotal = 0
        settings.put("dfu.way", w.name)
    }

    fun openDfu() {
        if (screen != Screen.DFU && !busy) {
            dfuTarget = null
            dfuImage = null
            dfuCompanion = false
            dfuSent = 0
            dfuTotal = 0
        }
        screen = Screen.DFU
        if (releases.isEmpty()) loadReleases()
    }

    override fun loadReleases() = scope.launch {
        releases = runCatching { withContext(Dispatchers.IO) { Releases.list(repo, AppDirs.cache) } }.getOrNull()
            ?: withContext(Dispatchers.IO) { Releases.cached(repo, AppDirs.cache) }
    }

    fun setPrn(n: Int) {
        dfuPrn = n.coerceIn(1, 100)
        settings.put("dfu.prn", dfuPrn.toString())
    }

    fun scanDfu() = work { findDfuDevices() }

    internal suspend fun findDfuDevices() {
        dfuDevices.clear()
        working = tr("Търся устройства в DFU режим (8 s)...", "Looking for devices in DFU mode (8 s)...")
        val seen = LinkedHashMap<String, BleAdvert>()
        central.scan(8_000) { a -> if (LegacyDfu.isDfuAdvert(a)) synchronized(seen) { seen[a.address] = a } }
        dfuDevices.addAll(synchronized(seen) { seen.values.sortedByDescending { it.rssi } })
        if (dfuDevices.isEmpty()) error = tr("Няма устройство в DFU режим наблизо.", "No device in DFU mode near by.")
    }

    /** The logged-in repeater over LoRa: `start ota`, then it shows up over Bluetooth as <BOARD>_OTA. */
    fun startOtaOnRepeater() = work {
        val c = companion ?: return@work
        val r = repeater ?: return@work
        working = Texts.app("working_bootloader")
        val bl = try {
            RepeaterBackup.ask(c, r, BootloaderInfo.COMMAND)?.let { BootloaderInfo.parse(it) }
        } catch (e: CancellationException) {
            throw e
        } catch (_: Exception) {
            null
        } finally {
            withContext(NonCancellable) { runCatching { c.captureCli(0) } }
        }
        if (bl?.gdfu == true) throw Exception(Texts.app("err_flash_gdfu_repeater"))
        backupRepeater(r)?.let { addLog(it) }
        dfuDevices.clear()
        screen = Screen.DFU
        dfuWay = DfuWay.BLUETOOTH
        dfuCompanion = false
        for (attempt in 1..2) {
            working = Texts.app("working_start_ota")
            c.sendRemoteCli(r, "start ota")
            working = tr("Търся го по Bluetooth...", "Looking for it over Bluetooth...")
            val seen = LinkedHashMap<String, BleAdvert>()
            central.scan(if (attempt == 1) 12_000 else 15_000) { a -> if (LegacyDfu.isDfuAdvert(a)) synchronized(seen) { seen[a.address] = a } }
            dfuDevices.addAll(synchronized(seen) { seen.values.sortedByDescending { it.rssi } })
            if (dfuDevices.isNotEmpty()) break
        }
        val env = oldImage?.env
        dfuTarget = dfuDevices.firstOrNull { env != null && BoardCheck.fitsDfuName(env, it.name) == true } ?: dfuDevices.singleOrNull()
        if (dfuDevices.isEmpty()) error = tr("Repeater-ът не се показа по Bluetooth. Близо ли е до компютъра?",
            "The repeater did not show up over Bluetooth. Is it near the computer?")
    }

    fun chooseCompanionForDfu() {
        val addr = companionAddress.ifEmpty { lastCompanion ?: return }
        dfuCompanion = true
        dfuWay = DfuWay.BLUETOOTH
        dfuTarget = BleAdvert(addr, companionName.ifEmpty { addr }, 0)
        screen = Screen.DFU
        if (releases.isEmpty()) loadReleases()
    }

    /** Releases with a DFU .zip for [target] (by its DFU name or, for the companion, its model). */
    fun dfuCandidates(): List<FirmwareFile> {
        val t = dfuTarget ?: return emptyList()
        val list = releases.filter { it.hasDfu && it.dfuIsZip }
        val fit = if (dfuCompanion) list.filter { BoardCheck.fitsCompanion(it.env) && BoardCheck.matches(it.env, companionModel) != false }
        else list.filter { BoardCheck.role(it.env) != Role.COMPANION || BoardCheck.isBootloaderName(t.name) }
            .filter { BoardCheck.fitsDfuName(it.env, t.name) != false }
        return fit.sortedByDescending { it.publishedMillis }
    }

    fun pickDfuRelease(f: FirmwareFile) = work {
        working = tr("Свалям ${f.dfu}...", "Downloading ${f.dfu}...")
        dfuImage = DfuImage(f.dfu, withContext(Dispatchers.IO) { Releases.downloadDfu(f, AppDirs.cache) }, f.env)
    }

    fun pickDfuFile(f: File) = work {
        val data = withContext(Dispatchers.IO) { f.readBytes() }
        val zip = when {
            PickedImage.isZip(data) -> data
            PickedImage.isUf2(data) -> Uf2.toDfuZip(data)
            else -> throw Exception(tr("Нужен е DFU .zip или .uf2.", "A DFU .zip or a .uf2 is needed."))
        }
        DfuPackage.read(zip)   // says now when the .zip has neither an application nor a bootloader
        dfuImage = DfuImage(f.name, zip, null)
    }

    fun flashDfu() = work(tr("Bluetooth DFU: неуспешно", "Bluetooth DFU failed")) {
        val t = dfuTarget ?: return@work
        val img = dfuImage ?: return@work
        val pkg = DfuPackage.read(img.zip)
        log.clear()
        dfuSent = 0
        dfuTotal = pkg.bin.size
        val paired = dfuCompanion && runCatching { central.isPaired(t.address) }.getOrDefault(false)
        if (dfuCompanion && companion != null) {
            if (companionAddress.equals(t.address, true)) {
                leavingOnPurpose = true
                val l = link
                companion = null
                link = null
                companionOta = false
                canReadRepeater = null
                repeater = null
                repeaters.clear()
                // wait until Windows really dropped the link, then give the companion a moment before connecting again
                runCatching { l?.closeAndWait() }
                leavingOnPurpose = false
                delay(1_500)
            }
        }
        working = tr("Bluetooth DFU на ${t.name}...", "Bluetooth DFU of ${t.name}...")
        val bootAddr = PowerKeeper.awake {
            LegacyDfu(central, { addLog(it) }, { s, n -> dfuSent = s; dfuTotal = n }, dfuPrn).flash(t.address, pkg, paired)
        }
        if (pkg.isBootloader) {
            // single-bank bootloaders write the new bootloader over the app: the board then waits in DFU for firmware
            // keep the bootloader's address (may be address + 1) so the follow-up firmware flash connects right away
            if (!bootAddr.equals(t.address, true)) dfuTarget = t.copy(address = bootAddr)
            dfuImage = null
            dfuSent = 0
            dfuTotal = 0
        }
        message = if (pkg.isBootloader) tr("Готово: ${t.name} копира новия bootloader и се рестартира. Firmware-ът е изтрит: платката чака в DFU. Избери firmware сега и натисни Запиши.",
            "Done: ${t.name} copies the new bootloader and restarts. The firmware was erased: the board waits in DFU. Pick firmware now and press Flash.") else
            tr("Готово: ${t.name} стартира новия firmware.", "Done: ${t.name} starts the new firmware.") +
            if (dfuCompanion) tr(" Сдвоете companion-а отново при следващото свързване.", " Pair the companion again at the next connection.") else ""
        notify(Notice(tr("Bluetooth DFU: готово", "Bluetooth DFU done"), message!!, failed = false))
    }

    // ---- backups (with restore & diff) ----

    val backups = mutableStateListOf<Backup>()
    var restoreFrom by mutableStateOf<Backup?>(null)
        private set
    var restoreRows by mutableStateOf<List<DiffRow>>(emptyList())
        private set
    val restoreChecked = mutableStateMapOf<String, Boolean>()
    var pendingImportFile by mutableStateOf<File?>(null)

    /** Public key hex of the currently active device for [kind] (empty if not connected / not logged in). */
    fun backupDeviceKey(kind: DeviceKind): String = healthKey(kind)

    fun openBackups() {
        screen = Screen.BACKUPS
        reloadBackups()
    }

    fun reloadBackups() {
        backups.clear()
        backups.addAll(backupFiles.list())
    }

    fun backupNow() = work {
        val r = repeater ?: return@work
        backupRepeater(r)?.let { throw Exception(it) }
        reloadBackups()
        message = tr("Backup-ът е запазен.", "Backup saved.")
    }

    fun backupCompanionNow() = work {
        val c = companion ?: throw Exception(tr("Няма връзка с companion-а.", "Not connected to the companion."))
        working = Texts.app("working_backup_companion")
        val items = CompanionBackup.read(c)
        val priv = runCatching { c.privateKey() }.getOrNull()
        val devKey = backupDeviceKey(DeviceKind.COMPANION)
        val fw = listOf(companionModel, companionVersion).filter { it.isNotEmpty() }.joinToString(" ")
        val b = Backup(DeviceKind.COMPANION, devKey, companionName, System.currentTimeMillis(), false, fw, items, priv)
        withContext(Dispatchers.IO) { backupFiles.save(b) }
        reloadBackups()
        message = tr("Backup-ът на companion-а е запазен.", "Companion backup saved.")
    }

    /** Reads the connected device now and shows what differs from [b], all ticked except identity key. */
    fun startRestore(b: Backup) = work {
        val c = companion ?: throw Exception(tr("Няма връзка с companion-а.", "Not connected to the companion."))
        val now = when (b.kind) {
            DeviceKind.COMPANION -> {
                working = Texts.app("working_backup_companion")
                CompanionBackup.read(c)
            }
            DeviceKind.REPEATER -> {
                val r = repeater ?: throw Exception(tr("Влез в repeater, за да възстановиш неговия backup.", "Log in to a repeater to restore its backup."))
                if (!RepeaterBackup.supported(c)) throw Exception(Texts.app("backup_no_capture"))
                val items = RepeaterBackup.read(c, r, withOta = true, withFilter = b.items.any { RepeaterFilter.isBackupId(it.id) }) { i, n ->
                    working = Texts.app("working_backup_repeater", i, n)
                }.toMutableList()
                passwords.get(hex(r.publicKey))?.let {
                    items.add(BackupItem(BackupItem.GROUP_SETTING, RepeaterBackup.PASSWORD, RepeaterBackup.PASSWORD, it))
                }
                items
            }
        }
        val rows = BackupDiff.diff(b.items, now)
            .filter { it.item.group != BackupItem.GROUP_KEY || b.privateKey != null }
            .filter { it.item.id != RepeaterFilter.INCOMPLETE_ID }
        restoreChecked.clear()
        for (r in rows) restoreChecked[r.item.ref] = r.item.group != BackupItem.GROUP_KEY
        restoreRows = rows
        restoreFrom = b
        if (rows.isEmpty()) message = Texts.app("restore_same")
    }

    fun closeRestore() {
        restoreFrom = null
        restoreRows = emptyList()
        restoreChecked.clear()
    }

    fun applyRestore() = work {
        val c = companion ?: throw Exception(tr("Няма връзка с companion-а.", "Not connected to the companion."))
        val b = restoreFrom ?: return@work
        val items = restoreRows.map { it.item }.filter { restoreChecked[it.ref] == true }
        if (items.isEmpty()) return@work
        working = Texts.app("working_restore")
        val res: RestoreResult = when (b.kind) {
            DeviceKind.COMPANION -> {
                val r = CompanionBackup.apply(c, items, b.privateKey)
                runCatching {
                    c.start()
                    companionName = c.nodeName.ifEmpty { companionName }
                    loadRepeaters()
                }
                r
            }
            DeviceKind.REPEATER -> {
                val r = repeater ?: return@work
                val res = try {
                    RepeaterBackup.apply(c, r, items) { i, n ->
                        working = Texts.app("working_restore_repeater", i, n)
                    }
                } finally {
                    withContext(NonCancellable) { runCatching { c.captureCli(0) } }
                }
                items.firstOrNull { it.id == RepeaterBackup.PASSWORD && res.failed.none { f -> f.first.id == it.id } }
                    ?.let { passwords.put(hex(r.publicKey), it.value) }
                res
            }
        }
        closeRestore()
        reloadBackups()
        val restart = b.kind == DeviceKind.REPEATER && items.any { it.id in RepeaterBackup.NEEDS_RESTART } &&
            res.failed.none { it.first.id in RepeaterBackup.NEEDS_RESTART }
        val text = if (res.failed.isEmpty()) Texts.app("restore_done", res.done)
            else Texts.app("restore_partly", res.done, res.failed.joinToString(", ") { it.first.label.ifEmpty { it.first.id } })
        val full = if (restart) text + "\n" + Texts.app("restore_restart") else text
        if (res.failed.isNotEmpty()) error = full else message = full
    }

    fun exportBackup(b: Backup, to: File, password: String) = work {
        withContext(Dispatchers.IO) { writeAtomic(to, PasswordBox.export(b, password).toByteArray()) }
        message = tr("Записан: ${to.name}", "Saved: ${to.name}")
    }

    fun importBackup(from: File, password: String) = work {
        val b = withContext(Dispatchers.IO) { PasswordBox.import(from.readText(), password) }
        withContext(Dispatchers.IO) { backupFiles.save(b.with(b.privateKey, "")) }
        reloadBackups()
        message = tr("Внесен: ${b.deviceName}", "Imported: ${b.deviceName}")
    }

    fun pickImportFile(f: File) {
        if (runCatching { PasswordBox.needsPassword(f.readText()) }.getOrDefault(true)) pendingImportFile = f
        else importBackup(f, "")
    }

    fun deleteBackup(b: Backup) {
        backupFiles.delete(b)
        reloadBackups()
    }

    // ---- manual routes (same cards and lists as the Android app's RouteSheet) ----

    private val routeStore = ManualRoutes.Store(FileKeyValue(File(AppDirs.base, "manual_routes.json")))
    var savedRoutes by mutableStateOf(routeStore.keys().associateWith { routeStore.get(it)!! })
        private set
    var routeSheet by mutableStateOf<Contact?>(null)
        private set
    var routeResetAsk by mutableStateOf<Contact?>(null)
    var routeTrace by mutableStateOf<DesktopRouteTrace?>(null)
        private set
    var routeInputsStamp by mutableStateOf(0)
        private set
    private var routeDraftKey by mutableStateOf("")
    private var routeDraftNowHex by mutableStateOf("")
    private var routeDraftValue by mutableStateOf("")
    private var routeRefreshJob: Job? = null

    val routeHashSize: Int get() = companion?.traceHashSize() ?: 1

    fun savedRoute(c: Contact): ManualRoute? = savedRoutes[hex(c.publicKey)]
    fun isRouteLocked(c: Contact): Boolean = savedRoute(c)?.locked == true

    private fun saveRoute(c: Contact, r: ManualRoute?) {
        val key = hex(c.publicKey)
        if (r == null) routeStore.remove(key) else routeStore.put(key, r)
        savedRoutes = routeStore.keys().associateWith { routeStore.get(it)!! }
    }

    private fun patchContact(fresh: Contact) {
        val idx = repeaters.indexOfFirst { it.publicKey.contentEquals(fresh.publicKey) }
        if (idx >= 0) repeaters[idx] = fresh
        if (repeater?.publicKey?.contentEquals(fresh.publicKey) == true) repeater = fresh
        if (routeSheet?.publicKey?.contentEquals(fresh.publicKey) == true) routeSheet = fresh
        routeInputsStamp++
    }

    fun currentRouteDraft(key: String, nowHex: String, defaultText: String): String =
        if (routeDraftKey == key && routeDraftNowHex == nowHex) routeDraftValue else defaultText

    fun updateRouteDraft(key: String, nowHex: String, text: String) {
        routeDraftKey = key
        routeDraftNowHex = nowHex
        routeDraftValue = text
    }

    fun openRoute(c: Contact) {
        if (busy || companion == null) return
        routeRefreshJob?.cancel()
        routeTrace = null
        routeDraftKey = ""
        routeDraftNowHex = ""
        routeDraftValue = ""
        routeSheet = c
        val comp = companion ?: return
        routeRefreshJob = scope.launch {
            val fresh = try { comp.contact(c.publicKey) } catch (e: CancellationException) { throw e } catch (_: Exception) { null }
            if (isActive && fresh != null) patchContact(fresh)
        }
    }

    fun closeRoute() {
        routeRefreshJob?.cancel()
        routeSheet = null
        routeTrace = null
        routeResetAsk = null
        routeDraftKey = ""
        routeDraftNowHex = ""
        routeDraftValue = ""
    }

    private suspend fun applyRouteNow(c: Contact, route: ManualRoute): Contact {
        val comp = companion ?: throw Exception(tr("Няма връзка с companion-а.", "Not connected to the companion."))
        val cur = comp.contact(c.publicKey) ?: throw Exception(Texts.app("route_no_contact"))
        comp.addContact(ManualRoutes.applyTo(cur.frame, route))
        val fresh = comp.contact(c.publicKey) ?: throw Exception(Texts.app("route_not_applied"))
        if (ManualRoutes.differs(fresh.frame, route)) throw Exception(Texts.app("route_not_applied"))
        saveRoute(fresh, route)
        patchContact(fresh)
        return fresh
    }

    private suspend fun enforceLockedRoutes(comp: CompanionRadio, contacts: List<Contact>): List<Contact> {
        val locked = savedRoutes.filterValues { it.locked }
        if (locked.isEmpty()) return contacts
        return contacts.map { c ->
            val r = locked[hex(c.publicKey)]
            if (r == null || !c.isRepeater || c.frame.size < 100 || !ManualRoutes.differs(c.frame, r)) return@map c
            try {
                val f = ManualRoutes.applyTo(c.frame, r)
                comp.addContact(f)
                f[0] = 3
                Contact(f)
            } catch (e: CancellationException) {
                throw e
            } catch (_: Exception) {
                c
            }
        }
    }

    fun setRoute(c: Contact, hops: List<ByteArray>) = work {
        working = Texts.app("route_working_set")
        val route = ManualRoute(if (hops.isEmpty()) 1 else hops[0].size, hops, savedRoute(c)?.locked == true)
        applyRouteNow(c, route)
        routeDraftKey = ""
        routeTrace = null
        message = Texts.app("route_set_done")
    }

    fun reapplySaved(c: Contact) = work {
        working = Texts.app("route_working_set")
        applyRouteNow(c, savedRoute(c) ?: return@work)
        routeDraftKey = ""
        routeTrace = null
        message = Texts.app("route_set_done")
    }

    fun resetRoute(c: Contact) {
        if (busy) return
        if (isRouteLocked(c)) routeResetAsk = c else doResetRoute(c)
    }

    fun confirmResetLocked() {
        val c = routeResetAsk ?: return
        routeResetAsk = null
        doResetRoute(c, unlock = true)
    }

    private fun doResetRoute(c: Contact, unlock: Boolean = false) = work {
        val comp = companion ?: return@work
        working = Texts.app("route_working_set")
        comp.resetPath(c)
        if (unlock) savedRoute(c)?.let { saveRoute(c, it.withLocked(false)) }
        comp.contact(c.publicKey)?.let { patchContact(it) }
        routeDraftKey = ""
        routeTrace = null
        message = Texts.app("route_reset_done")
    }

    fun toggleRouteLock(c: Contact) = work {
        val comp = companion ?: return@work
        val saved = savedRoute(c) ?: return@work
        if (saved.locked) {
            saveRoute(c, saved.withLocked(false))
            message = Texts.app("route_unlocked")
        } else {
            val locked = saved.withLocked(true)
            val cur = comp.contact(c.publicKey) ?: c
            if (ManualRoutes.differs(cur.frame, locked)) applyRouteNow(cur, locked) else saveRoute(cur, locked)
            message = Texts.app("route_locked")
        }
    }

    fun forgetRoute(c: Contact) {
        saveRoute(c, null)
    }

    private suspend fun runTracePlan(c: Contact, plan: LinkTrace.Plan?, tracedHex: String?) {
        val comp = companion ?: return
        if (plan == null) {
            routeTrace = DesktopRouteTrace(DesktopTraceState.NOT_DIRECT, emptyList(), null, tracedHopsHex = tracedHex)
            return
        }
        routeTrace = DesktopRouteTrace(DesktopTraceState.MEASURING, emptyList(), null, tracedHopsHex = tracedHex)
        val data = try {
            comp.tracePath(plan.path, plan.hashSize)
        } catch (e: CancellationException) {
            throw e
        } catch (_: Exception) {
            routeTrace = DesktopRouteTrace(DesktopTraceState.FAILED, emptyList(), null, tracedHopsHex = tracedHex)
            return
        }
        if (data == null) {
            routeTrace = DesktopRouteTrace(DesktopTraceState.NO_REPLY, emptyList(), null, tracedHopsHex = tracedHex)
            return
        }
        val parsed = LinkTrace.route(data, plan)
        if (parsed == null) {
            routeTrace = DesktopRouteTrace(DesktopTraceState.FAILED, emptyList(), null, tracedHopsHex = tracedHex)
            return
        }
        val names = routeHopNames(c, plan.hopHashes()) + c.name.ifEmpty { hex(plan.target()).uppercase(Locale.ROOT) }
        routeTrace = DesktopRouteTrace(DesktopTraceState.OK, names, parsed, tracedHopsHex = tracedHex)
    }

    fun traceRoute(c: Contact) = work {
        val comp = companion ?: return@work
        working = Texts.app("route_working_trace")
        val cur = comp.contact(c.publicKey) ?: c
        patchContact(cur)
        val hops = cur.hops
        val plan = LinkTrace.plan(cur.publicKey, hops, cur.outPath.takeIf { cur.hops == hops }, cur.outHashSize, comp.traceHashSize())
        val tracedHex = plan?.hopHashes()?.joinToString(",") { hex(it).lowercase(Locale.ROOT) }
        runTracePlan(cur, plan, tracedHex)
    }

    fun traceDraftRoute(c: Contact, draftHops: List<ByteArray>) = work {
        val comp = companion ?: return@work
        working = Texts.app("route_working_trace")
        val cur = comp.contact(c.publicKey) ?: c
        patchContact(cur)
        val draftHex = draftHops.joinToString(",") { hex(it).lowercase(Locale.ROOT) }
        val plan = if (draftHops.isEmpty()) {
            LinkTrace.plan(cur.publicKey, 0, null, 1, comp.traceHashSize())
        } else {
            val hs = draftHops[0].size
            if (!draftHops.all { it.size == hs }) null
            else {
                val raw = ByteArray(draftHops.size * hs)
                for (i in draftHops.indices) System.arraycopy(draftHops[i], 0, raw, i * hs, hs)
                LinkTrace.plan(cur.publicKey, draftHops.size, raw, hs, comp.traceHashSize())
            }
        }
        runTracePlan(cur, plan, draftHex)
    }

    fun routeHopName(hash: ByteArray): String {
        val hh = hex(hash).lowercase(Locale.ROOT)
        val matches = repeaters.filter { hex(it.publicKey).lowercase(Locale.ROOT).startsWith(hh) }
        return if (matches.size == 1 && matches[0].name.isNotBlank()) matches[0].name else hh.uppercase(Locale.ROOT)
    }

    fun routeHopNames(target: Contact, hops: List<ByteArray>): List<String> =
        hops.map { routeHopName(it) }

    private fun routeCandidates(): List<CandidateNode> = repeaters.map { r ->
        CandidateNode(hex(r.publicKey).lowercase(Locale.ROOT), r.name, r.coords, null)
    }

    private fun directRepeaterKeys(): Set<String> = repeaters.filter { it.hops == 0 }
        .map { hex(it.publicKey).lowercase(Locale.ROOT) }.toSet()

    suspend fun suggestedRoutesAsync(target: Contact): List<SuggestedRoute> = withContext(Dispatchers.Default) {
        RoutePlanner.suggestRoutes(
            targetKeyHex = hex(target.publicKey),
            candidates = routeCandidates(),
            companionDirectKeys = directRepeaterKeys(),
            observedNeighbors = emptyMap(),
            companionCoords = companion?.selfCoords(),
            targetCoords = target.coords,
            hashBytes = routeHashSize,
        )
    }

    suspend fun smartNextHopsAsync(target: Contact, currentHops: List<ByteArray>): List<NextHopSuggestion> =
        withContext(Dispatchers.Default) {
            RoutePlanner.rankNextHops(
                currentHopHexes = currentHops.map { hex(it) },
                targetKeyHex = hex(target.publicKey),
                candidates = routeCandidates(),
                companionDirectKeys = directRepeaterKeys(),
                observedNeighbors = emptyMap(),
                companionCoords = companion?.selfCoords(),
            )
        }

    // ---- drag-and-drop ----

    /** Routes a file dropped on the window according to the active screen and file extension. */
    fun handleDroppedFile(f: File) {
        if (busy || !f.isFile) return
        val lower = f.name.lowercase(Locale.ROOT)
        when {
            lower.endsWith(".json") || lower.endsWith(".mcbackup") -> {
                openBackups()
                pickImportFile(f)
            }
            screen == Screen.REPEATER && (lower.endsWith(".bin") || lower.endsWith(".uf2") || lower.endsWith(".zip")) -> {
                pickFile(f, isOld = oldImage == null)
            }
            screen == Screen.DFU && dfuWay == DfuWay.UF2 && (lower.endsWith(".bin") || lower.endsWith(".uf2") || lower.endsWith(".zip")) ->
                pickUf2File(f)
            lower.endsWith(".zip") || lower.endsWith(".uf2") -> {
                openDfu()
                if (dfuWay == DfuWay.UF2) dfuWay = DfuWay.BLUETOOTH
                pickDfuFile(f)
            }
            else -> error = tr("Неподдържан файл: ${f.name}", "Unsupported file: ${f.name}")
        }
    }

    fun shutdown() {
        runCatching { link?.close() }
        central.stop()
    }
}
