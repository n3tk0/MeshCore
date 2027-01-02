package io.github.n3tk0.loraota.desktop

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import io.github.n3tk0.loraota.flash.BoardCheck
import io.github.n3tk0.loraota.flash.DfuPackage
import io.github.n3tk0.loraota.flash.SerialDfu
import io.github.n3tk0.loraota.flash.SerialLink
import io.github.n3tk0.loraota.flash.SoftDevice
import io.github.n3tk0.loraota.ota.BootloaderInfo
import io.github.n3tk0.loraota.ota.FirmwareFile
import io.github.n3tk0.loraota.ota.RunningBoard
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.withContext
import java.io.IOException

/** The ways to write a whole firmware on the DFU screen. */
enum class DfuWay { BLUETOOTH, USB, UF2 }

/** What a repeater says of itself on its USB console; a companion says nothing there. */
class UsbIdent(val board: String?, val version: String?, val bootloader: BootloaderInfo?)

class UsbDfuState {
    var port by mutableStateOf<UsbPort?>(null)
    var ident by mutableStateOf<UsbIdent?>(null)

    fun pick(p: UsbPort?) {
        if (p == port) return
        port = p
        ident = null
    }
}

/** The repeater's text console on the cable. */
internal object UsbConsole {
    private const val REPLY = "  -> "

    /** The reply to [cmd], or null when nothing answers (a companion, other firmware). */
    fun ask(link: SerialLink, cmd: String, ms: Long = 1_500, check: () -> Unit = {}): String? {
        link.write("$cmd\r".toByteArray())
        val got = StringBuilder()
        val until = System.nanoTime() + ms * 1_000_000
        while (System.nanoTime() < until) {
            check()
            got.append(String(link.read(50), Charsets.ISO_8859_1))
            // the echo first, so that no late reply to something earlier is taken; its line must be whole
            val at = got.indexOf(cmd)
            val line = if (at < 0) -1 else got.indexOf(REPLY, at)
            val end = if (line < 0) -1 else got.indexOf("\n", line)
            if (end > 0) return got.substring(line + REPLY.length, end).trim()
        }
        return null
    }

    fun ident(link: SerialLink, check: () -> Unit = {}): UsbIdent? {
        ask(link, "", 300, check)   // ends whatever was half typed
        val board = ask(link, "board", check = check) ?: return null
        return UsbIdent(board.takeIf { known(it) }, ask(link, "ver", check = check)?.takeIf { known(it) },
            ask(link, BootloaderInfo.COMMAND, check = check)?.let { BootloaderInfo.parse(it) })
    }

    private fun known(s: String) = s.isNotBlank() && !s.startsWith("Unknown", ignoreCase = true) && !s.startsWith("Err", ignoreCase = true)
}

private const val BAUD = 115_200
private const val TOUCH = 1_200

/** Finds the board again after it was told to restart: [old] came back, or a port that was not there. Null: nothing changed. */
internal fun waitForPort(
    old: UsbPort, before: Set<UsbPort>, list: () -> List<UsbPort>, ms: Long,
    now: () -> Long = { System.nanoTime() / 1_000_000 }, sleep: () -> Unit = { Thread.sleep(100) },
): UsbPort? {
    val until = now() + ms
    var gone = false
    while (now() < until) {
        val ports = list()
        if (ports.none { it == old }) gone = true
        ports.firstOrNull { it !in before }?.let { return it }
        if (gone) ports.firstOrNull { it == old }?.let { return it }
        sleep()
    }
    return null
}

private fun resetTwice() = tr("Натисни бързо два пъти RESET на платката и опитай пак.", "Press RESET on the board twice quickly and try again.")

