package io.github.n3tk0.loraota.desktop

import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import io.github.n3tk0.loraota.Txt
import javax.xml.parsers.DocumentBuilderFactory

/**
 * The program's language (Bulgarian or English) and the texts of the Android app that :core reports ([Txt]: OTA
 * errors and states), read from the app's strings.xml files that the build copies in.
 */
object Texts {
    /** Compose state: every text read with [tr] / [txt] on screen is drawn again when it changes. */
    var lang: String by mutableStateOf("bg")

    private val names = ArrayList<String>()
    private val tables = HashMap<String, Map<String, String>>()

    /** Gives every [Txt] id a number and remembers its name (once, at start). */
    fun bind() {
        if (names.isNotEmpty()) return
        for (f in Txt::class.java.declaredFields) {
            if (f.type != Int::class.javaPrimitiveType) continue
            f.isAccessible = true
            names.add(f.name)
            f.setInt(Txt, names.size)   // 0 stays "not set"
        }
    }

    private fun table(lang: String): Map<String, String> = tables.getOrPut(lang) {
        val res = Texts::class.java.getResourceAsStream("/texts/strings-$lang.xml") ?: return@getOrPut emptyMap()
        res.use {
            val doc = DocumentBuilderFactory.newInstance().newDocumentBuilder().parse(it)
            val list = doc.getElementsByTagName("string")
            val out = HashMap<String, String>()
            for (i in 0 until list.length) {
                val e = list.item(i) as org.w3c.dom.Element
                out[e.getAttribute("name")] = unescape(e.textContent)
            }
            // plurals as "name#one" / "name#other" (Bulgarian and English have only these two)
            val plurals = doc.getElementsByTagName("plurals")
            for (i in 0 until plurals.length) {
                val p = plurals.item(i) as org.w3c.dom.Element
                val items = p.getElementsByTagName("item")
                for (j in 0 until items.length) {
                    val e = items.item(j) as org.w3c.dom.Element
                    out[p.getAttribute("name") + "#" + e.getAttribute("quantity")] = unescape(e.textContent)
                }
            }
            out
        }
    }

    /** Android's escapes in strings.xml: \' \" \n \t, surrounding quotes. */
    fun unescape(s: String): String {
        var t = s.trim()
        if (t.length >= 2 && t.startsWith('"') && t.endsWith('"')) t = t.substring(1, t.length - 1)
        val sb = StringBuilder()
        var i = 0
        while (i < t.length) {
            val c = t[i]
            if (c == '\\' && i + 1 < t.length) {
                when (val n = t[i + 1]) {
                    'n' -> sb.append('\n'); 't' -> sb.append('\t')
                    else -> sb.append(n)
                }
                i += 2
            } else { sb.append(c); i++ }
        }
        return sb.toString()
    }

    /** An app string by name in the current language (English when Bulgarian lacks it), with Android's %1$s args. */
    fun app(name: String, vararg args: Any): String {
        val s = table(lang)[name] ?: table("en")[name] ?: table("bg")[name] ?: name
        return if (args.isEmpty()) s else runCatching { String.format(s, *args) }.getOrDefault(s)
    }

    /** An app plural by name: "one" for 1, else "other". */
    fun plural(name: String, count: Int, vararg args: Any?): String {
        val key = name + "#" + if (count == 1) "one" else "other"
        val s = table(lang)[key] ?: table(lang)["$name#other"] ?: table("en")[key] ?: name
        return if (args.isEmpty()) s else runCatching { String.format(s, *args) }.getOrDefault(s)
    }

    /** The shared screens' texts (:ui): the same app strings. Reads [lang], so a language switch redraws them. */
    val ui = object : io.github.n3tk0.loraota.ui.UiText {
        override fun get(name: String, args: Array<out Any?>): String {
            val s = table(lang)[name] ?: table("en")[name] ?: table("bg")[name] ?: name
            return if (args.isEmpty()) s else runCatching { String.format(s, *args) }.getOrDefault(s)
        }
        override fun plural(name: String, count: Int, args: Array<out Any?>) = Texts.plural(name, count, *args)
        override val locale: java.util.Locale get() = java.util.Locale.forLanguageTag(lang)
    }

    /** A [Txt] id from :core as text. */
    fun txt(id: Int, args: List<Any> = emptyList()): String {
        val name = names.getOrNull(id - 1) ?: return "#$id"
        return app(name, *args.toTypedArray())
    }
}

/** A text of this program: Bulgarian or English. */
fun tr(bg: String, en: String): String = if (Texts.lang == "bg") bg else en
