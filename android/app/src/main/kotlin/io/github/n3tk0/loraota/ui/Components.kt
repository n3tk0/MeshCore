package io.github.n3tk0.loraota.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.clickable
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Check
import androidx.compose.material.icons.filled.Close
import androidx.compose.material.icons.filled.Info
import androidx.compose.material.icons.filled.KeyboardArrowDown
import androidx.compose.material.icons.filled.KeyboardArrowUp
import androidx.compose.material.icons.filled.Lock
import androidx.compose.material.icons.filled.Refresh
import androidx.compose.material.icons.filled.Star
import androidx.compose.material.icons.filled.Warning
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Card
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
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
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.drawWithContent
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.BlendMode
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.CompositingStrategy
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.LinkAnnotation
import androidx.compose.ui.text.SpanStyle
import androidx.compose.ui.text.TextLinkStyles
import androidx.compose.ui.text.buildAnnotatedString
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.text.withLink
import androidx.compose.ui.unit.dp
import io.github.n3tk0.loraota.AmberColors
import io.github.n3tk0.loraota.DarkAmber
import io.github.n3tk0.loraota.DarkSuccess
import io.github.n3tk0.loraota.LightSuccess
import io.github.n3tk0.loraota.SuccessColors
import io.github.n3tk0.loraota.LightAmber
import io.github.n3tk0.loraota.R
import io.github.n3tk0.loraota.tools.KnownHealth

// ---- messages: three levels, one look ----

/** What a message means: information (neutral), warning (amber), danger (red); SUCCESS is the green "all ready". */
enum class MessageLevel { INFO, WARNING, DANGER, SUCCESS }

@Composable
internal fun isDarkTheme() = MaterialTheme.colorScheme.background.luminance() < 0.5f

@Composable
internal fun amberColors(): AmberColors = if (isDarkTheme()) DarkAmber else LightAmber

/** The fixed green of "all good" (OK, direct link, enough battery): it does not follow the accent colour. */
@Composable
internal fun successColors(): SuccessColors = if (isDarkTheme()) DarkSuccess else LightSuccess

/** Container, text and icon colour of a [MessageLevel]. */
internal class MessageColors(val container: Color, val content: Color, val icon: Color)

@Composable
internal fun messageColors(level: MessageLevel): MessageColors {
    val c = MaterialTheme.colorScheme
    return when (level) {
        MessageLevel.INFO -> MessageColors(c.surfaceVariant, c.onSurfaceVariant, c.onSurfaceVariant)
        MessageLevel.WARNING -> amberColors().let { MessageColors(it.container, it.onContainer, it.accent) }
        MessageLevel.DANGER -> MessageColors(c.errorContainer, c.onErrorContainer, c.error)
        MessageLevel.SUCCESS -> successColors().let { MessageColors(it.container, it.onContainer, it.accent) }
    }
}

internal fun messageIcon(level: MessageLevel): ImageVector = when (level) {
    MessageLevel.INFO -> Icons.Default.Info
    MessageLevel.SUCCESS -> Icons.Default.Check
    else -> Icons.Default.Warning
}

