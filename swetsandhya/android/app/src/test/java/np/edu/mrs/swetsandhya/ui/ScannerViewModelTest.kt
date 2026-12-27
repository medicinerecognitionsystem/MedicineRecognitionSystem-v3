package np.edu.mrs.swetsandhya.ui

import java.io.IOException
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.flow
import kotlinx.coroutines.flow.flowOf
import kotlinx.coroutines.flow.toList
import kotlinx.coroutines.launch
import kotlinx.coroutines.test.StandardTestDispatcher
import kotlinx.coroutines.test.TestScope
import kotlinx.coroutines.test.UnconfinedTestDispatcher
import kotlinx.coroutines.test.advanceUntilIdle
import kotlinx.coroutines.test.resetMain
import kotlinx.coroutines.test.runTest
import kotlinx.coroutines.test.setMain
import np.edu.mrs.swetsandhya.data.ImageFormat
import np.edu.mrs.swetsandhya.data.Medicine
import np.edu.mrs.swetsandhya.data.Photo
import np.edu.mrs.swetsandhya.data.PhotoFlaw
import np.edu.mrs.swetsandhya.data.Reading
import np.edu.mrs.swetsandhya.data.Reading.Outcome
import np.edu.mrs.swetsandhya.data.ScanResult
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertSame
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

@OptIn(ExperimentalCoroutinesApi::class)
class ScannerViewModelTest {
    private val dispatcher = StandardTestDispatcher()
    private val jpeg = byteArrayOf(0xFF.toByte(), 0xD8.toByte(), 0xFF.toByte())
    private val part = Photo(jpeg.copyOf(), ImageFormat.JPEG)

    private val labelled = ScanResult(listOf(Medicine("Ibuprofen", "Pain reliever", "Ulcers")))
    private val found = Reading(Outcome.FOUND, labelled)
    private val nothing = Reading(Outcome.NOTHING)

    @Before
    fun setMain() = Dispatchers.setMain(dispatcher)

    @After
    fun resetMain() = Dispatchers.resetMain()

    private fun viewModel(
        flaw: PhotoFlaw? = null,
        shrink: (Photo) -> Photo? = { null },
        read: (Photo) -> Reading,
    ) = ScannerViewModel({ flow { emit(read(it as Photo)) } }, { flaw }, shrink, dispatcher)

    private val ScannerViewModel.done get() = state.value as ScanState.Done

    @Test
    fun `the result stays until it is closed`() = runTest(dispatcher) {
        val viewModel = viewModel { found }

        viewModel.scan { jpeg }
        assertEquals(ScanState.Scanning, viewModel.state.value)
        advanceUntilIdle()
        assertEquals(labelled, viewModel.done.result)
        assertSame(jpeg, viewModel.done.photo.bytes)

        viewModel.scanAgain()
        assertEquals(ScanState.Idle, viewModel.state.value)
    }

    private fun medicine(name: String) = Medicine(name, "Use of $name", "")

    private fun reading(vararg names: String, isEarly: Boolean = false) =
        Reading(Outcome.FOUND, ScanResult(names.map(::medicine)), isEarly = isEarly)

    /** A scan whose steps come when the test says so. */
    private inner class Slowly {
        val readings = Channel<Reading>(Channel.UNLIMITED)
        var isReadingStopped = false
        val viewModel = ScannerViewModel(
            {
                flow {
                    try {
                        do {
                            val next = readings.receive()
                            emit(next)
                        } while (next.isEarly)
                    } catch (error: CancellationException) {
                        isReadingStopped = true
                        throw error
                    }
                }
            },
            io = dispatcher,
        ).also { it.scan { jpeg } }
    }

    @Test
    fun `the first name does not wait for the rest`() = runTest(dispatcher) {
        val scan = Slowly()
        scan.readings.send(reading("Aspirin", isEarly = true))
        advanceUntilIdle()
        assertEquals(listOf(medicine("Aspirin")), scan.viewModel.done.result.medicines)
        assertEquals(ScanState.Rest.READING, scan.viewModel.done.rest)

        scan.readings.send(reading("Aspirin"))
        advanceUntilIdle()
        assertEquals(listOf(medicine("Aspirin")), scan.viewModel.done.result.medicines)
        assertEquals(ScanState.Rest.READ, scan.viewModel.done.rest)
        assertEquals(emptyList<String>(), scan.viewModel.done.added)
    }

