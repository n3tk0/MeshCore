package io.github.n3tk0.loraota.ota

import io.github.n3tk0.loraota.github.AppRelease
import io.github.n3tk0.loraota.github.AppUpdater
import io.github.n3tk0.loraota.github.BuildWatcher
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.nio.file.Files
import kotlin.test.BeforeTest
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertNull

/** What is new in a firmware (ota-manifest.json "changes") and in the app (the text of its release). */
class WhatsNewTest {
    private lateinit var dir: File

    @BeforeTest
    fun empty() {
        dir = Files.createTempDirectory("wn").toFile()
        WhatsNew.clear(dir)
    }

    private fun manifest(part: String, vararg releases: Pair<String, List<String>>) = JSONObject().put(part, JSONArray().apply {
        for ((v, l) in releases) put(JSONObject().put("version", v).put("changes", JSONArray().apply {
            l.forEach { put(JSONObject().put("pr", 1).put("bg", "$it бг").put("en", it)) }
        }))
    })

    private fun fw(release: String, env: String = "Xiao_nrf52_repeater") = FirmwareFile(release, env, "v", "f.bin", 1, "s", "u")
    private fun en(f: FirmwareFile, running: String?) = WhatsNew.of(f, running).map { it.textFor("en") }

    @Test
    fun skippedReleasesAddUp() {
        WhatsNew.put(listOf(manifest("repeater", "v1.19.0-r13" to listOf("c", "d"), "v1.19.0-r12" to listOf("b"), "v1.19.0-r11" to listOf("a"))))
        val r13 = fw("repeaters-v1.19.0-r13")
        assertEquals(listOf("c", "d", "b"), en(r13, "v1.19.0-r11"))
        assertEquals(listOf("c", "d", "b"), en(r13, "v1.19.0-r11-883441b"))
        assertEquals(listOf("c", "d"), en(r13, "v1.19.0-r12"))
        assertEquals(emptyList(), en(r13, "v1.19.0-r13"))
        // the end of a companion's version is cut off
        assertEquals(listOf("c", "d", "b"), en(r13, "v1.19.0-r11-88344"))
        // a release of a few boards is not the full one with the same version
        assertEquals(emptyList(), en(fw("xiao-repeater-v1.19.0-r13"), "v1.19.0-r12"))
        // unknown, stock, or before the list: only its own
        for (v in listOf(null, "", "v1.19.0", "main-883441b", "v1.18.0-r4")) assertEquals(listOf("c", "d"), en(r13, v), "$v")
        assertEquals(listOf("b"), en(fw("repeaters-v1.19.0-r12"), "v1.19.0-r11"))
        // another part, another repository's release
        assertEquals(emptyList(), en(fw("repeaters-v1.19.0-r13", "Faketec_v5_companion_radio_ble"), null))
        assertEquals(emptyList(), en(fw("repeater-v1.19.0"), null))
        assertEquals("c бг", WhatsNew.of(r13, "v1.19.0-r12").first().textFor("bg"))
    }

    @Test
    fun listsOfSeveralReleasesJoinAndTheNewestTextWins() {
        WhatsNew.put(listOf(
            manifest("repeater", "r3" to listOf("c"), "r2" to listOf("fixed")),
            manifest("repeater", "r2" to listOf("typo"), "r1" to listOf("a")),
        ))
        assertEquals(listOf("c", "fixed"), en(fw("r3"), "r1"))
        WhatsNew.save(dir)
        WhatsNew.load(Files.createTempDirectory("wn2").toFile())
        val kept = File(dir, "whats-new.json").readBytes()
        WhatsNew.clear(dir)
        assertEquals(emptyList(), en(fw("r3"), "r1"))
        File(dir, "whats-new.json").writeBytes(kept)
        WhatsNew.load(dir)
        assertEquals(listOf("c", "fixed"), en(fw("r3"), "r1"))
    }

