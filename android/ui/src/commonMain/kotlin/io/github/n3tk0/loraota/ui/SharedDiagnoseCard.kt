package io.github.n3tk0.loraota.ui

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
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import io.github.n3tk0.loraota.backup.DeviceKind
import io.github.n3tk0.loraota.ota.DiagFinding
import io.github.n3tk0.loraota.ota.DiagGroup
import io.github.n3tk0.loraota.ota.DiagMode
import io.github.n3tk0.loraota.ota.DiagRecommendation
import io.github.n3tk0.loraota.ota.DiagRules
import io.github.n3tk0.loraota.ota.DiagCompare
import io.github.n3tk0.loraota.ota.DiagSeverity

private fun modeName(m: DiagMode?) = when (m) {
    DiagMode.QUICK -> "diag_mode_quick"
    DiagMode.FULL -> "diag_mode_full"
    DiagMode.TRACE -> "diag_mode_trace"
    null -> "diag_mode_quick"
}

private fun groupName(g: DiagGroup) = when (g) {
    DiagGroup.POWER -> "diag_g_power"
    DiagGroup.RADIO -> "diag_g_radio"
    DiagGroup.ANTENNA -> "diag_g_antenna"
    DiagGroup.INTERFERENCE -> "diag_g_interference"
    DiagGroup.HARDWARE -> "diag_g_hardware"
}

