package np.edu.mrs.swetsandhya.data

import android.content.Context
import java.io.IOException
import kotlinx.coroutines.CoroutineStart
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.awaitCancellation
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.flow
import kotlinx.coroutines.flow.flowOn
import kotlinx.coroutines.launch
import org.json.JSONObject

/**
 * Everything v2's server did, on the phone and without internet: reads the names
 * in a photo and says what they are for. One for the whole app, because the
 * models take a second to load and a few hundred megabytes to run.
 */
class MedicineCore(private val context: Context) {
    val descriptions = Descriptions(context)

    private val shared = Shared { NativeCore.open(context.assets) }

    /** Loads the models and opens the descriptions ahead of the first scan. Blocking. */
    fun prepare() {
        descriptions.date
        shared.use { }
    }

    /** Frees the models' memory until the next scan. A running scan is finished first. */
    fun letGo() = shared.letGo()

    /**
     * The names in [photo]: first those in its largest lines, if there are many
     * lines, and then all. Only the last reading counts. Cancelling stops the core.
     */
    fun read(photo: Picture): Flow<Reading> = flow {
        shared.use { core ->
            core.steps(photo).use { steps ->
                coroutineScope {
                    // The steps block this thread, so another one has to stop them.
                    val stopper = launch(start = CoroutineStart.UNDISPATCHED) {
                        try {
                            awaitCancellation()
                        } finally {
                            steps.stop()
                        }
                    }
                    val first = steps.first() ?: failed()
                    val isEarly = steps.hasMore()
                    emit(readingOf(first, isEarly))
                    if (isEarly) emit(readingOf(steps.full() ?: failed(), isEarly = false))
                    stopper.cancel()
                }
            }
        }
    }.flowOn(Dispatchers.IO)

    private fun readingOf(scan: NativeScan, isEarly: Boolean) =
        Reading.fromJson(JSONObject(scan.json), isEarly, descriptions::of)

    private suspend fun failed(): Nothing {
        currentCoroutineContext().ensureActive()
        throw IOException("The core could not read the photo")
    }
}
