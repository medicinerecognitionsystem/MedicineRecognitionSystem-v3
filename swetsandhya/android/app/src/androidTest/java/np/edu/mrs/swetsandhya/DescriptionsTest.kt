package np.edu.mrs.swetsandhya

import android.Manifest.permission.INTERNET
import android.content.pm.PackageManager.PERMISSION_DENIED
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import java.time.LocalDate
import np.edu.mrs.swetsandhya.data.Descriptions
import np.edu.mrs.swetsandhya.data.Known
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

/** The descriptions that come with the app, on a phone or emulator. */
@RunWith(AndroidJUnit4::class)
class DescriptionsTest {
    private val context = InstrumentationRegistry.getInstrumentation().targetContext
    private val descriptions = Descriptions(context)

    @Test
    fun describesAnIngredientByTheNameOnThePacket() {
        val paracetamol = descriptions.of("Paracetamol") as Known.Described
        assertTrue(paracetamol.description.purpose, "pain reliever" in paracetamol.description.purpose)
        assertTrue("acetaminophen" !in paracetamol.description.warning.lowercase())
        assertEquals(Known.Nothing, descriptions.of("Not a medicine"))
    }

    @Test
    fun knowsItsAge() = assertTrue(descriptions.date!! > LocalDate.of(2026, 12, 1))

    @Test
    fun opensAgain() = assertTrue(Descriptions(context).of("Ibuprofen") is Known.Described)

    @Test
    fun theAppCannotUseTheInternet() =
        assertEquals(PERMISSION_DENIED, context.checkSelfPermission(INTERNET))
}
