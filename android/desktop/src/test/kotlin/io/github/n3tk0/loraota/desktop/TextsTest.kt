package io.github.n3tk0.loraota.desktop

import io.github.n3tk0.loraota.Txt
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotEquals
import kotlin.test.assertTrue

class TextsTest {
    @Test
    fun everyCoreTextHasAnIdAndBothLanguages() {
        Texts.bind()
        val ids = Txt::class.java.declaredFields.filter { it.type == Int::class.javaPrimitiveType }.map { it.getInt(null) }
        assertTrue(ids.isNotEmpty())
        assertEquals(ids.size, ids.toSet().size)
        assertFalse(0 in ids)
        for (lang in listOf("bg", "en")) {
            Texts.lang = lang
            for (id in ids) {
                val s = Texts.txt(id)
                assertFalse(s.startsWith("#"), "id $id")
                assertNotEquals(Txt::class.java.declaredFields.first { it.type == Int::class.javaPrimitiveType && it.getInt(null) == id }.name, s, "$lang text missing")
            }
        }
        Texts.lang = "bg"
    }

    @Test
    fun androidEscapes() {
        assertEquals("it's \"x\"\nnext", Texts.unescape("it\\'s \\\"x\\\"\\nnext"))
        assertEquals("quoted  ", Texts.unescape("\"quoted  \""))
    }
}
