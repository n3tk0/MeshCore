package io.github.n3tk0.loraota.ui

import android.content.Context
import io.github.n3tk0.loraota.tools.CliHelper
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.util.Calendar
import java.util.concurrent.Executors

/**
 * Pure helpers for the saved CLI console transcript: what is kept, how it is written, and where the session
 * separators go. Kept apart from [CliLogStore] so they can be unit-tested without Android.
 */
object CliLogCodec {
    /** Lines kept per device (session separators count too). */
    const val MAX_LINES = 200

    /** Passwords and keys hidden the same way as Copy/Share: a secret `get` hides the reply after it. */
    fun redactForStorage(lines: List<CliLine>): List<CliLine> {
        val entries = lines.filter { it.kind != CliLineKind.SESSION }
        val redacted = CliHelper.redactCliEntries(entries.map { (it.kind == CliLineKind.COMMAND) to it.text })
        val it = redacted.iterator()
        return lines.map { line -> if (line.kind == CliLineKind.SESSION) line else line.copy(text = it.next()) }
    }

    fun encode(lines: List<CliLine>): String {
        val arr = JSONArray()
        for (l in redactForStorage(lines)) {
            val o = JSONObject().put("t", l.timeMs).put("k", l.kind.name).put("x", l.text)
            if (l.durationMs != null) o.put("d", l.durationMs)
            arr.put(o)
        }
        return arr.toString()
    }

    /** A damaged file gives what could be read; unknown kinds are skipped. */
    fun decode(raw: String): List<CliLine> {
        val arr = runCatching { JSONArray(raw) }.getOrNull() ?: return emptyList()
        val out = ArrayList<CliLine>(arr.length())
        for (i in 0 until arr.length()) {
            val o = arr.optJSONObject(i) ?: continue
            val kind = runCatching { CliLineKind.valueOf(o.optString("k")) }.getOrNull() ?: continue
            val t = o.optLong("t", 0L)
            if (t <= 0L) continue
            val d = if (o.has("d")) o.optLong("d").takeIf { it > 0L } else null
            out.add(CliLine(t, o.optString("x"), kind, d))
        }
        // a separator only ever comes right before a command: one left at the end (a cut file) is dropped
        while (out.isNotEmpty() && out.last().kind == CliLineKind.SESSION) out.removeAt(out.lastIndex)
        return trim(out)
    }

    /** Oldest lines go first; a separator left with nothing after it at the top is dropped too. */
    fun trim(lines: List<CliLine>): List<CliLine> {
        var start = (lines.size - MAX_LINES).coerceAtLeast(0)
        while (start < lines.size - 1 && lines[start].kind == CliLineKind.SESSION &&
            lines[start + 1].kind == CliLineKind.SESSION) start++
        return if (start == 0) lines else lines.subList(start, lines.size)
    }

    /**
     * Whether a separator goes before a new command: at the first command since the console was opened for this
     * device, and when the day changed since the last line.
     */
    fun needsSeparator(lines: List<CliLine>, sessionStarted: Boolean, nowMs: Long): Boolean {
        if (!sessionStarted) return true
        val last = lines.lastOrNull() ?: return true
        return !sameDay(last.timeMs, nowMs)
    }

    fun sameDay(a: Long, b: Long): Boolean {
        val ca = Calendar.getInstance().apply { timeInMillis = a }
        val cb = Calendar.getInstance().apply { timeInMillis = b }
        return ca.get(Calendar.YEAR) == cb.get(Calendar.YEAR) && ca.get(Calendar.DAY_OF_YEAR) == cb.get(Calendar.DAY_OF_YEAR)
    }

    /** File name for a device: the repeater's public key (hex) or "companion". */
    fun fileName(device: String): String? {
        if (device == COMPANION) return "$COMPANION.json"
        return if (device.isNotEmpty() && device.length <= 64 && device.all { it in '0'..'9' || it in 'a'..'f' }) {
            "r_$device.json"
        } else {
            null
        }
    }