    @Test
    fun `a medicine that is added comes last`() = runTest(dispatcher) {
        val scan = Slowly()
        scan.readings.send(reading("Ofloxacin", isEarly = true))
        advanceUntilIdle()
        scan.readings.send(reading("Cefixime", "Ofloxacin"))
        advanceUntilIdle()

        assertEquals(listOf(medicine("Ofloxacin"), medicine("Cefixime")), scan.viewModel.done.result.medicines)
        assertEquals(listOf("Cefixime"), scan.viewModel.done.added)
    }

    @Test
    fun `the camera makes way until all lines are read, for the photo that was taken`() =
        runTest(dispatcher) {
            val scan = Slowly()
            assertTrue(scan.viewModel.state.value.isReading)
            assertEquals(null, scan.viewModel.taken.value)
            advanceUntilIdle()
            assertSame(jpeg, scan.viewModel.taken.value?.bytes)

            scan.readings.send(reading("Aspirin", isEarly = true))
            advanceUntilIdle()
            assertTrue(scan.viewModel.state.value.isReading)
            scan.readings.send(reading("Aspirin"))
            advanceUntilIdle()
            assertFalse(scan.viewModel.state.value.isReading)

            // It stays until the camera is back, and never into the next scan.
            assertSame(jpeg, scan.viewModel.taken.value?.bytes)
            scan.viewModel.scanAgain()
            scan.viewModel.scan { jpeg }
            assertEquals(null, scan.viewModel.taken.value)
        }

    @Test
    fun `an early result without a medicine shows nothing`() = runTest(dispatcher) {
        for (outcome in listOf(Outcome.NOTHING, Outcome.UNCERTAIN)) {
            val scan = Slowly()
            scan.readings.send(Reading(outcome, message = "Could be X or Y", isEarly = true))
            advanceUntilIdle()
            assertEquals(ScanState.Scanning, scan.viewModel.state.value)

            scan.readings.send(reading("Aspirin"))
            advanceUntilIdle()
            assertEquals(listOf("Aspirin"), scan.viewModel.done.result.names)
        }
    }

    @Test
    fun `closing an early result stops the reading`() = runTest(dispatcher) {
        val scan = Slowly()
        scan.readings.send(reading("Aspirin", isEarly = true))
        advanceUntilIdle()
        scan.viewModel.scanAgain()
        scan.readings.send(reading("Aspirin", "Caffeine"))
        advanceUntilIdle()

        assertTrue(scan.isReadingStopped)
        assertEquals(ScanState.Idle, scan.viewModel.state.value)
    }

    @Test
    fun `names stay when the rest cannot be read`() = runTest(dispatcher) {
        val viewModel = ScannerViewModel(
            { flow { emit(reading("Aspirin", isEarly = true)); throw IOException("core") } },
            io = dispatcher,
        )
        viewModel.scan { jpeg }
        advanceUntilIdle()

        assertEquals(listOf("Aspirin"), viewModel.done.result.names)
        assertEquals(ScanState.Rest.FAILED, viewModel.done.rest)
    }

    @Test
    fun `each sentence is read aloud once, and an added medicine without repeating the first`() =
        runTest(dispatcher) {
            val scan = Slowly()
            fun say() = scan.viewModel.sentencesToSay(scan.viewModel.done)
            val aspirin = Medicine("Aspirin", "pain reliever", "")
            val caffeine = Medicine("Caffeine", "alertness aid", "", confidence = 90)
            scan.readings.send(Reading(Outcome.FOUND, ScanResult(listOf(aspirin)), isEarly = true))
            advanceUntilIdle()
            assertTrue(scan.viewModel.isNew(scan.viewModel.done))
            assertEquals(
                listOf("The medicine you scanned is Aspirin.", "It is commonly used as a pain reliever."),
                say(),
            )
            // A rotation shows the same result again.
            assertFalse(scan.viewModel.isNew(scan.viewModel.done))
            assertEquals(emptyList<String>(), say())

            val again = aspirin.copy(confidence = 95)
            scan.readings.send(Reading(Outcome.FOUND, ScanResult(listOf(caffeine, again))))
            advanceUntilIdle()
            assertFalse(scan.viewModel.isNew(scan.viewModel.done))
            assertEquals(
                listOf(
                    "The packet also has Caffeine.",
                    "Caffeine was not read clearly, so check it on the packet.",
                    "Caffeine is commonly used as an alertness aid.",
                ),
                say(),
            )
        }

