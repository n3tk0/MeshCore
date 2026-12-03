package io.github.n3tk0.loraota.theme

import androidx.compose.material3.ColorScheme
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.luminance
import io.github.n3tk0.loraota.appColorScheme
import kotlin.random.Random
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertTrue

class AccentThemeTest {
    private fun ratio(a: Color, b: Color): Double {
        val l1 = a.luminance().toDouble()
        val l2 = b.luminance().toDouble()
        return (maxOf(l1, l2) + 0.05) / (minOf(l1, l2) + 0.05)
    }

    // the seeds that are hard for a generator: pure yellow and red, near-white, near-black, grey, and some random ones
    private val seeds = AccentTheme.PRESETS +
        listOf(0xFFFFFF00, 0xFFFF0000, 0xFFFEFEFE, 0xFF010101, 0xFF000000, 0xFFFFFFFF, 0xFF00FF00, 0xFF0000FF, 0xFF00FFFF, 0xFFFF00FF)
            .map { it.toInt() } +
        Random(7).let { r -> List(40) { 0xFF000000.toInt() or r.nextInt(0x1000000) } }

    private fun check(name: String, s: ColorScheme) {
        // onSurfaceVariant: 4.5 is reached by the tones 30/80 (and 90/17 in AMOLED) for every seed in practice
        val pairs = listOf(
            "onSurface/surface" to ratio(s.onSurface, s.surface),
            "onBackground/background" to ratio(s.onBackground, s.background),
            "onPrimary/primary" to ratio(s.onPrimary, s.primary),
            "onPrimaryContainer/primaryContainer" to ratio(s.onPrimaryContainer, s.primaryContainer),
            "onSecondaryContainer/secondaryContainer" to ratio(s.onSecondaryContainer, s.secondaryContainer),
            "onTertiaryContainer/tertiaryContainer" to ratio(s.onTertiaryContainer, s.tertiaryContainer),
            "onSurfaceVariant/surfaceVariant" to ratio(s.onSurfaceVariant, s.surfaceVariant),
            "onSurfaceVariant/surface" to ratio(s.onSurfaceVariant, s.surface),
            "onSurface/surfaceContainerHighest" to ratio(s.onSurface, s.surfaceContainerHighest),
        )
        for ((what, r) in pairs) assertTrue(r >= 4.5, "$name $what contrast $r")
    }

    @Test
    fun everySchemeIsReadable() {
        for (seed in seeds) {
            val hex = AccentTheme.hex(seed)
            check("$hex light", AccentTheme.light(seed))
            check("$hex dark", AccentTheme.dark(seed))
            check("$hex black", AccentTheme.dark(seed, black = true))
            check("$hex app light", appColorScheme(seed, dark = false, black = false))
            check("$hex app dark", appColorScheme(seed, dark = true, black = false))
            check("$hex app black", appColorScheme(seed, dark = true, black = true))
        }
    }

    @Test
    fun blackIsPureBlackWithLiftedCards() {
        for (seed in listOf(AccentTheme.DEFAULT_SEED, 0xFF7E57C2.toInt())) {
            val s = appColorScheme(seed, dark = true, black = true)
            assertEquals(Color.Black, s.background)
            assertEquals(Color.Black, s.surface)
            assertTrue(s.surfaceContainerHighest != Color.Black && s.surfaceContainer != Color.Black)
        }
    }

    @Test
    fun defaultSeedKeepsTheHandMadeGreen() {
        assertEquals(io.github.n3tk0.loraota.LightColors, appColorScheme(AccentTheme.DEFAULT_SEED, false, false))
        assertEquals(io.github.n3tk0.loraota.DarkColors, appColorScheme(AccentTheme.DEFAULT_SEED, true, false))
    }

    @Test
    fun hexRoundTrip() {
        assertEquals(0xFF1E6FD9.toInt(), AccentTheme.parseHex("#1e6fd9"))
        assertEquals(0xFF1E6FD9.toInt(), AccentTheme.parseHex(" 1E6FD9 "))
        assertEquals(null, AccentTheme.parseHex("#12345"))
        assertEquals(null, AccentTheme.parseHex("#GGGGGG"))
        assertEquals(null, AccentTheme.parseHex("-12345"))
        assertEquals(null, AccentTheme.parseHex("+12345"))
        assertEquals(null, AccentTheme.parseHex("#+1E6FD"))
        assertEquals(null, AccentTheme.parseHex("#1E6FD9F"))
        assertEquals("#1E6FD9", AccentTheme.hex(0xFF1E6FD9.toInt()))
    }
}
