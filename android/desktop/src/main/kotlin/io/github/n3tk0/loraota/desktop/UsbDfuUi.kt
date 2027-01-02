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
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.rememberScrollbarAdapter
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import io.github.n3tk0.loraota.ui.WarningCard
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext

/** DFU over the cable: the board goes into the mode by itself. */
@Composable
internal fun UsbDfuScreen(m: DesktopModel) {
    val s = m.usbDfu
    var ports by remember { mutableStateOf<List<UsbPort>>(emptyList()) }
    LaunchedEffect(Unit) {
        while (true) {
            if (!m.busy) {   // while it flashes the board comes and goes
                ports = withContext(Dispatchers.IO) { UsbPorts.list() }
                if (!m.busy) s.pick(ports.firstOrNull { it == s.port } ?: ports.singleOrNull())
            }
            delay(1_000)
        }
    }
    Row(Modifier.fillMaxSize()) {
        val scroll = rememberScrollState()
        Box(Modifier.weight(1.4f).fillMaxHeight()) {
            Column(Modifier.fillMaxSize().verticalScroll(scroll).padding(end = 12.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Text("USB DFU", style = MaterialTheme.typography.headlineSmall)
                Text(tr("За nRF52840 платки с USB кабел (repeater или companion). Програмата сама пуска режима, не е нужно да натискаш RESET. Настройките остават.",
                    "For nRF52840 boards on a USB cable (repeater or companion). The program starts the mode itself, no need to press RESET. The settings stay."),
                    style = MaterialTheme.typography.bodySmall)
                Card(Modifier.fillMaxWidth()) {
                    Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                        Text(tr("1. Платка", "1. Board"), style = MaterialTheme.typography.titleMedium)
                        if (ports.isEmpty()) Text(tr("Чакам платка на USB... Кабелът трябва да е за данни, не само за зареждане.",
                            "Waiting for a board on USB... The cable must carry data, not only power."))
                        for (p in ports) Row(Modifier.fillMaxWidth().clickable(enabled = !m.busy) { s.pick(p) }, verticalAlignment = Alignment.CenterVertically) {
                            RadioButton(s.port == p, { s.pick(p) }, enabled = !m.busy)
                            Column {
                                Text("${p.com}  ${(if (s.port == p) s.ident?.board else null) ?: p.label.ifEmpty { tr("неизвестна платка", "unknown board") }}")
                                Text(listOfNotNull("USB ${p.id}", if (s.port == p) s.ident?.version else null).joinToString(" · "),
                                    style = MaterialTheme.typography.bodySmall)
                            }
                        }
                        val on = !m.busy && s.port != null
                        OutlinedButton({ m.identifyUsb() }, enabled = on) { Text(tr("Коя е платката?", "Which board is it?")) }
                        Text(tr("Само пусни режим, без запис:", "Only start a mode, without flashing:"), style = MaterialTheme.typography.bodySmall)
                        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            OutlinedButton({ m.startUsbDfu() }, enabled = on) { Text("USB DFU") }
                            OutlinedButton({ m.startBleDfuFromUsb() }, enabled = on) { Text("Bluetooth DFU") }
                        }
                    }
                }
                Card(Modifier.fillMaxWidth()) {
                    Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                        Text(tr("2. Firmware (.zip или .uf2)", "2. Firmware (.zip or .uf2)"), style = MaterialTheme.typography.titleMedium)
                        val list = m.usbDfuCandidates()
                        if (s.port != null && list.isEmpty()) Text(tr("Няма издание за тази платка: натисни „Коя е платката?“ или избери файл.",
                            "No release for this board: press \"Which board is it?\" or pick a file."), style = MaterialTheme.typography.bodySmall)
                        for (f in list.take(8)) ReleaseRow(f, m.dfuImage?.name == f.dfu, false, !m.busy, null) { m.pickDfuRelease(f) }
                        Row(verticalAlignment = Alignment.CenterVertically) {
                            Text(m.dfuImage?.let { tr("Избран: ", "Picked: ") + it.name } ?: "", Modifier.weight(1f))
                            TextButton({ pickFile(tr("DFU .zip или .uf2", "DFU .zip or .uf2"), ".zip", ".uf2")?.let { m.pickDfuFile(it) } },
                                enabled = !m.busy) { Text(tr("Файл...", "File...")) }
                        }
                    }
                }
                Card(Modifier.fillMaxWidth()) {
                    Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                        Text(tr("3. Запис", "3. Flash"), style = MaterialTheme.typography.titleMedium)
                        m.usbDfuOtherBoard()?.let {
                            WarningCard(tr("Firmware-ът е за друга платка: $it. Провери преди запис.",
                                "The firmware is for another board: $it. Check before you flash."))
                        }
                        if (m.dfuTotal > 0) {
                            LinearProgressIndicator({ m.dfuSent.toFloat() / m.dfuTotal }, Modifier.fillMaxWidth())
                            Text("${m.dfuSent} / ${m.dfuTotal} B")
                        }
                        Button({ m.flashUsbDfu() }, enabled = !m.busy && s.port != null && m.dfuImage != null) { Text(tr("Запиши", "Flash")) }
                    }
                }
            }
            VerticalScrollbar(rememberScrollbarAdapter(scroll), Modifier.align(Alignment.CenterEnd).fillMaxHeight())
        }
        Spacer(Modifier.width(12.dp))
        LogPanel(m, Modifier.weight(1f))
    }
}
