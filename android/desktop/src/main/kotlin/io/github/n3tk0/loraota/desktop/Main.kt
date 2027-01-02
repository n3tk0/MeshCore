package io.github.n3tk0.loraota.desktop

import androidx.compose.foundation.VerticalScrollbar
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.rememberScrollbarAdapter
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
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Card
import androidx.compose.material3.Checkbox
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.NavigationRail
import androidx.compose.material3.NavigationRailItem
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.DisposableEffect
import io.github.n3tk0.loraota.ui.LocalUiText
import io.github.n3tk0.loraota.ui.QueueScreen
import io.github.n3tk0.loraota.ui.CliConsole
import io.github.n3tk0.loraota.ui.HealthScreen
import io.github.n3tk0.loraota.ui.SideChannelSuggestion
import io.github.n3tk0.loraota.ui.SideChannelChips
import io.github.n3tk0.loraota.ui.RepeaterFilterCard
import io.github.n3tk0.loraota.ui.RepeaterMailboxCard
import io.github.n3tk0.loraota.ui.MailboxBadge
import io.github.n3tk0.loraota.ota.hex
import io.github.n3tk0.loraota.ui.DiagnoseCard
import io.github.n3tk0.loraota.backup.DeviceKind
import androidx.compose.material3.FilterChip
import io.github.n3tk0.loraota.ui.str
import io.github.n3tk0.loraota.ui.WarningCard
import io.github.n3tk0.loraota.ui.WhatsNewList
import io.github.n3tk0.loraota.ui.whatsNew
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.key
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.input.key.type
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.unit.DpSize
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Window
import androidx.compose.ui.window.WindowPosition
import androidx.compose.ui.window.application
import androidx.compose.ui.window.isTraySupported
import androidx.compose.ui.window.rememberTrayState
import androidx.compose.ui.window.rememberWindowState
import io.github.n3tk0.loraota.ble.BleAdvert
import io.github.n3tk0.loraota.ble.Contact
import io.github.n3tk0.loraota.ota.FirmwareFile
import io.github.n3tk0.loraota.ota.OtaProtocol
import io.github.n3tk0.loraota.ota.Phase
import io.github.n3tk0.loraota.tools.ManualRoutes
import java.awt.FileDialog
import java.awt.Frame
import java.awt.datatransfer.DataFlavor
import java.awt.dnd.DnDConstants
import java.awt.dnd.DropTarget
import java.awt.dnd.DropTargetAdapter
import java.awt.dnd.DropTargetDropEvent
import java.io.File
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import javax.swing.SwingUtilities

fun main() {
    if (!SingleInstance.acquire()) return
    runApp()
}

private fun runApp() = application {
    val initialBounds = remember {
        SavedWindowBounds.parse(FileKeyValue(File(AppDirs.base, "settings.json")).get("window"))
            ?.let { if (titleBarOnScreen(it)) it else it.copy(x = null, y = null) }
    }
    val state = rememberWindowState(
        position = if (initialBounds?.x != null && initialBounds.y != null) WindowPosition(initialBounds.x.dp, initialBounds.y.dp)
        else WindowPosition.PlatformDefault,
        size = if (initialBounds != null) DpSize(initialBounds.width.dp, initialBounds.height.dp) else DpSize(1150.dp, 780.dp),
    )
    val scope = rememberCoroutineScope()
    val tray = rememberTrayState()
    val m = remember { DesktopModel(scope).also { it.notify = tray::show } }
    var visible by remember { mutableStateOf(true) }
    var opened by remember { mutableStateOf(0) }   // "Open" in the tray brings the window forward
    fun saveBounds() {
        val pos = state.position
        val x = if (pos.isSpecified) pos.x.value else null
        val y = if (pos.isSpecified) pos.y.value else null
        runCatching { m.saveWindowBounds(SavedWindowBounds(x, y, state.size.width.value, state.size.height.value)) }
    }
    fun quit() {
        saveBounds()
        m.shutdown()
        exitApplication()
    }
    fun open() {
        visible = true
        state.isMinimized = false
        opened++
    }
    LaunchedEffect(Unit) { m.checkHelper() }
    LaunchedEffect(Unit) { m.updater.check(manual = false) }
    LaunchedEffect(Unit) {
        while (true) {
            kotlinx.coroutines.delay(1000)
            if (withContext(Dispatchers.IO) { SingleInstance.takeShowRequest() }) open()
        }
    }
    AppTray(tray, ::open, ::quit)
    Window(
        onCloseRequest = {
            if (m.minimizeToTray && isTraySupported) {
                saveBounds()
                visible = false
            } else quit()
        },
        state = state,
        visible = visible,
        title = "MeshCore Сервиз",
    ) {
        LaunchedEffect(opened) { if (opened > 0) window.toFront() }
        // Drag-and-drop of .zip / .uf2 / .bin / .json / .mcbackup files onto the window
        DisposableEffect(window, m) {
            val prev = window.dropTarget
            window.dropTarget = DropTarget(window, object : DropTargetAdapter() {
                override fun drop(dtde: DropTargetDropEvent) {
                    runCatching {
                        dtde.acceptDrop(DnDConstants.ACTION_COPY)
                        if (dtde.transferable.isDataFlavorSupported(DataFlavor.javaFileListFlavor)) {
                            @Suppress("UNCHECKED_CAST")
                            val files = dtde.transferable.getTransferData(DataFlavor.javaFileListFlavor) as? List<File>
                            val first = files?.firstOrNull { it.isFile }
                            if (first != null) SwingUtilities.invokeLater { m.handleDroppedFile(first) }
                        }
                        dtde.dropComplete(true)
                    }.onFailure { runCatching { dtde.dropComplete(false) } }
                }
            })
            onDispose { window.dropTarget = prev }
        }
        AppTheme(m.theme) { App(m, ::quit) }
    }
}