    @Test
    fun aBuildFromTheAppIsItsRun() {
        val m = manifest("repeater", "boards-56" to listOf("new"), "v1.19.0-r11" to emptyList())
        val file = JSONObject().put("env", "Xiao_nrf52_repeater").put("changes", m).toString().toByteArray()
        WhatsNew.put(listOf(BuildWatcher.changes(mapOf("a.bin" to ByteArray(1), "a.ota.json" to file))!!))
        assertEquals(listOf("new"), en(fw("build-56"), "v1.19.0-r11"))
        assertEquals(listOf("new"), en(fw("boards-56"), null))
        assertNull(BuildWatcher.changes(mapOf("a.ota.json" to """{"env":"E"}""".toByteArray())))
    }

    @Test
    fun theManifestOfAReleaseIsRead() {
        val rel = JSONArray().put(JSONObject().put("tag_name", "repeaters-v1-r2").put("assets", JSONArray()
            .put(JSONObject().put("name", "ota-manifest.json").put("browser_download_url", "http://m"))))
        val got = ArrayList<JSONObject>()
        Releases.parseReleases("o/r", rel, { """{"files":[],"changes":{"repeater":[]}}""".toByteArray() }, onChanges = { got.add(it) })
        Releases.parseReleases("o/r", rel, { """{"files":[]}""".toByteArray() }, onChanges = { got.add(it) })
        assertEquals(1, got.size)
    }

    private val text = "## Какво е ново\n\n- Карта (#124)\n- Две (#126, #125)\n\n## What's new\n\n- A map (#124)\n- Two (#126, #125)\n\n**[Guide](x)**\n\n- not a change"

    @Test
    fun appReleaseText() {
        assertEquals(listOf(Change("Карта", "A map"), Change("Две", "Two")), WhatsNew.fromReleaseText(text))
        assertEquals(emptyList(), WhatsNew.fromReleaseText("## Какво е ново\n\nНяма описани промени.\n\n## What's new\n\nNo changes described."))
        assertNull(WhatsNew.fromReleaseText("MeshCore Service Android app v0.3.1\n- Updates repeaters"))
    }

    @Test
    fun aNewListIsSeenByTheScreens() {
        var seen = 0
        val state = androidx.compose.runtime.snapshots.Snapshot.takeSnapshot { seen++ }
        state.enter { io.github.n3tk0.loraota.ui.whatsNew(fw("r3"), "r1") }
        state.dispose()
        assertEquals(true, seen > 0)
    }

    @Test
    fun appTestBuildsBeforeAFullReleaseDoNotRepeat() {
        fun rel(v: String, t: String) = v to "## What's new\n- $t"
        val h = listOf(rel("0.3.3-build.8", "new"), rel("0.3.2", "fixed text"), rel("0.3.2-build.7", "typo"), rel("0.3.1", "old"))
        fun app(v: String, l: List<Pair<String, String>>) = AppRelease("t", v, "n", l.first().second, "a", "u", 1, "h", "d", "", l)
        assertEquals(listOf("fixed text"), app("0.3.2", h.drop(1)).changesSince("0.3.1")!!.map { it.en })
        assertEquals(listOf("new", "fixed text"), app("0.3.3-build.8", h).changesSince("0.3.1")!!.map { it.en })
        assertEquals(listOf("newer", "new"), app("0.3.3-build.9", listOf(rel("0.3.3-build.9", "newer")) + h).changesSince("0.3.2")!!.map { it.en })
    }

    @Test
    fun appChangesOfSkippedVersions() {
        fun rel(v: String, t: String) = JSONObject().put("tag_name", "lora-ota-app-v$v").put("body", t).put("assets", JSONArray()
            .put(JSONObject().put("name", "LoraOta-v$v.apk").put("browser_download_url", "https://x/$v")))
        val list = JSONArray().put(rel("0.3.4", "## What's new\n- four (#4)")).put(rel("0.3.3", "## What's new\n- three (#3)"))
            .put(rel("0.3.2", "## What's new\n- two (#2)")).put(rel("0.3.1", "- old text"))
        val latest = AppUpdater.parseLatest(list)!!
        assertEquals(listOf("four", "three"), latest.changesSince("0.3.2")!!.map { it.textFor("bg") })
        assertEquals(listOf("four", "three", "two"), latest.changesSince("0.3.1")!!.map { it.en })
        assertNull(AppUpdater.parseLatest(JSONArray().put(rel("0.3.1", "- old text")))!!.changesSince("0.3.0"))
    }
}
