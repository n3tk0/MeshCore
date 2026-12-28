package io.github.n3tk0.loraota.tools

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Test
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.RandomAccessFile
import java.net.InetAddress
import java.net.ServerSocket
import java.net.Socket
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.concurrent.thread

class MapAreaTest {
    private class Mem(val b: ByteArray) : PieceSource {
        var asked = 0L
        override fun read(from: Long, n: Int): ByteArray { asked += n; return b.copyOfRange(from.toInt(), from.toInt() + n) }
    }

    private fun num(vararg v: Int): ByteArray = ByteBuffer.allocate(v.size * 4).order(ByteOrder.LITTLE_ENDIAN).also { b -> v.forEach { b.putInt(it) } }.array()
    private fun at(b: ByteArray, o: Int) = ByteBuffer.wrap(b).order(ByteOrder.LITTLE_ENDIAN).getInt(o)
    private fun tile(x: Int, y: Int) = if ((x + y) % 5 == 0) ByteArray(0) else ByteArray(20_000 + x * 7) { (x * 31 + y * 17 + it).toByte() }
    private fun word(k: String, ofs: Int) = byteArrayOf(k.toByteArray().size.toByte()) + k.toByteArray() + num(ofs)

    // zoom 14 around Vitosha: 20 x 20 tiles
    private val tx = 9240
    private val ty = 6040
    private val names = listOf(Triple("вътре", tx + 10, ty + 10), Triple("вън", tx + 1, ty + 1), Triple("също вътре", tx + 11, ty + 9))

    private fun map(): ByteArray {
        val o = ByteArrayOutputStream()
        o.write(ByteArray(1024))
        val index = ArrayList<Int>()
        for (y in 0 until 20) for (x in 0 until 20) { index.add(o.size()); o.write(tile(x, y)) }
        index.add(o.size())
        val at = o.size()
        index.forEach { o.write(num(it)) }
        val recs = names.map { (n, x, y) ->
            val a = o.size()
            val b = n.toByteArray()
            o.write(byteArrayOf(3, 1)); o.write(num(x * 4096 + 2000, y * 4096 + 2000)); o.write(byteArrayOf(0, 1, b.size.toByte())); o.write(b); o.write(byteArrayOf(2, 'a'.code.toByte(), 'b'.code.toByte()))
            a
        }
        while (o.size() % 512 != 0) o.write(0)
        val find = o.size()
        o.write((word("вън", recs[1]) + word("вътре", recs[0])).copyOf(2048))
        o.write((word("вътре", recs[2]) + word("също", recs[2])).copyOf(2048))
        val b = o.toByteArray()
        val head = "L2MAP1\u0000\u0000".toByteArray() + num(20261216, 2) + "MAP ".toByteArray() + num(14, tx, ty, 20, 20, at, 0) + "FIND".toByteArray() + num(2048, 2, 4, 0, 0, find, 0)
        head.copyInto(b)
        return b
    }

    @Test fun onlyWhatIsInsideComes() {
        val b = map()
        // the middle of tile 10, 10
        val lon = ((tx + 10.5) / 16384 - .5) * 360
        val lat = Math.toDegrees(Math.atan(Math.sinh(Math.PI * (1 - 2 * (ty + 10.5) / 16384))))
        val f = File.createTempFile("area", ".l2m")
        val src = Mem(b)
        assertTrue(MapArea.cutMap(src, b.size.toLong(), GeoBox.around(lat, lon, 5.0), f))
        assertTrue(src.asked < b.size / 2)
        val c = f.readBytes()
        assertEquals(20261216, at(c, 8))
        assertEquals(tx, at(c, 24))                     // the grid stays: the roads name tiles by number
        val index = at(c, 40)
        var some = 0
        for (y in 0 until 20) for (x in 0 until 20) {
            val got = c.copyOfRange(at(c, index + (y * 20 + x) * 4), at(c, index + (y * 20 + x) * 4 + 4))
            if (x in 9..11 && y in 9..11) { assertArrayEquals(tile(x, y), got); some += got.size } else if (x !in 8..12 || y !in 8..12) assertEquals(0, got.size)
        }
        assertTrue(some > 0)
        val find = at(c, 72)
        assertEquals(0, find % 512)
        assertEquals(1, at(c, 56))
        assertEquals(3, at(c, 60))
        // the words that are left point to their names
        var i = find
        val left = ArrayList<Pair<String, String>>()
        while (c[i].toInt() != 0) {
            val n = c[i].toInt()
            val r = at(c, i + 1 + n)
            left.add(String(c, i + 1, n) to String(c, r + 13, c[r + 12].toInt()))
            i += n + 5
        }
        assertEquals(listOf("вътре" to "вътре", "вътре" to "също вътре", "също" to "също вътре"), left)
        assertFalse(MapArea.cutMap(src, b.size.toLong(), GeoBox.around(10.0, 10.0, 5.0), f))
        // what was cut can be cut again
        val again = File.createTempFile("area", ".l2m")
        assertTrue(MapArea.cutMap(Mem(c), c.size.toLong(), GeoBox.around(lat, lon, 5.0), again))
        assertArrayEquals(c, again.readBytes())
        f.delete()
        again.delete()
    }

