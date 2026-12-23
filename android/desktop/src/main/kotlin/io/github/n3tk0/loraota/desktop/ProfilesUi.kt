package io.github.n3tk0.loraota.desktop

import androidx.compose.foundation.VerticalScrollbar
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.rememberScrollbarAdapter
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import io.github.n3tk0.loraota.backup.Backup
import io.github.n3tk0.loraota.backup.DeviceKind
import io.github.n3tk0.loraota.ui.ProfileBatchBody
import io.github.n3tk0.loraota.ui.str
import java.text.SimpleDateFormat
import java.util.Date

/**
 * Settings profiles and their apply to several repeaters. The phone saves a profile from its settings editor; this
 * program has none, so a profile comes from a saved backup of a repeater.
 */
@Composable
internal fun DesktopProfilesScreen(m: DesktopModel) {
    var fromBackup by remember { mutableStateOf<List<Backup>?>(null) }
    val scroll = rememberScrollState()
    Box(Modifier.fillMaxSize()) {
        Column(Modifier.fillMaxSize().verticalScroll(scroll).padding(end = 12.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
            Text(str("pbatch_title"), style = MaterialTheme.typography.headlineSmall)
            Card(Modifier.fillMaxWidth()) {
                Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        Text(str("profile_title"), style = MaterialTheme.typography.titleSmall, modifier = Modifier.weight(1f))
                        OutlinedButton({ fromBackup = m.backupFiles.list().filter { it.kind == DeviceKind.REPEATER } }, enabled = !m.busy) {
                            Text(tr("Нов от backup...", "New from a backup..."))
                        }
                    }
                    if (m.configProfiles.isEmpty()) Text(str("profile_empty"), style = MaterialTheme.typography.bodySmall)
                    for (p in m.configProfiles) {
                        Row(verticalAlignment = Alignment.CenterVertically) {
                            Text("${p.name} (${p.settings.size})", Modifier.weight(1f))
                            TextButton({ m.deleteProfile(p.name) }, enabled = !m.busy) { Text(str("backup_delete")) }
                        }
                    }
                }
            }
            if (m.companion == null) Text(tr("Свържи companion, за да приложиш профил.", "Connect a companion to apply a profile."))
            else ProfileBatchBody(m)
        }
        VerticalScrollbar(rememberScrollbarAdapter(scroll), Modifier.align(Alignment.CenterEnd).fillMaxHeight())
    }
    fromBackup?.let { list -> FromBackupDialog(m, list) { fromBackup = null } }
}

@Composable
private fun FromBackupDialog(m: DesktopModel, list: List<Backup>, close: () -> Unit) {
    var picked by remember { mutableStateOf<Backup?>(null) }
    var name by remember { mutableStateOf("") }
    AlertDialog(onDismissRequest = close,
        title = { Text(str("profile_save_current")) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                if (list.isEmpty()) Text(tr("Няма backup на repeater. Влез в repeater и натисни „Backup сега“.",
                    "No repeater backup yet. Log in to a repeater and press \"Backup now\"."))
                else {
                    Column(Modifier.heightIn(max = 260.dp).verticalScroll(rememberScrollState())) {
                        val date = SimpleDateFormat("yyyy-MM-dd HH:mm")
                        for (b in list) {
                            Row(Modifier.fillMaxWidth().clickable { picked = b }, verticalAlignment = Alignment.CenterVertically) {
                                RadioButton(picked === b, { picked = b })
                                Text("${b.deviceName} · ${date.format(Date(b.time))}")
                            }
                        }
                    }
                    OutlinedTextField(name, { name = it }, label = { Text(str("profile_name_hint")) }, singleLine = true)
                }
            }
        },
        confirmButton = {
            Button({ picked?.let { m.saveBackupAsProfile(name, it) }; close() }, enabled = picked != null && name.isNotBlank()) {
                Text(str("profile_save_current"))
            }
        },
        dismissButton = { TextButton(close) { Text(tr("Отказ", "Cancel")) } })
}