/** The firmware's word for the step it is on, in plain words (an unknown one is shown as it is). */
@Composable
private fun stepName(w: String): String = when (w) {
    "snap" -> str("diag_step_snap")
    "power" -> str("diag_step_power")
    "chip" -> str("diag_step_chip")
    "noise" -> str("diag_step_noise")
    "nb", "nbr", "nbrs", "neighbours" -> str("diag_step_nb")
    "extra" -> str("diag_step_extra")
    "trace" -> str("diag_step_trace")
    "ab", "agc", "agcA", "agcB" -> str("diag_step_ab")
    "gain", "rxgain", "gainA", "gainB" -> str("diag_step_gain")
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
fun DiagnoseCard(vm: DiagController) {
    val host = vm.host
    val key = host.healthDeviceName
    val kind = host.healthKind
    // the card is on screen: the run is followed; off screen: polling ends, the device keeps the run and the result
    DisposableEffect(key, kind) {
        vm.diagEnter()
        onDispose { vm.diagLeave() }
    }
    val phase = vm.diagPhase
    val running = phase == DiagPhase.RUNNING || phase == DiagPhase.STARTING || phase == DiagPhase.FETCHING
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
                    Text(str("diag_title"), style = MaterialTheme.typography.titleMedium)
                    val line = when {
                        vm.diagUnsupported -> str("diag_unsupported_short")
                        running -> vm.diagStatus?.let { st -> st.percent?.let { str("diag_step_of_pct", st.step, st.steps, it) } ?: str("diag_step_of", st.step, st.steps) } ?: str("diag_running")
                        result == null -> str("diag_never")
                        else -> {
                            val ago = host.diagAgo(vm.diagResultTime)
                            val n = recs.size
                            if (n == 0) str("diag_last_none", ago) else plural("diag_last_recs", n, ago, n)
                        }
                    }
                    Text(line, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                }
                // "Run it" in the folded card: the button is there, not behind the fold
                if (!open && result == null && !vm.diagUnsupported) {
                    Button(onClick = { vm.diagStart(vm.diagMode) }, enabled = !vm.host.busy) { Text(str("diag_run_short")) }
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
                        Text(str("diag_unsupported"), style = MaterialTheme.typography.bodyMedium)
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
            title = { Text(str("diag_full_confirm_title")) },
            text = { Text(str("diag_full_confirm_text")) },
            confirmButton = { TextButton(onClick = { vm.diagConfirmFullStart() }) { Text(str("diag_full_confirm_start")) } },
            dismissButton = { TextButton(onClick = { vm.diagConfirmFullCancel() }) { Text(str("cancel")) } },
        )
    }

    confirm?.let { rec ->
        AlertDialog(
            onDismissRequest = { confirm = null },
            title = { Text(str("diag_apply_title")) },
            text = { Text(str("diag_apply_text", str(rec.label), rec.command)) },
            confirmButton = {
                TextButton(onClick = { vm.diagApply(rec.command); confirm = null }) { Text(str("diag_apply")) }
            },
            dismissButton = { TextButton(onClick = { confirm = null }) { Text(str("cancel")) } },
        )
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun Controls(vm: DiagController, running: Boolean) {
    val modes = DiagMode.entries
    SingleChoiceSegmentedButtonRow(Modifier.fillMaxWidth()) {
        modes.forEachIndexed { i, m ->
            SegmentedButton(
                selected = vm.diagMode == m, onClick = { vm.diagMode = m }, enabled = !running,
                shape = SegmentedButtonDefaults.itemShape(i, modes.size),
            ) { Text(str(modeName(m))) }
        }
    }
    Text(
        str(when (vm.diagMode) { DiagMode.QUICK -> "diag_quick_hint"; DiagMode.FULL -> "diag_full_hint"; DiagMode.TRACE -> "diag_trace_hint" }),
        style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
    )
    if (vm.host.healthKind == DeviceKind.REPEATER && vm.diagMode == DiagMode.FULL) {
        Text(str("diag_airtime_note"), style = MaterialTheme.typography.bodySmall, color = amberColors().accent)
    }
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
        if (running) {
            OutlinedButton(onClick = { vm.diagStop() }, enabled = vm.diagPhase != DiagPhase.FETCHING) {
                Text(str("diag_stop"))
            }
        } else {
            Button(onClick = { vm.diagStart(vm.diagMode) }, enabled = !vm.host.busy) { Text(str("diag_run")) }
        }
        // the phone's own companion as a second test point, for a repeater far away: the link card's one-hop check
        if (vm.host.healthKind == DeviceKind.REPEATER && vm.host.diagPhone != null) {
            OutlinedButton(onClick = { vm.host.diagPhoneTest() }, enabled = !vm.host.busy && !running) {
                Text(str("diag_phone_test"))
            }
        }
    }
    val phone = vm.host.diagPhone
    if (vm.host.healthKind == DeviceKind.REPEATER && phone != null) {
        when (phone.state) {
            DiagPhoneState.OK -> Text(
                str("diag_phone_result", phone.outDb ?: 0.0, phone.inDb ?: 0.0),
                style = MaterialTheme.typography.bodySmall,
            )
            DiagPhoneState.NO_REPLY -> Text(str("link_direct_none"), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            DiagPhoneState.MEASURING -> Text(str("link_state_measuring"), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            else -> {}
        }
    }
}

@Composable
private fun Progress(vm: DiagController) {
    val st = vm.diagStatus
    if (st == null || st.steps <= 0) {
        LinearProgressIndicator(Modifier.fillMaxWidth())
        Text(
            str(if (vm.diagPhase == DiagPhase.FETCHING) "diag_fetching" else "diag_starting"),
            style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        return
    }
    if (vm.diagPhase == DiagPhase.FETCHING) {
        LinearProgressIndicator(Modifier.fillMaxWidth())
        Text(str("diag_fetching"), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        return
    }
    // the firmware's own percent (time-weighted: the A/B arms are most of a full run), else by steps
    val frac = st.percent?.let { it / 100f } ?: ((st.step - 1).coerceAtLeast(0).toFloat() / st.steps)
    LinearProgressIndicator(progress = { frac.coerceIn(0f, 1f) }, modifier = Modifier.fillMaxWidth())
    val name = stepName(st.stepName)
    Text(
        (if (st.secsLeft != null) str("diag_step_line_secs", st.step, st.steps, name, st.secsLeft)
        else str("diag_step_line", st.step, st.steps, name)) + (st.percent?.let { " · $it%" } ?: ""),
        style = MaterialTheme.typography.bodyMedium,
    )
    Text(str("diag_leave_hint"), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
}

@Composable
private fun Results(vm: DiagController, findings: List<DiagFinding>, hasRecs: Boolean, onApply: (DiagRecommendation) -> Unit) {
    val host = vm.host
    val result = vm.diagResult ?: return
    val problems = DiagRules.problems(findings)
    val ago = host.diagAgo(vm.diagResultTime)
    Text(
        str("diag_result_of", str(modeName(result.mode ?: vm.diagMode)), ago),
        style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.onSurfaceVariant,
    )
    if (problems == 0) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Icon(Icons.Default.CheckCircle, null, tint = successColors().accent, modifier = Modifier.size(20.dp))
            Spacer(Modifier.width(8.dp))
            Text(str("diag_all_ok"), style = MaterialTheme.typography.titleSmall)
        }
    }
    for (g in DiagGroup.entries) {
        val list = findings.filter { it.group == g }
        if (list.isEmpty()) continue
        Text(str(groupName(g)), style = MaterialTheme.typography.titleSmall, modifier = Modifier.padding(top = 4.dp))
        for (f in list) {
            val tint = severityColor(f.severity)
            Row(verticalAlignment = Alignment.Top) {
                Icon(
                    if (f.severity == DiagSeverity.OK) Icons.Default.CheckCircle else Icons.Default.Warning, null,
                    tint = tint, modifier = Modifier.size(18.dp),
                )
                Spacer(Modifier.width(8.dp))
                Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
                    Text(str(f.title), style = MaterialTheme.typography.bodyMedium, fontWeight = FontWeight.Medium)
                    Text(
                        str(f.text, *f.args.toTypedArray()),
                        style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                    f.recommendation?.let { rec ->
                        if (DiagRules.isRun(rec)) {
                            // starts a trace run (compared with this result afterwards), nothing is changed: no confirmation
                            OutlinedButton(
                                onClick = { vm.diagStart(DiagMode.TRACE, compare = true) },
                                enabled = !vm.host.busy && !vm.diagApplying,
                            ) { Text(str(rec.label)) }
                        } else {
                            OutlinedButton(
                                onClick = { onApply(rec) },
                                enabled = !vm.host.busy && !vm.diagApplying,
                            ) { Text(str("diag_apply_rec", str(rec.label))) }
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
            Text(str("diag_compare_title"), style = MaterialTheme.typography.titleSmall)
            Row(Modifier.fillMaxWidth()) {
                Text("", Modifier.weight(2f))
                Text(str("diag_before"), Modifier.weight(1f), style = MaterialTheme.typography.labelMedium)
                Text(str("diag_after"), Modifier.weight(1f), style = MaterialTheme.typography.labelMedium)
            }
            for (r in rows) {
                Row(Modifier.fillMaxWidth()) {
                    Text(str(r.label), Modifier.weight(2f), style = MaterialTheme.typography.bodySmall)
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
    if (hasRecs) Text(str("diag_recheck_hint"), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    val canRun = !vm.host.busy && !vm.diagApplying
    OutlinedButton(onClick = { vm.diagStart(result.mode ?: vm.diagMode, compare = true) }, enabled = canRun) {
        Icon(Icons.Default.Info, null, modifier = Modifier.size(18.dp))
        Spacer(Modifier.width(8.dp))
        Text(str("diag_recheck"))
    }
}

@Composable
private fun Past(vm: DiagController) {
    val host = vm.host
    HorizontalDivider(Modifier.padding(vertical = 4.dp))
    Text(str("diag_history", vm.diagRuns.size), style = MaterialTheme.typography.titleSmall)
    for (run in vm.diagRuns.asReversed()) {
        val r = run.result
        val n = DiagRules.problems(DiagRules.analyze(r))
        val ago = host.diagAgo(run.time)
        Text(
            "$ago · ${str(modeName(r.mode))} · " + if (n == 0) str("diag_all_ok") else plural("diag_findings", n, n),
            style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
    }
}