/**
 * True when the top of a saved window is on a screen that is there now: a window saved on an
 * external monitor that is unplugged would otherwise open where it cannot be seen or dragged.
 */
private fun titleBarOnScreen(b: SavedWindowBounds): Boolean {
    val x = b.x ?: return false
    val y = b.y ?: return false
    val bar = java.awt.Rectangle(x.toInt() + 40, y.toInt(), (b.width.toInt() - 80).coerceAtLeast(40), 30)
    return runCatching {
        java.awt.GraphicsEnvironment.getLocalGraphicsEnvironment().screenDevices
            .any { it.defaultConfiguration.bounds.intersects(bar) }
    }.getOrDefault(false)
}

private val Green = Color(0xFF2E7D32)

@Composable
private fun AppTheme(theme: String, content: @Composable () -> Unit) {
    val dark = when (theme) {
        "dark" -> true
        "light" -> false
        else -> isSystemInDarkTheme()
    }
    val scheme = if (dark) darkColorScheme(primary = Color(0xFF81C784), secondary = Color(0xFFA5D6A7))
    else lightColorScheme(primary = Green, secondary = Color(0xFF558B2F))
    MaterialTheme(colorScheme = scheme) {
        CompositionLocalProvider(LocalUiText provides Texts.ui) { Surface(Modifier.fillMaxSize()) { content() } }
    }
}

@Composable
private fun App(m: DesktopModel, quit: () -> Unit) {
    Column(Modifier.fillMaxSize()) {
        UpdateBanner(m, quit)
        Row(Modifier.weight(1f)) {
            NavigationRail {
                NavigationRailItem(m.screen == Screen.COMPANION || m.screen == Screen.REPEATERS || m.screen == Screen.REPEATER,
                    { m.screen = if (m.companion != null) (if (m.repeater != null && m.screen == Screen.REPEATERS) Screen.REPEATER else Screen.REPEATERS) else Screen.COMPANION },
                    icon = { Icon(AppIcons.Router, null) }, label = { Text(tr("Repeater-и", "Repeaters")) })
                NavigationRailItem(m.screen == Screen.QUEUE, { m.openQueue() },
                    icon = { Icon(AppIcons.Queue, null) }, label = { Text(tr("Опашка", "Queue")) })
                NavigationRailItem(m.screen == Screen.PROFILES, { m.openProfiles() },
                    icon = { Icon(AppIcons.Tune, null) }, label = { Text(tr("Профили", "Profiles")) })
                NavigationRailItem(m.screen == Screen.CLI, { m.openCli() },
                    icon = { Icon(AppIcons.Terminal, null) }, label = { Text("CLI") })
                NavigationRailItem(m.screen == Screen.HEALTH, { m.openHealth(if (m.repeater != null) DeviceKind.REPEATER else DeviceKind.COMPANION) },
                    icon = { Icon(AppIcons.Health, null) }, label = { Text("Health") })
                NavigationRailItem(m.screen == Screen.DFU, { m.openDfu() },
                    icon = { Icon(AppIcons.Bluetooth, null) }, label = { Text("DFU") })
                NavigationRailItem(m.screen == Screen.BACKUPS, { m.openBackups() },
                    icon = { Icon(AppIcons.Inventory, null) }, label = { Text("Backup") })
                Spacer(Modifier.weight(1f))
                SettingsButton(m)
                TextButton({ m.cycleTheme() }) {
                    Text(when (m.theme) {
                        "light" -> tr("Светла", "Light")
                        "dark" -> tr("Тъмна", "Dark")
                        else -> tr("Авто", "Auto")
                    })
                }
                TextButton({ m.setLanguage(if (m.lang == "bg") "en" else "bg") }) { Text(if (m.lang == "bg") "EN" else "БГ") }
            }
            Box(Modifier.weight(1f).fillMaxHeight().padding(16.dp)) {
                when (m.screen) {
                    Screen.COMPANION -> CompanionScreen(m)
                    Screen.REPEATERS -> RepeatersScreen(m)
                    Screen.REPEATER -> RepeaterScreen(m)
                    Screen.QUEUE -> Row {
                        val scroll = rememberScrollState()
                        Box(Modifier.weight(1.4f).fillMaxHeight()) {
                            Column(
                                Modifier.fillMaxSize().verticalScroll(scroll).padding(end = 12.dp),
                                verticalArrangement = Arrangement.spacedBy(8.dp),
                            ) {
                                Title(str("q_title"))
                                if (m.companion == null) Text(tr("Свържи companion, за да започнеш опашка.", "Connect a companion to start a queue."))
                                else QueueScreen(m, running = { RunningPanel(m) }, releasesError = {})
                            }
                            VerticalScrollbar(rememberScrollbarAdapter(scroll), Modifier.align(Alignment.CenterEnd).fillMaxHeight())
                        }
                        Spacer(Modifier.width(12.dp))
                        LogPanel(m, Modifier.weight(1f))
                    }
                    Screen.PROFILES -> DesktopProfilesScreen(m)
                    Screen.CLI -> {
                        val scroll = rememberScrollState()
                        Box(Modifier.fillMaxSize()) {
                            Column(
                                Modifier.fillMaxSize().verticalScroll(scroll).padding(end = 12.dp),
                                verticalArrangement = Arrangement.spacedBy(8.dp),
                            ) {
                                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                                    Title("CLI")
                                    FilterChip(m.cliCompanion, { m.cliCompanion = true }, label = { Text("Companion") })
                                    FilterChip(!m.cliCompanion, { m.cliCompanion = false }, enabled = m.repeater != null,
                                        label = { Text(m.repeater?.name ?: "Repeater") })
                                }
                                if (m.companion == null) Text(tr("Свържи companion, за да ползваш конзолата.", "Connect a companion to use the console."))
                                else CliConsole(m, isCompanion = m.cliCompanion || m.repeater == null)
                            }
                            VerticalScrollbar(rememberScrollbarAdapter(scroll), Modifier.align(Alignment.CenterEnd).fillMaxHeight())
                        }
                    }
                    Screen.HEALTH -> {
                        val scroll = rememberScrollState()
                        Box(Modifier.fillMaxSize()) {
                            Column(
                                Modifier.fillMaxSize().verticalScroll(scroll).padding(end = 12.dp),
                                verticalArrangement = Arrangement.spacedBy(8.dp),
                            ) {
                                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                                    Title(str("health_title"))
                                    FilterChip(m.healthKind == DeviceKind.COMPANION, { m.openHealth(DeviceKind.COMPANION) }, enabled = !m.busy,
                                        label = { Text("Companion") })
                                    FilterChip(m.healthKind == DeviceKind.REPEATER, { m.openHealth(DeviceKind.REPEATER) },
                                        enabled = !m.busy && m.repeater != null, label = { Text(m.repeater?.name ?: "Repeater") })
                                }
                                if (m.companion == null) Text(tr("Свържи companion.", "Connect a companion."))
                                else HealthScreen(m, diagnose = { DiagnoseCard(m.diag) }, exportCsv = { s, label, unit, name ->
                                    saveFile(tr("Запази CSV", "Save CSV"), name)?.let { m.exportCsv(s, label, unit, it) }
                                })
                            }
                            VerticalScrollbar(rememberScrollbarAdapter(scroll), Modifier.align(Alignment.CenterEnd).fillMaxHeight())
                        }
                    }
                    Screen.DFU -> DfuScreen(m)
                    Screen.BACKUPS -> DesktopBackupsScreen(m, { title, ext -> pickFile(title, *ext) }, ::saveFile)
                }
            }
        }
        StatusBar(m)
    }
    m.pinFor?.let { PinDialog(m, it) }
    m.confirm?.let { ConfirmDialog(m, it) }
    m.backupFailed?.let { (why, _) ->
        AlertDialog(onDismissRequest = { },   // a choice: the update waits paused for it
            title = { Text(str("backup_failed_title")) },
            text = { Text(str("backup_failed_text", why)) },
            confirmButton = { TextButton({ m.backupFailedContinue() }) { Text(str("backup_continue_without")) } },
            dismissButton = { TextButton({ m.backupFailedCancel() }) { Text(tr("Отказ", "Cancel")) } })
    }
    DesktopRouteHost(m)
}

