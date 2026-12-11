package io.github.n3tk0.loraota.ui

import android.content.Context
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import io.github.n3tk0.loraota.backup.Backup
import io.github.n3tk0.loraota.ota.FirmwareFile
import io.github.n3tk0.loraota.ota.HealthStore
import io.github.n3tk0.loraota.tools.CliHelper
import io.github.n3tk0.loraota.tools.CliHistory
import io.github.n3tk0.loraota.tools.ConfigProfile
import io.github.n3tk0.loraota.tools.ConfigProfileLogic
import io.github.n3tk0.loraota.tools.FilterConfig
import io.github.n3tk0.loraota.tools.NeighborEntry
import io.github.n3tk0.loraota.tools.PingSample
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject

/**
 * Persists user-pinned custom CLI snippets (quick commands) in SharedPreferences.
 */
class CliSnippetStore(ctx: Context) {
    private val prefs = ctx.getSharedPreferences(PREFS, Context.MODE_PRIVATE)

    fun load(): List<String> {
        val raw = prefs.getString(KEY, null) ?: return emptyList()
        return runCatching {
            val arr = JSONArray(raw)
            (0 until arr.length())
                .mapNotNull { arr.optString(it).takeIf { s -> s.isNotBlank() && !CliHelper.isSecretWriteCommand(s) } }
        }.getOrDefault(emptyList())
    }

    fun save(list: List<String>) {
        val arr = JSONArray()
        for (s in list) {
            if (!CliHelper.isSecretWriteCommand(s)) arr.put(s)
        }
        prefs.edit().putString(KEY, arr.toString()).apply()
    }

    private companion object {
        const val PREFS = "cli_snippets"
        const val KEY = "items"
    }
}

/**
 * Persists the last sent CLI commands per device in SharedPreferences (secrets are never stored):
 * "companion" for the companion, "r_<public key hex>" for each repeater.
 */
class CliHistoryStore(ctx: Context) {
    private val prefs = ctx.getSharedPreferences(PREFS, Context.MODE_PRIVATE)

    fun load(device: String): List<String> {
        val key = key(device) ?: return emptyList()
        val raw = prefs.getString(key, null) ?: return emptyList()
        return runCatching {
            val arr = JSONArray(raw)
            (0 until arr.length())
                .mapNotNull { arr.optString(it).takeIf { s -> s.isNotBlank() && !CliHelper.isSecretWriteCommand(s) } }
                .take(CliHistory.MAX)
        }.getOrDefault(emptyList())
    }

    fun save(device: String, list: List<String>) {
        val key = key(device) ?: return
        val arr = JSONArray()
        for (s in list) if (!CliHelper.isSecretWriteCommand(s)) arr.put(s)
        prefs.edit().putString(key, arr.toString()).apply()
    }

    private fun key(device: String): String? = when {
        device == CliLogCodec.COMPANION -> "companion"
        CliLogCodec.fileName(device) != null -> "r_$device"
        else -> null
    }

    /** Forgets the commands of repeaters whose transcript was deleted as old, and the old global "repeater" list (unused). */
    fun forget(repeaters: Collection<String>) {
        val e = prefs.edit().remove(LEGACY_REPEATER_KEY)
        for (r in repeaters) key(r)?.let { e.remove(it) }
        e.apply()
    }

    private companion object {
        const val PREFS = "cli_history"
        const val LEGACY_REPEATER_KEY = "repeater"
    }
}

/**
 * Persists named repeater configuration profiles (radio/tx/advert/loop templates without identity/passwords).
 */
class ConfigProfileStore(ctx: Context) {
    private val prefs = ctx.getSharedPreferences(PREFS, Context.MODE_PRIVATE)

    fun load(): List<ConfigProfile> {
        val raw = prefs.getString(KEY, null) ?: return emptyList()
        return runCatching {
            val arr = JSONArray(raw)
            val out = ArrayList<ConfigProfile>(arr.length())
            for (i in 0 until arr.length()) {
                val o = arr.getJSONObject(i)
                val name = o.optString("name").trim()
                val sObj = o.optJSONObject("settings")
                if (name.isNotEmpty() && sObj != null) {
                    val map = LinkedHashMap<String, String>()
                    for (k in sObj.keys()) map[k] = sObj.optString(k)
                    val clean = ConfigProfileLogic.extractTemplateSettings(map)
                    if (clean.isNotEmpty()) out.add(ConfigProfile(name, clean))
                }
            }
            out
        }.getOrDefault(emptyList())
    }