    @Test
    fun `a flawed photo is held back, and read only when asked`() = runTest(dispatcher) {
        val read = mutableListOf<ByteArray>()
        val viewModel = viewModel(flaw = PhotoFlaw.BLURRY) { read += it.bytes; found }

        viewModel.scan(closeUp = { part }) { jpeg }
        advanceUntilIdle()
        assertEquals(0, read.size)
        assertEquals(Message("Too blurry. Hold steady", true), viewModel.messages.first())
        assertEquals(ScanState.Idle, viewModel.state.value)

        viewModel.scanAnyway()
        advanceUntilIdle()
        assertSame(part.bytes, read.single())
        assertEquals(labelled, viewModel.done.result)
    }

    @Test
    fun `a scan can be given up, also while the phone is reading`() = runTest(dispatcher) {
        lateinit var viewModel: ScannerViewModel
        viewModel = viewModel { viewModel.scanAgain(); found }
        val seen = mutableListOf<ScanState>()
        backgroundScope.launch(UnconfinedTestDispatcher(testScheduler)) { viewModel.state.toList(seen) }

        viewModel.scan { jpeg }
        advanceUntilIdle()

        assertEquals(listOf(ScanState.Idle, ScanState.Scanning, ScanState.Idle), seen)
    }

    @Test
    fun `a second scan is ignored while one is running`() = runTest(dispatcher) {
        var reads = 0
        val viewModel = viewModel { reads++; found }

        viewModel.scan { jpeg }
        viewModel.scan { jpeg }
        advanceUntilIdle()

        assertEquals(1, reads)
    }

    @Test
    fun `a medicine found in the close-up needs no second reading`() = runTest(dispatcher) {
        val read = mutableListOf<ByteArray>()
        val viewModel = viewModel { read += it.bytes; found }

        viewModel.scan(closeUp = { part }) { jpeg }
        advanceUntilIdle()

        assertSame(part.bytes, read.single())
        assertSame(part, viewModel.done.photo)
    }

    @Test
    fun `the whole photo is read when the close-up has no medicine`() = runTest(dispatcher) {
        var reads = 0
        val viewModel = viewModel { reads++; if (it === part) nothing else found }

        viewModel.scan(closeUp = { part }) { jpeg }
        advanceUntilIdle()

        assertEquals(2, reads)
        assertEquals("Taking a little longer", viewModel.messages.first().text)
        assertSame(jpeg, viewModel.done.photo.bytes)
    }

    private val small = Photo(jpeg.copyOf(), ImageFormat.JPEG)

    /** What is read, in order, when [outcomes] are the answers and a photo can be shrunk. */
    private fun TestScope.readings(
        closeUp: Photo?,
        vararg outcomes: Outcome,
    ): Pair<List<ByteArray>, ScannerViewModel> {
        val read = mutableListOf<ByteArray>()
        val viewModel = viewModel(shrink = { small }) {
            read += it.bytes
            Reading(outcomes[read.size - 1], labelled, "Could be X or Y")
        }
        viewModel.scan(closeUp = { closeUp }) { jpeg }
        advanceUntilIdle()
        return read to viewModel
    }

    @Test
    fun `a small copy of the close-up is read, and the close-up is shown`() = runTest(dispatcher) {
        val (read, viewModel) = readings(part, Outcome.FOUND)

        assertSame(small.bytes, read.single())
        assertSame(part, viewModel.done.photo)
    }

