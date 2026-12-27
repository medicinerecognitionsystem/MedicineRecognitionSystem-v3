package np.edu.mrs.swetsandhya.data

import android.content.res.AssetManager
import java.io.FileInputStream
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.channels.FileChannel

/**
 * The C++ core, which reads photos. Blocking, so for background threads only.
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

/** What the core read in one photo. */
class NativeScan internal constructor(handle: Long) {
    val json: String = try {
        text(Native.scanJson(handle))
    } finally {
        Native.freeScan(handle)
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

private fun text(bytes: ByteArray?): String =
    bytes?.decodeToString() ?: throw IOException("The core ran out of memory")

/** The functions of `cpp/jni.cpp`. Every Long is the address of something the core made. */
internal object Native {
    init {
        System.loadLibrary("swetsandhya")
    }

    external fun open(files: Array<ByteBuffer>): Long
    external fun close(core: Long)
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
}
