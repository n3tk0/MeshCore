package io.github.n3tk0.loraota.desktop

import androidx.compose.foundation.VerticalScrollbar
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.rememberScrollbarAdapter
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.Checkbox
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Dialog
import io.github.n3tk0.loraota.backup.Backup
import io.github.n3tk0.loraota.backup.BackupCompare
import io.github.n3tk0.loraota.backup.BackupItem
import io.github.n3tk0.loraota.backup.DeviceKind
import io.github.n3tk0.loraota.backup.DiffRow
import io.github.n3tk0.loraota.backup.RepeaterBackup
import io.github.n3tk0.loraota.tools.RepeaterFilter
import io.github.n3tk0.loraota.ui.DangerCard
import io.github.n3tk0.loraota.ui.LocalUiText
import io.github.n3tk0.loraota.ui.plural
import io.github.n3tk0.loraota.ui.str
import io.github.n3tk0.loraota.ui.successColors
import java.awt.Desktop
import java.io.File
import java.text.DateFormat
import java.util.Date

private const val MAX_COMPARE_NAMES = 12

@Composable
internal fun DesktopBackupsScreen(
    m: DesktopModel,
    onPickFile: (String, Array<String>) -> File?,
    onSaveFile: (String, String) -> File?,
) {
    val restoring = m.restoreFrom
    if (restoring != null) {
        DesktopRestoreView(m, restoring)
        return
    }
    var exportOf by remember { mutableStateOf<Backup?>(null) }
    var deleting by remember { mutableStateOf<Backup?>(null) }
    var comparing by remember { mutableStateOf<Pair<Backup, Backup>?>(null) }

    Column(Modifier.fillMaxSize()) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            Text("Backup", style = MaterialTheme.typography.headlineSmall, modifier = Modifier.weight(1f))
            if (m.companion != null) {
                OutlinedButton({ m.backupCompanionNow() }, enabled = !m.busy) {
                    Text(tr("Backup companion", "Backup companion"))
                }
            }
            if (m.repeater != null) {
                OutlinedButton({ m.backupNow() }, enabled = !m.busy) {
                    Text(tr("Backup repeater", "Backup repeater"))
                }
            }
            OutlinedButton({
                onPickFile(tr("Backup файл от телефона или компютъра", "Backup file from the phone or a computer"), arrayOf(".json", ".mcbackup"))
                    ?.let { m.pickImportFile(it) }
            }, enabled = !m.busy) { Text(tr("Внеси...", "Import...")) }
            OutlinedButton({
                runCatching {
                    if (Desktop.isDesktopSupported()) Desktop.getDesktop().open(AppDirs.base)
                }.onFailure { m.error = it.message ?: it.toString() }
            }) { Text(tr("Папка с данни", "Data folder")) }
        }
        Spacer(Modifier.height(6.dp))
        Text(
            tr(
                "Прави се автоматично преди всеки ъпдейт. Пази се шифрован за този потребител на Windows. \"Изнеси\" дава файл с парола, който телефонът също чете. Можеш да пуснеш .json файл директно в прозореца.",
                "Made automatically before every update. Kept encrypted for this Windows user. \"Export\" gives a password-protected file that the phone reads too. You can drag and drop a .json file onto the window.",
            ),
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        Spacer(Modifier.height(10.dp))

        if (m.backups.isEmpty()) {
            Text(str("backup_none"), color = MaterialTheme.colorScheme.onSurfaceVariant)
        } else {
            val listState = rememberLazyListState()
            Box(Modifier.weight(1f).fillMaxWidth()) {
                LazyColumn(
                    state = listState,
                    modifier = Modifier.fillMaxSize().padding(end = 12.dp),
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    items(m.backups, key = { it.file }) { b ->
                        val sameDevice = m.backups.filter { it.deviceKey == b.deviceKey }
                        val older = sameDevice.getOrNull(sameDevice.indexOf(b) + 1)
                        val canRestore = when (b.kind) {
                            DeviceKind.COMPANION -> m.companion != null
                            DeviceKind.REPEATER -> m.companion != null && m.repeater != null
                        }
                        BackupCard(
                            b = b,
                            older = older,
                            busy = m.busy,
                            canRestore = canRestore,
                            onRestore = { m.startRestore(b) },
                            onCompare = { older?.let { comparing = it to b } },
                            onExport = { exportOf = b },
                            onDelete = { deleting = b },
                        )
                    }
                }
                VerticalScrollbar(
                    adapter = rememberScrollbarAdapter(listState),
                    modifier = Modifier.align(Alignment.CenterEnd).fillMaxHeight(),
                )
            }
        }
    }

    comparing?.let { (a, b) ->
        DesktopBackupCompareDialog(a, b) { comparing = null }
    }
    deleting?.let { b ->
        AlertDialog(
            onDismissRequest = { deleting = null },
            title = { Text(str("backup_delete_title")) },
            text = { Text("${b.deviceName.ifEmpty { b.deviceKey.take(12) }} · ${backupStamp(b)}") },
            confirmButton = {
                TextButton({ m.deleteBackup(b); deleting = null }) {
                    Text(str("backup_delete"), color = MaterialTheme.colorScheme.error)
                }
            },
            dismissButton = { TextButton({ deleting = null }) { Text(str("cancel")) } },
        )
    }
    exportOf?.let { b ->
        PasswordAskDialog(
            title = tr("Парола за файла", "Password for the file"),
            allowEmpty = false,
            onClose = { exportOf = null },
        ) { pw ->
            exportOf = null
            onSaveFile(tr("Изнеси backup", "Export backup"), safeFileName(b.deviceName.ifEmpty { "backup" }) + ".json")
                ?.let { m.exportBackup(b, it, pw) }
        }
    }
    m.pendingImportFile?.let { f ->
        PasswordAskDialog(
            title = tr("Парола на файла", "The file's password"),
            allowEmpty = false,
            onClose = { m.pendingImportFile = null },
        ) { pw ->
            m.pendingImportFile = null
            m.importBackup(f, pw)
        }
    }
}

