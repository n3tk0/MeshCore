package io.github.n3tk0.loraota.theme

import androidx.compose.material3.ColorScheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.ui.graphics.Color
import io.github.n3tk0.loraota.theme.mcu.Hct
import io.github.n3tk0.loraota.theme.mcu.TonalPalette

/**
 * A whole Material 3 colour scheme generated from one seed colour, like Android 12+ colours from the wallpaper:
 * the tonal palettes are made in HCT (Google's material-color-utilities, vendored in [io.github.n3tk0.loraota.theme.mcu])
 * and the roles take fixed tones of them as in the Material 3 baseline (same recipe as the "TonalSpot" scheme),
 * so the contrast of every on-colour is guaranteed by the tones (for example onPrimary is tone 100 on tone 40).
 */
object AccentTheme {
    /** The seed of today's look (the green of the launcher icon); with it the hand-made LightColors/DarkColors are used. */
    const val DEFAULT_SEED: Int = 0xFF2E7D32.toInt()

    /** The preset accent colours: name resource-independent ids are in the UI; no red and no amber on purpose. */
    val PRESETS: List<Int> = listOf(
        DEFAULT_SEED,
        0xFF1E6FD9.toInt(), // blue
        0xFF00897B.toInt(), // teal
        0xFF3F51B5.toInt(), // indigo
        0xFF7E57C2.toInt(), // purple
        0xFFD6578F.toInt(), // pink
        0xFF795548.toInt(), // brown
        0xFF607D8B.toInt(), // grey
    )

    private class Palettes(seed: Int) {
        val hct: Hct = Hct.fromInt(seed)
        val primary: TonalPalette = TonalPalette.fromHueAndChroma(hct.hue, hct.chroma)
        val secondary: TonalPalette = TonalPalette.fromHueAndChroma(hct.hue, 16.0)
        val tertiary: TonalPalette = TonalPalette.fromHueAndChroma((hct.hue + 60.0) % 360.0, 24.0)
        val neutral: TonalPalette = TonalPalette.fromHueAndChroma(hct.hue, 4.0)
        val neutralVariant: TonalPalette = TonalPalette.fromHueAndChroma(hct.hue, 8.0)
    }

    private fun TonalPalette.c(tone: Int) = Color(tone(tone))

    /** The light scheme for [seed]. */
    fun light(seed: Int): ColorScheme {
        val p = Palettes(seed)
        return lightColorScheme(
            primary = p.primary.c(40), onPrimary = p.primary.c(100),
            primaryContainer = p.primary.c(90), onPrimaryContainer = p.primary.c(10),
            inversePrimary = p.primary.c(80),
            secondary = p.secondary.c(40), onSecondary = p.secondary.c(100),
            secondaryContainer = p.secondary.c(90), onSecondaryContainer = p.secondary.c(10),
            tertiary = p.tertiary.c(40), onTertiary = p.tertiary.c(100),
            tertiaryContainer = p.tertiary.c(90), onTertiaryContainer = p.tertiary.c(10),
            background = p.neutral.c(98), onBackground = p.neutral.c(10),
            surface = p.neutral.c(98), onSurface = p.neutral.c(10),
            surfaceVariant = p.neutralVariant.c(90), onSurfaceVariant = p.neutralVariant.c(30),
            surfaceTint = p.primary.c(40),
            inverseSurface = p.neutral.c(20), inverseOnSurface = p.neutral.c(95),
            outline = p.neutralVariant.c(50), outlineVariant = p.neutralVariant.c(80),
            scrim = Color.Black,
            surfaceBright = p.neutral.c(98), surfaceDim = p.neutral.c(87),
            surfaceContainerLowest = p.neutral.c(100), surfaceContainerLow = p.neutral.c(96),
            surfaceContainer = p.neutral.c(94), surfaceContainerHigh = p.neutral.c(92),
            surfaceContainerHighest = p.neutral.c(90),
        )
    }

    /** The dark scheme for [seed]; with [black] the background and surface are pure black (AMOLED) and the containers lifted a little. */
    fun dark(seed: Int, black: Boolean = false): ColorScheme {
        val p = Palettes(seed)
        val base = darkColorScheme(
            primary = p.primary.c(80), onPrimary = p.primary.c(20),
            primaryContainer = p.primary.c(30), onPrimaryContainer = p.primary.c(90),
            inversePrimary = p.primary.c(40),
            secondary = p.secondary.c(80), onSecondary = p.secondary.c(20),
            secondaryContainer = p.secondary.c(30), onSecondaryContainer = p.secondary.c(90),
            tertiary = p.tertiary.c(80), onTertiary = p.tertiary.c(20),
            tertiaryContainer = p.tertiary.c(30), onTertiaryContainer = p.tertiary.c(90),
            background = p.neutral.c(6), onBackground = p.neutral.c(90),
            surface = p.neutral.c(6), onSurface = p.neutral.c(90),
            surfaceVariant = p.neutralVariant.c(30), onSurfaceVariant = p.neutralVariant.c(80),
            surfaceTint = p.primary.c(80),
            inverseSurface = p.neutral.c(90), inverseOnSurface = p.neutral.c(20),
            outline = p.neutralVariant.c(60), outlineVariant = p.neutralVariant.c(30),
            scrim = Color.Black,
            surfaceBright = p.neutral.c(24), surfaceDim = p.neutral.c(6),
            surfaceContainerLowest = p.neutral.c(4), surfaceContainerLow = p.neutral.c(10),
            surfaceContainer = p.neutral.c(12), surfaceContainerHigh = p.neutral.c(17),
            surfaceContainerHighest = p.neutral.c(22),
        )
        return if (black) base.amoled(p) else base
    }

    /** Pure black background and surface; the cards (containers) one step lighter so they stay visible. */
    fun toAmoled(scheme: ColorScheme, seed: Int): ColorScheme = scheme.amoled(Palettes(seed))

    private fun ColorScheme.amoled(p: Palettes) = copy(
        background = Color.Black, surface = Color.Black, surfaceDim = Color.Black,
        surfaceContainerLowest = Color.Black,
        surfaceContainerLow = p.neutral.c(6), surfaceContainer = p.neutral.c(10),
        surfaceContainerHigh = p.neutral.c(12), surfaceContainerHighest = p.neutral.c(17),
        surfaceVariant = p.neutralVariant.c(17),
    )

    /** A plain readable name is looked up by the UI; this is the colour as "#RRGGBB". */
    fun hex(argb: Int): String = "#%06X".format(argb and 0xFFFFFF)

    /** Parses "#RRGGBB" / "RRGGBB" (any case) to an opaque ARGB int, or null. */
    fun parseHex(text: String): Int? {
        val t = text.trim().removePrefix("#")
        if (t.length != 6 || !t.all { it in '0'..'9' || it in 'a'..'f' || it in 'A'..'F' }) return null
        return (0xFF000000L or t.toLong(16)).toInt()
    }
}
