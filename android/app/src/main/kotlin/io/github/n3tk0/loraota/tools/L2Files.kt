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

/** Pieces of a file over HTTPS, by Range; the address GitHub sends us on to is asked for again when it gets old. */
class WebPieces(private val url: String) : PieceSource {
    private var direct: String? = null

    override fun read(from: Long, n: Int): ByteArray {
        var last: IOException? = null
        for (i in 0 until 4) {
            try {
                return once(from, n)
            } catch (e: IOException) {
                last = e
                direct = null
                Thread.sleep(500L * (i + 1))
            }
        }
        throw last!!
    }

    private fun once(from: Long, n: Int): ByteArray {
        var at = direct ?: url
        repeat(6) {
            val c = URL(at).openConnection() as HttpURLConnection
            c.instanceFollowRedirects = false
            c.connectTimeout = 15_000
            c.readTimeout = 30_000
            c.setRequestProperty("User-Agent", "LoraOta")
            c.setRequestProperty("Accept-Encoding", "identity")
            c.setRequestProperty("Range", "bytes=$from-${from + n - 1}")
            val code = c.responseCode
            if (code in 300..399) {
                val next = URL(URL(at), c.getHeaderField("Location") ?: throw IOException("redirect"))
                c.disconnect()
                if (next.protocol != "https") throw IOException("redirect to ${next.protocol}")
                at = next.toString()
                return@repeat
            }
            if (code != 206) {
                c.disconnect()
                throw IOException("HTTP $code")
            }
            direct = at
            val out = ByteArray(n)
            c.inputStream.use { s ->
                var k = 0
                while (k < n) {
                    val m = s.read(out, k, n - k)
                    if (m < 0) throw IOException("cut")
                    k += m
                }
            }
            return out
        }
        throw IOException("too many redirects")
    }
}

/**
 * Files into a Wio Tracker L2 Pro over Wi-Fi, as the page it serves for browsers does it (l2pro-firmware/core/Web.cpp):
 * GET /state tells how much of the file is there, PUT /file adds a piece, the header X-Code is the code on its screen.
 * A plain socket: the device has no certificate, and its address differs from one network to another.
 */
class L2Files(private val address: String, private val code: String, private val socket: () -> Socket = { Socket() }) {
    /** The code is wrong; [shut]: too many times. */
    class WrongCode(val shut: Boolean) : IOException("wrong code")
    /** Its own words why it does not take the file. */
    class Refused(why: String) : IOException(why)

    companion object {
        const val OWN_ADDRESS = "192.168.4.1"
        private const val PIECE = 512 * 1024

        /** Only an address inside a local network, written as numbers. */
        fun local(a: String): Boolean {
            val p = a.trim().split('.').map { if (it.length in 1..3 && it.all(Char::isDigit)) it.toInt() else -1 }
            if (p.size != 4 || p.any { it !in 0..255 }) return false
            return p[0] == 10 || (p[0] == 172 && p[1] in 16..31) || (p[0] == 192 && p[1] == 168)
        }
    }

    private fun ask(method: String, path: String, body: ByteArray?): JSONObject {
        val numbers = address.trim().split('.').map { it.toInt().toByte() }.toByteArray()
        socket().use { s ->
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
        while (all.size() < 20_000) {
            val n = i.read(b)
            if (n < 0) break
            all.write(b, 0, n)
        }
        val t = all.toString("UTF-8")
        val status = t.substringBefore("\r\n").split(' ').getOrNull(1)?.toIntOrNull() ?: throw IOException("no answer")
        return status to t.substringAfter("\r\n\r\n", "")
    }

    /** Sends [f] as [name], from where it broke off the last time; [step] hears the bytes that are there and may throw to stop. */
    fun send(f: File, name: String, step: (Long) -> Unit) {
        val q = "name=" + URLEncoder.encode(name, "UTF-8").replace("+", "%20") + "&size=${f.length()}&stamp=${f.lastModified() / 1000}"
        var at = -1L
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
                    if (have > at) failed = 0 else if (++failed > 5) throw IOException("it stands still")
                    at = have
                    step(at)
                    if (at >= f.length()) return
                } catch (e: Refused) {
                    throw e
                } catch (e: WrongCode) {
                    throw e
                } catch (e: IOException) {
                    if (++failed > 5) throw e
                    step(maxOf(at, 0))
                    at = -1
                    Thread.sleep(1500)
                }
            }
        }
    }
}