/** The port of [port]'s board in its bootloader: as it is when it waits there already, else after the 1200 baud touch. */
private fun DesktopModel.toUsbBootloader(port: UsbPort, check: () -> Unit, before: (UsbIdent?) -> Unit = {}): UsbPort {
    val waiting = WinSerial.open(port.com, BAUD).use { l ->
        val n = SerialDfu(l, { addLog(it) }, check = check).probe()
        if (n == null) before(UsbConsole.ident(l, check))
        n
    }
    if (waiting == 1) return port
    if (waiting != null) throw IOException(tr("Платката е останала по средата на предишен запис. ", "The board is in the middle of an earlier flash. ") + resetTwice())
    for (attempt in 1..2) {
        check()
        addLog("[usb dfu] ${port.com}: restarting into the bootloader")
        val ports = UsbPorts.list().toSet()
        // opened and closed at 1200 baud: the sign every Adafruit nRF52 app knows
        WinSerial.open(port.com, TOUCH).use { Thread.sleep(150) }
        val boot = waitForPort(port, ports, { check(); UsbPorts.list() }, 12_000) ?: break
        val n = WinSerial.open(boot.com, BAUD, 3_000).use { l -> SerialDfu(l, {}, check = check).let { it.probe() ?: it.probe() } }
        if (n != null) {
            addLog("[usb dfu] bootloader on ${boot.com} (${boot.id})")
            return boot
        }
        addLog("[usb dfu] ${boot.com} is not a bootloader")   // it started the app again: once more
    }
    throw IOException(tr("Платката не влезе в USB DFU сама. ", "The board did not go into USB DFU by itself. ") + resetTwice())
}

/** Runs [block] off the window's thread; its argument throws when Stop was pressed. */
private suspend fun <T> onPort(block: CoroutineScope.(check: () -> Unit) -> T): T =
    withContext(Dispatchers.IO) { block { ensureActive() } }

/** Asks the board on the cable what it is. */
fun DesktopModel.identifyUsb() = work {
    val p = usbDfu.port ?: return@work
    working = tr("Питам платката на ${p.com}...", "Asking the board on ${p.com}...")
    var bootloader = false
    val id = onPort { check ->
        WinSerial.open(p.com, BAUD).use { l ->
            bootloader = SerialDfu(l, {}, check = check).probe() != null
            if (bootloader) null else UsbConsole.ident(l, check)
        }
    }
    usbDfu.ident = id
    message = when {
        bootloader -> tr("Платката вече чака в USB DFU.", "The board already waits in USB DFU.")
        id == null -> tr("Платката не отговаря на конзолата: companion или друг firmware. За запис това не пречи.",
            "The board does not answer on its console: a companion or other firmware. Flashing works anyway.")
        else -> null
    }
}

/** Only the mode: the board then waits in its bootloader (for this or another program). */
fun DesktopModel.startUsbDfu() = work {
    val p = usbDfu.port ?: return@work
    working = tr("Пускам USB DFU режима на ${p.com}...", "Starting USB DFU mode on ${p.com}...")
    val boot = onPort { check -> toUsbBootloader(p, check) { usbDfu.ident = it ?: usbDfu.ident } }
    val id = usbDfu.ident
    usbDfu.pick(boot)
    usbDfu.ident = id
    message = tr("Платката чака в USB DFU на ${boot.com}. Ако се откажеш: натисни RESET веднъж.",
        "The board waits in USB DFU on ${boot.com}. To leave it, press RESET once.")
}

/** `start ota` on the cable: the repeater opens Bluetooth DFU, then it is looked for on the Bluetooth page. */
fun DesktopModel.startBleDfuFromUsb() = work {
    val p = usbDfu.port ?: return@work
    working = tr("Пускам Bluetooth DFU през ${p.com}...", "Starting Bluetooth DFU over ${p.com}...")
    val reply = onPort { check ->
        WinSerial.open(p.com, BAUD).use { l ->
            UsbConsole.ask(l, "", 300, check)
            UsbConsole.ask(l, "start ota", 4_000, check)
        }
    }
    addLog("start ota: ${reply ?: "-"}")
    if (reply == null || !reply.startsWith("OK", ignoreCase = true)) throw Exception(tr(
        "Платката не пусна Bluetooth DFU по кабела" + (reply?.let { ": $it" } ?: ". Командата я имат само repeater и room server."),
        "The board did not start Bluetooth DFU over the cable" + (reply?.let { ": $it" } ?: ". Only a repeater and a room server have the command.")))
    pickWay(DfuWay.BLUETOOTH)
    dfuTarget = null
    dfuCompanion = false
    findDfuDevices()
}

