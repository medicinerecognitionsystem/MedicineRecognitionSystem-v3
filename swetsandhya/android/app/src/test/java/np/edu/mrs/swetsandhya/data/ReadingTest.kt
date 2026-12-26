package np.edu.mrs.swetsandhya.data

import np.edu.mrs.swetsandhya.data.Reading.Outcome
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class ReadingTest {
    private fun reading(status: String, medicines: String = "[]", lines: String = "[]", message: String = "") =
        Reading.fromJson(
            JSONObject(
                """{"status": "$status", "message": "$message", "medicines": $medicines,
                    "uncertain": [], "lines": $lines}""",
            ),
        )

    @Test
    fun `names are there at once, with their labels still to come`() {
        val found = reading(
            "found",
            """[{"name": "Paracetamol", "confidence": 94, "matchedBy": "ingredient",
                 "printedAs": "paracetamo"},
                {"name": "Caffeine", "confidence": 100, "matchedBy": "brand", "printedAs": "x"}]""",
        )

        assertEquals(Outcome.FOUND, found.outcome)
        val (first, second) = found.result.medicines
        assertEquals("Paracetamol", first.genericName)
        assertTrue(first.isUnclear)
        assertFalse(second.isUnclear)
        assertTrue(first.isLabelPending && second.isLabelPending)
        assertFalse(first.isLabelUnreachable)
    }

    @Test
    fun `other outcomes`() {
        val unsure = reading("uncertain", message = "Could be X or Y. Check the packet")
        assertEquals(Outcome.UNCERTAIN, unsure.outcome)
        assertEquals("Could be X or Y. Check the packet", unsure.message)
        assertEquals(Outcome.NOTHING, reading("nothing").outcome)
        assertEquals(Outcome.BAD_IMAGE, reading("bad_image").outcome)
    }

    @Test
    fun `only letters count as text`() {
        assertFalse(reading("nothing").hasText)
        assertFalse(reading("nothing", lines = """[{"text": "12-3"}]""").hasText)
        assertTrue(reading("nothing", lines = """[{"text": "12-3"}, {"text": "Batch"}]""").hasText)
    }

    @Test
    fun `a timeout, a failed connection and a failing service are told apart`() {
        assertEquals(LabelProblem.TIMEOUT, Answer.Timeout.problem())
        assertEquals(LabelProblem.NO_CONNECTION, Answer.Failed.problem())
        assertEquals(LabelProblem.SERVICE, Answer.Response(503, ByteArray(0)).problem())
        assertNull(Answer.Response(200, ByteArray(0)).problem())
        assertNull(Answer.Response(404, ByteArray(0)).problem())
    }
}
