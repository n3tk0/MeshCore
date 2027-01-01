package io.github.n3tk0.loraota.desktop

import io.github.n3tk0.loraota.ota.Change
import io.github.n3tk0.loraota.ota.WhatsNew
import org.json.JSONArray
import java.io.File
import java.net.URI
import java.net.http.HttpClient
import java.net.http.HttpRequest
import java.net.http.HttpResponse
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.security.MessageDigest
import java.time.Duration

/** A published Windows program release (tag windows-app-v*) with its installer. */
data class AppRelease(
    val version: String,
    val page: String,
    val msiUrl: String?,
    val msiSize: Long,
    /** SHA-256 of the .msi as GitHub reports it (hex), when it does. */
    val msiSha256: String?,
    /** The final versions on the same page of releases and their texts, newest first. */
    val history: List<Pair<String, String>> = emptyList(),
) {
    /** What is new after [running], the skipped versions too. */
    fun changesSince(running: String): List<Change> = history
        .filter { Update.compareVersions(it.first, running) > 0 && Update.compareVersions(it.first, version) <= 0 }
        .flatMap { WhatsNew.fromReleaseText(it.second).orEmpty() }.distinct()
}

/** Looking for a newer version of the program on GitHub and downloading its installer. */
object Update {
    const val TAG_PREFIX = "windows-app-v"
    private const val API = "https://api.github.com/repos/n3tk0/MeshCore/releases"
    private const val PAGE_SIZE = 100

    /** The running version: given by the build (build.gradle.kts) or by jpackage; null when unknown. */
    val runningVersion: String? get() = System.getProperty("meshcore.version") ?: System.getProperty("jpackage.app-version")

    /** "1.2.3" as numbers; null when it does not start with a number. */
    fun parseVersion(v: String): List<Int>? {
        val m = Regex("^v?(\\d+(?:\\.\\d+)*)").find(v.trim()) ?: return null
        return m.groupValues[1].split('.').map { it.toIntOrNull() ?: return null }
    }

    /** Negative, zero or positive as [a] is older than, the same as or newer than [b]; missing parts are 0. */
    fun compareVersions(a: String, b: String): Int {
        val x = parseVersion(a).orEmpty()
        val y = parseVersion(b).orEmpty()
        for (i in 0 until maxOf(x.size, y.size)) {
            val c = x.getOrElse(i) { 0 }.compareTo(y.getOrElse(i) { 0 })
            if (c != 0) return c
        }
        return 0
    }

    /** The newest final (no draft, no pre-release) Windows release in one page of GitHub's release list. */
    fun newest(json: String): AppRelease? {
        val list = JSONArray(json)
        var best: AppRelease? = null
        val texts = ArrayList<Pair<String, String>>()
        for (i in 0 until list.length()) {
            val o = list.getJSONObject(i)
            val tag = o.optString("tag_name")
            if (!tag.startsWith(TAG_PREFIX) || o.optBoolean("draft") || o.optBoolean("prerelease")) continue
            val version = tag.removePrefix(TAG_PREFIX)
            if (parseVersion(version) == null) continue
            texts.add(version to o.optString("body"))
            if ((best != null && compareVersions(version, best.version) <= 0)) continue
            val assets = o.optJSONArray("assets") ?: JSONArray()
            val msi = (0 until assets.length()).map { assets.getJSONObject(it) }
                .firstOrNull { it.optString("name").endsWith(".msi", ignoreCase = true) }
            best = AppRelease(
                version,
                o.optString("html_url"),
                msi?.optString("browser_download_url")?.takeIf { it.startsWith("https://github.com/") },
                msi?.optLong("size") ?: 0L,
                msi?.optString("digest")?.takeIf { it.startsWith("sha256:") }?.removePrefix("sha256:"),
            )
        }
        return best?.copy(history = texts.sortedWith { a, b -> compareVersions(b.first, a.first) })
    }

    private fun client() = HttpClient.newBuilder().followRedirects(HttpClient.Redirect.NORMAL)
        .connectTimeout(Duration.ofSeconds(15)).build()

    private fun request(url: String) = HttpRequest.newBuilder(URI.create(url))
        .header("User-Agent", "MeshCoreService").timeout(Duration.ofSeconds(30))

    /** Blocking. The newest Windows release (firmware releases share the list, so a few pages are looked at). */
    fun fetchNewest(): AppRelease? {
        val http = client()
        for (page in 1..3) {
            val res = http.send(request("$API?per_page=$PAGE_SIZE&page=$page")
                .header("Accept", "application/vnd.github+json").build(), HttpResponse.BodyHandlers.ofString())
            if (res.statusCode() != 200) throw Exception("GitHub: HTTP ${res.statusCode()}")
            newest(res.body())?.let { return it }
            if (JSONArray(res.body()).length() < PAGE_SIZE) break
        }
        return null
    }

    /**
     * Blocking. The release's .msi into a new temporary folder; size and SHA-256 are checked before it gets its
     * name. [progress] is called with (bytes so far, total); it may throw to stop the download.
     */
    fun download(r: AppRelease, progress: (Long, Long) -> Unit): File {
        val url = r.msiUrl ?: throw Exception("no .msi")
        val dir = Files.createTempDirectory("meshcore-update").toFile()
        val part = File(dir, "download.part")
        try {
            val res = client().send(request(url).build(), HttpResponse.BodyHandlers.ofInputStream())
            res.body().use { input ->
                if (res.statusCode() != 200) throw Exception("GitHub: HTTP ${res.statusCode()}")
                val sha = MessageDigest.getInstance("SHA-256")
                var done = 0L
                part.outputStream().use { out ->
                    val buf = ByteArray(64 * 1024)
                    while (true) {
                        val n = input.read(buf)
                        if (n < 0) break
                        out.write(buf, 0, n)
                        sha.update(buf, 0, n)
                        done += n
                        progress(done, r.msiSize)
                    }
                }
                if (r.msiSize > 0 && done != r.msiSize) throw Exception("incomplete download ($done / ${r.msiSize} B)")
                val got = sha.digest().joinToString("") { "%02x".format(it) }
                if (r.msiSha256 != null && !got.equals(r.msiSha256, ignoreCase = true)) throw Exception("SHA-256 mismatch")
            }
            val msi = File(dir, "MeshCoreService-${r.version.filter { it.isDigit() || it == '.' }}.msi")
            Files.move(part.toPath(), msi.toPath(), StandardCopyOption.REPLACE_EXISTING)
            return msi
        } catch (e: Throwable) {
            part.delete()
            dir.delete()
            throw e
        }
    }
}
