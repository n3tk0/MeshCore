package io.github.n3tk0.loraota.tools

import io.github.n3tk0.loraota.backup.Backup
import io.github.n3tk0.loraota.backup.DeviceKind
import io.github.n3tk0.loraota.flash.BoardCheck
import io.github.n3tk0.loraota.ota.FirmwareFile
import io.github.n3tk0.loraota.ota.OtaProtocol
import org.json.JSONObject
import java.time.LocalDate
import java.time.ZoneOffset
import java.time.format.DateTimeFormatter
import java.util.Locale

/**
 * What a repeater ran when the phone last asked: from its LoRa OTA answer (the ident) or from a backup.
 * [env] is the board's build env ("Xiao_nrf52_repeater"); [commit] and [sha] tell which build it is.
 */
data class RunningFirmware(
    val env: String,
    val commit: String,
    val sha: String,
    /** The firmware's build date from the ident (UTC midnight, ms); 0 when it does not say. */
    val builtMs: Long,
    /** The version part of the ident, for people ("v1.18.0-r3"). */
    val head: String,
    /** When the phone learned it (ms). */
    val seenMs: Long,
    /** The whole ident, '|' made a space, as the repeater card shows it; "" when not kept (older entries). */
    val ident: String = "",
) {
    fun toJson(): JSONObject = JSONObject().put("env", env).put("commit", commit).put("sha", sha)
        .put("built", builtMs).put("head", head).put("seen", seenMs).put("ident", ident)

    companion object {
        fun fromJson(o: JSONObject) = RunningFirmware(
            o.optString("env"), o.optString("commit"), o.optString("sha"),
            o.optLong("built"), o.optString("head"), o.optLong("seen"), o.optString("ident"),
        )
    }
}

/** One repeater that has a newer firmware: what it runs and the release to put on it. */
data class RepeaterUpdate(
    val key: String,
    val name: String,
    /** What it runs, for people: the release it came from ("v1.18.0-r3"), else the ident's version. */
    val current: String,
    val target: FirmwareFile,
) {
    /** The new one, for people: "v1.18.0-r4". */
    val targetLabel get() = RepeaterUpdates.releaseLabel(target)
}

object RepeaterUpdates {
    /** How often the app opens with a fresh look at the releases (else the list kept on the phone). */
    const val CHECK_EVERY_MS = 6 * 60 * 60 * 1000L

    /** "Hide for 7 days". */
    const val SNOOZE_MS = 7 * 24 * 60 * 60 * 1000L

    /** A build newer by less than this than the release is taken as the same day's build of it. */
    private const val DAY_MS = 24 * 60 * 60 * 1000L

    // "03-Dec-2026" (build.sh), also "3 Dec 2026"
    private val BUILD_DATE = Regex("""\b(\d{1,2})[- ]([A-Za-z]{3})[- ](\d{4})\b""")
    private val COMMIT = Regex("^[0-9a-f]{7,40}$")
    private val DATE_FMT = DateTimeFormatter.ofPattern("d-MMM-yyyy", Locale.ENGLISH)

    /** "repeaters-v1.18.0-r4" -> "v1.18.0-r4"; a release without that prefix stays as it is. */
    fun releaseLabel(f: FirmwareFile): String {
        val tag = f.release
        val dash = tag.indexOf("-v")
        return if (dash > 0) tag.substring(dash + 1) else tag.ifEmpty { f.version }
    }

    fun buildDateMs(text: String): Long = BUILD_DATE.find(text)?.groupValues?.let { g -> "${g[1]}-${g[2].lowercase().replaceFirstChar { it.uppercase() }}-${g[3]}" }?.let {
        runCatching { LocalDate.parse(it, DATE_FMT).atStartOfDay().toInstant(ZoneOffset.UTC).toEpochMilli() }
            .getOrNull()
    } ?: 0L

    /** What the LoRa OTA answer says; null when the ident names no board (stock or very old firmware). */
    fun fromIdent(ident: String, sha: String, now: Long): RunningFirmware? {
        val id = OtaProtocol.parseIdent(ident)
        val env = id.board.substringBefore(' ').trim()
        if (env.isEmpty()) return null
        return RunningFirmware(env, id.commit?.takeIf { it != "local" }.orEmpty(), sha.lowercase(),
            buildDateMs(id.head), id.head.substringBefore(' '), now, ident.replace('|', ' ').trim())
    }

