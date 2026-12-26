package np.edu.mrs.swetsandhya.data

import java.io.IOException
import java.net.HttpURLConnection
import java.net.SocketTimeoutException
import java.net.URL
import java.util.concurrent.Executor
import kotlin.coroutines.resume
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.asExecutor
import kotlinx.coroutines.suspendCancellableCoroutine
import kotlinx.coroutines.withTimeoutOrNull

/** The only two hosts the app ever contacts: US names, and labels. */
private val HOSTS = setOf("rxnav.nlm.nih.gov", "api.fda.gov")

fun isLabelService(url: URL): Boolean =
    url.protocol == "https" && url.host.lowercase() in HOSTS && url.port in listOf(-1, 443)

/** Fetches what the core asks for, and nothing from anywhere else. */
class LabelWeb(
    private val isAllowed: (URL) -> Boolean = ::isLabelService,
    private val threads: Executor = Dispatchers.IO.asExecutor(),
) {
    /**
     * The limit covers everything from finding the address to the last byte. A
     * limit on each wait would not do: openFDA has trickled for over a minute.
     * The thread that waits is left behind, because some waits cannot be stopped.
     */
    suspend fun get(url: String, timeoutMillis: Int): Answer =
        withTimeoutOrNull(timeoutMillis.toLong()) {
            suspendCancellableCoroutine { waiting ->
                val download = Download(URL(url), timeoutMillis)
                waiting.invokeOnCancellation { threads.execute(download::cancel) }
                threads.execute { waiting.resume(download.run()) }
            }
        } ?: Answer.Timeout

    private inner class Download(private val url: URL, private val timeoutMillis: Int) {
        @Volatile
        private var connection: HttpURLConnection? = null

        @Volatile
        private var isCancelled = false

        fun cancel() {
            isCancelled = true
            connection?.disconnect()
        }

        fun run(): Answer = try {
            follow(url, MAX_REDIRECTS)
        } catch (_: SocketTimeoutException) {
            Answer.Timeout
        } catch (_: IOException) {
            Answer.Failed
        }

        /** Redirects are followed here, so that they cannot lead to another host. */
        private fun follow(url: URL, redirectsLeft: Int): Answer {
            if (isCancelled || !isAllowed(url)) return Answer.Failed
            val connection = url.openConnection() as HttpURLConnection
            this.connection = connection
            connection.instanceFollowRedirects = false
            connection.connectTimeout = timeoutMillis
            connection.readTimeout = timeoutMillis
            connection.useCaches = false
            connection.setRequestProperty("Accept", "application/json")
            // Android's own text names the phone's model.
            connection.setRequestProperty("User-Agent", "SwetSandhya")

            // Android unzips the answer itself.
            val status = connection.responseCode
            if (status <= 0) return Answer.Failed
            val body = (if (status < 400) connection.inputStream else connection.errorStream)
                ?.use { it.readBytes() } ?: ByteArray(0)
            // Cut off. The length is unknown for an answer that came zipped.
            if (connection.contentLengthLong > body.size) return Answer.Failed
            val target = connection.getHeaderField("Location")
            if (status !in REDIRECTS || target == null) return Answer.Response(status, body)
            return if (redirectsLeft == 0) Answer.Failed else follow(URL(url, target), redirectsLeft - 1)
        }
    }

    private companion object {
        const val MAX_REDIRECTS = 5
        val REDIRECTS = listOf(301, 302, 303, 307, 308)
    }
}
