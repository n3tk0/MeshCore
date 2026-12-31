package io.github.n3tk0.loraota.gps

import android.annotation.SuppressLint
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.location.Location
import android.location.LocationManager
import android.os.Build
import android.os.IBinder
import android.os.PowerManager
import android.os.SystemClock
import androidx.core.app.NotificationCompat
import androidx.core.app.ServiceCompat
import androidx.core.content.ContextCompat
import androidx.core.location.LocationListenerCompat
import androidx.core.location.LocationManagerCompat
import androidx.core.location.LocationRequestCompat
import io.github.n3tk0.loraota.Lang
import io.github.n3tk0.loraota.MainActivity
import io.github.n3tk0.loraota.R
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import java.text.DateFormat
import java.util.Date
import kotlin.math.roundToInt

/** One send: a fresh phone fix to the last companion. Shared by the service and the "Send now" button. */
object PhoneGpsSender {
    private val lock = Mutex()   // the service and the button never write at the same time

    private fun fail(error: String, accM: Int? = null) = PhoneGpsPrefs.Result(System.currentTimeMillis(), false, null, accM, error)

    /** Takes a fresh phone fix (no older than [maxAgeMs]) and sends it. */
    suspend fun sendOnce(ctx: Context, maxAgeMs: Long = 120_000): PhoneGpsPrefs.Result = lock.withLock {
        val app = ctx.applicationContext
        // under the lock: the service and the button at the same moment make one fix and one write after another
        val loc = if (PhoneGps.hasPermission(app)) runCatching { PhoneGps.current(app, maxAgeMs) }.getOrNull() else null
        sendLocked(app, loc)
    }

    /** Sends [loc] (null: none) to the last companion and keeps the result for the Settings card. */
    suspend fun send(ctx: Context, loc: Location?): PhoneGpsPrefs.Result = lock.withLock { sendLocked(ctx.applicationContext, loc) }

    private suspend fun sendLocked(app: Context, loc: Location?): PhoneGpsPrefs.Result {
        val addr = app.getSharedPreferences("companion", Context.MODE_PRIVATE).getString("address", null)
        val r = when {
            addr == null -> fail("no_companion")
            !PhoneGps.hasPermission(app) -> fail("no_permission")
            loc == null -> fail("no_fix")
            !loc.hasAccuracy() || loc.accuracy > PhoneGps.MAX_ACCURACY_M -> fail("inaccurate", if (loc.hasAccuracy()) loc.accuracy.roundToInt() else null)
            else -> try {
                val ageS = PhoneGps.ageMs(loc) / 1000
                val payload = PhoneLocationFrame.encode(
                    loc.latitude, loc.longitude, if (loc.hasAltitude()) loc.altitude else null, loc.accuracy, ageS,
                )
                val st = PhoneLocationWriter(app).send(addr, payload)
                PhoneGpsPrefs.Result(System.currentTimeMillis(), true, st?.state, loc.accuracy.roundToInt(), null)
            } catch (e: PhoneLocationWriter.Failure) {
                fail(e.error.name.lowercase(), loc.accuracy.roundToInt())
            } catch (e: IllegalArgumentException) {
                fail("no_fix")   // a fix with impossible numbers (NaN, out of range): not worth the service
            } catch (e: SecurityException) {
                fail("no_bt_permission")   // Bluetooth (Nearby devices) taken away; location was checked above
            }
        }
        PhoneGpsPrefs.setLast(app, r)
        return r
    }
}

/**
 * Sends the phone's position to the companion every few minutes while switched on, with a notification
 * (a foreground service of type location: Android lets it read the position with the app in the background).
 */