    /**
     * What a backup says: its firmware is the ident with '|' made a space ("<version> <date> <commit> <env>").
     * The env is the word that a release names as a board ([envs]); none: null (stock firmware's `ver` line).
     */
    fun fromBackup(b: Backup, envs: Collection<String>): RunningFirmware? {
        if (b.kind != DeviceKind.REPEATER || b.firmware.isBlank()) return null
        val words = b.firmware.trim().split(Regex("\\s+"))
        val env = words.firstOrNull { w -> envs.any { it.equals(w, ignoreCase = true) } } ?: return null
        // a commit word, else the end of the version ("<name>-<commit>", older idents)
        val commit = words.firstOrNull { COMMIT.matches(it) } ?: versionCommit(words.first())
        return RunningFirmware(env, commit, "", buildDateMs(b.firmware), words.first(), b.time)
    }

    /** The newer of what the OTA answer and the newest backup say. */
    fun latest(a: RunningFirmware?, b: RunningFirmware?): RunningFirmware? = when {
        a == null -> b
        b == null -> a
        else -> if (b.seenMs > a.seenMs) b else a
    }

    /**
     * Full releases of our fork for [env]: no pre-release, no "boards-N", no app build. A repeater needs the
     * LoRa OTA .bin ([needOta]); a companion is written whole (Bluetooth DFU or its staged copy).
     */
    fun releasesFor(env: String, releases: List<FirmwareFile>, needOta: Boolean = true): List<FirmwareFile> = releases.filter {
        (if (needOta) it.hasLoraOta else it.hasDfu) && !it.prerelease && !it.isBuild && !it.release.startsWith("boards-") &&
            it.env.equals(env, ignoreCase = true)
    }

    /** The file [run] was made from, by its checksum, else by its commit and board; null when none of [files] is it. */
    fun fileOf(run: RunningFirmware, files: List<FirmwareFile>): FirmwareFile? =
        files.firstOrNull { it.hasLoraOta && run.sha.isNotEmpty() && it.sha256.equals(run.sha, ignoreCase = true) }
            ?: files.firstOrNull { run.sha.isEmpty() && it.hasLoraOta && it.env.equals(run.env, ignoreCase = true) && same(it, run) }

    private fun same(f: FirmwareFile, run: RunningFirmware): Boolean =
        (run.sha.isNotEmpty() && f.sha256.equals(run.sha, ignoreCase = true)) ||
            (run.commit.isNotEmpty() && f.commit.isNotEmpty() &&
                (run.commit.startsWith(f.commit, ignoreCase = true) || f.commit.startsWith(run.commit, ignoreCase = true)))

    /**
     * The release to suggest to [run], or null when it runs the newest (or we cannot tell). A firmware that
     * came from a release is compared by the release dates; a build that is in no release (a test file) by its
     * build date against the release's day, so the same day's build of it does not count as older.
     */
    fun newerFor(run: RunningFirmware, releases: List<FirmwareFile>, needOta: Boolean = true): FirmwareFile? {
        val mine = releasesFor(run.env, releases, needOta)
        val newest = mine.maxByOrNull { it.publishedMillis } ?: return null
        if (newest.publishedMillis == 0L || same(newest, run)) return null
        val from = mine.firstOrNull { same(it, run) }
        return when {
            from != null -> newest.takeIf { it.publishedMillis > from.publishedMillis }
            run.builtMs > 0 -> newest.takeIf { it.publishedMillis >= run.builtMs + DAY_MS }
            else -> null
        }
    }

    /** What [run] is, for people: its release if one has it, else the ident's version. */
    fun currentLabel(run: RunningFirmware, releases: List<FirmwareFile>, needOta: Boolean = true): String =
        releasesFor(run.env, releases, needOta).firstOrNull { same(it, run) }?.let { releaseLabel(it) } ?: run.head

    /**
     * Every known repeater with a newer release, in the order of [known] (pinned and recently checked first).
     * [running] is what the OTA answers said (by key), [backups] the phone's backups.
     */
    fun find(
        known: List<KnownRepeaterRow>,
        running: Map<String, RunningFirmware>,
        backups: List<Backup>,
        releases: List<FirmwareFile>,
    ): List<RepeaterUpdate> {
        if (releases.isEmpty()) return emptyList()
        val envs = releases.map { it.env }.toSet()
        val newestBackup = backups.filter { it.kind == DeviceKind.REPEATER && it.deviceKey.isNotEmpty() && it.firmware.isNotBlank() }
            .groupBy { it.deviceKey }.mapValues { (_, l) -> l.maxByOrNull { it.time } }
        return known.mapNotNull { row ->
            val run = latest(running[row.key], newestBackup[row.key]?.let { fromBackup(it, envs) }) ?: return@mapNotNull null
            val target = newerFor(run, releases) ?: return@mapNotNull null
            RepeaterUpdate(row.key, row.name, currentLabel(run, releases), target)
        }
    }

