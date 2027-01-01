package io.github.n3tk0.loraota.ui

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.KeyboardArrowDown
import androidx.compose.material.icons.filled.KeyboardArrowUp
import androidx.compose.material3.Icon
import androidx.compose.material3.LocalContentColor
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import io.github.n3tk0.loraota.ota.Change
import io.github.n3tk0.loraota.ota.FirmwareFile
import io.github.n3tk0.loraota.ota.WhatsNew
import androidx.compose.runtime.mutableIntStateOf

private val changed = mutableIntStateOf(0).also { s -> WhatsNew.onChange = { s.intValue++ } }

/** [WhatsNew.of] for a screen: drawn again when only the changes are new and the list of releases is the same. */
fun whatsNew(f: FirmwareFile, running: String? = null): List<Change> {
    changed.intValue
    return WhatsNew.of(f, running)
}

/**
 * "What's new (12)": a line that opens the changes ([Change], from CHANGELOG.md); nothing when there are none.
 * [preview] of them show while it is closed (before a flash: the first ones without a tap). In the colour of the
 * card it is in.
 */
@Composable
fun WhatsNewList(changes: List<Change>, modifier: Modifier = Modifier, preview: Int = 0) {
    if (changes.isEmpty()) return
    val lang = if (LocalUiText.current.locale.language == "en") "en" else "bg"
    var open by rememberSaveable(changes) { mutableStateOf(false) }
    val more = changes.size > preview
    Column(modifier.fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(4.dp)) {
        // the whole row: beside the text a tap would reach the card below, which starts the update
        val head = if (more) Modifier.fillMaxWidth().clickable(role = Role.Button) { open = !open } else Modifier
        Row(head.padding(vertical = 8.dp), verticalAlignment = Alignment.CenterVertically) {
            Text(str("whats_new", changes.size), style = MaterialTheme.typography.labelLarge, fontWeight = FontWeight.Bold)
            if (more) Icon(
                if (open) Icons.Default.KeyboardArrowUp else Icons.Default.KeyboardArrowDown,
                str(if (open) "whats_new_hide" else "whats_new_show"),
                tint = LocalContentColor.current, modifier = Modifier.size(20.dp),
            )
        }
        val shown = if (open) changes else changes.take(preview)
        for ((i, c) in shown.withIndex()) {
            Row(if (i == shown.lastIndex) Modifier.padding(bottom = 8.dp) else Modifier, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                Text("•", style = MaterialTheme.typography.bodySmall)
                Text(c.textFor(lang).replace("`", ""), style = MaterialTheme.typography.bodySmall)
            }
        }
    }
}
