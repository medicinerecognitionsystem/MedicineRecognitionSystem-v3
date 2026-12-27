package np.edu.mrs.swetsandhya.data

import org.json.JSONArray
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class ScanResultTest {
    @Test
    fun `descriptions that cannot be opened are told apart from none`() {
        val names = JSONArray("""[{"name": "Ibuprofen", "confidence": 91}, {"name": "Aspirin"}]""")
        val (first, second) = ScanResult.of(names) {
            if (it == "Ibuprofen") Known.Unavailable else Known.Nothing
        }.medicines

        assertTrue(first.isUnclear && first.isUnavailable)
        assertFalse(second.isUnclear || second.isUnavailable)
        assertFalse(first.hasPurpose || first.hasWarning || second.hasPurpose || second.hasWarning)
    }

    @Test
    fun `what is shown keeps its place`() {
        fun result(vararg names: String) = ScanResult(names.map { Medicine(it, "", "") })

        assertEquals(listOf("B", "A", "C"), result("A", "C", "B").inOrderOf(listOf("B", "A")).names)
    }

    private fun purpose(text: String) = Medicine("X", text, "")
    private fun warning(text: String) = Medicine("X", "", text)

    @Test
    fun `the purpose drops its own label`() {
        assertEquals(
            "Pain reliever/fever reducer",
            purpose("Purpose pain reliever/fever reducer").purposeText,
        )
        assertEquals("Antacid", purpose("Purposes: antacid").purposeText)
        assertEquals("Pain reliever", purpose("Pain reliever").purposeText)
        assertEquals("", purpose("").purposeText)
    }

    @Test
    fun `do not use moves from the text to the title`() {
        val medicine = warning("Do not use if you have ever had an allergic reaction")

        assertEquals("Do not use", medicine.warningTitle)
        assertEquals("If you have ever had an allergic reaction", medicine.warningText)
    }

    @Test
    fun `any other warning is untouched`() {
        for (text in listOf("Liver warning: contains acetaminophen", "Do not use")) {
            assertEquals("Warning", warning(text).warningTitle)
            assertEquals(text, warning(text).warningText)
        }
    }

    @Test
    fun `only a short purpose fits beside the photo`() {
        fun fits(purpose: String) = Medicine("Ibuprofen", purpose, "").hasShortPurpose

        assertTrue(fits("Purpose Pain reliever/fever reducer"))
        assertFalse(fits(""))
        assertFalse(fits("Pain reliever\nFever reducer"))
        assertFalse(fits("Amlodipine besylate tablets are indicated for the treatment of hypertension"))
    }
}
