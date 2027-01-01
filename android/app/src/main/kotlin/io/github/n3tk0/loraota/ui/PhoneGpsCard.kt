package io.github.n3tk0.loraota.ui

import android.Manifest
import android.app.Activity
import android.content.Context
import android.content.ContextWrapper
import android.content.Intent
import android.net.Uri
import android.os.SystemClock
import android.provider.Settings
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Card
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.core.app.ActivityCompat
import io.github.n3tk0.loraota.R
import io.github.n3tk0.loraota.gps.PhoneGps
import io.github.n3tk0.loraota.gps.PhoneGpsPrefs
import io.github.n3tk0.loraota.gps.PhoneGpsSender
import io.github.n3tk0.loraota.gps.PhoneGpsService
import io.github.n3tk0.loraota.gps.PhoneLocationFrame
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import java.text.DateFormat
import java.util.Date

/** Settings card: where the app takes our own place from (map, distances), and what is missing when it can't. */
@Composable
internal fun MyPositionCard(vm: AppViewModel) {
    val ctx = LocalContext.current
    val scope = rememberCoroutineScope()
    var allowed by remember { mutableStateOf(PhoneGps.hasPermission(ctx)) }
    var precise by remember { mutableStateOf(PhoneGps.hasPrecise(ctx)) }
    var now by remember { mutableStateOf(SystemClock.elapsedRealtime()) }
    LaunchedEffect(Unit) {   // also after a visit to the phone's settings
        while (true) {
            allowed = PhoneGps.hasPermission(ctx)
            precise = PhoneGps.hasPrecise(ctx)
            now = SystemClock.elapsedRealtime()
            delay(2_000)
        }
    }
    val launcher = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) { res ->
        allowed = PhoneGps.hasPermission(ctx)
        precise = PhoneGps.hasPrecise(ctx)
        if (precise) scope.launch { vm.refreshPhoneFix() }
        else if (res.isNotEmpty()) {
            // refused before: Android no longer asks, only the app's page in the phone's settings can allow it
            val act = ctx.findActivity()
            if (act == null || !ActivityCompat.shouldShowRequestPermissionRationale(act, Manifest.permission.ACCESS_FINE_LOCATION)) {
                runCatching {
                    ctx.startActivity(Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.fromParts("package", ctx.packageName, null)))
                }
            }
        }
    }
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Text(stringResource(R.string.mypos_title), style = MaterialTheme.typography.titleMedium)
            val poor = vm.phoneFixPoorM
            val fallback = stringResource(if (vm.myCoords() != null) R.string.mypos_from_companion else R.string.mypos_none)
            val text = when {
                vm.myCoordsFromPhone -> stringResource(
                    R.string.mypos_from_phone, vm.phoneFixAccM, ((now - vm.phoneFixAt) / 60_000L).coerceAtLeast(0L).toInt(),
                )
                !allowed -> stringResource(R.string.mypos_no_permission) + " " + fallback
                !precise -> stringResource(R.string.mypos_only_approx) + " " + fallback
                vm.phoneFixSearching -> stringResource(R.string.mypos_searching) + " " + fallback
                poor != null -> stringResource(R.string.mypos_poor, poor) + " " + fallback
                else -> stringResource(R.string.mypos_no_fix) + " " + fallback
            }
            Text(text, style = MaterialTheme.typography.bodySmall,
                color = if (vm.myCoordsFromPhone || (precise && vm.phoneFixSearching)) MaterialTheme.colorScheme.onSurfaceVariant
                else MaterialTheme.colorScheme.error)
            if (!precise) {
                OutlinedButton(onClick = {
                    launcher.launch(arrayOf(Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION))
                }) { Text(stringResource(R.string.mypos_allow)) }
            } else {
                OutlinedButton(onClick = { scope.launch { vm.refreshPhoneFix() } }, enabled = !vm.phoneFixSearching) {
                    Text(stringResource(R.string.mypos_refresh))
                }
            }
        }
    }
}

private tailrec fun Context.findActivity(): Activity? = when (this) {
    is Activity -> this
    is ContextWrapper -> baseContext.findActivity()
    else -> null
}

