package io.github.n3tk0.loraota.desktop

import com.sun.jna.platform.win32.Crypt32Util
import io.github.n3tk0.loraota.KeyValue
import io.github.n3tk0.loraota.backup.Backup
import io.github.n3tk0.loraota.backup.b64Decode
import io.github.n3tk0.loraota.backup.b64Encode
import org.json.JSONObject
import java.io.File
import java.nio.file.Files
import java.nio.file.StandardCopyOption

/** Where the program keeps its files: %LOCALAPPDATA%\MeshCoreService (elsewhere ~/.meshcore-service). */
object AppDirs {
    val base: File = (System.getenv("LOCALAPPDATA")?.let { File(it, "MeshCoreService") }
        ?: File(System.getProperty("user.home"), ".meshcore-service")).apply { mkdirs() }
    /** Releases and firmware files (as the app's filesDir: Releases keeps its cache under it). */
    val cache: File = File(base, "cache").apply { mkdirs() }
    val backups: File = File(base, "backups").apply { mkdirs() }

    val isWindows = System.getProperty("os.name").lowercase().contains("win")
}

/** Writes [data] to [f] whole or not at all (a temp file renamed over it). */
fun writeAtomic(f: File, data: ByteArray) {
    val tmp = File(f.parentFile, f.name + ".tmp")
    tmp.writeBytes(data)
    try {
        Files.move(tmp.toPath(), f.toPath(), StandardCopyOption.REPLACE_EXISTING, StandardCopyOption.ATOMIC_MOVE)
    } catch (_: java.nio.file.AtomicMoveNotSupportedException) {
        // some network or FAT drives: an ordinary replace is the best they can do
        Files.move(tmp.toPath(), f.toPath(), StandardCopyOption.REPLACE_EXISTING)
    }
}

/** [KeyValue] in a JSON file: the program's settings, the companion's saved radio, saved routes. */
class FileKeyValue(private val file: File) : KeyValue {
    private val map: MutableMap<String, String> = runCatching {
        val o = JSONObject(file.readText())
        o.keySet().associateWith { o.getString(it) }.toMutableMap()
    }.getOrDefault(LinkedHashMap())

    @Synchronized override fun get(key: String): String? = map[key]
    @Synchronized fun keys(): Set<String> = map.keys.toSet()
    @Synchronized override fun put(key: String, value: String, now: Boolean) { map[key] = value; save() }
    @Synchronized override fun remove(key: String, now: Boolean) { if (map.remove(key) != null) save() }

    private fun save() = writeAtomic(file, JSONObject(map as Map<*, *>).toString(1).toByteArray())
}

/**
 * Windows DPAPI: data only this Windows user can read again (as the Android Keystore on the phone). Elsewhere
 * (a developer's Linux) plain, so the program still runs.
 */
object Dpapi {
    fun protect(data: ByteArray): ByteArray = if (AppDirs.isWindows) Crypt32Util.cryptProtectData(data) else data
    fun unprotect(data: ByteArray): ByteArray = if (AppDirs.isWindows) Crypt32Util.cryptUnprotectData(data) else data
}

/** Repeater admin passwords by public key, DPAPI-protected in settings. */
class PasswordStore(private val kv: KeyValue) {
    fun get(keyHex: String): String? = kv.get("pw.$keyHex")?.let {
        runCatching { String(Dpapi.unprotect(b64Decode(it)), Charsets.UTF_8) }.getOrNull()
    }
    fun put(keyHex: String, password: String) = kv.put("pw.$keyHex", b64Encode(Dpapi.protect(password.toByteArray())), now = true)
    fun remove(keyHex: String) = kv.remove("pw.$keyHex", now = true)
}

/**
 * The backups on this computer, one file each in backups\, DPAPI-protected whole (they hold the admin password).
 * The same JSON as on the phone inside; to move one between phone and computer use Export / Import (a file with
 * a password, the phone's format).
 */
class BackupFiles(private val dir: File = AppDirs.backups) {
    fun save(b: Backup): Backup {
        val name = "${b.kind.name.lowercase()}-${b.deviceKey.take(12)}-${b.time}.mcb"
        // the companion's identity key is not in toJson(): kept next to it under "key", inside the DPAPI file
        val o = b.toJson()
        b.privateKey?.let { o.put(KEY, b64Encode(it)) }
        writeAtomic(File(dir, name), Dpapi.protect(o.toString().toByteArray()))
        prune(b.deviceKey)
        return b.with(b.privateKey, name)
    }

    fun list(): List<Backup> = (dir.listFiles { f -> f.name.endsWith(".mcb") } ?: emptyArray()).mapNotNull { f ->
        runCatching {
            val o = JSONObject(String(Dpapi.unprotect(f.readBytes()), Charsets.UTF_8))
            val b = Backup.fromJson(o, f.name)
            if (o.has(KEY)) b.with(b64Decode(o.getString(KEY)), f.name) else b
        }.getOrNull()
    }.sortedByDescending { it.time }

    fun delete(b: Backup) {
        if (b.file.isEmpty() || b.file.contains('/') || b.file.contains('\\')) return
        File(dir, b.file).delete()
    }

    /** At most [KEEP] per device; the oldest automatic one goes first. */
    private fun prune(deviceKey: String) {
        val mine = list().filter { it.deviceKey == deviceKey }
        if (mine.size <= KEEP) return
        val drop = mine.sortedWith(compareBy<Backup>({ !it.auto }, { it.time })).take(mine.size - KEEP)
        drop.forEach { delete(it) }
    }

    companion object {
        const val KEEP = 10
        private const val KEY = "key"
    }
}
