package io.github.n3tk0.loraota.ui

import android.text.format.DateUtils
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.CheckCircle
import androidx.compose.material.icons.filled.Info
import androidx.compose.material.icons.filled.KeyboardArrowDown
import androidx.compose.material.icons.filled.KeyboardArrowUp
import androidx.compose.material.icons.filled.Warning
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import io.github.n3tk0.loraota.R
import io.github.n3tk0.loraota.backup.DeviceKind
import io.github.n3tk0.loraota.ota.DiagFinding
import io.github.n3tk0.loraota.ota.DiagGroup
import io.github.n3tk0.loraota.ota.DiagMode
import io.github.n3tk0.loraota.ota.DiagRecommendation
import io.github.n3tk0.loraota.ota.DiagRules
import io.github.n3tk0.loraota.ota.DiagCompare
import io.github.n3tk0.loraota.ota.DiagSeverity

private fun modeName(m: DiagMode?) = when (m) {
    DiagMode.QUICK -> R.string.diag_mode_quick
    DiagMode.FULL -> R.string.diag_mode_full
    DiagMode.TRACE -> R.string.diag_mode_trace
    null -> R.string.diag_mode_quick
}

private fun groupName(g: DiagGroup) = when (g) {
    DiagGroup.POWER -> R.string.diag_g_power
    DiagGroup.RADIO -> R.string.diag_g_radio
    DiagGroup.ANTENNA -> R.string.diag_g_antenna
    DiagGroup.INTERFERENCE -> R.string.diag_g_interference
    DiagGroup.HARDWARE -> R.string.diag_g_hardware
}

/** The firmware's word for the step it is on, in plain words (an unknown one is shown as it is). */
@Composable
private fun stepName(w: String): String = when (w) {
    "snap" -> stringResource(R.string.diag_step_snap)
    "power" -> stringResource(R.string.diag_step_power)
    "chip" -> stringResource(R.string.diag_step_chip)
    "noise" -> stringResource(R.string.diag_step_noise)
    "nb", "nbr", "nbrs", "neighbours" -> stringResource(R.string.diag_step_nb)
    "extra" -> stringResource(R.string.diag_step_extra)
    "trace" -> stringResource(R.string.diag_step_trace)
    "ab", "agc", "agcA", "agcB" -> stringResource(R.string.diag_step_ab)
    "gain", "rxgain", "gainA", "gainB" -> stringResource(R.string.diag_step_gain)
    else -> w
}

@Composable
private fun severityColor(s: DiagSeverity): Color = when (s) {
    DiagSeverity.BAD -> MaterialTheme.colorScheme.error
    DiagSeverity.WARN -> amberColors().accent
    DiagSeverity.OK -> successColors().accent
}

/**
 * Health card "Diagnostics" (repeater, room server, companion): the device runs its own test (`diagnose`), the app polls it
 * and explains the result in plain words by group, with a command to apply where one helps and "Check again" to compare.
 */
