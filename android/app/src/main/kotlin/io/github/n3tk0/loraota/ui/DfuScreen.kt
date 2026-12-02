package io.github.n3tk0.loraota.ui

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.KeyboardArrowDown
import androidx.compose.material.icons.filled.KeyboardArrowUp
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import io.github.n3tk0.loraota.R
import io.github.n3tk0.loraota.flash.BoardCheck
import io.github.n3tk0.loraota.flash.DfuDevice
import io.github.n3tk0.loraota.flash.Role

/**
 * Bluetooth DFU (⋮ menu): 1. a device waiting in DFU mode near by, 2. the firmware (the build last written
 * there is picked again, newest version), 3. the 'are you sure'. A device that still runs its firmware is put there first (help below).
 */
@Composable
internal fun DfuScreen(vm: AppViewModel) {
    LaunchedEffect(vm.dfuScanned) {
        if (!vm.dfuScanned && !vm.busy) vm.scanDfu()
    }
    Text(stringResource(R.string.dfu_intro), style = MaterialTheme.typography.bodyMedium)

    // the connected companion goes the usual way (its own link, bond kept, staged when it has room)
    if (vm.hasCompanionConnection) {
        Card(Modifier.fillMaxWidth(), colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.secondaryContainer)) {
            Row(Modifier.padding(12.dp), verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Text(stringResource(R.string.dfu_companion_connected), style = MaterialTheme.typography.labelMedium,
                        color = MaterialTheme.colorScheme.primary)
                    Text(vm.companionName, style = MaterialTheme.typography.titleMedium)
                }
                Button(onClick = { vm.openFlash(FlashTarget.COMPANION) }, enabled = !vm.busy) {
                    Text(stringResource(R.string.flash_open))
                }
            }
        }
    }

    Text(stringResource(R.string.dfu_devices), style = MaterialTheme.typography.titleSmall)
    if (vm.dfuScanned && !vm.busy && vm.dfuDevices.isEmpty()) {
        Text(stringResource(R.string.dfu_none_here), style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
    for (d in vm.dfuDevices) DfuDeviceRow(d, !vm.busy) { vm.pickDfuDevice(d) }
    OutlinedButton(onClick = { vm.scanDfu() }, enabled = !vm.busy) { Text(stringResource(R.string.dfu_scan)) }

    DfuHelp(startOpen = vm.dfuScanned && vm.dfuDevices.isEmpty())
}

@Composable
private fun DfuDeviceRow(d: DfuDevice, enabled: Boolean, onPick: () -> Unit) {
    Card(Modifier.fillMaxWidth().clickable(enabled = enabled, onClick = onPick)) {
        Row(Modifier.padding(12.dp), verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                Text(d.name, style = MaterialTheme.typography.titleMedium)
                Text(
                    stringResource(if (BoardCheck.isBootloaderName(d.name)) R.string.dfu_kind_bootloader else R.string.dfu_kind_app) +
                        " · ${d.address} · ${d.rssi} dBm",
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
            Text(stringResource(R.string.dfu_next), color = MaterialTheme.colorScheme.primary)
        }
    }
}

/** How a device gets into Bluetooth DFU mode: it depends on whether its firmware still runs. */
@Composable
private fun DfuHelp(startOpen: Boolean) {
    var open by rememberSaveable(startOpen) { mutableStateOf(startOpen) }
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.fillMaxWidth()) {
            Row(
                Modifier.fillMaxWidth().clickable { open = !open }.padding(12.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text(stringResource(R.string.dfu_help_title), style = MaterialTheme.typography.titleSmall, modifier = Modifier.weight(1f))
                Icon(if (open) Icons.Default.KeyboardArrowUp else Icons.Default.KeyboardArrowDown, null)
            }
            if (open) {
                Column(Modifier.padding(start = 12.dp, end = 12.dp, bottom = 12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    for (res in listOf(R.string.dfu_help_repeater, R.string.dfu_help_companion, R.string.dfu_help_broken,
                        R.string.dfu_help_hangs)) {
                        Text(stringResource(res), style = MaterialTheme.typography.bodySmall)
                    }
                }
            }
        }
    }
}

/** On the flash screen for a device picked in Bluetooth DFU: where it goes, another device, and what it is. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun DfuTargetCard(vm: AppViewModel, d: DfuDevice) {
    Card(Modifier.fillMaxWidth(), colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.secondaryContainer)) {
        Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Text(stringResource(R.string.dfu_target), style = MaterialTheme.typography.labelMedium,
                        color = MaterialTheme.colorScheme.primary)
                    Text(d.name, style = MaterialTheme.typography.titleMedium)
                    Text("${d.address} · ${d.rssi} dBm", style = MaterialTheme.typography.bodySmall)
                }
                TextButton(onClick = { vm.closeFlash() }, enabled = !vm.busy) { Text(stringResource(R.string.dfu_change)) }
            }
            Text(stringResource(R.string.dfu_role_question), style = MaterialTheme.typography.bodySmall)
            val roles = listOf(Role.REPEATER to R.string.dfu_role_repeater, Role.COMPANION to R.string.dfu_role_companion,
                Role.ROOM_SERVER to R.string.dfu_role_room)
            SingleChoiceSegmentedButtonRow(Modifier.fillMaxWidth()) {
                for ((i, r) in roles.withIndex()) {
                    SegmentedButton(selected = vm.dfuRole == r.first, onClick = { vm.chooseDfuRole(r.first) }, enabled = !vm.busy,
                        shape = SegmentedButtonDefaults.itemShape(i, roles.size)) {
                        Text(stringResource(r.second), maxLines = 1)
                    }
                }
            }
            // AdaDFU / an unknown "<BOARD>_DFU": nothing says the board, so nothing is picked by itself
            if (BoardCheck.isBootloaderName(d.name) && !BoardCheck.knowsBootloaderBoard(d.name)) {
                Text(stringResource(R.string.dfu_board_unknown), style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.error)
            }
        }
    }
}
