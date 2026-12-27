package np.edu.mrs.swetsandhya

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import java.io.ByteArrayOutputStream
import np.edu.mrs.swetsandhya.data.Known
import np.edu.mrs.swetsandhya.data.NativeCore
import np.edu.mrs.swetsandhya.data.NativeSteps
import np.edu.mrs.swetsandhya.data.Photo
import np.edu.mrs.swetsandhya.data.Pixels
import np.edu.mrs.swetsandhya.data.Reading
import np.edu.mrs.swetsandhya.data.Reading.Outcome
import org.json.JSONObject
import org.junit.AfterClass
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.BeforeClass
import org.junit.Test
import org.junit.runner.RunWith

/** The real core through JNI, on a phone or emulator. Needs no network. */
@RunWith(AndroidJUnit4::class)
class NativeCoreTest {
    companion object {
        private lateinit var core: NativeCore

        @BeforeClass
        @JvmStatic
        fun open() {
            core = NativeCore.open(InstrumentationRegistry.getInstrumentation().targetContext.assets)
        }

        @AfterClass
        @JvmStatic
        fun close() = core.close()
    }

    private fun photoOf(vararg lines: String): ByteArray {
        val bitmap = Bitmap.createBitmap(900, 160 * lines.size + 80, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(bitmap).apply { drawColor(Color.WHITE) }
        val paint = Paint(Paint.ANTI_ALIAS_FLAG).apply { textSize = 90f }
        lines.forEachIndexed { index, line -> canvas.drawText(line, 40f, 150f + 160 * index, paint) }
        return ByteArrayOutputStream().also { bitmap.compress(Bitmap.CompressFormat.JPEG, 90, it) }.toByteArray()
    }

    private fun reading(photo: ByteArray) = core.scan(photo).let { Reading.fromJson(JSONObject(it.json)) { Known.Nothing } }

    @Test
    fun readsAName() {
        assertEquals("Ibuprofen", reading(photoOf("Ibuprofen 400 mg", "Tablets")).result.names.single())
    }

    /** Characters that the small recognition model knows and the tiny one does not. */
    private val rare = "壘巣毎濶疊磾籲"

    /** More lines than are read in the first step, [title] in large print and [rare] in the smallest. */
    private fun manyLines(title: String = "Ibuprofen"): ByteArray {
        val bitmap = Bitmap.createBitmap(1400, 1500, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(bitmap).apply { drawColor(Color.WHITE) }
        val paint = Paint(Paint.ANTI_ALIAS_FLAG)
        canvas.drawText(title, 40f, 150f, paint.apply { textSize = 120f })
        paint.textSize = 44f
        for (line in 0 until 18) canvas.drawText("Keep out of the reach of children $line", 40f, 250f + line * 62, paint)
        canvas.drawText(rare, 40f, 1430f, paint.apply { textSize = 32f })
        return ByteArrayOutputStream().also { bitmap.compress(Bitmap.CompressFormat.PNG, 100, it) }.toByteArray()
    }

    /** The status of the first step, and all text that the second one adds up to. */
    private fun statusAndText(photo: ByteArray): Pair<String, String> = core.steps(Photo.from(photo)).use { steps ->
        val first = JSONObject(steps.first()!!.json)
        assertTrue(steps.hasMore())
        assertFalse(first.getJSONArray("lines").toString().any { it in rare })
        first.getString("status") to JSONObject(steps.full()!!.json).getJSONArray("lines").toString()
    }

    @Test
    fun theTinyModelReadsTheRestAfterAName() {
        val (status, text) = statusAndText(manyLines())
        assertEquals("found", status)
        assertTrue(text, "children" in text)
        assertFalse(text, text.any { it in rare })
    }

    @Test
    fun theSmallModelReadsTheRestWithoutAName() {
        val (status, text) = statusAndText(manyLines("Packet"))
        assertEquals("nothing", status)
        assertTrue(text, text.count { it in rare } >= 3)
    }

    @Test
    fun readsTheLargestLinesFirst() = core.steps(Photo.from(manyLines())).use { steps ->
        val first = JSONObject(steps.first()!!.json)
        assertEquals("found", first.getString("status"))
        assertTrue(steps.hasMore())
        val full = JSONObject(steps.full()!!.json)
        assertEquals("found", full.getString("status"))
        assertTrue(full.getJSONArray("lines").length() > first.getJSONArray("lines").length())
    }

    @Test
    fun pixelsReadLikeTheirFile() {
        val file = manyLines()
        val bitmap = BitmapFactory.decodeByteArray(file, 0, file.size)
        val pixels = Pixels(IntArray(bitmap.width * bitmap.height), bitmap.width, bitmap.height)
        bitmap.getPixels(pixels.values, 0, bitmap.width, 0, 0, bitmap.width, bitmap.height)

        fun textOf(steps: NativeSteps) = steps.use { it.first(); it.full()!!.json }
        assertEquals(textOf(core.steps(Photo.from(file))), textOf(core.steps(pixels)))
    }

    @Test
    fun stoppedStepsGiveNothing() = core.steps(Photo.from(manyLines())).use { steps ->
        steps.first()
        steps.stop()
        assertNull(steps.full())
    }

    @Test
    fun tellsNothingFromNotAPhoto() {
        val blank = reading(photoOf(""))
        assertEquals(Outcome.NOTHING, blank.outcome)
        assertFalse(blank.hasText)
        assertEquals(Outcome.BAD_IMAGE, reading("not a photo".toByteArray()).outcome)
        assertEquals(Outcome.BAD_IMAGE, reading(ByteArray(0)).outcome)
    }
}