@Composable
private fun StatusBar(m: DesktopModel) {
    HorizontalDivider()
    Row(Modifier.fillMaxWidth().height(44.dp).padding(horizontal = 12.dp), verticalAlignment = Alignment.CenterVertically) {
        when {
            m.busy -> {
                CircularProgressIndicator(Modifier.size(18.dp), strokeWidth = 2.dp)
                Spacer(Modifier.width(10.dp))
                Text(m.working ?: tr("Работя...", "Working..."), Modifier.weight(1f))
                TextButton({ m.stop() }) { Text(tr("Спри", "Stop")) }
            }
            m.error != null -> Text(m.error!!, color = MaterialTheme.colorScheme.error, modifier = Modifier.weight(1f))
            m.message != null -> Text(m.message!!, color = MaterialTheme.colorScheme.primary, modifier = Modifier.weight(1f))
            else -> Text(if (m.companion != null) tr("Свързан с ${m.companionName}", "Connected to ${m.companionName}")
                else tr("Няма връзка", "Not connected"), Modifier.weight(1f))
        }
    }
}

@Composable
private fun Title(text: String) = Text(text, style = MaterialTheme.typography.headlineSmall, modifier = Modifier.padding(bottom = 12.dp))

// ---- companion ----

@Composable
private fun CompanionScreen(m: DesktopModel) {
    Column(Modifier.fillMaxSize()) {
        Title(tr("Свържи companion по Bluetooth", "Connect a companion over Bluetooth"))
        if (m.helperOk == false) Text(tr("Bluetooth не е наличен. Включете го от настройките на Windows.",
            "Bluetooth is not available. Turn it on in the Windows settings."), color = MaterialTheme.colorScheme.error)
        Text(tr("Companion-ът не трябва да е свързан с телефона по същото време.",
            "The companion must not be connected to the phone at the same time."), style = MaterialTheme.typography.bodySmall)
        Spacer(Modifier.height(8.dp))
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            Button({ m.scanCompanions() }, enabled = !m.busy) { Text(tr("Търси", "Scan")) }
            m.lastCompanion?.let {
                OutlinedButton({ m.connectLast() }, enabled = !m.busy) {
                    Text(tr("Свържи последния", "Connect the last one") + " (${it})")
                }
            }
        }
        Spacer(Modifier.height(12.dp))
        val listState = rememberLazyListState()
        Box(Modifier.weight(1f).fillMaxWidth()) {
            LazyColumn(state = listState, modifier = Modifier.fillMaxSize().padding(end = 12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                items(m.companions, key = { it.address }) { a ->
                    Card(Modifier.fillMaxWidth().clickable(enabled = !m.busy) { m.choose(a) }) {
                        Row(Modifier.padding(12.dp), verticalAlignment = Alignment.CenterVertically) {
                            Column(Modifier.weight(1f)) {
                                Text(a.name.ifEmpty { "?" }, style = MaterialTheme.typography.titleMedium)
                                Text(a.address, style = MaterialTheme.typography.bodySmall)
                            }
                            Text("${a.rssi} dBm")
                        }
                    }
                }
            }
            VerticalScrollbar(rememberScrollbarAdapter(listState), Modifier.align(Alignment.CenterEnd).fillMaxHeight())
        }
    }
}