    @Test fun somethingElseIsNotAMap() {
        val f = File.createTempFile("area", ".x")
        val box = GeoBox.around(42.0, 23.0, 5.0)
        try { MapArea.cutMap(Mem(ByteArray(5000)), 5000, box, f); fail() } catch (_: MapArea.NotAMap) { }
        try { MapArea.cutHeights(Mem(ByteArray(5000)), 5000, box, f); fail() } catch (_: MapArea.NotAMap) { }
        f.delete()
    }

    @Test fun outsideOnlyTheHeadComes() {
        val f = File.createTempFile("area", ".x")
        val src = Mem(map())
        assertFalse(MapArea.cutMap(src, src.b.size.toLong(), GeoBox.around(10.0, 10.0, 5.0), f))
        assertEquals(1024L, src.asked)
        f.delete()
    }

    @Test fun heights() {
        val cols = 6
        val rows = 5
        val o = ByteArrayOutputStream()
        val index = ArrayList<Int>()
        val body = ByteArrayOutputStream()
        fun block(r: Int, c: Int) = ByteArray(40 + r * 10 + c) { (r * 16 + c).toByte() }
        for (r in 0 until rows) for (c in 0 until cols) if (r == 2 && c == 2) index.add(0) else { index.add(32 + cols * rows * 4 + body.size()); body.write(block(r, c)) }
        o.write("L2H1".toByteArray()); o.write(num(43_000_000, 23_000_000, 1000, cols, rows, 0, 0)); index.forEach { o.write(num(it)) }; o.write(body.toByteArray())
        val b = o.toByteArray()
        val f = File.createTempFile("area", ".l2h")
        // a block is 0.032 degrees
        assertTrue(MapArea.cutHeights(Mem(b), b.size.toLong(), GeoBox(42.905, 23.04, 42.95, 23.09), f))
        val c = f.readBytes()
        assertEquals(43_000_000 - 32_000, at(c, 4))
        assertEquals(23_000_000 + 32_000, at(c, 8))
        assertEquals(2, at(c, 16))
        assertEquals(2, at(c, 20))
        val o0 = at(c, 32)
        assertArrayEquals(block(1, 1), c.copyOfRange(o0, o0 + block(1, 1).size))
        assertEquals(0, at(c, 32 + 3 * 4))
        assertFalse(MapArea.cutHeights(Mem(b), b.size.toLong(), GeoBox(50.0, 23.04, 50.1, 23.09), f))
        f.delete()
    }

    /** A device that loses the connection once and has some of the file already. */
    @Test fun itGoesOnFromWhereItBroke() {
        val f = File.createTempFile("area", ".l2m")
        val data = ByteArray(1_300_000) { (it * 7).toByte() }
        f.writeBytes(data)
        val got = ByteArrayOutputStream().apply { write(data, 0, 1000) }
        val srv = ServerSocket(0, 5, InetAddress.getByName("127.0.0.1"))
        var asks = 0
        val t = thread {
            while (got.size() < data.size) srv.accept().use { s ->
                val i = s.getInputStream().buffered()
                val head = StringBuilder()
                while (!head.endsWith("\r\n\r\n")) head.append(i.read().toChar())
                asks++
                if (asks == 3) return@use                 // it is gone
                assertTrue(head.contains("X-Code: 123456"))
                assertTrue(head.contains("name=%D0%B0%20b.l2m&size=1300000"))
                if (head.startsWith("PUT")) {
                    assertTrue(head.contains("&at=${got.size()} "))
                    var n = Regex("Content-Length: (\\d+)").find(head)!!.groupValues[1].toInt()
                    while (n-- > 0) got.write(i.read())
                }
                val j = "{\"have\":${got.size()}}"
                s.getOutputStream().write("HTTP/1.1 200 L2\r\nContent-Length: ${j.length}\r\n\r\n$j".toByteArray())
            }
        }
        val steps = ArrayList<Long>()
        L2Files("192.168.4.1", "123456", 10) {
            object : Socket() { override fun connect(e: java.net.SocketAddress?, timeout: Int) { super.connect(srv.localSocketAddress, timeout) } }
        }.send(f, "а b.l2m") { steps.add(it) }
        t.join(5000)
        assertArrayEquals(data, got.toByteArray())
        assertEquals(data.size.toLong(), steps.last())
        srv.close()
        f.delete()
    }

    private fun serve(answer: (String) -> String?): ServerSocket {
        val srv = ServerSocket(0, 5, InetAddress.getByName("127.0.0.1"))
        thread(isDaemon = true) {
            while (true) try {
                srv.accept().use { s ->
                    val i = s.getInputStream().buffered()
                    val head = StringBuilder()
                    while (!head.endsWith("\r\n\r\n")) { val c = i.read(); if (c < 0) return@use; head.append(c.toChar()) }
                    answer(head.toString())?.let { s.getOutputStream().write(it.toByteArray()) }
                }
            } catch (_: java.net.SocketException) {
                if (srv.isClosed) break
            }
        }
        return srv
    }
    private fun to(srv: ServerSocket) = L2Files("192.168.4.1", "123456", 10) {
        object : Socket() { override fun connect(e: java.net.SocketAddress?, timeout: Int) { super.connect(srv.localSocketAddress, timeout) } }
    }

