package io.github.n3tk0.loraota.ota

/** Which build env (board and options) a firmware is, when its release entry does not say: from its texts. */
object RunningBoard {
    /**
     * The env in a repeater's INFO ident: firmware from 2026-12 says it after the '|'. Older firmware has the maker's
     * board name there ("Seeed Xiao-nrf52"), which is no env: null. [envs]: the known ones, for the exact spelling.
     */
    fun ofIdent(ident: String, envs: List<String>): String? {
        val board = OtaProtocol.parseIdent(ident).board.substringBefore(' ')
        return if (board.isEmpty()) null else envs.firstOrNull { it.equals(board, ignoreCase = true) }
    }

    /** The env a file name starts with ("<env>-<version>.bin", "<env>.bin"), the longest known one that does. */
    fun ofFileName(name: String, envs: List<String>): String? =
        envs.filter { it.isNotEmpty() && (name.startsWith("$it-", ignoreCase = true) || name.startsWith("$it.", ignoreCase = true)) }.maxByOrNull { it.length }
}
