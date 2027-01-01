package io.github.n3tk0.loraota.tools

/**
 * LoRa OTA goes only to a repeater that answers us with no hop, and that is its own path to us, not the one the app shows.
 * What to do when a repeater with a direct path says it is not direct.
 */
object ReturnPath {
    /** The companion sends its path again 3 s after an answer that came by flood. */
    const val RESEND_WAIT_MS = 5000L

    /**
     * The route set by hand that a flood login must put back: one that is locked or was in use ([before]: the contact
     * frame at the time). A saved route the user has reset since is only remembered, so it stays off; null: none.
     */
    fun activeRoute(before: ByteArray, saved: ManualRoute?): ManualRoute? =
        saved?.takeIf { it.locked || !ManualRoutes.differs(before, it) }

    /**
     * [ask] with [target]; while it fails as [notDirect] and the path to the target is [direct]: first a wait and another
     * try when the last login was by flood ([floodLogin]: only the companion's path may have got lost), then [relearn]
     * (asks the user; null: no) and the same again with what it learned.
     */
    suspend fun <C : Any, I> ask(
        target: C,
        floodLogin: Boolean,
        direct: (C) -> Boolean,
        notDirect: (Exception) -> Boolean,
        wait: suspend (Long) -> Unit,
        relearn: suspend (C) -> C?,
        ask: suspend (C) -> I,
    ): I {
        suspend fun afterFlood(c: C): I = try {
            ask(c)
        } catch (e: Exception) {
            if (!notDirect(e) || !direct(c)) throw e
            wait(RESEND_WAIT_MS)
            ask(c)
        }
        return try {
            if (floodLogin) afterFlood(target) else ask(target)
        } catch (e: Exception) {
            if (!notDirect(e) || !direct(target)) throw e
            afterFlood(relearn(target) ?: throw e)
        }
    }
}
