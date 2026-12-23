package io.github.n3tk0.loraota.desktop

/** Something that ended while the user may be elsewhere; the window shows it as a tray notification. */
class Notice(val title: String, val text: String, val failed: Boolean)

/** An action that runs this long reports its failure as a notification even when it did not ask for one. */
const val LONG_WORK_MS = 30_000L
