package io.github.n3tk0.loraota.ui

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Add
import androidx.compose.material.icons.filled.Check
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Slider
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import io.github.n3tk0.loraota.R
import io.github.n3tk0.loraota.theme.AccentTheme

private val PRESET_NAMES = listOf(
    R.string.accent_green, R.string.accent_blue, R.string.accent_teal, R.string.accent_indigo,
    R.string.accent_purple, R.string.accent_pink, R.string.accent_brown, R.string.accent_grey,
)

/** The accent colour row: the preset circles and a last one that opens [AccentPickerDialog] for any colour. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun AccentRow(accent: Int, enabled: Boolean, setAccent: (Int) -> Unit) {
    var showPicker by rememberSaveable { mutableStateOf(false) }
    val custom = AccentTheme.PRESETS.none { it == accent }
    FlowRow(
        Modifier.fillMaxWidth().alpha(if (enabled) 1f else 0.38f),
        horizontalArrangement = Arrangement.spacedBy(10.dp),
        verticalArrangement = Arrangement.spacedBy(10.dp),
    ) {
        for ((i, argb) in AccentTheme.PRESETS.withIndex()) {
            val name = stringResource(PRESET_NAMES[i])
            ColorCircle(Color(argb), name, selected = argb == accent, enabled = enabled) { setAccent(argb) }
        }
        val otherName = stringResource(R.string.accent_other)
        ColorCircle(
            if (custom) Color(accent) else MaterialTheme.colorScheme.surfaceVariant,
            if (custom) "$otherName ${AccentTheme.hex(accent)}" else otherName,
            selected = custom, enabled = enabled, icon = if (custom) null else Icons.Default.Add,
        ) { showPicker = true }
    }
    if (showPicker) {
        AccentPickerDialog(initial = accent, onDismiss = { showPicker = false }, onPick = { setAccent(it); showPicker = false })
    }
}

@Composable
private fun ColorCircle(
    color: Color,
    description: String,
    selected: Boolean,
    enabled: Boolean,
    icon: androidx.compose.ui.graphics.vector.ImageVector? = null,
    onClick: () -> Unit,
) {
    val onColor = if (color.luminance() > 0.5f) Color.Black else Color.White
    val ring = if (selected) BorderStroke(3.dp, MaterialTheme.colorScheme.onSurface) else BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant)
    Box(
        Modifier
            .size(40.dp)
            .clip(CircleShape)
            .background(color)
            .border(ring, CircleShape)
            .selectable(selected = selected, enabled = enabled, role = Role.RadioButton, onClick = onClick)
            .semantics { contentDescription = description },
        contentAlignment = Alignment.Center,
    ) {
        if (selected && icon == null) Icon(Icons.Default.Check, null, tint = onColor, modifier = Modifier.size(22.dp))
        else if (icon != null) Icon(icon, null, tint = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.size(22.dp))
    }
}

/** Hue, saturation and brightness sliders (and a #RRGGBB field) with a live preview of the colour. */
@Composable
internal fun AccentPickerDialog(initial: Int, onDismiss: () -> Unit, onPick: (Int) -> Unit) {
    val start = remember(initial) { rgbToHsv(initial) }
    var hue by rememberSaveable { mutableStateOf(start[0]) }
    var sat by rememberSaveable { mutableStateOf(start[1]) }
    var value by rememberSaveable { mutableStateOf(start[2]) }
    var hexText by rememberSaveable { mutableStateOf(AccentTheme.hex(initial)) }
    val argb = Color.hsv(hue, sat, value).toArgb()
    val hexOk = AccentTheme.parseHex(hexText) != null

    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text(stringResource(R.string.accent_picker_title)) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                    Box(Modifier.size(48.dp).clip(CircleShape).background(Color(argb)).border(1.dp, MaterialTheme.colorScheme.outlineVariant, CircleShape))
                    OutlinedTextField(
                        value = hexText,
                        onValueChange = { t ->
                            hexText = t
                            AccentTheme.parseHex(t)?.let { c -> val h = rgbToHsv(c); hue = h[0]; sat = h[1]; value = h[2] }
                        },
                        label = { Text(stringResource(R.string.accent_hex)) },
                        isError = !hexOk,
                        singleLine = true,
                        modifier = Modifier.weight(1f),
                    )
                }
                fun slid(h: Float = hue, s: Float = sat, v: Float = value) {
                    hue = h; sat = s; value = v
                    hexText = AccentTheme.hex(Color.hsv(h, s, v).toArgb())
                }
                Text(stringResource(R.string.accent_hue), style = MaterialTheme.typography.labelMedium, modifier = Modifier.padding(top = 4.dp))
                Slider(value = hue, onValueChange = { slid(h = it) }, valueRange = 0f..360f)
                Text(stringResource(R.string.accent_saturation), style = MaterialTheme.typography.labelMedium)
                Slider(value = sat, onValueChange = { slid(s = it) }, valueRange = 0f..1f)
                Text(stringResource(R.string.accent_brightness), style = MaterialTheme.typography.labelMedium)
                Slider(value = value, onValueChange = { slid(v = it) }, valueRange = 0f..1f)
            }
        },
        confirmButton = {
            TextButton(onClick = { onPick(AccentTheme.parseHex(hexText) ?: argb) }, enabled = hexOk) { Text(stringResource(R.string.ok)) }
        },
        dismissButton = { TextButton(onClick = onDismiss) { Text(stringResource(R.string.cancel)) } },
    )
}

/** ARGB to [hue 0..360, saturation 0..1, value 0..1]. */
internal fun rgbToHsv(argb: Int): FloatArray {
    val r = ((argb shr 16) and 0xFF) / 255f
    val g = ((argb shr 8) and 0xFF) / 255f
    val b = (argb and 0xFF) / 255f
    val max = maxOf(r, g, b)
    val min = minOf(r, g, b)
    val d = max - min
    val h = when {
        d == 0f -> 0f
        max == r -> 60f * (((g - b) / d) % 6f)
        max == g -> 60f * ((b - r) / d + 2f)
        else -> 60f * ((r - g) / d + 4f)
    }.let { if (it < 0f) it + 360f else it }
    return floatArrayOf(h, if (max == 0f) 0f else d / max, max)
}
