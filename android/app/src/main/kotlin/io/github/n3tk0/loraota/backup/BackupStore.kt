package io.github.n3tk0.loraota.backup

import android.content.Context
import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import org.json.JSONObject
import java.io.File
import java.security.KeyStore
import java.security.SecureRandom
import javax.crypto.Cipher
import javax.crypto.KeyGenerator
import javax.crypto.Mac
import javax.crypto.SecretKey
import javax.crypto.spec.GCMParameterSpec
import javax.crypto.spec.SecretKeySpec

/**
 * The backups on this phone, one JSON file each in filesDir/backups. A companion's private key is in it
 * encrypted with a key of the Android Keystore (that key never leaves the phone). At most [KEEP] per device:
 * the oldest automatic one goes first.
 */
class BackupStore(ctx: Context) {
    private val dir = File(ctx.filesDir, "backups").apply { mkdirs() }

    private fun keystoreKey(): SecretKey {
        val ks = KeyStore.getInstance(KEYSTORE).apply { load(null) }
        (ks.getKey(ALIAS, null) as? SecretKey)?.let { return it }
        val gen = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, KEYSTORE)
        gen.init(KeyGenParameterSpec.Builder(ALIAS, KeyProperties.PURPOSE_ENCRYPT or KeyProperties.PURPOSE_DECRYPT)
            .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
            .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
            .build())
        return gen.generateKey()
    }

    private fun seal(data: ByteArray): String {
        val c = Cipher.getInstance("AES/GCM/NoPadding")
        c.init(Cipher.ENCRYPT_MODE, keystoreKey())
        return b64Encode(c.iv + c.doFinal(data))
    }

    /** Null when the Keystore key is gone (e.g. the lock screen was reset): the backup without its key. */
    private fun open(s: String): ByteArray? = runCatching {
        val bytes = b64Decode(s)
        val c = Cipher.getInstance("AES/GCM/NoPadding")
        c.init(Cipher.DECRYPT_MODE, keystoreKey(), GCMParameterSpec(128, bytes, 0, 12))
        c.doFinal(bytes, 12, bytes.size - 12)
    }.getOrNull()

    @Synchronized
    fun all(): List<Backup> = (dir.listFiles { f -> f.name.endsWith(".json") } ?: emptyArray()).mapNotNull { f ->
        runCatching {
            val o = JSONObject(f.readText())
            Backup.fromJson(o, f.name).with(o.optString("keyKs").takeIf { it.isNotEmpty() }?.let { open(it) })
        }.getOrNull()
    }.sortedByDescending { it.time }

    @Synchronized
    fun save(b: Backup): Backup {
        val safeKey = b.deviceKey.filter { it.isLetterOrDigit() || it == '_' || it == '-' }.take(12).ifEmpty { "dev" }
        val name = "${b.kind.name.lowercase()}-$safeKey-${b.time}.json"
        val o = b.toJson()
        b.privateKey?.let { o.put("keyKs", seal(it)) }
        val tmp = File(dir, "$name.tmp")
        tmp.writeText(o.toString())
        if (!tmp.renameTo(File(dir, name))) throw java.io.IOException("could not save the backup")
        trim(b.kind, b.deviceKey, keepFile = name)
        return b.with(b.privateKey, name)
    }

    @Synchronized
    fun delete(b: Backup) {
        if (b.file.isNotEmpty()) File(dir, b.file).delete()
    }

    private fun trim(kind: DeviceKind, device: String, keepFile: String = "") {
        val mine = all().filter { it.kind == kind && it.deviceKey == device }
        if (mine.size <= KEEP) return
        val candidates = mine.filter { it.file != keepFile }
        val autos = candidates.filter { it.auto }.sortedBy { it.time }
        val manual = candidates.filter { !it.auto }.sortedBy { it.time }
        for (b in (autos + manual).take(mine.size - KEEP)) delete(b)
    }

    private companion object {
        const val KEYSTORE = "AndroidKeyStore"
        const val ALIAS = "backup-key"
        const val KEEP = 10
    }
}
