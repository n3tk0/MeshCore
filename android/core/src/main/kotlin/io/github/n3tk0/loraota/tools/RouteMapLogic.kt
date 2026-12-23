package io.github.n3tk0.loraota.tools

import io.github.n3tk0.loraota.ota.BarTier
import io.github.n3tk0.loraota.ota.LinkQuality
import java.util.Locale

enum class PathPointKind { SELF, HOP, TARGET }

/** Segment colour tier: the same three steps as the signal bars (red 1 bar, amber 2-3, green 4-5), grey without data. */
enum class SegmentTier { GOOD, FAIR, BAD, NONE }

/**
 * One stop of the drawn path. [known] false: the coordinates are not known and [lat] / [lon] are only a place
 * worked out from the neighbours (or a schematic position), so the map draws it as a guess.
 */
data class PathPoint(val kind: PathPointKind, val label: String, val lat: Double, val lon: Double, val known: Boolean)

/** The line from point [from] to point [to] (always the next one). */
data class PathSegment(val from: Int, val to: Int, val tier: SegmentTier, val dashed: Boolean)

/** [schematic]: no stop has coordinates at all, the positions are only a layout. */
data class PathMapModel(val points: List<PathPoint>, val segments: List<PathSegment>, val schematic: Boolean)

/** A hop of the route as the caller knows it: hash in hex, a name if one was found, coordinates if known. */
data class PathHopInput(val hashHex: String, val name: String?, val coords: Pair<Double, Double>?)

object RouteMapLogic {
    /** Step per point when only one position is known (about 1 km east) or the known ones coincide. */
    private const val DEFAULT_STEP_LON = 0.01

    fun validCoords(c: Pair<Double, Double>?): Pair<Double, Double>? {
        val (lat, lon) = c ?: return null
        if (!lat.isFinite() || !lon.isFinite() || lat !in -90.0..90.0 || lon !in -180.0..180.0) return null
        if (lat == 0.0 && lon == 0.0) return null
        return c
    }

    /** The worse of the two directions, in the tiers of the signal bars; no reading at all: [SegmentTier.NONE]. */
    fun tier(out: Double?, inn: Double?): SegmentTier {
        val worst = listOfNotNull(out, inn).minOrNull() ?: return SegmentTier.NONE
        return when (LinkQuality.tier(LinkQuality.bars(worst))) {
            BarTier.RED -> SegmentTier.BAD
            BarTier.ORANGE -> SegmentTier.FAIR
            BarTier.OWN -> SegmentTier.GOOD
            BarTier.NONE -> SegmentTier.NONE
        }
    }

    /** "? A4": a hop whose place is not known. */
    fun unknownHopLabel(hashHex: String) = "? " + hashHex.uppercase(Locale.ROOT)

    /**
     * The path me -> [hops] -> target as points and segments. [snr] is the last trace: entry i belongs to the link into
     * stop i + 1 (so one entry per segment); a list of another size (a trace of another path) is not used.
     * A stop without coordinates is placed between its known neighbours (or beyond the end of the known part, by the
     * same step) and the segments touching it are dashed. With no known coordinate at all the stops are laid out in a zigzag.
     */
    fun build(
        selfLabel: String,
        selfCoords: Pair<Double, Double>?,
        hops: List<PathHopInput>,
        targetLabel: String,
        targetCoords: Pair<Double, Double>?,
        snr: List<Pair<Double?, Double?>>?,
    ): PathMapModel {
        val n = hops.size + 2
        val given = ArrayList<Pair<Double, Double>?>(n)
        given.add(validCoords(selfCoords))
        for (h in hops) given.add(validCoords(h.coords))
        given.add(validCoords(targetCoords))
        val labels = ArrayList<String>(n)
        labels.add(selfLabel)
        for ((i, h) in hops.withIndex()) {
            labels.add(
                if (given[i + 1] == null) unknownHopLabel(h.hashHex)
                else h.name?.takeIf { it.isNotBlank() } ?: h.hashHex.uppercase(Locale.ROOT),
            )
        }
        labels.add(targetLabel)

        val knownIdx = given.indices.filter { given[it] != null }
        val schematic = knownIdx.isEmpty()
        val placed = if (schematic) {
            List(n) { i -> (if (i % 2 == 0) 0.0 else 0.01) to i * 0.01 }
        } else {
            place(given, knownIdx)
        }
        val kinds = List(n) { i -> if (i == 0) PathPointKind.SELF else if (i == n - 1) PathPointKind.TARGET else PathPointKind.HOP }
        val points = List(n) { i -> PathPoint(kinds[i], labels[i], placed[i].first, placed[i].second, given[i] != null) }
        val useSnr = snr?.takeIf { it.size == n - 1 }
        val segments = List(n - 1) { i ->
            PathSegment(
                i, i + 1,
                useSnr?.get(i)?.let { tier(it.first, it.second) } ?: SegmentTier.NONE,
                dashed = !points[i].known || !points[i + 1].known,
            )
        }
        return PathMapModel(points, segments, schematic)
    }

