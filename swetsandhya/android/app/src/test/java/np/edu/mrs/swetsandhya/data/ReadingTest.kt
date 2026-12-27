package np.edu.mrs.swetsandhya.data

import np.edu.mrs.swetsandhya.data.Reading.Outcome
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class ReadingTest {
    private fun reading(status: String, medicines: String = "[]", lines: String = "[]", message: String = "") =
        Reading.fromJson(
            JSONObject(
                """{"status": "$status", "message": "$message", "medicines": $medicines,
                    "uncertain": [], "lines": $lines}""",
            ),
            known = { if (it == "Caffeine") Known.Nothing else Known.Described(Description("Pain", "Ulcers")) },
        )

    @Test
    fun `names come with what is known about them`() {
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
        assertEquals("Pain" to "Ulcers", first.purpose to first.warning)
        assertEquals("" to "", second.purpose to second.warning)
        assertFalse(first.isUnavailable || second.isUnavailable)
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
}
