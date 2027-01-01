package io.github.n3tk0.loraota.desktop

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.withContext
import java.io.File

class Uf2Image(val name: String, val data: ByteArray)

/** The DFU screen's "USB (UF2)" choice. */
class Uf2State {
    var selected by mutableStateOf(false)
    var drive by mutableStateOf<Uf2Drive?>(null)
    var image by mutableStateOf<Uf2Image?>(null)
    var sent by mutableStateOf(0)
}

private fun problemText(p: Uf2Problem) = when (p) {
    Uf2Problem.NOT_UF2 -> tr("Файлът не е годен .uf2.", "Not a valid .uf2 file.")
    Uf2Problem.TRUNCATED -> tr("Файлът .uf2 не е целият: свали го пак.", "The .uf2 file is cut short: download it again.")
    Uf2Problem.BOOTLOADER -> tr("Това е ъпдейт на bootloader, не firmware. Ако наистина го искаш, копирай го на диска ръчно.",
        "This is a bootloader update, not firmware. If you really want it, copy it to the drive by hand.")
    Uf2Problem.WRONG_FAMILY -> tr("Този .uf2 не е за nRF52840.", "This .uf2 is not for an nRF52840.")
}

fun DesktopModel.pickUf2File(f: File) = work {
    uf2.image = null
    uf2.sent = 0
    if (!f.name.endsWith(".uf2", ignoreCase = true)) throw Exception(tr(
        "За запис по USB трябва .uf2 файл (.zip и .bin са за Bluetooth DFU и LoRa).",
        "Flashing over USB needs a .uf2 file (.zip and .bin are for Bluetooth DFU and LoRa)."))
    val data = withContext(Dispatchers.IO) {
        if (f.length() > 8 * 1024 * 1024) throw Exception(problemText(Uf2Problem.NOT_UF2))
        f.readBytes()
    }
    Uf2Usb.check(data)?.let { throw Exception(problemText(it)) }
    uf2.image = Uf2Image(f.name, data)
}

fun DesktopModel.flashUf2() = work(tr("USB (UF2): неуспешно", "USB (UF2) failed")) {
    val drive = uf2.drive ?: return@work
    val image = uf2.image ?: return@work
    uf2.sent = 0
    working = tr("Копирам ${image.name} на ${drive.root}...", "Copying ${image.name} to ${drive.root}...")
    addLog("UF2: ${image.name} (${image.data.size} B) -> ${drive.root} ${drive.boardId}")
    val result = PowerKeeper.awake {
        withContext(Dispatchers.IO) {
            // the board may have been unplugged since the list was drawn: never write to some other drive
            if (!drive.present) throw Exception(tr("Дискът на платката вече го няма.", "The board's drive is no longer there."))
            Uf2Usb.copy(image.data, { FileUf2Sink(File(drive.root, image.name)) }, { drive.present },
                { uf2.sent = it }, { ensureActive() })
        }
    }
    addLog("UF2: $result")
    if (result == Uf2Copy.STILL_THERE) throw Exception(tr(
        "Файлът е копиран, но платката не се рестартира: дискът още е там. Провери дали firmware-ът е за тази платка.",
        "The file was copied but the board did not restart: the drive is still there. Check that the firmware is for this board."))
    message = tr("Готово: ${image.name} е записан и платката се рестартира.", "Done: ${image.name} is written and the board restarts.")
    notify(Notice(tr("USB (UF2): готово", "USB (UF2) done"), message!!, failed = false))
}
