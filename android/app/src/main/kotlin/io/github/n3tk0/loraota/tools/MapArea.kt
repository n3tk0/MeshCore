package io.github.n3tk0.loraota.tools

import java.io.File
import java.io.IOException
import java.io.RandomAccessFile
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.floor
import kotlin.math.ln
import kotlin.math.tan

/** Pieces of a big file, wherever it is. */
interface PieceSource {
    fun read(from: Long, n: Int): ByteArray
}

/** Where a box is, in degrees. */
data class GeoBox(val south: Double, val west: Double, val north: Double, val east: Double) {
    companion object {
        /** A square of [km] on a side. */
        fun around(lat: Double, lon: Double, km: Double): GeoBox {
            val a = km / 2 / 111.2
            val o = a / cos(Math.toRadians(lat)).coerceAtLeast(.05)
            return GeoBox(lat - a, lon - o, lat + a, lon + o)
        }
    }
}

/**
 * A small area out of the ready map of a country for the Wio Tracker L2 Pro, without bringing the whole of it. The
 * formats are described in l2pro-firmware/map/gen_file.py (.l2m) and core/Heights.h (.l2h).
 */
object MapArea {
    /** The biggest side of an area. */
    const val MAX_KM = 50
    private const val WORLD = 1 shl 26
    private const val HEAD = 1024
    private const val BLOCK = 2048
    private const val GAP = 32 * 1024            // pieces closer than this come together
    private const val PIECE = 1024 * 1024
    private const val N = 32                     // of a block of heights

    class NotAMap : IOException("not a map")

    private class Section(val kind: String, val z: Int, val x: Int, val y: Int, val nx: Int, val ny: Int, val index: Long)

    private fun le(b: ByteArray): ByteBuffer = ByteBuffer.wrap(b).order(ByteOrder.LITTLE_ENDIAN)
    private fun u32(b: ByteBuffer, at: Int): Long = b.getInt(at).toLong() and 0xFFFFFFFFL
    private fun worldX(lon: Double) = (lon / 360 + .5) * WORLD
    private fun worldY(lat: Double) = (.5 - ln(tan(PI / 4 + Math.toRadians(lat) / 2)) / (2 * PI)) * WORLD

    /** Reads from [s] in big pieces; every piece may be stopped by [step]. */
    private class Pieces(val s: PieceSource, val step: (Long) -> Unit) {
        var brought = 0L
        fun read(from: Long, n: Long): ByteArray {
            if (n !in 0..Int.MAX_VALUE / 2) throw NotAMap()
            val out = ByteArray(n.toInt())
            var at = 0
            while (at < out.size) {
                step(brought)
                val k = minOf(PIECE, out.size - at)
                val b = s.read(from + at, k)
                if (b.size != k) throw IOException("short piece")
                b.copyInto(out, at)
                at += k
                brought += k
            }
            return out
        }
    }

