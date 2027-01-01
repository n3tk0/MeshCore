package io.github.n3tk0.loraota.ui

import androidx.compose.material3.HorizontalDivider
import androidx.compose.material.icons.filled.Delete
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.sizeIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.clickable
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Close
import androidx.compose.material.icons.filled.Lock
import androidx.compose.material.icons.filled.MoreVert
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.derivedStateOf
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import io.github.n3tk0.loraota.R
import io.github.n3tk0.loraota.ble.Contact
import io.github.n3tk0.loraota.ota.LinkTrace
import io.github.n3tk0.loraota.tools.ManualRoutes
import io.github.n3tk0.loraota.tools.RouteError
import java.util.Locale

// ---- the repeater's own route menu: the same items on the list card and in the repeater screen's top bar ----

/** The two route items of the ⋮ menu. */
@Composable
internal fun RouteMenuItems(vm: AppViewModel, c: Contact, close: () -> Unit) {
    DropdownMenuItem(
        text = { Text(stringResource(R.string.route_menu_open)) },
        onClick = { close(); vm.openRoute(c) },
    )
    DropdownMenuItem(
        text = { Text(stringResource(R.string.route_menu_map)) },
        onClick = { close(); vm.pathMapFor = c },
    )
    DropdownMenuItem(
        text = { Text(stringResource(R.string.route_menu_reset)) },
        onClick = { close(); vm.resetRoute(c) },
    )
    HorizontalDivider()
    DropdownMenuItem(
        text = { Text(stringResource(R.string.remove_menu), color = MaterialTheme.colorScheme.error) },
        leadingIcon = { Icon(Icons.Default.Delete, null, tint = MaterialTheme.colorScheme.error) },
        onClick = { close(); vm.askRemove(c) },
    )
}

/** The ⋮ in the corner of a repeater card. */
@Composable
internal fun RepeaterRouteMenu(vm: AppViewModel, c: Contact) {
    var open by remember { mutableStateOf(false) }
    Box {
        IconButton(onClick = { open = true }, enabled = !vm.busy && !vm.reconnecting) {
            Icon(Icons.Default.MoreVert, stringResource(R.string.menu))
        }
        DropdownMenu(expanded = open, onDismissRequest = { open = false }) {
            RouteMenuItems(vm, c) { open = false }
        }
    }
}

/** A small lock mark for a repeater whose route is locked. */
@Composable
internal fun RouteLockBadge() {
    Surface(color = MaterialTheme.colorScheme.tertiaryContainer, shape = MaterialTheme.shapes.small) {
        Row(Modifier.padding(horizontal = 6.dp, vertical = 2.dp), verticalAlignment = Alignment.CenterVertically) {
            Icon(Icons.Default.Lock, null, modifier = Modifier.size(12.dp), tint = MaterialTheme.colorScheme.onTertiaryContainer)
            Text(stringResource(R.string.route_locked_badge), style = MaterialTheme.typography.labelMedium,
                color = MaterialTheme.colorScheme.onTertiaryContainer, modifier = Modifier.padding(start = 4.dp))
        }
    }
}

// ---- the sheet and its dialogs ----