    /**
     * The card shows unless it was hidden less than 7 days ago.
     */
    fun cardVisible(updates: List<RepeaterUpdate>, snoozedAt: Long, now: Long): Boolean =
        cardVisible(updates.isNotEmpty(), snoozedAt, now)

    fun cardVisible(has: Boolean, snoozedAt: Long, now: Long): Boolean =
        has && (snoozedAt == 0L || now - snoozedAt >= SNOOZE_MS || now < snoozedAt)

    // ---- the companion ----

    private val VERSION_COMMIT = Regex("-([0-9a-f]{7,40})$")

    /** "v1.18.0-c5-011bc81" -> "011bc81"; "" for a version without one (stock firmware). */
    fun versionCommit(version: String): String = VERSION_COMMIT.find(version.trim())?.groupValues?.get(1).orEmpty()

    /**
     * The companion's build env: the one the app wrote to it ([written]) when a release names it, else the one
     * Bluetooth companion env whose board its model names ("RAK WisMesh Tag"); null when none or several do.
     */
    fun companionEnv(model: String, written: String?, releases: List<FirmwareFile>): String? {
        // the releases a companion can be given: full ones with a file the flash screen writes (DFU / ESP32 image)
        val envs = releases.filter { it.hasDfu && !it.prerelease && !it.isBuild && !it.release.startsWith("boards-") }
            .map { it.env }.toSet()
        written?.let { w -> envs.firstOrNull { it.equals(w, ignoreCase = true) && BoardCheck.fitsCompanion(it) }?.let { return it } }
        if (model.isBlank()) return null
        val hits = envs.filter { BoardCheck.fitsCompanion(it) && BoardCheck.matches(it, model) == true }
        return hits.singleOrNull()
    }

    /**
     * The release to suggest to a companion: ours runs -> as a repeater (newer release of its board); stock
     * firmware ([CompanionRunning.stock]) -> our newest release for its board (moving it to the fork).
     */
    fun companionNewer(c: CompanionRunning, releases: List<FirmwareFile>): FirmwareFile? {
        if (c.stock) return releasesFor(c.env, releases, needOta = false).maxByOrNull { it.publishedMillis }
            ?.takeIf { it.publishedMillis > 0 }
        return newerFor(c.asRunning(), releases, needOta = false)
    }

    fun companionUpdate(saved: CompanionRunning?, releases: List<FirmwareFile>): CompanionUpdate? {
        if (saved == null || releases.isEmpty()) return null
        val env = companionEnv(saved.model, saved.env.ifEmpty { null }, releases) ?: return null
        val c = saved.copy(env = env)
        val t = companionNewer(c, releases) ?: return null
        val current = if (c.stock) c.head else currentLabel(c.asRunning(), releases, needOta = false)
        return CompanionUpdate(c.address, c.name, current, c.stock, t)
    }
}

/** What the companion at [address] ran when the app last connected to it. */
data class CompanionRunning(
    val address: String,
    val name: String,
    /** The env the app wrote to it ("" when unknown); the board is then read from [model]. */
    val env: String,
    /** Its manufacturer / model name ("RAK WisMesh Tag"). */
    val model: String,
    val commit: String,
    val builtMs: Long,
    /** Its version as it says it ("v1.18.0-c5-011bc81", "v1.18.0"). */
    val head: String,
    /** Upstream firmware (no `tempradio`): it is offered our release for its board. */
    val stock: Boolean,
    val seenMs: Long,
) {
    fun asRunning() = RunningFirmware(env, commit, "", builtMs, head, seenMs)

    fun toJson(): JSONObject = JSONObject().put("address", address).put("name", name).put("env", env).put("model", model)
        .put("commit", commit).put("built", builtMs).put("head", head).put("stock", stock).put("seen", seenMs)

    companion object {
        fun fromJson(o: JSONObject) = CompanionRunning(
            o.optString("address"), o.optString("name"), o.optString("env"), o.optString("model"), o.optString("commit"),
            o.optLong("built"), o.optString("head"), o.optBoolean("stock"), o.optLong("seen"),
        )
    }
}

/** The companion's newer firmware: what it runs and the release to write. */
data class CompanionUpdate(
    val address: String,
    val name: String,
    val current: String,
    val stock: Boolean,
    val target: FirmwareFile,
) {
    val targetLabel get() = RepeaterUpdates.releaseLabel(target)
}
