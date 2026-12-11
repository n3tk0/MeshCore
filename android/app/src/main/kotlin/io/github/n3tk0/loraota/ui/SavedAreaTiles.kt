package io.github.n3tk0.loraota.ui

import android.content.ContentValues
import android.content.Context
import android.database.sqlite.SQLiteDatabase
import android.graphics.drawable.Drawable
import org.osmdroid.tileprovider.modules.IFilesystemCache
import org.osmdroid.tileprovider.modules.SqlTileWriter
import org.osmdroid.tileprovider.tilesource.ITileSource
import java.io.File
import java.io.InputStream

/**
 * The map areas the user saved for offline use, in a file of their own next to osmdroid's browsing cache. Browsing tiles
 * are trimmed to 100 MB by osmdroid; this file is never trimmed, only deleted by the user. It has the table layout of
 * osmdroid's own cache, so a map finds it by itself among the archives in the osmdroid folder (the extension decides).
 */
internal object SavedAreaTiles {
    const val FILE_NAME = "saved_areas.sqlite"

    fun file(ctx: Context): File = File(File(ctx.filesDir, "osmdroid").apply { mkdirs() }, FILE_NAME)

    /** What the saved areas take on disk. */
    fun bytes(ctx: Context): Long = file(ctx).takeIf { it.exists() }?.length() ?: 0L

    /** Deletes the saved areas; true when nothing is left. */
    fun clear(ctx: Context): Boolean {
        val f = file(ctx)
        File(f.path + "-journal").delete()
        return !f.exists() || f.delete()
    }

    /** The place the area downloader writes to; [IFilesystemCache.onDetach] closes it. */
    fun writer(ctx: Context): IFilesystemCache = Writer(file(ctx))

    private class Writer(f: File) : IFilesystemCache {
        private val db: SQLiteDatabase = SQLiteDatabase.openOrCreateDatabase(f, null).also {
            it.execSQL(
                "CREATE TABLE IF NOT EXISTS tiles (key INTEGER, provider TEXT, tile BLOB, expires INTEGER, " +
                    "PRIMARY KEY (key, provider))",
            )
        }

        @Synchronized
        override fun saveFile(src: ITileSource, index: Long, data: InputStream, expires: Long?): Boolean = try {
            val cv = ContentValues().apply {
                put("key", SqlTileWriter.getIndex(index))
                put("provider", src.name())
                put("tile", data.readBytes())
                put("expires", expires ?: Long.MAX_VALUE)
            }
            db.replaceOrThrow("tiles", null, cv) >= 0
        } catch (_: Exception) {
            false
        }

        @Synchronized
        override fun exists(src: ITileSource, index: Long): Boolean = try {
            db.rawQuery(
                "SELECT 1 FROM tiles WHERE key = ? AND provider = ?",
                arrayOf(SqlTileWriter.getIndex(index).toString(), src.name()),
            ).use { it.moveToFirst() }
        } catch (_: Exception) {
            false
        }

        @Synchronized
        override fun onDetach() {
            runCatching { db.close() }
        }

        @Synchronized
        override fun remove(src: ITileSource, index: Long): Boolean = try {
            db.delete("tiles", "key = ? AND provider = ?", arrayOf(SqlTileWriter.getIndex(index).toString(), src.name())) > 0
        } catch (_: Exception) {
            false
        }

        override fun getExpirationTimestamp(src: ITileSource, index: Long): Long? = null

        override fun loadTile(src: ITileSource, index: Long): Drawable? = null
    }
}
