package io.github.n3tk0.loraota.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.Checkbox
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.FilledTonalButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.OutlinedCard
import androidx.compose.material3.Text
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.unit.dp
import io.github.n3tk0.loraota.R

/** With a Wio Tracker L2 Pro connected: prepares repeater updates for it, and shows when it asks for one itself. */
@Composable
fun L2ProCard(vm: AppViewModel) {
    val updates = vm.repeaterUpdates
    OutlinedCard(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            Text(stringResource(R.string.l2_title), style = MaterialTheme.typography.titleSmall)
            if (vm.l2Note.isNotEmpty()) {
                Text(vm.l2Note, style = MaterialTheme.typography.bodyMedium)
                LinearProgressIndicator(progress = { vm.l2Progress / 1000f }, modifier = Modifier.fillMaxWidth())
            } else {
                Text(
                    stringResource(if (updates.isEmpty()) R.string.l2_none else R.string.l2_text),
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
                if (updates.isNotEmpty()) {
                    FilledTonalButton(onClick = { vm.l2SheetOpen = true }, enabled = !vm.busy, modifier = Modifier.align(Alignment.End)) {
                        Text(stringResource(R.string.l2_prepare))
                    }
                }
            }
            FilledTonalButton(onClick = { vm.mapArea.open = true }, modifier = Modifier.align(Alignment.End)) { Text(stringResource(R.string.area_title)) }
        }
    }
    if (vm.l2SheetOpen && updates.isNotEmpty()) L2ProSheet(vm)
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun L2ProSheet(vm: AppViewModel) {
    val updates = vm.repeaterUpdates
    var off by remember { mutableStateOf(emptySet<String>()) }   // all of them, unless one is unticked
    val chosen = updates.filter { it.key !in off }
    ModalBottomSheet(onDismissRequest = { vm.l2SheetOpen = false }, sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)) {
        Column(Modifier.fillMaxWidth().padding(start = 16.dp, end = 16.dp, bottom = 24.dp)) {
            Text(stringResource(R.string.l2_title), style = MaterialTheme.typography.titleMedium)
            Text(
                stringResource(R.string.l2_text),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.padding(top = 4.dp, bottom = 8.dp),
            )
            Column(Modifier.weight(1f, fill = false).verticalScroll(rememberScrollState())) {
                for (u in updates) {
                    val on = u.key !in off
                    Row(
                        Modifier.fillMaxWidth()
                            .toggleable(value = on, role = Role.Checkbox) { off = if (it) off - u.key else off + u.key }
                            .padding(vertical = 8.dp),
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(12.dp),
                    ) {
                        Checkbox(checked = on, onCheckedChange = null)
                        Column(Modifier.weight(1f)) {
                            Text(u.name, style = MaterialTheme.typography.titleSmall)
                            Text(
                                stringResource(R.string.upd_from_to, u.current, u.targetLabel),
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                            )
                        }
                    }
                }
            }
            Button(
                onClick = { vm.prepareL2(chosen) }, enabled = chosen.isNotEmpty() && !vm.busy && vm.l2Note.isEmpty(),
                modifier = Modifier.fillMaxWidth().padding(top = 12.dp),
            ) { Text(stringResource(R.string.l2_prepare_n, chosen.size)) }
        }
    }
}
