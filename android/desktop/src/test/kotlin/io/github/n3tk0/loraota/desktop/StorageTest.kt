package io.github.n3tk0.loraota.desktop

import io.github.n3tk0.loraota.backup.Backup
import io.github.n3tk0.loraota.backup.DeviceKind
import java.nio.file.Files
import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertTrue

class StorageTest {
    @Test
    fun backupKeepsTheCompanionKey() {
        val dir = Files.createTempDirectory("mcb").toFile()
        val files = BackupFiles(dir)
        val key = ByteArray(64) { it.toByte() }
        val b = Backup(DeviceKind.COMPANION, "ab".repeat(32), "Faketec", 1_700_000_000_000, false, "v1", emptyList(), key)
        files.save(b)
        val back = files.list().single()
        assertContentEquals(key, back.privateKey)
        files.delete(back)
        assertTrue(files.list().isEmpty())
        dir.deleteRecursively()
    }

    @Test
    fun exportNameHasNoWindowsForbiddenCharacters() {
        assertEquals("a_b_c_ d", safeFileName("a/b:c? d."))
        assertEquals("backup", safeFileName("..."))
    }

    @Test
    fun windowBoundsRoundTripsAndRejectsGarbage() {
        val b = SavedWindowBounds(120f, 80f, 1280f, 820f)
        assertEquals(b, SavedWindowBounds.parse(b.format()))
        val noPos = SavedWindowBounds(null, null, 1150f, 780f)
        assertEquals(noPos, SavedWindowBounds.parse(noPos.format()))
        assertEquals(null, SavedWindowBounds.parse("10,20,100,100")) // too small
        assertEquals(null, SavedWindowBounds.parse("bad"))
    }
}
