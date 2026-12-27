package np.edu.mrs.swetsandhya.data

import android.content.Context
import android.database.sqlite.SQLiteDatabase
import android.database.sqlite.SQLiteException
import android.util.Log
import java.io.File
import java.io.IOException
import java.time.LocalDate

/** What an ingredient is for and who should not use it. Blank means that its label had none. */
data class Description(val purpose: String, val warning: String)

/** What the app knows about one ingredient. */
sealed interface Known {
    data class Described(val description: Description) : Known
    data object Nothing : Known

    /** The descriptions could not be opened, which is not the same as none. */
    data object Unavailable : Known
}

/**
 * The descriptions that come with the app, in an SQLite file made by the core's
 * `tools/descriptions`. The internet is never needed, and new descriptions come with a new
 * version of the app.
 */
class Descriptions(private val context: Context) {
    private var opened: SQLiteDatabase? = null

    /** The day of the openFDA labels they were made from. Null if they cannot be opened. */
    val date: LocalDate? by lazy {
        reading { db -> db.first("SELECT value FROM about WHERE key = 'date'") { LocalDate.parse(it[0]) } }
    }

    /** [name] as the core gives it, in any case. */
    fun of(name: String): Known = reading { db ->
        db.first("SELECT purpose, do_not_use FROM ingredient WHERE name = ?", name.lowercase()) {
            Known.Described(Description(it[0], it[1]))
        } ?: Known.Nothing
    } ?: Known.Unavailable

    private fun <T> reading(block: (SQLiteDatabase) -> T?): T? = try {
        block(database())
    } catch (error: IOException) {
        Log.e(TAG, "The descriptions cannot be copied", error)
        null
    } catch (error: SQLiteException) {
        Log.e(TAG, "The descriptions cannot be read", error)
        null
    }

    private fun <T> SQLiteDatabase.first(query: String, vararg values: String, block: (List<String>) -> T): T? =
        rawQuery(query, values).use { row ->
            if (row.moveToFirst()) block(List(row.columnCount, row::getString)) else null
        }

    /** SQLite needs a file of its own, so it is copied out of the app once after each installation. */
    @Synchronized
    private fun database(): SQLiteDatabase = opened ?: run {
        val folder = File(context.noBackupFilesDir, "descriptions")
        val installed = context.packageManager.getPackageInfo(context.packageName, 0).lastUpdateTime
        val file = File(folder, "$installed.db")
        if (!file.exists()) {
            folder.deleteRecursively()
            if (!folder.mkdirs()) throw IOException("No folder for the descriptions")
            // Under its own name only once it is whole.
            val unfinished = File(folder, "unfinished")
            context.assets.open(ASSET).use { from -> unfinished.outputStream().use(from::copyTo) }
            if (!unfinished.renameTo(file)) throw IOException("The descriptions cannot be renamed")
            // Labels that earlier versions fetched. The file showed what was scanned.
            File(context.filesDir, "labels.json").delete()
        }
        val db = SQLiteDatabase.openDatabase(file.path, null, SQLiteDatabase.OPEN_READONLY)
        if (db.version != FORMAT) {
            db.close()
            throw SQLiteException("The descriptions have format ${db.version}")
        }
        db.also { opened = it }
    }

    private companion object {
        const val TAG = "SwetSandhya"
        const val ASSET = "ingredient_descriptions.db"

        /** As in the core's `tools/descriptions/build.py`. */
        const val FORMAT = 1
    }
}