@Composable
private fun backupStamp(b: Backup): String {
    val locale = LocalUiText.current.locale
    return remember(b.time, locale) {
        DateFormat.getDateTimeInstance(DateFormat.MEDIUM, DateFormat.SHORT, locale).format(Date(b.time))
    }
}

@Composable
private fun backupSummary(b: Backup): String {
    val parts = ArrayList<String>()
    val s = b.count(BackupItem.GROUP_SETTING)
    parts.add(plural("backup_settings", s, s))
    if (b.kind == DeviceKind.COMPANION) {
        val ch = b.count(BackupItem.GROUP_CHANNEL)
        val ct = b.count(BackupItem.GROUP_CONTACT)
        parts.add(plural("backup_channels", ch, ch))
        parts.add(plural("backup_contacts", ct, ct))
        parts.add(str(if (b.privateKey != null) "backup_with_key" else "backup_no_key"))
    }
    return parts.joinToString(" · ")
}

@Composable
private fun BackupCard(
    b: Backup,
    older: Backup?,
    busy: Boolean,
    canRestore: Boolean,
    onRestore: () -> Unit,
    onCompare: () -> Unit,
    onExport: () -> Unit,
    onDelete: () -> Unit,
) {
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                    Text(
                        "${b.deviceName.ifEmpty { b.deviceKey.take(12) }} · ${backupStamp(b)}",
                        style = MaterialTheme.typography.titleMedium,
                    )
                    Text(
                        (if (b.kind == DeviceKind.COMPANION) "Companion" else "Repeater") + " · " +
                            str(if (b.auto) "backup_auto" else "backup_manual") +
                            (if (b.firmware.isNotEmpty()) " · ${b.firmware}" else ""),
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                    Text(backupSummary(b), style = MaterialTheme.typography.bodySmall)
                    if (b.hasIncomplete) {
                        Text(str("backup_filter_incomplete_short"), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
                    }
                }
            }
            Row(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                TextButton(onClick = onRestore, enabled = !busy && canRestore) { Text(str("backup_restore")) }
                if (older != null) {
                    TextButton(onClick = onCompare, enabled = !busy) { Text(str("offline_backup_compare")) }
                }
                TextButton(onClick = onExport, enabled = !busy) { Text(str("backup_export")) }
                TextButton(onClick = onDelete, enabled = !busy) {
                    Text(str("backup_delete"), color = MaterialTheme.colorScheme.error)
                }
            }
        }
    }
}

