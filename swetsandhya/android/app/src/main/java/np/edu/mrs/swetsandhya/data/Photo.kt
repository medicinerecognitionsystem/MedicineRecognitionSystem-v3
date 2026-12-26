package np.edu.mrs.swetsandhya.data

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.ImageDecoder
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.geometry.Size
import java.io.ByteArrayOutputStream
import java.io.IOException
import java.nio.ByteBuffer
import kotlin.math.max

/** An image format the core can read. */
enum class ImageFormat {
    JPEG,
    PNG,
    WEBP,
    ;

    companion object {
        /** Identifies image bytes by their signature. */
        fun of(bytes: ByteArray): ImageFormat? = when {
            bytes.hasAt(0, 0xFF, 0xD8, 0xFF) -> JPEG
            bytes.hasAt(0, 0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A) -> PNG
            // "RIFF", four length bytes, "WEBP".
            bytes.hasAt(0, 0x52, 0x49, 0x46, 0x46) &&
                bytes.hasAt(8, 0x57, 0x45, 0x42, 0x50) -> WEBP
            else -> null
        }

        private fun ByteArray.hasAt(offset: Int, vararg expected: Int): Boolean =
            size >= offset + expected.size &&
                expected.indices.all { this[offset + it] == expected[it].toByte() }
    }
}

/** Image bytes ready for the core. */
class Photo(val bytes: ByteArray, val format: ImageFormat) : Picture {
    /** The photo at screen size, or null if it cannot be drawn. */
    fun preview(): Bitmap? = try {
        decode(bytes, PREVIEW_EDGE)
    } catch (_: IOException) {
        null
    }

    /**
     * The part of the photo that [area] picks, given the size of the upright
     * photo. Null if there is no such part or the photo cannot be decoded.
     */
    fun crop(area: (Size) -> Rect?): Photo? = try {
        val whole = decode(bytes, CROP_EDGE)
        area(Size(whole.width.toFloat(), whole.height.toFloat()))?.let { part ->
            val left = part.left.toInt().coerceIn(0, whole.width - 1)
            val top = part.top.toInt().coerceIn(0, whole.height - 1)
            val width = part.width.toInt().coerceIn(1, whole.width - left)
            val height = part.height.toInt().coerceIn(1, whole.height - top)
            Photo(compress(Bitmap.createBitmap(whole, left, top, width, height)), ImageFormat.JPEG)
        }
    } catch (_: IOException) {
        null
    }

    /**
     * A copy with its longest side at [READING_EDGE], which is read much faster.
     * Null if the photo is no larger than that, or cannot be decoded. Not packed as a
     * file again: that took longer than shrinking.
     */
    fun shrunk(): Pixels? {
        val whole = try {
            decode(bytes, CROP_EDGE)
        } catch (_: IOException) {
            return null
        }
        val pixels = Pixels(IntArray(whole.width * whole.height), whole.width, whole.height)
        whole.getPixels(pixels.values, 0, whole.width, 0, 0, whole.width, whole.height)
        whole.recycle()
        return pixels.shrunk(READING_EDGE)
    }

    /** Too dark or too blurry to read, or null. Takes milliseconds. */
    fun flaw(): PhotoFlaw? {
        val bitmap = try {
            decode(bytes, LUMA_EDGE)
        } catch (_: IOException) {
            return null
        }
        val pixels = IntArray(bitmap.width * bitmap.height)
        bitmap.getPixels(pixels, 0, bitmap.width, 0, 0, bitmap.width, bitmap.height)
        for (index in pixels.indices) {
            val pixel = pixels[index]
            pixels[index] = (299 * (pixel shr 16 and 0xFF) + 587 * (pixel shr 8 and 0xFF) +
                114 * (pixel and 0xFF)) / 1000
        }
        return Luma(pixels, bitmap.width, bitmap.height).flaw()
    }

    companion object {
        /**
         * The longest side of what is read first. On the 143 comparison photos this
         * lost one of 136 right names and gave no wrong one.
         */
        const val READING_EDGE = 1000

        /** The longest side of the copy that is checked for flaws. */
        const val LUMA_EDGE = 640

        /** The core opens a photo in full, and needs 3 bytes for each pixel. */
        private const val MAX_PIXELS = 25_000_000L

        private const val MAX_EDGE = 3000
        private const val PREVIEW_EDGE = 1600
        // Decoded in full, a 50 MP gallery photo would need 200 MB.
        private const val CROP_EDGE = 4096
        private const val JPEG_QUALITY = 90

        /**
         * Passes through anything the core can read, and converts the rest
         * (HEIC, or a photo over the limit) to JPEG.
         *
         * @throws IOException if the bytes are not a readable image.
         */
        fun from(bytes: ByteArray): Photo {
            val format = ImageFormat.of(bytes)
            if (format != null && pixels(bytes) <= MAX_PIXELS) return Photo(bytes, format)
            return Photo(toJpeg(bytes), ImageFormat.JPEG)
        }

        private fun pixels(bytes: ByteArray): Long {
            val size = BitmapFactory.Options().apply { inJustDecodeBounds = true }
            BitmapFactory.decodeByteArray(bytes, 0, bytes.size, size)
            return size.outWidth.toLong() * size.outHeight
        }

        private fun toJpeg(bytes: ByteArray): ByteArray = compress(decode(bytes, MAX_EDGE))

        private fun compress(bitmap: Bitmap): ByteArray {
            val output = ByteArrayOutputStream()
            bitmap.compress(Bitmap.CompressFormat.JPEG, JPEG_QUALITY, output)
            bitmap.recycle()
            return output.toByteArray()
        }

        /** Decodes with the photo's orientation applied, no larger than [maxEdge]. */
        private fun decode(bytes: ByteArray, maxEdge: Int): Bitmap {
            val source = ImageDecoder.createSource(ByteBuffer.wrap(bytes))
            return ImageDecoder.decodeBitmap(source) { decoder, info, _ ->
                decoder.allocator = ImageDecoder.ALLOCATOR_SOFTWARE
                val longest = max(info.size.width, info.size.height)
                if (longest > maxEdge) {
                    val scale = maxEdge.toDouble() / longest
                    decoder.setTargetSize(
                        max(1, (info.size.width * scale).toInt()),
                        max(1, (info.size.height * scale).toInt()),
                    )
                }
            }
        }
    }
}
