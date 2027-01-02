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
import androidx.compose.material3.FilterChip
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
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
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext

/** The DFU screen: over Bluetooth, over the USB serial port, or by copying a .uf2 to the board's USB drive. */
@Composable
internal fun DfuScreen(m: DesktopModel) {
    Column(Modifier.fillMaxSize()) {
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            for ((way, name) in listOf(DfuWay.BLUETOOTH to "Bluetooth DFU", DfuWay.USB to "USB DFU", DfuWay.UF2 to tr("USB диск (UF2)", "USB drive (UF2)")))
                FilterChip(m.dfuWay == way, { m.pickWay(way) }, enabled = !m.busy, label = { Text(name) })
        }
        when (m.dfuWay) {
            DfuWay.BLUETOOTH -> BleDfuScreen(m)
            DfuWay.USB -> UsbDfuScreen(m)
            DfuWay.UF2 -> Uf2Screen(m)
        }
    }
}

@Composable
private fun Uf2Screen(m: DesktopModel) {
    val s = m.uf2
    var drives by remember { mutableStateOf<List<Uf2Drive>>(emptyList()) }
    LaunchedEffect(Unit) {
        while (true) {
            drives = withContext(Dispatchers.IO) { Uf2Usb.drives() }
            // during a copy the choice stays: the drive goes away when the board restarts
            if (!m.busy) s.drive = drives.firstOrNull { it == s.drive } ?: drives.singleOrNull()
            delay(1_000)
        }
    }
    Row(Modifier.fillMaxSize()) {
        val scroll = rememberScrollState()
        Box(Modifier.weight(1.4f).fillMaxHeight()) {
            Column(Modifier.fillMaxSize().verticalScroll(scroll).padding(end = 12.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Text("USB (UF2)", style = MaterialTheme.typography.headlineSmall)
                Text(tr("За nRF52840 платки с USB кабел. Натисни бързо два пъти RESET: платката се показва като USB диск.",
                    "For nRF52840 boards on a USB cable. Press RESET twice quickly: the board shows up as a USB drive."),
                    style = MaterialTheme.typography.bodySmall)
                Card(Modifier.fillMaxWidth()) {
                    Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                        Text(tr("1. Диск на платката", "1. The board's drive"), style = MaterialTheme.typography.titleMedium)
                        if (drives.isEmpty()) Text(tr("Чакам платка в UF2 режим...", "Waiting for a board in UF2 mode..."))
                        for (d in drives) {
                            Row(Modifier.fillMaxWidth().clickable(enabled = !m.busy) { s.drive = d }, verticalAlignment = Alignment.CenterVertically) {
                                RadioButton(s.drive == d, { s.drive = d }, enabled = !m.busy)
                                Column {
                                    Text("${d.root}  ${d.model.ifEmpty { "?" }}")
                                    Text("Board-ID: ${d.boardId.ifEmpty { "?" }}", style = MaterialTheme.typography.bodySmall)
                                }
                            }
                        }
                    }
                }
                Card(Modifier.fillMaxWidth()) {
                    Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                        Text(tr("2. Firmware (.uf2)", "2. Firmware (.uf2)"), style = MaterialTheme.typography.titleMedium)
                        Row(verticalAlignment = Alignment.CenterVertically) {
                            Text(s.image?.let { tr("Избран: ", "Picked: ") + it.name } ?: "", Modifier.weight(1f))
                            // .zip and .bin are offered so that picking one says why it will not do
                            TextButton({ pickFile(tr("Firmware .uf2", "Firmware .uf2"), ".uf2", ".zip", ".bin")?.let { m.pickUf2File(it) } },
                                enabled = !m.busy) { Text(tr("Файл...", "File...")) }
                        }
                    }
                }
                Card(Modifier.fillMaxWidth()) {
                    Column(Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                        Text(tr("3. Запис", "3. Flash"), style = MaterialTheme.typography.titleMedium)
                        val drive = s.drive
                        val image = s.image
                        if (drive != null && image != null && Uf2Usb.boardMismatch(drive, image.name))
                            Text(tr("Внимание: файлът изглежда за друга платка (дискът е ${drive.boardId}).",
                                "Warning: the file looks like it is for another board (the drive is ${drive.boardId})."),
                                color = MaterialTheme.colorScheme.error)
                        if (image != null && s.sent > 0) {
                            LinearProgressIndicator({ s.sent.toFloat() / image.data.size }, Modifier.fillMaxWidth())
                            Text("${s.sent} / ${image.data.size} B")
                        }
                        Button({ m.flashUf2() }, enabled = !m.busy && drive != null && image != null) { Text(tr("Запиши", "Flash")) }
                    }
                }
            }
            VerticalScrollbar(rememberScrollbarAdapter(scroll), Modifier.align(Alignment.CenterEnd).fillMaxHeight())
        }
        Spacer(Modifier.width(12.dp))
        LogPanel(m, Modifier.weight(1f))
    }
}
