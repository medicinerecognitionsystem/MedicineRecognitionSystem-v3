import XCTest
@testable import SwetSandhya

@MainActor
final class ScannerModelTests: XCTestCase {
    private typealias Readings = AsyncThrowingStream<Reading, Error>

    private struct Broken: Error {}

    private let jpeg = Data([0xFF, 0xD8, 0xFF])
    private let part = Photo(data: Data([0xFF, 0xD8, 0xFF, 1]), format: .jpeg)
    private let small = Pixels(values: [1, 2, 3, 255], width: 1, height: 1)

    private let labelled = ScanResult(
        medicines: [Medicine(genericName: "Ibuprofen", purpose: "Pain reliever", warning: "Ulcers")]
    )
    private var found: Reading { Reading(.found, result: labelled) }

    /// A stream that gives `values` and ends, with `error` if there is one.
    private func stream<Value>(_ values: Value..., error: Error? = nil) -> AsyncThrowingStream<Value, Error> {
        AsyncThrowingStream { continuation in
            for value in values { continuation.yield(value) }
            continuation.finish(throwing: error)
        }
    }

    private func model(
        flaw: PhotoFlaw? = nil,
        shrink: @escaping @Sendable (Photo) -> Pixels? = { _ in nil },
        read: @escaping (Picture) throws -> Reading
    ) -> ScannerModel {
        ScannerModel(
            readNames: { photo in
                do {
                    return self.stream(try read(photo))
                } catch {
                    return Readings { $0.finish(throwing: error) }
                }
            },
            flaw: { _ in flaw },
            shrink: shrink
        )
    }

    private func done(_ model: ScannerModel, line: UInt = #line) throws -> ScannerModel.Done {
        guard case .done(let done) = model.state else {
            XCTFail("\(model.state)", line: line)
            throw Broken()
        }
        return done
    }

    /// Lets the model work until `isReady`, for two seconds at most.
    private func wait(line: UInt = #line, until isReady: () -> Bool) async {
        for _ in 0..<400 {
            if isReady() { return }
            try? await Task.sleep(for: .milliseconds(5))
        }
        XCTFail("It did not happen", line: line)
    }

    /// Long enough for something that should not happen.
    private func settle() async { try? await Task.sleep(for: .milliseconds(100)) }

    private func medicine(_ name: String, confidence: Int? = nil) -> Medicine {
        Medicine(
            genericName: name, purpose: "For \(name.lowercased()) things", warning: "",
            confidence: confidence
        )
    }

    private func reading(_ names: String..., isEarly: Bool = false) -> Reading {
        Reading(.found, result: ScanResult(medicines: names.map { medicine($0) }), isEarly: isEarly)
    }

    /// A scan whose steps come when the test says so.
    @MainActor
    private final class Slowly {
        let readings = Readings.makeStream()
        private(set) var model: ScannerModel!

        init(_ jpeg: Data) {
            model = ScannerModel(readNames: { [readings] _ in readings.stream })
            model.scan { jpeg }
        }

        var done: ScannerModel.Done? {
            if case .done(let done) = model.state { return done }
            return nil
        }

        func read(_ reading: Reading) {
            readings.continuation.yield(reading)
            if !reading.isEarly { readings.continuation.finish() }
        }
    }

    // MARK: The result

    func testTheNameAndItsDescriptionAreShownTogether() async throws {
        let scan = Slowly(jpeg)
        XCTAssertEqual(scan.model.state, .scanning)
        scan.read(found)
        await wait { scan.done != nil }
        XCTAssertEqual(try done(scan.model).result, labelled)
        XCTAssertEqual(try done(scan.model).photo.data, jpeg)
        XCTAssertNil(try done(scan.model).restText)

        scan.model.scanAgain()
        XCTAssertEqual(scan.model.state, .idle)
    }

    // MARK: The largest lines first

    func testTheFirstNameDoesNotWaitForTheRest() async throws {
        let scan = Slowly(jpeg)
        scan.read(reading("Aspirin", isEarly: true))
        await wait { scan.done != nil }
        XCTAssertEqual(try done(scan.model).result.medicines, [medicine("Aspirin")])
        XCTAssertEqual(try done(scan.model).restText, "Still reading the packet")

        scan.read(reading("Aspirin"))
        await wait { scan.done?.rest == .read }
        XCTAssertEqual(try done(scan.model).added, [])
        XCTAssertEqual(try done(scan.model).restText, "Whole packet read")
    }

