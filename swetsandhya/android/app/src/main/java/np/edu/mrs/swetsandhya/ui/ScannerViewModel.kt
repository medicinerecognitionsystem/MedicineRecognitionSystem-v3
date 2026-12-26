package np.edu.mrs.swetsandhya.ui

import android.graphics.Bitmap
import android.util.Log
import androidx.compose.ui.geometry.Rect
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import java.io.IOException
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.receiveAsFlow
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import np.edu.mrs.swetsandhya.data.LabelProblem
import np.edu.mrs.swetsandhya.data.Labels
import np.edu.mrs.swetsandhya.data.Medicine
import np.edu.mrs.swetsandhya.data.Photo
import np.edu.mrs.swetsandhya.data.PhotoFlaw
import np.edu.mrs.swetsandhya.data.Picture
import np.edu.mrs.swetsandhya.data.Reading
import np.edu.mrs.swetsandhya.data.ScanResult
import np.edu.mrs.swetsandhya.data.spokenAdditions
import np.edu.mrs.swetsandhya.data.spokenLabels
import np.edu.mrs.swetsandhya.data.spokenNames

private const val TAG = "SwetSandhya"

/** A few words for the person scanning. */
data class Message(
    val text: String,
    /** The photo was held back, and [ScannerViewModel.scanAnyway] would read it. */
    val canScanAnyway: Boolean = false,
)

class PickedPhoto(val photo: Photo, val preview: Bitmap)

sealed interface ScanState {
    data object Idle : ScanState

    data object Scanning : ScanState

    /**
     * The first names come from the largest lines and stay; others can still be
     * added while the [rest] is read. What the medicines are for and their warnings
     * follow when openFDA has answered.
     */
    data class Done(
        val reading: Reading,
        val photo: Photo,
        val result: ScanResult = reading.result,
        val isLookingUp: Boolean = true,
        /** Why a label is missing. */
        val problem: LabelProblem? = null,
        /** Null if all lines were read at once. */
        val rest: Rest? = null,
        /** Names that came with the rest. */
        val added: List<String> = emptyList(),
    ) : ScanState {
        val canTryAgain: Boolean
            get() = !isLookingUp && rest != Rest.READING && result.medicines.any(Medicine::isLabelUnreachable)
    }

    /** Whether the phone is reading a photo, which takes all it has. */
    val isReading: Boolean
        get() = this is Scanning || (this is Done && rest == Rest.READING)

    /** The smaller lines of the packet. */
    enum class Rest { READING, READ, FAILED }

    /** No medicine, or no certain one. Stays, with the photo, until it is closed. */
    data class Unresolved(val message: String, val photo: Photo) : ScanState
}

/**
 * The scan itself: photo in, medicines or a message out. Whether the camera is
 * usable is separate and lives in the screen, so a failed gallery scan returns
 * to whatever the camera was already showing.
 */
