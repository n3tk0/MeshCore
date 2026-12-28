package io.github.n3tk0.loraota.tools

import java.io.File
import java.io.IOException
import java.io.InputStream
import java.io.RandomAccessFile
import java.net.HttpURLConnection
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Socket
import java.net.URL
import java.net.URLEncoder
import org.json.JSONObject

/** Downloads over HTTPS; [stop] ends the one that is waiting, whichever thread it is in. */
class Web {
    @Volatile private var stopped = false
    @Volatile private var open: HttpURLConnection? = null

    fun stop() {
        stopped = true
        runCatching { open?.disconnect() }
    }

    /** [range]: first and last byte. Returns the address that answered and its bytes, at most [most] of them. */
    fun get(url: String, range: LongRange?, most: Int): Pair<String, ByteArray> {
        var at = url
        repeat(6) {
            if (stopped) throw IOException("stopped")
            if (URL(at).protocol != "https") throw IOException("not https")
            val c = URL(at).openConnection() as HttpURLConnection
            open = c
            try {
                if (stopped) throw IOException("stopped")
                c.instanceFollowRedirects = false
                c.connectTimeout = 15_000
                c.readTimeout = 30_000
                c.setRequestProperty("User-Agent", "LoraOta")
                c.setRequestProperty("Accept-Encoding", "identity")
                if (range != null) c.setRequestProperty("Range", "bytes=${range.first}-${range.last}")
                val code = c.responseCode
                if (code in 300..399) {
                    at = URL(URL(at), c.getHeaderField("Location") ?: throw IOException("redirect")).toString()
                    return@repeat
                }
                if (code != if (range != null) 206 else 200) throw IOException("HTTP $code")
                val out = java.io.ByteArrayOutputStream()
                val b = ByteArray(16 * 1024)
                c.inputStream.use { s ->
                    while (out.size() < most) {
                        val n = s.read(b, 0, minOf(b.size, most - out.size()))
                        if (n < 0) break
                        out.write(b, 0, n)
                    }
                }
                return at to out.toByteArray()
            } finally {
                open = null
                c.disconnect()
            }
        }
        throw IOException("too many redirects")
    }

    /** Waits before another try. */
    fun rest(ms: Long) {
        if (stopped) throw IOException("stopped")
        Thread.sleep(ms)
    }
}

/** Pieces of a file over HTTPS, by Range; the address GitHub sends us on to is asked for again when it gets old. */
class WebPieces(private val web: Web, private val url: String) : PieceSource {
    private var direct: String? = null

    override fun read(from: Long, n: Int): ByteArray {
        for (i in 1..TRIES) {
            try {
                val (at, b) = web.get(direct ?: url, from until from + n, n)
                if (b.size != n) throw IOException("cut")
                direct = at
                return b
            } catch (e: IOException) {
                direct = null
                if (i == TRIES) throw e
                web.rest(500L * i)
            }
        }
        throw IOException("no tries")
    }

    private companion object { const val TRIES = 4 }
}

/**
 * Files into a Wio Tracker L2 Pro over Wi-Fi, as the page it serves for browsers does it (l2pro-firmware/core/Web.cpp):
 * GET /state tells how much of the file is there, PUT /file adds a piece, the header X-Code is the code on its screen.
 * A plain socket: the device has no certificate, and its address differs from one network to another.
 */
class L2Files(private val address: String, private val code: String, private val pause: Long = 1500, private val socket: () -> Socket = { Socket() }) {
    /** The code is wrong; [shut]: too many times. */
    class WrongCode(val shut: Boolean) : IOException("wrong code")
    /** Its own words why it does not take the file. */
    class Refused(why: String) : IOException(why)
    private class Stuck : IOException("it stands still")

    companion object {
        const val OWN_ADDRESS = "192.168.4.1"
        private const val PIECE = 512 * 1024
        private const val TRIES = 5
        private const val MOST = 20_000
        private val LENGTH = Regex("\\r\\nContent-Length: *(\\d{1,9})", RegexOption.IGNORE_CASE)

        /** Is [address] in the network of [own], whose first [bits] bits are common to all in it? */
        fun together(own: ByteArray, bits: Int, address: String): Boolean {
            if (own.size != 4 || !local(address)) return false
            val to = address.trim().split('.').map { it.toInt() }
            return (0 until bits.coerceIn(0, 32)).all { (own[it / 8].toInt() xor to[it / 8]) shr (7 - it % 8) and 1 == 0 }
        }

        /** Only an address inside a local network, written as numbers. */
        fun local(a: String): Boolean {
            val p = a.trim().split('.').map { if (it.length in 1..3 && it.all(Char::isDigit)) it.toInt() else -1 }
            if (p.size != 4 || p.any { it !in 0..255 }) return false
            return p[0] == 10 || (p[0] == 172 && p[1] in 16..31) || (p[0] == 192 && p[1] == 168)
        }
    }

