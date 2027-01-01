package io.github.n3tk0.loraota.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import io.github.n3tk0.loraota.R

/**
 * Apply one settings profile to several repeaters: pick them (the ones next to you are ticked), confirm,
 * then they go one by one (login, backup, read, write only what differs) with a report at the end.
 */
@Composable
fun ProfileBatchHost(vm: AppViewModel) {
    if (!vm.profileBatchOpen) return
    Dialog(onDismissRequest = { vm.closeProfileBatch() }, properties = DialogProperties(usePlatformDefaultWidth = false)) {
        ProfileBatchContent(vm)
    }
}

/** The batch page itself (the dialog's content; also rendered on its own for the docs screenshots). */
@Composable
fun ProfileBatchContent(vm: AppViewModel) {
    run {
        Surface(Modifier.fillMaxSize(), color = MaterialTheme.colorScheme.background) {
            Column(Modifier.statusBarsPadding()) {
                ModalTopBar(stringResource(R.string.pbatch_title), { vm.closeProfileBatch() }, closeEnabled = vm.profileBatchCurrent == null)
                Column(
                    Modifier.verticalScroll(rememberScrollState()).padding(horizontal = 16.dp).padding(bottom = 24.dp),
                    verticalArrangement = Arrangement.spacedBy(10.dp),
                ) {
                    ProfileBatchBody(vm)
                }
            }
        }
    }
}