class ScannerViewModel(
    /** Reads the names in a photo, on the phone. Early ones can come before the last. */
    private val readNames: (Picture) -> Flow<Reading>,
    /** Looks up what was read, on the internet. */
    private val labelsOf: (Reading) -> Flow<Labels>,
    private val flawOf: (Photo) -> PhotoFlaw? = { null },
    /** A smaller copy that is faster to read, or null if the photo is small already. */
    private val shrink: (Photo) -> Picture? = { null },
    private val io: CoroutineDispatcher = Dispatchers.IO,
) : ViewModel() {

    private val _state = MutableStateFlow<ScanState>(ScanState.Idle)
    val state: StateFlow<ScanState> = _state.asStateFlow()

    private val _messages = Channel<Message>(Channel.BUFFERED)
    val messages = _messages.receiveAsFlow()

    private val _taken = MutableStateFlow<Photo?>(null)

    /** The photo being read, to show instead of the camera, which is off meanwhile. */
    val taken: StateFlow<Photo?> = _taken.asStateFlow()

    /** For when the camera is back. Not while a photo is being read. */
    fun forgetTaken() {
        _taken.value = null
    }

    /**
     * Scans the bytes [read] provides. A smaller copy is read first: of the part
     * that [closeUp] gives, or else of the photo. Only if no medicine is found in
     * it, the whole photo is read in full. A dark or blurred photo
     * is not read at first. Ignored while another scan is running.
     */
    fun scan(closeUp: (Photo) -> Photo? = { null }, read: suspend () -> ByteArray) =
        scan(closeUp, isChecked = true, read)

    /** Reads the photo that was held back, whatever is wrong with it. */
    fun scanAnyway() {
        val (photo, closeUp) = heldBack ?: return
        scan(closeUp, isChecked = false) { photo.bytes }
    }

    private val _picked = MutableStateFlow<PickedPhoto?>(null)

    /** A gallery photo waiting for someone to choose the part to scan. */
    val picked: StateFlow<PickedPhoto?> = _picked.asStateFlow()

    /** Opens the photo [read] provides for cropping. */
    fun pick(read: () -> ByteArray) {
        viewModelScope.launch {
            _picked.value = try {
                withContext(io) {
                    val photo = Photo.from(read())
                    photo.preview()?.let { PickedPhoto(photo, it) }
                }
            } catch (_: IOException) {
                null
            }
            if (_picked.value == null) say("Couldn't open that photo")
        }
    }

    fun cancelPick() {
        _picked.value = null
    }

    /**
     * Scans only the chosen [part] of the picked photo, given in shares of its
     * width and height. What was left out is never read: it may be another
     * medicine.
     */
    fun scanPicked(part: Rect) {
        val photo = _picked.value?.photo ?: return
        _picked.value = null
        scan {
            if (part == WHOLE) {
                photo.bytes
            } else {
                val chosen = photo.crop {
                    Rect(
                        part.left * it.width,
                        part.top * it.height,
                        part.right * it.width,
                        part.bottom * it.height,
                    )
                }
                chosen?.bytes ?: throw IOException("Could not crop")
            }
        }
    }

    private var heldBack: Pair<Photo, (Photo) -> Photo?>? = null

    private var job: Job? = null

    private fun scan(
        closeUp: (Photo) -> Photo?,
        isChecked: Boolean,
        read: suspend () -> ByteArray,
    ) {
        if (_state.value is ScanState.Scanning) return
        // It may still be looking up the last result.
        job?.cancel()
        _state.value = ScanState.Scanning
        _taken.value = null
        heldBack = null

        job = viewModelScope.launch {
            try {
                val photo = withContext(io) { Photo.from(read()) }
                _taken.value = photo
                val part = withContext(io) { closeUp(photo) }
                val flaw = if (isChecked) withContext(io) { flawOf(part ?: photo) } else null
                if (flaw != null) {
                    heldBack = photo to closeUp
                    _messages.send(Message(flaw.advice, canScanAnyway = true))
                    _state.value = ScanState.Idle
                } else {
                    identify(photo, part)
                }
            } catch (error: PhotoCaptureException) {
                Log.w(TAG, "No photo", error)
                giveUp("Couldn't take the photo")
            } catch (error: ReadingException) {
                Log.w(TAG, "Not read", error)
                giveUp("Couldn't read the photo. Try again")
            } catch (_: IOException) {
                giveUp("Couldn't open that photo")
            }
        }
    }

    private suspend fun giveUp(message: String) {
        say(message)
        _state.value = ScanState.Idle
    }

    private suspend fun say(text: String) = _messages.send(Message(text))

    private suspend fun identify(photo: Photo, part: Photo?) {
        val shown = part ?: photo
        val small = withContext(io) { orReadingException { shrink(shown) } }
        val isAllRead = part == null && small == null
        if (show(small ?: shown, shown, isLast = isAllRead)) return
        _state.value = ScanState.Scanning
        say("Taking a little longer")
        show(photo, photo, isLast = true)
    }

    /**
     * Reads [photo] and shows what it says beside [shown]. The first names are looked
     * up while the rest is still being read. False, with nothing shown, if no
     * medicine is found and this [isLast] is not the last try.
     */
    private suspend fun show(photo: Picture, shown: Photo, isLast: Boolean): Boolean = coroutineScope {
        var early: Reading? = null
        var lookup: Job? = null
        var full: Reading? = null
        try {
            orReadingException {
                readNames(photo).collect { reading ->
                    if (!reading.isEarly) {
                        full = reading
                    } else if (reading.outcome == Reading.Outcome.FOUND) {
                        early = reading
                        _state.value = ScanState.Done(reading, shown, rest = ScanState.Rest.READING)
                        lookup = launch { lookUp(reading) }
                    }
                }
            }
        } catch (error: ReadingException) {
            if (early == null) throw error
            // The names that were read are right. Say that there may be more.
            Log.w(TAG, "The rest was not read", error)
            update { it.copy(rest = ScanState.Rest.FAILED) }
            return@coroutineScope true
        }

        val reading = full ?: throw ReadingException(IllegalStateException("no reading"))
        if (reading.outcome != Reading.Outcome.FOUND) {
            lookup?.cancel()
            if (reading.outcome == Reading.Outcome.NOTHING && !isLast) return@coroutineScope false
            _state.value = unresolved(reading, shown)
        } else if (early == null) {
            _state.value = ScanState.Done(reading, shown)
            lookUp(reading)
        } else {
            val hasSameNames = reading.names == early?.names
            update {
                val labels = it.result.medicines.filter { one -> hasSameNames || one.isLabelAnswered }
                it.copy(
                    reading = reading,
                    result = reading.result.inOrderOf(it.result.names).withLabels(labels),
                    isLookingUp = it.isLookingUp || !hasSameNames,
                    problem = if (hasSameNames) it.problem else null,
                    rest = ScanState.Rest.READ,
                    added = reading.result.names - it.result.names.toSet(),
                )
            }
            if (!hasSameNames) {
                // Its answers are kept by the core, so nothing is fetched twice.
                lookup?.join()
                lookUp(reading)
            }
        }
        true
    }

    private fun unresolved(reading: Reading, photo: Photo): ScanState = when (reading.outcome) {
        Reading.Outcome.UNCERTAIN -> ScanState.Unresolved(reading.message, photo)
        Reading.Outcome.BAD_IMAGE -> throw IOException("Not a photo")
        else -> ScanState.Unresolved(
            if (reading.hasText) "No medicine found. Move closer" else "No text found. Move closer",
            photo,
        )
    }

    /** Changes the result on screen, if it is still there. */
    private fun update(change: (ScanState.Done) -> ScanState.Done) {
        (_state.value as? ScanState.Done)?.let { _state.value = change(it) }
    }

    private inline fun <T> orReadingException(block: () -> T): T = try {
        block()
    } catch (error: CancellationException) {
        throw error
    } catch (error: Exception) {
        throw ReadingException(error)
    } catch (error: OutOfMemoryError) {
        throw ReadingException(error)
    }

    /**
     * Fills in the labels of [reading] as they arrive. The names stay whatever
     * happens. If more names were read since, the rest is left to their own lookup.
     */
    private suspend fun lookUp(reading: Reading) {
        fun show(medicines: List<Medicine>, isComplete: Boolean, problem: LabelProblem?) = update {
            val isForAll = it.reading.names == reading.names
            val labels = medicines.filter { one -> one.isLabelAnswered || (isForAll && !one.isLabelPending) }
            it.copy(
                result = it.result.withLabels(labels),
                isLookingUp = !(isComplete && isForAll),
                problem = if (isForAll) problem else null,
            )
        }
        try {
            labelsOf(reading).collect { show(it.result.medicines, it.isComplete, it.problem) }
        } catch (error: CancellationException) {
            throw error
        } catch (error: Exception) {
            Log.w(TAG, "No labels", error)
            update {
                if (it.reading.names != reading.names) return@update it
                it.copy(
                    result = it.result.withoutPendingLabels(),
                    isLookingUp = false,
                    problem = LabelProblem.SERVICE,
                )
            }
        }
    }

    /** Looks up the labels that could not be reached once more. The photo is not read again. */
    fun tryLabelsAgain() {
        val done = (_state.value as? ScanState.Done)?.takeIf { it.canTryAgain } ?: return
        val waiting = done.copy(
            result = done.result.withLabelsPendingAgain(),
            isLookingUp = true,
            problem = null,
        )
        _state.value = waiting
        job = viewModelScope.launch { lookUp(waiting.reading) }
    }

    private var lastSaid: Photo? = null
    private var said = emptyList<Medicine>()

    /** Whether this scan is being shown for the first time, not after a rotation. */
    fun isNew(shown: ScanState.Done): Boolean = shown.photo !== lastSaid

    /**
     * What to read aloud now: the first names, any that are added, and each label
     * when it is there. Every sentence is given once, also after a rotation or
     * another try.
     */
    fun sentencesToSay(shown: ScanState.Done): List<String> {
        if (isNew(shown)) said = emptyList()
        lastSaid = shown.photo
        // How well a name was read can change with the rest, and is no news.
        val medicines = shown.result.medicines
        val saidNames = said.map(Medicine::genericName).distinct()
        val added = medicines.filter { it.genericName !in saidNames }
        val names = when {
            added.isEmpty() -> emptyList()
            saidNames.isEmpty() || !shown.result.names.containsAll(saidNames) -> shown.result.spokenNames()
            else -> spokenAdditions(added)
        }
        val labels = shown.result.spokenLabels(
            except = medicines.filter { it.copy(confidence = null) in said },
        )
        said = said + medicines.map { it.copy(confidence = null) }
        return names + labels
    }

    /** Closes the result, or gives up on the scan that is running. */
    fun scanAgain() {
        job?.cancel()
        _state.value = ScanState.Idle
    }
}

/** The camera failed to deliver a photo. */
class PhotoCaptureException(cause: Throwable) : Exception(cause)

/** The core failed, which says nothing about the photo. */
private class ReadingException(cause: Throwable) : Exception(cause)