/** Restore preview: differences between the backup and the live device, each with a checkbox. */
@Composable
private fun DesktopRestoreView(m: DesktopModel, b: Backup) {
    val activeKey = m.backupDeviceKey(b.kind)
    val scroll = rememberScrollState()
    Column(Modifier.fillMaxSize()) {
        Text(str("restore_title", backupStamp(b)), style = MaterialTheme.typography.headlineSmall)
        Spacer(Modifier.height(8.dp))
        Box(Modifier.weight(1f).fillMaxWidth()) {
            Column(
                Modifier.fillMaxSize().verticalScroll(scroll).padding(end = 14.dp),
                verticalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                if (activeKey.isNotEmpty() && b.deviceKey != activeKey) {
                    DangerCard(str("restore_other_device", b.deviceName))
                }
                if (m.restoreRows.isEmpty()) {
                    Text(str("restore_same"))
                } else {
                    Text(str("restore_hint"), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                    val groups = listOf(
                        "group_settings" to m.restoreRows.filter { it.item.group == BackupItem.GROUP_KEY || it.item.group == BackupItem.GROUP_SETTING },
                        "group_channels" to m.restoreRows.filter { it.item.group == BackupItem.GROUP_CHANNEL },
                        "group_contacts" to m.restoreRows.filter { it.item.group == BackupItem.GROUP_CONTACT },
                    )
                    for ((titleKey, rows) in groups) {
                        if (rows.isEmpty()) continue
                        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                            Text(
                                str(titleKey),
                                style = MaterialTheme.typography.titleSmall,
                                color = MaterialTheme.colorScheme.primary,
                                modifier = Modifier.weight(1f),
                            )
                            if (rows.size > 1) {
                                TextButton(
                                    onClick = {
                                        for (r in rows) if (r.item.group != BackupItem.GROUP_KEY) m.restoreChecked[r.item.ref] = true
                                    },
                                    enabled = !m.busy,
                                ) { Text(str("q_select_all")) }
                                TextButton(
                                    onClick = {
                                        for (r in rows) m.restoreChecked[r.item.ref] = false
                                    },
                                    enabled = !m.busy,
                                ) { Text(str("q_select_none")) }
                            }
                        }
                        HorizontalDivider()
                        for (r in rows) RestoreDiffLine(m, b, r)
                    }
                }
            }
            VerticalScrollbar(
                adapter = rememberScrollbarAdapter(scroll),
                modifier = Modifier.align(Alignment.CenterEnd).fillMaxHeight(),
            )
        }
        HorizontalDivider(Modifier.padding(vertical = 8.dp))
        val selected = m.restoreRows.count { m.restoreChecked[it.item.ref] == true }
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
            if (m.restoreRows.isNotEmpty()) {
                Button(onClick = { m.applyRestore() }, enabled = selected > 0 && !m.busy) {
                    Text(str("restore_apply", selected))
                }
            }
            OutlinedButton(onClick = { m.closeRestore() }, enabled = !m.busy) { Text(str("back")) }
        }
    }
}

