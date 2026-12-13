package io.github.n3tk0.loraota.ui

import androidx.compose.material3.IconButton
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.DropdownMenu
import androidx.compose.material.icons.filled.MoreVert
import androidx.compose.material.icons.filled.Delete
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.KeyboardArrowRight
import androidx.compose.material.icons.filled.Star
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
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
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import io.github.n3tk0.loraota.R
import io.github.n3tk0.loraota.tools.KnownHealth
import io.github.n3tk0.loraota.tools.KnownRepeaterRow
import java.util.Locale

private const val COLLAPSED_ROWS = 3

@Composable
internal fun checkedText(ms: Long?): String {
    if (ms == null) return stringResource(R.string.known_never_checked)
    val age = (System.currentTimeMillis() - ms).coerceAtLeast(0L)
    val mins = (age / 60_000L).toInt()
    val hours = (age / 3_600_000L).toInt()
    val days = (age / 86_400_000L).toInt()
    val ago = when {
        mins < 1 -> stringResource(R.string.ago_just_now)
        mins < 60 -> stringResource(R.string.ago_mins, mins)
        hours < 24 -> stringResource(R.string.ago_hours, hours)
        else -> stringResource(R.string.ago_days, days)
    }
    return stringResource(R.string.known_checked, ago)
}

/**
 * "My repeaters" on the start screen (no companion connected): what the phone knows about each repeater
 * from earlier health checks and backups. A tap on a row connects the last companion and logs in to that
 * repeater once its contacts are loaded; a long press opens its offline details.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun KnownRepeatersSection(vm: AppViewModel) {
    val rows = vm.knownRepeaters
    var expanded by rememberSaveable { mutableStateOf(false) }

    Text(stringResource(R.string.known_title), style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.primary)
    val pending = vm.pendingOpenKey
    if (pending != null) {
        Card(Modifier.fillMaxWidth(), colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surfaceVariant)) {
            Row(Modifier.padding(start = 12.dp, end = 4.dp, top = 4.dp, bottom = 4.dp), verticalAlignment = Alignment.CenterVertically) {
                Text(
                    stringResource(R.string.known_pending, vm.pendingOpenName),
                    style = MaterialTheme.typography.bodySmall,
                    modifier = Modifier.weight(1f),
                )
                TextButton(onClick = { vm.cancelPendingOpen() }) { Text(stringResource(R.string.cancel)) }
            }
        }
    }
    if (rows.isEmpty()) {
        Text(
            stringResource(R.string.known_empty),
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        return
    }
    val shown = if (expanded) rows else rows.take(COLLAPSED_ROWS)
    for (row in shown) {
        KnownRepeaterCard(vm, row)
    }
    if (rows.size > COLLAPSED_ROWS) {
        TextButton(onClick = { expanded = !expanded }) {
            Text(if (expanded) stringResource(R.string.known_show_less) else stringResource(R.string.known_show_all, rows.size))
        }
    }
}

/** What the phone knows of a repeater from its health checks and backups, as the shared row shows it. */
internal fun knownRowInfo(row: KnownRepeaterRow) = RepeaterRowInfo(
    name = row.name,
    health = row.health,
    batteryText = row.batteryV?.let {
        String.format(Locale.ROOT, "%.2f V", it) + (row.batteryPercent?.let { p -> " · $p%" } ?: "")
    },
    batteryPercent = row.batteryPercent,
    firmware = row.firmware,
    hops = null,
    showRoute = false,   // no connection: no route
)

@Composable
private fun KnownRepeaterCard(vm: AppViewModel, row: KnownRepeaterRow) {
    RepeaterRowCard(
        info = knownRowInfo(row),
        enabled = !vm.busy,
        onClick = { vm.connectAndOpen(row) },   // the whole card connects and opens; a long press: the offline details
        onLongClick = { vm.openKnownOffline(row) },
        pinned = true.takeIf { row.pinned },   // a star only on the pinned ones: here it is not a button
        badges = {
            vm.updateFor(row.key)?.let { UpdateBadge(it) }
            vm.mailboxSummaries[row.key]?.let { MailboxBadge(it, vm.badgeSelfKey) }
        },
        extra = {
            Text(
                checkedText(row.lastCheckedMs),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        },
        trailing = {
            Icon(
                Icons.AutoMirrored.Filled.KeyboardArrowRight, stringResource(R.string.known_connect_open),
                tint = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        },
        menu = {
            var open by remember { mutableStateOf(false) }
            Box {
                IconButton(onClick = { open = true }, enabled = !vm.busy) {
                    Icon(Icons.Default.MoreVert, stringResource(R.string.menu))
                }
                DropdownMenu(expanded = open, onDismissRequest = { open = false }) {
                    DropdownMenuItem(
                        text = { Text(stringResource(R.string.remove_menu), color = MaterialTheme.colorScheme.error) },
                        leadingIcon = { Icon(Icons.Default.Delete, null, tint = MaterialTheme.colorScheme.error) },
                        onClick = { open = false; vm.askRemove(row) },
                    )
                }
            }
        },
    )
}