/** The Route sheet and the questions that come with it; one place for the whole app. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun RouteHost(vm: AppViewModel) {
    val openSheet = vm.routeSheet
    if (openSheet != null && !vm.routeMapOpen) {
        val sheet = rememberModalBottomSheetState(skipPartiallyExpanded = true)
        ModalBottomSheet(onDismissRequest = { vm.closeRoute() }, sheetState = sheet) {
            RouteSheet(vm, openSheet)
        }
    }
    vm.removeAsk?.let { ask ->
        AlertDialog(
            onDismissRequest = { vm.removeAsk = null },
            title = { Text(stringResource(R.string.remove_title, ask.name)) },
            text = { Text(stringResource(if (ask.contact != null) R.string.remove_text else R.string.remove_text_offline)) },
            confirmButton = {
                TextButton(onClick = { vm.confirmRemove() }) {
                    Text(stringResource(R.string.remove_btn), color = MaterialTheme.colorScheme.error)
                }
            },
            dismissButton = { TextButton(onClick = { vm.removeAsk = null }) { Text(stringResource(R.string.cancel)) } },
        )
    }
    vm.routeFloodAsk?.let { ask ->
        AlertDialog(
            onDismissRequest = { vm.answerFlood(false) },
            title = { Text(stringResource(if (ask.returnPath) R.string.route_return_ask_title else R.string.route_flood_ask_title)) },
            text = { Text(stringResource(if (ask.returnPath) R.string.route_return_ask_text else R.string.route_flood_ask_text, ask.contact.name)) },
            confirmButton = { TextButton(onClick = { vm.answerFlood(true) }) { Text(stringResource(R.string.route_flood_ask_yes)) } },
            dismissButton = { TextButton(onClick = { vm.answerFlood(false) }) { Text(stringResource(R.string.route_flood_ask_no)) } },
        )
    }
    if (vm.removeBondAsk != null) {
        AlertDialog(
            onDismissRequest = { vm.answerRemoveBond(false) },
            title = { Text(stringResource(R.string.dfu_remove_bond_title)) },
            text = { Text(stringResource(R.string.dfu_remove_bond_text)) },
            confirmButton = { TextButton(onClick = { vm.answerRemoveBond(true) }) { Text(stringResource(R.string.dfu_remove_bond_yes)) } },
            dismissButton = { TextButton(onClick = { vm.answerRemoveBond(false) }) { Text(stringResource(R.string.cancel)) } },
        )
    }
    if (vm.txOffAsk) {
        AlertDialog(
            onDismissRequest = { vm.txOffAsk = false },
            title = { Text(stringResource(R.string.tx_off_title)) },
            text = { Text(stringResource(R.string.tx_off_text)) },
            confirmButton = { TextButton(onClick = { vm.turnTxOn() }) { Text(stringResource(R.string.tx_on_btn)) } },
            dismissButton = { TextButton(onClick = { vm.txOffAsk = false }) { Text(stringResource(R.string.cancel)) } },
        )
    }
    vm.routeResetAsk?.let {
        AlertDialog(
            onDismissRequest = { vm.routeResetAsk = null },
            title = { Text(stringResource(R.string.route_reset_locked_title)) },
            text = { Text(stringResource(R.string.route_reset_locked_text)) },
            confirmButton = { TextButton(onClick = { vm.confirmResetLocked() }) { Text(stringResource(R.string.route_reset_locked_yes)) } },
            dismissButton = { TextButton(onClick = { vm.routeResetAsk = null }) { Text(stringResource(R.string.cancel)) } },
        )
    }
}

/** "Аз → A → B → Repeater"; direct and flood in words. [hops] null: flood. */
@Composable
internal fun routeChain(vm: AppViewModel, c: Contact, hops: List<ByteArray>?): String {
    if (hops == null) return stringResource(R.string.route_flood)
    if (hops.isEmpty()) return stringResource(R.string.route_direct_label)
    val me = stringResource(R.string.route_me)
    val stamp = vm.routeInputsStamp
    val names = remember(vm, ManualRoutes.hex(c.publicKey), hops.joinToString(",") { ManualRoutes.hex(it) }, stamp) {
        vm.routeHopNames(c, hops)
    }
    return (listOf(me) + names + c.name.ifEmpty { ManualRoutes.hex(c.publicKey).take(8).uppercase() })
        .joinToString(" → ")
}

/** The hops the companion has for [c] now; null: flood. */
private fun currentHops(c: Contact): List<ByteArray>? = ManualRoutes.routeOf(c.frame)?.hops

@Composable
private fun SnrPill(hop: LinkTrace.Hop) {
    Surface(
        color = MaterialTheme.colorScheme.surfaceVariant,
        shape = MaterialTheme.shapes.small,
        modifier = Modifier.padding(bottom = 4.dp),
    ) {
        Text(
            String.format(Locale.ROOT, "⇄ %+.1f/%+.1f", hop.out, hop.inn),
            style = MaterialTheme.typography.labelSmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier.padding(horizontal = 6.dp, vertical = 3.dp),
        )
    }
}

