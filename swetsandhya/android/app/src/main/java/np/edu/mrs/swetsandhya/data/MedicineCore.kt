package np.edu.mrs.swetsandhya.data

import android.content.Context
import android.util.AtomicFile
import android.util.Log
import java.io.File
import java.io.IOException
import kotlinx.coroutines.CoroutineStart
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.awaitCancellation
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.delay
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.flow
import kotlinx.coroutines.flow.flowOn
import kotlinx.coroutines.launch
import org.json.JSONObject

/**
 * Everything v2's server did, on the phone: reads the names in a photo, then
 * asks RxNav and openFDA for their labels. One for the whole app, because the
 * models take a second to load and a few hundred megabytes to run.
 */
class MedicineCore(private val context: Context, private val web: LabelWeb = LabelWeb()) {
    /** Labels already looked up, so that the same medicine needs no internet. */
    private val savedLabels = AtomicFile(File(context.filesDir, "labels.json"))

    private val shared = Shared {
        NativeCore.open(context.assets).also { core ->
            try {
                val text = savedLabels.readFully().decodeToString()
                if (!core.restore(text)) Log.w(TAG, "The saved labels are damaged")
            } catch (_: IOException) {
                // Nothing saved yet.
            }
        }
    }

    /** Loads the models ahead of the first scan. Blocking. */
    fun prepare() = shared.use { }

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
        Reading.fromJson(JSONObject(scan.json), isEarly, scan)

    private suspend fun failed(): Nothing {
        currentCoroutineContext().ensureActive()
        throw IOException("The core could not read the photo")
    }

    /** The labels of what was read, after every request and when all are there. */
    fun labels(reading: Reading): Flow<Labels> = flow {
        val scan = requireNotNull(reading.scan)
        shared.use { core ->
            core.lookUp(scan).use { lookup ->
                var problem: LabelProblem? = null
                var hasAsked = false
                fun soFar(isComplete: Boolean) = Labels(
                    ScanResult.fromJson(JSONObject(lookup.json()), isComplete),
                    isComplete,
                    problem,
                )
                try {
                    while (true) {
                        val request = lookup.next() ?: break
                        hasAsked = true
                        delay(request.delayMillis.toLong())
                        val answer = web.get(request.url, request.timeoutMillis)
                        problem = answer.problem() ?: problem
                        lookup.answer(answer)
                        emit(soFar(isComplete = false))
                    }
                    emit(soFar(isComplete = true))
                } finally {
                    if (hasAsked) save(core.saved())
                }
            }
        }
    }.flowOn(Dispatchers.IO)

    private fun save(labels: String) = synchronized(savedLabels) {
        try {
            val file = savedLabels.startWrite()
            try {
                file.write(labels.toByteArray())
                savedLabels.finishWrite(file)
            } catch (error: IOException) {
                savedLabels.failWrite(file)
                throw error
            }
        } catch (error: IOException) {
            // They are looked up again next time.
            Log.w(TAG, "Could not save the labels", error)
        }
    }

    private companion object {
        const val TAG = "SwetSandhya"
    }
}
