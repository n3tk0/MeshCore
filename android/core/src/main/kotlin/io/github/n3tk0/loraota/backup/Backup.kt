package io.github.n3tk0.loraota.backup

import org.json.JSONArray
import org.json.JSONObject

/** What a backup is of: a companion (over Bluetooth) or a repeater (over LoRa, its console). */
enum class DeviceKind { COMPANION, REPEATER }

/**
 * One thing kept: [group] is one of the GROUP_ names, [id] says which (a setting's name, a slot, a key).
 * [incomplete]: what was read is not all of it (a list the repeater's reply buffer or a lost message cut short).
 */
data class BackupItem(val group: String, val id: String, val label: String, val value: String, val incomplete: Boolean = false) {
    val ref get() = "$group/$id"

    companion object {
        const val GROUP_KEY = "key"           // the identity: value = the public key (the private one is kept apart)
        const val GROUP_SETTING = "setting"
        const val GROUP_CHANNEL = "channel"   // id = slot, value = hex of name (32) + secret (16)
        const val GROUP_CONTACT = "contact"   // id = public key, value = hex of the contact's frame
        const val KEY_ID = "identity"
    }
}

/**
 * The settings of one device at one time. [privateKey]: the companion's 64-byte identity, only in memory
 * (on the phone it is encrypted, see [BackupStore]).
 */
class Backup(
    val kind: DeviceKind,
    val deviceKey: String,   // the device's public key, hex
    val deviceName: String,
    val time: Long,
    val auto: Boolean,       // made before a flash or an update, not by the user
    val firmware: String,
    val items: List<BackupItem>,
    val privateKey: ByteArray? = null,
    val file: String = "",   // its name on the phone, once kept
    /**
     * A repeater's `get cfghash` when everything it gives out was read whole (null: not known, or a part is missing): a
     * later backup with the same hash is this one again, with no read (see [RepeaterBackup.cfgHash]).
     */
    val cfgHash: String? = null,
) {
    fun count(group: String) = items.count { it.group == group }

    /** Some item (a filter list or setting of a repeater) is only partly in this backup. */
    val hasIncomplete get() = items.any { it.incomplete }

    /** Without the private key: what goes in the JSON (the key is added encrypted, one way or another). */
    fun toJson(): JSONObject = JSONObject()
        .put("format", FORMAT)
        .put("kind", kind.name.lowercase())
        .put("device", deviceKey)
        .put("name", deviceName)
        .put("time", time)
        .put("auto", auto)
        .put("firmware", firmware)
        .also { o -> cfgHash?.let { o.put("cfghash", it) } }
        .put("items", JSONArray().also { a ->
            for (i in items) a.put(JSONObject().put("g", i.group).put("id", i.id).put("label", i.label).put("v", i.value).also { o -> if (i.incomplete) o.put("inc", true) })
        })

    fun with(privateKey: ByteArray?, file: String = this.file) =
        Backup(kind, deviceKey, deviceName, time, auto, firmware, items, privateKey, file, cfgHash)

    companion object {
        const val FORMAT = 1

        /** The JSON of [toJson]; the key is the caller's to read. Throws on anything else. */
        fun fromJson(o: JSONObject, file: String = ""): Backup {
            require(o.optInt("format") == FORMAT) { "format" }
            val kind = DeviceKind.valueOf(o.getString("kind").uppercase())
            val a = o.getJSONArray("items")
            val items = (0 until a.length()).map {
                val i = a.getJSONObject(it)
                BackupItem(i.getString("g"), i.getString("id"), i.optString("label"), i.getString("v"), i.optBoolean("inc"))
            }
            return Backup(kind, o.getString("device"), o.optString("name"), o.getLong("time"), o.optBoolean("auto"),
                o.optString("firmware"), items, null, file, o.optString("cfghash").takeIf { it.isNotEmpty() })
        }
    }
}

/** One difference between a backup and the device now; [current] null: the device does not have it. */
class DiffRow(val item: BackupItem, val current: String?)

object BackupDiff {
    /**
     * What a restore would change. A contact counts only when it is gone (its route and last advert change
     * all the time); a channel or setting when its value differs. Things the device has and the backup
     * does not are left alone.
     */
    fun diff(backup: List<BackupItem>, now: List<BackupItem>): List<DiffRow> {
        val cur = now.associateBy { it.ref }
        return backup.mapNotNull { b ->
            val c = cur[b.ref]
            when {
                b.group == BackupItem.GROUP_CONTACT -> if (c == null) DiffRow(b, null) else null
                c?.value != b.value -> DiffRow(b, c?.value)
                else -> null
            }
        }
    }
}
