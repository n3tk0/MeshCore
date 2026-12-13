package io.github.n3tk0.loraota.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.material3.FilterChip
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import io.github.n3tk0.loraota.R
import io.github.n3tk0.loraota.ota.SideProfiles
import io.github.n3tk0.loraota.ota.SideRadio
import kotlin.math.roundToInt

private fun same(a: SideRadio, b: SideRadio) = a.freqKhz == b.freqKhz && a.bwHz == b.bwHz && a.sf == b.sf && (a.isFsk || a.cr == b.cr)

/**
 * The side channel the measured link allows: the fastest setting with room to spare, a button to take it, and a
 * warning when the chosen one is too much for the link. Over Bluetooth there is no side channel: nothing shown.
 */
@Composable
internal fun SideChannelSuggestion(vm: AppViewModel) {
    if (vm.bleActive || !vm.companionCanOta) return
    val options = vm.sideOptions()
    val current = vm.sideRadio()
    val link = vm.sideLinkDbm()
    if (link == null) {
        InfoCard(stringResource(R.string.side_measure_first))
        return
    }
    val best = SideProfiles.recommend(options)
    val mine = options.firstOrNull { same(it.profile.radio, current) }
    val myMargin = mine?.marginDb ?: (link - SideProfiles.sensitivityDbm(current))
    if (best == null) {
        WarningCard(stringResource(R.string.side_link_weak, link.roundToInt()))
        return
    }
    if (mine != null && !mine.available) {
        // e.g. GFSK picked for another repeater: this one (or the companion) cannot do it
        MessageCard(MessageLevel.WARNING,
            stringResource(R.string.side_unsupported, current.label(), best.profile.radio.label(), best.marginDb!!.roundToInt()),
            action = stringResource(R.string.side_use), actionEnabled = !vm.busy) { vm.applySideRadio(best.profile.radio) }
    } else if (same(best.profile.radio, current)) {
        MessageCard(MessageLevel.SUCCESS, stringResource(R.string.side_is_best, current.label(), best.marginDb!!.roundToInt()))
    } else {
        val myRate = mine?.bytesPerSec ?: SideProfiles.bytesPerSec(current)
        val times = best.bytesPerSec / myRate.coerceAtLeast(1.0)
        val text = if (myMargin < SideProfiles.MARGIN_DB)
            stringResource(R.string.side_too_weak, current.label(), myMargin.roundToInt(), best.profile.radio.label(), best.marginDb!!.roundToInt())
        else
            stringResource(R.string.side_suggest, best.profile.radio.label(), best.marginDb!!.roundToInt(), "%.1f".format(times))
        MessageCard(if (myMargin < SideProfiles.MARGIN_DB) MessageLevel.WARNING else MessageLevel.INFO, text,
            action = stringResource(R.string.side_use), actionEnabled = !vm.busy) { vm.applySideRadio(best.profile.radio) }
    }
    // a faster setting would fit, but one end lacks the firmware or radio for it
    val blocked = options.filter { !it.available && (it.marginDb ?: Double.NEGATIVE_INFINITY) >= SideProfiles.MARGIN_DB }
        .maxByOrNull { it.bytesPerSec }
    if (blocked != null && blocked.bytesPerSec > best.bytesPerSec) {
        Text(stringResource(R.string.side_fast_needs_fw, blocked.profile.radio.label()), style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
}

/** The settings to pick from in Advanced: each with its speed and, after a measurement, its margin. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun SideChannelChips(vm: AppViewModel) {
    val current = vm.sideRadio()
    FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), modifier = Modifier.fillMaxWidth()) {
        for (o in vm.sideOptions()) {
            val r = o.profile.radio
            val margin = o.marginDb?.let { " · " + stringResource(R.string.side_margin, it.roundToInt()) } ?: ""
            FilterChip(
                selected = same(r, current),
                onClick = { vm.applySideRadio(r) },
                enabled = !vm.busy && o.available,
                label = {
                    Text(r.label() + " · " + stringResource(R.string.side_rate, (o.bytesPerSec / 1024.0).let { "%.1f".format(it) }) + margin,
                        style = MaterialTheme.typography.labelSmall,
                        color = if ((o.marginDb ?: Double.POSITIVE_INFINITY) < SideProfiles.MARGIN_DB) MaterialTheme.colorScheme.error
                                else MaterialTheme.colorScheme.onSurface)
                },
            )
        }
    }
    if (!vm.canFastSide) {
        Text(stringResource(R.string.side_fast_hint), style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
}