/** A tappable glyph on a hop chip: a 48 dp touch target with a spoken description (TalkBack) and button role. */
@Composable
private fun HopChipAction(glyph: String, description: String, enabled: Boolean, tint: Color, onClick: () -> Unit) {
    Box(
        Modifier
            .sizeIn(minWidth = 48.dp, minHeight = 48.dp)
            .clickable(enabled = enabled, onClickLabel = description, role = Role.Button, onClick = onClick)
            .semantics { contentDescription = description },
        contentAlignment = Alignment.Center,
    ) {
        Text(glyph, style = MaterialTheme.typography.labelLarge, color = tint)
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun RouteSheet(vm: AppViewModel, c: Contact) {
    val key = ManualRoutes.hex(c.publicKey)
    val saved = vm.savedRoutes[key]
    val locked = saved?.locked == true
    val hashSize = vm.routeHashSize
    val canAct = !vm.busy && !vm.reconnecting
    // starts from the path the companion has (same hash size), so one hop can be changed without typing them all
    // keyed by the companion's path too: the sheet opens with the cached contact, the fresh one may differ
    val nowHex = ManualRoutes.routeOf(c.frame)?.hopsHex() ?: "-"
    val defaultText = ManualRoutes.routeOf(c.frame)?.takeIf { it.hops.isNotEmpty() && it.hashSize == hashSize }?.hopsHex() ?: ""
    val text = vm.currentRouteDraft(key, nowHex, defaultText)
    var query by remember(key) { mutableStateOf("") }
    val parse = remember(text, hashSize) { ManualRoutes.parse(text, hashSize) }
    val draftHex = remember(parse) { parse.hops.joinToString(",") { ManualRoutes.hex(it) } }
    val latestContact by rememberUpdatedState(c)
    val latestHops by rememberUpdatedState(parse.hops)
    val inputsStamp = vm.routeInputsStamp
    // the planner runs off the main thread and again only when its inputs changed
    val suggestions by produceState(
        initialValue = emptyList<io.github.n3tk0.loraota.tools.SuggestedRoute>(),
        vm, key, nowHex, inputsStamp,
    ) { value = vm.suggestedRoutesAsync(latestContact) }
    val smartChoices by produceState(
        initialValue = emptyList<io.github.n3tk0.loraota.tools.NextHopSuggestion>(),
        vm, key, draftHex, inputsStamp,
    ) { value = vm.smartNextHopsAsync(latestContact, latestHops) }
    val shown = remember(query, smartChoices) {
        val q = query.trim().lowercase(Locale.ROOT)
        val filtered = if (q.isEmpty()) smartChoices else smartChoices.filter {
            it.name.lowercase(Locale.ROOT).contains(q) || it.keyHex.startsWith(q)
        }
        filtered.take(8)
    }

    // two steps: now, remembered and suggested above; the editor (hops, search, hex) opens after "Change"
    var editing by rememberSaveable(key) { mutableStateOf(false) }
    val showEditor = editing || (text.isNotBlank() && text != defaultText)
    // the action buttons stay at the bottom of the sheet: with a long editor they were scrolled out of sight
    Column(Modifier.navigationBarsPadding()) {
    Column(
        Modifier.weight(1f, fill = false).verticalScroll(rememberScrollState()).padding(horizontal = 16.dp).padding(bottom = 12.dp),
        verticalArrangement = Arrangement.spacedBy(10.dp),
    ) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            Text(stringResource(R.string.route_title) + " · " + c.name, style = MaterialTheme.typography.titleLarge,
                modifier = Modifier.weight(1f, fill = false))
            if (locked) RouteLockBadge()
        }

        // what the companion has now
        Card(Modifier.fillMaxWidth()) {
            Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                Text(stringResource(R.string.route_current), style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.primary)
                Text(routeChain(vm, c, currentHops(c)), style = MaterialTheme.typography.titleMedium)
                Text(pluralStringResource(R.plurals.route_hash_info, hashSize, hashSize), style = MaterialTheme.typography.labelSmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
        }

        // what the phone remembers
        if (saved != null) {
            val differs = ManualRoutes.differs(c.frame, saved)
            Card(Modifier.fillMaxWidth()) {
                Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                    Text(stringResource(R.string.route_saved), style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.primary)
                    Text(routeChain(vm, c, saved.hops), style = MaterialTheme.typography.bodyLarge)
                    if (differs) Text(stringResource(if (c.hops == null) R.string.route_differs_flood else R.string.route_differs), style = MaterialTheme.typography.bodySmall,
                        color = if (c.hops == null) MaterialTheme.colorScheme.onSurfaceVariant else MaterialTheme.colorScheme.error)
                    if (locked) Text(stringResource(R.string.route_locked_note), style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant)
                    FlowRow(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                        if (differs) TextButton(onClick = { vm.reapplySaved(c) }, enabled = canAct) { Text(stringResource(R.string.route_apply_again)) }
                        TextButton(onClick = { vm.toggleRouteLock(c) }, enabled = canAct) {
                            Text(stringResource(if (locked) R.string.route_unlock else R.string.route_lock))
                        }
                        TextButton(onClick = { vm.forgetRoute(c) }, enabled = canAct) { Text(stringResource(R.string.route_forget)) }
                    }
                }
            }
        }

        if (suggestions.isNotEmpty()) {
            Text(stringResource(R.string.route_suggested_title), style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.primary)
            Column(Modifier.fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                for (s in suggestions) {
                    val targetLabel = c.name.ifEmpty { key.take(8).uppercase(Locale.ROOT) }
                    Card(
                        Modifier.fillMaxWidth().clickable(enabled = canAct) {
                            vm.updateRouteDraft(key, nowHex, s.hopKeys.joinToString(",") { it.take(hashSize * 2).lowercase(Locale.ROOT) })
                        },
                    ) {
                        if (s.hashCollision) {
                            Text(
                                stringResource(R.string.route_suggested_collision),
                                style = MaterialTheme.typography.labelSmall,
                                color = MaterialTheme.colorScheme.error,
                                modifier = Modifier.padding(start = 12.dp, end = 12.dp, top = 6.dp),
                            )
                        }
                        Row(
                            Modifier.fillMaxWidth().padding(horizontal = 12.dp, vertical = 8.dp),
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.spacedBy(8.dp),
                        ) {
                            Text(
                                "${s.hopNames.joinToString(" → ")} → $targetLabel",
                                style = MaterialTheme.typography.bodyMedium,
                                modifier = Modifier.weight(1f),
                            )
                            s.worstSnrDb?.let { snr ->
                                Text(
                                    stringResource(R.string.route_suggested_snr, String.format(Locale.ROOT, "%+.1f", snr)),
                                    style = MaterialTheme.typography.labelSmall,
                                    color = MaterialTheme.colorScheme.primary,
                                )
                            }
                        }
                    }
                }
            }
        }

        if (!showEditor) {
            OutlinedButton(onClick = { editing = true }, enabled = canAct, modifier = Modifier.fillMaxWidth()) {
                Text(stringResource(R.string.route_change_btn))
            }
        }
        if (showEditor) {
            // a new route: hops picked one by one, or typed
            Text(stringResource(R.string.route_new), style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.primary)
            Text(stringResource(R.string.route_pick_title), style = MaterialTheme.typography.labelMedium)
            if (parse.error == null && parse.hops.isNotEmpty()) {
                Text(routeChain(vm, c, parse.hops), style = MaterialTheme.typography.bodyLarge, fontWeight = FontWeight.Bold)
            } else if (parse.error == null) {
                Text(stringResource(R.string.route_none_picked), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            val chipHopNames = remember(vm, key, draftHex, inputsStamp) { vm.routeHopNames(c, parse.hops) }
            val matchedTrace = vm.routeTrace?.takeIf { it.route != null && it.tracedHopsHex == draftHex }?.route
            FlowRow(
                horizontalArrangement = Arrangement.spacedBy(4.dp),
                verticalArrangement = Arrangement.Center,
            ) {
                for ((i, h) in parse.hops.withIndex()) {
                    matchedTrace?.hops?.getOrNull(i)?.let { SnrPill(it) }
                    val name = chipHopNames.getOrElse(i) { vm.routeHopName(h) }
                    Surface(
                        color = MaterialTheme.colorScheme.secondaryContainer,
                        shape = MaterialTheme.shapes.small,
                        modifier = Modifier.padding(end = 2.dp, bottom = 4.dp),
                    ) {
                        Row(
                            Modifier.padding(horizontal = 8.dp, vertical = 3.dp),
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.spacedBy(6.dp),
                        ) {
                            Text(
                                "${i + 1}. $name",
                                style = MaterialTheme.typography.labelLarge,
                                color = MaterialTheme.colorScheme.onSecondaryContainer,
                            )
                            if (i > 0) {
                                HopChipAction(
                                    "←", stringResource(R.string.route_hop_earlier, name), canAct,
                                    MaterialTheme.colorScheme.primary,
                                ) { vm.updateRouteDraft(key, nowHex, ManualRoutes.move(text, i, i - 1)) }
                            }
                            if (i < parse.hops.lastIndex) {
                                HopChipAction(
                                    "→", stringResource(R.string.route_hop_later, name), canAct,
                                    MaterialTheme.colorScheme.primary,
                                ) { vm.updateRouteDraft(key, nowHex, ManualRoutes.move(text, i, i + 1)) }
                            }
                            HopChipAction(
                                "✕", stringResource(R.string.route_hop_remove, name), canAct,
                                MaterialTheme.colorScheme.onSecondaryContainer,
                            ) { vm.updateRouteDraft(key, nowHex, ManualRoutes.removeAt(text, i)) }
                        }
                    }
                }
                if (parse.hops.isNotEmpty()) {
                    matchedTrace?.hops?.getOrNull(parse.hops.size)?.let { SnrPill(it) }
                }
            }
            FlowRow(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                TextButton(onClick = { vm.updateRouteDraft(key, nowHex, ManualRoutes.dropLast(text)) }, enabled = canAct && text.isNotBlank()) {
                    Text(stringResource(R.string.route_remove_last))
                }
                TextButton(onClick = { vm.updateRouteDraft(key, nowHex, ManualRoutes.reverse(text)) }, enabled = canAct && parse.hops.size >= 2) {
                    Text(stringResource(R.string.route_reverse))
                }
                TextButton(onClick = { vm.updateRouteDraft(key, nowHex, "") }, enabled = canAct && text.isNotBlank()) {
                    Text(stringResource(R.string.route_clear))
                }
                TextButton(onClick = { vm.routeMapOpen = true }, enabled = canAct) {
                    Text(stringResource(R.string.route_pick_map))
                }
            }
            OutlinedTextField(
                value = query, onValueChange = { query = it }, singleLine = true, enabled = canAct,
                label = { Text(stringResource(R.string.route_search)) }, modifier = Modifier.fillMaxWidth(),
            )
            val nextHeader = if (parse.hops.isEmpty()) {
                stringResource(R.string.route_next_from_me)
            } else {
                stringResource(
                    R.string.route_next_after,
                    chipHopNames.lastOrNull() ?: ManualRoutes.hex(parse.hops.last()).uppercase(Locale.ROOT),
                )
            }
            Text(nextHeader, style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
            if (shown.isEmpty()) {
                Text(stringResource(R.string.route_no_matches), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            Column(Modifier.fillMaxWidth()) {
                for (s in shown) {
                    val hash = s.keyHex.take(hashSize * 2)
                    Row(
                        Modifier.fillMaxWidth().clickable(enabled = canAct) { vm.updateRouteDraft(key, nowHex, ManualRoutes.append(text, hash)) }.padding(vertical = 8.dp),
                        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp),
                    ) {
                        Text(
                            if (s.isDirectOrNeighbor) "★ ${s.name}" else s.name,
                            style = MaterialTheme.typography.bodyMedium,
                            modifier = Modifier.weight(1f),
                        )
                        if (s.isDirectOrNeighbor) {
                            Surface(color = MaterialTheme.colorScheme.primaryContainer, shape = MaterialTheme.shapes.small) {
                                Text(
                                    stringResource(if (parse.hops.isEmpty()) R.string.route_badge_direct else R.string.route_badge_neighbor),
                                    style = MaterialTheme.typography.labelSmall,
                                    color = MaterialTheme.colorScheme.onPrimaryContainer,
                                    modifier = Modifier.padding(horizontal = 5.dp, vertical = 1.dp),
                                )
                            }
                        }
                        s.snrDb?.let { snr ->
                            Text(
                                String.format(Locale.ROOT, "%+.1f dB", snr),
                                style = MaterialTheme.typography.labelSmall,
                                color = MaterialTheme.colorScheme.primary,
                            )
                        }
                        s.distanceKm?.let { km ->
                            val distLabel = String.format(Locale.ROOT, "%.1f km %s", km, s.cardinal ?: "").trim()
                            Text(
                                distLabel,
                                style = MaterialTheme.typography.labelSmall,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                            )
                        }
                        Text(
                            hash.uppercase(Locale.ROOT),
                            style = MaterialTheme.typography.labelMedium,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    }
                }
            }
            OutlinedTextField(
                value = text, onValueChange = { vm.updateRouteDraft(key, nowHex, it) }, enabled = canAct,
                label = { Text(stringResource(R.string.route_hex_label)) },
                isError = parse.error != null, modifier = Modifier.fillMaxWidth(),
                supportingText = {
                    when (parse.error) {
                        RouteError.BAD_HEX -> Text(stringResource(R.string.route_err_bad_hex, parse.badToken ?: ""))
                        RouteError.WRONG_SIZE -> Text(stringResource(R.string.route_err_size, parse.badToken ?: "", hashSize, hashSize * 2))
                        RouteError.TOO_MANY -> Text(stringResource(R.string.route_err_many, ManualRoutes.maxHops(hashSize)))
                        null -> Text(pluralStringResource(R.plurals.route_hash_info, hashSize, hashSize))
                    }
                },
            )

        }
        RouteTraceResult(vm)
    }
    HorizontalDivider()
    Column(
        Modifier.fillMaxWidth().padding(horizontal = 16.dp).padding(top = 8.dp, bottom = 16.dp),
        verticalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
            if (showEditor) {
                Button(onClick = { vm.setRoute(c, parse.hops) }, enabled = canAct && parse.error == null && parse.hops.isNotEmpty()) {
                    Text(stringResource(R.string.route_set))
                }
            }
            OutlinedButton(onClick = { vm.setRoute(c, emptyList()) }, enabled = canAct) { Text(stringResource(R.string.route_direct_btn)) }
            OutlinedButton(onClick = { vm.resetRoute(c) }, enabled = canAct) { Text(stringResource(R.string.route_reset_btn)) }
            val curHops = currentHops(c)
            val isDraftDiff = parse.error == null && parse.hops.isNotEmpty() && (
                curHops == null ||
                    curHops.size != parse.hops.size ||
                    curHops.indices.any { idx -> !curHops[idx].contentEquals(parse.hops[idx]) }
                )
            if (isDraftDiff) {
                OutlinedButton(onClick = { vm.traceDraftRoute(c, parse.hops) }, enabled = canAct) {
                    Text(stringResource(R.string.route_check_draft))
                }
            } else {
                OutlinedButton(onClick = { vm.traceRoute(c) }, enabled = canAct) {
                    Text(stringResource(R.string.route_check))
                }
            }
            val resolveHops = if (parse.error == null && parse.hops.isNotEmpty()) parse.hops else currentHops(c).orEmpty()
            val resolveNames = remember(vm, key, resolveHops.joinToString(",") { ManualRoutes.hex(it) }, inputsStamp) {
                vm.routeHopNames(c, resolveHops)
            }
            if (vm.unresolvedIn(resolveNames, resolveHops)) {
                OutlinedButton(onClick = { vm.resolveRouteHops(c, resolveHops) }, enabled = canAct) {
                    Text(stringResource(R.string.route_resolve_btn))
                }
            }
        }

        if (vm.busy) Busy(vm)
        Message(vm)
    }
    }
}

/** The SNR of every link of the last check. */
@Composable
private fun RouteTraceResult(vm: AppViewModel) {
    val t = vm.routeTrace ?: return
    val note = when (t.state) {
        LinkState.MEASURING -> stringResource(R.string.link_state_measuring)
        LinkState.NO_REPLY -> stringResource(R.string.link_state_no_reply)
        LinkState.FAILED -> stringResource(R.string.link_state_failed)
        LinkState.NO_BUDGET -> stringResource(R.string.link_state_budget)
        LinkState.NOT_DIRECT -> stringResource(R.string.route_trace_none)
        else -> null
    }
    Column(Modifier.fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(2.dp)) {
        if (note != null) Text(note, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        val route = t.route
        if (route != null) {
            val names = listOf(stringResource(R.string.route_me)) + t.names
            for ((i, h) in route.hops.withIndex()) HopRow(names.getOrElse(i) { "?" }, names.getOrElse(i + 1) { "?" }, h.out, h.inn)
        }
    }
}