@Composable
private fun PinDialog(m: DesktopModel, a: BleAdvert) {
    var pin by remember { mutableStateOf("123456") }
    AlertDialog(onDismissRequest = { m.pinFor = null },
        title = { Text(tr("Сдвояване с ${a.name}", "Pair with ${a.name}")) },
        text = {
            Column {
                Text(tr("Въведете PIN-а, който companion-ът показва (без екран: обикновено 123456).",
                    "Enter the PIN the companion shows (no screen: usually 123456)."))
                Spacer(Modifier.height(8.dp))
                OutlinedTextField(
                    pin, { pin = it.filter(Char::isDigit).take(6) },
                    label = { Text("PIN") }, singleLine = true,
                    modifier = Modifier.onEnterKey(enabled = pin.length == 6) { m.pairAndConnect(a, pin) },
                )
            }
        },
        confirmButton = { Button({ m.pairAndConnect(a, pin) }, enabled = pin.length == 6) { Text(tr("Сдвои", "Pair")) } },
        dismissButton = { TextButton({ m.pinFor = null }) { Text(tr("Отказ", "Cancel")) } })
}

// ---- repeaters ----

@Composable
private fun RepeatersScreen(m: DesktopModel) {
    var filter by remember { mutableStateOf("") }
    var loginFor by remember { mutableStateOf<Contact?>(null) }
    Column(Modifier.fillMaxSize()) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                Title(m.companionName)
                Text(listOf(m.companionModel, m.companionVersion).filter { it.isNotEmpty() }.joinToString(" · "),
                    style = MaterialTheme.typography.bodySmall)
            }
            OutlinedButton({ m.chooseCompanionForDfu() }, enabled = !m.busy) { Text(tr("Обнови companion-а", "Update the companion")) }
            Spacer(Modifier.width(8.dp))
            OutlinedButton({ m.refreshRepeaters() }, enabled = !m.busy) { Text(tr("Опресни", "Refresh")) }
            Spacer(Modifier.width(8.dp))
            TextButton({ m.disconnect() }) { Text(tr("Прекъсни", "Disconnect")) }
        }
        Spacer(Modifier.height(8.dp))
        OutlinedTextField(filter, { filter = it }, label = { Text(tr("Търси repeater", "Find a repeater")) }, singleLine = true,
            modifier = Modifier.fillMaxWidth())
        Spacer(Modifier.height(8.dp))
        val shown = m.repeaters.filter { filter.isBlank() || it.name.contains(filter, true) }
        val listState = rememberLazyListState()
        Box(Modifier.weight(1f).fillMaxWidth()) {
            LazyColumn(state = listState, modifier = Modifier.fillMaxSize().padding(end = 12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                items(shown, key = { it.publicKey.joinToString("") { b -> "%02x".format(b) } }) { c ->
                    Card(Modifier.fillMaxWidth().clickable(enabled = !m.busy) { loginFor = c }) {
                        Row(Modifier.padding(start = 12.dp, top = 8.dp, bottom = 8.dp, end = 4.dp),
                            verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            Column(Modifier.weight(1f)) {
                                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                                    Text(c.name.ifEmpty { "?" }, style = MaterialTheme.typography.titleMedium)
                                    if (m.isRouteLocked(c)) DesktopRouteLockBadge()
                                }
                                Text(desktopRouteChain(m, c, ManualRoutes.routeOf(c.frame)?.hops),
                                    style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                                m.mailboxSummaries[hex(c.publicKey)]?.let { MailboxBadge(it, m.selfKeyHex) }
                            }
                            Text(when (val h = c.hops) {
                                null -> tr("без път", "no route")
                                0 -> tr("директно", "direct")
                                else -> tr("$h хопа", "$h hops")
                            }, style = MaterialTheme.typography.bodySmall)
                            DesktopRepeaterRouteMenu(m, c)
                        }
                    }
                }
            }
            VerticalScrollbar(rememberScrollbarAdapter(listState), Modifier.align(Alignment.CenterEnd).fillMaxHeight())
        }
    }
    loginFor?.let { c -> LoginDialog(m, c) { loginFor = null } }
}