    /**
     * Coordinates of one hop: my own repeaters first (a hash shared by several of them is ambiguous: unknown), else
     * the directory, but only when [directory] reports an unambiguous match (coordinates, ambiguous flag).
     */
    fun resolveHopCoords(
        own: List<Pair<Double, Double>?>,
        directory: () -> Pair<Pair<Double, Double>?, Boolean>?,
    ): Pair<Double, Double>? {
        if (own.size > 1) return null
        own.singleOrNull()?.let { validCoords(it)?.let { c -> return c } }
        val (c, ambiguous) = directory() ?: return null
        return if (ambiguous) null else validCoords(c)
    }

    /** Web-mercator tile column and row of a place at [zoom]. */
    fun tileXY(lat: Double, lon: Double, zoom: Int): Pair<Int, Int> {
        val n = 1 shl zoom
        val la = Math.toRadians(lat.coerceIn(-85.05, 85.05))
        val x = ((lon + 180.0) / 360.0 * n).toInt().coerceIn(0, n - 1)
        val y = ((1.0 - Math.log(Math.tan(la) + 1.0 / Math.cos(la)) / Math.PI) / 2.0 * n).toInt().coerceIn(0, n - 1)
        return x to y
    }

    /** Tiles (zoom, x, y) covering the box of [points], at most about [maxPerZoom] per zoom level (evenly sampled). */
    fun tilesCovering(points: List<PathPoint>, zooms: IntRange, maxPerZoom: Int = 64): List<Triple<Int, Int, Int>> {
        if (points.isEmpty()) return emptyList()
        val minLat = points.minOf { it.lat }
        val maxLat = points.maxOf { it.lat }
        val minLon = points.minOf { it.lon }
        val maxLon = points.maxOf { it.lon }
        val out = ArrayList<Triple<Int, Int, Int>>()
        for (z in zooms) {
            val (x0, y1) = tileXY(minLat, minLon, z)
            val (x1, y0) = tileXY(maxLat, maxLon, z)
            val w = x1 - x0 + 1
            val h = y1 - y0 + 1
            val step = if (w.toLong() * h <= maxPerZoom) 1 else Math.ceil(Math.sqrt(w.toDouble() * h / maxPerZoom)).toInt()
            var x = x0
            while (x <= x1) {
                var y = y0
                while (y <= y1) { out.add(Triple(z, x, y)); y += step }
                x += step
            }
            // always the corners too, so a sampled grid cannot miss the stops themselves
            for (pt in points) tileXY(pt.lat, pt.lon, z).let { out.add(Triple(z, it.first, it.second)) }
        }
        return out.distinct()
    }

    /**
     * Schematic layout: every stop as (x, y) in an [innerW] x [innerH] area, the box of the stops centred in both axes
     * (a tiny span is padded to [minSpan] around the midpoint, so a single place sits in the middle).
     */
    fun schematicLayout(
        points: List<PathPoint>,
        innerW: Double,
        innerH: Double,
        minSpan: Double = 0.02,
    ): List<Pair<Double, Double>> {
        if (points.isEmpty()) return emptyList()
        val minLat = points.minOf { it.lat }
        val maxLat = points.maxOf { it.lat }
        val minLon = points.minOf { it.lon }
        val maxLon = points.maxOf { it.lon }
        val midLat = (minLat + maxLat) / 2
        val midLon = (minLon + maxLon) / 2
        val cosLat = Math.cos(Math.toRadians(midLat)).coerceAtLeast(0.2)
        val spanX = ((maxLon - minLon) * cosLat).coerceAtLeast(minSpan)
        val spanY = (maxLat - minLat).coerceAtLeast(minSpan)
        val scale = minOf(innerW / spanX, innerH / spanY)
        return points.map { p ->
            (innerW / 2 + (p.lon - midLon) * cosLat * scale) to (innerH / 2 + (midLat - p.lat) * scale)
        }
    }

    private fun place(given: List<Pair<Double, Double>?>, knownIdx: List<Int>): List<Pair<Double, Double>> {
        val first = knownIdx.first()
        val last = knownIdx.last()
        var stepLat = 0.0
        var stepLon = DEFAULT_STEP_LON
        if (last > first) {
            val a = given[first]!!
            val b = given[last]!!
            val sl = (b.first - a.first) / (last - first)
            val so = (b.second - a.second) / (last - first)
            if (sl != 0.0 || so != 0.0) { stepLat = sl; stepLon = so }
        }
        return given.indices.map { i ->
            given[i] ?: run {
                val p = knownIdx.lastOrNull { it < i }
                val q = knownIdx.firstOrNull { it > i }
                when {
                    p != null && q != null -> {
                        val a = given[p]!!
                        val b = given[q]!!
                        val t = (i - p).toDouble() / (q - p)
                        (a.first + (b.first - a.first) * t) to (a.second + (b.second - a.second) * t)
                    }
                    p != null -> given[p]!!.let { (it.first + stepLat * (i - p)) to (it.second + stepLon * (i - p)) }
                    else -> given[q!!]!!.let { (it.first - stepLat * (q - i)) to (it.second - stepLon * (q - i)) }
                }
            }
        }
    }
}
