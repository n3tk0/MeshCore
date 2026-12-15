package io.github.n3tk0.loraota.tools

import io.github.n3tk0.loraota.backup.Backup
import io.github.n3tk0.loraota.backup.DeviceKind
import io.github.n3tk0.loraota.ota.HealthCheck
import io.github.n3tk0.loraota.ota.HealthSeverity
import io.github.n3tk0.loraota.ota.HealthStore
import io.github.n3tk0.loraota.ota.SelfTest
import io.github.n3tk0.loraota.ui.BatteryChem

/** How a repeater did at its last check (the same three colors as the Health Sweep). */
enum class KnownHealth { OK, WARN, DANGER, UNKNOWN }

/** What the last login read (its status): when, and the battery as the Overview showed it (a sensor's, else the board's). */
data class LastStatus(val timeMs: Long, val batteryV: Double?) {
    fun toJson(): org.json.JSONObject = org.json.JSONObject().put("t", timeMs).apply { if (batteryV != null) put("v", batteryV) }

    companion object {
        fun fromJson(o: org.json.JSONObject) = LastStatus(
            o.optLong("t"),
            if (o.has("v") && !o.isNull("v")) o.optDouble("v").takeIf { it.isFinite() } else null,
        )
    }
}

/** One line of the start screen's "My repeaters": everything known about it without a connection. */
data class KnownRepeaterRow(
    val key: String,
    val name: String,
    val pinned: Boolean,
    val batteryV: Double?,
    /** Only when the battery chemistry of this repeater is known: the percent from its volts. */
    val batteryPercent: Int?,
    val health: KnownHealth,
    /** What it runs: the newer of its last OTA answer and its latest backup that says one; "" when unknown. */
    val firmware: String,
    /** When it was last checked (a self test, a login's status or a backup, the newest); null: never. */
    val lastCheckedMs: Long?,
    val hasBackup: Boolean,
    val hasPassword: Boolean,
    /** When [batteryV] was read (a self test or a login's status); null: no reading. */
    val batteryAtMs: Long? = null,
)

object KnownRepeaters {
    /** The battery percent for [volts] at rest with the chemistry's own empty and full voltage. */
    fun percent(volts: Double, chem: BatteryChem): Int =
        (((volts - chem.emptyV) / (chem.fullV - chem.emptyV)).coerceIn(0.0, 1.0) * 100.0).let { Math.round(it).toInt() }

    fun healthOf(line: String): KnownHealth {
        val parsed = SelfTest.parse(line) ?: return KnownHealth.UNKNOWN
        val problems = HealthCheck.problems(HealthCheck.warnings(parsed, null))
        return when {
            problems.any { it.severity == HealthSeverity.DANGER } -> KnownHealth.DANGER
            problems.any { it.severity == HealthSeverity.WARN } || !parsed.ok -> KnownHealth.WARN
            else -> KnownHealth.OK
        }
    }

    /**
     * Repeaters known from what is kept on the phone: self tests, repeater backups, pins, kept passwords
     * and battery choices. A name alone (the companion's contacts) is not enough: it may be anything.
     * Pinned first, then the most recently checked, then by name.
     */
    fun build(
        health: Map<String, List<HealthStore.Record>>,
        backups: List<Backup>,
        pinned: Collection<String>,
        names: Map<String, String>,
        chems: Map<String, BatteryChem>,
        passwordKeys: Collection<String>,
        /** The status each login read, by key. */
        statuses: Map<String, LastStatus> = emptyMap(),
        /** What each one ran by its last LoRa OTA answer, by key. */
        running: Map<String, RunningFirmware> = emptyMap(),
        /** When each was removed from the list: left out until something newer is learned of it. */
        removed: Map<String, Long> = emptyMap(),
    ): List<KnownRepeaterRow> {
        val repBackups = backups.filter { it.kind == DeviceKind.REPEATER && it.deviceKey.isNotEmpty() }
            .groupBy { it.deviceKey }
        // only self tests count as proof of a repeater (the companion keeps other health lines)
        val tested = health.filter { (_, l) -> l.lastOrNull()?.let { SelfTest.parse(it.line) != null } == true }
        val keys = LinkedHashSet<String>().apply {
            addAll(tested.keys); addAll(repBackups.keys); addAll(pinned); addAll(passwordKeys); addAll(chems.keys)
            addAll(statuses.keys); addAll(running.keys)
        }.filter { it.isNotEmpty() }
        val pinnedSet = pinned.toSet()
        val pwSet = passwordKeys.toSet()
        val rows = keys.map { key ->
            val latest = tested[key]?.lastOrNull()
            val parsed = latest?.let { SelfTest.parse(it.line) }
            val mine = repBackups[key].orEmpty().sortedByDescending { it.time }
            val st = statuses[key]
            // the newer reading wins: a login's status after the last self test shows today's battery
            val fromStatus = st?.batteryV != null && (parsed?.batteryMv == null || latest == null || st.timeMs >= latest.time)
            val volts = if (fromStatus) st?.batteryV else parsed?.batteryMv?.let { it / 1000.0 }
            val voltsAt = if (fromStatus) st?.timeMs else latest?.time?.takeIf { volts != null }
            val chem = chems[key]
            val checked = listOfNotNull(latest?.time, mine.firstOrNull()?.time, st?.timeMs, running[key]?.seenMs).maxOrNull()
            val backupFw = mine.firstOrNull { it.firmware.isNotBlank() }
            val run = running[key]?.takeIf { it.ident.isNotBlank() }
            val firmware = if (run != null && (backupFw == null || run.seenMs >= backupFw.time)) run.ident
                else backupFw?.firmware.orEmpty()
            KnownRepeaterRow(
                key = key,
                name = names[key]?.takeIf { it.isNotBlank() } ?: mine.firstOrNull { it.deviceName.isNotBlank() }?.deviceName
                    ?: key.take(8),
                pinned = key in pinnedSet,
                batteryV = volts,
                batteryPercent = when {
                    volts == null -> null
                    // as the Overview showed it (Li-ion until another is picked)
                    fromStatus -> io.github.n3tk0.loraota.ui.StatusFormat.percent(volts, chem ?: BatteryChem.LI_ION)
                    chem != null -> percent(volts, chem)
                    else -> null
                },
                batteryAtMs = voltsAt,
                health = latest?.let { healthOf(it.line) } ?: KnownHealth.UNKNOWN,
                firmware = firmware,
                lastCheckedMs = checked,
                hasBackup = mine.isNotEmpty(),
                hasPassword = key in pwSet,
            )
        }
        // a removed one comes back only with news after the removal (a login, a self test, a backup), a pin or a password
        val shown = rows.filter { r ->
            val at = removed[r.key] ?: return@filter true
            r.pinned || r.hasPassword || (r.lastCheckedMs ?: 0L) > at
        }
        return shown.sortedWith(
            compareByDescending<KnownRepeaterRow> { it.pinned }
                .thenByDescending { it.lastCheckedMs ?: Long.MIN_VALUE }
                .thenBy { it.name.lowercase() },
        )
    }
}
