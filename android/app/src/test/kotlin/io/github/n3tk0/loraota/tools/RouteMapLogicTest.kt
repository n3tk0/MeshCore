package io.github.n3tk0.loraota.tools

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class RouteMapLogicTest {
    private fun hop(hex: String, name: String? = null, c: Pair<Double, Double>? = null) = PathHopInput(hex, name, c)
    private val me = 42.0 to 23.0
    private val rep = 42.0 to 23.4

    @Test fun directPathIsTwoPointsOneSegment() {
        val m = RouteMapLogic.build("Me", me, emptyList(), "R", rep, null)
        assertEquals(2, m.points.size)
        assertEquals(1, m.segments.size)
        assertEquals(PathPointKind.SELF, m.points[0].kind)
        assertEquals(PathPointKind.TARGET, m.points[1].kind)
        assertFalse(m.segments[0].dashed)
        assertEquals(SegmentTier.NONE, m.segments[0].tier)
        assertFalse(m.schematic)
    }

    @Test fun knownHopKeepsNameAndCoords() {
        val m = RouteMapLogic.build("Me", me, listOf(hop("a4", "Vitosha", 42.1 to 23.2)), "R", rep, null)
        assertEquals("Vitosha", m.points[1].label)
        assertTrue(m.points[1].known)
        assertEquals(42.1, m.points[1].lat, 1e-9)
        assertTrue(m.segments.none { it.dashed })
    }

    @Test fun knownHopWithoutNameShowsHexUppercase() {
        val m = RouteMapLogic.build("Me", me, listOf(hop("a4", null, 42.1 to 23.2)), "R", rep, null)
        assertEquals("A4", m.points[1].label)
    }

    @Test fun unknownHopIsInterpolatedAndDashed() {
        val m = RouteMapLogic.build("Me", me, listOf(hop("a4")), "R", rep, null)
        val p = m.points[1]
        assertFalse(p.known)
        assertEquals("? A4", p.label)
        assertEquals(42.0, p.lat, 1e-9)
        assertEquals(23.2, p.lon, 1e-9)
        assertTrue(m.segments.all { it.dashed })
    }

    @Test fun twoUnknownHopsSplitTheGapEvenly() {
        val m = RouteMapLogic.build("Me", 42.0 to 23.0, listOf(hop("01"), hop("0b")), "R", 42.3 to 23.9, null)
        assertEquals(42.1, m.points[1].lat, 1e-9)
        assertEquals(23.3, m.points[1].lon, 1e-9)
        assertEquals(42.2, m.points[2].lat, 1e-9)
        assertEquals(23.6, m.points[2].lon, 1e-9)
        assertEquals("? 0B", m.points[2].label)
    }

    @Test fun onlyTheDashedSegmentsTouchTheUnknownHop() {
        val m = RouteMapLogic.build(
            "Me", me, listOf(hop("a4", "A", 42.1 to 23.1), hop("b5"), hop("c6", "C", 42.1 to 23.3)), "R", rep, null,
        )
        assertEquals(listOf(false, true, true, false), m.segments.map { it.dashed })
    }

    @Test fun unknownAtTheEndIsPlacedBeyondTheKnownPartByTheSameStep() {
        // me unknown, hop and target known 0.2 apart: me goes 0.2 before the hop
        val m = RouteMapLogic.build("Me", null, listOf(hop("a4", "A", 42.0 to 23.2)), "R", 42.0 to 23.4, null)
        assertFalse(m.points[0].known)
        assertEquals(23.0, m.points[0].lon, 1e-9)
        assertTrue(m.segments[0].dashed)
        assertFalse(m.segments[1].dashed)
    }

    @Test fun singleKnownPointGetsADefaultStep() {
        val m = RouteMapLogic.build("Me", me, listOf(hop("a4")), "R", null, null)
        assertFalse(m.schematic)
        assertEquals(23.0, m.points[0].lon, 1e-9)
        assertTrue(m.points[1].lon > 23.0)
        assertTrue(m.points[2].lon > m.points[1].lon)
    }

    @Test fun nothingKnownIsSchematic() {
        val m = RouteMapLogic.build("Me", null, listOf(hop("a4"), hop("b5")), "R", null, null)
        assertTrue(m.schematic)
        assertEquals(4, m.points.size)
        assertTrue(m.points.none { it.known })
        assertEquals(4, m.points.map { it.lat to it.lon }.distinct().size)
        assertTrue(m.segments.all { it.dashed })
    }

    @Test fun nullIslandAndOutOfRangeCountAsUnknown() {
        assertEquals(null, RouteMapLogic.validCoords(0.0 to 0.0))
        assertEquals(null, RouteMapLogic.validCoords(91.0 to 10.0))
        assertEquals(null, RouteMapLogic.validCoords(Double.NaN to 10.0))
        val m = RouteMapLogic.build("Me", me, listOf(hop("a4", "A", 0.0 to 0.0)), "R", rep, null)
        assertFalse(m.points[1].known)
        assertEquals("? A4", m.points[1].label)
    }

    @Test fun tiersFollowTheWorseDirectionAndTheBarSteps() {
        assertEquals(SegmentTier.GOOD, RouteMapLogic.tier(10.0, 12.0))
        assertEquals(SegmentTier.GOOD, RouteMapLogic.tier(5.0, 8.0))
        assertEquals(SegmentTier.FAIR, RouteMapLogic.tier(8.0, 4.9))
        assertEquals(SegmentTier.FAIR, RouteMapLogic.tier(0.0, 9.0))
        assertEquals(SegmentTier.FAIR, RouteMapLogic.tier(-7.5, 9.0))
        assertEquals(SegmentTier.BAD, RouteMapLogic.tier(9.0, -7.6))
        assertEquals(SegmentTier.GOOD, RouteMapLogic.tier(7.0, null))
        assertEquals(SegmentTier.BAD, RouteMapLogic.tier(null, -20.0))
        assertEquals(SegmentTier.NONE, RouteMapLogic.tier(null, null))
    }

    @Test fun segmentsGetTheirTraceTier() {
        val snr = listOf<Pair<Double?, Double?>>(8.0 to 6.5, 4.5 to -2.0, -9.0 to 1.5)
        val m = RouteMapLogic.build("Me", me, listOf(hop("01", "A", 42.0 to 23.1), hop("02", "B", 42.0 to 23.2)), "R", rep, snr)
        assertEquals(listOf(SegmentTier.GOOD, SegmentTier.FAIR, SegmentTier.BAD), m.segments.map { it.tier })
    }

    @Test fun traceOfAnotherPathIsIgnored() {
        val snr = listOf<Pair<Double?, Double?>>(8.0 to 6.5)
        val m = RouteMapLogic.build("Me", me, listOf(hop("01", "A", 42.0 to 23.1)), "R", rep, snr)
        assertTrue(m.segments.all { it.tier == SegmentTier.NONE })
    }

    @Test fun ownSingleRepeaterWinsOverDirectory() {
        val c = RouteMapLogic.resolveHopCoords(listOf(42.1 to 23.2)) { (1.0 to 2.0) to false }
        assertEquals(42.1 to 23.2, c)
    }

    @Test fun severalOwnRepeatersWithSameHashAreUnknown() {
        val c = RouteMapLogic.resolveHopCoords(listOf(42.1 to 23.2, 42.5 to 23.9)) { (1.0 to 2.0) to false }
        assertEquals(null, c)
    }

    @Test fun ambiguousDirectoryMatchIsUnknownAndUnambiguousIsUsed() {
        assertEquals(null, RouteMapLogic.resolveHopCoords(emptyList()) { (42.1 to 23.2) to true })
        assertEquals(42.1 to 23.2, RouteMapLogic.resolveHopCoords(emptyList()) { (42.1 to 23.2) to false })
        assertEquals(null, RouteMapLogic.resolveHopCoords(emptyList()) { null })
        // own repeater without a position falls back to the directory
        assertEquals(42.1 to 23.2, RouteMapLogic.resolveHopCoords(listOf(null)) { (42.1 to 23.2) to false })
    }

    @Test fun ambiguousHopBecomesDashedQuestionMark() {
        val c = RouteMapLogic.resolveHopCoords(emptyList()) { (42.1 to 23.2) to true }
        val m = RouteMapLogic.build("Me", me, listOf(hop("a4", "X", c)), "R", rep, null)
        assertEquals("? A4", m.points[1].label)
        assertTrue(m.segments.all { it.dashed })
    }

    @Test fun schematicLayoutCentresSmallSpanInBothAxes() {
        val pts = listOf(
            PathPoint(PathPointKind.SELF, "a", 42.0, 23.0, true),
            PathPoint(PathPointKind.TARGET, "b", 42.0, 23.0, true),
        )
        val (x, y) = RouteMapLogic.schematicLayout(pts, 200.0, 100.0)[0]
        assertEquals(100.0, x, 1e-6)
        assertEquals(50.0, y, 1e-6)
    }

    @Test fun schematicLayoutCentresTheBox() {
        val pts = listOf(
            PathPoint(PathPointKind.SELF, "a", 42.00, 23.00, true),
            PathPoint(PathPointKind.TARGET, "b", 42.01, 23.01, true),
        )
        val l = RouteMapLogic.schematicLayout(pts, 200.0, 200.0)
        assertEquals(200.0 - l[1].first, l[0].first, 1e-6)
        assertEquals(200.0 - l[1].second, l[0].second, 1e-6)
    }

    @Test fun tilesCoveringIncludesEachStopTile() {
        val pts = listOf(
            PathPoint(PathPointKind.SELF, "a", 42.0, 23.0, true),
            PathPoint(PathPointKind.TARGET, "b", 42.3, 23.4, true),
        )
        val t = RouteMapLogic.tilesCovering(pts, 8..9)
        val (x, y) = RouteMapLogic.tileXY(42.0, 23.0, 8)
        assertTrue(t.contains(Triple(8, x, y)))
        assertTrue(t.all { it.first in 8..9 })
    }
}