    func testWhatIsOnScreenKeepsItsPlaceAndAnAddedMedicineComesLast() async throws {
        let scan = Slowly(jpeg)
        scan.read(reading("Ofloxacin", isEarly: true))
        await wait { scan.done != nil }
        scan.read(reading("Cefixime", "Ofloxacin"))
        await wait { scan.done?.rest == .read }

        XCTAssertEqual(try done(scan.model).result.names, ["Ofloxacin", "Cefixime"])
        XCTAssertEqual(try done(scan.model).added, ["Cefixime"])
        XCTAssertEqual(try done(scan.model).restText, "Also in the packet: Cefixime")
    }

    func testAnEarlyResultWithoutAMedicineShowsNothing() async throws {
        for outcome in [Reading.Outcome.nothing, .uncertain] {
            let scan = Slowly(jpeg)
            scan.read(Reading(outcome, message: "Could be X or Y", isEarly: true))
            await settle()
            XCTAssertEqual(scan.model.state, .scanning)

            scan.read(reading("Aspirin"))
            await wait { scan.done != nil }
            XCTAssertEqual(try done(scan.model).result.names, ["Aspirin"])
        }
    }

    func testClosingAnEarlyResultStopsTheReading() async {
        let scan = Slowly(jpeg)
        let stopped = expectation(description: "The reading was stopped")
        scan.readings.continuation.onTermination = { end in
            if case .cancelled = end { stopped.fulfill() }
        }
        scan.read(reading("Aspirin", isEarly: true))
        await wait { scan.done != nil }

        scan.model.scanAgain()
        await fulfillment(of: [stopped], timeout: 2)
        await settle()

        XCTAssertEqual(scan.model.state, .idle)
    }

    func testANewScanTakesOverFromOneThatIsStillReading() async throws {
        let scan = Slowly(jpeg)
        scan.read(reading("Aspirin", isEarly: true))
        await wait { scan.done != nil }

        // The first stream was given up, so the next scan gets nothing from it.
        let next = scan.model.scan { throw CameraController.CaptureError() }
        await next?.value

        XCTAssertEqual(scan.model.state, .idle)
        XCTAssertEqual(scan.model.message?.text, "Couldn't take the photo")
    }

    func testNamesStayWhenTheRestCannotBeRead() async throws {
        let early = reading("Aspirin", isEarly: true)
        let model = ScannerModel(readNames: { _ in self.stream(early, error: Broken()) })

        await model.scan { self.jpeg }?.value

        XCTAssertEqual(try done(model).result.names, ["Aspirin"])
        XCTAssertEqual(try done(model).restText, "Couldn't read the rest of the packet")
    }

    func testAnEarlyNameThatTheRestTakesBackLeavesNoResult() async {
        let scan = Slowly(jpeg)
        scan.read(reading("Aspirin", isEarly: true))
        await wait { scan.done != nil }
        scan.read(Reading(.uncertain, message: "Could be X or Y"))
        await wait { scan.done == nil }

        guard case .unresolved(let message, _) = scan.model.state else {
            return XCTFail("\(scan.model.state)")
        }
        XCTAssertEqual(message, "Could be X or Y")
    }

    // MARK: The camera makes way

    func testTheCameraMakesWayUntilAllLinesAreReadForThePhotoThatWasTaken() async throws {
        let scan = Slowly(jpeg)
        XCTAssertTrue(scan.model.state.isReading)
        XCTAssertNil(scan.model.taken)
        await wait { scan.model.taken != nil }
        XCTAssertEqual(scan.model.taken?.data, jpeg)

        scan.read(reading("Aspirin", isEarly: true))
        await wait { scan.done != nil }
        XCTAssertTrue(scan.model.state.isReading)
        scan.read(reading("Aspirin"))
        await wait { scan.done?.rest == .read }
        XCTAssertFalse(scan.model.state.isReading)

        // It stays until the camera is back, and never into the next scan.
        XCTAssertEqual(scan.model.taken?.data, jpeg)
        scan.model.scanAgain()
        XCTAssertNotNil(scan.model.taken)
        scan.model.scan { self.jpeg }
        XCTAssertNil(scan.model.taken)
        scan.model.scanAgain()
    }

    func testTheCameraComesBackWhenAScanIsStoppedOrAnEarlyResultIsClosed() async {
        for isClosedEarly in [false, true] {
            let scan = Slowly(jpeg)
            await wait { scan.model.taken != nil }
            if isClosedEarly {
                scan.read(reading("Aspirin", isEarly: true))
                await wait { scan.done != nil }
            }
            scan.model.scanAgain()
            XCTAssertFalse(scan.model.state.isReading)
            scan.model.forgetTaken()
            await settle()
            XCTAssertNil(scan.model.taken)
        }
    }