    /**
     * Writes to [out] what [box] needs of the map in [src]; [step] hears how many bytes came so far, and may throw to
     * stop. False: the map has nothing there.
     */
    fun cutMap(src: PieceSource, size: Long, box: GeoBox, out: File, step: (Long) -> Unit = {}): Boolean {
        val p = Pieces(src, step)
        val head = le(p.read(0, HEAD.toLong()))
        if (String(head.array(), 0, 6, Charsets.US_ASCII) != "L2MAP1") throw NotAMap()
        val count = head.getInt(12)
        if (count !in 1..30) throw NotAMap()
        val all = (0 until count).map {
            val a = 16 + it * 32
            Section(String(head.array(), a, 4, Charsets.US_ASCII), head.getInt(a + 4), head.getInt(a + 8), head.getInt(a + 12), head.getInt(a + 16), head.getInt(a + 20), head.getLong(a + 24))
        }
        val x0 = worldX(box.west)
        val x1 = worldX(box.east)
        val y0 = worldY(box.north)
        val y1 = worldY(box.south)
        /** The columns and rows of [s] that the box touches. */
        fun touched(s: Section): IntArray {
            if (s.z !in 0..26 || s.nx !in 1..4096 || s.ny !in 1..4096) throw NotAMap()
            val unit = (WORLD shr s.z).toDouble()
            return intArrayOf(
                (floor(x0 / unit).toInt() - s.x).coerceAtLeast(0), (floor(x1 / unit).toInt() - s.x).coerceAtMost(s.nx - 1),
                (floor(y0 / unit).toInt() - s.y).coerceAtLeast(0), (floor(y1 / unit).toInt() - s.y).coerceAtMost(s.ny - 1),
            )
        }
        fun indexOf(s: Section) = le(p.read(s.index, (s.nx.toLong() * s.ny + 1) * 4))
        // the detailed tiles tell whether there is anything, before the rest is brought
        val main = all.firstOrNull { it.kind == "MAP " && it.z == 14 } ?: return false
        val (m0, m1, n0, n1) = touched(main)
        if (m0 > m1 || n0 > n1) return false
        val first = indexOf(main)
        if ((n0..n1).all { r -> u32(first, (r * main.nx + m0) * 4) == u32(first, (r * main.nx + m1 + 1) * 4) }) return false
        out.delete()
        RandomAccessFile(out, "rw").use { f ->
            f.write(ByteArray(HEAD))
            val heads = ByteBuffer.allocate(HEAD).order(ByteOrder.LITTLE_ENDIAN)
            heads.put(head.array(), 0, 16)
            for (s in all) {
                if (s.kind == "FIND") continue
                val (c0, c1, r0, r1) = touched(s)
                val index = if (s === main) first else indexOf(s)
                val fresh = ByteBuffer.allocate((s.nx * s.ny + 1) * 4).order(ByteOrder.LITTLE_ENDIAN)
                var at = f.filePointer
                // the tiles of a row lie one after another
                val rows = ArrayList<LongArray>()
                if (c0 <= c1) for (r in r0..r1) {
                    val a = u32(index, (r * s.nx + c0) * 4)
                    val e = u32(index, (r * s.nx + c1 + 1) * 4)
                    if (e < a || e > size) throw NotAMap()
                    rows.add(longArrayOf(a, e))
                }
                // written as they come: a big area does not fit in the memory of an old phone
                var i = 0
                while (i < rows.size) {
                    var j = i
                    while (j + 1 < rows.size && rows[j + 1][0] >= rows[j][1] && rows[j + 1][0] - rows[j][1] < GAP && rows[j + 1][1] - rows[i][0] < PIECE) j++
                    val b = p.read(rows[i][0], rows[j][1] - rows[i][0])
                    for (k in i..j) f.write(b, (rows[k][0] - rows[i][0]).toInt(), (rows[k][1] - rows[k][0]).toInt())
                    i = j + 1
                }
                for (r in 0 until s.ny) for (c in 0 until s.nx) {
                    fresh.putInt(at.toInt())
                    if (r !in r0..r1 || c !in c0..c1) continue
                    val a = u32(index, (r * s.nx + c) * 4)
                    val e = u32(index, (r * s.nx + c + 1) * 4)
                    if (e < a || a < rows[r - r0][0] || e > rows[r - r0][1]) throw NotAMap()
                    at += e - a
                }
                fresh.putInt(at.toInt())
                f.write(fresh.array())
                heads.put(s.kind.toByteArray(Charsets.US_ASCII)).putInt(s.z).putInt(s.x).putInt(s.y).putInt(s.nx).putInt(s.ny).putLong(at)
            }
            // the names for the search: their records lie before the sorted words
            all.firstOrNull { it.kind == "FIND" }?.let { s ->
                if (s.z != BLOCK || s.x !in 1..100_000) throw NotAMap()
                val from = all.filter { it.kind != "FIND" }.maxOf { it.index + (it.nx.toLong() * it.ny + 1) * 4 }
                names(p, f, heads, from, s.index, s.x, x0, x1, y0, y1)
            }
            f.seek(0)
            f.write(heads.array())
        }
        return true
    }

