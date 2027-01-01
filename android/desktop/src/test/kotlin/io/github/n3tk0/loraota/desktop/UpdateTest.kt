package io.github.n3tk0.loraota.desktop

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNull
import kotlin.test.assertTrue

class UpdateTest {
    @Test
    fun versionsCompareAsNumbers() {
        assertTrue(Update.compareVersions("1.0.10", "1.0.9") > 0)
        assertTrue(Update.compareVersions("1.2", "1.10.0") < 0)
        assertEquals(0, Update.compareVersions("1.2", "1.2.0"))
        assertEquals(0, Update.compareVersions("v1.2.3-rc1", "1.2.3"))
        assertNull(Update.parseVersion("latest"))
    }

    @Test
    fun newestFinalWindowsReleaseIsPicked() {
        fun release(tag: String, extra: String = "", assets: String = "") =
            """{"tag_name":"$tag","html_url":"https://github.com/n3tk0/MeshCore/releases/tag/$tag",$extra"assets":[$assets]}"""
        val msi = """{"name":"MeshCoreService-1.10.0.msi","size":5,"digest":"sha256:ab",""" +
            """"browser_download_url":"https://github.com/n3tk0/MeshCore/releases/download/x/a.msi"}"""
        val json = "[" + listOf(
            release("repeater-v9.0.0"),
            release("windows-app-v1.9.0"),
            release("windows-app-v1.10.0", assets = msi),
            release("windows-app-v2.0.0", "\"prerelease\":true,"),
            release("windows-app-v3.0.0", "\"draft\":true,"),
        ).joinToString(",") + "]"
        val r = Update.newest(json)!!
        assertEquals("1.10.0", r.version)
        assertEquals(5L, r.msiSize)
        assertEquals("ab", r.msiSha256)
        assertTrue(r.msiUrl!!.endsWith("a.msi"))
        assertNull(Update.newest("[]"))
    }

    @Test
    fun changesOfSkippedVersionsAreTogether() {
        fun release(v: String, change: String) = """{"tag_name":"windows-app-v$v","assets":[],""" +
            """"body":"## Какво е ново\n\n- $change bg (#1)\n\n## What's new\n\n- $change en (#1)\n\nno signature"}"""
        val r = Update.newest("[" + release("1.3.0", "c") + "," + release("1.1.0", "a") + "," + release("1.2.0", "b") + "]")!!
        assertEquals(listOf("c en", "b en"), r.changesSince("1.1.0").map { it.en })
        assertEquals(emptyList(), r.changesSince("1.3.0"))
    }

    @Test
    fun portableCopyIsNotTakenForInstalled() {
        val pf = listOf("C:\\Program Files")
        val user = "C:\\Users\\u\\AppData\\Local\\MeshCoreService"
        val exe = "$user\\MeshCoreService.exe"
        assertTrue(InstallKind.decide(exe, listOf("$user\\"), pf, user))
        assertTrue(InstallKind.decide(exe, listOf(""), pf, user))
        assertFalse(InstallKind.decide(exe, emptyList(), pf, user))
        assertFalse(InstallKind.decide("D:\\zip\\MeshCoreService.exe", listOf(user), pf, user))
        assertFalse(InstallKind.decide(null, listOf(user), pf, user))
        assertTrue(InstallKind.decide("C:\\Program Files\\MeshCoreService\\MeshCoreService.exe", null, pf, user))
    }
}
