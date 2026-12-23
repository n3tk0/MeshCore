package io.github.n3tk0.loraota.desktop

import androidx.compose.foundation.VerticalScrollbar
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.sizeIn
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.rememberScrollbarAdapter
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Dialog
import io.github.n3tk0.loraota.ble.Contact
import io.github.n3tk0.loraota.ota.LinkTrace
import io.github.n3tk0.loraota.tools.ManualRoutes
import io.github.n3tk0.loraota.tools.NextHopSuggestion
import io.github.n3tk0.loraota.tools.RouteError
import io.github.n3tk0.loraota.tools.SuggestedRoute
import io.github.n3tk0.loraota.ui.plural
import io.github.n3tk0.loraota.ui.str
import java.util.Locale

/** Small lock mark for a repeater whose route is locked (same as Android RouteLockBadge). */
@Composable
internal fun DesktopRouteLockBadge() {
    Surface(color = MaterialTheme.colorScheme.tertiaryContainer, shape = MaterialTheme.shapes.small) {
        Row(Modifier.padding(horizontal = 6.dp, vertical = 2.dp), verticalAlignment = Alignment.CenterVertically) {
            Icon(AppIcons.Lock, null, modifier = Modifier.size(12.dp), tint = MaterialTheme.colorScheme.onTertiaryContainer)
            Text(
                str("route_locked_badge"),
                style = MaterialTheme.typography.labelMedium,
                color = MaterialTheme.colorScheme.onTertiaryContainer,
                modifier = Modifier.padding(start = 4.dp),
            )
        }
    }
}

/** The ⋮ route menu on a repeater card or repeater header (same items as Android). */
@Composable
internal fun DesktopRepeaterRouteMenu(m: DesktopModel, c: Contact) {
    var open by remember { mutableStateOf(false) }
    Box {
        IconButton(onClick = { open = true }, enabled = !m.busy) {
            Icon(AppIcons.MoreVert, str("menu"))
        }
        DropdownMenu(expanded = open, onDismissRequest = { open = false }) {
            DropdownMenuItem(
                text = { Text(str("route_menu_open")) },
                onClick = { open = false; m.openRoute(c) },
            )
            DropdownMenuItem(
                text = { Text(str("route_menu_reset")) },
                onClick = { open = false; m.resetRoute(c) },
            )
        }
    }
}

/** Hosts the Route dialog and its confirmation dialogs. */
@Composable
internal fun DesktopRouteHost(m: DesktopModel) {
    m.routeSheet?.let { c ->
        DesktopRouteDialog(m, c)
    }
    m.routeResetAsk?.let {
        AlertDialog(
            onDismissRequest = { m.routeResetAsk = null },
            title = { Text(str("route_reset_locked_title")) },
            text = { Text(str("route_reset_locked_text")) },
            confirmButton = { TextButton({ m.confirmResetLocked() }) { Text(str("route_reset_locked_yes")) } },
            dismissButton = { TextButton({ m.routeResetAsk = null }) { Text(str("cancel")) } },
        )
    }
}

@Composable
internal fun desktopRouteChain(m: DesktopModel, c: Contact, hops: List<ByteArray>?): String {
    if (hops == null) return str("route_flood")
    if (hops.isEmpty()) return str("route_direct_label")
    val me = str("route_me")
    val stamp = m.routeInputsStamp
    val names = remember(m, ManualRoutes.hex(c.publicKey), hops.joinToString(",") { ManualRoutes.hex(it) }, stamp) {
        m.routeHopNames(c, hops)
    }
    return (listOf(me) + names + c.name.ifEmpty { ManualRoutes.hex(c.publicKey).take(8).uppercase(Locale.ROOT) })
        .joinToString(" → ")
}

private fun currentHopsOf(c: Contact): List<ByteArray>? = ManualRoutes.routeOf(c.frame)?.hops