    fun save(list: List<ConfigProfile>) {
        val arr = JSONArray()
        for (p in list) {
            val sObj = JSONObject()
            for ((k, v) in ConfigProfileLogic.extractTemplateSettings(p.settings)) sObj.put(k, v)
            arr.put(JSONObject().put("name", p.name).put("settings", sObj))
        }
        prefs.edit().putString(KEY, arr.toString()).apply()
    }

    private companion object {
        const val PREFS = "config_profiles"
        const val KEY = "items"
    }
}

/**
 * Persists last-known neighbor lists per repeater (`observerKeyHex -> List<NeighborEntry>`)
 * so the Offline Mesh Topology / SNR asymmetry matrix works even when disconnected.
 */
class ObservedNeighborsStore(ctx: Context) {
    private val prefs = ctx.getSharedPreferences(PREFS, Context.MODE_PRIVATE)

    fun load(): Map<String, List<NeighborEntry>> {
        val raw = prefs.getString(KEY, null) ?: return emptyMap()
        return runCatching {
            val root = JSONObject(raw)
            val out = LinkedHashMap<String, List<NeighborEntry>>()
            for (k in root.keys()) {
                val arr = root.optJSONArray(k) ?: continue
                val list = ArrayList<NeighborEntry>(arr.length())
                for (i in 0 until arr.length()) {
                    val o = arr.getJSONObject(i)
                    list.add(
                        NeighborEntry(
                            prefixHex = o.optString("hex"),
                            secsAgo = o.optLong("secs", 0L),
                            snrDb = o.optDouble("snr", 0.0).toFloat(),
                            resolvedName = o.optString("name").takeIf { it.isNotBlank() },
                            pubKeyHex = o.optString("key").lowercase(java.util.Locale.ROOT).takeIf { it.length == 64 },
                        )
                    )
                }
                if (list.isNotEmpty()) out[k] = list
            }
            out
        }.getOrDefault(emptyMap())
    }

    fun save(map: Map<String, List<NeighborEntry>>) {
        val root = JSONObject()
        for ((k, list) in map) {
            val arr = JSONArray()
            for (n in list) {
                arr.put(
                    JSONObject()
                        .put("hex", n.prefixHex)
                        .put("secs", n.secsAgo)
                        .put("snr", n.snrDb.toDouble())
                        .put("name", n.resolvedName ?: "")
                        .put("key", n.pubKeyHex ?: "")
                )
            }
            root.put(k, arr)
        }
        prefs.edit().putString(KEY, root.toString()).apply()
    }

    private companion object {
        const val PREFS = "observed_neighbors"
        const val KEY = "by_node"
    }
}

/**
 * Encapsulates state for interactive CLI console, quick actions, neighbors, live link ping test,
 * config profiles, and visual repeater settings, keeping AppViewModel modular and easier to maintain.
 */
class RepeaterToolsState(ctx: Context) {
    private val snippetStore = CliSnippetStore(ctx)
    private val profileStore = ConfigProfileStore(ctx)
    private val historyStore = CliHistoryStore(ctx)

    private val logStore = CliLogStore(ctx)
    private val cliLoadLock = Mutex()
    private val repeaterLoadGen = LoadGeneration()
    private val companionLoadGen = LoadGeneration()

    /** At app start: transcripts of repeaters unused for 90 days go, with their saved commands. Call off the main thread. */
    fun cleanupOldCli(nowMs: Long = System.currentTimeMillis()) {
        historyStore.forget(logStore.pruneOld(nowMs))
    }

    /** The repeater whose console is shown (public key hex), "" when none: its saved transcript and commands. */
    var repeaterCliDevice = ""
        private set
    /** The device whose saved transcript is in [repeaterCliLog] (until then nothing is saved over the file). */
    private var repeaterCliLoaded by mutableStateOf("")   // state: the console shows the lines once it is set
    private var companionCliLoaded = false
    private var repeaterSessionStarted = false
    private var companionSessionStarted = false

