package io.github.n3tk0.loraota.ota

import org.json.JSONArray
import org.json.JSONObject
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertTrue

/** The rescue firmware of a board in ota-manifest.json (tools/build-rescue.sh). */
class ReleasesRescueTest {
    private fun release(manifestFiles: String, withRescueAsset: Boolean = true): Pair<JSONArray, (String) -> ByteArray> {
        val assets = JSONArray()
            .put(JSONObject().put("name", "ota-manifest.json").put("browser_download_url", "http://m"))
            .put(JSONObject().put("name", "E-v1-abc1234.bin").put("browser_download_url", "http://e"))
        if (withRescueAsset) assets.put(JSONObject().put("name", "E-v1-abc1234-rescue.bin").put("browser_download_url", "http://r"))
        val rel = JSONObject().put("tag_name", "repeaters-v1.18.0-n1").put("published_at", "2026-12-10T10:00:00Z")
            .put("assets", assets)
        return JSONArray().put(rel) to { _: String -> """{"files":[$manifestFiles]}""".toByteArray() }
    }

    private val entry = """{"env":"E","version":"v1","file":"E-v1-abc1234.bin","size":3,"sha256":"ab",
        "rescue":"E-v1-abc1234-rescue.bin","rescue_size":5,"rescue_sha256":"CD"}"""

    @Test
    fun rescueIsParsed() {
        val (rels, fetch) = release(entry)
        val f = Releases.parseReleases("o/r", rels, fetch).single()
        assertTrue(f.hasRescue)
        assertEquals("E-v1-abc1234-rescue.bin", f.rescue)
        assertEquals(5, f.rescueSize)
        assertEquals("cd", f.rescueSha256)
        assertEquals("http://r", f.rescueUrl)
    }

    @Test
    fun noRescueWithoutItsAssetOrInOlderManifests() {
        val (rels, fetch) = release(entry, withRescueAsset = false)
        assertFalse(Releases.parseReleases("o/r", rels, fetch).single().hasRescue)
        val (rels2, fetch2) = release("""{"env":"E","version":"v1","file":"E-v1-abc1234.bin","size":3,"sha256":"ab"}""")
        assertFalse(Releases.parseReleases("o/r", rels2, fetch2).single().hasRescue)
    }

    @Test
    fun beginAndInfoFlags() {
        val b = OtaProtocol.begin(1000, 2000, ByteArray(32), OtaProtocol.NOTHING_SHA, 128, SideRadio.DEFAULT, 90,
            inPlace = false, rescue = true)
        assertEquals(OtaProtocol.BEGIN_RESCUE, b[87].toInt())
        assertEquals("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", hex(OtaProtocol.NOTHING_SHA))
        val i = OtaProtocol.Info(1, 0, OtaProtocol.FLAG_ENABLED or OtaProtocol.FLAG_RESCUE_CAN, 1, ByteArray(32), 1, 0, "")
        assertTrue(i.rescueCan && !i.rescueOk && !i.rescue)
        val r = OtaProtocol.Info(1, 0, OtaProtocol.FLAG_RESCUE, 0, OtaProtocol.NOTHING_SHA, 1, 0, "rescue-v1|E")
        assertTrue(r.rescue)
        assertEquals("E", OtaProtocol.parseIdent(r.ident).board)
    }
}
