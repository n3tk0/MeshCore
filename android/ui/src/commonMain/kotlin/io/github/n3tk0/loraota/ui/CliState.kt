package io.github.n3tk0.loraota.ui

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import io.github.n3tk0.loraota.KeyValue
import io.github.n3tk0.loraota.tools.CliHelper
import io.github.n3tk0.loraota.tools.CliHistory
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import org.json.JSONArray

/** One line in the interactive CLI console transcript (durationMs set on replies to show link RTT). */
enum class CliLineKind { COMMAND, REPLY, INFO, ERROR, SESSION }
data class CliLine(val timeMs: Long, val text: String, val kind: CliLineKind, val durationMs: Long? = null)

/**
 * Persists user-pinned custom CLI snippets (quick commands) in SharedPreferences.
 */
class CliSnippetStore(private val prefs: KeyValue) {

    fun load(): List<String> {
        val raw = prefs.get(KEY) ?: return emptyList()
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
        prefs.put(KEY, arr.toString())
    }

    companion object {
        /** The app's SharedPreferences file of these. */
        const val PREFS = "cli_snippets"
        const val KEY = "items"
    }
}

/**
 * Persists the last sent CLI commands per device in SharedPreferences (secrets are never stored):
 * "companion" for the companion, "r_<public key hex>" for each repeater.
 */
class CliHistoryStore(private val prefs: KeyValue) {

    fun load(device: String): List<String> {
        val key = key(device) ?: return emptyList()
        val raw = prefs.get(key) ?: return emptyList()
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
        prefs.put(key, arr.toString())
    }

    private fun key(device: String): String? = when {
        device == CliLogCodec.COMPANION -> "companion"
        CliLogCodec.fileName(device) != null -> "r_$device"
        else -> null
    }

    /** Forgets the commands of repeaters whose transcript was deleted as old, and the old global "repeater" list (unused). */
    fun forget(repeaters: Collection<String>) {
        prefs.remove(LEGACY_REPEATER_KEY)
        for (r in repeaters) key(r)?.let { prefs.remove(it) }
    }

    companion object {
        /** The app's SharedPreferences file of these. */
        const val PREFS = "cli_history"
        private const val LEGACY_REPEATER_KEY = "repeater"
    }
}

/**
 * The two CLI consoles' state (companion and the shown repeater): transcripts saved per device, the commands
 * behind the arrows, pinned snippets, what is typed. Shared by the Android app and the Windows program.
 */
open class CliState(
    private val logStore: CliLogStore,
    private val historyStore: CliHistoryStore,
    private val snippetStore: CliSnippetStore,
) {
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

    /** What is typed in each CLI console (kept when the tab is left). */
    var repeaterCliInput by mutableStateOf("")
    var companionCliInput by mutableStateOf("")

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

}