    val repeaterCliLog = mutableStateListOf<CliLine>()
    val companionCliLog = mutableStateListOf<CliLine>()
    val repeaterCliHistory = mutableStateListOf<String>()
    val companionCliHistory = mutableStateListOf<String>()

    fun cliHistory(isCompanion: Boolean) = if (isCompanion) companionCliHistory else repeaterCliHistory

    /** The repeater console holds [device]'s saved lines (checked before they go into a report). */
    fun repeaterCliShows(device: String) = device.isNotEmpty() && repeaterCliLoaded == device

    /**
     * Shows [device]'s saved transcript and commands in the repeater console ("" empties it). The old lines go at
     * once; the saved ones are read off the main thread and come in when read. Returns after they are in.
     */
    suspend fun bindRepeaterCli(device: String) {
        if (device != repeaterCliDevice) {
            repeaterCliDevice = device
            repeaterCliLoaded = ""
            repeaterSessionStarted = false
            repeaterCliLog.clear()
            repeaterCliHistory.clear()
        }
        if (device.isEmpty()) return
        cliLoadLock.withLock {
            if (repeaterCliDevice != device || repeaterCliLoaded == device) return
            val gen = repeaterLoadGen.begin()
            val (log, hist) = withContext(Dispatchers.IO) { logStore.load(device) to historyStore.load(device) }
            if (repeaterCliDevice != device) return
            // a Clear while the lines were being read: they are the old ones, the console stays as the Clear left it
            if (repeaterLoadGen.valid(gen)) {
                repeaterCliLog.clear()
                repeaterCliLog.addAll(log)
            }
            repeaterCliHistory.clear()
            repeaterCliHistory.addAll(hist)
            repeaterCliLoaded = device
        }
    }

    /** Reads the companion console's saved transcript and commands (once, off the main thread). */
    suspend fun loadCompanionCli() {
        if (companionCliLoaded) return
        cliLoadLock.withLock {
            if (companionCliLoaded) return
            val gen = companionLoadGen.begin()
            val (log, hist) = withContext(Dispatchers.IO) {
                logStore.load(CliLogCodec.COMPANION) to historyStore.load(CliLogCodec.COMPANION)
            }
            if (companionLoadGen.valid(gen)) {
                companionCliLog.clear()
                companionCliLog.addAll(log)
            }
            companionCliHistory.clear()
            companionCliHistory.addAll(hist)
            companionCliLoaded = true
        }
    }

    /** The device a console saves to, "" while its saved lines are not read yet (nothing is saved then). */
    private fun saveTarget(isCompanion: Boolean): String = when {
        isCompanion -> if (companionCliLoaded) CliLogCodec.COMPANION else ""
        repeaterCliLoaded == repeaterCliDevice -> repeaterCliDevice
        else -> ""
    }

    /** Remembers a sent command (newest first, 50 per device; passwords and keys are skipped). */
    fun addCliHistory(isCompanion: Boolean, cmd: String) {
        val list = cliHistory(isCompanion)
        val device = saveTarget(isCompanion)
        if (CliHistory.add(list, cmd) && device.isNotEmpty()) historyStore.save(device, list)
    }

    /** Clears a console and deletes its saved transcript (the commands behind the arrows stay). */
    fun clearCliLog(isCompanion: Boolean) {
        if (isCompanion) {
            companionLoadGen.invalidate()
            companionCliLog.clear()
            companionSessionStarted = false
            logStore.delete(CliLogCodec.COMPANION)
        } else {
            repeaterLoadGen.invalidate()
            repeaterCliLog.clear()
            repeaterSessionStarted = false
            if (repeaterCliDevice.isNotEmpty()) logStore.delete(repeaterCliDevice)
        }
    }

    val customCliSnippets = mutableStateListOf<String>().apply { addAll(snippetStore.load()) }
    val configProfiles = mutableStateListOf<ConfigProfile>().apply { addAll(profileStore.load()) }

    /** The Tools tab's section (0 CLI, 1 settings) and the Overview's neighbors card: kept here, not in a composable. */
    var toolSection by mutableIntStateOf(0)
    var neighborsExpanded by mutableStateOf(false)

