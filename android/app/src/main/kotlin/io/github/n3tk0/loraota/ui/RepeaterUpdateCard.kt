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
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.FilledTonalButton
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import io.github.n3tk0.loraota.R
import io.github.n3tk0.loraota.ota.WhatsNew
import io.github.n3tk0.loraota.tools.RepeaterUpdate

/**
 * The amber "newer firmware" card of the start screens: one repeater names it and goes straight to its
 * update; several name how many and open a list. Amber, not red: a chance, not a problem. Text buttons in
 * the card's own colour, because the screen's one filled button is the companion's Connect.
 */
@Composable
fun RepeaterUpdateCard(vm: AppViewModel) {
    val updates = vm.repeaterUpdates
    if (!vm.updatesCardVisible) return
    val one = updates.singleOrNull()
    val amber = amberColors()
    val open = { if (one != null) vm.startRepeaterUpdate(one) else vm.updatesSheetOpen = true }
    Card(
        Modifier.fillMaxWidth().clickable(enabled = !vm.busy, role = Role.Button, onClick = open),
        colors = CardDefaults.cardColors(containerColor = amber.container, contentColor = amber.onContainer),
    ) {
        Column(Modifier.padding(start = 12.dp, end = 8.dp, top = 12.dp, bottom = 4.dp)) {
            Row(verticalAlignment = Alignment.Top) {
                Icon(AppIcons.Upgrade, null, tint = amber.accent, modifier = Modifier.size(24.dp))
                Spacer(Modifier.width(10.dp))
                Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                    Text(
                        if (one != null) stringResource(R.string.upd_card_one, one.name)
                        else pluralStringResource(R.plurals.upd_card_many, updates.size, updates.size),
                        style = MaterialTheme.typography.titleSmall,
                    )
                    Text(
                        if (one != null) stringResource(R.string.upd_from_to, one.current, one.targetLabel)
                        else updates.joinToString(", ") { it.name },
                        style = MaterialTheme.typography.bodyMedium,
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis,
                    )
                    if (one != null) WhatsNewList(WhatsNew.of(one.target, one.current))
                }
            }
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.End) {
                val textColors = ButtonDefaults.textButtonColors(
                    contentColor = amber.onContainer,
                    disabledContentColor = amber.onContainer.copy(alpha = 0.38f),
                )
                TextButton(onClick = { vm.snoozeUpdates() }, colors = textColors) {
                    Text(stringResource(R.string.upd_snooze))
                }
                TextButton(onClick = open, enabled = !vm.busy, colors = textColors) {
                    Text(stringResource(if (one != null) R.string.upd_update else R.string.upd_show))
                }
            }
        }
    }
    if (vm.updatesSheetOpen && one == null) RepeaterUpdatesSheet(vm, updates)
}

/** Several repeaters: each with what it runs, what is new and its own Update. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun RepeaterUpdatesSheet(vm: AppViewModel, updates: List<RepeaterUpdate>) {
    val sheet = rememberModalBottomSheetState(skipPartiallyExpanded = true)
    ModalBottomSheet(onDismissRequest = { vm.updatesSheetOpen = false }, sheetState = sheet) {
        // many repeaters, a small phone or a large font: the list scrolls
        Column(Modifier.fillMaxWidth().verticalScroll(rememberScrollState()).padding(start = 16.dp, end = 16.dp, bottom = 24.dp)) {
            Text(
                pluralStringResource(R.plurals.upd_card_many, updates.size, updates.size),
                style = MaterialTheme.typography.titleMedium,
            )
            Text(
                stringResource(R.string.upd_sheet_hint),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.padding(top = 4.dp, bottom = 8.dp),
            )
            updates.forEachIndexed { i, u ->
                if (i > 0) HorizontalDivider(thickness = 0.5.dp, color = MaterialTheme.colorScheme.outlineVariant)
                Row(Modifier.fillMaxWidth().padding(vertical = 8.dp), verticalAlignment = Alignment.CenterVertically) {
                    Column(Modifier.weight(1f)) {
                        Text(u.name, style = MaterialTheme.typography.titleSmall)
                        Text(
                            stringResource(R.string.upd_from_to, u.current, u.targetLabel),
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    }
                    FilledTonalButton(onClick = { vm.startRepeaterUpdate(u) }, enabled = !vm.busy) {
                        Text(stringResource(R.string.upd_update))
                    }
                }
                WhatsNewList(WhatsNew.of(u.target, u.current))
            }
        }
    }
}

/** The row's chip: "↑ v1.18.0-r4", in words as well as colour; it stays while the card is hidden. */
@Composable
internal fun UpdateBadge(u: RepeaterUpdate) {
    val amber = amberColors()
    Surface(color = amber.container, shape = MaterialTheme.shapes.small) {
        Row(Modifier.padding(start = 4.dp, end = 8.dp, top = 2.dp, bottom = 2.dp), verticalAlignment = Alignment.CenterVertically) {
            Icon(AppIcons.Upgrade, null, tint = amber.accent, modifier = Modifier.size(16.dp))
            Spacer(Modifier.width(2.dp))
            Text(
                stringResource(R.string.upd_badge, u.targetLabel),
                style = MaterialTheme.typography.labelMedium,
                color = amber.onContainer,
            )
        }
    }
}

/**
 * The companion's newer firmware, at the top of its own card (the list's folded Companion card, the start
 * screen's last companion): one amber line, "Update" at its end and a clock icon to hide it for 7 days.
 */
@Composable
fun CompanionUpdateStrip(vm: AppViewModel, modifier: Modifier = Modifier) {
    val u = vm.companionUpdate ?: return
    if (!vm.companionUpdateVisible) return
    val amber = amberColors()
    Surface(
        color = amber.container, contentColor = amber.onContainer, shape = MaterialTheme.shapes.medium,
        modifier = modifier.fillMaxWidth(),
    ) {
        Column {
        Row(
            Modifier.clickable(enabled = !vm.busy, role = Role.Button) { vm.startCompanionUpdate() }
                .padding(start = 10.dp, end = 0.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Icon(AppIcons.Upgrade, null, tint = amber.accent, modifier = Modifier.size(20.dp))
            Spacer(Modifier.width(6.dp))
            Text(
                if (u.stock) stringResource(R.string.upd_companion_stock_short, u.targetLabel)
                else stringResource(R.string.upd_companion_short, u.targetLabel),
                style = MaterialTheme.typography.bodyMedium,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier.weight(1f),
            )
            TextButton(
                onClick = { vm.startCompanionUpdate() }, enabled = !vm.busy,
                colors = ButtonDefaults.textButtonColors(
                    contentColor = amber.onContainer,
                    disabledContentColor = amber.onContainer.copy(alpha = 0.38f),
                ),
            ) { Text(stringResource(R.string.upd_update)) }
            IconButton(onClick = { vm.snoozeCompanionUpdate() }) {
                Icon(AppIcons.Schedule, stringResource(R.string.upd_snooze), tint = amber.onContainer, modifier = Modifier.size(20.dp))
            }
        }
        WhatsNewList(WhatsNew.of(u.target, if (u.stock) null else u.current), Modifier.padding(horizontal = 10.dp))
        }
    }
}