    func testAStoppedScanDoesNotLeaveItsPhotoInTheNextOne() async {
        let found = self.found
        let model = self.model(flaw: .dark) { _ in found }
        await model.scan { self.jpeg }?.value
        let heldBack = model.taken
        XCTAssertFalse(model.state.isReading)

        // Given up before it began, and the next one is still waiting for its photo.
        let stopped = model.scanAnyway()
        model.scanAgain()
        let next = model.scan {
            try await Task.sleep(for: .seconds(60))
            return Data()
        }
        await stopped?.value
        XCTAssertNotNil(heldBack)
        XCTAssertNil(model.taken)
        XCTAssertTrue(model.state.isReading)
        model.scanAgain()
        await next?.value
    }

    func testAPhotoHeldBackIsShownAgainWhenItIsReadAnyway() async throws {
        let found = self.found
        let model = self.model(flaw: .dark) { _ in found }
        await model.scan { self.jpeg }?.value
        let photo = try XCTUnwrap(model.taken)
        model.forgetTaken()

        await model.scanAnyway()?.value
        XCTAssertEqual(model.taken, photo)
    }

    // MARK: Reading aloud

    func testAnAddedMedicineIsReadAloudWithoutRepeatingTheFirst() async throws {
        let scan = Slowly(jpeg)
        func say() throws -> [String] { scan.model.sentencesToSay(try done(scan.model)) }
        scan.read(reading("Aspirin", isEarly: true))
        await wait { scan.done != nil }
        XCTAssertTrue(scan.model.isNew(try done(scan.model)))
        XCTAssertEqual(
            try say(),
            ["The medicine you scanned is Aspirin.", "It is commonly used for aspirin things."]
        )

        scan.read(Reading(.found, result: ScanResult(medicines: [
            medicine("Caffeine", confidence: 90), medicine("Aspirin", confidence: 95),
        ])))
        await wait { scan.done?.rest == .read }
        XCTAssertFalse(scan.model.isNew(try done(scan.model)))
        XCTAssertEqual(try say(), [
            "The packet also has Caffeine.",
            "Caffeine was not read clearly, so check it on the packet.",
            "Caffeine is commonly used for caffeine things.",
        ])
        XCTAssertEqual(try say(), [])
    }

    // MARK: Which photo is read

    func testAFlawedPhotoIsHeldBackAndReadOnlyWhenAsked() async throws {
        var read: [Picture] = []
        let found = self.found
        let part = self.part
        let model = self.model(flaw: .blurry) { read.append($0); return found }

        await model.scan({ self.jpeg }, closeUp: { _ in part })?.value
        XCTAssertEqual(read, [])
        XCTAssertEqual(
            model.message, ScannerModel.Message(text: "Too blurry. Hold steady", canScanAnyway: true)
        )
        XCTAssertEqual(model.state, .idle)

        await model.scanAnyway()?.value
        XCTAssertEqual(read, [.photo(part)])
        XCTAssertEqual(try done(model).result, labelled)
        XCTAssertNil(model.message)
    }

    func testASecondScanIsIgnoredWhileOneIsRunning() async {
        var reads = 0
        let found = self.found
        let model = self.model { _ in reads += 1; return found }

        let first = model.scan { self.jpeg }
        XCTAssertNil(model.scan { self.jpeg })
        await first?.value

        XCTAssertEqual(reads, 1)
    }

    func testAScanCanBeGivenUpBeforeItIsRead() async {
        var reads = 0
        let found = self.found
        let model = self.model { _ in reads += 1; return found }

        let scan = model.scan { self.jpeg }
        model.scanAgain()
        await scan?.value

        XCTAssertEqual(reads, 0)
        XCTAssertEqual(model.state, .idle)
        XCTAssertNil(model.message)
    }

    func testAMedicineFoundInTheCloseUpNeedsNoSecondReading() async throws {
        var read: [Picture] = []
        let found = self.found
        let part = self.part
        let model = self.model { read.append($0); return found }

        await model.scan({ self.jpeg }, closeUp: { _ in part })?.value

        XCTAssertEqual(read, [.photo(part)])
        XCTAssertEqual(try done(model).photo, part)
    }

    nonisolated private func data(_ picture: Picture) -> Data? {
        if case .photo(let photo) = picture { return photo.data }
        return nil
    }