    /** What is typed in each CLI console (kept when the tab is left). */
    var repeaterCliInput by mutableStateOf("")
    var companionCliInput by mutableStateOf("")

    val neighbors = mutableStateListOf<NeighborEntry>()
    var neighborsLoaded by mutableStateOf(false)
    var neighborsError by mutableStateOf<String?>(null)
    /** How many neighbours the repeater says it has (binary reply); 0 when unknown. */
    var neighborsTotal by mutableStateOf(0)
    var lastClockReply by mutableStateOf<String?>(null)
    /** Set after a remote reboot command so Overview/Tools offers 1-tap re-login with the saved password. */
    var needsRelogin by mutableStateOf(false)

    // Live link ping / walk-test state
    val pingSamples = mutableStateListOf<PingSample>()
    var pingRunning by mutableStateOf(false)

    val settings = mutableStateMapOf<String, String>()
    val settingsDraft = mutableStateMapOf<String, String>()
    var settingsLoaded by mutableStateOf(false)
    var settingsProgress by mutableStateOf<Pair<Int, Int>?>(null)

    /** The repeater's packet filter (the Filter card in Settings): read with `filter ...` commands, on request. */
    var filter by mutableStateOf(FilterConfig())
    var filterLoaded by mutableStateOf(false)
    /** The firmware answered `filter` with an unknown-command error: it has no filter. */
    var filterUnsupported by mutableStateOf(false)
    var filterStatsStatus by mutableStateOf<String?>(null)
    var filterStatsAir by mutableStateOf<String?>(null)

    /** The repeater's mailbox (the Mailbox card): read with `mailbox` and `mailbox list`, on request. */
    var mailboxStatus by mutableStateOf<io.github.n3tk0.loraota.tools.MailboxStatus?>(null)
    var mailboxOwners by mutableStateOf<List<io.github.n3tk0.loraota.tools.MailboxOwner>>(emptyList())
    var mailboxLoaded by mutableStateOf(false)
    /** The firmware answered `mailbox` with an unknown-command error: it has no mailbox. */
    var mailboxUnsupported by mutableStateOf(false)

    fun clearMailbox() {
        mailboxStatus = null
        mailboxOwners = emptyList()
        mailboxLoaded = false
        mailboxUnsupported = false
    }

    fun clearFilter() {
        filter = FilterConfig()
        filterLoaded = false
        filterUnsupported = false
        filterStatsStatus = null
        filterStatsAir = null
    }

    fun addSnippet(raw: String): Boolean {
        val cmd = raw.trim()
        if (cmd.isEmpty() || cmd in customCliSnippets || CliHelper.isSecretWriteCommand(cmd)) return false
        customCliSnippets.add(cmd)
        while (customCliSnippets.size > 16) customCliSnippets.removeAt(0)
        snippetStore.save(customCliSnippets)
        return true
    }

    fun removeSnippet(cmd: String) {
        if (customCliSnippets.remove(cmd)) snippetStore.save(customCliSnippets)
    }

    fun replaceSnippets(items: List<String>) {
        customCliSnippets.clear()
        for (s in items) {
            val c = s.trim()
            if (c.isNotEmpty() && c !in customCliSnippets && !CliHelper.isSecretWriteCommand(c)) {
                customCliSnippets.add(c)
            }
        }
        while (customCliSnippets.size > 16) customCliSnippets.removeAt(0)
        snippetStore.save(customCliSnippets)
    }

    fun saveProfile(rawName: String, sourceSettings: Map<String, String>): Boolean {
        val name = rawName.trim()
        val clean = ConfigProfileLogic.extractTemplateSettings(sourceSettings)
        if (name.isEmpty() || clean.isEmpty()) return false
        val idx = configProfiles.indexOfFirst { it.name.equals(name, ignoreCase = true) }
        val profile = ConfigProfile(name, clean)
        if (idx >= 0) configProfiles[idx] = profile else configProfiles.add(profile)
        while (configProfiles.size > 20) configProfiles.removeAt(0)
        profileStore.save(configProfiles)
        return true
    }

    fun deleteProfile(name: String) {
        if (configProfiles.removeAll { it.name == name }) {
            profileStore.save(configProfiles)
        }
    }