@Composable
private fun DesktopSnrPill(hop: LinkTrace.Hop) {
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

@Composable
private fun DesktopHopChipAction(glyph: String, enabled: Boolean, tint: Color, onClick: () -> Unit) {
    Box(
        Modifier.sizeIn(minWidth = 28.dp, minHeight = 28.dp).clickable(enabled = enabled, onClick = onClick),
        contentAlignment = Alignment.Center,
    ) {
        Text(glyph, style = MaterialTheme.typography.labelLarge, color = tint)
    }
}

/** Manual route dialog with the same cards, suggestions, hop editor, search list and trace results as Android's RouteSheet. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun DesktopRouteDialog(m: DesktopModel, c: Contact) {
    val key = ManualRoutes.hex(c.publicKey)
    val saved = m.savedRoutes[key]
    val locked = saved?.locked == true
    val hashSize = m.routeHashSize
    val canAct = !m.busy
    val nowHex = ManualRoutes.routeOf(c.frame)?.hopsHex() ?: "-"
    val defaultText = ManualRoutes.routeOf(c.frame)?.takeIf { it.hops.isNotEmpty() && it.hashSize == hashSize }?.hopsHex() ?: ""
    val text = m.currentRouteDraft(key, nowHex, defaultText)
    var query by remember(key) { mutableStateOf("") }
    val parse = remember(text, hashSize) { ManualRoutes.parse(text, hashSize) }
    val draftHex = remember(parse) { parse.hops.joinToString(",") { ManualRoutes.hex(it) } }
    val latestContact by rememberUpdatedState(c)
    val latestHops by rememberUpdatedState(parse.hops)
    val inputsStamp = m.routeInputsStamp

    val suggestions by produceState(initialValue = emptyList<SuggestedRoute>(), m, key, nowHex, inputsStamp) {
        value = m.suggestedRoutesAsync(latestContact)
    }
    val smartChoices by produceState(initialValue = emptyList<NextHopSuggestion>(), m, key, draftHex, inputsStamp) {
        value = m.smartNextHopsAsync(latestContact, latestHops)
    }
    val shown = remember(query, smartChoices) {
        val q = query.trim().lowercase(Locale.ROOT)
        val filtered = if (q.isEmpty()) smartChoices else smartChoices.filter {
            it.name.lowercase(Locale.ROOT).contains(q) || it.keyHex.startsWith(q)
        }
        filtered.take(8)
    }

    var editing by remember(key) { mutableStateOf(false) }
    val showEditor = editing || (text.isNotBlank() && text != defaultText)

    Dialog(onDismissRequest = { m.closeRoute() }) {
        Surface(
            shape = MaterialTheme.shapes.large,
            tonalElevation = 6.dp,
            modifier = Modifier.width(660.dp).heightIn(max = 680.dp),
        ) {
            Column(Modifier.padding(20.dp)) {
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    Text(
                        str("route_title") + " · " + c.name,
                        style = MaterialTheme.typography.titleLarge,
                        modifier = Modifier.weight(1f),
                    )
                    if (locked) DesktopRouteLockBadge()
                    TextButton(onClick = { m.closeRoute() }) { Text(str("back")) }
                }
                HorizontalDivider(Modifier.padding(vertical = 8.dp))

                val scroll = rememberScrollState()
                Box(Modifier.weight(1f, fill = false).fillMaxWidth()) {
                    Column(
                        Modifier.fillMaxWidth().verticalScroll(scroll).padding(end = 14.dp, bottom = 8.dp),
                        verticalArrangement = Arrangement.spacedBy(10.dp),
                    ) {
                        // Current route card
                        Card(Modifier.fillMaxWidth()) {
                            Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                                Text(str("route_current"), style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.primary)
                                Text(desktopRouteChain(m, c, currentHopsOf(c)), style = MaterialTheme.typography.titleMedium)
                                Text(
                                    plural("route_hash_info", hashSize, hashSize),
                                    style = MaterialTheme.typography.labelSmall,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                )
                            }
                        }

                        // Saved route card
                        if (saved != null) {
                            val differs = ManualRoutes.differs(c.frame, saved)
                            Card(Modifier.fillMaxWidth()) {
                                Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                                    Text(str("route_saved"), style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.primary)
                                    Text(desktopRouteChain(m, c, saved.hops), style = MaterialTheme.typography.bodyLarge)
                                    if (differs) {
                                        Text(
                                            str(if (c.hops == null) "route_differs_flood" else "route_differs"),
                                            style = MaterialTheme.typography.bodySmall,
                                            color = if (c.hops == null) MaterialTheme.colorScheme.onSurfaceVariant else MaterialTheme.colorScheme.error,
                                        )
                                    }
                                    if (locked) {
                                        Text(
                                            str("route_locked_note"),
                                            style = MaterialTheme.typography.bodySmall,
                                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                                        )
                                    }
                                    FlowRow(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                                        if (differs) TextButton({ m.reapplySaved(c) }, enabled = canAct) { Text(str("route_apply_again")) }
                                        TextButton({ m.toggleRouteLock(c) }, enabled = canAct) {
                                            Text(str(if (locked) "route_unlock" else "route_lock"))
                                        }
                                        TextButton({ m.forgetRoute(c) }, enabled = canAct) { Text(str("route_forget")) }
                                    }
                                }
                            }
                        }

                        // Suggested routes cards
                        if (suggestions.isNotEmpty()) {
                            Text(str("route_suggested_title"), style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.primary)
                            Column(Modifier.fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                                for (s in suggestions) {
                                    val targetLabel = c.name.ifEmpty { key.take(8).uppercase(Locale.ROOT) }
                                    Card(
                                        Modifier.fillMaxWidth().clickable(enabled = canAct) {
                                            m.updateRouteDraft(key, nowHex, s.hopKeys.joinToString(",") { it.take(hashSize * 2).lowercase(Locale.ROOT) })
                                        },
                                    ) {
                                        if (s.hashCollision) {
                                            Text(
                                                str("route_suggested_collision"),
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
                                                    str("route_suggested_snr", String.format(Locale.ROOT, "%+.1f", snr)),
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
                                Text(str("route_change_btn"))
                            }
                        }

                        if (showEditor) {
                            Text(str("route_new"), style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.primary)
                            Text(str("route_pick_title"), style = MaterialTheme.typography.labelMedium)
                            if (parse.error == null && parse.hops.isNotEmpty()) {
                                Text(desktopRouteChain(m, c, parse.hops), style = MaterialTheme.typography.bodyLarge, fontWeight = FontWeight.Bold)
                            } else if (parse.error == null) {
                                Text(str("route_none_picked"), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                            }
                            val chipHopNames = remember(m, key, draftHex, inputsStamp) { m.routeHopNames(c, parse.hops) }
                            val matchedTrace = m.routeTrace?.takeIf { it.route != null && it.tracedHopsHex == draftHex }?.route
                            FlowRow(
                                horizontalArrangement = Arrangement.spacedBy(4.dp),
                                verticalArrangement = Arrangement.Center,
                            ) {
                                for ((i, h) in parse.hops.withIndex()) {
                                    matchedTrace?.hops?.getOrNull(i)?.let { DesktopSnrPill(it) }
                                    val name = chipHopNames.getOrElse(i) { m.routeHopName(h) }
                                    Surface(
                                        color = MaterialTheme.colorScheme.secondaryContainer,
                                        shape = MaterialTheme.shapes.small,
                                        modifier = Modifier.padding(end = 2.dp, bottom = 4.dp),
                                    ) {
                                        Row(
                                            Modifier.padding(horizontal = 8.dp, vertical = 3.dp),
                                            verticalAlignment = Alignment.CenterVertically,
                                            horizontalArrangement = Arrangement.spacedBy(4.dp),
                                        ) {
                                            Text(
                                                "${i + 1}. $name",
                                                style = MaterialTheme.typography.labelLarge,
                                                color = MaterialTheme.colorScheme.onSecondaryContainer,
                                            )
                                            if (i > 0) {
                                                DesktopHopChipAction("←", canAct, MaterialTheme.colorScheme.primary) {
                                                    m.updateRouteDraft(key, nowHex, ManualRoutes.move(text, i, i - 1))
                                                }
                                            }
                                            if (i < parse.hops.lastIndex) {
                                                DesktopHopChipAction("→", canAct, MaterialTheme.colorScheme.primary) {
                                                    m.updateRouteDraft(key, nowHex, ManualRoutes.move(text, i, i + 1))
                                                }
                                            }
                                            DesktopHopChipAction("✕", canAct, MaterialTheme.colorScheme.onSecondaryContainer) {
                                                m.updateRouteDraft(key, nowHex, ManualRoutes.removeAt(text, i))
                                            }
                                        }
                                    }
                                }
                                if (parse.hops.isNotEmpty()) {
                                    matchedTrace?.hops?.getOrNull(parse.hops.size)?.let { DesktopSnrPill(it) }
                                }
                            }

                            FlowRow(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                                TextButton({ m.updateRouteDraft(key, nowHex, ManualRoutes.dropLast(text)) }, enabled = canAct && text.isNotBlank()) {
                                    Text(str("route_remove_last"))
                                }
                                TextButton({ m.updateRouteDraft(key, nowHex, ManualRoutes.reverse(text)) }, enabled = canAct && parse.hops.size >= 2) {
                                    Text(str("route_reverse"))
                                }
                                TextButton({ m.updateRouteDraft(key, nowHex, "") }, enabled = canAct && text.isNotBlank()) {
                                    Text(str("route_clear"))
                                }
                            }

                            OutlinedTextField(
                                value = query,
                                onValueChange = { query = it },
                                singleLine = true,
                                enabled = canAct,
                                label = { Text(str("route_search")) },
                                modifier = Modifier.fillMaxWidth(),
                            )
                            val nextHeader = if (parse.hops.isEmpty()) str("route_next_from_me")
                            else str("route_next_after", chipHopNames.lastOrNull() ?: ManualRoutes.hex(parse.hops.last()).uppercase(Locale.ROOT))
                            Text(nextHeader, style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
                            if (shown.isEmpty()) {
                                Text(str("route_no_matches"), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                            }
                            Column(Modifier.fillMaxWidth()) {
                                for (s in shown) {
                                    val hash = s.keyHex.take(hashSize * 2)
                                    Row(
                                        Modifier.fillMaxWidth()
                                            .clickable(enabled = canAct) { m.updateRouteDraft(key, nowHex, ManualRoutes.append(text, hash)) }
                                            .padding(vertical = 7.dp),
                                        verticalAlignment = Alignment.CenterVertically,
                                        horizontalArrangement = Arrangement.spacedBy(6.dp),
                                    ) {
                                        Text(
                                            if (s.isDirectOrNeighbor) "★ ${s.name}" else s.name,
                                            style = MaterialTheme.typography.bodyMedium,
                                            modifier = Modifier.weight(1f),
                                        )
                                        if (s.isDirectOrNeighbor) {
                                            Surface(color = MaterialTheme.colorScheme.primaryContainer, shape = MaterialTheme.shapes.small) {
                                                Text(
                                                    str(if (parse.hops.isEmpty()) "route_badge_direct" else "route_badge_neighbor"),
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
                                            Text(
                                                String.format(Locale.ROOT, "%.1f km %s", km, s.cardinal ?: "").trim(),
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
                                value = text,
                                onValueChange = { m.updateRouteDraft(key, nowHex, it) },
                                enabled = canAct,
                                label = { Text(str("route_hex_label")) },
                                isError = parse.error != null,
                                modifier = Modifier.fillMaxWidth(),
                                supportingText = {
                                    when (parse.error) {
                                        RouteError.BAD_HEX -> Text(str("route_err_bad_hex", parse.badToken ?: ""))
                                        RouteError.WRONG_SIZE -> Text(str("route_err_size", parse.badToken ?: "", hashSize, hashSize * 2))
                                        RouteError.TOO_MANY -> Text(str("route_err_many", ManualRoutes.maxHops(hashSize)))
                                        null -> Text(plural("route_hash_info", hashSize, hashSize))
                                    }
                                },
                            )
                        }

                        DesktopRouteTraceResult(m)
                    }
                    VerticalScrollbar(
                        adapter = rememberScrollbarAdapter(scroll),
                        modifier = Modifier.align(Alignment.CenterEnd).fillMaxHeight(),
                    )
                }

                HorizontalDivider(Modifier.padding(vertical = 8.dp))
                FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                    if (showEditor) {
                        Button(onClick = { m.setRoute(c, parse.hops) }, enabled = canAct && parse.error == null && parse.hops.isNotEmpty()) {
                            Text(str("route_set"))
                        }
                    }
                    OutlinedButton(onClick = { m.setRoute(c, emptyList()) }, enabled = canAct) { Text(str("route_direct_btn")) }
                    OutlinedButton(onClick = { m.resetRoute(c) }, enabled = canAct) { Text(str("route_reset_btn")) }
                    val curHops = currentHopsOf(c)
                    val isDraftDiff = parse.error == null && parse.hops.isNotEmpty() && (
                        curHops == null ||
                            curHops.size != parse.hops.size ||
                            curHops.indices.any { idx -> !curHops[idx].contentEquals(parse.hops[idx]) }
                        )
                    if (isDraftDiff) {
                        OutlinedButton(onClick = { m.traceDraftRoute(c, parse.hops) }, enabled = canAct) { Text(str("route_check_draft")) }
                    } else {
                        OutlinedButton(onClick = { m.traceRoute(c) }, enabled = canAct) { Text(str("route_check")) }
                    }
                }
            }
        }
    }
}

@Composable
private fun DesktopRouteTraceResult(m: DesktopModel) {
    val t = m.routeTrace ?: return
    val note = when (t.state) {
        DesktopTraceState.MEASURING -> str("link_state_measuring")
        DesktopTraceState.NO_REPLY -> str("link_state_no_reply")
        DesktopTraceState.FAILED -> str("link_state_failed")
        DesktopTraceState.NO_BUDGET -> str("link_state_budget")
        DesktopTraceState.NOT_DIRECT -> str("route_trace_none")
        DesktopTraceState.OK -> null
    }
    Column(Modifier.fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(4.dp)) {
        if (note != null) Text(note, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        val route = t.route
        if (route != null) {
            val names = listOf(str("route_me")) + t.names
            for ((i, h) in route.hops.withIndex()) {
                val from = names.getOrElse(i) { "?" }
                val to = names.getOrElse(i + 1) { "?" }
                Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                    Text("$from → $to", style = MaterialTheme.typography.bodySmall, modifier = Modifier.weight(1f))
                    Text(
                        String.format(Locale.ROOT, "→ %+.1f dB · ← %+.1f dB", h.out, h.inn),
                        style = MaterialTheme.typography.labelMedium,
                        color = MaterialTheme.colorScheme.primary,
                    )
                }
            }
        }
    }
}