@Composable
private fun LoginDialog(m: DesktopModel, c: Contact, close: () -> Unit) {
    var pw by remember { mutableStateOf(m.savedPassword(c)) }
    var remember by remember { mutableStateOf(true) }
    AlertDialog(onDismissRequest = close,
        title = { Text(tr("Вход в ${c.name}", "Log in to ${c.name}")) },
        text = {
            Column {
                OutlinedTextField(
                    pw, { pw = it },
                    label = { Text(tr("Админ парола", "Admin password")) }, singleLine = true,
                    visualTransformation = PasswordVisualTransformation(),
                    modifier = Modifier.onEnterKey { close(); m.login(c, pw, remember) },
                )
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Checkbox(remember, { remember = it })
                    Text(tr("Запомни (шифрирана за този потребител на Windows)", "Remember (encrypted for this Windows user)"))
                }
                if (c.hops != 0) Text(tr("Ъпдейтът по LoRa върви само директно (без хопове).",
                    "The LoRa update works only direct (no hops)."), style = MaterialTheme.typography.bodySmall)
            }
        },
        confirmButton = { Button({ close(); m.login(c, pw, remember) }) { Text(tr("Вход", "Log in")) } },
        dismissButton = { TextButton(close) { Text(tr("Отказ", "Cancel")) } })
}

// ---- one repeater ----

private fun phaseText(p: Phase) = when (p) {
    Phase.START -> tr("Започва", "Starting")
    Phase.SWITCH -> tr("Към страничния канал", "Going to the side channel")
    Phase.FALLBACK -> Texts.app("phase_fallback")
    Phase.BACKUP -> Texts.app("phase_backup")
    Phase.SEND -> tr("Изпращане", "Sending")
    Phase.WAIT_AIR -> tr("Чака лимита за ефирно време", "Waiting for airtime")
    Phase.FINISH -> tr("Проверка и запис", "Checking and writing")
    Phase.RESTART -> tr("Рестарт и проверка", "Restart and check")
}

internal fun pickFile(title: String, vararg ext: String): File? {
    val d = FileDialog(null as Frame?, title, FileDialog.LOAD)
    if (ext.isNotEmpty()) d.setFilenameFilter { _, n -> ext.any { n.endsWith(it, true) } }
    d.isVisible = true
    return d.file?.let { File(d.directory, it) }
}

private fun saveFile(title: String, name: String): File? {
    val d = FileDialog(null as Frame?, title, FileDialog.SAVE)
    d.file = name
    d.isVisible = true
    return d.file?.let { File(d.directory, it) }
}

@Composable
private fun RepeaterScreen(m: DesktopModel) {
    val r = m.repeater ?: return
    val listState = rememberLazyListState()
    Row(Modifier.fillMaxSize()) {
        Box(Modifier.weight(1.4f).fillMaxHeight()) {
            LazyColumn(state = listState, modifier = Modifier.fillMaxSize().padding(end = 12.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                item {
                    Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        TextButton({ m.screen = Screen.REPEATERS }) { Text("←") }
                        Title(r.name)
                        if (m.isRouteLocked(r)) DesktopRouteLockBadge()
                        Spacer(Modifier.weight(1f))
                        OutlinedButton({ m.openRoute(r) }, enabled = !m.busy) { Text(str("route_menu_open")) }
                        DesktopRepeaterRouteMenu(m, r)
                    }
                    Text(desktopRouteChain(m, r, ManualRoutes.routeOf(r.frame)?.hops),
                        style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                    m.status?.let { s ->
                        Text(tr("Батерия %.2f V · RSSI %d dBm · ъптайм %d ч".format(s.battMv / 1000.0, s.lastRssi, s.upTimeSecs / 3600),
                            "Battery %.2f V · RSSI %d dBm · uptime %d h".format(s.battMv / 1000.0, s.lastRssi, s.upTimeSecs / 3600)))
                    }
                }
                item { FirmwareCard(m) }
                item { RepeaterFilterCard(m) }
                item { RepeaterMailboxCard(m) }
                item {
                    Card(Modifier.fillMaxWidth()) {
                        Column(Modifier.padding(12.dp)) {
                            Text(tr("Bluetooth DFU (целият firmware)", "Bluetooth DFU (the whole firmware)"), style = MaterialTheme.typography.titleMedium)
                            Text(tr("Компютърът трябва да е до repeater-а. Пращам `start ota` по LoRa и го намирам по Bluetooth.",
                                "The computer must be next to the repeater. Sends `start ota` over LoRa and finds it over Bluetooth."),
                                style = MaterialTheme.typography.bodySmall)
                            Spacer(Modifier.height(6.dp))
                            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                                OutlinedButton({ m.startOtaOnRepeater() }, enabled = !m.busy) { Text(tr("Към Bluetooth DFU", "To Bluetooth DFU")) }
                                OutlinedButton({ m.backupNow() }, enabled = !m.busy) { Text(tr("Backup сега", "Backup now")) }
                            }
                        }
                    }
                }
            }
            VerticalScrollbar(rememberScrollbarAdapter(listState), Modifier.align(Alignment.CenterEnd).fillMaxHeight())
        }
        Spacer(Modifier.width(12.dp))
        LogPanel(m, Modifier.weight(1f))
    }
}