    fun mergeProfiles(imported: List<ConfigProfile>) {
        for (p in imported) {
            val clean = ConfigProfileLogic.extractTemplateSettings(p.settings)
            if (p.name.isBlank() || clean.isEmpty()) continue
            val idx = configProfiles.indexOfFirst { it.name.equals(p.name, ignoreCase = true) }
            val next = ConfigProfile(p.name.trim(), clean)
            if (idx >= 0) configProfiles[idx] = next else configProfiles.add(next)
        }
        while (configProfiles.size > 20) configProfiles.removeAt(0)
        profileStore.save(configProfiles)
    }

    /**
     * Adds a line to a console and saves its transcript. [device] is the repeater the command went to (the shown one
     * when null): a reply that comes back after the console moved to another repeater is saved for its own one.
     */
    fun appendCli(isCompanion: Boolean, text: String, kind: CliLineKind, durationMs: Long? = null, device: String? = null) {
        val now = System.currentTimeMillis()
        if (!isCompanion && device != null && device != repeaterCliDevice) {
            if (device.isNotEmpty()) logStore.append(device, CliLine(now, text, kind, durationMs))
            return
        }
        val list = if (isCompanion) companionCliLog else repeaterCliLog
        if (kind == CliLineKind.COMMAND) {
            val started = if (isCompanion) companionSessionStarted else repeaterSessionStarted
            if (CliLogCodec.needsSeparator(list, started, now)) list.add(CliLine(now, "", CliLineKind.SESSION))
            if (isCompanion) companionSessionStarted = true else repeaterSessionStarted = true
        }
        list.add(CliLine(now, text, kind, durationMs))
        val extra = list.size - CliLogCodec.trim(list).size
        repeat(extra.coerceAtLeast(0)) { list.removeAt(0) }
        val saveAs = saveTarget(isCompanion)
        if (saveAs.isNotEmpty()) logStore.save(saveAs, list)
    }

    fun clearForNewRepeater() {
        toolSection = 0
        neighborsExpanded = false
        neighbors.clear()
        neighborsLoaded = false
        neighborsError = null
        neighborsTotal = 0
        lastClockReply = null
        needsRelogin = false
        pingSamples.clear()
        pingRunning = false
        settings.clear()
        settingsDraft.clear()
        settingsLoaded = false
        settingsProgress = null
        clearFilter()
        clearMailbox()
        // the CLI transcript is saved per repeater: the console loads the new one's when it is shown
    }
}

/** One locally cached firmware entry shown in the Offline -> Firmware tab. */
data class CachedFirmwareItem(
    val firmware: FirmwareFile,
    val hasCachedOta: Boolean,
    val hasCachedDfu: Boolean,
    /** The cached LoRa-OTA .bin is an ESP32 app image (Wi-Fi flashable even with no repeater logged in). */
    val otaIsEsp32: Boolean = false,
)

/**
 * Encapsulates fleet pins, cached health badges, Health Sweep state, Offline viewer state,
 * observed mesh neighbors topology, and Field Preparation board selection state.
 */
class FleetToolsState(ctx: Context) {
    private val pinPrefs = ctx.getSharedPreferences("pins", Context.MODE_PRIVATE)
    private val deviceNamePrefs = ctx.getSharedPreferences("device_names", Context.MODE_PRIVATE)
    private val repeaterKeyPrefs = ctx.getSharedPreferences("repeater_keys", Context.MODE_PRIVATE)
    private val neighborsStore = ObservedNeighborsStore(ctx)

    val pinnedKeys = mutableStateListOf<String>().apply { addAll(pinPrefs.all.keys) }
    val fleetHealth = mutableStateMapOf<String, HealthStore.Record>()
    private val ioExec = java.util.concurrent.Executors.newSingleThreadExecutor { r ->
        Thread(r, "fleet-state-io").apply { isDaemon = true }
    }

    /** Last time each known repeater key was seen (ms); only the newest [MAX_REPEATER_KEYS] within [REPEATER_KEY_TTL_MS] are kept. */
    private val repeaterSeen = HashMap<String, Long>()

    init {
        migrateDeviceNameKeys()
        migrateAndPruneRepeaterKeys()
    }