/** The releases for the board on the cable: by what it says, else by its USB id; empty when neither tells. */
fun DesktopModel.usbDfuCandidates(): List<FirmwareFile> {
    val p = usbDfu.port ?: return emptyList()
    val board = usbDfu.ident?.board
    return releases.filter { it.hasDfu && it.dfuIsZip }
        .filter { f -> (if (board != null) BoardCheck.matches(f.env, board) != false else p.fits(f.env) == true) }
        .sortedByDescending { it.publishedMillis }
}

/** The picked firmware says it is for another board than the one on the cable: its build env. */
fun DesktopModel.usbDfuOtherBoard(): String? {
    val p = usbDfu.port ?: return null
    val img = dfuImage ?: return null
    val env = img.env ?: RunningBoard.ofFileName(img.name, releases.map { it.env }) ?: return null
    val fits = usbDfu.ident?.board?.let { BoardCheck.matches(env, it) } ?: p.fits(env)
    return if (fits == false) env else null
}

/** The bootloader erases the app and only then finds out that the image is for another SoftDevice: refused before. */
private fun DesktopModel.checkSoftDevice(img: DfuImage, p: UsbPort, id: UsbIdent?) {
    SoftDevice.mismatch(img.zip, null, img.env, id?.bootloader?.softDevice, listOf(id?.board, p.envs.firstOrNull()))?.let { (device, image) ->
        throw Exception(tr("Firmware-ът е за $image, а платката е с $device: няма да тръгне. Нищо не е записано.",
            "The firmware is for $image but the board has $device: it would not start. Nothing was written."))
    }
}

fun DesktopModel.flashUsbDfu() = work(tr("USB DFU: неуспешно", "USB DFU failed")) {
    val p = usbDfu.port ?: return@work
    val img = dfuImage ?: return@work
    val pkg = DfuPackage.read(img.zip)
    if (pkg.isBootloader) throw Exception(tr("Bootloader не се записва по USB DFU: ползвай Bluetooth или копирай .uf2-то му на диска.",
        "A bootloader is not written over USB DFU: use Bluetooth, or copy its .uf2 to the drive."))
    log.clear()
    dfuSent = 0
    dfuTotal = pkg.bin.size
    checkSoftDevice(img, p, usbDfu.ident)
    working = tr("USB DFU на ${p.com}...", "USB DFU on ${p.com}...")
    val back = PowerKeeper.awake {
        onPort { check ->
            val boot = toUsbBootloader(p, check) { id ->
                if (id != null) { usbDfu.ident = id; checkSoftDevice(img, p, id) }
            }
            val ports = UsbPorts.list().toSet()
            WinSerial.open(boot.com, BAUD, 3_000).use { l ->
                var erased = false
                try {
                    SerialDfu(l, { addLog(it) }, { s, n -> erased = true; dfuSent = s; dfuTotal = n }, check).send(pkg)
                } catch (e: Exception) {
                    if (erased) addLog("[usb dfu] the board has no whole firmware now: reset it twice and flash again")
                    throw if (erased && e is IOException) IOException(tr("Записът прекъсна (${e.message}) и платката е без цял firmware. ",
                        "The flash broke off (${e.message}) and the board has no whole firmware. ") + resetTwice(), e) else e
                }
            }
            working = tr("Чакам платката да стартира...", "Waiting for the board to start...")
            waitForPort(boot, ports, { check(); UsbPorts.list() }, 25_000)
        }
    }
    if (back == null) throw Exception(tr(
        "Всичко е пратено, но платката не се върна по USB. Ако не работи, ${resetTwice().replaceFirstChar { it.lowercase() }}",
        "Everything was sent, but the board did not come back on USB. If it does not work: ${resetTwice()}"))
    usbDfu.pick(back)
    message = tr("Готово: ${img.name} е записан и платката стартира.", "Done: ${img.name} is written and the board starts.")
    notify(Notice(tr("USB DFU: готово", "USB DFU done"), message!!, failed = false))
}
