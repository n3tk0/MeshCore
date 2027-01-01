package io.github.n3tk0.loraota.ui

import androidx.compose.runtime.Composable

/** The queue screen is shared with the Windows program (:ui QueueScreen); here with the app's running view. */
@Composable
fun QueueScreen(vm: AppViewModel) = QueueScreen(vm, running = { RunningView(vm) }, releasesError = { ReleasesErrorCard(vm) })