    val knownDeviceNames = mutableStateMapOf<String, String>().apply {
        for ((k, v) in deviceNamePrefs.all) if (v is String) put(k, v)
    }
    val knownRepeaterKeys = mutableStateListOf<String>().apply {
        addAll(repeaterSeen.entries.sortedBy { it.value }.map { it.key })
    }
    /** Bumped on every change of [observedNeighbors] (the map is replaced per key, so its size alone says little). */
    var observedVersion by mutableIntStateOf(0)
        private set
    val observedNeighbors = mutableStateMapOf<String, List<NeighborEntry>>().apply {
        putAll(neighborsStore.load())
    }

    val sweepPicked = mutableStateMapOf<String, Boolean>()
    val sweepEntries = mutableStateListOf<SweepEntry>()
    var sweepRunning by mutableStateOf(false)
    var sweepFinished by mutableStateOf(false)
    /** When true, Health Sweep also syncs each repeater's UTC clock from the phone during the sweep. */
    var sweepSyncClock by mutableStateOf(false)

    val offlineHealth = mutableStateMapOf<String, List<HealthStore.Record>>()
    val offlineBackups = mutableStateListOf<Backup>()
    val offlineFirmwares = mutableStateListOf<CachedFirmwareItem>()
    var offlineLoading by mutableStateOf(false)
    /** Selected device role ("repeater", "companion", "room_server") for offline GitHub builds. */
    var offlineBuildRole by mutableStateOf("repeater")
    /** Rotation-safe holder for exporting a cached firmware file via SAF CreateDocument. */
    var exportingFirmware by mutableStateOf<Pair<FirmwareFile, Boolean>?>(null)
    /** Rotation-safe password for exporting/importing full encrypted workspace archives. */
    var workspaceArchivePassword by mutableStateOf("")
    /** Pending encrypted workspace JSON waiting for password prompt during import. */
    var pendingWorkspaceImportJson by mutableStateOf<String?>(null)

    // Field preparation board picker state
    var fieldPrepProgress by mutableStateOf<String?>(null)
    val fieldPrepCandidates = mutableStateListOf<FirmwareFile>()
    val fieldPrepPicked = mutableStateMapOf<String, Boolean>()
    val fieldPrepAlreadyCached = mutableStateMapOf<String, Boolean>()
    var showFieldPrepDialog by mutableStateOf(false)

    // Offline public map repeater directory cache
    var mapDirectory by mutableStateOf(io.github.n3tk0.loraota.tools.MapDirectory.DirectoryIndex(emptyList(), 0L))
    var mapDirectorySyncing by mutableStateOf(false)

    /** Mixed-case keys from older versions become lower-case (an existing lower-case entry wins). */
    private fun migrateDeviceNameKeys() {
        val all = deviceNamePrefs.all
        val ed = deviceNamePrefs.edit()
        var changed = false
        for ((k, v) in all) {
            val low = k.lowercase(java.util.Locale.ROOT)
            if (low == k) continue
            if (v is String && all[low] !is String) ed.putString(low, v)
            ed.remove(k)
            changed = true
        }
        if (changed) ed.apply()
    }

    /** Old entries (a plain `true`) get "now"; then only the newest 200 seen within 90 days stay. */
    private fun migrateAndPruneRepeaterKeys() {
        val now = System.currentTimeMillis()
        val ed = repeaterKeyPrefs.edit()
        var changed = false
        val seen = LinkedHashMap<String, Long>()
        for ((k, v) in repeaterKeyPrefs.all) {
            val low = k.lowercase(java.util.Locale.ROOT)
            val t = (v as? Long) ?: now
            if (v !is Long || low != k) {
                if (low != k) ed.remove(k)
                ed.putLong(low, t)
                changed = true
            }
            seen[low] = maxOf(seen[low] ?: 0L, t)
        }
        val keep = seen.entries
            .filter { now - it.value <= REPEATER_KEY_TTL_MS }
            .sortedByDescending { it.value }
            .take(MAX_REPEATER_KEYS)
            .map { it.key }
            .toHashSet()
        for ((k, t) in seen) {
            if (k in keep) repeaterSeen[k] = t else {
                ed.remove(k)
                changed = true
            }
        }
        if (changed) ed.apply()
    }

