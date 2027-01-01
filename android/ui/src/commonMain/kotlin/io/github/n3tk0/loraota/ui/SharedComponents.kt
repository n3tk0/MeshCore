package io.github.n3tk0.loraota.ui

import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Check
import androidx.compose.material.icons.filled.Info
import androidx.compose.material.icons.filled.Lock
import androidx.compose.material.icons.filled.Refresh
import androidx.compose.material.icons.filled.Warning
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.text.LinkAnnotation
import androidx.compose.ui.text.SpanStyle
import androidx.compose.ui.text.TextLinkStyles
import androidx.compose.ui.text.buildAnnotatedString
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.withLink
import androidx.compose.ui.unit.dp

// Shared by the Android app and the Windows program: message cards, the inline "More" hint, small buttons.

/** A fixed colour set (amber "look at this", green "all good") that does not follow the accent colour. */
class AmberColors(val container: Color, val onContainer: Color, val accent: Color)

val LightAmber = AmberColors(container = Color(0xFFFFE9B8), onContainer = Color(0xFF3D2A00), accent = Color(0xFF9A5B00))
val DarkAmber = AmberColors(container = Color(0xFF4A3500), onContainer = Color(0xFFFFE0A3), accent = Color(0xFFFFB74D))

/** The "all good" green: fixed, whatever the accent (like the amber of [AmberColors]); generic accents follow the scheme. */
typealias SuccessColors = AmberColors

val LightSuccess = AmberColors(container = Color(0xFFB8F0B9), onContainer = Color(0xFF002106), accent = Color(0xFF2E7D32))
val DarkSuccess = AmberColors(container = Color(0xFF1B5E20), onContainer = Color(0xFFA6F2A7), accent = Color(0xFF8BD68D))

// ---- messages: three levels, one look ----

/** What a message means: information (neutral), warning (amber), danger (red); SUCCESS is the green "all ready". */
enum class MessageLevel { INFO, WARNING, DANGER, SUCCESS }

@Composable
fun isDarkTheme() = MaterialTheme.colorScheme.background.luminance() < 0.5f

@Composable
fun amberColors(): AmberColors = if (isDarkTheme()) DarkAmber else LightAmber

/** The fixed green of "all good" (OK, direct link, enough battery): it does not follow the accent colour. */
@Composable
fun successColors(): SuccessColors = if (isDarkTheme()) DarkSuccess else LightSuccess

/** Container, text and icon colour of a [MessageLevel]. */
class MessageColors(val container: Color, val content: Color, val icon: Color)

@Composable
fun messageColors(level: MessageLevel): MessageColors {
    val c = MaterialTheme.colorScheme
    return when (level) {
        MessageLevel.INFO -> MessageColors(c.surfaceVariant, c.onSurfaceVariant, c.onSurfaceVariant)
        MessageLevel.WARNING -> amberColors().let { MessageColors(it.container, it.onContainer, it.accent) }
        MessageLevel.DANGER -> MessageColors(c.errorContainer, c.onErrorContainer, c.error)
        MessageLevel.SUCCESS -> successColors().let { MessageColors(it.container, it.onContainer, it.accent) }
    }
}

fun messageIcon(level: MessageLevel): ImageVector = when (level) {
    MessageLevel.INFO -> Icons.Default.Info
    MessageLevel.SUCCESS -> Icons.Default.Check
    else -> Icons.Default.Warning
}

/** One message card for every level: the icon says the level, an optional button says what to do about it. */
@Composable
fun MessageCard(
    level: MessageLevel,
    text: String,
    modifier: Modifier = Modifier,
    action: String? = null,
    actionEnabled: Boolean = true,
    onAction: () -> Unit = {},
) {
    val colors = messageColors(level)
    Card(
        modifier.fillMaxWidth(),
        colors = CardDefaults.cardColors(containerColor = colors.container, contentColor = colors.content),
    ) {
        Column(Modifier.padding(12.dp)) {
            Row(verticalAlignment = Alignment.Top) {
                Icon(messageIcon(level), null, modifier = Modifier.size(20.dp), tint = colors.icon)
                Spacer(Modifier.width(10.dp))
                Text(text, style = MaterialTheme.typography.bodyMedium, modifier = Modifier.weight(1f))
            }
            if (action != null) {
                TextButton(
                    onClick = onAction,
                    enabled = actionEnabled,
                    modifier = Modifier.align(Alignment.End),
                    // the card's own text colour: readable on every level, whatever the user's accent is
                    colors = ButtonDefaults.textButtonColors(
                        contentColor = colors.content,
                        disabledContentColor = colors.content.copy(alpha = 0.38f),
                    ),
                ) { Text(action) }
            }
        }
    }
}

/** Information, not danger: a neutral card with an ⓘ. */
@Composable
fun InfoCard(text: String) = MessageCard(MessageLevel.INFO, text)

