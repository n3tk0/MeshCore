package io.github.n3tk0.loraota.desktop

import java.io.File
import java.io.RandomAccessFile
import java.nio.channels.FileLock

/**
 * One running copy per Windows user: two copies would fight over the Bluetooth helper and the
 * companion. A second start leaves a "show" request for the first copy (which may be hidden in
 * the tray) and quits.
 */
object SingleInstance {
    private val lockFile = File(AppDirs.base, "app.lock")
    private val showFile = File(AppDirs.base, "show.request")
    private var lock: FileLock? = null

    /** True when this is the only copy; the lock is held until the process ends. */
    fun acquire(): Boolean {
        val l = try {
            RandomAccessFile(lockFile, "rw").channel.tryLock()
        } catch (_: Exception) {
            return true   // locks not possible here: run anyway rather than never start
        }
        if (l == null) {
            runCatching { showFile.writeText(System.currentTimeMillis().toString()) }
            return false
        }
        lock = l
        showFile.delete()
        return true
    }

    /** True once after another start asked this copy to show its window. */
    fun takeShowRequest(): Boolean = showFile.exists() && showFile.delete()
}