    /** It tells how much it has, and every piece fails: this must end. */
    @Test(timeout = 20_000) fun aWriteThatAlwaysFailsEnds() {
        val f = File.createTempFile("area", ".l2m").apply { writeBytes(ByteArray(5000)) }
        for (bad in listOf<String?>(null, "HTTP/1.1 500 L2\r\nContent-Length: 0\r\n\r\n", "HTTP/1.1 200 L2\r\nContent-Length: 13\r\n\r\n{\"have\":1000}", "HTTP/1.1 200 L2\r\nContent-Length: 13\r\n\r\n{\"have\":9999}")) {
            val puts = java.util.concurrent.atomic.AtomicInteger()
            val srv = serve { if (it.startsWith("PUT")) { puts.incrementAndGet(); bad } else "HTTP/1.1 200 L2\r\nContent-Length: 13\r\n\r\n{\"have\":1000}" }
            try { to(srv).send(f, "a.l2m") { }; fail() } catch (_: java.io.IOException) { }
            assertEquals(6, puts.get())
            srv.close()
        }
        f.delete()
    }

    /** The answer has a length: nobody waits for the connection to close. */
    @Test(timeout = 10_000) fun anOpenConnectionDoesNotHoldIt() {
        val f = File.createTempFile("area", ".l2m").apply { writeBytes(ByteArray(5000)) }
        val srv = ServerSocket(0, 5, InetAddress.getByName("127.0.0.1"))
        val held = ArrayList<Socket>()
        thread(isDaemon = true) {
            runCatching {
                while (true) srv.accept().let { s ->
                    held.add(s)
                    val i = s.getInputStream()
                    val head = StringBuilder()
                    while (!head.endsWith("\r\n\r\n")) head.append(i.read().toChar())
                    s.getOutputStream().write("HTTP/1.1 200 L2\r\ncontent-length: 13\r\nConnection: close\r\n\r\n{\"have\":5000}".toByteArray())
                }
            }
        }
        to(srv).send(f, "a.l2m") { }
        srv.close(); held.forEach { it.close() }; f.delete()
    }

    @Test(timeout = 10_000) fun stopEndsAReadThatWaits() {
        val f = File.createTempFile("area", ".l2m").apply { writeBytes(ByteArray(5000)) }
        val srv = ServerSocket(0, 5, InetAddress.getByName("127.0.0.1"))      // takes the connection, never answers
        val l2 = to(srv)
        thread { Thread.sleep(300); l2.stop() }
        try { l2.send(f, "a.l2m") { }; fail() } catch (_: java.io.IOException) { }
        srv.close(); f.delete()
    }

    @Test fun whichNetworkItIsIn() {
        fun ip(vararg v: Int) = ByteArray(4) { v[it].toByte() }
        assertTrue(L2Files.together(ip(192, 168, 4, 2), 24, "192.168.4.1"))
        assertFalse(L2Files.together(ip(192, 168, 1, 7), 24, "192.168.4.1"))
        assertTrue(L2Files.together(ip(172, 20, 10, 2), 28, "172.20.10.14"))
        assertFalse(L2Files.together(ip(172, 20, 10, 2), 28, "172.20.10.17"))
        assertFalse(L2Files.together(ByteArray(16), 64, "192.168.4.1"))
    }

    @Test fun onlyLocalAddresses() {
        for (a in listOf("192.168.4.1", "10.0.0.7", "172.16.1.1", " 192.168.1.20 ")) assertTrue(a, L2Files.local(a))
        for (a in listOf("", "8.8.8.8", "172.32.0.1", "192.168.1", "192.168.1.300", "example.com", "1.2.3.4.5")) assertFalse(a, L2Files.local(a))
    }

    /** With L2MAP_DIR set: the real files, for a look with the reader of the device. */
    @Test fun realFiles() {
        val dir = System.getenv("L2MAP_DIR") ?: return
        for (end in listOf("l2m", "l2h")) RandomAccessFile("$dir/bulgaria.$end", "r").use { r ->
            var asked = 0L
            val src = object : PieceSource { override fun read(from: Long, n: Int) = ByteArray(n).also { r.seek(from); r.readFully(it); asked += n } }
            val box = GeoBox.around(42.60, 23.28, System.getenv("L2MAP_KM")?.toDouble() ?: 25.0)
            val out = File("$dir/area.$end")
            assertTrue(if (end == "l2m") MapArea.cutMap(src, r.length(), box, out) else MapArea.cutHeights(src, r.length(), box, out))
            println("$end: brought $asked, made ${out.length()}")
        }
    }
}