/** Something to look at, not a disaster: amber with a ⚠, and optionally the way forward. */
@Composable
fun WarningCard(text: String, action: String? = null, actionEnabled: Boolean = true, onAction: () -> Unit = {}) =
    MessageCard(MessageLevel.WARNING, text, action = action, actionEnabled = actionEnabled, onAction = onAction)

/** Danger (power cuts, the air time law): red. */
@Composable
fun DangerCard(text: String) = MessageCard(MessageLevel.DANGER, text)

// ---- description with an inline "More" ----

/** One short line; "More" sits at its end (a link in the text, not a button of its own) and opens the long text. */
@Composable
fun Hint(short: String, long: String) {
    var open by rememberSaveable(long) { mutableStateOf(false) }
    val link = MaterialTheme.colorScheme.primary
    val toggle = str(if (open) "less" else "more")
    Text(
        buildAnnotatedString {
            append(if (open) long else short)
            append("  ")
            withLink(
                LinkAnnotation.Clickable(
                    "hint-toggle",
                    TextLinkStyles(SpanStyle(color = link, fontWeight = FontWeight.Medium)),
                ) { open = !open },
            ) { append(toggle) }
        },
        style = MaterialTheme.typography.bodyMedium,
    )
}

/** ↻ next to a section's header: reloads its list (the text link "Обнови" it replaces read like the main action). */
@Composable
fun RefreshListButton(onClick: () -> Unit, enabled: Boolean, modifier: Modifier = Modifier) {
    IconButton(onClick = onClick, enabled = enabled, modifier = modifier) {
        Icon(Icons.Default.Refresh, str("releases_refresh_desc"))
    }
}

/** A repeater that cannot be picked because no password is saved: muted, but readable (at least 3:1), with a lock instead of a ghost checkbox. */
@Composable
fun NoPasswordRow(name: String) {
    Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth()) {
        Box(Modifier.size(48.dp), contentAlignment = Alignment.Center) {
            Icon(Icons.Default.Lock, null, modifier = Modifier.size(20.dp), tint = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        Column(Modifier.weight(1f)) {
            Text(name, color = MaterialTheme.colorScheme.onSurfaceVariant)
            Text(str("q_login_once"), style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
    }
}

// ---- battery ----

enum class BatteryLevel { UNKNOWN, GOOD, LOW, CRITICAL }

/** One set of thresholds for every battery colour: above 40 % good, 20 to 40 % low, below 20 % critical. */
fun batteryLevel(percent: Int?): BatteryLevel = when {
    percent == null -> BatteryLevel.UNKNOWN
    percent > 40 -> BatteryLevel.GOOD
    percent >= 20 -> BatteryLevel.LOW
    else -> BatteryLevel.CRITICAL
}

/** The text / bar colour of a battery level (the chip uses the container pairs of the same levels). */
@Composable
fun batteryAccent(percent: Int?): Color = when (batteryLevel(percent)) {
    BatteryLevel.UNKNOWN -> MaterialTheme.colorScheme.onSurfaceVariant
    BatteryLevel.GOOD -> successColors().accent
    BatteryLevel.LOW -> amberColors().accent
    BatteryLevel.CRITICAL -> MaterialTheme.colorScheme.error
}

/** Battery colour by level: green above 40 %, amber from 20 to 40 %, red below 20 %; neutral when the percent is not known. */
@Composable
fun BatteryChip(text: String, percent: Int?, modifier: Modifier = Modifier) {
    val c = MaterialTheme.colorScheme
    val amber = amberColors()
    val succ = successColors()
    val (bg, fg) = when (batteryLevel(percent)) {
        BatteryLevel.UNKNOWN -> c.surfaceVariant to c.onSurfaceVariant
        BatteryLevel.GOOD -> succ.container to succ.onContainer
        BatteryLevel.LOW -> amber.container to amber.onContainer
        BatteryLevel.CRITICAL -> c.errorContainer to c.onErrorContainer
    }
    Surface(color = bg, shape = MaterialTheme.shapes.small, modifier = modifier) {
        Text(
            text,
            modifier = Modifier.padding(horizontal = 8.dp, vertical = 2.dp),
            style = MaterialTheme.typography.labelMedium,
            color = fg,
            maxLines = 1,
        )
    }
}


/** "Checked 5 min ago" / "Never checked". */
@Composable
fun checkedText(ms: Long?): String {
    if (ms == null) return str("known_never_checked")
    val age = (System.currentTimeMillis() - ms).coerceAtLeast(0L)
    val mins = (age / 60_000L).toInt()
    val hours = (age / 3_600_000L).toInt()
    val days = (age / 86_400_000L).toInt()
    val ago = when {
        mins < 1 -> str("ago_just_now")
        mins < 60 -> str("ago_mins", mins)
        hours < 24 -> str("ago_hours", hours)
        else -> str("ago_days", days)
    }
    return str("known_checked", ago)
}