/** One message card for every level: the icon says the level, an optional button says what to do about it. */
@Composable
internal fun MessageCard(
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
internal fun InfoCard(text: String) = MessageCard(MessageLevel.INFO, text)

/** Something to look at, not a disaster: amber with a ⚠, and optionally the way forward. */
@Composable
internal fun WarningCard(text: String, action: String? = null, actionEnabled: Boolean = true, onAction: () -> Unit = {}) =
    MessageCard(MessageLevel.WARNING, text, action = action, actionEnabled = actionEnabled, onAction = onAction)

/** Danger (power cuts, the air time law): red. */
@Composable
internal fun DangerCard(text: String) = MessageCard(MessageLevel.DANGER, text)

// ---- description with an inline "More" ----

/** One short line; "More" sits at its end (a link in the text, not a button of its own) and opens the long text. */
@Composable
internal fun Hint(short: String, long: String) {
    var open by rememberSaveable(long) { mutableStateOf(false) }
    val link = MaterialTheme.colorScheme.primary
    val toggle = stringResource(if (open) R.string.less else R.string.more)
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

// ---- battery ----

internal enum class BatteryLevel { UNKNOWN, GOOD, LOW, CRITICAL }

/** One set of thresholds for every battery colour: above 40 % good, 20 to 40 % low, below 20 % critical. */
internal fun batteryLevel(percent: Int?): BatteryLevel = when {
    percent == null -> BatteryLevel.UNKNOWN
    percent > 40 -> BatteryLevel.GOOD
    percent >= 20 -> BatteryLevel.LOW
    else -> BatteryLevel.CRITICAL
}

/** The text / bar colour of a battery level (the chip uses the container pairs of the same levels). */
@Composable
internal fun batteryAccent(percent: Int?): Color = when (batteryLevel(percent)) {
    BatteryLevel.UNKNOWN -> MaterialTheme.colorScheme.onSurfaceVariant
    BatteryLevel.GOOD -> successColors().accent
    BatteryLevel.LOW -> amberColors().accent
    BatteryLevel.CRITICAL -> MaterialTheme.colorScheme.error
}

/** Battery colour by level: green above 40 %, amber from 20 to 40 %, red below 20 %; neutral when the percent is not known. */
@Composable
internal fun BatteryChip(text: String, percent: Int?, modifier: Modifier = Modifier) {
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

// ---- a pinned star that can be seen ----

/** Pinned: the primary colour; not pinned: an outline in the muted text colour (both with enough contrast). */
@Composable
internal fun PinStar(pinned: Boolean, description: String?, modifier: Modifier = Modifier) {
    Icon(
        if (pinned) Icons.Default.Star else AppIcons.StarBorder,
        description,
        modifier = modifier.size(22.dp),
        tint = if (pinned) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurfaceVariant,
    )
}

// ---- the repeater row, the same on the start screen and in the list after the companion ----

/** Everything one repeater row shows; what is not known is left out. */
internal class RepeaterRowInfo(
    val name: String,
    /** null: nothing is known (a live contact never checked): no dot */
    val health: KnownHealth?,
    val batteryText: String?,
    val batteryPercent: Int?,
    val firmware: String,
    /** The route to it: null with [showRoute] true is "unknown route"; a row without a connection has no route. */
    val hops: Int?,
    val showRoute: Boolean,
)

@Composable
internal fun healthDotColor(health: KnownHealth): Color = when (health) {
    KnownHealth.OK -> successColors().accent
    KnownHealth.WARN -> amberColors().accent
    KnownHealth.DANGER -> MaterialTheme.colorScheme.error
    KnownHealth.UNKNOWN -> MaterialTheme.colorScheme.outline
}

@Composable
internal fun healthLabel(health: KnownHealth) = stringResource(
    when (health) {
        KnownHealth.OK -> R.string.known_health_ok
        KnownHealth.WARN -> R.string.known_health_warn
        KnownHealth.DANGER -> R.string.known_health_bad
        KnownHealth.UNKNOWN -> R.string.known_health_unknown
    },
)

/** The route as a small badge: direct (green), N hop, or unknown. */
@Composable
internal fun RouteBadge(hops: Int?) {
    val (bg, fg) = when (hops) {
        0 -> successColors().container to successColors().onContainer
        null -> MaterialTheme.colorScheme.surfaceVariant to MaterialTheme.colorScheme.onSurfaceVariant
        else -> MaterialTheme.colorScheme.secondaryContainer to MaterialTheme.colorScheme.onSecondaryContainer
    }
    Surface(color = bg, shape = MaterialTheme.shapes.small) {
        Text(
            when (hops) {
                null -> stringResource(R.string.route_unknown)
                0 -> stringResource(R.string.route_direct)
                else -> pluralStringResource(R.plurals.route_hops, hops, hops)
            },
            modifier = Modifier.padding(horizontal = 8.dp, vertical = 2.dp),
            style = MaterialTheme.typography.labelMedium,
            color = fg,
        )
    }
}

/**
 * One repeater: name, then status dot, battery, firmware and route in one wrapping line, then what the caller adds
 * ([extra] under the line, [trailing] at the end). [pinned] null: no star; true / false: the star, a button when [onTogglePin] is set.
 */
@OptIn(ExperimentalLayoutApi::class, ExperimentalFoundationApi::class)
@Composable
internal fun RepeaterRowCard(
    info: RepeaterRowInfo,
    enabled: Boolean,
    onClick: (() -> Unit)?,
    pinned: Boolean?,
    onTogglePin: (() -> Unit)? = null,
    badges: @Composable () -> Unit = {},
    extra: @Composable () -> Unit = {},
    trailing: @Composable RowScope.() -> Unit = {},
    /** The ⋮ in the top-right corner (the route menu); null: none. */
    menu: (@Composable () -> Unit)? = null,
    /** A long press on the card (the click is [onClick]); null: none. */
    onLongClick: (() -> Unit)? = null,
) {
    Card(
        Modifier.fillMaxWidth().let {
            if (onClick == null) it
            else if (onLongClick != null) it.combinedClickable(enabled = enabled, onClick = onClick, onLongClick = onLongClick)
            else it.clickable(enabled = enabled, onClick = onClick)
        },
    ) {
        Row(
            verticalAlignment = Alignment.CenterVertically,
            modifier = Modifier.fillMaxWidth().padding(start = 12.dp, end = 4.dp, top = 10.dp, bottom = 10.dp),
        ) {
            Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                Text(info.name, style = MaterialTheme.typography.titleMedium)
                FlowRow(
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalArrangement = Arrangement.spacedBy(4.dp),
                ) {
                    if (info.health != null) {
                        Row(verticalAlignment = Alignment.CenterVertically) {
                            Box(Modifier.size(8.dp).clip(CircleShape).background(healthDotColor(info.health)))
                            Spacer(Modifier.width(4.dp))
                            Text(healthLabel(info.health), style = MaterialTheme.typography.labelMedium)
                        }
                    }
                    if (info.batteryText != null) BatteryChip(info.batteryText, info.batteryPercent)
                    if (info.firmware.isNotEmpty()) {
                        Text(info.firmware.replace("|", " · "), style = MaterialTheme.typography.labelMedium,
                            color = MaterialTheme.colorScheme.onSurfaceVariant)
                    }
                    if (info.showRoute) RouteBadge(info.hops)
                    badges()
                }
                extra()
            }
            trailing()
            if (pinned != null) {
                if (onTogglePin != null) {
                    IconButton(onClick = onTogglePin, enabled = enabled) {
                        PinStar(pinned, stringResource(if (pinned) R.string.unpin_repeater else R.string.pin_repeater))
                    }
                } else {
                    PinStar(pinned, null, Modifier.padding(end = 8.dp))
                }
            }
            if (menu != null) Box(Modifier.align(Alignment.Top)) { menu() }
        }
    }
}

@Composable
internal fun PasswordIcon(onClick: () -> Unit, enabled: Boolean) {
    IconButton(onClick = onClick, enabled = enabled) {
        Icon(Icons.Default.Lock, stringResource(R.string.change_password), modifier = Modifier.size(18.dp),
            tint = MaterialTheme.colorScheme.onSurfaceVariant)
    }
}

// ---- rows of icon buttons and collapsible cards ----

/** One cell of an [IconActionRow]. */
internal class IconAction(
    val icon: ImageVector,
    val label: String,
    val onClick: () -> Unit,
    val enabled: Boolean = true,
    /** red: the one action that interrupts the repeater (a restart) */
    val danger: Boolean = false,
)

/** Scrolls sideways and fades the edge where more is hidden, so a cut chip does not look like the end of the row. */
@Composable
internal fun Modifier.fadingHorizontalScroll(): Modifier {
    val state = rememberScrollState()
    return this
        .graphicsLayer { compositingStrategy = CompositingStrategy.Offscreen }
        .drawWithContent {
            drawContent()
            val w = 28.dp.toPx()
            if (state.canScrollForward) {
                drawRect(
                    Brush.horizontalGradient(listOf(Color.Black, Color.Transparent), startX = size.width - w, endX = size.width),
                    topLeft = Offset(size.width - w, 0f), size = Size(w, size.height), blendMode = BlendMode.DstIn,
                )
            }
            if (state.canScrollBackward) {
                drawRect(
                    Brush.horizontalGradient(listOf(Color.Transparent, Color.Black), startX = 0f, endX = w),
                    topLeft = Offset.Zero, size = Size(w, size.height), blendMode = BlendMode.DstIn,
                )
            }
        }
        .horizontalScroll(state)
}

/** Equal icon-over-label buttons in one row. */
@Composable
internal fun IconActionRow(actions: List<IconAction>, modifier: Modifier = Modifier) {
    Row(modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(4.dp)) {
        for (a in actions) {
            val tint = if (a.danger) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.primary
            Column(
                Modifier.weight(1f).clip(RoundedCornerShape(12.dp)).clickable(enabled = a.enabled, onClick = a.onClick)
                    .padding(vertical = 8.dp, horizontal = 2.dp),
                horizontalAlignment = Alignment.CenterHorizontally,
                verticalArrangement = Arrangement.spacedBy(4.dp),
            ) {
                Icon(a.icon, null, modifier = Modifier.size(24.dp), tint = if (a.enabled) tint else tint.copy(alpha = 0.38f))
                // a long label ("Синхронизация") shrinks to fit its fifth of the row instead of being cut
                val base = MaterialTheme.typography.labelMedium
                var scale by remember(a.label) { mutableStateOf(1f) }
                Text(
                    a.label,
                    style = base.copy(fontSize = base.fontSize * scale),
                    maxLines = 1,
                    softWrap = false,
                    overflow = TextOverflow.Ellipsis,
                    textAlign = TextAlign.Center,
                    onTextLayout = { r -> if (r.didOverflowWidth && scale > 0.55f) scale -= 0.05f },
                    color = (if (a.danger) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurface)
                        .let { if (a.enabled) it else it.copy(alpha = 0.38f) },
                )
            }
        }
    }
}

/** A card whose header (a title and a chevron) opens and closes the content. */
@Composable
internal fun CollapsibleCard(
    title: String,
    expanded: Boolean,
    onToggle: () -> Unit,
    modifier: Modifier = Modifier,
    /** Shown above the title, also while folded (the companion's newer firmware). */
    top: @Composable () -> Unit = {},
    content: @Composable () -> Unit,
) {
    Card(modifier.fillMaxWidth()) {
        Column(Modifier.fillMaxWidth()) {
            top()
            Row(
                verticalAlignment = Alignment.CenterVertically,
                modifier = Modifier.fillMaxWidth().clickable(onClick = onToggle).padding(horizontal = 12.dp, vertical = 12.dp),
            ) {
                Text(title, style = MaterialTheme.typography.titleMedium, modifier = Modifier.weight(1f))
                Icon(
                    if (expanded) Icons.Default.KeyboardArrowUp else Icons.Default.KeyboardArrowDown,
                    contentDescription = null,
                    tint = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
            if (expanded) {
                HorizontalDivider()
                Column(Modifier.padding(8.dp)) { content() }
            }
        }
    }
}

/** ↻ next to a section's header: reloads its list (the text link "Обнови" it replaces read like the main action). */
@Composable
internal fun RefreshListButton(onClick: () -> Unit, enabled: Boolean, modifier: Modifier = Modifier) {
    IconButton(onClick = onClick, enabled = enabled, modifier = modifier) {
        Icon(Icons.Default.Refresh, stringResource(R.string.releases_refresh_desc))
    }
}

/** The top bar of a full-screen page that opens over the app: the same bar as the other screens, ✕ on the left, one line of title. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun ModalTopBar(title: String, onClose: () -> Unit, closeEnabled: Boolean = true) {
    TopAppBar(
        title = { Text(title, maxLines = 1, overflow = TextOverflow.Ellipsis) },
        navigationIcon = {
            IconButton(onClick = onClose, enabled = closeEnabled) { Icon(Icons.Default.Close, stringResource(R.string.build_close)) }
        },
        windowInsets = WindowInsets(0, 0, 0, 0),   // the page already keeps clear of the status bar
    )
}

/** A repeater that cannot be picked because no password is saved: muted, but readable (at least 3:1), with a lock instead of a ghost checkbox. */
@Composable
internal fun NoPasswordRow(name: String) {
    Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth()) {
        Box(Modifier.size(48.dp), contentAlignment = Alignment.Center) {
            Icon(Icons.Default.Lock, null, modifier = Modifier.size(20.dp), tint = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        Column(Modifier.weight(1f)) {
            Text(name, color = MaterialTheme.colorScheme.onSurfaceVariant)
            Text(stringResource(R.string.q_login_once), style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
    }
}