    private fun names(p: Pieces, f: RandomAccessFile, heads: ByteBuffer, from: Long, start: Long, blocks: Int, x0: Double, x1: Double, y0: Double, y1: Double) {
        if (start < from) throw NotAMap()
        val b = p.read(from, start - from)
        val r = le(b)
        val kept = HashMap<Long, Long>()
        var a = 0
        val base = f.filePointer
        val rec = java.io.ByteArrayOutputStream()
        while (a + 14 <= b.size) {                                   // zeros fill it up to the blocks
            val n = b[a + 12].toInt() and 0xff
            if (b[a].toInt() == 0 || a + 14 + n > b.size) break
            val m = b[a + 13 + n].toInt() and 0xff
            val end = a + 14 + n + m
            if (end > b.size) break
            val x = r.getInt(a + 2)
            val y = r.getInt(a + 6)
            if (x > x0 && x < x1 && y > y0 && y < y1) {
                kept[from + a] = base + rec.size()
                rec.write(b, a, end - a)
            }
            a = end
        }
        f.write(rec.toByteArray())
        f.write(ByteArray(((512 - f.filePointer % 512) % 512).toInt()))
        val at = f.filePointer
        val words = p.read(start, blocks.toLong() * BLOCK)
        val w = le(words)
        val block = ByteBuffer.allocate(BLOCK).order(ByteOrder.LITTLE_ENDIAN)
        var made = 0
        var keys = 0
        fun flush() {
            f.write(block.array())
            block.clear()
            block.array().fill(0)
            made++
        }
        for (k in 0 until blocks) {
            var i = k * BLOCK
            val e = i + BLOCK
            while (i < e) {
                val n = words[i].toInt() and 0xff
                if (n == 0 || i + 5 + n > e) break
                kept[u32(w, i + 1 + n)]?.let {
                    if (block.position() + n + 5 >= BLOCK) flush()
                    block.put(words, i, 1 + n).putInt(it.toInt())
                    keys++
                }
                i += 5 + n
            }
        }
        flush()
        heads.put("FIND".toByteArray(Charsets.US_ASCII)).putInt(BLOCK).putInt(made).putInt(keys).putInt(0).putInt(0).putLong(at)
    }

    /** The same for a file of heights. */
    fun cutHeights(src: PieceSource, size: Long, box: GeoBox, out: File, step: (Long) -> Unit = {}): Boolean {
        val p = Pieces(src, step)
        val h = le(p.read(0, 32))
        if (String(h.array(), 0, 4, Charsets.US_ASCII) != "L2H1") throw NotAMap()
        val top = h.getInt(4)
        val left = h.getInt(8)
        val unit = h.getInt(12)
        val cols = h.getInt(16)
        val rows = h.getInt(20)
        if (unit !in 1..100_000 || cols !in 1..10_000 || rows !in 1..10_000) throw NotAMap()
        val d = unit.toDouble() * N
        val c0 = floor((box.west * 1e6 - left) / d).toInt().coerceAtLeast(0)
        val c1 = floor((box.east * 1e6 - left) / d).toInt().coerceAtMost(cols - 1)
        val r0 = floor((top - box.north * 1e6) / d).toInt().coerceAtLeast(0)
        val r1 = floor((top - box.south * 1e6) / d).toInt().coerceAtMost(rows - 1)
        if (c0 > c1 || r0 > r1) return false
        val index = le(p.read(32, cols.toLong() * rows * 4))
        val nc = c1 - c0 + 1
        val nr = r1 - r0 + 1
        fun at(r: Int, c: Int) = u32(index, (r * cols + c) * 4)
        /** Where the block after this one begins. */
        fun next(r: Int, c: Int): Long {
            for (i in r * cols + c + 1 until rows * cols) u32(index, i * 4).let { if (it != 0L) return it }
            return size
        }
        var some = false
        out.delete()
        RandomAccessFile(out, "rw").use { f ->
            f.write(ByteArray(32 + nc * nr * 4))
            val head = ByteBuffer.allocate(32 + nc * nr * 4).order(ByteOrder.LITTLE_ENDIAN)
            head.put("L2H1".toByteArray(Charsets.US_ASCII)).putInt((top - r0 * d).toInt()).putInt((left + c0 * d).toInt()).putInt(unit).putInt(nc).putInt(nr).putLong(0)
            for (r in r0..r1) {
                val here = (c0..c1).filter { at(r, it) != 0L }
                val from = if (here.isEmpty()) 0 else at(r, here.first())
                val b = if (here.isEmpty()) ByteArray(0) else p.read(from, next(r, here.last()) - from)
                for (c in c0..c1) {
                    val a = at(r, c)
                    if (a == 0L) { head.putInt(0); continue }
                    val n = (next(r, c) - a).toInt()
                    if (n <= 0 || a < from || a - from + n > b.size) throw NotAMap()
                    head.putInt(f.filePointer.toInt())
                    f.write(b, (a - from).toInt(), n)
                    some = true
                }
            }
            f.seek(0)
            f.write(head.array())
        }
        return some
    }
}