    /// What is read, in order, when `outcomes` are the answers and a photo can be shrunk.
    private func readings(
        closeUp: Photo?, _ outcomes: Reading.Outcome...
    ) async -> (read: [Picture], messages: [String?], model: ScannerModel) {
        var read: [Picture] = []
        var messages: [String?] = []
        var model: ScannerModel!
        let (labelled, small) = (self.labelled, self.small)
        model = self.model(shrink: { _ in small }) {
            read.append($0)
            messages.append(model.message?.text)
            return Reading(outcomes[read.count - 1], result: labelled, message: "Could be X or Y")
        }
        await model.scan({ self.jpeg }, closeUp: { _ in closeUp })?.value
        return (read, messages, model)
    }

    func testASmallCopyOfTheCloseUpIsReadAndTheCloseUpIsShown() async throws {
        let (read, _, model) = await readings(closeUp: part, .found)

        XCTAssertEqual(read, [.pixels(small)])
        XCTAssertEqual(try done(model).photo, part)
    }

    func testAfterASmallCloseUpWithoutAMedicineTheWholePhotoIsReadInFull() async throws {
        let (read, messages, model) = await readings(closeUp: part, .nothing, .found)

        XCTAssertEqual(read.first, .pixels(small))
        XCTAssertEqual(read.dropFirst().map(data), [jpeg])
        XCTAssertEqual(messages, [nil, "Taking a little longer"])
        XCTAssertEqual(try done(model).photo.data, jpeg)
        XCTAssertNil(model.message)
    }

    func testALibraryPhotoIsReadSmallFirstAndInFullIfNothingIsFound() async {
        let (read, _, model) = await readings(closeUp: nil, .nothing, .nothing)

        XCTAssertEqual(read.first, .pixels(small))
        XCTAssertEqual(read.dropFirst().map(data), [jpeg])
        guard case .unresolved(let message, let photo) = model.state else {
            return XCTFail("\(model.state)")
        }
        XCTAssertEqual(message, "No medicine found. Move closer")
        XCTAssertEqual(photo.data, jpeg)

        model.scanAgain()
        XCTAssertEqual(model.state, .idle)
    }

    func testALibraryPhotoThatIsSmallAlreadyIsReadOnce() async {
        var reads = 0
        let model = self.model { _ in reads += 1; return Reading(.nothing) }

        await model.scan { self.jpeg }?.value

        XCTAssertEqual(reads, 1)
    }

    func testAnUncertainNameStaysWithTheCloseUpAndIsNotReadAgain() async {
        let (read, _, model) = await readings(closeUp: part, .uncertain)

        XCTAssertEqual(read, [.pixels(small)])
        XCTAssertEqual(model.state, .unresolved("Could be X or Y", part))
    }

    func testFlawsAreJudgedBeforeShrinking() async {
        let (found, part, small) = (self.found, self.part, self.small)
        let isJudgedInFull = expectation(description: "The close-up itself was judged")
        let model = ScannerModel(
            readNames: { _ in self.stream(found) },
            flaw: { photo in
                if photo == part { isJudgedInFull.fulfill() }
                return nil
            },
            shrink: { _ in small }
        )

        await model.scan({ self.jpeg }, closeUp: { _ in part })?.value

        await fulfillment(of: [isJudgedInFull], timeout: 1)
    }

    func testAPhotoWithoutAnyTextSaysSo() async {
        let model = self.model { _ in Reading(.nothing, hasText: false) }

        await model.scan { self.jpeg }?.value

        guard case .unresolved(let message, _) = model.state else { return XCTFail("\(model.state)") }
        XCTAssertEqual(message, "No text found. Move closer")
    }

    func testFailuresReturnToIdleWithAMessage() async {
        var answers: [() throws -> Reading] = [
            { throw ReadingError() },
            { Reading(.badImage) },
        ]
        let model = self.model { _ in try answers.removeFirst()() }
        func message(after read: @escaping () async throws -> Data) async -> String? {
            await model.scan(read)?.value
            XCTAssertEqual(model.state, .idle)
            return model.message?.text
        }

        let notRead = await message { self.jpeg }
        XCTAssertEqual(notRead, "Couldn't read the photo. Try again")
        let badImage = await message { self.jpeg }
        XCTAssertEqual(badImage, "Couldn't open that photo")
        let notAnImage = await message { Data("not an image".utf8) }
        XCTAssertEqual(notAnImage, "Couldn't open that photo")
        let notChosen = await message { throw ScannerModel.UnreadablePhoto() }
        XCTAssertEqual(notChosen, "Couldn't open that photo")
        let notTaken = await message { throw CameraController.CaptureError() }
        XCTAssertEqual(notTaken, "Couldn't take the photo")
    }
}