@Composable
private fun FirmwareCard(m: DesktopModel) {
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            Text(tr("Ъпдейт по LoRa (делта)", "LoRa update (delta)"), style = MaterialTheme.typography.titleMedium)
            val i = m.info
            if (!m.otaChecked) {
                Text(tr("Проверявам...", "Checking..."))
                return@Column
            }
            if (i == null) {
                Text(tr("Repeater-ът не отговаря на OTA (стоков firmware или далеч). Ползвайте Bluetooth DFU.",
                    "The repeater does not answer OTA (stock firmware, or out of reach). Use Bluetooth DFU."))
                OutlinedButton({ m.checkOtaAgain() }, enabled = !m.busy) { Text(tr("Провери пак", "Check again")) }
                return@Column
            }
            Text(tr("Работи: ", "Running: ") + i.ident.replace('|', ' '), fontFamily = FontFamily.Monospace, fontSize = 13.sp)
            if (i.state == OtaProtocol.STATE_PAUSED) Text(tr("Има спрян ъпдейт: продължава оттам, където е спрял.",
                "A paused update: it goes on where it stopped."), color = MaterialTheme.colorScheme.primary)
            val old = m.oldImage
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(tr("Старият образ: ", "Old image: ") + (old?.name ?: if (m.runningUnknown) tr("не е в изданията", "not in the releases") else "…"),
                    Modifier.weight(1f))
                TextButton({ pickFile(tr("Firmware, който repeater-ът работи", "The firmware the repeater runs"), ".bin", ".uf2", ".zip")
                    ?.let { m.pickFile(it, isOld = true) } }, enabled = !m.busy) { Text(tr("Файл...", "File...")) }
            }
            HorizontalDivider()
            Text(tr("Нов firmware:", "New firmware:"), style = MaterialTheme.typography.labelLarge)
            val rec = m.recommended()
            val running = m.runningLabel()
            for (f in m.candidates().take(8)) ReleaseRow(f, m.newImage?.sha == f.sha256, f == rec, !m.busy, running) { m.pickRelease(f) }
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(m.newImage?.let { tr("Избран: ", "Picked: ") + it.name } ?: "", Modifier.weight(1f))
                TextButton({ pickFile(tr("Нов firmware", "New firmware"), ".bin", ".uf2", ".zip")?.let { m.pickFile(it, isOld = false) } },
                    enabled = !m.busy) { Text(tr("Файл...", "File...")) }
            }
            HorizontalDivider()
            Text(tr("Страничен канал:", "Side channel:"), style = MaterialTheme.typography.labelLarge)
            if (m.newImage != null && !m.busy) SideChannelSuggestion(m)
            SideChannelChips(m)
            m.otherBoardPicked()?.let { (run, picked) -> WarningCard(str("warn_other_board", run, picked)) }
            Row(verticalAlignment = Alignment.CenterVertically) {
                Checkbox(m.ignoreAirLimit, { m.ignoreAirLimit = it }, enabled = !m.busy)
                Text(tr("Без лимит за ефирно време (10 %/час)", "No airtime limit (10 %/hour)"))
            }
            val p = m.phase
            if (p != null) {
                Text(phaseText(p) + if (m.total > 0) "  ${m.sent} / ${m.total} B" else "")
                if (m.total > 0) LinearProgressIndicator({ m.sent.toFloat() / m.total }, Modifier.fillMaxWidth())
                else LinearProgressIndicator(Modifier.fillMaxWidth())
                WaitCountdown(m.waitUntil)
            }
            Button({ m.prepareUpdate() }, enabled = !m.busy && old != null && m.newImage != null) { Text(tr("Обнови по LoRa", "Update over LoRa")) }
        }
    }
}

@Composable
internal fun ReleaseRow(f: FirmwareFile, selected: Boolean, recommended: Boolean, enabled: Boolean, running: String?, onPick: () -> Unit) {
    Row(Modifier.fillMaxWidth().clickable(enabled = enabled, onClick = onPick), verticalAlignment = Alignment.CenterVertically) {
        RadioButton(selected, onPick, enabled = enabled)
        Column(Modifier.weight(1f)) {
            Text(f.rowLabel() + if (recommended) tr("  · препоръчан", "  · recommended") else "", style = MaterialTheme.typography.bodyMedium)
            Text(f.env + if (f.prerelease) " · pre-release" else "", style = MaterialTheme.typography.bodySmall)
            WhatsNewList(whatsNew(f, running), preview = if (selected) 3 else 0)
        }
    }
}

@Composable
private fun ConfirmDialog(m: DesktopModel, plan: DesktopModel.UpdatePlan) {
    AlertDialog(onDismissRequest = { m.confirm = null },
        title = { Text(tr("Да започне ли ъпдейтът?", "Start the update?")) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Text(tr("Делта: ${plan.patch.size} B, около %.0f мин.".format(plan.minutes), "Delta: ${plan.patch.size} B, about %.0f min.".format(plan.minutes)))
                if (plan.inPlace) Text(tr("Новият образ се записва на мястото на стария: спиране на тока при копирането изисква посещение.",
                    "The new image goes in place of the old: a power cut while it copies needs a visit."), color = MaterialTheme.colorScheme.error)
                m.otherBoardPicked()?.let { (run, picked) ->
                    Text(str("warn_other_board", run, picked), color = MaterialTheme.colorScheme.error)
                }
                Text(plan.backupNote ?: tr("Първо се прави backup на настройките, на страничния канал.", "First a backup of the settings is made, on the side channel."))
                Text(tr("Компютърът няма да заспи, докато трае.", "The computer will not sleep while it runs."), style = MaterialTheme.typography.bodySmall)
            }
        },
        confirmButton = { Button({ m.send() }) { Text(tr("Започни", "Start")) } },
        dismissButton = { TextButton({ m.confirm = null }) { Text(tr("Отказ", "Cancel")) } })
}

