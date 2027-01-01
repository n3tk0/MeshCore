package io.github.n3tk0.loraota

/**
 * A small text store by key: SharedPreferences on Android (see asKeyValue() in the app), a file on Windows.
 * [put] / [remove] with now = true are on disk when they return; otherwise they may be written a little later.
 */
interface KeyValue {
    fun get(key: String): String?
    fun contains(key: String): Boolean = get(key) != null
    fun put(key: String, value: String, now: Boolean = false)
    fun remove(key: String, now: Boolean = false)
}
