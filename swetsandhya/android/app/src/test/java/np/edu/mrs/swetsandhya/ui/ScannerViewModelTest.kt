package np.edu.mrs.swetsandhya.ui

import java.io.IOException
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.flow.Flow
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
import np.edu.mrs.swetsandhya.data.LabelProblem
import np.edu.mrs.swetsandhya.data.Labels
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

    private val named = ScanResult(listOf(Medicine("Ibuprofen", "", "", isLabelPending = true)))
    private val unreachable = named.withoutPendingLabels()
    private val labelled = ScanResult(listOf(Medicine("Ibuprofen", "Pain reliever", "Ulcers")))
    private val found = Reading(Outcome.FOUND, named)
    private val nothing = Reading(Outcome.NOTHING)
    private val complete = Labels(labelled, isComplete = true)
    private val offline = Labels(unreachable, isComplete = true, LabelProblem.NO_CONNECTION)

    @Before
    fun setMain() = Dispatchers.setMain(dispatcher)

    @After
    fun resetMain() = Dispatchers.resetMain()

    private fun viewModel(
        labels: (Reading) -> Flow<Labels> = { flowOf(complete) },
        flaw: PhotoFlaw? = null,
        shrink: (Photo) -> Photo? = { null },
        read: (Photo) -> Reading,
    ) = ScannerViewModel({ flow { emit(read(it as Photo)) } }, labels, { flaw }, shrink, dispatcher)

    private val ScannerViewModel.done get() = state.value as ScanState.Done

    @Test
    fun `the name is shown before its label, which then fills in`() = runTest(dispatcher) {
        val answer = CompletableDeferred<Labels>()
        val viewModel = viewModel({ flow { emit(answer.await()) } }) { found }

        viewModel.scan { jpeg }
        assertEquals(ScanState.Scanning, viewModel.state.value)
        advanceUntilIdle()
        assertEquals(named, viewModel.done.result)
        assertTrue(viewModel.done.isLookingUp)
        assertSame(jpeg, viewModel.done.photo.bytes)

        answer.complete(complete)
        advanceUntilIdle()
        assertEquals(labelled, viewModel.done.result)
        assertFalse(viewModel.done.isLookingUp)
        assertFalse(viewModel.done.canTryAgain)

        viewModel.scanAgain()
        assertEquals(ScanState.Idle, viewModel.state.value)
    }

    @Test
    fun `without internet the name stays, and another try does not read the photo again`() =
        runTest(dispatcher) {
            var reads = 0
            val answers = mutableListOf(offline, complete)
            val viewModel = viewModel({ flowOf(answers.removeAt(0)) }) { reads++; found }

            viewModel.scan { jpeg }
            advanceUntilIdle()
            assertEquals(unreachable, viewModel.done.result)
            assertEquals(LabelProblem.NO_CONNECTION, viewModel.done.problem)
            assertTrue(viewModel.done.canTryAgain)

            viewModel.tryLabelsAgain()
            assertEquals(named, viewModel.done.result)
            assertTrue(viewModel.done.isLookingUp)
            advanceUntilIdle()
            assertEquals(labelled, viewModel.done.result)
            assertEquals(null, viewModel.done.problem)
            assertEquals(1, reads)
        }

    @Test
    fun `another try is only possible when a label is missing`() = runTest(dispatcher) {
        var lookups = 0
        val viewModel = viewModel({ lookups++; flowOf(complete) }) { found }

        viewModel.tryLabelsAgain()
        viewModel.scan { jpeg }
        advanceUntilIdle()
        viewModel.tryLabelsAgain()
        advanceUntilIdle()

        assertEquals(1, lookups)
    }

    @Test
    fun `a lookup that breaks leaves the name with a way to try again`() = runTest(dispatcher) {
        val viewModel = viewModel({ flow { error("broken") } }) { found }

        viewModel.scan { jpeg }
        advanceUntilIdle()

        assertEquals(unreachable, viewModel.done.result)
        assertTrue(viewModel.done.canTryAgain)
    }

    private fun medicine(name: String, label: String? = null) =
        Medicine(name, label.orEmpty(), "", isLabelPending = label == null)

    private fun reading(vararg names: String, isEarly: Boolean = false) =
        Reading(Outcome.FOUND, ScanResult(names.map { medicine(it) }), isEarly = isEarly)

    /** A scan whose steps and answers come when the test says so. */
    private inner class Slowly {
        val readings = Channel<Reading>(Channel.UNLIMITED)
        val answers = Channel<Labels>(Channel.UNLIMITED)
        val lookups = mutableListOf<List<String>>()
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
            { reading ->
                lookups += reading.result.names
                flow {
                    do {
                        val next = answers.receive()
                        emit(next)
                    } while (!next.isComplete)
                }
            },
            io = dispatcher,
        ).also { it.scan { jpeg } }

        fun answered(vararg medicines: Medicine, isComplete: Boolean = true) =
            answers.trySend(Labels(ScanResult(medicines.toList()), isComplete))
    }

    @Test
    fun `the first name and its label do not wait for the rest`() = runTest(dispatcher) {
        val scan = Slowly()
        scan.readings.send(reading("Aspirin", isEarly = true))
        advanceUntilIdle()
        assertEquals(listOf("Aspirin"), scan.viewModel.done.result.names)
        assertEquals(ScanState.Rest.READING, scan.viewModel.done.rest)

        scan.answered(medicine("Aspirin", "Pain"))
        advanceUntilIdle()
        assertEquals("Pain", scan.viewModel.done.result.medicines.single().purpose)
        assertEquals(ScanState.Rest.READING, scan.viewModel.done.rest)

        scan.readings.send(reading("Aspirin"))
        advanceUntilIdle()
        assertEquals("Pain", scan.viewModel.done.result.medicines.single().purpose)
        assertEquals(ScanState.Rest.READ, scan.viewModel.done.rest)
        assertFalse(scan.viewModel.done.isLookingUp)
        assertEquals(1, scan.lookups.size)
        assertEquals(emptyList<String>(), scan.viewModel.done.added)
    }

    @Test
    fun `a lookup that is running goes on when the rest adds nothing`() = runTest(dispatcher) {
        val scan = Slowly()
        scan.readings.send(reading("Aspirin", "Caffeine", isEarly = true))
        scan.readings.send(reading("Caffeine", "Aspirin"))
        advanceUntilIdle()
        assertTrue(scan.viewModel.done.isLookingUp)

        scan.answered(medicine("Aspirin", "Pain"), medicine("Caffeine", "Sleep"))
        advanceUntilIdle()
        // In the order that is on screen already.
        assertEquals(listOf("Pain", "Sleep"), scan.viewModel.done.result.medicines.map { it.purpose })
        assertFalse(scan.viewModel.done.isLookingUp)
        assertEquals(1, scan.lookups.size)
    }

    @Test
    fun `a medicine that is added comes last, after the first lookup is done`() = runTest(dispatcher) {
        val scan = Slowly()
        scan.readings.send(reading("Ofloxacin", isEarly = true))
        advanceUntilIdle()
        scan.readings.send(reading("Cefixime", "Ofloxacin"))
        advanceUntilIdle()
        assertEquals(listOf("Ofloxacin", "Cefixime"), scan.viewModel.done.result.names)
        assertEquals(listOf("Cefixime"), scan.viewModel.done.added)
        // One request at a time: a second lookup would ask for the first label again.
        assertEquals(listOf(listOf("Ofloxacin")), scan.lookups)

        scan.answered(medicine("Ofloxacin", "Infections"))
        advanceUntilIdle()
        assertEquals(2, scan.lookups.size)
        val (first, second) = scan.viewModel.done.result.medicines
        assertEquals("Infections", first.purpose)
        assertTrue(second.isLabelPending && scan.viewModel.done.isLookingUp)

        scan.answered(medicine("Cefixime", "Bacteria"), medicine("Ofloxacin", "Infections"))
        advanceUntilIdle()
        assertEquals(listOf("Infections", "Bacteria"), scan.viewModel.done.result.medicines.map { it.purpose })
        assertFalse(scan.viewModel.done.isLookingUp)
    }

    @Test
    fun `a first label out of reach is tried again with the added one`() = runTest(dispatcher) {
        val scan = Slowly()
        scan.readings.send(reading("Ofloxacin", isEarly = true))
        scan.answers.send(
            Labels(reading("Ofloxacin").result.withoutPendingLabels(), true, LabelProblem.TIMEOUT),
        )
        advanceUntilIdle()
        // Not while the photo is still being read.
        assertFalse(scan.viewModel.done.canTryAgain)

        scan.readings.send(reading("Ofloxacin", "Cefixime"))
        advanceUntilIdle()
        assertTrue(scan.viewModel.done.result.medicines.all { it.isLabelPending })
        assertEquals(null, scan.viewModel.done.problem)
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
    fun `closing an early result stops the reading and its lookup`() = runTest(dispatcher) {
        val scan = Slowly()
        scan.readings.send(reading("Aspirin", isEarly = true))
        advanceUntilIdle()
        scan.viewModel.scanAgain()
        scan.answered(medicine("Aspirin", "Pain"))
        scan.readings.send(reading("Aspirin", "Caffeine"))
        advanceUntilIdle()

        assertTrue(scan.isReadingStopped)
        assertEquals(ScanState.Idle, scan.viewModel.state.value)
    }

    @Test
    fun `names stay when the rest cannot be read`() = runTest(dispatcher) {
        val viewModel = ScannerViewModel(
            { flow { emit(reading("Aspirin", isEarly = true)); throw IOException("core") } },
            { flowOf(Labels(ScanResult(listOf(medicine("Aspirin", "Pain"))), true)) },
            io = dispatcher,
        )
        viewModel.scan { jpeg }
        advanceUntilIdle()

        assertEquals("Pain", viewModel.done.result.medicines.single().purpose)
        assertEquals(ScanState.Rest.FAILED, viewModel.done.rest)
    }

    @Test
    fun `an added medicine is read aloud without repeating the first`() = runTest(dispatcher) {
        val scan = Slowly()
        fun say() = scan.viewModel.sentencesToSay(scan.viewModel.done)
        scan.readings.send(reading("Aspirin", isEarly = true))
        scan.answered(medicine("Aspirin", "pain reliever"))
        advanceUntilIdle()
        assertTrue(scan.viewModel.isNew(scan.viewModel.done))
        assertEquals(
            listOf("The medicine you scanned is Aspirin.", "It is commonly used as a pain reliever."),
            say(),
        )

        val unclear = medicine("Caffeine").copy(confidence = 90)
        val again = medicine("Aspirin").copy(confidence = 95)
        scan.readings.send(Reading(Outcome.FOUND, ScanResult(listOf(unclear, again))))
        advanceUntilIdle()
        assertFalse(scan.viewModel.isNew(scan.viewModel.done))
        assertEquals(
            listOf(
                "The packet also has Caffeine.",
                "Caffeine was not read clearly, so check it on the packet.",
            ),
            say(),
        )
        scan.answered(medicine("Caffeine", "alertness aid"), medicine("Aspirin", "pain reliever"))
        advanceUntilIdle()
        assertEquals(listOf("Caffeine is commonly used as an alertness aid."), say())
    }

    @Test
    fun `closing the result ends its lookup`() = runTest(dispatcher) {
        val answer = CompletableDeferred<Labels>()
        val viewModel = viewModel({ flow { emit(answer.await()) } }) { found }

        viewModel.scan { jpeg }
        advanceUntilIdle()
        viewModel.scanAgain()
        answer.complete(complete)
        advanceUntilIdle()

        assertEquals(ScanState.Idle, viewModel.state.value)
    }

    @Test
    fun `each sentence is read aloud once`() = runTest(dispatcher) {
        val answers = mutableListOf(offline, offline, complete)
        val gate = CompletableDeferred<Unit>()
        val viewModel = viewModel({ flow { gate.await(); emit(answers.removeAt(0)) } }) { found }

        viewModel.scan { jpeg }
        advanceUntilIdle()
        assertTrue(viewModel.isNew(viewModel.done))
        assertEquals(listOf("The medicine you scanned is Ibuprofen."), viewModel.sentencesToSay(viewModel.done))
        // A rotation shows the same result again.
        assertFalse(viewModel.isNew(viewModel.done))
        assertEquals(emptyList<String>(), viewModel.sentencesToSay(viewModel.done))

        gate.complete(Unit)
        advanceUntilIdle()
        assertEquals(
            listOf("The label details for it can't be reached right now."),
            viewModel.sentencesToSay(viewModel.done),
        )
        viewModel.tryLabelsAgain()
        advanceUntilIdle()
        assertEquals(emptyList<String>(), viewModel.sentencesToSay(viewModel.done))
        viewModel.tryLabelsAgain()
        advanceUntilIdle()
        assertEquals(
            listOf(
                "It is commonly used as a pain reliever.",
                "However, the label has this warning.",
                "Ulcers.",
            ),
            viewModel.sentencesToSay(viewModel.done),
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
            Reading(outcomes[read.size - 1], named, "Could be X or Y")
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
            { flowOf(found) }, { flowOf(complete) }, { judged += it; null }, { small }, dispatcher,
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