@Composable
fun DiagnoseCard(vm: AppViewModel) {
    val key = vm.healthDeviceName
    val kind = vm.healthKind
    // the card is on screen: the run is followed; off screen: polling ends, the device keeps the run and the result
    DisposableEffect(key, kind) {
        vm.diagEnter()
        onDispose { vm.diagLeave() }
    }
    val phase = vm.diagPhase
    val running = phase == AppViewModel.DiagPhase.RUNNING || phase == AppViewModel.DiagPhase.STARTING || phase == AppViewModel.DiagPhase.FETCHING
    var expanded by rememberSaveable(key) { mutableStateOf(false) }
    val result = vm.diagResult
    val findings = remember(result, vm.diagContext.appOutDb, vm.diagContext.appInDb, vm.diagTrend) {
        result?.let { DiagRules.analyze(it, vm.diagContext) }.orEmpty()
    }
    val recs = DiagRules.recommendations(findings)
    val open = expanded || running
    var confirm by remember { mutableStateOf<DiagRecommendation?>(null) }

    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.fillMaxWidth()) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                modifier = Modifier.fillMaxWidth().clickable { expanded = !expanded }.padding(12.dp),
            ) {
                Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                    Text(stringResource(R.string.diag_title), style = MaterialTheme.typography.titleMedium)
                    val line = when {
                        vm.diagUnsupported -> stringResource(R.string.diag_unsupported_short)
                        running -> vm.diagStatus?.let { st -> st.percent?.let { stringResource(R.string.diag_step_of_pct, st.step, st.steps, it) } ?: stringResource(R.string.diag_step_of, st.step, st.steps) } ?: stringResource(R.string.diag_running)
                        result == null -> stringResource(R.string.diag_never)
                        else -> {
                            val ago = DateUtils.getRelativeTimeSpanString(vm.diagResultTime, System.currentTimeMillis(), DateUtils.MINUTE_IN_MILLIS).toString()
                            val n = recs.size
                            if (n == 0) stringResource(R.string.diag_last_none, ago) else pluralStringResource(R.plurals.diag_last_recs, n, ago, n)
                        }
                    }
                    Text(line, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                }
                // "Run it" in the folded card: the button is there, not behind the fold
                if (!open && result == null && !vm.diagUnsupported) {
                    Button(onClick = { vm.diagStart(vm.diagMode) }, enabled = !vm.busy) { Text(stringResource(R.string.diag_run_short)) }
                    Spacer(Modifier.width(8.dp))
                }
                Icon(
                    if (open) Icons.Default.KeyboardArrowUp else Icons.Default.KeyboardArrowDown, null,
                    tint = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
            if (open) {
                HorizontalDivider()
                Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    if (vm.diagUnsupported) {
                        Text(stringResource(R.string.diag_unsupported), style = MaterialTheme.typography.bodyMedium)
                    } else {
                        Controls(vm, running)
                        if (running) Progress(vm)
                    }
                    if (vm.diagNote.isNotEmpty()) {
                        Text(
                            vm.diagNote, style = MaterialTheme.typography.bodySmall,
                            color = if (vm.diagNoteError) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    }
                    if (result != null && !running) {
                        Results(vm, findings, recs.isNotEmpty(), onApply = { confirm = it })
                    }
                    if (vm.diagRuns.size > 1) Past(vm)
                }
            }
        }
    }

    if (vm.diagConfirmFull != null) {
        AlertDialog(
            onDismissRequest = { vm.diagConfirmFullCancel() },
            title = { Text(stringResource(R.string.diag_full_confirm_title)) },
            text = { Text(stringResource(R.string.diag_full_confirm_text)) },
            confirmButton = { TextButton(onClick = { vm.diagConfirmFullStart() }) { Text(stringResource(R.string.diag_full_confirm_start)) } },
            dismissButton = { TextButton(onClick = { vm.diagConfirmFullCancel() }) { Text(stringResource(R.string.cancel)) } },
        )
    }

    confirm?.let { rec ->
        AlertDialog(
            onDismissRequest = { confirm = null },
            title = { Text(stringResource(R.string.diag_apply_title)) },
            text = { Text(stringResource(R.string.diag_apply_text, stringResource(rec.label), rec.command)) },
            confirmButton = {
                TextButton(onClick = { vm.diagApply(rec.command); confirm = null }) { Text(stringResource(R.string.diag_apply)) }
            },
            dismissButton = { TextButton(onClick = { confirm = null }) { Text(stringResource(R.string.cancel)) } },
        )
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun Controls(vm: AppViewModel, running: Boolean) {
    val modes = DiagMode.entries
    SingleChoiceSegmentedButtonRow(Modifier.fillMaxWidth()) {
        modes.forEachIndexed { i, m ->
            SegmentedButton(
                selected = vm.diagMode == m, onClick = { vm.diagMode = m }, enabled = !running,
                shape = SegmentedButtonDefaults.itemShape(i, modes.size),
            ) { Text(stringResource(modeName(m))) }
        }
    }
    Text(
        stringResource(when (vm.diagMode) { DiagMode.QUICK -> R.string.diag_quick_hint; DiagMode.FULL -> R.string.diag_full_hint; DiagMode.TRACE -> R.string.diag_trace_hint }),
        style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
    )
    if (vm.healthKind == DeviceKind.REPEATER && vm.diagMode == DiagMode.FULL) {
        Text(stringResource(R.string.diag_airtime_note), style = MaterialTheme.typography.bodySmall, color = amberColors().accent)
    }
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
        if (running) {
            OutlinedButton(onClick = { vm.diagStop() }, enabled = vm.diagPhase != AppViewModel.DiagPhase.FETCHING) {
                Text(stringResource(R.string.diag_stop))
            }
        } else {
            Button(onClick = { vm.diagStart(vm.diagMode) }, enabled = !vm.busy) { Text(stringResource(R.string.diag_run)) }
        }
        // the phone's own companion as a second test point, for a repeater far away: the link card's one-hop check
        if (vm.healthKind == DeviceKind.REPEATER && vm.repeater != null) {
            OutlinedButton(onClick = { vm.checkDirectNow() }, enabled = !vm.busy && !running) {
                Text(stringResource(R.string.diag_phone_test))
            }
        }
    }
    if (vm.healthKind == DeviceKind.REPEATER && vm.repeater != null) {
        when (vm.directState) {
            LinkState.OK -> Text(
                stringResource(R.string.diag_phone_result, vm.directOut ?: 0.0, vm.directIn ?: 0.0),
                style = MaterialTheme.typography.bodySmall,
            )
            LinkState.NO_REPLY -> Text(stringResource(R.string.link_direct_none), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            LinkState.MEASURING -> Text(stringResource(R.string.link_state_measuring), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            else -> {}
        }
    }
}

@Composable
private fun Progress(vm: AppViewModel) {
    val st = vm.diagStatus
    if (st == null || st.steps <= 0) {
        LinearProgressIndicator(Modifier.fillMaxWidth())
        Text(
            stringResource(if (vm.diagPhase == AppViewModel.DiagPhase.FETCHING) R.string.diag_fetching else R.string.diag_starting),
            style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        return
    }
    if (vm.diagPhase == AppViewModel.DiagPhase.FETCHING) {
        LinearProgressIndicator(Modifier.fillMaxWidth())
        Text(stringResource(R.string.diag_fetching), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        return
    }
    // the firmware's own percent (time-weighted: the A/B arms are most of a full run), else by steps
    val frac = st.percent?.let { it / 100f } ?: ((st.step - 1).coerceAtLeast(0).toFloat() / st.steps)
    LinearProgressIndicator(progress = { frac.coerceIn(0f, 1f) }, modifier = Modifier.fillMaxWidth())
    val name = stepName(st.stepName)
    Text(
        (if (st.secsLeft != null) stringResource(R.string.diag_step_line_secs, st.step, st.steps, name, st.secsLeft)
        else stringResource(R.string.diag_step_line, st.step, st.steps, name)) + (st.percent?.let { " · $it%" } ?: ""),
        style = MaterialTheme.typography.bodyMedium,
    )
    Text(stringResource(R.string.diag_leave_hint), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
}

@Composable
private fun Results(vm: AppViewModel, findings: List<DiagFinding>, hasRecs: Boolean, onApply: (DiagRecommendation) -> Unit) {
    val result = vm.diagResult ?: return
    val problems = DiagRules.problems(findings)
    val ago = DateUtils.getRelativeTimeSpanString(vm.diagResultTime, System.currentTimeMillis(), DateUtils.MINUTE_IN_MILLIS).toString()
    Text(
        stringResource(R.string.diag_result_of, stringResource(modeName(result.mode ?: vm.diagMode)), ago),
        style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.onSurfaceVariant,
    )
    if (problems == 0) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Icon(Icons.Default.CheckCircle, null, tint = successColors().accent, modifier = Modifier.size(20.dp))
            Spacer(Modifier.width(8.dp))
            Text(stringResource(R.string.diag_all_ok), style = MaterialTheme.typography.titleSmall)
        }
    }
    for (g in DiagGroup.entries) {
        val list = findings.filter { it.group == g }
        if (list.isEmpty()) continue
        Text(stringResource(groupName(g)), style = MaterialTheme.typography.titleSmall, modifier = Modifier.padding(top = 4.dp))
        for (f in list) {
            val tint = severityColor(f.severity)
            Row(verticalAlignment = Alignment.Top) {
                Icon(
                    if (f.severity == DiagSeverity.OK) Icons.Default.CheckCircle else Icons.Default.Warning, null,
                    tint = tint, modifier = Modifier.size(18.dp),
                )
                Spacer(Modifier.width(8.dp))
                Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
                    Text(stringResource(f.title), style = MaterialTheme.typography.bodyMedium, fontWeight = FontWeight.Medium)
                    Text(
                        stringResource(f.text, *f.args.toTypedArray()),
                        style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                    f.recommendation?.let { rec ->
                        if (DiagRules.isRun(rec)) {
                            // starts a trace run (compared with this result afterwards), nothing is changed: no confirmation
                            OutlinedButton(
                                onClick = { vm.diagStart(DiagMode.TRACE, compare = true) },
                                enabled = !vm.busy && !vm.diagApplying,
                            ) { Text(stringResource(rec.label)) }
                        } else {
                            OutlinedButton(
                                onClick = { onApply(rec) },
                                enabled = !vm.busy && !vm.diagApplying,
                            ) { Text(stringResource(R.string.diag_apply_rec, stringResource(rec.label))) }
                        }
                    }
                }
            }
        }
    }
    val before = vm.diagBefore
    if (before != null && before !== result) {
        val rows = DiagCompare.rows(before, result)
        if (rows.isNotEmpty()) {
            HorizontalDivider(Modifier.padding(vertical = 4.dp))
            Text(stringResource(R.string.diag_compare_title), style = MaterialTheme.typography.titleSmall)
            Row(Modifier.fillMaxWidth()) {
                Text("", Modifier.weight(2f))
                Text(stringResource(R.string.diag_before), Modifier.weight(1f), style = MaterialTheme.typography.labelMedium)
                Text(stringResource(R.string.diag_after), Modifier.weight(1f), style = MaterialTheme.typography.labelMedium)
            }
            for (r in rows) {
                Row(Modifier.fillMaxWidth()) {
                    Text(stringResource(r.label), Modifier.weight(2f), style = MaterialTheme.typography.bodySmall)
                    Text(r.before, Modifier.weight(1f), style = MaterialTheme.typography.bodySmall)
                    Text(
                        r.after, Modifier.weight(1f), style = MaterialTheme.typography.bodySmall, fontWeight = FontWeight.Medium,
                        color = when (r.better) {
                            true -> successColors().accent
                            false -> MaterialTheme.colorScheme.error
                            null -> MaterialTheme.colorScheme.onSurface
                        },
                    )
                }
            }
        }
    }
    if (hasRecs) Text(stringResource(R.string.diag_recheck_hint), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    val canRun = !vm.busy && !vm.diagApplying
    OutlinedButton(onClick = { vm.diagStart(result.mode ?: vm.diagMode, compare = true) }, enabled = canRun) {
        Icon(Icons.Default.Info, null, modifier = Modifier.size(18.dp))
        Spacer(Modifier.width(8.dp))
        Text(stringResource(R.string.diag_recheck))
    }
}

@Composable
private fun Past(vm: AppViewModel) {
    HorizontalDivider(Modifier.padding(vertical = 4.dp))
    Text(stringResource(R.string.diag_history, vm.diagRuns.size), style = MaterialTheme.typography.titleSmall)
    for (run in vm.diagRuns.asReversed()) {
        val r = run.result
        val n = DiagRules.problems(DiagRules.analyze(r))
        val ago = DateUtils.getRelativeTimeSpanString(run.time, System.currentTimeMillis(), DateUtils.MINUTE_IN_MILLIS).toString()
        Text(
            "$ago · ${stringResource(modeName(r.mode))} · " + if (n == 0) stringResource(R.string.diag_all_ok) else pluralStringResource(R.plurals.diag_findings, n, n),
            style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
    }
}
