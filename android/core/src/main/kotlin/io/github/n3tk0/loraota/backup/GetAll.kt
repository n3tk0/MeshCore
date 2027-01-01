package io.github.n3tk0.loraota.backup

/**
 * The replies of a repeater's `get all <page>` and `get cfghash` (our firmware from 2026-12-30, see
 * examples/simple_repeater/MyMesh.cpp, MyMesh::getAll):
 * `> <page>/<pages> <hash> key=value\nkey=value...`; a value's '\' and newline come as "\\" and "\n"; "key" alone: the
 * firmware has no such setting; "key!": too long for a page (ask `get key`).
 */
object GetAll {
    class Page(val page: Int, val pages: Int, val hash: String, val values: Map<String, String>,
               val unsupported: Set<String>, val tooLong: Set<String>)

    class Result(val hash: String, val values: Map<String, String>, val unsupported: Set<String>, val tooLong: Set<String>)

    private val HEAD = Regex("^> (\\d{1,3})/(\\d{1,3}) ([0-9a-f]{8})(?: (.*))?$", RegexOption.DOT_MATCHES_ALL)
    private val HASH = Regex("^> ([0-9a-f]{8})\\s*$")
    private val KEY = Regex("^[a-z0-9._]+$")

    /** `get cfghash`'s reply: the hash, or null for anything else (older firmware: "unknown config: cfghash"). */
    fun parseHash(reply: String): String? = HASH.find(reply.trim())?.groupValues?.get(1)

    /** One page, or null when the reply is not one (older firmware, an error). */
    fun parsePage(reply: String): Page? {
        val m = HEAD.find(reply.trimEnd('\u0000')) ?: return null
        val page = m.groupValues[1].toInt()
        val pages = m.groupValues[2].toInt()
        if (page < 1 || pages < 1 || page > pages) return null
        val values = LinkedHashMap<String, String>()
        val unsupported = HashSet<String>()
        val tooLong = HashSet<String>()
        val body = m.groupValues[4]
        if (body.isEmpty()) return null   // a page always has a setting: a cut reply
        for (item in body.split('\n')) {
            val eq = item.indexOf('=')
            when {
                eq > 0 -> {
                    val k = item.substring(0, eq)
                    if (!KEY.matches(k)) return null
                    values[k] = unescape(item.substring(eq + 1))
                }
                item.endsWith('!') && KEY.matches(item.dropLast(1)) -> tooLong.add(item.dropLast(1))
                KEY.matches(item) -> unsupported.add(item)
                else -> return null
            }
        }
        return Page(page, pages, m.groupValues[3], values, unsupported, tooLong)
    }

    /** All pages of one read (same hash, 1..pages in order) as one. */
    fun merge(pages: List<Page>): Result {
        val values = LinkedHashMap<String, String>()
        val unsupported = HashSet<String>()
        val tooLong = HashSet<String>()
        for (p in pages) {
            values.putAll(p.values)
            unsupported.addAll(p.unsupported)
            tooLong.addAll(p.tooLong)
        }
        return Result(pages.first().hash, values, unsupported, tooLong)
    }

    fun unescape(s: String): String {
        if ('\\' !in s) return s
        val b = StringBuilder(s.length)
        var i = 0
        while (i < s.length) {
            val ch = s[i]
            if (ch == '\\' && i + 1 < s.length) {
                when (s[i + 1]) {
                    'n' -> { b.append('\n'); i += 2; continue }
                    '\\' -> { b.append('\\'); i += 2; continue }
                }
            }
            b.append(ch)
            i++
        }
        return b.toString()
    }
}
