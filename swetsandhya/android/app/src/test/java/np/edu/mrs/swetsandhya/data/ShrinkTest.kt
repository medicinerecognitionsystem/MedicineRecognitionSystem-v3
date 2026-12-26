package np.edu.mrs.swetsandhya.data

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class ShrinkTest {
    private fun grey(level: Int) = 0xFF shl 24 or (level shl 16) or (level shl 8) or level
    private fun row(vararg levels: Int) = Pixels(IntArray(levels.size) { grey(levels[it]) }, levels.size, 1)
    private fun Pixels.levels() = IntArray(values.size) { values[it] and 0xFF }

    @Test
    fun `never enlarges`() {
        assertNull(Pixels(IntArray(1000 * 600), 1000, 600).shrunk(1000))
        assertNull(Pixels(IntArray(600 * 1000), 600, 1000).shrunk(1000))
    }

    @Test
    fun `the longest side gets the size, and the shape stays`() {
        val wide = Pixels(IntArray(2122 * 1463), 2122, 1463).shrunk(1000)!!
        assertEquals(listOf(1000, 689), listOf(wide.width, wide.height))
        val tall = Pixels(IntArray(900 * 1600), 900, 1600).shrunk(1000)!!
        assertEquals(listOf(563, 1000), listOf(tall.width, tall.height))
        assertEquals(1, Pixels(IntArray(3000), 3000, 1).shrunk(1000)!!.height)
    }

    @Test
    fun `a new pixel is the average of the area it covers`() {
        assertArrayEquals(intArrayOf(50, 200), row(0, 100, 200, 200).shrunk(2)!!.levels())
        // The middle one of three belongs half to each side.
        assertArrayEquals(intArrayOf(30, 120), row(0, 90, 135).shrunk(2)!!.levels())
    }

    @Test
    fun `rows are averaged like columns, and colours stay apart`() {
        val red = 0xFFFF0000.toInt()
        val blue = 0xFF0000FF.toInt()
        val small = Pixels(intArrayOf(red, red, blue, blue, red, red, red, red), 2, 4).shrunk(2)!!
        assertEquals(listOf(1, 2), listOf(small.width, small.height))
        assertEquals(listOf(0xFF800080.toInt(), red), small.values.toList())
    }

    @Test
    fun `an even picture stays even at any size`() {
        for ((width, height) in listOf(1601 to 1199, 1003 to 1001, 1999 to 7)) {
            val small = Pixels(IntArray(width * height) { grey(137) }, width, height).shrunk(1000)!!
            assertTrue(small.levels().all { it == 137 })
        }
    }
}
