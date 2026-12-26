package np.edu.mrs.swetsandhya.data

import android.content.res.AssetManager
import java.io.FileInputStream
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.channels.FileChannel

/** What the app asks for next while it looks up labels. */
data class LabelRequest(val url: String, val timeoutMillis: Int, val delayMillis: Int)

/** What came back. The core repeats a request that failed, but not one that took too long. */
sealed interface Answer {
    /** Any HTTP status, also 404 and 500. */
    class Response(val status: Int, val body: ByteArray) : Answer
    data object Timeout : Answer
    data object Failed : Answer
}

/**
 * The C++ core, which reads photos and chooses labels. Blocking, so for
 * background threads only. It must stay open until its lookups are closed.
 */
class NativeCore private constructor(private val handle: Long) : AutoCloseable {

    /** Reads a JPEG, PNG or WebP file. Takes seconds. */
    fun scan(file: ByteArray): NativeScan {
        val scan = Native.scan(handle, file)
        if (scan == 0L) throw IOException("The core could not read the photo")
        return NativeScan(scan)
    }

    /** Opens a photo to be read in two steps. This part is quick. */
    fun steps(picture: Picture): NativeSteps {
        val steps = when (picture) {
            is Photo -> Native.openSteps(handle, picture.bytes)
            is Pixels -> Native.openPixelSteps(handle, picture.values, picture.width, picture.height)
        }
        if (steps == 0L) throw IOException("The core could not open the photo")
        return NativeSteps(steps)
    }

    fun lookUp(scan: NativeScan) = Lookup(scan.use { Native.startLookup(handle, it) })

    /** The labels and names looked up so far, for [restore] after the next start. */
    fun saved(): String = text(Native.saveStore(handle))

    /** False if [saved] text is damaged. Nothing is changed then. */
    fun restore(saved: String): Boolean = Native.loadStore(handle, (saved + '\u0000').toByteArray())

    override fun close() = Native.close(handle)

    companion object {
        /** In the order the core expects. */
        private val FILES = listOf(
            "PP-OCRv6_det_small.onnx",
            "ch_ppocr_mobile_v2.0_cls_mobile.onnx",
            "PP-OCRv6_rec_small.onnx",
            "ingredients.txt",
            "ingredients_extra.txt",
            "brands_nepal.csv",
            // Reads the smaller lines, once the largest have given a name.
            "PP-OCRv6_rec_tiny.onnx",
        )

        /** Loads the models. Takes a moment. */
        fun open(assets: AssetManager): NativeCore =
            NativeCore(Native.open(FILES.map(assets::buffer).toTypedArray()))
    }
}

/** Models are mapped from the APK, so they are never all in Java's memory. */
private fun AssetManager.buffer(name: String): ByteBuffer {
    if (!name.endsWith(".onnx")) {
        val bytes = open(name).use { it.readBytes() }
        return ByteBuffer.allocateDirect(bytes.size).put(bytes)
    }
    return openFd(name).use { file ->
        FileInputStream(file.fileDescriptor).channel
            .map(FileChannel.MapMode.READ_ONLY, file.startOffset, file.length)
    }
}

/**
 * What the core read in one photo. It is a few kilobytes and is freed with this
 * object, so it can stay with the result on screen for another lookup.
 */
class NativeScan internal constructor(private var handle: Long) {
    val json: String = text(Native.scanJson(handle))

    @Synchronized
    internal fun <T> use(block: (Long) -> T): T = block(handle)

    @Suppress("removal", "unused")
    @Synchronized
    protected fun finalize() {
        Native.freeScan(handle)
        handle = 0
    }
}

/**
 * One photo read in two steps: its largest lines first, then the rest. Both take
 * seconds and belong on one background thread; only [stop] is for any thread.
 * They give null if the reading was stopped or failed.
 */
class NativeSteps internal constructor(private var handle: Long) : AutoCloseable {
    fun first(): NativeScan? = scanOf(Native.firstStep(handle))

    /** Whether [first] left lines unread, so that its result is an early one. */
    fun hasMore(): Boolean = Native.hasMoreSteps(handle)

    /** What all lines say together. */
    fun full(): NativeScan? = scanOf(Native.fullStep(handle))

    /** Ends the reading after the few lines it is at. Finding the lines cannot be stopped. */
    @Synchronized
    fun stop() {
        if (handle != 0L) Native.stopSteps(handle)
    }

    /** Not while [first] or [full] is still running. */
    @Synchronized
    override fun close() {
        Native.freeSteps(handle)
        handle = 0
    }

    private fun scanOf(scan: Long) = if (scan == 0L) null else NativeScan(scan)
}

/** The labels for one scan. The core says what to fetch, the app fetches it. */
class Lookup internal constructor(private val handle: Long) : AutoCloseable {
    private val limits = IntArray(2)

    /** Null when nothing is left to ask. */
    fun next(): LabelRequest? =
        Native.nextRequest(handle, limits)?.let { LabelRequest(text(it), limits[0], limits[1]) }

    fun answer(answer: Answer) = when (answer) {
        is Answer.Response -> Native.answer(handle, 0, answer.status, answer.body)
        Answer.Timeout -> Native.answer(handle, 1, 0, null)
        Answer.Failed -> Native.answer(handle, 2, 0, null)
    }

    /** Names and labels as v2's server sent them. A label still to come is "unreachable". */
    fun json(): String = text(Native.lookupJson(handle))

    override fun close() = Native.freeLookup(handle)
}

private fun text(bytes: ByteArray?): String =
    bytes?.decodeToString() ?: throw IOException("The core ran out of memory")

/** The functions of `cpp/jni.cpp`. Every Long is the address of something the core made. */
internal object Native {
    init {
        System.loadLibrary("swetsandhya")
    }

    external fun open(files: Array<ByteBuffer>): Long
    external fun close(core: Long)
    external fun saveStore(core: Long): ByteArray?
    external fun loadStore(core: Long, text: ByteArray): Boolean
    external fun scan(core: Long, file: ByteArray): Long
    external fun openSteps(core: Long, file: ByteArray): Long
    external fun openPixelSteps(core: Long, pixels: IntArray, width: Int, height: Int): Long
    external fun firstStep(steps: Long): Long
    external fun hasMoreSteps(steps: Long): Boolean
    external fun fullStep(steps: Long): Long
    external fun stopSteps(steps: Long)
    external fun freeSteps(steps: Long)
    external fun scanJson(scan: Long): ByteArray?
    external fun freeScan(scan: Long)
    external fun startLookup(core: Long, scan: Long): Long
    external fun nextRequest(lookup: Long, limits: IntArray): ByteArray?
    external fun answer(lookup: Long, outcome: Int, status: Int, body: ByteArray?)
    external fun lookupJson(lookup: Long): ByteArray?
    external fun freeLookup(lookup: Long)
}