    const val COMPANION = "companion"

    /** Saved transcripts of repeaters not written for this long are deleted at app start. */
    const val MAX_AGE_MS = 90L * 24 * 60 * 60 * 1000

    /** The repeater key (hex) of a transcript file name `r_<hex>.json`; null for any other name. */
    fun repeaterOf(fileName: String): String? {
        if (!fileName.startsWith("r_") || !fileName.endsWith(".json")) return null
        val key = fileName.substring(2, fileName.length - 5)
        return key.takeIf { fileName(it) == fileName }
    }

    fun isStale(lastModifiedMs: Long, nowMs: Long) = lastModifiedMs > 0L && nowMs - lastModifiedMs > MAX_AGE_MS
}

/**
 * Tells a load that a Clear came after it started: its (old) lines must not refill the console.
 * [begin] before the read, [valid] after it; [invalidate] on every Clear.
 */
class LoadGeneration {
    @Volatile private var gen = 0
    fun begin(): Int = gen
    fun invalidate() { gen++ }
    fun valid(token: Int): Boolean = token == gen
}

/**
 * Saves each console's transcript (commands and replies) per device under filesDir/cli_logs, secrets hidden.
 * Every read and write runs on one background thread in call order, each write through a temp file and a rename.
 * [load] blocks its caller until the queued writes are done: call it off the main thread.
 */
class CliLogStore(private val dir: File) {
    constructor(ctx: Context) : this(File(ctx.filesDir, "cli_logs"))

    private val writer = Executors.newSingleThreadExecutor { r -> Thread(r, "cli-log").apply { isDaemon = true } }

    fun load(device: String): List<CliLine> {
        val name = CliLogCodec.fileName(device) ?: return emptyList()
        return runCatching { writer.submit<List<CliLine>> { read(name) }.get() }.getOrDefault(emptyList())
    }

    fun save(device: String, lines: List<CliLine>) {
        val name = CliLogCodec.fileName(device) ?: return
        val snapshot = lines.toList()
        writer.execute { write(name, snapshot) }
    }

    /** Adds one line to a device's saved transcript without showing it (read, add and write on the writer thread). */
    fun append(device: String, line: CliLine) {
        val name = CliLogCodec.fileName(device) ?: return
        writer.execute { write(name, CliLogCodec.trim(read(name) + line)) }
    }

    /**
     * Deletes the repeaters' transcripts (`r_*.json`, not the companion's) last written more than 90 days before [nowMs],
     * in order with the other reads and writes; returns the repeater keys (hex) whose file went. Off the main thread.
     */
    fun pruneOld(nowMs: Long): List<String> =
        runCatching { writer.submit<List<String>> { prune(nowMs) }.get() }.getOrDefault(emptyList())

    private fun prune(nowMs: Long): List<String> {
        val removed = ArrayList<String>()
        for (f in dir.listFiles().orEmpty()) {
            val key = CliLogCodec.repeaterOf(f.name) ?: continue
            if (f.isFile && CliLogCodec.isStale(f.lastModified(), nowMs) && runCatching { f.delete() }.getOrDefault(false)) removed.add(key)
        }
        return removed
    }

    fun delete(device: String) {
        val name = CliLogCodec.fileName(device) ?: return
        writer.execute { runCatching { File(dir, name).delete() } }
    }

    private fun read(name: String): List<CliLine> = runCatching {
        val f = File(dir, name)
        if (f.isFile) CliLogCodec.decode(f.readText()) else emptyList()
    }.getOrDefault(emptyList())

    private fun write(name: String, lines: List<CliLine>) {
        runCatching {
            dir.mkdirs()
            val tmp = File(dir, "$name.tmp")
            tmp.writeText(CliLogCodec.encode(lines))
            val target = File(dir, name)
            if (!tmp.renameTo(target)) {
                target.delete()
                tmp.renameTo(target)
            }
        }
    }
}
