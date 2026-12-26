package np.edu.mrs.swetsandhya

import android.os.SystemClock
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import java.io.File
import np.edu.mrs.swetsandhya.data.NativeCore
import org.json.JSONObject
import org.junit.Assume.assumeTrue
import org.junit.Test
import org.junit.runner.RunWith

/**
 * Reads the comparison photos and writes what the core found, one JSON line per
 * photo. `tools/comparison_photos.py` puts the photos there and scores the lines;
 * without photos the test is skipped.
 */
@RunWith(AndroidJUnit4::class)
class ComparisonPhotosTest {
    @Test
    fun readAll() {
        val photos = File("/data/local/tmp/mrs-photos").listFiles().orEmpty().sorted()
        assumeTrue("no photos", photos.isNotEmpty())
        val context = InstrumentationRegistry.getInstrumentation().targetContext
        val start = SystemClock.elapsedRealtime()
        val core = NativeCore.open(context.assets)
        val loading = seconds(start)

        core.use {
            core.scan(photos.first().readBytes()) // The first one is slower.
            File(context.filesDir, "comparison.jsonl").printWriter().use { out ->
                for (photo in photos) {
                    val bytes = photo.readBytes()
                    val began = SystemClock.elapsedRealtime()
                    val json = JSONObject(core.scan(bytes).json)
                    json.put("photo", photo.name).put("seconds", seconds(began))
                        .put("peak_mb", peakMegabytes()).put("loading", loading)
                    out.println(json)
                    out.flush()
                }
            }
        }
    }

    private fun seconds(since: Long) = (SystemClock.elapsedRealtime() - since) / 1000.0

    /** The most memory the process ever held. */
    private fun peakMegabytes(): Double = File("/proc/self/status").readLines()
        .first { it.startsWith("VmHWM") }.filter(Char::isDigit).toInt() / 1024.0
}
