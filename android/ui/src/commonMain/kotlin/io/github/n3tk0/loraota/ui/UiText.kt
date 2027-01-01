package io.github.n3tk0.loraota.ui

import androidx.compose.runtime.Composable
import androidx.compose.runtime.staticCompositionLocalOf

/**
 * The texts of the shared screens: the Android app's strings.xml, by resource name (one place for both). The app
 * provides its resources (in the language the user picked), the Windows program its copy of the same files.
 */
interface UiText {
    fun get(name: String, args: Array<out Any?>): String
    fun plural(name: String, count: Int, args: Array<out Any?>): String
    /** The language of the texts (dates in charts and lists). */
    val locale: java.util.Locale get() = java.util.Locale.getDefault()
}

val LocalUiText = staticCompositionLocalOf<UiText> {
    object : UiText {
        override fun get(name: String, args: Array<out Any?>) = name
        override fun plural(name: String, count: Int, args: Array<out Any?>) = name
    }
}

/** A text of the app's strings.xml by its name. */
@Composable
fun str(name: String, vararg args: Any?): String = LocalUiText.current.get(name, args)

/** A plural of the app's strings.xml by its name. */
@Composable
fun plural(name: String, count: Int, vararg args: Any?): String = LocalUiText.current.plural(name, count, args)
