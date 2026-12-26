package np.edu.mrs.swetsandhya.data

import java.net.InetAddress
import java.net.ServerSocket
import java.net.Socket
import java.net.URL
import kotlin.concurrent.thread
import kotlin.system.measureTimeMillis
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.delay
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/** Runs the client against a real socket that gives canned answers, one connection each. */
class LabelWebTest {
    private val server = ServerSocket(0, 5, InetAddress.getLoopbackAddress())
    private val base = "http://127.0.0.1:${server.localPort}"
    private val web = LabelWeb(isAllowed = { it.host == "127.0.0.1" })
    private val heads = mutableListOf<String>()

    @After
    fun closeServer() = server.close()

    private fun serve(vararg answers: (Socket) -> Unit) = thread(isDaemon = true) {
        for (answer in answers) {
            server.accept().use { socket ->
                val head = StringBuilder()
                while (!head.endsWith("\r\n\r\n")) head.append(socket.getInputStream().read().toChar())
                synchronized(heads) { heads += head.toString() }
                answer(socket)
            }
        }
    }

    private fun answer(status: Int, body: String, extra: String = ""): (Socket) -> Unit = {
        it.getOutputStream().write(
            "HTTP/1.1 $status X\r\n${extra}Content-Length: ${body.length}\r\nConnection: close\r\n\r\n$body"
                .toByteArray(),
        )
    }

    private fun get(url: String, timeoutMillis: Int = 5_000) = runBlocking { web.get(url, timeoutMillis) }

    @Test
    fun `any status is an answer, with its body`() {
        for (status in listOf(200, 404, 500)) {
            serve(answer(status, "text $status"))

            val response = get("$base/drug") as Answer.Response

            assertEquals(status, response.status)
            assertEquals("text $status", response.body.decodeToString())
        }
        assertTrue(heads.all { it.startsWith("GET /drug ") })
        assertTrue(heads.all { "Accept: application/json" in it && "User-Agent: SwetSandhya\r" in it })
    }

    @Test
    fun `no connection and a broken one have failed`() {
        serve({ it.getOutputStream().write("HTTP/1.1 200 X\r\nContent-Length: 9\r\n\r\nhalf".toByteArray()) })
        assertEquals(Answer.Failed, get(base))

        server.close()
        assertEquals(Answer.Failed, get(base))
    }

    @Test
    fun `silence is a timeout`() {
        serve({ Thread.sleep(2_000) })

        assertEquals(Answer.Timeout, get(base, timeoutMillis = 200))
    }

    @Test
    fun `an answer that trickles is a timeout too`() {
        serve({ socket ->
            socket.getOutputStream().write("HTTP/1.1 200 X\r\nContent-Length: 99\r\n\r\n".toByteArray())
            repeat(20) {
                Thread.sleep(100)
                socket.getOutputStream().write('.'.code)
            }
        })

        val took = measureTimeMillis { assertEquals(Answer.Timeout, get(base, timeoutMillis = 500)) }
        assertTrue("took $took ms", took < 1_500)
    }

    @Test
    fun `cancelling does not wait for the answer`() = runBlocking {
        serve({ Thread.sleep(3_000) })

        val took = measureTimeMillis {
            val job = launch { web.get(base, 5_000) }
            delay(200)
            job.cancel()
            job.join()
        }
        assertTrue("took $took ms", took < 1_500)
    }

    @Test
    fun `redirects are followed, but not to another host`() {
        serve(answer(302, "", "Location: /new\r\n"), answer(200, "here"))
        assertEquals("here", (get("$base/old") as Answer.Response).body.decodeToString())

        serve(answer(302, "", "Location: http://localhost:${server.localPort}/\r\n"))
        assertEquals(Answer.Failed, get(base))
    }

    @Test
    fun `only the two label services are contacted, and only over https`() {
        assertTrue(isLabelService(URL("https://api.fda.gov/drug/label.json?limit=3")))
        assertTrue(isLabelService(URL("https://rxnav.nlm.nih.gov/REST/rxcui.json")))
        for (other in listOf(
            "http://api.fda.gov/",
            "https://api.fda.gov:8000/",
            "https://api.fda.gov.example.com/",
            "https://api.fda.gov@example.com/",
            "https://example.com/api.fda.gov",
        )) {
            assertFalse(other, isLabelService(URL(other)))
        }
        assertEquals(Answer.Failed, runBlocking { LabelWeb().get(base, 1_000) })
        assertTrue(heads.isEmpty())
    }
}
