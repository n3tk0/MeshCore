package io.github.n3tk0.loraota.gps

import android.Manifest
import android.annotation.SuppressLint
import android.content.Context
import android.content.pm.PackageManager
import android.location.Location
import android.location.LocationManager
import android.os.CancellationSignal
import androidx.core.content.ContextCompat
import androidx.core.location.LocationManagerCompat
import kotlinx.coroutines.suspendCancellableCoroutine
import kotlinx.coroutines.withTimeoutOrNull
import kotlin.coroutines.resume

/** Settings and the last result of "phone position for the companion" (prefs "phone_gps"). */
object PhoneGpsPrefs {
    private const val PREFS = "phone_gps"
    val INTERVALS_MIN = listOf(2, 5, 15)
    const val DEFAULT_INTERVAL_MIN = 5

    private fun p(ctx: Context) = ctx.getSharedPreferences(PREFS, Context.MODE_PRIVATE)

    fun enabled(ctx: Context) = p(ctx).getBoolean("enabled", false)
    fun setEnabled(ctx: Context, on: Boolean) = p(ctx).edit().putBoolean("enabled", on).apply()
    fun intervalMin(ctx: Context) = p(ctx).getInt("interval", DEFAULT_INTERVAL_MIN).takeIf { it in INTERVALS_MIN } ?: DEFAULT_INTERVAL_MIN
    fun setIntervalMin(ctx: Context, m: Int) = p(ctx).edit().putInt("interval", m).apply()

    data class Result(val at: Long, val ok: Boolean, val state: Int?, val accM: Int?, val error: String?)

    fun last(ctx: Context): Result? {
        val pp = p(ctx)
        val at = pp.getLong("last_at", 0L)
        if (at == 0L) return null
        return Result(
            at, pp.getBoolean("last_ok", false),
            pp.getInt("last_state", -1).takeIf { it >= 0 },
            pp.getInt("last_acc", -1).takeIf { it >= 0 },
            pp.getString("last_error", null),
        )
    }

    fun setLast(ctx: Context, r: Result) = p(ctx).edit()
        .putLong("last_at", r.at).putBoolean("last_ok", r.ok)
        .putInt("last_state", r.state ?: -1).putInt("last_acc", r.accM ?: -1)
        .putString("last_error", r.error).apply()
}

object PhoneGps {
    /** Fixes worse than this are not sent (a cell-tower guess would move the companion by kilometres). */
    const val MAX_ACCURACY_M = 200f

    fun hasPermission(ctx: Context): Boolean =
        ContextCompat.checkSelfPermission(ctx, Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED ||
            ContextCompat.checkSelfPermission(ctx, Manifest.permission.ACCESS_COARSE_LOCATION) == PackageManager.PERMISSION_GRANTED

    /** The newest fix any provider has, without starting one; null without permission. */
    @SuppressLint("MissingPermission")
    fun lastKnown(ctx: Context): Location? {
        if (!hasPermission(ctx)) return null
        val lm = ctx.getSystemService(Context.LOCATION_SERVICE) as? LocationManager ?: return null
        return listOf(LocationManager.GPS_PROVIDER, LocationManager.NETWORK_PROVIDER, LocationManager.PASSIVE_PROVIDER)
            .mapNotNull { runCatching { lm.getLastKnownLocation(it) }.getOrNull() }
            .maxByOrNull { it.time }
    }

    /** A fix no older than [maxAgeMs]: the cached one when fresh enough, else a new one (GPS first), up to [timeoutMs]. */
    @SuppressLint("MissingPermission")
    suspend fun current(ctx: Context, maxAgeMs: Long, timeoutMs: Long = 30_000): Location? {
        if (!hasPermission(ctx)) return null
        val cached = lastKnown(ctx)
        if (cached != null && System.currentTimeMillis() - cached.time <= maxAgeMs && cached.accuracy <= 50f) return cached
        val lm = ctx.getSystemService(Context.LOCATION_SERVICE) as? LocationManager ?: return cached
        val provider = listOf(LocationManager.GPS_PROVIDER, LocationManager.NETWORK_PROVIDER)
            .firstOrNull { runCatching { lm.isProviderEnabled(it) }.getOrDefault(false) } ?: return cached
        val fresh = withTimeoutOrNull(timeoutMs) {
            suspendCancellableCoroutine<Location?> { cont ->
                val signal = CancellationSignal()
                cont.invokeOnCancellation { signal.cancel() }
                runCatching {
                    LocationManagerCompat.getCurrentLocation(lm, provider, signal, ContextCompat.getMainExecutor(ctx)) { loc ->
                        if (cont.isActive) cont.resume(loc)
                    }
                }.onFailure { if (cont.isActive) cont.resume(null) }
            }
        }
        return fresh ?: lastKnown(ctx)?.takeIf { System.currentTimeMillis() - it.time <= maxAgeMs }
    }

    /** Our own position for the app's map and distances: a phone fix up to 30 min old. */
    fun forMap(ctx: Context): Pair<Double, Double>? {
        val l = lastKnown(ctx) ?: return null
        if (System.currentTimeMillis() - l.time > 30 * 60_000L) return null
        if (!l.latitude.isFinite() || !l.longitude.isFinite() || (l.latitude == 0.0 && l.longitude == 0.0)) return null
        return l.latitude to l.longitude
    }
}
