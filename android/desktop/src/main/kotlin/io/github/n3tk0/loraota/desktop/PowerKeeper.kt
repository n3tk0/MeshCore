package io.github.n3tk0.loraota.desktop

import com.sun.jna.Native
import com.sun.jna.win32.StdCallLibrary

/** Keeps Windows from going to sleep while an update runs (the phone has a foreground service for this). */
object PowerKeeper {
    private interface Kernel32 : StdCallLibrary {
        fun SetThreadExecutionState(flags: Int): Int
    }

    private const val ES_CONTINUOUS = 0x80000000.toInt()
    private const val ES_SYSTEM_REQUIRED = 0x00000001

    private val kernel: Kernel32? by lazy {
        if (!AppDirs.isWindows) null else runCatching { Native.load("kernel32", Kernel32::class.java) }.getOrNull()
    }

    /** Runs [block] with sleep held off. The flag is per thread: set and cleared on a thread of its own. */
    suspend fun <T> awake(block: suspend () -> T): T {
        val k = kernel
        val holder = k?.let { lib ->
            val stop = java.util.concurrent.CountDownLatch(1)
            Thread({
                lib.SetThreadExecutionState(ES_CONTINUOUS or ES_SYSTEM_REQUIRED)
                stop.await()
                lib.SetThreadExecutionState(ES_CONTINUOUS)
            }, "keep-awake").apply { isDaemon = true; start() } to stop
        }
        try {
            return block()
        } finally {
            holder?.second?.countDown()
        }
    }
}
