package np.edu.mrs.swetsandhya.data

import kotlin.math.max
import kotlin.math.min

/** Something the core can read. */
sealed interface Picture

/** Pixels as Android has them, one Int each, row by row. */
class Pixels(val values: IntArray, val width: Int, val height: Int) : Picture

/**
 * The picture with its longest side at most [longest], or null if it is no longer
 * than that already. Every new pixel is the average of the area it covers, which
 * keeps small print readable where picking single pixels would break it up.
 * The result has no transparency.
 */
fun Pixels.shrunk(longest: Int): Pixels? {
    val edge = max(width, height)
    if (edge <= longest) return null
    val newWidth = max(1, (width * longest.toDouble() / edge + 0.5).toInt())
    val newHeight = max(1, (height * longest.toDouble() / edge + 0.5).toInt())
    val columns = Shares(width, newWidth)
    val rows = Shares(height, newHeight)

    val out = IntArray(newWidth * newHeight)
    val row = FloatArray(newWidth * 3)
    val sums = FloatArray(newWidth * 3)
    for (y in 0 until height) {
        row.fill(0f)
        for (x in 0 until width) {
            val pixel = values[y * width + x]
            row.addPixel(columns.first[x], pixel, columns.share[x])
            if (columns.rest[x] > 0f) row.addPixel(columns.first[x] + 1, pixel, columns.rest[x])
        }
        for (i in row.indices) sums[i] += row[i] * rows.share[y]
        val target = rows.first[y]
        if (y == height - 1 || rows.first[y + 1] != target || rows.rest[y] > 0f) {
            sums.writeRow(out, target * newWidth)
            for (i in row.indices) sums[i] = row[i] * rows.rest[y]
        }
    }
    return Pixels(out, newWidth, newHeight)
}

/** How [from] old pixels are shared out over [to] new ones. One reaches two at most. */
private class Shares(from: Int, to: Int) {
    /** The new pixel that each old one starts in. */
    val first = IntArray(from)

    /** Its part of that new pixel, and of the next one. */
    val share = FloatArray(from)
    val rest = FloatArray(from)

    init {
        for (old in 0 until from) {
            // In units of 1 / (from * to), so that nothing is rounded.
            val start = old.toLong() * to
            val end = start + to
            val target = (start / from).toInt()
            val border = (target + 1L) * from
            first[old] = target
            share[old] = (min(end, border) - start).toFloat() / from
            rest[old] = max(0L, end - border).toFloat() / from
        }
    }
}

private fun FloatArray.addPixel(at: Int, pixel: Int, share: Float) {
    this[at * 3] += (pixel shr 16 and 0xFF) * share
    this[at * 3 + 1] += (pixel shr 8 and 0xFF) * share
    this[at * 3 + 2] += (pixel and 0xFF) * share
}

private fun FloatArray.writeRow(out: IntArray, start: Int) {
    for (x in 0 until size / 3) {
        fun level(colour: Int) = (this[x * 3 + colour] + 0.5f).toInt().coerceIn(0, 255)
        out[start + x] = 0xFF shl 24 or (level(0) shl 16) or (level(1) shl 8) or level(2)
    }
}
