package io.github.n3tk0.loraota.gps

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.IBinder
import androidx.core.app.NotificationCompat
import androidx.core.app.ServiceCompat
import androidx.core.content.ContextCompat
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

    suspend fun sendOnce(ctx: Context, maxAgeMs: Long = 120_000): PhoneGpsPrefs.Result = lock.withLock {
        val app = ctx.applicationContext
        val addr = app.getSharedPreferences("companion", Context.MODE_PRIVATE).getString("address", null)
        val r = when {
            addr == null -> PhoneGpsPrefs.Result(System.currentTimeMillis(), false, null, null, "no_companion")
            !PhoneGps.hasPermission(app) -> PhoneGpsPrefs.Result(System.currentTimeMillis(), false, null, null, "no_permission")
            else -> {
                val loc = PhoneGps.current(app, maxAgeMs)
                when {
                    loc == null -> PhoneGpsPrefs.Result(System.currentTimeMillis(), false, null, null, "no_fix")
                    loc.accuracy > PhoneGps.MAX_ACCURACY_M ->
                        PhoneGpsPrefs.Result(System.currentTimeMillis(), false, null, loc.accuracy.roundToInt(), "inaccurate")
                    else -> try {
                        val ageS = ((System.currentTimeMillis() - loc.time) / 1000).coerceAtLeast(0)
                        val payload = PhoneLocationFrame.encode(
                            loc.latitude, loc.longitude, if (loc.hasAltitude()) loc.altitude else null,
                            if (loc.hasAccuracy()) loc.accuracy else null, ageS,
                        )
                        val st = PhoneLocationWriter(app).send(addr, payload)
                        PhoneGpsPrefs.Result(System.currentTimeMillis(), true, st?.state, loc.accuracy.roundToInt(), null)
                    } catch (e: PhoneLocationWriter.Failure) {
                        PhoneGpsPrefs.Result(System.currentTimeMillis(), false, null, loc.accuracy.roundToInt(), e.error.name.lowercase())
                    } catch (e: SecurityException) {
                        PhoneGpsPrefs.Result(System.currentTimeMillis(), false, null, null, "no_permission")
                    }
                }
            }
        }
        PhoneGpsPrefs.setLast(app, r)
        r
    }
}

/**
 * Sends the phone's position to the companion every few minutes while switched on, with a notification
 * (a foreground service of type location: Android lets it read the position with the app in the background).
 */
class PhoneGpsService : Service() {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main)
    private var loop: Job? = null

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        val stop = intent?.action == ACTION_STOP || !PhoneGpsPrefs.enabled(this) || !PhoneGps.hasPermission(this)
        channel(this)   // a restart by the system comes here without sync(): the channel must exist first
        try {
            ServiceCompat.startForeground(this, ID, notification(this, null),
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
        if (loop?.isActive != true) {
            loop = scope.launch {
                while (isActive && PhoneGpsPrefs.enabled(this@PhoneGpsService)) {
                    val period = PhoneGpsPrefs.intervalMin(this@PhoneGpsService) * 60_000L
                    val r = PhoneGpsSender.sendOnce(this@PhoneGpsService, maxAgeMs = period / 2)
                    runCatching {
                        getSystemService(NotificationManager::class.java).notify(ID, notification(this@PhoneGpsService, r))
                    }
                    delay(period)
                }
                ServiceCompat.stopForeground(this@PhoneGpsService, ServiceCompat.STOP_FOREGROUND_REMOVE)
                stopSelf()
            }
        }
        return START_STICKY
    }

    override fun onDestroy() {
        scope.cancel()
    }

    companion object {
        private const val ID = 3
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