    /** Notes [norm] as a repeater seen now; keeps the list within its limits. */
    private fun touchRepeaterKey(norm: String, editor: android.content.SharedPreferences.Editor) {
        val now = System.currentTimeMillis()
        val prev = repeaterSeen[norm]
        if (prev != null && now - prev < 3_600_000L) return   // no write per sighting
        repeaterSeen[norm] = now
        editor.putLong(norm, now)
        if (norm !in knownRepeaterKeys) knownRepeaterKeys.add(norm)
        if (repeaterSeen.size > MAX_REPEATER_KEYS) {
            val drop = repeaterSeen.entries.sortedBy { it.value }.take(repeaterSeen.size - MAX_REPEATER_KEYS).map { it.key }
            for (k in drop) {
                repeaterSeen.remove(k)
                knownRepeaterKeys.remove(k)
                editor.remove(k)
            }
        }
    }

    fun togglePin(keyHex: String) {
        if (keyHex in pinnedKeys) {
            pinnedKeys.remove(keyHex)
            pinPrefs.edit().remove(keyHex).apply()
        } else {
            pinnedKeys.add(keyHex)
            pinPrefs.edit().putBoolean(keyHex, true).apply()
        }
    }

    fun mergePins(keys: Collection<String>) {
        val editor = pinPrefs.edit()
        for (k in keys) {
            if (k.isNotEmpty() && k !in pinnedKeys) {
                pinnedKeys.add(k)
                editor.putBoolean(k, true)
            }
        }
        editor.apply()
    }

    /** Writes the neighbor store off the main thread, from a copy taken now. */
    private fun saveNeighborsAsync() {
        val snapshot = LinkedHashMap(observedNeighbors.toMap())
        ioExec.execute { runCatching { neighborsStore.save(snapshot) } }
    }

    fun recordObservedNeighbors(observerKeyHex: String, list: List<NeighborEntry>) {
        if (observerKeyHex.isEmpty()) return
        observedNeighbors[observerKeyHex] = list.toList()
        observedVersion++
        saveNeighborsAsync()
    }

    fun mergeObservedNeighbors(imported: Map<String, List<NeighborEntry>>) {
        if (imported.isEmpty()) return
        for ((k, v) in imported) {
            if (k.isNotEmpty() && v.isNotEmpty()) observedNeighbors[k] = v
        }
        observedVersion++
        saveNeighborsAsync()
    }

    fun rememberDeviceName(keyHex: String, name: String) {
        val norm = keyHex.trim().lowercase(java.util.Locale.ROOT)
        if (norm.isEmpty() || name.isBlank()) return
        if (knownDeviceNames[norm] != name) {
            knownDeviceNames[norm] = name
            deviceNamePrefs.edit().putString(norm, name).apply()
        }
    }

    fun rememberDeviceNames(pairs: Map<String, String>) {
        val editor = deviceNamePrefs.edit()
        var changed = false
        for ((k, name) in pairs) {
            val norm = k.trim().lowercase(java.util.Locale.ROOT)
            if (norm.isNotEmpty() && name.isNotBlank() && knownDeviceNames[norm] != name) {
                knownDeviceNames[norm] = name
                editor.putString(norm, name)
                changed = true
            }
        }
        if (changed) editor.apply()
    }

    /** Records a device known to be a repeater (`type == 2`), persisting both name and repeater role. */
    fun rememberRepeaterName(keyHex: String, name: String) {
        val norm = keyHex.trim().lowercase(java.util.Locale.ROOT)
        if (norm.isEmpty()) return
        rememberDeviceName(norm, name)
        if (norm.length >= 16) {
            val ed = repeaterKeyPrefs.edit()
            touchRepeaterKey(norm, ed)
            ed.apply()
        }
    }

    fun rememberRepeaterNames(pairs: Map<String, String>) {
        rememberDeviceNames(pairs)
        val editor = repeaterKeyPrefs.edit()
        for ((k, _) in pairs) {
            val norm = k.trim().lowercase(java.util.Locale.ROOT)
            if (norm.length >= 16) touchRepeaterKey(norm, editor)
        }
        editor.apply()
    }

    private companion object {
        const val MAX_REPEATER_KEYS = 200
        const val REPEATER_KEY_TTL_MS = 90L * 24 * 3_600_000
    }
}

