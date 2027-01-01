package io.github.n3tk0.loraota.tools

import kotlinx.coroutines.runBlocking
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFailsWith
import kotlin.test.assertNull
import kotlin.test.assertSame

class ReturnPathTest {
    private fun frame(pathLen: Int, vararg hops: Int) = ByteArray(148).also { f ->
        f[35] = pathLen.toByte()
        hops.forEachIndexed { i, h -> f[36 + i] = h.toByte() }
    }

    private val direct = ManualRoute(1, emptyList())
    private val oneHop = ManualRoute(1, listOf(byteArrayOf(0x21)))

    @Test
    fun onlyARouteInUseOrLockedIsPutBack() {
        assertNull(ReturnPath.activeRoute(frame(0), null))
        assertSame(direct, ReturnPath.activeRoute(frame(0), direct))
        assertSame(oneHop, ReturnPath.activeRoute(frame(1, 0x21), oneHop))
        // reset since, and a direct path learned: the old route with a hop stays off
        assertNull(ReturnPath.activeRoute(frame(0), oneHop))
        assertNull(ReturnPath.activeRoute(frame(0xFF), direct))
        val locked = oneHop.withLocked(true)
        assertSame(locked, ReturnPath.activeRoute(frame(0), locked))
    }

    private class NotDirect : Exception()

    /** Runs the ask with these answers in turn (true: an answer, false: not direct); what happened, in order. */
    private fun run(answers: List<Boolean>, floodLogin: Boolean, learnedHops: Int? = 0, hops: Int = 0): List<String> = runBlocking {
        val log = ArrayList<String>()
        val left = ArrayDeque(answers)
        try {
            ReturnPath.ask(hops, floodLogin, direct = { it == 0 }, notDirect = { it is NotDirect },
                wait = { log += "wait" }, relearn = { log += "relearn"; learnedHops },
                ask = { log += "ask"; if (!left.removeFirst()) throw NotDirect() })
            log += "ok"
        } catch (e: NotDirect) {
            log += "not direct"
        }
        log
    }

    @Test
    fun aSetPathIsRelearnedAtOnceAndAFloodLoginWaitsFirst() {
        assertEquals(listOf("ask", "ok"), run(listOf(true), floodLogin = false))
        assertEquals(listOf("ask", "relearn", "ask", "ok"), run(listOf(false, true), floodLogin = false))
        assertEquals(listOf("ask", "wait", "ask", "ok"), run(listOf(false, true), floodLogin = true))
        assertEquals(listOf("ask", "wait", "ask", "relearn", "ask", "ok"), run(listOf(false, false, true), floodLogin = true))
        // the path got lost after the new login too: one more wait, then it gives up
        assertEquals(listOf("ask", "relearn", "ask", "wait", "ask", "not direct"), run(listOf(false, false, false), floodLogin = false))
    }

    @Test
    fun aNoOrAPathWithAHopEndsIt() {
        assertEquals(listOf("ask", "relearn", "not direct"), run(listOf(false), floodLogin = false, learnedHops = null))
        assertEquals(listOf("ask", "not direct"), run(listOf(false), floodLogin = true, hops = 1))
        assertEquals(listOf("ask", "relearn", "ask", "not direct"), run(listOf(false, false), floodLogin = false, learnedHops = 2))
    }

    @Test
    fun anotherFailureIsNotRetried() {
        var asked = 0
        assertFailsWith<IllegalStateException> {
            runBlocking {
                ReturnPath.ask(0, true, { true }, { it is NotDirect }, {}, { 0 }) { asked++; error("busy") }
            }
        }
        assertEquals(1, asked)
    }
}
