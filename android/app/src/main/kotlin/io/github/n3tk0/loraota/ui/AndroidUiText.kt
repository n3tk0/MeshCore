package io.github.n3tk0.loraota.ui

import android.annotation.SuppressLint
import android.content.res.Resources
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.remember
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext

/** The shared screens' texts ([UiText]) from this app's resources, in the language of the current configuration. */
private class AndroidUiText(private val res: Resources, private val pkg: String) : UiText {
    private val ids = HashMap<String, Int>()
    override val locale: java.util.Locale get() = res.configuration.locales[0]

    @SuppressLint("DiscouragedApi")   // names come from the shared screens (literals, so the resource shrinker keeps them)
    private fun id(name: String, type: String) = ids.getOrPut("$type/$name") { res.getIdentifier(name, type, pkg) }

    override fun get(name: String, args: Array<out Any?>): String {
        val id = id(name, "string")
        if (id == 0) return name
        return if (args.isEmpty()) res.getString(id) else res.getString(id, *args)
    }

    override fun plural(name: String, count: Int, args: Array<out Any?>): String {
        val id = id(name, "plurals")
        if (id == 0) return name
        return res.getQuantityString(id, count, *args)
    }
}

/** Gives the shared screens below it their texts (around the app's content and in screenshot tests). */
@Composable
fun ProvideUiText(content: @Composable () -> Unit) {
    val ctx = LocalContext.current
    val conf = LocalConfiguration.current
    val text = remember(ctx, conf) { AndroidUiText(ctx.resources, ctx.packageName) }
    CompositionLocalProvider(LocalUiText provides text) { content() }
}
