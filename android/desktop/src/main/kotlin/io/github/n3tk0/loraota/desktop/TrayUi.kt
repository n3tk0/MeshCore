package io.github.n3tk0.loraota.desktop

import androidx.compose.runtime.Composable
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.window.ApplicationScope
import androidx.compose.ui.window.Notification
import androidx.compose.ui.window.Tray
import androidx.compose.ui.window.TrayState
import androidx.compose.ui.window.isTraySupported

/** The icon by the clock: Open / Exit; a double click opens too. */
@Composable
internal fun ApplicationScope.AppTray(state: TrayState, open: () -> Unit, quit: () -> Unit) {
    if (!isTraySupported) return
    Tray(icon = painterResource("icon.png"), state = state, tooltip = "MeshCore Сервиз", onAction = open) {
        Item(tr("Отвори", "Open"), onClick = open)
        Item(tr("Изход", "Exit"), onClick = quit)
    }
}

internal fun TrayState.show(n: Notice) =
    sendNotification(Notification(n.title, n.text, if (n.failed) Notification.Type.Error else Notification.Type.Info))
