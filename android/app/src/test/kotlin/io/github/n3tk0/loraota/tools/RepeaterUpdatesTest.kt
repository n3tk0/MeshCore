package io.github.n3tk0.loraota.tools

import io.github.n3tk0.loraota.backup.Backup
import io.github.n3tk0.loraota.backup.DeviceKind
import io.github.n3tk0.loraota.ota.FirmwareFile
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class RepeaterUpdatesTest {
    private val env = "Xiao_nrf52_repeater"

    private fun fw(tag: String, commit: String, published: String, e: String = env, pre: Boolean = false, sha: String = "s$commit") =
        FirmwareFile(tag, e, "v1.18.0-$commit", "$e-v1.18.0-$commit.bin", 1, sha, "u", published = published, prerelease = pre)

    private val r3 = fw("repeaters-v1.18.0-r3", "aaaaaaa", "2026-11-29T01:17:52Z")
    private val r4 = fw("repeaters-v1.18.0-r4", "bbbbbbb", "2026-12-03T13:47:08Z")
    private val pre5 = fw("boards-90", "ccccccc", "2026-12-04T10:00:00Z", pre = true)
    private val other = fw("repeaters-v1.18.0-r5", "ddddddd", "2026-12-05T10:00:00Z", e = "RAK_4631_repeater")
    private val releases = listOf(other, pre5, r4, r3)

    private fun row(key: String, name: String) =
        KnownRepeaterRow(key, name, false, null, null, KnownHealth.UNKNOWN, "", null, false, true)

    private fun run(commit: String, built: Long = 0L, seen: Long = 1L, sha: String = "") =
        RunningFirmware(env, commit, sha, built, "v1.18.0", seen)

    @Test fun releaseLabelDropsPrefix() {
        assertEquals("v1.18.0-r4", RepeaterUpdates.releaseLabel(r4))
        assertEquals("boards-90", RepeaterUpdates.releaseLabel(pre5))
    }

    @Test fun olderReleaseGetsNewest() {
        val t = RepeaterUpdates.newerFor(run("aaaaaaa"), releases)
        assertEquals(r4, t)
    }

    @Test fun newestOrUnknownGetsNothing() {
        assertNull(RepeaterUpdates.newerFor(run("bbbbbbb"), releases))
        assertNull(RepeaterUpdates.newerFor(run("bbbbbbbffff"), releases))   // a longer commit of the same build
        assertNull(RepeaterUpdates.newerFor(run("", sha = "sbbbbbbb"), releases))
        assertNull(RepeaterUpdates.newerFor(run("eeeeeee"), releases))   // not in a release, no build date
    }

    @Test fun preReleasesAndOtherBoardsDoNotCount() {
        assertEquals(r4, RepeaterUpdates.newerFor(run("aaaaaaa"), releases))
        assertTrue(RepeaterUpdates.releasesFor(env, releases).none { it.prerelease })
        assertTrue(RepeaterUpdates.releasesFor(env, listOf(fw("boards-91", "fffffff", "2026-12-06T00:00:00Z"))).isEmpty())
    }

    @Test fun testBuildComparedByDay() {
        val dec1 = RepeaterUpdates.buildDateMs("x 01-Dec-2026 y")
        val dec3 = RepeaterUpdates.buildDateMs("03-Dec-2026")
        assertTrue(dec1 > 0)
        assertEquals(r4, RepeaterUpdates.newerFor(run("eeeeeee", built = dec1), releases))
        // built the day the release came out: the same code, most likely
        assertNull(RepeaterUpdates.newerFor(run("eeeeeee", built = dec3), releases))
    }

    @Test fun identParsed() {
        val r = RepeaterUpdates.fromIdent("v1.18.0-r3 29-Nov-2026 aaaaaaa|Xiao_nrf52_repeater", "AB", 5L)
        assertNotNull(r)
        assertEquals(env, r!!.env)
        assertEquals("aaaaaaa", r.commit)
        assertEquals("ab", r.sha)
        assertEquals(RepeaterUpdates.buildDateMs("29-Nov-2026"), r.builtMs)
        assertNull(RepeaterUpdates.fromIdent("v1.18.0 (Build: 1 Dec 2026)", "", 5L))
    }

    @Test fun backupParsedAndNewerSourceWins() {
        val b = Backup(DeviceKind.REPEATER, "k1", "Vitosha", 100L, false, "v1.18.0-r3 29-Nov-2026 aaaaaaa Xiao_nrf52_repeater", emptyList())
        val fromB = RepeaterUpdates.fromBackup(b, setOf(env))
        assertEquals("aaaaaaa", fromB!!.commit)
        assertNull(RepeaterUpdates.fromBackup(Backup(DeviceKind.REPEATER, "k1", "x", 1L, false, "v1.18.0 (Build: x)", emptyList()), setOf(env)))
        // a later OTA answer (r4) beats the older backup (r3)
        val found = RepeaterUpdates.find(listOf(row("k1", "Vitosha")), mapOf("k1" to run("bbbbbbb", seen = 200L)), listOf(b), releases)
        assertTrue(found.isEmpty())
        val stale = RepeaterUpdates.find(listOf(row("k1", "Vitosha")), mapOf("k1" to run("bbbbbbb", seen = 50L)), listOf(b), releases)
        assertEquals(1, stale.size)
        assertEquals("v1.18.0-r3", stale[0].current)
        assertEquals("v1.18.0-r4", stale[0].targetLabel)
    }

    @Test fun preReleaseFlagParsed() {
        val rel = """[{"tag_name":"boards-90","prerelease":true,"published_at":"2026-12-04T10:00:00Z","assets":[
            {"name":"ota-manifest.json","browser_download_url":"m"},{"name":"a.bin","browser_download_url":"b"}]},
            {"tag_name":"repeaters-v1.18.0-r4","prerelease":false,"published_at":"2026-12-03T10:00:00Z","assets":[
            {"name":"ota-manifest.json","browser_download_url":"m"},{"name":"a.bin","browser_download_url":"b"}]}]"""
        val manifest = """{"files":[{"env":"$env","file":"a.bin","size":1,"sha256":"aa"}]}"""
        val files = io.github.n3tk0.loraota.ota.Releases.parseReleases("o/r", org.json.JSONArray(rel), { manifest.toByteArray() })
        assertEquals(listOf(true, false), files.map { it.prerelease })
    }

    @Test fun snooze() {
        val u = listOf(RepeaterUpdate("k", "n", "a", r4))
        val day = 24 * 60 * 60 * 1000L
        assertTrue(RepeaterUpdates.cardVisible(u, 0L, 10 * day))
        assertFalse(RepeaterUpdates.cardVisible(u, 10 * day, 16 * day))
        assertTrue(RepeaterUpdates.cardVisible(u, 10 * day, 17 * day))
        assertFalse(RepeaterUpdates.cardVisible(emptyList(), 0L, 1L))
    }

    // ---- companion ----
    private val cEnv = "Faketec_v5_companion_radio_ble"
    private fun cfw(tag: String, commit: String, published: String, e: String = cEnv) =
        FirmwareFile(tag, e, tag.substringAfter("companions-"), "", 0, "", "", dfu = "$e-$commit.zip", dfuSize = 1,
            dfuSha256 = "d$commit", dfuUrl = "u", published = published)
    private val c4 = cfw("companions-v1.18.0-c4", "aaaaaaa", "2026-12-03T13:44:59Z")
    private val c5 = cfw("companions-v1.18.0-c5", "011bc81", "2026-12-03T20:58:33Z")
    private val cUsb = cfw("companions-v1.18.0-c5", "011bc81", "2026-12-03T20:58:33Z", e = "Faketec_v5_companion_radio_usb")
    private val tag = cfw("companions-v1.18.0-c5", "011bc81", "2026-12-03T20:58:33Z", e = "RAK_WisMesh_Tag_companion_radio_ble")
    private val cRel = listOf(c5, cUsb, tag, c4)

    private fun comp(version: String, stock: Boolean, model: String = "Faketec v5", env: String = "") =
        CompanionRunning("AA", "Comp", env, model, RepeaterUpdates.versionCommit(version), 0L, version, stock, 1L)

    @Test fun companionCommitAndEnv() {
        assertEquals("011bc81", RepeaterUpdates.versionCommit("v1.18.0-c5-011bc81"))
        assertEquals("", RepeaterUpdates.versionCommit("v1.18.0"))
        assertEquals(cEnv, RepeaterUpdates.companionEnv("Faketec v5", null, cRel))   // the USB build never fits Bluetooth
        assertEquals("RAK_WisMesh_Tag_companion_radio_ble", RepeaterUpdates.companionEnv("RAK WisMesh Tag", null, cRel))
        assertEquals(cEnv, RepeaterUpdates.companionEnv("", cEnv, cRel))
        assertNull(RepeaterUpdates.companionEnv("Heltec V3", null, cRel))
        // an old cache's boards-N build of a second env does not make the board ambiguous
        val boards = cfw("boards-90", "fffffff", "2026-12-04T00:00:00Z", e = "Faketec_v5_eink_companion_radio_ble")
        assertEquals(cEnv, RepeaterUpdates.companionEnv("Faketec v5", null, cRel + boards))
    }

    @Test fun companionOursOlderNewestStock() {
        val older = RepeaterUpdates.companionUpdate(comp("v1.18.0-c4-aaaaaaa", false), cRel)
        assertEquals(c5, older!!.target)
        assertEquals("v1.18.0-c4", older.current)
        assertNull(RepeaterUpdates.companionUpdate(comp("v1.18.0-c5-011bc81", false), cRel))
        val stock = RepeaterUpdates.companionUpdate(comp("v1.18.0", true, model = "RAK WisMesh Tag"), cRel)
        assertTrue(stock!!.stock)
        assertEquals("v1.18.0", stock.current)
        assertEquals("v1.18.0-c5", stock.targetLabel)
        assertEquals("RAK_WisMesh_Tag_companion_radio_ble", stock.target.env)
    }

    @Test fun backupVersionCommit() {
        val b = Backup(DeviceKind.REPEATER, "k1", "V", 1L, false, "v1.18.0-aaaaaaa 29-Nov-2026 Xiao_nrf52_repeater", emptyList())
        assertEquals("aaaaaaa", RepeaterUpdates.fromBackup(b, setOf(env))!!.commit)
    }

    @Test fun spacedBuildDate() {
        assertEquals(RepeaterUpdates.buildDateMs("03-Dec-2026"), RepeaterUpdates.buildDateMs("3 DEC 2026"))
    }
}
