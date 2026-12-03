package io.github.n3tk0.loraota.tools

import io.github.n3tk0.loraota.backup.Backup
import io.github.n3tk0.loraota.backup.DeviceKind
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
) {
    fun toJson(): JSONObject = JSONObject().put("env", env).put("commit", commit).put("sha", sha)
        .put("built", builtMs).put("head", head).put("seen", seenMs)

    companion object {
        fun fromJson(o: JSONObject) = RunningFirmware(
            o.optString("env"), o.optString("commit"), o.optString("sha"),
            o.optLong("built"), o.optString("head"), o.optLong("seen"),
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

    private val BUILD_DATE = Regex("""\b(\d{1,2}-[A-Za-z]{3}-\d{4})\b""")
    private val COMMIT = Regex("^[0-9a-f]{7,40}$")
    private val DATE_FMT = DateTimeFormatter.ofPattern("d-MMM-yyyy", Locale.ENGLISH)

    /** "repeaters-v1.18.0-r4" -> "v1.18.0-r4"; a release without that prefix stays as it is. */
    fun releaseLabel(f: FirmwareFile): String {
        val tag = f.release
        val dash = tag.indexOf("-v")
        return if (dash > 0) tag.substring(dash + 1) else tag.ifEmpty { f.version }
    }

    fun buildDateMs(text: String): Long = BUILD_DATE.find(text)?.groupValues?.get(1)?.let {
        runCatching { LocalDate.parse(it, DATE_FMT).atStartOfDay().toInstant(ZoneOffset.UTC).toEpochMilli() }
            .getOrNull()
    } ?: 0L

    /** What the LoRa OTA answer says; null when the ident names no board (stock or very old firmware). */
    fun fromIdent(ident: String, sha: String, now: Long): RunningFirmware? {
        val id = OtaProtocol.parseIdent(ident)
        val env = id.board.substringBefore(' ').trim()
        if (env.isEmpty()) return null
        return RunningFirmware(env, id.commit?.takeIf { it != "local" }.orEmpty(), sha.lowercase(),
            buildDateMs(id.head), id.head.substringBefore(' '), now)
    }

    /**
     * What a backup says: its firmware is the ident with '|' made a space ("<version> <date> <commit> <env>").
     * The env is the word that a release names as a board ([envs]); none: null (stock firmware's `ver` line).
     */
    fun fromBackup(b: Backup, envs: Collection<String>): RunningFirmware? {
        if (b.kind != DeviceKind.REPEATER || b.firmware.isBlank()) return null
        val words = b.firmware.trim().split(Regex("\\s+"))
        val env = words.firstOrNull { w -> envs.any { it.equals(w, ignoreCase = true) } } ?: return null
        val commit = words.firstOrNull { COMMIT.matches(it) }.orEmpty()
        return RunningFirmware(env, commit, "", buildDateMs(b.firmware), words.first(), b.time)
    }

    /** The newer of what the OTA answer and the newest backup say. */
    fun latest(a: RunningFirmware?, b: RunningFirmware?): RunningFirmware? = when {
        a == null -> b
        b == null -> a
        else -> if (b.seenMs > a.seenMs) b else a
    }

    /** Full releases of our fork for [env] that can go on over LoRa: no pre-release, no "boards-N", no app build. */
    fun releasesFor(env: String, releases: List<FirmwareFile>): List<FirmwareFile> = releases.filter {
        it.hasLoraOta && !it.prerelease && !it.isBuild && !it.release.startsWith("boards-") &&
            it.env.equals(env, ignoreCase = true)
    }

    private fun same(f: FirmwareFile, run: RunningFirmware): Boolean =
        (run.sha.isNotEmpty() && f.sha256.equals(run.sha, ignoreCase = true)) ||
            (run.commit.isNotEmpty() && f.commit.isNotEmpty() &&
                (run.commit.startsWith(f.commit, ignoreCase = true) || f.commit.startsWith(run.commit, ignoreCase = true)))

    /**
     * The release to suggest to [run], or null when it runs the newest (or we cannot tell). A firmware that
     * came from a release is compared by the release dates; a build that is in no release (a test file) by its
     * build date against the release's day, so the same day's build of it does not count as older.
     */
    fun newerFor(run: RunningFirmware, releases: List<FirmwareFile>): FirmwareFile? {
        val mine = releasesFor(run.env, releases)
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
    fun currentLabel(run: RunningFirmware, releases: List<FirmwareFile>): String =
        releasesFor(run.env, releases).firstOrNull { same(it, run) }?.let { releaseLabel(it) } ?: run.head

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
        updates.isNotEmpty() && (snoozedAt == 0L || now - snoozedAt >= SNOOZE_MS || now < snoozedAt)
}