@Composable
internal fun LogPanel(m: DesktopModel, modifier: Modifier) {
    Card(modifier.fillMaxHeight()) {
        Column(Modifier.padding(10.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(tr("Дневник", "Log"), style = MaterialTheme.typography.titleSmall, modifier = Modifier.weight(1f))
                TextButton({
                    val sel = java.awt.datatransfer.StringSelection(m.log.joinToString("\n"))
                    java.awt.Toolkit.getDefaultToolkit().systemClipboard.setContents(sel, null)
                }) { Text(tr("Копирай", "Copy")) }
            }
            val state = rememberLazyListState()
            LaunchedEffect(m.log.size) { if (m.log.isNotEmpty()) state.scrollToItem(m.log.size - 1) }
            Box(Modifier.weight(1f).fillMaxWidth()) {
                SelectionContainer {
                    LazyColumn(state = state, modifier = Modifier.fillMaxSize().padding(end = 10.dp)) {
                        items(m.log) { Text(it, fontFamily = FontFamily.Monospace, fontSize = 12.sp) }
                    }
                }
                VerticalScrollbar(rememberScrollbarAdapter(state), Modifier.align(Alignment.CenterEnd).fillMaxHeight())
            }
        }
    }
}

// ---- Bluetooth DFU ----

@Composable
internal fun BleDfuScreen(m: DesktopModel) {
    val listState = rememberLazyListState()
    Row(Modifier.fillMaxSize()) {
        Box(Modifier.weight(1.4f).fillMaxHeight()) {
            LazyColumn(state = listState, modifier = Modifier.fillMaxSize().padding(end = 12.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                item {
                    Title("Bluetooth DFU")
                    Text(tr("За nRF52 платки (repeater или companion) с Adafruit/OTAFIX bootloader. Платката трябва да е до компютъра. Можеш да пуснеш .zip или .uf2 файл директно в прозореца.",
                        "For nRF52 boards (repeater or companion) with the Adafruit/OTAFIX bootloader. The board must be next to the computer. You can drag and drop a .zip or .uf2 file onto the window."),
                        style = MaterialTheme.typography.bodySmall)
                }
                item {
                    Card(Modifier.fillMaxWidth()) {
                        Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                            Text(tr("1. Устройство", "1. Device"), style = MaterialTheme.typography.titleMedium)
                            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                                Button({ m.scanDfu() }, enabled = !m.busy) { Text(tr("Търси в DFU режим", "Find in DFU mode")) }
                                if (m.companionAddress.isNotEmpty() || m.lastCompanion != null)
                                    OutlinedButton({ m.chooseCompanionForDfu() }, enabled = !m.busy) { Text(tr("Моят companion", "My companion")) }
                            }
                            for (d in m.dfuDevices) {
                                Row(Modifier.fillMaxWidth().clickable(enabled = !m.busy) { m.dfuTarget = d; m.dfuCompanion = false },
                                    verticalAlignment = Alignment.CenterVertically) {
                                    RadioButton(m.dfuTarget == d && !m.dfuCompanion, { m.dfuTarget = d; m.dfuCompanion = false }, enabled = !m.busy)
                                    Text("${d.name.ifEmpty { "?" }}  ${d.address}  ${d.rssi} dBm")
                                }
                            }
                            m.dfuTarget?.let { Text(tr("Избрано: ", "Picked: ") + it.name + if (m.dfuCompanion) " (companion)" else "",
                                color = MaterialTheme.colorScheme.primary) }
                        }
                    }
                }
                item {
                    Card(Modifier.fillMaxWidth()) {
                        Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                            Text(tr("2. Firmware (.zip или .uf2)", "2. Firmware (.zip or .uf2)"), style = MaterialTheme.typography.titleMedium)
                            val list = m.dfuCandidates()
                            if (m.dfuTarget != null && list.isEmpty()) Text(tr("Няма подходящо издание: изберете файл.", "No matching release: pick a file."),
                                style = MaterialTheme.typography.bodySmall)
                            for (f in list.take(8)) ReleaseRow(f, m.dfuImage?.name == f.dfu, false, !m.busy, null) { m.pickDfuRelease(f) }
                            Row(verticalAlignment = Alignment.CenterVertically) {
                                Text(m.dfuImage?.let { tr("Избран: ", "Picked: ") + it.name } ?: "", Modifier.weight(1f))
                                TextButton({ pickFile(tr("DFU .zip или .uf2", "DFU .zip or .uf2"), ".zip", ".uf2")?.let { m.pickDfuFile(it) } },
                                    enabled = !m.busy) { Text(tr("Файл...", "File...")) }
                            }
                        }
                    }
                }
                item {
                    Card(Modifier.fillMaxWidth()) {
                        Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                            Text(tr("3. Запис", "3. Flash"), style = MaterialTheme.typography.titleMedium)
                            Row(verticalAlignment = Alignment.CenterVertically) {
                                Text(tr("Пакети между потвържденията (PRN): ", "Packets per receipt (PRN): "))
                                TextButton({ m.setPrn(m.dfuPrn - 2) }, enabled = !m.busy) { Text("−") }
                                Text("${m.dfuPrn}")
                                TextButton({ m.setPrn(m.dfuPrn + 2) }, enabled = !m.busy) { Text("+") }
                            }
                            if (m.dfuTotal > 0) {
                                LinearProgressIndicator({ m.dfuSent.toFloat() / m.dfuTotal }, Modifier.fillMaxWidth())
                                Text("${m.dfuSent} / ${m.dfuTotal} B")
                            }
                            var askBootloader by remember { mutableStateOf(false) }
                            if (m.dfuImage?.isBootloader == true)
                                Text(tr("Това е bootloader, не firmware.", "This is a bootloader, not firmware."),
                                    color = MaterialTheme.colorScheme.error, style = MaterialTheme.typography.bodySmall)
                            Button({ if (m.dfuImage?.isBootloader == true) askBootloader = true else m.flashDfu() },
                                enabled = !m.busy && m.dfuTarget != null && m.dfuImage != null) {
                                Icon(AppIcons.SystemUpdate, null)
                                Spacer(Modifier.width(6.dp))
                                Text(tr("Запиши", "Flash"))
                            }
                            if (askBootloader) AlertDialog(onDismissRequest = { askBootloader = false },
                                title = { Text(tr("Запис на bootloader", "Flash a bootloader")) },
                                text = {
                                    Text(tr("Новият bootloader се записва върху firmware-а: след него платката чака в DFU и трябва веднага да запишеш firmware наново (пази .zip-а подръка). " +
                                        "Ако bootloader-ът е за друга платка или токът спре, докато се копира, платката може да остане без зареждащо и я спасява само USB (UF2) или SWD програматор. " +
                                        "Сигурен ли си, че е за ${m.dfuTarget?.name ?: "тази платка"}?",
                                        "The new bootloader is written over the firmware: afterwards the board waits in DFU and you must flash firmware again right away (keep the .zip at hand). " +
                                        "If the bootloader is for another board, or power fails while it copies itself, the board can be left without one, and only USB (UF2) or an SWD programmer can save it. " +
                                        "Sure it is for ${m.dfuTarget?.name ?: "this board"}?"))
                                },
                                confirmButton = { Button({ askBootloader = false; m.flashDfu() },
                                    colors = ButtonDefaults.buttonColors(containerColor = MaterialTheme.colorScheme.error)) { Text(tr("Запиши bootloader", "Flash bootloader")) } },
                                dismissButton = { TextButton({ askBootloader = false }) { Text(tr("Отказ", "Cancel")) } })
                        }
                    }
                }
            }
            VerticalScrollbar(rememberScrollbarAdapter(listState), Modifier.align(Alignment.CenterEnd).fillMaxHeight())
        }
        Spacer(Modifier.width(12.dp))
        LogPanel(m, Modifier.weight(1f))
    }
}