@Composable
private fun RestoreDiffLine(m: DesktopModel, b: Backup, r: DiffRow) {
    val ref = r.item.ref
    val on = m.restoreChecked[ref] == true
    Row(
        verticalAlignment = Alignment.Top,
        modifier = Modifier.fillMaxWidth().clickable(enabled = !m.busy) { m.restoreChecked[ref] = !on }.padding(vertical = 2.dp),
    ) {
        Checkbox(checked = on, onCheckedChange = { m.restoreChecked[ref] = it }, enabled = !m.busy)
        Column(Modifier.weight(1f).padding(top = 10.dp), verticalArrangement = Arrangement.spacedBy(2.dp)) {
            Text(backupItemLabel(r.item), style = MaterialTheme.typography.bodyLarge)
            if (r.item.incomplete) {
                Text(str("backup_filter_incomplete_short"), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
            }
            if (r.item.group != BackupItem.GROUP_CONTACT) {
                Text(backupItemValue(r.item, r.item.value), style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.primary)
                Text(
                    str("restore_now", r.current?.let { backupItemValue(r.item, it) } ?: str("restore_now_missing")),
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
            if (r.item.group == BackupItem.GROUP_KEY) {
                Text(str("restore_key_warning"), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
            }
            if (b.kind == DeviceKind.REPEATER && r.item.id in RepeaterBackup.NEEDS_RESTART) {
                Text(str("restore_restart_note"), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
            }
        }
    }
}

@Composable
private fun backupItemLabel(i: BackupItem): String = when (i.group) {
    BackupItem.GROUP_KEY -> str("item_identity")
    BackupItem.GROUP_CHANNEL -> i.label.ifEmpty { "#${i.id}" }
    BackupItem.GROUP_CONTACT -> i.label.ifEmpty { i.id.take(12) }
    else -> when (i.id) {
        "name" -> str("set_name")
        "radio" -> str("set_radio")
        "tx" -> str("set_tx")
        "latlon" -> str("set_latlon")
        "other" -> str("set_other")
        "pin" -> str("set_pin")
        "hash", "path.hash.mode" -> str("set_hash")
        "tuning" -> str("set_tuning")
        "autoadd" -> str("set_autoadd")
        "scope" -> str("set_scope")
        "af" -> str("set_af")
        "lat" -> str("set_lat")
        "lon" -> str("set_lon")
        "repeat" -> str("set_repeat")
        "advert.interval" -> str("set_advert_interval")
        "flood.advert.interval" -> str("set_flood_advert_interval")
        "guest.password" -> str("set_guest_password")
        "ro.password" -> str("set_ro_password")
        RepeaterBackup.PASSWORD -> str("set_admin_password")
        "owner.info" -> str("set_owner_info")
        "flood.max" -> str("set_flood_max")
        RepeaterBackup.OTA -> str("set_ota")
        else -> if (RepeaterFilter.isBackupId(i.id)) str("set_filter", i.id.removePrefix(RepeaterFilter.BACKUP_PREFIX)) else i.id
    }
}

@Composable
private fun backupItemValue(i: BackupItem, v: String): String {
    val n = v.split(',').map { it.trim().toLongOrNull() }
    return when {
        i.group == BackupItem.GROUP_KEY -> v.take(16) + "…"
        i.group == BackupItem.GROUP_CHANNEL -> {
            val name = runCatching {
                String(ByteArray(32) { v.substring(it * 2, it * 2 + 2).toInt(16).toByte() }, Charsets.UTF_8).substringBefore('\u0000')
            }.getOrDefault("")
            name.ifEmpty { "—" } + " · " + v.drop(64).take(8) + "…"
        }
        i.id == "radio" && i.group == BackupItem.GROUP_SETTING && n.size >= 4 && n.all { it != null } && ',' in v && n[0]!! > 10_000 ->
            "%.3f MHz · %s kHz · SF%d · CR%d".format(n[0]!! / 1000.0, (n[1]!! / 1000.0).toString().removeSuffix(".0"), n[2], n[3]) +
                if ((n.getOrNull(4) ?: 0L) != 0L) " · " + str("repeat_on") else ""
        i.id == "latlon" && n.size == 2 && n.all { it != null } -> "%.6f, %.6f".format(n[0]!! / 1e6, n[1]!! / 1e6)
        i.id == "tuning" && n.size == 2 && n.all { it != null } -> "rx %.2f · af %.2f".format(n[0]!! / 1000.0, n[1]!! / 1000.0)
        i.id == "scope" -> if (v.isEmpty()) str("none_value")
            else runCatching {
                String(ByteArray(minOf(31, v.length / 2)) { v.substring(it * 2, it * 2 + 2).toInt(16).toByte() }, Charsets.UTF_8).substringBefore('\u0000')
            }.getOrDefault(v)
        i.id == "pin" && v == "0" -> str("none_value")
        i.id == "guest.password" || i.id == "ro.password" || i.id == RepeaterBackup.PASSWORD ->
            if (v.isEmpty()) str("none_value") else "•".repeat(v.length.coerceAtMost(8))
        v.isEmpty() -> str("none_value")
        else -> v
    }
}

/** Two backups side by side (older first): settings, channels and contacts, secrets redacted (same as Android). */
@Composable
internal fun DesktopBackupCompareDialog(a: Backup, b: Backup, onClose: () -> Unit) {
    val (old, new) = remember(a, b) { BackupCompare.inTimeOrder(a, b) }
    val cmp = remember(old, new) { BackupCompare.compare(old, new) }
    val locale = LocalUiText.current.locale
    val fmt = remember(locale) { DateFormat.getDateTimeInstance(DateFormat.SHORT, DateFormat.SHORT, locale) }
    fun label(x: Backup) = "${x.deviceName.ifEmpty { x.deviceKey.take(8) }} · ${fmt.format(Date(x.time))}" +
        (if (x.firmware.isNotEmpty()) " · ${x.firmware.replace("|", " · ")}" else "")

    Dialog(onDismissRequest = onClose) {
        Surface(
            shape = MaterialTheme.shapes.large,
            tonalElevation = 6.dp,
            modifier = Modifier.width(620.dp).heightIn(max = 640.dp),
        ) {
            Column(Modifier.padding(20.dp)) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Text(str("compare_title"), style = MaterialTheme.typography.titleLarge, modifier = Modifier.weight(1f))
                    TextButton(onClick = onClose) { Text(str("back")) }
                }
                HorizontalDivider(Modifier.padding(vertical = 8.dp))
                val scroll = rememberScrollState()
                Box(Modifier.weight(1f, fill = false).fillMaxWidth()) {
                    Column(
                        Modifier.fillMaxWidth().verticalScroll(scroll).padding(end = 12.dp),
                        verticalArrangement = Arrangement.spacedBy(6.dp),
                    ) {
                        Text(str("compare_old", label(old)), style = MaterialTheme.typography.bodySmall)
                        Text(str("compare_new", label(new)), style = MaterialTheme.typography.bodySmall)
                        if (old.deviceKey != new.deviceKey) {
                            Text(str("compare_other_device"), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
                        }
                        if (cmp.isEmpty) {
                            Text(str("compare_none"), modifier = Modifier.padding(top = 8.dp))
                        }
                        if (cmp.settingsAdded.isNotEmpty() || cmp.settingsRemoved.isNotEmpty() || cmp.settingsChanged.isNotEmpty()) {
                            CompareSectionTitle(str("compare_settings"))
                            for (c in cmp.settingsChanged) CompareLine(c.label, "${c.old}  →  ${c.new}", c.secret, '~')
                            for (e in cmp.settingsAdded) CompareLine(e.label, e.value, e.secret, '+')
                            for (e in cmp.settingsRemoved) CompareLine(e.label, e.value, e.secret, '−')
                        }
                        if (cmp.channelsAdded.isNotEmpty() || cmp.channelsRemoved.isNotEmpty() || cmp.channelsChanged.isNotEmpty()) {
                            CompareSectionTitle(str("compare_channels"))
                            for (c in cmp.channelsChanged) {
                                val text = if (c.old == c.new) c.old else "${c.old}  →  ${c.new}"
                                CompareLine(c.label, text, c.secret, '~', note = if (c.secret) str("compare_secret_changed") else null)
                            }
                            for (e in cmp.channelsAdded) CompareLine("#${e.id}", e.label, false, '+')
                            for (e in cmp.channelsRemoved) CompareLine("#${e.id}", e.label, false, '−')
                        }
                        if (cmp.contactsOld != cmp.contactsNew || cmp.contactsAdded.isNotEmpty() || cmp.contactsRemoved.isNotEmpty()) {
                            CompareSectionTitle(str("compare_contacts"))
                            val d = cmp.contactsDelta
                            Text(
                                str("compare_contacts_count", cmp.contactsOld, cmp.contactsNew, if (d > 0) "+$d" else "$d"),
                                style = MaterialTheme.typography.bodyMedium,
                            )
                            CompareNames('+', cmp.contactsAdded)
                            CompareNames('−', cmp.contactsRemoved)
                        }
                    }
                    VerticalScrollbar(
                        adapter = rememberScrollbarAdapter(scroll),
                        modifier = Modifier.align(Alignment.CenterEnd).fillMaxHeight(),
                    )
                }
            }
        }
    }
}

@Composable
private fun CompareSectionTitle(text: String) {
    Text(text, style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.primary, modifier = Modifier.padding(top = 10.dp))
    HorizontalDivider()
}

@Composable
private fun CompareLine(key: String, value: String, secret: Boolean, mark: Char, note: String? = null) {
    Column(Modifier.fillMaxWidth()) {
        Text(
            "$mark $key",
            style = MaterialTheme.typography.labelMedium,
            fontFamily = FontFamily.Monospace,
            color = when (mark) {
                '+' -> successColors().accent
                '−' -> MaterialTheme.colorScheme.error
                else -> MaterialTheme.colorScheme.onSurface
            },
        )
        Text(value, style = MaterialTheme.typography.bodySmall, fontFamily = FontFamily.Monospace)
        val n = note ?: if (secret) str("compare_secret_changed") else null
        if (n != null && mark == '~') {
            Text(n, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
    }
}

@Composable
private fun CompareNames(mark: Char, names: List<String>) {
    if (names.isEmpty()) return
    val shown = names.take(MAX_COMPARE_NAMES).joinToString(", ") +
        if (names.size > MAX_COMPARE_NAMES) " … +${names.size - MAX_COMPARE_NAMES}" else ""
    Text(
        "$mark $shown",
        style = MaterialTheme.typography.bodySmall,
        color = if (mark == '+') successColors().accent else MaterialTheme.colorScheme.error,
    )
}