    @Test
    fun `after a small close-up without a medicine the whole photo is read in full`() =
        runTest(dispatcher) {
            val (read, viewModel) = readings(part, Outcome.NOTHING, Outcome.FOUND)

            assertEquals(2, read.size)
            assertSame(small.bytes, read[0])
            assertSame(jpeg, read[1])
            assertEquals("Taking a little longer", viewModel.messages.first().text)
        }

    @Test
    fun `a gallery photo is read small first, and in full if nothing is found`() =
        runTest(dispatcher) {
            val (read, viewModel) = readings(null, Outcome.NOTHING, Outcome.NOTHING)

            assertSame(small.bytes, read[0])
            assertSame(jpeg, read[1])
            assertEquals(2, read.size)
            assertSame(jpeg, (viewModel.state.value as ScanState.Unresolved).photo.bytes)
        }

    @Test
    fun `a gallery photo that is small already is read once`() = runTest(dispatcher) {
        var reads = 0
        val viewModel = viewModel { reads++; nothing }

        viewModel.scan { jpeg }
        advanceUntilIdle()

        assertEquals(1, reads)
    }

    @Test
    fun `an uncertain name in the small copy is not read again`() = runTest(dispatcher) {
        val (read, viewModel) = readings(part, Outcome.UNCERTAIN)

        assertEquals(1, read.size)
        assertEquals(ScanState.Unresolved("Could be X or Y", part), viewModel.state.value)
    }

    @Test
    fun `flaws are judged before shrinking`() = runTest(dispatcher) {
        val judged = mutableListOf<Photo>()
        val viewModel = ScannerViewModel(
            { flowOf(found) }, { judged += it; null }, { small }, dispatcher,
        )

        viewModel.scan(closeUp = { part }) { jpeg }
        advanceUntilIdle()

        assertSame(part, judged.single())
    }

    @Test
    fun `an unresolved photo stays with its message until it is closed`() = runTest(dispatcher) {
        val viewModel = viewModel { nothing }

        viewModel.scan(closeUp = { part }) { jpeg }
        advanceUntilIdle()
        val end = viewModel.state.value as ScanState.Unresolved
        assertEquals("No medicine found. Move closer", end.message)
        assertSame(jpeg, end.photo.bytes)

        viewModel.scanAgain()
        assertEquals(ScanState.Idle, viewModel.state.value)
    }

    @Test
    fun `a photo without any text says so`() = runTest(dispatcher) {
        val viewModel = viewModel { Reading(Outcome.NOTHING, hasText = false) }

        viewModel.scan { jpeg }
        advanceUntilIdle()

        assertEquals("No text found. Move closer", (viewModel.state.value as ScanState.Unresolved).message)
    }

    @Test
    fun `an uncertain name stays with the photo it was read from`() = runTest(dispatcher) {
        val viewModel = viewModel { Reading(Outcome.UNCERTAIN, message = "Could be X or Y") }

        viewModel.scan(closeUp = { part }) { jpeg }
        advanceUntilIdle()

        assertEquals(ScanState.Unresolved("Could be X or Y", part), viewModel.state.value)
    }

    @Test
    fun `failures return to idle with a message`() = runTest(dispatcher) {
        val failures = mutableListOf<() -> Reading>(
            { throw IOException("core") },
            { throw OutOfMemoryError() },
            { Reading(Outcome.BAD_IMAGE) },
        )
        val viewModel = viewModel { failures.removeAt(0)() }

        suspend fun messageAfter(read: suspend () -> ByteArray): String {
            viewModel.scan(read = read)
            testScheduler.advanceUntilIdle()
            assertEquals(ScanState.Idle, viewModel.state.value)
            return viewModel.messages.first().text
        }

        assertEquals("Couldn't read the photo. Try again", messageAfter { jpeg })
        assertEquals("Couldn't read the photo. Try again", messageAfter { jpeg })
        assertEquals("Couldn't open that photo", messageAfter { jpeg })
        assertEquals("Couldn't open that photo", messageAfter { throw IOException() })
        assertEquals("Couldn't take the photo", messageAfter { throw PhotoCaptureException(IOException()) })
    }
}
