package io.github.n3tk0.loraota.desktop

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import io.github.n3tk0.loraota.KeyValue
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File
import java.net.URI

sealed interface UpdateState {
    data object Idle : UpdateState
    data object Checking : UpdateState
    data object UpToDate : UpdateState
    class Available(val release: AppRelease) : UpdateState
    class Downloading(val release: AppRelease, val done: Long, val total: Long) : UpdateState
    class Ready(val release: AppRelease, val file: File) : UpdateState
    /** [release] is null when the check itself failed. */
    class Failed(val why: String, val release: AppRelease?) : UpdateState
}

/** The self-update: nothing is downloaded or installed without the user's click. */
class UpdateController(private val scope: CoroutineScope, private val settings: KeyValue) {
    var state by mutableStateOf<UpdateState>(UpdateState.Idle)
        private set
    private var job: Job? = null

    /** At start ([manual] false) failures stay quiet and a skipped version is not offered again. */
    fun check(manual: Boolean) {
        if (job?.isActive == true || state is UpdateState.Ready) return
        val running = Update.runningVersion ?: return
        state = UpdateState.Checking
        job = scope.launch {
            state = try {
                val r = withContext(Dispatchers.IO) { Update.fetchNewest() }
                when {
                    r == null || Update.compareVersions(r.version, running) <= 0 -> UpdateState.UpToDate
                    !manual && settings.get(SKIP) == r.version -> UpdateState.Idle
                    else -> UpdateState.Available(r)
                }
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                if (manual) UpdateState.Failed(e.message ?: e.toString(), null) else UpdateState.Idle
            }
        }
    }

    /** The installed program downloads the .msi; the portable one (and a release without .msi) opens the page. */
    fun download(r: AppRelease) {
        if (r.msiUrl == null || !InstallKind.isInstalled) {
            openPage(r)
            return
        }
        if (job?.isActive == true) return
        state = UpdateState.Downloading(r, 0, r.msiSize)
        job = scope.launch {
            state = try {
                val file = withContext(Dispatchers.IO) {
                    var shown = 0L
                    Update.download(r) { done, total ->
                        ensureActive()
                        if (done - shown >= 512 * 1024) {
                            shown = done
                            state = UpdateState.Downloading(r, done, total)
                        }
                    }
                }
                UpdateState.Ready(r, file)
            } catch (e: CancellationException) {
                state = UpdateState.Available(r)
                throw e
            } catch (e: Exception) {
                UpdateState.Failed(e.message ?: e.toString(), r)
            }
        }
    }

    fun cancelDownload() { job?.cancel() }

    fun openPage(r: AppRelease) {
        runCatching { java.awt.Desktop.getDesktop().browse(URI.create(r.page)) }
            .onFailure { state = UpdateState.Failed(r.page, r) }
    }

    fun skip(r: AppRelease) {
        settings.put(SKIP, r.version)
        state = UpdateState.Idle
    }

    fun dismiss() { state = UpdateState.Idle }

    /** Starts the installer and then [quit]s, so that the files can be replaced. */
    fun install(quit: () -> Unit) {
        val ready = state as? UpdateState.Ready ?: return
        runCatching { ProcessBuilder("msiexec", "/i", ready.file.absolutePath).start() }
            .onSuccess { quit() }
            .onFailure { state = UpdateState.Failed(it.message ?: it.toString(), ready.release) }
    }

    private companion object {
        const val SKIP = "update.skip"
    }
}
