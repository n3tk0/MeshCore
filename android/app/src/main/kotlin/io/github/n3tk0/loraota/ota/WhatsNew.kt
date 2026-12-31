package io.github.n3tk0.loraota.ota

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.referentialEqualityPolicy
import androidx.compose.runtime.setValue
import io.github.n3tk0.loraota.flash.BoardCheck
import io.github.n3tk0.loraota.flash.Role
import io.github.n3tk0.loraota.tools.RepeaterUpdates
import org.json.JSONArray
import org.json.JSONObject
import java.io.File

/** One change of a firmware or of this app, a line of the repository's CHANGELOG.md, in both languages. */
data class Change(val bg: String, val en: String) {
    fun textFor(lang: String): String = if (lang == "bg") bg.ifEmpty { en } else en.ifEmpty { bg }
}

/**
 * What is new in a firmware: "changes" of a release's ota-manifest.json (tools/changelog.py json), per part
 * ("repeater", "companion", "room") a list of releases, newest first, each with the changes it brought:
 * {"repeater": [{"version": "v1.19.0-r12", "changes": [{"pr": 134, "bg": "..", "en": ".."}]}, ..]}.
 * The lists of several releases overlap, so every release is kept once with the one before it ("prev"), in a file
 * of its own: a device that skipped some releases sees all it gets.
 */
object WhatsNew {
    private const val FILE = "whats-new.json"
    private const val MAX_KEPT = 300
    private val COMMIT = Regex("[0-9a-f]{4,40}")
    // releases of a few boards only: not a step between two full releases, and their version may be one's too
    private val PARTIAL = Regex("^(xiao-repeater|faketec)-.*")

    private class Entry(val prev: String, val changes: List<Change>)

    // "<part>/<version>"; the whole map is replaced on a change, so a reader needs no lock. Compose state: the
    // screens that call [of] are drawn again when only the changes are new and the list of releases is the same
    private var entries: Map<String, Entry> by mutableStateOf(emptyMap(), referentialEqualityPolicy())
    private var loadedFrom: File? = null

    /** The list kept on the phone, read once. */
    @Synchronized
    fun load(dir: File) {
        val file = File(dir, FILE)
        if (loadedFrom == file) return
        loadedFrom = file
        val o = runCatching { JSONObject(String(file.readBytes())) }.getOrNull() ?: return
        entries = o.keys().asSequence().mapNotNull { k ->
            o.optJSONObject(k)?.let { k to Entry(it.optString("prev"), changesOf(it.optJSONArray("changes"))) }
        }.toMap() + entries
    }

    private fun changesOf(l: JSONArray?): List<Change> =
        if (l == null) emptyList()
        else (0 until l.length()).mapNotNull { l.optJSONObject(it) }.map { Change(it.optString("bg"), it.optString("en")) }
            .filter { it.bg.isNotBlank() || it.en.isNotBlank() }

    /** The "changes" of manifests, the newest release first: its texts win (an older one may have a typo since corrected). */
    @Synchronized
    fun put(manifests: List<JSONObject>) {
        if (manifests.isEmpty()) return
        val all = LinkedHashMap(entries)
        for (m in manifests.asReversed()) for (part in m.keys()) {
            val l = m.optJSONArray(part) ?: continue
            for (i in l.length() - 1 downTo 0) {
                val r = l.optJSONObject(i) ?: continue
                val key = "$part/${r.optString("version")}"
                // the oldest of a list does not say what was before it
                val prev = l.optJSONObject(i + 1)?.optString("version") ?: all[key]?.prev ?: ""
                all.remove(key)
                all[key] = Entry(prev, changesOf(r.optJSONArray("changes")))
            }
        }
        entries = all.entries.drop((all.size - MAX_KEPT).coerceAtLeast(0)).associate { it.key to it.value }
    }

    @Synchronized
    fun save(dir: File) {
        val o = JSONObject()
        for ((k, e) in entries) o.put(k, JSONObject().put("prev", e.prev)
            .put("changes", JSONArray().apply { for (c in e.changes) put(JSONObject().put("bg", c.bg).put("en", c.en)) }))
        val tmp = File(dir, "$FILE.tmp")
        runCatching { tmp.writeBytes(o.toString().toByteArray()); if (!tmp.renameTo(File(dir, FILE))) tmp.delete() }
    }

    @Synchronized
    fun clear(dir: File) {
        entries = emptyMap()
        loadedFrom = null
        File(dir, FILE).delete()
    }

    private fun part(env: String): String? = when (BoardCheck.role(env)) {
        Role.REPEATER -> "repeater"
        Role.COMPANION -> "companion"
        Role.ROOM_SERVER -> "room"
        Role.OTHER -> null
    }

    /** The name of [f]'s release in the lists; a build from the app (build-56) is the run boards-56. */
    private fun version(f: FirmwareFile): String =
        if (f.isBuild) "boards-" + f.release.removePrefix(FirmwareFile.BUILD_PREFIX)
        else if (PARTIAL.matches(f.release)) f.release
        else RepeaterUpdates.releaseLabel(f)

    /** Whether a device that says [running] has [release]: the same, or with its commit behind (a companion's version is cut at 19 characters). */
    private fun runs(running: String, release: String): Boolean =
        running == release || release.isNotEmpty() && running.startsWith("$release-") && COMMIT.matches(running.substring(release.length + 1))

    /**
     * What [f] brings to a device that runs [running] ("v1.19.0-r11", also with its commit behind): the changes of
     * every release after that one; none when it runs [f]'s release. A version that is not among the earlier ones
     * (stock, a test build, unknown): the changes of [f]'s own release only.
     */
    fun of(f: FirmwareFile, running: String? = null): List<Change> {
        val part = part(f.env) ?: return emptyList()
        val all = entries
        val runs = running.orEmpty().trim()
        var at = version(f)
        if (runs(runs, at) || runs(runs, RepeaterUpdates.releaseLabel(f))) return emptyList()
        val own = all["$part/$at"] ?: return emptyList()
        if (runs.isEmpty()) return own.changes
        val sum = ArrayList<Change>()
        val seen = HashSet<String>()
        while (seen.add(at)) {
            val e = all["$part/$at"] ?: break
            sum.addAll(e.changes)
            if (runs(runs, e.prev)) return sum.distinct()
            at = e.prev
        }
        return own.changes
    }

    private val PR = Regex("""\s*\(#\d+(, #\d+)*\)$""")

    /**
     * The changes in the text of one of this app's releases: the bullets under "Какво е ново" and "What's new"
     * (tools/changelog.py body). Null for a text without those headings (releases before the changelog).
     */
    fun fromReleaseText(text: String): List<Change>? {
        var lang = ""
        val bg = ArrayList<String>()
        val en = ArrayList<String>()
        var found = false
        for (raw in text.lines()) {
            val line = raw.trim()
            if (line.startsWith("#")) {
                lang = when (line.trimStart('#').trim()) { "Какво е ново" -> "bg"; "What's new" -> "en"; else -> "" }
                if (lang.isNotEmpty()) found = true
            } else if (line.startsWith("- ") && lang.isNotEmpty()) {
                (if (lang == "bg") bg else en).add(line.removePrefix("- ").replace(PR, ""))
            } else if (line.isNotEmpty()) {
                lang = ""   // the list is over: the links and notes below
            }
        }
        if (!found) return null
        return (0 until maxOf(bg.size, en.size)).map { Change(bg.getOrElse(it) { "" }, en.getOrElse(it) { "" }) }
    }
}
