package io.github.n3tk0.loraota

import android.Manifest
import android.content.Context
import android.os.Build
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.activity.viewModels
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.material3.ColorScheme
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Typography
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.dynamicDarkColorScheme
import androidx.compose.material3.dynamicLightColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.unit.sp
import androidx.core.view.WindowCompat
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.lifecycleScope
import androidx.lifecycle.repeatOnLifecycle
import io.github.n3tk0.loraota.theme.AccentTheme
import io.github.n3tk0.loraota.ui.AppScreen
import io.github.n3tk0.loraota.ui.AppViewModel
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

class MainActivity : ComponentActivity() {
    private val vm: AppViewModel by viewModels()

    private val permissions = registerForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) { results ->
        if (results.values.any { it }) vm.onPermissionsGranted()
    }

    override fun attachBaseContext(base: Context) {
        super.attachBaseContext(Lang.wrap(base))
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        if (savedInstanceState == null) {
            var wanted = if (Build.VERSION.SDK_INT >= 33) {
                // notifications: the update's progress while the app is not on screen
                arrayOf(Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT, Manifest.permission.POST_NOTIFICATIONS)
            } else if (Build.VERSION.SDK_INT >= 31) {
                arrayOf(Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT)
            } else {
                arrayOf(Manifest.permission.ACCESS_FINE_LOCATION)
            }
            // on Android 12+ Bluetooth needs no location, but the map and the distances from us do
            if (Build.VERSION.SDK_INT >= 31 && !io.github.n3tk0.loraota.gps.PhoneGps.hasPermission(this)) {
                wanted += arrayOf(Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION)
            }
            if (wanted.any { androidx.core.content.ContextCompat.checkSelfPermission(this, it) != android.content.pm.PackageManager.PERMISSION_GRANTED }) {
                permissions.launch(wanted)
            }
        }
        // phone position for the companion: back on after the app was closed, if it was switched on
        io.github.n3tk0.loraota.gps.PhoneGpsService.sync(this)
        // our own place for the map and the distances: asked for only while the app is on screen
        lifecycleScope.launch {
            repeatOnLifecycle(Lifecycle.State.STARTED) {
                while (true) {
                    vm.refreshPhoneFix()
                    // without the permission nothing is asked: look again soon, it may just have been given
                    delay(if (io.github.n3tk0.loraota.gps.PhoneGps.hasPermission(this@MainActivity)) 60_000L else 3_000L)
                }
            }
        }
        setContent {
            var themeMode by remember { mutableStateOf(AppPrefs.theme(this)) }
            var dynamicColor by remember { mutableStateOf(AppPrefs.dynamicColor(this)) }
            var accent by remember { mutableStateOf(AppPrefs.accent(this)) }
            val darkTheme = when (themeMode) {
                ThemeMode.SYSTEM -> isSystemInDarkTheme()
                ThemeMode.LIGHT -> false
                ThemeMode.DARK, ThemeMode.BLACK -> true
            }
            val black = themeMode == ThemeMode.BLACK
            val useWallpaper = dynamicColor && Build.VERSION.SDK_INT >= Build.VERSION_CODES.S
            val colorScheme = remember(darkTheme, black, accent, useWallpaper) {
                if (useWallpaper) {
                    val s = if (darkTheme) dynamicDarkColorScheme(this) else dynamicLightColorScheme(this)
                    if (black) AccentTheme.toAmoled(s, s.primary.toArgb()) else s
                } else {
                    appColorScheme(accent, darkTheme, black)
                }
            }
            val view = LocalView.current
            if (!view.isInEditMode) {
                SideEffect {
                    @Suppress("DEPRECATION")
                    window.statusBarColor = colorScheme.surface.toArgb()
                    @Suppress("DEPRECATION")
                    window.navigationBarColor = colorScheme.surface.toArgb()
                    val controller = WindowCompat.getInsetsController(window, view)
                    controller.isAppearanceLightStatusBars = !darkTheme
                    controller.isAppearanceLightNavigationBars = !darkTheme
                }
            }
            // the screen stays on only while an update, a flash, a build or a queue runs
            val keepOn = vm.keepScreenOn || (vm.busy && vm.queueCurrent != null)
            androidx.compose.runtime.DisposableEffect(keepOn) {
                if (keepOn) window.addFlags(android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
                else window.clearFlags(android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
                onDispose { window.clearFlags(android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON) }
            }
            MaterialTheme(colorScheme = colorScheme, typography = AppTypography) {
                AppScreen(
                    vm = vm,
                    themeMode = themeMode,
                    setThemeMode = { mode ->
                        themeMode = mode
                        AppPrefs.setTheme(this, mode)
                    },
                    accent = accent,
                    setAccent = { argb ->
                        accent = argb
                        AppPrefs.setAccent(this, argb)
                    },
                    dynamicColor = dynamicColor,
                    setDynamicColor = { on ->
                        dynamicColor = on
                        AppPrefs.setDynamicColor(this, on)
                    },
                    setLang = { lang ->
                        Lang.set(this, lang)
                        recreate()
                    },
                )
            }
        }
    }
}

// the green of the launcher icon (#1B5E20)
val LightColors = lightColorScheme(
    primary = Color(0xFF2E7D32), onPrimary = Color.White,
    primaryContainer = Color(0xFFB8F0B9), onPrimaryContainer = Color(0xFF002106),
    secondary = Color(0xFF52634F), secondaryContainer = Color(0xFFD5E8CF), onSecondaryContainer = Color(0xFF101F10),
    tertiary = Color(0xFF38656A), tertiaryContainer = Color(0xFFBCEBF0), onTertiaryContainer = Color(0xFF002023),
    // neutral grey-green for information cards (the default is a purple-grey)
    surfaceVariant = Color(0xFFDDE5DA), onSurfaceVariant = Color(0xFF414941),
)

val DarkColors = darkColorScheme(
    primary = Color(0xFF8BD68D), onPrimary = Color(0xFF00390F),
    primaryContainer = Color(0xFF1B5E20), onPrimaryContainer = Color(0xFFA6F2A7),
    secondary = Color(0xFFB9CCB4), secondaryContainer = Color(0xFF3B4B39), onSecondaryContainer = Color(0xFFD5E8CF),
    tertiary = Color(0xFFA0CFD4), tertiaryContainer = Color(0xFF1F4D52), onTertiaryContainer = Color(0xFFBCEBF0),
    surfaceVariant = Color(0xFF414941), onSurfaceVariant = Color(0xFFC1C9BF),
)

/** The warning level of the messages (see [MessageCard]): amber, which the Material scheme has no role for. */
/** The Material type scale with the smallest label raised from 11 to 12 sp: no help text below 12 sp. */
val AppTypography = Typography().let { t ->
    t.copy(labelSmall = t.labelSmall.copy(fontSize = 12.sp, lineHeight = 16.sp))
}

class AmberColors(val container: Color, val onContainer: Color, val accent: Color)

val LightAmber = AmberColors(container = Color(0xFFFFE9B8), onContainer = Color(0xFF3D2A00), accent = Color(0xFF9A5B00))
val DarkAmber = AmberColors(container = Color(0xFF4A3500), onContainer = Color(0xFFFFE0A3), accent = Color(0xFFFFB74D))

/**
 * The colour scheme for an accent [seed]: the hand-made green schemes for the default seed (so nothing changes until the
 * user picks), generated ones ([AccentTheme]) for any other. [black] is the AMOLED variant of the dark scheme.
 */
fun appColorScheme(seed: Int, dark: Boolean, black: Boolean): ColorScheme = when {
    !dark -> if (seed == AccentTheme.DEFAULT_SEED) LightColors else AccentTheme.light(seed)
    seed == AccentTheme.DEFAULT_SEED -> if (black) AccentTheme.toAmoled(DarkColors, seed) else DarkColors
    else -> AccentTheme.dark(seed, black)
}

/** The "all good" green: fixed, whatever the accent (like the amber of [AmberColors]); generic accents follow the scheme. */
typealias SuccessColors = AmberColors

val LightSuccess = AmberColors(container = Color(0xFFB8F0B9), onContainer = Color(0xFF002106), accent = Color(0xFF2E7D32))
val DarkSuccess = AmberColors(container = Color(0xFF1B5E20), onContainer = Color(0xFFA6F2A7), accent = Color(0xFF8BD68D))