/** An update running (the queue's current repeater): its phase, progress and wait. */
@Composable
private fun RunningPanel(m: DesktopModel) {
    val p = m.phase
    m.repeater?.let { Text(it.name, style = MaterialTheme.typography.titleSmall) }
    if (p != null) Text(phaseText(p) + if (m.total > 0) "  ${m.sent} / ${m.total} B" else "")
    else m.working?.let { Text(it) }
    if (m.total > 0) LinearProgressIndicator({ m.sent.toFloat() / m.total }, Modifier.fillMaxWidth())
    else LinearProgressIndicator(Modifier.fillMaxWidth())
    WaitCountdown(m.waitUntil)
}

/** While the session waits (airtime limit, pause, the repeater's restart): how long still, counted down each second. */
@Composable
private fun WaitCountdown(until: Long) {
    var now by remember { mutableStateOf(System.currentTimeMillis()) }
    LaunchedEffect(until) {
        while (true) {
            now = System.currentTimeMillis()
            if (now >= until) break
            kotlinx.coroutines.delay(1_000)
        }
    }
    val left = (until - now) / 1000
    if (until > 0 && left > 0)
        Text(tr("Изчакване още %d:%02d".format(left / 60, left % 60), "Waiting %d:%02d more".format(left / 60, left % 60)),
            style = MaterialTheme.typography.bodySmall)
}

/** [name] without the characters Windows refuses in a file name (and no trailing dots or spaces). */
internal fun safeFileName(name: String): String =
    name.replace(Regex("[\\\\/:*?\"<>|\\x00-\\x1f]"), "_").trimEnd('.', ' ').ifEmpty { "backup" }

internal fun Modifier.onEnterKey(enabled: Boolean = true, onEnter: () -> Unit): Modifier = onPreviewKeyEvent { ev ->
    if (enabled && ev.type == KeyEventType.KeyDown && (ev.key == Key.Enter || ev.key == Key.NumPadEnter)) {
        onEnter()
        true
    } else false
}

@Composable
internal fun PasswordAskDialog(title: String, allowEmpty: Boolean = false, onClose: () -> Unit, ok: (String) -> Unit) {
    var pw by remember { mutableStateOf("") }
    val valid = allowEmpty || pw.isNotEmpty()
    AlertDialog(
        onDismissRequest = onClose,
        title = { Text(title) },
        text = {
            OutlinedTextField(
                pw, { pw = it },
                singleLine = true,
                visualTransformation = PasswordVisualTransformation(),
                modifier = Modifier.onEnterKey(enabled = valid) { ok(pw) },
            )
        },
        confirmButton = { Button({ ok(pw) }, enabled = valid) { Text("OK") } },
        dismissButton = { TextButton(onClose) { Text(tr("Отказ", "Cancel")) } },
    )
}