class PhoneGpsService : Service() {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main)
    private var loop: Job? = null
    private var listener: LocationListenerCompat? = null
    @Volatile private var lastSendAt = Long.MIN_VALUE / 2   // by elapsedRealtime(): a phone clock set back must not stop the sending
    private var sending: Job? = null

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        val stop = intent?.action == ACTION_STOP || !PhoneGpsPrefs.enabled(this) || !PhoneGps.hasPermission(this)
        channel(this)   // a restart by the system comes here without sync(): the channel must exist first
        try {
            ServiceCompat.startForeground(this, ID, notification(this, PhoneGpsPrefs.last(this)),
                if (Build.VERSION.SDK_INT >= 29) ServiceInfo.FOREGROUND_SERVICE_TYPE_LOCATION else 0)
        } catch (e: Exception) {
            // Android refused (started from the background, permission gone): off until the app starts it again
            stopSelf()
            return START_NOT_STICKY
        }
        if (stop) {
            ServiceCompat.stopForeground(this, ServiceCompat.STOP_FOREGROUND_REMOVE)
            stopSelf()
            return START_NOT_STICKY
        }
        start()   // again on every start command: a new interval takes effect at once
        return START_STICKY
    }

    private fun period() = PhoneGpsPrefs.intervalMin(this) * 60_000L

    // A fix from the providers wakes us also with the screen off (a location service is not held back by
    // Doze, a coroutine delay is). The loop is only a backup for when no fix comes.
    @SuppressLint("MissingPermission")
    private fun start() {
        val period = period()
        val lm = getSystemService(Context.LOCATION_SERVICE) as LocationManager
        listener?.let { runCatching { LocationManagerCompat.removeUpdates(lm, it) } }
        val l = LocationListenerCompat { loc -> onFix(loc) }
        listener = l
        val req = LocationRequestCompat.Builder(period)
            .setQuality(LocationRequestCompat.QUALITY_HIGH_ACCURACY)   // a real GPS fix outside town (no Wi-Fi); cheap at 2-15 min
            .setMinUpdateIntervalMillis(period / 2)
            .build()
        fun on(p: String) = runCatching { lm.isProviderEnabled(p) }.getOrDefault(false)
        // fused where it is there; else (older Android, ROMs without it) GPS and network
        val fused = Build.VERSION.SDK_INT >= 31 && on(LocationManager.FUSED_PROVIDER) && runCatching {
            LocationManagerCompat.requestLocationUpdates(lm, LocationManager.FUSED_PROVIDER, req, ContextCompat.getMainExecutor(this), l)
        }.isSuccess
        if (!fused) {
            for (p in listOf(LocationManager.GPS_PROVIDER, LocationManager.NETWORK_PROVIDER)) {
                if (on(p)) runCatching { LocationManagerCompat.requestLocationUpdates(lm, p, req, ContextCompat.getMainExecutor(this), l) }
            }
        }
        loop?.cancel()
        loop = scope.launch {
            while (isActive && PhoneGpsPrefs.enabled(this@PhoneGpsService)) {
                if (SystemClock.elapsedRealtime() - lastSendAt >= period) tick(null)
                delay(period / 2)
            }
            ServiceCompat.stopForeground(this@PhoneGpsService, ServiceCompat.STOP_FOREGROUND_REMOVE)
            stopSelf()
        }
        if (SystemClock.elapsedRealtime() - lastSendAt >= period) tick(null)   // switched on: at once
    }

    private fun onFix(loc: Location) {
        if (!loc.hasAccuracy() || loc.accuracy > PhoneGps.MAX_ACCURACY_M) return
        if (SystemClock.elapsedRealtime() - lastSendAt >= period() - 20_000) tick(loc)
    }

    /** One send, with the CPU kept awake for it (up to 2 min). */
    private fun tick(loc: Location?) {
        if (sending?.isActive == true) return
        lastSendAt = SystemClock.elapsedRealtime()
        sending = scope.launch {
            val wake = (getSystemService(POWER_SERVICE) as PowerManager)
                .newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "loraota:phonegps").apply { acquire(120_000) }
            try {
                val r = if (loc != null) PhoneGpsSender.send(this@PhoneGpsService, loc)
                    else PhoneGpsSender.sendOnce(this@PhoneGpsService, maxAgeMs = period() / 2)
                runCatching {
                    getSystemService(NotificationManager::class.java).notify(ID, notification(this@PhoneGpsService, r))
                }
            } finally {
                if (wake.isHeld) wake.release()
            }
        }
    }

    override fun onDestroy() {
        val lm = getSystemService(Context.LOCATION_SERVICE) as? LocationManager
        listener?.let { l -> lm?.let { runCatching { LocationManagerCompat.removeUpdates(it, l) } } }
        listener = null
        scope.cancel()
    }

    companion object {
        private const val ID = 7   // 1 update, 2 build, 3 build done (BuildWatcher)
        private const val CHANNEL = "phone_gps"
        private const val ACTION_STOP = "stop"

        private fun channel(ctx: Context) {
            if (Build.VERSION.SDK_INT < 26) return
            val nm = ctx.getSystemService(NotificationManager::class.java)
            if (nm.getNotificationChannel(CHANNEL) == null) {
                nm.createNotificationChannel(NotificationChannel(CHANNEL,
                    Lang.wrap(ctx).getString(R.string.pgps_channel), NotificationManager.IMPORTANCE_MIN))
            }
        }

        private fun notification(ctx: Context, r: PhoneGpsPrefs.Result?): Notification {
            val res = Lang.wrap(ctx)
            val text = when {
                r == null -> res.getString(R.string.pgps_notif_waiting)
                r.ok -> res.getString(R.string.pgps_notif_sent, DateFormat.getTimeInstance(DateFormat.SHORT).format(Date(r.at)))
                else -> res.getString(R.string.pgps_notif_failed, DateFormat.getTimeInstance(DateFormat.SHORT).format(Date(r.at)))
            }
            val open = PendingIntent.getActivity(ctx, 0,
                Intent(ctx, MainActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP),
                PendingIntent.FLAG_IMMUTABLE)
            return NotificationCompat.Builder(ctx, CHANNEL)
                .setSmallIcon(android.R.drawable.ic_menu_mylocation)
                .setContentTitle(res.getString(R.string.pgps_notif_title))
                .setContentText(text)
                .setOngoing(true)
                .setPriority(NotificationCompat.PRIORITY_MIN)
                .setOnlyAlertOnce(true)
                .setContentIntent(open)
                .build()
        }

        /** Starts or stops the service to match the setting (the app calls this at start and on every change). */
        fun sync(ctx: Context) {
            val on = PhoneGpsPrefs.enabled(ctx) && PhoneGps.hasPermission(ctx)
            if (on) {
                channel(ctx)
                runCatching { ContextCompat.startForegroundService(ctx, Intent(ctx, PhoneGpsService::class.java)) }
            } else {
                // never started for this: a foreground start only to stop would have to show a notification first
                runCatching { ctx.stopService(Intent(ctx, PhoneGpsService::class.java)) }
            }
        }
    }
}
