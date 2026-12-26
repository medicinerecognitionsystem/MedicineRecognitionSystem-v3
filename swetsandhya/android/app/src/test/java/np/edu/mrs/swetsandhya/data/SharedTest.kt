package np.edu.mrs.swetsandhya.data

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotSame
import org.junit.Assert.assertSame
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test

class SharedTest {
    private class Thing : AutoCloseable {
        var isClosed = false
        override fun close() {
            isClosed = true
        }
    }

    private var made = 0
    private val shared = Shared { made++; Thing() }

    @Test
    fun `is made once, when it is first needed`() {
        assertEquals(0, made)
        assertSame(shared.use { it }, shared.use { it })
        assertEquals(1, made)
    }

    @Test
    fun `let go while idle, it is closed, and made again when needed`() {
        val first = shared.use { it }
        shared.letGo()

        assertTrue(first.isClosed)
        assertNotSame(first, shared.use { it })
    }

    @Test
    fun `let go while in use, it is closed only afterwards`() {
        val thing = shared.use {
            shared.letGo()
            assertFalse(it.isClosed)
            it
        }
        assertTrue(thing.isClosed)
    }

    @Test
    fun `a new user keeps it`() {
        shared.use { outer ->
            shared.letGo()
            shared.use { assertSame(outer, it) }
            assertFalse(outer.isClosed)
        }
        assertEquals(1, made)
    }

    @Test
    fun `failing to make it can be tried again`() {
        var tries = 0
        val shaky = Shared { if (tries++ == 0) error("no memory") else Thing() }

        assertThrows(IllegalStateException::class.java) { shaky.use { } }
        shaky.use { assertFalse(it.isClosed) }
        assertEquals(2, tries)
    }
}
