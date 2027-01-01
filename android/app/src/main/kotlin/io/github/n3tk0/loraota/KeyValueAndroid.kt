package io.github.n3tk0.loraota

import android.content.SharedPreferences

/** SharedPreferences as the shared code's [KeyValue]. */
fun SharedPreferences.asKeyValue(): KeyValue = object : KeyValue {
    override fun get(key: String): String? = getString(key, null)
    override fun contains(key: String): Boolean = this@asKeyValue.contains(key)
    override fun put(key: String, value: String, now: Boolean) {
        val e = edit().putString(key, value)
        if (now) e.commit() else e.apply()
    }
    override fun remove(key: String, now: Boolean) {
        val e = edit().remove(key)
        if (now) e.commit() else e.apply()
    }
}
