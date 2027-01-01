package io.github.n3tk0.loraota.desktop

import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.ByteOrder

/** A board in its UF2 bootloader: the removable drive with INFO_UF2.TXT at the root. */
data class Uf2Drive(val root: File, val model: String, val boardId: String) {
    val present: Boolean get() = File(root, Uf2Usb.INFO).isFile
}

/** Why a .uf2 is not written to the board. */
enum class Uf2Problem { NOT_UF2, TRUNCATED, BOOTLOADER, WRONG_FAMILY }

/** What happened after all bytes were written. */
enum class Uf2Copy { REBOOTED, STILL_THERE }

/** Where the .uf2 goes; [sync] pushes what was written to the device. */
interface Uf2Sink : AutoCloseable {
    fun write(data: ByteArray, offset: Int, length: Int)
    fun sync()
}

class FileUf2Sink(target: File) : Uf2Sink {
    private val out = FileOutputStream(target)
    override fun write(data: ByteArray, offset: Int, length: Int) = out.write(data, offset, length)
    override fun sync() { out.flush(); out.fd.sync() }
    override fun close() = out.close()
}

/** The pure parts of flashing over USB: the drive's info file, the .uf2 checks and the copy. */
object Uf2Usb {
    const val INFO = "INFO_UF2.TXT"
    private const val MAGIC0 = 0x0A324655
    private const val MAGIC1 = 0x9E5D5157.toInt()
    private const val MAGIC_END = 0x0AB16F30
    private const val FLAG_NOT_MAIN_FLASH = 0x1
    private const val FLAG_FAMILY = 0x2000
    private const val FAMILY_NRF52840 = 0xADA52840.toInt()
    /** The family of the Adafruit bootloader's own update files. */
    private const val FAMILY_BOOTLOADER = 0xD663823C.toInt()

    /** (Model, Board-ID) from INFO_UF2.TXT; empty when a line is missing. */
    fun parseInfo(text: String): Pair<String, String> {
        fun value(key: String) = text.lineSequence().firstOrNull { it.startsWith("$key:", ignoreCase = true) }
            ?.substringAfter(':')?.trim().orEmpty()
        return value("Model") to value("Board-ID")
    }

    fun drives(roots: Array<File> = File.listRoots() ?: emptyArray()): List<Uf2Drive> = roots.mapNotNull { root ->
        runCatching {
            val info = File(root, INFO)
            if (!info.isFile || info.length() > 64 * 1024) return@runCatching null
            val (model, id) = parseInfo(info.readText())
            Uf2Drive(root, model, id)
        }.getOrNull()
    }

    /** Null when every block for the flash is marked as nRF52840 and the file is whole. */
    fun check(data: ByteArray): Uf2Problem? {
        if (data.isEmpty() || data.size % 512 != 0) return Uf2Problem.NOT_UF2
        val b = ByteBuffer.wrap(data).order(ByteOrder.LITTLE_ENDIAN)
        var flashBlocks = 0
        for (off in data.indices step 512) {
            if (b.getInt(off) != MAGIC0 || b.getInt(off + 4) != MAGIC1 || b.getInt(off + 508) != MAGIC_END) return Uf2Problem.NOT_UF2
            if (b.getInt(off + 24) > data.size / 512) return Uf2Problem.TRUNCATED   // numBlocks
            val flags = b.getInt(off + 8)
            if (flags and FLAG_NOT_MAIN_FLASH != 0) continue
            val family = if (flags and FLAG_FAMILY != 0) b.getInt(off + 28) else 0
            if (family == FAMILY_BOOTLOADER) return Uf2Problem.BOOTLOADER
            if (family != FAMILY_NRF52840) return Uf2Problem.WRONG_FAMILY
            flashBlocks++
        }
        return if (flashBlocks == 0) Uf2Problem.NOT_UF2 else null
    }

    /** Names (letters and digits only) that the boards go by in Board-ID / Model and in firmware file names. */
    private val boards = listOf(
        listOf("xiao", "ikoka", "sensecapsolar"),
        listOf("rak4631", "rak3401", "wismesh", "wisblock"),
        listOf("techo"),
        listOf("t114", "n5262", "meshpocket", "t096"),
        listOf("t1000"),
        listOf("promicro", "nicenano", "faketec"),
        listOf("wiotracker", "trackerl1"),
        listOf("thinknodem1"),
        listOf("thinknodem3"),
        listOf("thinknodem6"),
        listOf("meshtracker", "mtx1"),
    )

    private fun familiesIn(s: String): Set<Int> {
        val n = s.lowercase().filter { it.isLetterOrDigit() }
        return boards.indices.filter { i -> boards[i].any { it in n } }.toSet()
    }

    /** True only when both the drive and the file name a known board, and not the same one. */
    fun boardMismatch(drive: Uf2Drive, fileName: String): Boolean {
        val board = familiesIn(drive.boardId) + familiesIn(drive.model)
        val file = familiesIn(fileName)
        return board.isNotEmpty() && file.isNotEmpty() && board.intersect(file).isEmpty()
    }

    /**
     * Blocking. Writes [data] and waits for the board to restart. The drive vanishing once every byte was written
     * is success, even if the last flush or close fails because of it; any other failure is thrown.
     */
    fun copy(
        data: ByteArray,
        open: () -> Uf2Sink,
        present: () -> Boolean,
        progress: (Int) -> Unit,
        check: () -> Unit,
        rebootWaitMs: Long = 10_000,
    ): Uf2Copy {
        fun gone(): Boolean {
            val until = System.currentTimeMillis() + rebootWaitMs
            while (present()) {
                if (System.currentTimeMillis() >= until) return false
                Thread.sleep(200)
            }
            return true
        }
        var written = 0
        try {
            open().use { out ->
                while (written < data.size) {
                    check()
                    val n = minOf(4096, data.size - written)
                    out.write(data, written, n)
                    written += n
                    // now and then, so the progress is the board's and not the write cache's
                    if (written % (32 * 1024) == 0 || written == data.size) out.sync()
                    progress(written)
                }
            }
        } catch (e: IOException) {
            if (written == data.size && gone()) return Uf2Copy.REBOOTED
            throw e
        }
        return if (gone()) Uf2Copy.REBOOTED else Uf2Copy.STILL_THERE
    }
}