    @Volatile private var stopped = false
    @Volatile private var open: Socket? = null

    /** From another thread: ends what is waiting. */
    fun stop() {
        stopped = true
        runCatching { open?.close() }
    }

    private fun ask(method: String, path: String, body: ByteArray?): JSONObject {
        val numbers = address.trim().split('.').map { it.toInt().toByte() }.toByteArray()
        socket().use { s ->
            open = s
            if (stopped) throw IOException("stopped")
            s.connect(InetSocketAddress(InetAddress.getByAddress(numbers), 80), 8_000)
            s.soTimeout = 30_000
            val o = s.getOutputStream()
            o.write("$method $path HTTP/1.1\r\nHost: ${address.trim()}\r\nX-Code: $code\r\nContent-Length: ${body?.size ?: 0}\r\nConnection: close\r\n\r\n".toByteArray(Charsets.US_ASCII))
            if (body != null) o.write(body)
            o.flush()
            val (st, text) = answer(s.getInputStream())
            if (st == 403 || st == 423) throw WrongCode(st == 423)
            if (st != 200) throw IOException("HTTP $st")
            return runCatching { JSONObject(text) }.getOrElse { throw IOException("answer") }
        }
    }

    private fun answer(i: InputStream): Pair<Int, String> {
        val all = java.io.ByteArrayOutputStream()
        val b = ByteArray(4096)
        var end = MOST                                       // with a length there is no need to wait until it hangs up
        while (all.size() < end) {
            val n = i.read(b)
            if (n < 0) break
            all.write(b, 0, n)
            if (end == MOST) {
                val t = all.toString("ISO-8859-1")
                val head = t.indexOf("\r\n\r\n")
                if (head >= 0) LENGTH.find(t.substring(0, head))?.let { end = minOf(head + 4L + it.groupValues[1].toLong(), MOST - 1L).toInt() }
            }
        }
        val t = all.toString("UTF-8")
        val status = t.substringBefore("\r\n").split(' ').getOrNull(1)?.toIntOrNull() ?: throw IOException("no answer")
        return status to t.substringAfter("\r\n\r\n", "")
    }

    /** Sends [f] as [name], from where it broke off the last time; [step] hears the bytes that are there and may throw to stop. */
    fun send(f: File, name: String, step: (Long) -> Unit) {
        val q = "name=" + URLEncoder.encode(name, "UTF-8").replace("+", "%20") + "&size=${f.length()}&stamp=${f.lastModified() / 1000}"
        var at = -1L
        var best = -1L                  // only new bytes count as progress: asking how much is there always works
        var failed = 0
        RandomAccessFile(f, "r").use { r ->
            while (true) {
                try {
                    val j = if (at < 0) ask("GET", "/state?$q", null) else {
                        r.seek(at)
                        val b = ByteArray(minOf(PIECE.toLong(), f.length() - at).toInt())
                        r.readFully(b)
                        ask("PUT", "/file?$q&at=$at", b)
                    }
                    if (j.has("no")) throw Refused(j.getString("no"))
                    val have = j.getLong("have")
                    if (have !in 0..f.length()) throw IOException("answer")
                    if (at in 0 until f.length() && have <= at && ++failed > TRIES) throw Stuck()
                    if (have > best) {
                        if (best >= 0) failed = 0
                        best = have
                    }
                    at = have
                    step(at)
                    if (at >= f.length()) return
                } catch (e: Refused) {
                    throw e
                } catch (e: WrongCode) {
                    throw e
                } catch (e: Stuck) {
                    throw e
                } catch (e: IOException) {
                    if (stopped || ++failed > TRIES) throw e
                    step(maxOf(at, 0))
                    at = -1
                    Thread.sleep(pause)
                }
            }
        }
    }
}
