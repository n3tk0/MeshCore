package io.github.n3tk0.loraota.ui

import android.content.Intent
import androidx.compose.runtime.Composable
import androidx.compose.ui.platform.LocalContext
import io.github.n3tk0.loraota.R

/** The CLI console is shared with the Windows program (:ui CliConsole); here with Android's Share and the flash page. */
@Composable
fun CliConsole(vm: AppViewModel, isCompanion: Boolean) {
    val ctx = LocalContext.current
    CliConsole(
        vm as CliUi, isCompanion,
        share = { text ->
            val intent = Intent(Intent.ACTION_SEND).apply {
                type = "text/plain"
                putExtra(Intent.EXTRA_TEXT, text)
            }
            runCatching { ctx.startActivity(Intent.createChooser(intent, ctx.getString(R.string.cli_share))) }
        },
        openFlash = { vm.openFlash(FlashTarget.COMPANION) },
    )
}
