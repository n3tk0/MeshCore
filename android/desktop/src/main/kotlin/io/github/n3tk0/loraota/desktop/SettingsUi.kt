package io.github.n3tk0.loraota.desktop

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.Checkbox
import androidx.compose.material3.LinearProgressIndicator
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
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import io.github.n3tk0.loraota.ui.WhatsNewList

/** The gear at the bottom of the navigation rail and its dialog. */
@Composable
internal fun SettingsButton(m: DesktopModel) {
    var open by remember { mutableStateOf(false) }
    TextButton({ open = true }) { Text("⚙", fontSize = 20.sp) }
    if (open) AlertDialog(onDismissRequest = { open = false },
        title = { Text(tr("Настройки", "Settings")) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Checkbox(m.minimizeToTray, { m.changeMinimizeToTray(it) })
                    Text(tr("При затваряне скривай в системния трей (опашката и DFU продължават)",
                        "Closing hides to the system tray (the queue and DFU keep running)"))
                }
                Text(tr("Версия: ", "Version: ") + (Update.runningVersion ?: "?"))
                val s = m.updater.state
                OutlinedButton({ m.updater.check(manual = true) }, enabled = s !is UpdateState.Checking) {
                    Text(tr("Провери за нова версия", "Check for a new version"))
                }
                when (s) {
                    is UpdateState.Checking -> Text(tr("Проверявам...", "Checking..."))
                    is UpdateState.UpToDate -> Text(tr("Това е последната версия.", "This is the newest version."))
                    is UpdateState.Available -> Text(tr("Има нова версия ${s.release.version}.", "New version ${s.release.version}."))
                    is UpdateState.Failed -> if (s.release == null)
                        Text(tr("Проверката не успя: ", "The check failed: ") + s.why, color = MaterialTheme.colorScheme.error)
                    else -> {}
                }
            }
        },
        confirmButton = { TextButton({ open = false }) { Text(tr("Затвори", "Close")) } })
}

/** The strip above the screens while there is a new version (check, download, install). */
@Composable
internal fun UpdateBanner(m: DesktopModel, quit: () -> Unit) {
    val u = m.updater
    val s = u.state
    val release = when (s) {
        is UpdateState.Available -> s.release
        is UpdateState.Downloading -> s.release
        is UpdateState.Ready -> s.release
        is UpdateState.Failed -> s.release ?: return
        else -> return
    }
    Surface(color = MaterialTheme.colorScheme.secondaryContainer, modifier = Modifier.fillMaxWidth()) {
        Column(Modifier.padding(horizontal = 12.dp, vertical = 4.dp)) {
            val changes = remember(release) { Update.runningVersion?.let { release.changesSince(it) }.orEmpty() }
            // a long list scrolls in here: it must not push the screen below out of the window
            Column(Modifier.heightIn(max = 220.dp).verticalScroll(rememberScrollState())) { WhatsNewList(changes) }
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Column(Modifier.weight(1f)) {
                    Text(when (s) {
                        is UpdateState.Downloading -> tr("Свалям версия ${release.version}...", "Downloading version ${release.version}...")
                        is UpdateState.Ready -> tr("Версия ${release.version} е свалена. Инсталирането затваря програмата.",
                            "Version ${release.version} is downloaded. Installing closes the program.")
                        is UpdateState.Failed -> tr("Ъпдейтът не успя: ", "The update failed: ") + s.why
                        else -> tr("Нова версия ${release.version}", "New version ${release.version}")
                    })
                    if (s is UpdateState.Downloading && s.total > 0)
                        LinearProgressIndicator({ s.done.toFloat() / s.total }, Modifier.fillMaxWidth())
                }
                when (s) {
                    is UpdateState.Available -> {
                        Button({ u.download(release) }) {
                            Text(if (release.msiUrl != null && InstallKind.isInstalled) tr("Свали", "Download")
                                else tr("Отвори страницата", "Open the page"))
                        }
                        TextButton({ u.skip(release) }) { Text(tr("Пропусни тази версия", "Skip this version")) }
                        TextButton({ u.dismiss() }) { Text(tr("По-късно", "Later")) }
                    }
                    is UpdateState.Downloading -> TextButton({ u.cancelDownload() }) { Text(tr("Отказ", "Cancel")) }
                    is UpdateState.Ready -> {
                        // not in the middle of an update of a device
                        Button({ u.install(quit) }, enabled = !m.busy) { Text(tr("Инсталирай", "Install")) }
                        TextButton({ u.dismiss() }) { Text(tr("По-късно", "Later")) }
                    }
                    else -> {
                        TextButton({ u.openPage(release) }) { Text(tr("Отвори страницата", "Open the page")) }
                        TextButton({ u.dismiss() }) { Text(tr("Затвори", "Close")) }
                    }
                }
        }
        }
    }
}
