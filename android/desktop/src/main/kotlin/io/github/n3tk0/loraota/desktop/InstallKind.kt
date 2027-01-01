package io.github.n3tk0.loraota.desktop

import com.sun.jna.Native
import com.sun.jna.WString
import com.sun.jna.ptr.IntByReference
import com.sun.jna.win32.StdCallLibrary

/** Was this copy put here by the .msi, or is it the portable .zip (which msiexec must not be run for)? */
object InstallKind {
    /** The installer's upgrade code (build.gradle.kts, upgradeUuid). */
    private const val UPGRADE_CODE = "{6F0D3C52-8F4E-4B8E-9A43-3D1F5E8A2C71}"

    private interface Msi : StdCallLibrary {
        fun MsiEnumRelatedProductsW(upgradeCode: WString, reserved: Int, index: Int, product: CharArray): Int
        fun MsiGetProductInfoW(product: WString, property: WString, value: CharArray, length: IntByReference): Int
    }

    val isInstalled: Boolean by lazy {
        AppDirs.isWindows && decide(
            System.getProperty("jpackage.app-path"),
            runCatching { installLocations() }.getOrNull(),
            listOfNotNull(System.getenv("ProgramFiles"), System.getenv("ProgramFiles(x86)")),
            System.getenv("LOCALAPPDATA")?.let { "$it\\MeshCoreService" },
        )
    }

    /** InstallLocation of each installed product of ours (empty text when the installer left it out). */
    private fun installLocations(): List<String> {
        val msi = Native.load("msi", Msi::class.java)
        val out = ArrayList<String>()
        for (i in 0 until 16) {
            val code = CharArray(39)
            if (msi.MsiEnumRelatedProductsW(WString(UPGRADE_CODE), 0, i, code) != 0) break
            val value = CharArray(1024)
            val len = IntByReference(value.size)
            val ok = msi.MsiGetProductInfoW(WString(Native.toString(code)), WString("InstallLocation"), value, len) == 0
            out.add(if (ok) String(value, 0, len.value) else "")
        }
        return out
    }

    /**
     * [exe] is the running launcher (null: not a packaged build), [locations] what Windows Installer knows (null:
     * it could not be asked). Without a location the usual install folders decide.
     */
    fun decide(exe: String?, locations: List<String>?, programFiles: List<String>, perUserDir: String?): Boolean {
        if (exe == null) return false
        fun norm(p: String) = p.replace('/', '\\').trimEnd('\\').lowercase()
        val dir = norm(exe).substringBeforeLast('\\')
        val usual = programFiles.any { dir.startsWith(norm(it) + "\\") } || (perUserDir != null && dir == norm(perUserDir))
        if (locations == null) return usual
        if (locations.any { it.isNotBlank() && norm(it) == dir }) return true
        return locations.isNotEmpty() && locations.all { it.isBlank() } && usual
    }
}
