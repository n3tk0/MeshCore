package io.github.n3tk0.loraota.gps

import android.Manifest
import android.annotation.SuppressLint
import android.content.Context
import android.content.pm.PackageManager
import android.location.Location
import android.location.LocationManager
import android.os.Build
import android.os.CancellationSignal
import android.os.SystemClock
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
    /** Fixes worse than this are not sent nor used for the map (a cell-tower guess is off by kilometres). */
    const val MAX_ACCURACY_M = 200f

    fun hasPermission(ctx: Context): Boolean =
        ContextCompat.checkSelfPermission(ctx, Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED ||
            ContextCompat.checkSelfPermission(ctx, Manifest.permission.ACCESS_COARSE_LOCATION) == PackageManager.PERMISSION_GRANTED

    /** How old a fix is, by the time since the phone started: its wall clock may be wrong or have just been set. */
    fun ageMs(l: Location): Long =
        ((SystemClock.elapsedRealtimeNanos() - l.elapsedRealtimeNanos) / 1_000_000).coerceAtLeast(0)

    private fun providers(lm: LocationManager): List<String> {
        val all = ArrayList<String>()
        if (Build.VERSION.SDK_INT >= 31) all.add(LocationManager.FUSED_PROVIDER)
        all.add(LocationManager.GPS_PROVIDER)
        all.add(LocationManager.NETWORK_PROVIDER)
        return all.filter { runCatching { lm.isProviderEnabled(it) }.getOrDefault(false) }
    }

    /**
     * The best fix the providers already have, without starting one: the most accurate among those no older
     * than [maxAgeMs] (a 1.5 km cell guess from 5 s ago must not win over a 5 m GPS fix from 20 s ago).
     */
    @SuppressLint("MissingPermission")
    fun lastKnown(ctx: Context, maxAgeMs: Long = Long.MAX_VALUE): Location? {
        if (!hasPermission(ctx)) return null
        val lm = ctx.getSystemService(Context.LOCATION_SERVICE) as? LocationManager ?: return null
        val all = (providers(lm) + LocationManager.PASSIVE_PROVIDER).distinct()
            .mapNotNull { runCatching { lm.getLastKnownLocation(it) }.getOrNull() }
            .filter { ageMs(it) <= maxAgeMs }
        return all.minByOrNull { if (it.hasAccuracy()) it.accuracy else Float.MAX_VALUE }
    }

    @SuppressLint("MissingPermission")
    private suspend fun ask(ctx: Context, lm: LocationManager, provider: String, timeoutMs: Long): Location? =
        withTimeoutOrNull(timeoutMs) {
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

    /**
     * A fix no older than [maxAgeMs]: a cached good one, else a new one from fused (Android 12+), GPS, then the
     * network provider, each tried in turn (indoors GPS gets nothing and the network one still answers).
     */
    @SuppressLint("MissingPermission")
    suspend fun current(ctx: Context, maxAgeMs: Long): Location? {
        if (!hasPermission(ctx)) return null
        lastKnown(ctx, maxAgeMs)?.takeIf { it.hasAccuracy() && it.accuracy <= 50f }?.let { return it }
        val lm = ctx.getSystemService(Context.LOCATION_SERVICE) as? LocationManager ?: return lastKnown(ctx, maxAgeMs)
        var best: Location? = null
        for (p in providers(lm)) {
            val l = ask(ctx, lm, p, if (p == LocationManager.NETWORK_PROVIDER) 10_000 else 20_000) ?: continue
            if (!l.hasAccuracy()) continue   // accuracy reads 0 then: it would look perfect
            if (best == null || l.accuracy < best.accuracy) best = l
            if (l.accuracy <= MAX_ACCURACY_M) break
        }
        return best ?: lastKnown(ctx, maxAgeMs)
    }

    /** Precise location allowed: with only the approximate one Android gives fixes off by about 2 km. */
    fun hasPrecise(ctx: Context): Boolean =
        ContextCompat.checkSelfPermission(ctx, Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED

    /** Good enough for the app's map and distances. */
    fun usable(l: Location): Boolean = l.hasAccuracy() && l.accuracy <= MAX_ACCURACY_M &&
        l.latitude.isFinite() && l.longitude.isFinite() && !(l.latitude == 0.0 && l.longitude == 0.0)
}
