package io.github.n3tk0.loraota.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.CheckCircle
import androidx.compose.material.icons.filled.Info
import androidx.compose.material.icons.filled.Refresh
import androidx.compose.material.icons.filled.KeyboardArrowDown
import androidx.compose.material.icons.filled.KeyboardArrowUp
import androidx.compose.material.icons.filled.Share
import androidx.compose.material.icons.filled.Warning
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.Checkbox
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import io.github.n3tk0.loraota.backup.DeviceKind
import io.github.n3tk0.loraota.ota.BattSave
import io.github.n3tk0.loraota.ota.BattCapacity
import io.github.n3tk0.loraota.ota.HealthStore
import io.github.n3tk0.loraota.ota.BootloaderInfo
import io.github.n3tk0.loraota.ota.HealthCheck
import io.github.n3tk0.loraota.ota.HealthProblem
import io.github.n3tk0.loraota.ota.HealthSeverity
import io.github.n3tk0.loraota.ota.HealthWarning
import io.github.n3tk0.loraota.ota.HistorySeries
import io.github.n3tk0.loraota.ota.SelfTest
import java.text.DateFormat
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/** Saves a chart as CSV: (series, label, unit, suggested file name); the platform asks where. */
typealias CsvExport = (HistorySeries, String, String, String) -> Unit

/** What the Health page shows and does: the app's AppViewModel and the Windows program's model. */
interface HealthUi {
    val busy: Boolean
    val healthKind: DeviceKind
    val healthDeviceName: String
    /** false: a stock companion cannot read the repeater's console (no self test). */
    val canReadRepeater: Boolean?
    val selfTest: SelfTest?
    val selfTestMissing: Boolean
    val bootloaderInfo: BootloaderInfo?
    val healthWarnings: List<HealthWarning>
    val healthRecords: List<HealthStore.Record>
    val batteryChem: BatteryChem
    val battSave: BattSave?
    val battCapacity: BattCapacity?
    val battGauge: Boolean
    var battChecked: Boolean
    /** Grows on each open / refresh: the open charts close. */
    val healthGeneration: Int
    val historyMissing: Boolean
    val historyRing: Int
    val historyCache: Map<Pair<Int, Int>, HistorySeries>
    val loadingHistoryKey: Pair<Int, Int>?
    val queuedHistoryKeys: List<Pair<Int, Int>>
    fun refreshHealth(): Any?
    /** Leaves the page (an older firmware's card leads to the update). */
    fun closeHealth()
    fun applyBattSave()
    fun setBattSave(on: Boolean): Any?
    fun setBattCapacity(mah: Int): Any?
    fun loadHistoryField(ring: Int, field: Int)
    fun setHistoryRing(ring: Int, openFields: Collection<Int>)
    /** Sets the clock of the page's device: its history had none. */
    fun syncHistoryClock()
}

/**
 * A device's health:
 * 1) Summary (all good or problems + self test in words)
 * 2) Expandable History section with lazy per-metric chart cards (fetched from firmware only when expanded)
 * 3) Expandable Past Checks kept on this phone
 * 4) Collapsible Battery & power-saving settings (`battsave` / capacity) at the bottom
 */
@Composable
fun HealthScreen(vm: HealthUi, diagnose: @Composable () -> Unit = {}, exportCsv: CsvExport? = null) {
    val repeater = vm.healthKind == DeviceKind.REPEATER
    // an older firmware has neither: one card that says so, and the way to the update
    if (repeater && vm.selfTestMissing && vm.historyMissing) {
        OldFirmwareCard(vm)
        if (vm.healthRecords.size > 1) PastChecks(vm)
        return
    }
    val problems = HealthCheck.problems(vm.healthWarnings)
    if (repeater) {
        if (vm.canReadRepeater == false) InfoCard(str("health_no_capture"))
        if (vm.selfTestMissing) InfoCard(str("health_no_selftest"))
    }
    // the one thing to do first: a big button; under it the last result as one row, as in the fleet check
    Button(onClick = { vm.refreshHealth() }, enabled = !vm.busy, modifier = Modifier.fillMaxWidth().height(52.dp)) {
        Icon(Icons.Default.Refresh, null, modifier = Modifier.size(20.dp))
        Spacer(Modifier.width(8.dp))
        Text(str(if (repeater) "health_check_now" else "health_refresh_companion"), style = MaterialTheme.typography.titleMedium)
    }
    if (vm.selfTest != null || problems.isNotEmpty()) SummaryCard(vm.selfTest, problems, vm.healthRecords.lastOrNull()?.time, vm.batteryChem)
    else if (repeater && !vm.busy) LastResultRow(
        Icons.Default.Info, MaterialTheme.colorScheme.onSurfaceVariant, str("health_not_checked"), null, null, null,
    )
    vm.bootloaderInfo?.takeIf { it.kind != BootloaderInfo.Kind.NOT_NRF52 }?.let { BootloaderCard(it) }
    diagnose()
    HistorySection(vm, defaultExpanded = !repeater || vm.canReadRepeater == false, exportCsv)
    if (repeater && vm.healthRecords.size > 1) PastChecks(vm)
    if (repeater) {
        val battIssue = HealthWarning.BATTERY_STEP in vm.healthWarnings || HealthWarning.FAST_DRAIN in vm.healthWarnings
        vm.battSave?.let { BatteryCard(vm, it, defaultExpanded = battIssue) }
    }
    Text(
        str(if (repeater) "health_hint_repeater" else "health_hint_companion"),
        style = MaterialTheme.typography.bodySmall,
        color = MaterialTheme.colorScheme.onSurfaceVariant,
    )
}

