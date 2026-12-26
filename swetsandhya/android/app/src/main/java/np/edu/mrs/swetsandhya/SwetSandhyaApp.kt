package np.edu.mrs.swetsandhya

import android.app.Application
import kotlin.concurrent.thread
import np.edu.mrs.swetsandhya.data.MedicineCore

class SwetSandhyaApp : Application() {
    val core by lazy { MedicineCore(this) }

    /** Away from the screen for a while, or the phone is short of memory. */
    override fun onTrimMemory(level: Int) {
        super.onTrimMemory(level)
        if (level >= TRIM_MEMORY_BACKGROUND) letGo()
    }

    override fun onLowMemory() {
        super.onLowMemory()
        letGo()
    }

    // It can have to wait for the models to finish loading.
    private fun letGo() {
        thread { core.letGo() }
    }
}