/** Settings card: the phone's position for a companion without GPS (sent by a background service). */
@Composable
internal fun PhoneGpsCard(companionName: String?) {
    val ctx = LocalContext.current
    val scope = rememberCoroutineScope()
    var enabled by remember { mutableStateOf(PhoneGpsPrefs.enabled(ctx)) }
    var interval by remember { mutableStateOf(PhoneGpsPrefs.intervalMin(ctx)) }
    var last by remember { mutableStateOf(PhoneGpsPrefs.last(ctx)) }
    var sending by remember { mutableStateOf(false) }
    LaunchedEffect(Unit) {   // the background service writes results too: show them while the card is on screen
        while (true) {
            delay(5_000)
            if (!sending) last = PhoneGpsPrefs.last(ctx)
        }
    }
    var afterGrant by remember { mutableStateOf<(() -> Unit)?>(null) }
    val permLauncher = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) {
        if (PhoneGps.hasPermission(ctx)) afterGrant?.invoke()
        afterGrant = null
    }
    fun withPermission(then: () -> Unit) {
        if (PhoneGps.hasPermission(ctx)) then() else {
            afterGrant = then
            permLauncher.launch(arrayOf(Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION))
        }
    }
    fun sendNow() {
        sending = true
        scope.launch {
            last = PhoneGpsSender.sendOnce(ctx)
            sending = false
        }
    }

    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Text(stringResource(R.string.pgps_title), style = MaterialTheme.typography.titleMedium)
            Text(
                stringResource(R.string.pgps_desc),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
            if (companionName == null) {
                Text(stringResource(R.string.pgps_no_companion), style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.error)
            } else {
                Text(stringResource(R.string.pgps_target, companionName), style = MaterialTheme.typography.bodySmall)
            }
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(stringResource(R.string.pgps_auto), Modifier.weight(1f))
                Switch(
                    checked = enabled,
                    enabled = companionName != null,
                    onCheckedChange = { on ->
                        val apply = {
                            enabled = on
                            PhoneGpsPrefs.setEnabled(ctx, on)
                            PhoneGpsService.sync(ctx)
                        }
                        if (on) withPermission(apply) else apply()
                    },
                )
            }
            if (enabled) {
                Text(stringResource(R.string.pgps_interval), style = MaterialTheme.typography.labelMedium)
                SingleChoiceSegmentedButtonRow(Modifier.fillMaxWidth()) {
                    PhoneGpsPrefs.INTERVALS_MIN.forEachIndexed { i, m ->
                        SegmentedButton(
                            selected = interval == m,
                            onClick = { interval = m; PhoneGpsPrefs.setIntervalMin(ctx, m); PhoneGpsService.sync(ctx) },
                            shape = SegmentedButtonDefaults.itemShape(i, PhoneGpsPrefs.INTERVALS_MIN.size),
                        ) { Text(stringResource(R.string.pgps_minutes, m)) }
                    }
                }
            }
            OutlinedButton(onClick = { withPermission { sendNow() } }, enabled = companionName != null && !sending) {
                Text(stringResource(if (sending) R.string.pgps_sending else R.string.pgps_send_now))
            }
            last?.let { r -> Text(statusText(r), style = MaterialTheme.typography.bodySmall,
                color = if (r.ok && r.state != PhoneLocationFrame.STATE_REJECTED) MaterialTheme.colorScheme.onSurfaceVariant
                else MaterialTheme.colorScheme.error) }
        }
    }
}

@Composable
private fun statusText(r: PhoneGpsPrefs.Result): String {
    val time = DateFormat.getTimeInstance(DateFormat.SHORT).format(Date(r.at))
    if (r.ok) {
        val what = when (r.state) {
            PhoneLocationFrame.STATE_OWN_GPS -> stringResource(R.string.pgps_state_own_gps)
            PhoneLocationFrame.STATE_REJECTED -> stringResource(R.string.pgps_state_rejected)
            PhoneLocationFrame.STATE_USED -> stringResource(R.string.pgps_state_used)
            else -> stringResource(R.string.pgps_state_unknown)   // written, but no answer in time
        }
        return stringResource(R.string.pgps_last_ok, time, r.accM ?: 0, what)
    }
    val why = when (r.error) {
        "no_companion" -> stringResource(R.string.pgps_no_companion)
        "no_permission" -> stringResource(R.string.pgps_err_permission)
        "no_bt_permission" -> stringResource(R.string.pgps_err_bt_permission)
        "no_fix" -> stringResource(R.string.pgps_err_no_fix)
        "inaccurate" -> stringResource(R.string.pgps_err_inaccurate, r.accM ?: 0)
        "not_paired" -> stringResource(R.string.pgps_err_not_paired)
        "no_support" -> stringResource(R.string.pgps_err_no_support)
        "no_bluetooth" -> stringResource(R.string.pgps_err_bluetooth)
        else -> stringResource(R.string.pgps_err_connect)
    }
    return stringResource(R.string.pgps_last_fail, time, why)
}