private fun volts(mv: Int) = String.format(Locale.ROOT, "%.2f V", mv / 1000.0)

/**
 * Collapsible battery & power-saving settings card at the bottom of HealthScreen.
 */
@Composable
private fun BatteryCard(vm: HealthUi, b: BattSave, defaultExpanded: Boolean) {
    var expanded by rememberSaveable(vm.healthDeviceName, defaultExpanded) { mutableStateOf(defaultExpanded) }
    val rec = BattSave.recommended(vm.battChecked)
    @Composable fun steps(low: Int, crit: Int, off: Int) = str(
        "batt_steps",
        volts(low),
        volts(crit),
        if (off == 0) str("batt_off_unused") else volts(off),
    )
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.fillMaxWidth()) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                modifier = Modifier
                    .fillMaxWidth()
                    .clickable { expanded = !expanded }
                    .padding(12.dp),
            ) {
                Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                    Text(str("batt_title"), style = MaterialTheme.typography.titleMedium)
                    Text(
                        if (b.enabled) str("batt_on_step", powerStep(b.step))
                        else str("hv_off"),
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
                Icon(
                    if (expanded) Icons.Default.KeyboardArrowUp else Icons.Default.KeyboardArrowDown,
                    contentDescription = null,
                    tint = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
            if (expanded) {
                HorizontalDivider()
                Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    HealthRow(
                        str("batt_now"),
                        if (b.enabled) str("batt_on_step", powerStep(b.step)) + "\n" + steps(b.low, b.crit, b.off)
                        else str("hv_off"),
                    )
                    HealthRow(str("batt_suggested"), steps(rec.first, rec.second, rec.third))
                    if (b.external) {
                        Text(
                            str("batt_external"),
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    }
                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        modifier = Modifier
                            .fillMaxWidth()
                            .clickable(enabled = !vm.busy && !vm.battGauge) { vm.battChecked = !vm.battChecked },
                    ) {
                        Checkbox(checked = vm.battChecked, onCheckedChange = { vm.battChecked = it }, enabled = !vm.busy && !vm.battGauge)
                        Text(
                            str(if (vm.battGauge) "batt_checked_ina" else "batt_checked", volts(b.mv)),
                            style = MaterialTheme.typography.bodyMedium,
                        )
                    }
                    if (!vm.battChecked) {
                        Text(
                            str("batt_why_no_off"),
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    }
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        Button(onClick = { vm.applyBattSave() }, enabled = !vm.busy && !b.matches(rec)) {
                            Text(str("batt_apply"))
                        }
                        TextButton(onClick = { vm.setBattSave(!b.enabled) }, enabled = !vm.busy) {
                            Text(str(if (b.enabled) "batt_turn_off" else "batt_turn_on"))
                        }
                    }
                    if (vm.battGauge) {
                        HorizontalDivider(Modifier.padding(vertical = 4.dp))
                        val c = vm.battCapacity
                        HealthRow(
                            str("batt_capacity"),
                            when {
                                c == null || c.mah == 0 -> str("batt_cap_unknown")
                                c.learnt -> str("batt_cap_learnt", c.mah)
                                else -> str("batt_cap_set", c.mah)
                            },
                        )
                        var text by rememberSaveable(c?.mah) { mutableStateOf(if (c == null || c.mah == 0) "" else c.mah.toString()) }
                        Text(
                            str("batt_cap_hint"),
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            OutlinedTextField(
                                text, { text = it.filter(Char::isDigit).take(5) }, Modifier.weight(1f), singleLine = true,
                                label = { Text("mAh") }, keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
                            )
                            val mah = text.toIntOrNull()
                            OutlinedButton(
                                onClick = { vm.setBattCapacity(mah ?: 0) },
                                enabled = !vm.busy && (mah == null || mah <= 60000) && (mah ?: 0) != (c?.mah ?: 0),
                            ) {
                                Text(str(if (mah == null || mah == 0) "batt_cap_learn" else "batt_cap_save"))
                            }
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun OldFirmwareCard(vm: HealthUi) {
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Text(str("health_old_firmware"), style = MaterialTheme.typography.titleMedium)
            Text(str("health_old_firmware_more"), style = MaterialTheme.typography.bodyMedium)
            Button(onClick = { vm.closeHealth() }, enabled = !vm.busy) { Text(str("health_to_update")) }
        }
    }
}

private fun warningText(p: HealthProblem) = when (p.warning) {
    HealthWarning.RADIO -> "hw_radio"
    HealthWarning.I2C_OFF -> if (p.isNew) "hw_i2c_off_new" else "hw_i2c_off"
    HealthWarning.I2C_STUCK -> "hw_i2c_stuck"
    HealthWarning.QSPI -> "hw_qspi"
    HealthWarning.BUSY_LINE -> "hw_busy"
    HealthWarning.BATTERY_STEP -> "hw_battery_step"
    HealthWarning.NEW_FIRMWARE -> "hw_new_firmware"
    HealthWarning.FRESH_FIRMWARE -> "hw_fresh_firmware"
    HealthWarning.I2C_NEW_OFF -> "hw_i2c_off_new"
    HealthWarning.FAST_DRAIN -> "hw_fast_drain"
    HealthWarning.FS_DAMAGED -> "hw_fs_damaged"
    HealthWarning.FS_TROUBLE -> "hw_fs_trouble"
    HealthWarning.FS_FIXED -> "hw_fs_fixed"
    HealthWarning.FS_RAM -> "hw_fs_ram"
}

/** What the summary's title names: "Има проблем: I2C, батерия". */
private fun shortName(w: HealthWarning) = when (w) {
    HealthWarning.RADIO, HealthWarning.BUSY_LINE -> "hs_radio"
    HealthWarning.I2C_OFF, HealthWarning.I2C_STUCK, HealthWarning.I2C_NEW_OFF -> "hs_i2c"
    HealthWarning.QSPI -> "hs_qspi"
    HealthWarning.BATTERY_STEP, HealthWarning.FAST_DRAIN -> "hs_battery"
    HealthWarning.NEW_FIRMWARE, HealthWarning.FRESH_FIRMWARE -> "hs_firmware"
    HealthWarning.FS_DAMAGED, HealthWarning.FS_TROUBLE, HealthWarning.FS_FIXED, HealthWarning.FS_RAM -> "hs_fs"
}

/** Amber for "degraded, it tries again": not in the Material scheme. */
@Composable
private fun warnColor() = amberColors().accent

/** One row, as in the fleet check: an icon, what it says, when, and the battery as a chip. */
@Composable
private fun LastResultRow(icon: ImageVector, tint: Color, title: String, whenText: String?, battery: String?, percent: Int?) {
    Card(Modifier.fillMaxWidth()) {
        Row(Modifier.padding(12.dp), verticalAlignment = Alignment.CenterVertically) {
            Icon(icon, null, tint = tint, modifier = Modifier.size(24.dp))
            Spacer(Modifier.width(10.dp))
            Column(Modifier.weight(1f)) {
                Text(title, style = MaterialTheme.typography.titleMedium, color = tint)
                if (whenText != null) Text(whenText, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            if (battery != null) BatteryChip(battery, percent)
        }
    }
}

@Composable
private fun SummaryCard(t: SelfTest?, problems: List<HealthProblem>, checkedMs: Long?, chem: BatteryChem) {
    val danger = problems.filter { it.severity == HealthSeverity.DANGER }
    val warn = problems.filter { it.severity == HealthSeverity.WARN }
    val worst = if (danger.isNotEmpty()) danger else warn
    val names = worst.map { str(shortName(it.warning)) }.distinct().joinToString(", ")
    val (title, color) = when {
        danger.isNotEmpty() -> str("health_problem", names) to MaterialTheme.colorScheme.error
        warn.isNotEmpty() -> str("health_attention", names) to warnColor()
        else -> str("health_ok") to successColors().accent
    }
    // the repeater's own percent, else from its volts by its chemistry (as the fleet sweep does)
    val batteryPct = t?.let { st -> st.batteryPercent ?: st.batteryMv?.let { StatusFormat.percent(it / 1000.0, chem) } }
    val battery = t?.let { st ->
        val v = st.batteryMv?.let { String.format(Locale.ROOT, "%.2f V", it / 1000.0) }
        val p = batteryPct?.let { "$it%" }
        listOfNotNull(v, p).joinToString(" · ").ifEmpty { null }
    }
    LastResultRow(
        if (worst.isEmpty()) Icons.Default.CheckCircle else Icons.Default.Warning, color, title,
        checkedMs?.let { checkedText(it) }, battery, batteryPct,
    )
    if (problems.isEmpty() && t == null) return
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            for (p in problems) {
                val tint = when (p.severity) {
                    HealthSeverity.DANGER -> MaterialTheme.colorScheme.error
                    HealthSeverity.WARN -> warnColor()
                    HealthSeverity.INFO -> MaterialTheme.colorScheme.onSurfaceVariant
                }
                Row(verticalAlignment = Alignment.Top) {
                    Icon(
                        if (p.severity == HealthSeverity.INFO) Icons.Default.Info else Icons.Default.Warning, null,
                        tint = tint, modifier = Modifier.size(18.dp),
                    )
                    Spacer(Modifier.width(8.dp))
                    Text(str(warningText(p)), style = MaterialTheme.typography.bodyMedium)
                }
            }
            if (t != null) {
                if (problems.isNotEmpty()) HorizontalDivider(Modifier.padding(vertical = 4.dp))
                SelfTestRows(t)
            }
        }
    }
}

/** The self test in words, e.g. "works · received 1240 · sent 310 · noise −112 dBm". */
@Composable
private fun SelfTestRows(t: SelfTest) {
    val v = t.values
    val radio = buildList {
        v["radio"]?.let { add(str(if (it == "bad") "hv_not_working" else "hv_working")) }
        v["rx"]?.let { add(str("hv_rx", it)) }
        v["tx"]?.let { add(str("hv_tx", it)) }
        v["nf"]?.toIntOrNull()?.let { add(str("hv_noise", it.toString().replace('-', '−'))) }
    }
    if (radio.isNotEmpty()) HealthRow(str("health_radio"), radio.joinToString(" · "))
    v["i2c"]?.let { i2c ->
        HealthRow(
            str("health_sensors"),
            when {
                i2c == "stuck" -> str("hv_bus_stuck")
                i2c.startsWith("off") -> (i2c.substringAfter(':', "1").toIntOrNull() ?: 1).let {
                    plural("hv_sensors_off", it, it)
                }
                else -> str("hv_fine")
            },
        )
    }
    v["qspi"]?.let { HealthRow(str("health_flash"), str(if (it == "ok") "hv_fine" else "hv_no_answer")) }
    t.fs?.let { fs ->
        HealthRow(
            str("health_internal_flash"),
            when {
                fs.inRam -> str("hv_fs_ram")
                fs.damaged -> str("hv_fs_damaged")
                fs.freeKb != null -> str("hv_fs_free", fs.freeKb)
                else -> str("hv_fine")
            } + (if (fs.fixed) " · " + str("hv_fs_fixed") else ""),
        )
    }
    // volts and percent are in the chip above the card: only what it does not show is here
    val batt = buildList {
        when (val h = t.hoursLeft) {
            null -> {}
            -2 -> add(str("health_charging"))
            else -> add(str("health_left", h))
        }
    }
    if (batt.isNotEmpty()) HealthRow(str("health_battery"), batt.joinToString(" · "))
    v["day"]?.let { d ->
        val inMah = d.substringBefore('/').removePrefix("+")
        val outMah = d.substringAfter('/', "").removePrefix("-")
        HealthRow(str("health_today"), str("hv_day", inMah, outMah))
    }
    v["mail"]?.let { HealthRow(str("health_mailbox"), if (it == "off") str("health_off") else it) }
    v["ota"]?.let { o ->
        val on = str(if (o.startsWith("on")) "hv_on" else "hv_off")
        HealthRow(
            "LoRa OTA",
            when {
                o.endsWith(",new") -> on + " · " + str("health_unconfirmed")
                o.endsWith(",fresh") -> on + " · " + str("health_fresh")
                else -> on
            },
        )
    }
    t.powerStep?.let { HealthRow(str("health_power"), powerStep(it)) }
    v["up"]?.let { up ->
        val m = Regex("(\\d+)d(\\d+)h").matchEntire(up)
        HealthRow(
            str("health_uptime"),
            if (m != null) str("hv_uptime", m.groupValues[1].toInt(), m.groupValues[2].toInt()) else up,
        )
    }
}

/** What INFO_UF2.TXT says, read by the firmware (`bootloader`): ours or another one, and its version. */
@Composable
private fun BootloaderCard(b: BootloaderInfo) {
    val ours = b.kind == BootloaderInfo.Kind.OURS
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Icon(
                    if (ours) Icons.Default.CheckCircle else Icons.Default.Info, null,
                    tint = if (ours) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.size(20.dp),
                )
                Spacer(Modifier.width(8.dp))
                Text(
                    str(
                        when {
                            b.gdfu -> "bl_gdfu"   // also by its version text
                            b.kind == BootloaderInfo.Kind.OURS -> "bl_ours"
                            b.kind == BootloaderInfo.Kind.OTAFIX -> "bl_otafix"
                            b.kind == BootloaderInfo.Kind.ADAFRUIT -> "bl_adafruit"
                            b.kind == BootloaderInfo.Kind.NONE -> "bl_none"
                            else -> "bl_other"
                        }
                    ),
                    style = MaterialTheme.typography.titleMedium,
                )
            }
            b.version?.let { HealthRow(str("bl_version"), it) }
            b.board?.let { HealthRow(str("bl_board"), it.replace('_', ' ')) }
            b.date?.let { HealthRow(str("bl_date"), it) }
            b.softDevice?.let { HealthRow("SoftDevice", it) }
            if (ours) {
                HealthRow(
                    str("bl_protection"),
                    str(if (b.rollback) "bl_feat_rollback" else if (b.staged) "bl_feat_staged" else "hv_off"),
                )
            }
            val hint = when {
                b.gdfu -> "bl_hint_gdfu"
                b.kind == BootloaderInfo.Kind.OURS -> null
                b.kind == BootloaderInfo.Kind.OTAFIX -> "bl_hint_otafix"
                else -> "bl_hint_other"
            }
            hint?.let {
                Text(str(it), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
        }
    }
}

@Composable
private fun powerStep(s: String) = str(
    when (s) {
        "low" -> "ps_low"
        "critical" -> "ps_critical"
        "norelay" -> "ps_norelay"
        "off" -> "ps_off"
        else -> "ps_normal"
    }
)

@Composable
private fun HealthRow(label: String, value: String) {
    Row(Modifier.fillMaxWidth()) {
        Text(
            label, modifier = Modifier.weight(0.35f), style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        Text(value, modifier = Modifier.weight(0.65f), style = MaterialTheme.typography.bodyMedium)
    }
}

/** The fields a graph can show, with their unit. */
private val FIELDS = listOf(
    HistorySeries.F_BATT_PCT to "hf_batt_pct",
    HistorySeries.F_BATT_MV to "hf_batt_v",
    HistorySeries.F_CURRENT_MA to "hf_current",
    HistorySeries.F_TEMP_DC to "hf_temp",
    HistorySeries.F_HUMIDITY to "hf_humidity",
    HistorySeries.F_PRESSURE to "hf_pressure",
    HistorySeries.F_NOISE_DBM to "hf_noise",
    HistorySeries.F_RX to "hf_rx",
    HistorySeries.F_TX to "hf_tx",
    HistorySeries.F_AIR_TX_S to "hf_air",
)

private fun unit(field: Int) = when (field) {
    HistorySeries.F_BATT_PCT, HistorySeries.F_HUMIDITY -> "%"
    HistorySeries.F_BATT_MV -> "V"
    HistorySeries.F_CURRENT_MA -> "mA"
    HistorySeries.F_TEMP_DC -> "°C"
    HistorySeries.F_PRESSURE -> "hPa"
    HistorySeries.F_NOISE_DBM -> "dBm"
    HistorySeries.F_AIR_TX_S -> "s"
    else -> ""
}

private fun format(field: Int, v: Int): String {
    val d = HistorySeries.display(field, v)
    val text = when (field) {
        HistorySeries.F_BATT_MV -> String.format(Locale.ROOT, "%.2f", d)
        HistorySeries.F_TEMP_DC, HistorySeries.F_PRESSURE -> String.format(Locale.ROOT, "%.1f", d)
        else -> d.toInt().toString()
    }
    return "$text ${unit(field)}".trim()
}

/**
 * Expandable "History" section with individual collapsible chart cards.
 * Each chart stays closed by default and fetches its telemetry series from firmware only when opened.
 */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun HistorySection(vm: HealthUi, defaultExpanded: Boolean, exportCsv: CsvExport?) {
    var historyOpen by rememberSaveable(vm.healthDeviceName, defaultExpanded) { mutableStateOf(defaultExpanded) }
    var expandedFields by rememberSaveable(vm.healthDeviceName, vm.healthGeneration) { mutableStateOf(emptyList<Int>()) }
    Card(Modifier.fillMaxWidth()) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            modifier = Modifier
                .fillMaxWidth()
                .clickable { historyOpen = !historyOpen }
                .padding(12.dp),
        ) {
            Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                Text(str("health_history"), style = MaterialTheme.typography.titleMedium)
                Text(
                    if (vm.historyMissing) str("health_no_history")
                    else str("health_history_subtitle"),
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
            Icon(
                if (historyOpen) Icons.Default.KeyboardArrowUp else Icons.Default.KeyboardArrowDown,
                contentDescription = null,
                tint = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
    }

    if (!historyOpen || vm.historyMissing) return

    val rings = listOf(
        HistorySeries.RING_DAY to "health_24h",
        HistorySeries.RING_WEEK to "health_week",
    )
    SingleChoiceSegmentedButtonRow(Modifier.fillMaxWidth()) {
        for ((i, pair) in rings.withIndex()) {
            val (ring, labelRes) = pair
            SegmentedButton(
                selected = vm.historyRing == ring,
                onClick = { vm.setHistoryRing(ring, expandedFields) },
                enabled = !vm.busy,
                shape = SegmentedButtonDefaults.itemShape(i, rings.size),
            ) {
                Text(str(labelRes), maxLines = 1)
            }
        }
    }

    // Filter to metrics supported by the device once any loaded series tells us its field bitmask
    val masks = vm.historyCache.values.mapNotNull { it.fields }
    val hasMask = masks.fold(0) { a, m -> a or m }.takeIf { it != 0 }

    // once for the section: any series of this ring recorded without a set clock
    if (vm.historyCache.any { (k, v) -> k.first == vm.historyRing && k.second in expandedFields && v.clockUnknown && v.values.any { it != null } }) {
        ClockNote(vm)
    }

    for ((field, nameRes) in FIELDS) {
        val isExpanded = field in expandedFields
        if (hasMask != null && hasMask and (1 shl field) == 0 && !isExpanded) continue
        val key = vm.historyRing to field
        val series = vm.historyCache[key]
        val isLoading = vm.loadingHistoryKey == key || key in vm.queuedHistoryKeys
        val canStartLoad = !vm.busy || vm.loadingHistoryKey != null
        val lastVal = series?.values?.lastOrNull { it != null }
        val metricLabel = str(nameRes)

        Card(Modifier.fillMaxWidth()) {
            Column(Modifier.fillMaxWidth()) {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    modifier = Modifier
                        .fillMaxWidth()
                        .clickable {
                            val next = !isExpanded
                            expandedFields = if (next) expandedFields + field else expandedFields - field
                            if (next && series == null && canStartLoad) {
                                vm.loadHistoryField(vm.historyRing, field)
                            }
                        }
                        .padding(horizontal = 12.dp, vertical = 10.dp),
                ) {
                    Text(
                        metricLabel,
                        style = MaterialTheme.typography.titleSmall,
                        modifier = Modifier.weight(1f),
                    )
                    if (lastVal != null) {
                        Surface(
                            color = MaterialTheme.colorScheme.secondaryContainer,
                            shape = MaterialTheme.shapes.small,
                        ) {
                            Text(
                                format(field, lastVal),
                                modifier = Modifier.padding(horizontal = 8.dp, vertical = 2.dp),
                                style = MaterialTheme.typography.labelSmall,
                                color = MaterialTheme.colorScheme.onSecondaryContainer,
                            )
                        }
                        Spacer(Modifier.width(6.dp))
                    }
                    Icon(
                        if (isExpanded) Icons.Default.KeyboardArrowUp else Icons.Default.KeyboardArrowDown,
                        contentDescription = null,
                        tint = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
                if (isExpanded) {
                    HorizontalDivider()
                    Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                        when {
                            isLoading -> {
                                LinearProgressIndicator(Modifier.fillMaxWidth())
                                Text(
                                    str("health_loading"),
                                    style = MaterialTheme.typography.bodySmall,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                )
                            }
                            series == null -> {
                                Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth()) {
                                    Text(
                                        str(if (vm.busy) "health_loading" else "health_not_loaded"),
                                        style = MaterialTheme.typography.bodySmall,
                                        modifier = Modifier.weight(1f),
                                    )
                                    TextButton(
                                        onClick = { vm.loadHistoryField(vm.historyRing, field) },
                                        enabled = !vm.busy,
                                    ) {
                                        Text(str("releases_retry"))
                                    }
                                }
                            }
                            series.values.none { it != null } -> {
                                Text(str("health_no_values"), style = MaterialTheme.typography.bodyMedium)
                            }
                            else -> {
                                Chart(series)
                                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.End) {
                                    if (exportCsv != null) TextButton(onClick = {
                                        val dev = vm.healthDeviceName.replace(Regex("[^A-Za-z0-9._-]"), "_").ifEmpty { "device" }
                                        val ringTag = if (series.ring == HistorySeries.RING_DAY) "24h" else "7d"
                                        exportCsv(series, metricLabel, unit(series.field), "${dev}_f${series.field}_$ringTag.csv")
                                    }) {
                                        Icon(Icons.Default.Share, null, modifier = Modifier.size(16.dp))
                                        Spacer(Modifier.width(4.dp))
                                        Text(str("health_export_csv"))
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

/** The node took these samples without a set clock: the times shown are a guess; its clock can be set from here. */
@Composable
private fun ClockNote(vm: HealthUi) {
    Surface(color = MaterialTheme.colorScheme.surfaceVariant, shape = MaterialTheme.shapes.small, modifier = Modifier.fillMaxWidth()) {
        Column(Modifier.padding(10.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
            Text(
                str("history_clock_unknown"),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
            TextButton(onClick = { vm.syncHistoryClock() }, enabled = !vm.busy) {
                Text(str("history_clock_sync"))
            }
        }
    }
}

@Composable
private fun Chart(s: HistorySeries) {
    val known = s.values.filterNotNull()
    val lo = known.min()
    val hi = known.max()
    val line = MaterialTheme.colorScheme.primary
    val fill = MaterialTheme.colorScheme.primary.copy(alpha = 0.16f)
    val grid = MaterialTheme.colorScheme.outlineVariant
    val locale = LocalUiText.current.locale
    val axisFmt = remember(locale) { SimpleDateFormat("dd.MM HH:mm", locale) }
    val inspectFmt = remember(locale) { DateFormat.getDateTimeInstance(DateFormat.SHORT, DateFormat.SHORT, locale) }
    var selectedIdx by remember(s) { mutableStateOf<Int?>(null) }

    val inspectedIdx = selectedIdx?.takeIf { it in s.values.indices && s.values[it] != null }
    Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth()) {
        if (inspectedIdx != null) {
            val v = s.values[inspectedIdx]!!
            val t = s.estTimeOf(inspectedIdx)
            val stamp = when {
                t == null -> "#$inspectedIdx"
                s.clockUnknown -> "≈ " + inspectFmt.format(Date(t * 1000))
                else -> inspectFmt.format(Date(t * 1000))
            }
            Text(
                "$stamp · ${format(s.field, v)}",
                style = MaterialTheme.typography.titleSmall,
                color = MaterialTheme.colorScheme.primary,
                modifier = Modifier.weight(1f),
            )
            TextButton(onClick = { selectedIdx = null }) { Text(str("build_close")) }
        } else {
            Text(
                str("health_range", format(s.field, lo), format(s.field, hi)),
                style = MaterialTheme.typography.bodySmall,
                modifier = Modifier.weight(1f),
            )
            Text(
                str("health_last", format(s.field, s.values.lastOrNull { it != null } ?: lo)),
                style = MaterialTheme.typography.bodySmall,
            )
        }
    }
    Canvas(
        Modifier
            .fillMaxWidth()
            .height(170.dp)
            .pointerInput(s) {
                awaitPointerEventScope {
                    while (true) {
                        val event = awaitPointerEvent()
                        val change = event.changes.firstOrNull() ?: continue
                        if (change.pressed && size.width > 0 && s.values.isNotEmpty()) {
                            val rawIdx = ((change.position.x / size.width) * (s.values.size - 1)).toInt()
                                .coerceIn(0, s.values.size - 1)
                            // snap to nearest non-null sample
                            val nearest = s.values.indices.filter { s.values[it] != null }
                                .minByOrNull { kotlin.math.abs(it - rawIdx) }
                            selectedIdx = nearest
                        }
                    }
                }
            }
    ) {
        val n = s.values.size
        val span = (hi - lo).coerceAtLeast(1).toFloat()
        val pad = 6.dp.toPx()
        fun x(i: Int) = if (n <= 1) size.width / 2 else i * size.width / (n - 1)
        fun y(v: Int) = pad + (size.height - 2 * pad) * (1 - (v - lo) / span)
        for (k in 0..2) {
            val gy = pad + (size.height - 2 * pad) * k / 2
            drawLine(grid, Offset(0f, gy), Offset(size.width, gy), strokeWidth = 1f)
        }
        // a gap (the node was off, or the value was not measured) breaks the line
        val path = Path()
        val fillPath = Path()
        var open = false
        var segStartX = 0f
        var lastX = 0f
        val bottomY = size.height - pad
        for ((i, v) in s.values.withIndex()) {
            if (v == null) {
                if (open) {
                    fillPath.lineTo(lastX, bottomY)
                    fillPath.lineTo(segStartX, bottomY)
                    fillPath.close()
                }
                open = false
                continue
            }
            val px = x(i)
            val py = y(v)
            if (open) {
                path.lineTo(px, py)
                fillPath.lineTo(px, py)
            } else {
                path.moveTo(px, py)
                fillPath.moveTo(px, py)
                segStartX = px
            }
            lastX = px
            open = true
        }
        if (open) {
            fillPath.lineTo(lastX, bottomY)
            fillPath.lineTo(segStartX, bottomY)
            fillPath.close()
        }
        drawPath(fillPath, fill)
        drawPath(path, line, style = Stroke(width = 2.dp.toPx()))
        // a single point between gaps would not show as a line
        for ((i, v) in s.values.withIndex()) {
            if (v != null && s.values.getOrNull(i - 1) == null && s.values.getOrNull(i + 1) == null) {
                drawCircle(line, 2.5.dp.toPx(), Offset(x(i), y(v)))
            }
        }
        if (inspectedIdx != null) {
            val ix = x(inspectedIdx)
            val iy = y(s.values[inspectedIdx]!!)
            drawLine(line, Offset(ix, 0f), Offset(ix, size.height), strokeWidth = 1.5.dp.toPx())
            drawCircle(line, 4.5.dp.toPx(), Offset(ix, iy))
        }
    }
    val first = s.estTimeOf(0)
    val last = s.timeOf(s.values.size - 1)
    val approx = if (s.clockUnknown) "≈ " else ""
    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
        Text(
            if (first != null) approx + axisFmt.format(Date(first * 1000))
            else str(if (s.ring == HistorySeries.RING_DAY) "health_ago_day" else "health_ago_week"),
            style = MaterialTheme.typography.labelSmall,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
        )
        Text(
            if (last != null) axisFmt.format(Date(last * 1000)) else str("health_now"),
            style = MaterialTheme.typography.labelSmall,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
        )
    }
    if (inspectedIdx == null) {
        Text(
            str("chart_touch_hint"),
            style = MaterialTheme.typography.labelSmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
    }
}

/** The self tests kept on this phone, newest first: collapsible card. */
@Composable
private fun PastChecks(vm: HealthUi) {
    var expanded by rememberSaveable(vm.healthDeviceName) { mutableStateOf(false) }
    val locale = LocalUiText.current.locale
    val fmt = remember(locale) { DateFormat.getDateTimeInstance(DateFormat.SHORT, DateFormat.SHORT, locale) }
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.fillMaxWidth()) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                modifier = Modifier
                    .fillMaxWidth()
                    .clickable { expanded = !expanded }
                    .padding(12.dp),
            ) {
                Text(
                    "${str("health_past")} (${vm.healthRecords.size})",
                    style = MaterialTheme.typography.titleMedium,
                    modifier = Modifier.weight(1f),
                )
                Icon(
                    if (expanded) Icons.Default.KeyboardArrowUp else Icons.Default.KeyboardArrowDown,
                    contentDescription = null,
                    tint = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
            if (expanded) {
                HorizontalDivider()
                Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                    for (r in vm.healthRecords.asReversed().take(10)) {
                        val t = SelfTest.parse(r.line) ?: continue
                        val what = buildString {
                            append(if (t.ok) str("hv_fine") else t.problems.joinToString(", ").ifEmpty { "WARN" })
                            t.batteryMv?.let { append(String.format(Locale.ROOT, " · %.2f V", it / 1000.0)) }
                            t.batteryPercent?.let { append(" $it%") }
                            t.mailbox?.let { append(" · ✉ $it") }
                        }
                        HealthRow(fmt.format(Date(r.time)), what)
                    }
                }
            }
        }
    }
}
