import SwiftUI
import os

/// The scan itself: photo in, medicines or a message out. Whether the camera is
/// usable is separate, so a failed library scan returns to whatever the camera
/// was already showing.
///
/// Everything here is on the main actor and cancelled there, so work that finds
/// itself not cancelled after a wait is still the one on screen.
@MainActor
final class ScannerModel: ObservableObject {
    enum State: Equatable {
        case idle
        case scanning
        case done(Done)
        /// No medicine, or no certain one. Stays, with the photo, until it is closed.
        case unresolved(String, Photo)

        /// Whether the phone is reading a photo, which takes all it has.
        var isReading: Bool {
            switch self {
            case .scanning: return true
            case .done(let done): return done.rest == .reading
            case .idle, .unresolved: return false
            }
        }
    }

    /// The first names come from the largest lines and stay; others can still be added
    /// while the `rest` is read. What the medicines are for and their warnings follow
    /// when openFDA has answered.
    struct Done: Equatable {
        var reading: Reading
        let photo: Photo
        var result: ScanResult
        var isLookingUp = true
        /// Why a label is missing.
        var problem: LabelProblem?
        /// Nil if all lines were read at once.
        var rest: Rest?
        /// Names that came with the rest.
        var added: [String] = []

        init(_ reading: Reading, photo: Photo, rest: Rest? = nil) {
            self.reading = reading
            self.photo = photo
            self.rest = rest
            result = reading.result
        }

        var canTryAgain: Bool {
            !isLookingUp && rest != .reading && result.medicines.contains(where: \.isLabelUnreachable)
        }

        var restText: String? {
            switch rest {
            case .reading: return "Still reading the packet"
            case .failed: return "Couldn't read the rest of the packet"
            case .read:
                return added.isEmpty
                    ? "Whole packet read"
                    : "Also in the packet: \(added.joined(separator: ", "))"
            case nil: return nil
            }
        }
    }

    /// The smaller lines of the packet.
    enum Rest {
        case reading, read, failed
    }

    /// A few words for the person scanning.
    struct Message: Equatable {
        let text: String
        /// The photo was held back, and `scanAnyway` would read it.
        var canScanAnyway = false
    }

    /// Opening the chosen photo failed.
    struct UnreadablePhoto: Error {}

    private static let log = Logger(subsystem: "np.edu.mrs.swetsandhya", category: "scan")

    @Published private(set) var state: State = .idle
    @Published var message: Message?
    /// The photo being read, to show instead of the camera, which is off meanwhile. It
    /// stays until the camera is back.
    @Published private(set) var taken: Photo?

    /// Reads the names in a photo, on the phone. Early ones can come before the last.
    private let readNames: (Picture) -> AsyncThrowingStream<Reading, Error>
    /// Looks up what was read, on the internet.
    private let labelsOf: (Reading) -> AsyncThrowingStream<Labels, Error>
    private let flaw: @Sendable (Photo) -> PhotoFlaw?
    /// A smaller copy that is faster to read, or nil if the photo is small already.
    private let shrink: @Sendable (Photo) -> Pixels?

    private var heldBack: (photo: Photo, closeUp: @Sendable (Photo) -> Photo?)?
    private var job: Task<Void, Never>?
    private var lookup: Task<Void, Never>?

    init(
        readNames: @escaping (Picture) -> AsyncThrowingStream<Reading, Error>,
        labelsOf: @escaping (Reading) -> AsyncThrowingStream<Labels, Error>,
        flaw: @escaping @Sendable (Photo) -> PhotoFlaw? = { _ in nil },
        shrink: @escaping @Sendable (Photo) -> Pixels? = { _ in nil }
    ) {
        self.readNames = readNames
        self.labelsOf = labelsOf
        self.flaw = flaw
        self.shrink = shrink
    }

    convenience init(core: MedicineCore) {
        self.init(
            readNames: { core.read($0) },
            labelsOf: { core.labels($0) },
            flaw: { $0.flaw },
            shrink: { $0.shrunk() }
        )
    }

    /// Scans the data `read` provides. A smaller copy is read first: of the part that
    /// `closeUp` gives, or else of the photo. Only if no medicine is found in it, the
    /// whole photo is read in full. A dark or blurred photo is not read at first.
    /// Ignored while another scan is running. The task ends with the scan.
    @discardableResult
    func scan(
        _ read: @escaping () async throws -> Data,
        closeUp: @escaping @Sendable (Photo) -> Photo? = { _ in nil }
    ) -> Task<Void, Never>? {
        scan(isChecked: true, closeUp: closeUp) {
            let data = try await read()
            try Task.checkCancellation()
            // Converting a large HEIC takes long enough to stall the screen.
            guard let photo = try await Self.inBackground({ Photo(data: data) }) else {
                throw UnreadablePhoto()
            }
            return photo
        }
    }

    /// Reads the photo that was held back, whatever is wrong with it.
    @discardableResult
    func scanAnyway() -> Task<Void, Never>? {
        guard let heldBack else { return nil }
        return scan(isChecked: false, closeUp: heldBack.closeUp) { heldBack.photo }
    }

    private func scan(
        isChecked: Bool,
        closeUp: @escaping @Sendable (Photo) -> Photo?,
        open: @escaping () async throws -> Photo
    ) -> Task<Void, Never>? {
        guard state != .scanning else { return nil }
        // It may still be looking up the last result.
        cancelJobs()
        state = .scanning
        message = nil
        taken = nil
        heldBack = nil

        let job = Task {
            do {
                let photo = try await open()
                // The next scan may have begun.
                try Task.checkCancellation()
                taken = photo
                let part = try await Self.inBackground { closeUp(photo) }
                if isChecked, let found = try await Self.inBackground({ [flaw] in flaw(part ?? photo) }) {
                    heldBack = (photo, closeUp)
                    message = Message(text: found.advice, canScanAnyway: true)
                    state = .idle
                    return
                }
                try await identify(photo, part)
            } catch _ where Task.isCancelled {
                // Given up: nobody is waiting for it.
            } catch is CameraController.CaptureError {
                giveUp("Couldn't take the photo")
            } catch let error as ReadingError {
                Self.log.warning("Not read: \(error.reason)")
                giveUp("Couldn't read the photo. Try again")
            } catch {
                giveUp("Couldn't open that photo")
            }
        }
        self.job = job
        return job
    }

    private func giveUp(_ text: String) {
        message = Message(text: text)
        state = .idle
    }

    private func identify(_ photo: Photo, _ part: Photo?) async throws {
        let shown = part ?? photo
        let small = try await Self.inBackground { [shrink] in shrink(shown) }
        let isAllRead = part == nil && small == nil
        if try await show(small.map(Picture.pixels) ?? .photo(shown), as: shown, isLast: isAllRead) { return }
        state = .scanning
        message = Message(text: "Taking a little longer")
        _ = try await show(.photo(photo), as: photo, isLast: true)
    }

    /// Reads `picture` and shows what it says beside `shown`. The first names are looked
    /// up while the rest is still being read. False, with nothing shown, if no medicine
    /// is found and this is not the last try.
    private func show(_ picture: Picture, as shown: Photo, isLast: Bool) async throws -> Bool {
        var early: Reading?
        var full: Reading?
        do {
            for try await reading in readNames(picture) {
                try Task.checkCancellation()
                if !reading.isEarly {
                    full = reading
                } else if reading.outcome == .found {
                    early = reading
                    showResult(Done(reading, photo: shown, rest: .reading))
                    lookup = Task { await lookUp(reading) }
                }
            }
            // A cancelled stream just ends.
            try Task.checkCancellation()
            if full == nil { throw ReadingError(reason: "The reading ended too soon") }
        } catch {
            if Task.isCancelled { throw CancellationError() }
            guard early != nil else { throw error as? ReadingError ?? ReadingError(reason: "\(error)") }
            // The names that were read are right. Say that there may be more.
            Self.log.warning("The rest was not read: \(String(describing: error))")
            update { $0.rest = .failed }
            await lookup?.value
            return true
        }
        guard let reading = full else { return false }

        if reading.outcome != .found {
            lookup?.cancel()
            if reading.outcome == .nothing && !isLast { return false }
            state = try unresolved(reading, shown)
            message = nil
        } else if let early {
            let hasSameNames = reading.names == early.names
            update { done in
                let onScreen = done.result
                let labels = onScreen.medicines.filter { hasSameNames || $0.isLabelAnswered }
                done.reading = reading
                done.result = reading.result.inOrder(of: onScreen.names).withLabels(labels)
                done.isLookingUp = done.isLookingUp || !hasSameNames
                if !hasSameNames { done.problem = nil }
                done.rest = .read
                done.added = reading.result.names.filter { !onScreen.names.contains($0) }
            }
            // The core keeps its answers, so nothing is fetched twice.
            await lookup?.value
            try Task.checkCancellation()
            if !hasSameNames { await lookUp(reading) }
        } else {
            showResult(Done(reading, photo: shown))
            await lookUp(reading)
        }
        return true
    }

    private func showResult(_ done: Done) {
        message = nil
        state = .done(done)
    }

    private func unresolved(_ reading: Reading, _ photo: Photo) throws -> State {
        switch reading.outcome {
        case .uncertain: return .unresolved(reading.message, photo)
        case .badImage: throw UnreadablePhoto()
        default:
            return .unresolved(
                reading.hasText ? "No medicine found. Move closer" : "No text found. Move closer",
                photo
            )
        }
    }

    /// Changes the result on screen, if it is still there.
    private func update(_ change: (inout Done) -> Void) {
        guard case .done(var done) = state else { return }
        change(&done)
        state = .done(done)
    }

    /// Fills in the labels of `reading` as they arrive. The names stay whatever happens.
    /// If more names were read since, the rest is left to their own lookup.
    private func lookUp(_ reading: Reading) async {
        do {
            for try await labels in labelsOf(reading) {
                if Task.isCancelled { return }
                update { done in
                    let isForAll = done.reading.names == reading.names
                    let arrived = labels.result.medicines.filter {
                        $0.isLabelAnswered || (isForAll && !$0.isLabelPending)
                    }
                    done.result = done.result.withLabels(arrived)
                    done.isLookingUp = !(labels.isComplete && isForAll)
                    done.problem = isForAll ? labels.problem : nil
                }
            }
        } catch {
            if Task.isCancelled { return }
            Self.log.warning("No labels: \(String(describing: error))")
            update { done in
                guard done.reading.names == reading.names else { return }
                done.result = done.result.withoutPendingLabels()
                done.isLookingUp = false
                done.problem = .service
            }
        }
    }

    /// Looks up the labels that could not be reached once more. The photo is not read
    /// again.
    @discardableResult
    func tryLabelsAgain() -> Task<Void, Never>? {
        guard case .done(var done) = state, done.canTryAgain else { return nil }
        done.result = done.result.withLabelsPendingAgain()
        done.isLookingUp = true
        done.problem = nil
        state = .done(done)
        let reading = done.reading
        let job = Task { await lookUp(reading) }
        self.job = job
        return job
    }

    private var lastSaid: Photo?
    private var said: [Medicine] = []

    /// Whether this scan is being shown for the first time.
    func isNew(_ shown: Done) -> Bool { shown.photo != lastSaid }

    /// What to read aloud now: the first names, any that are added, and each label when
    /// it is there. Every sentence is given once, also after another try.
    func sentencesToSay(_ shown: Done) -> [String] {
        if isNew(shown) { said = [] }
        lastSaid = shown.photo
        // How well a name was read can change with the rest, and is no news.
        func plain(_ medicine: Medicine) -> Medicine {
            var medicine = medicine
            medicine.confidence = nil
            return medicine
        }
        let medicines = shown.result.medicines
        let saidNames = Set(said.map(\.genericName))
        let added = medicines.filter { !saidNames.contains($0.genericName) }
        let names: [String]
        if added.isEmpty {
            names = []
        } else if saidNames.isEmpty || !saidNames.isSubset(of: shown.result.names) {
            names = shown.result.spokenNames
        } else {
            names = ScanResult.spokenAdditions(added)
        }
        let labels = shown.result.spokenLabels(except: medicines.filter { said.contains(plain($0)) })
        said += medicines.map(plain)
        return names + labels
    }

    /// Closes the result, or gives up on the scan that is running.
    func scanAgain() {
        cancelJobs()
        state = .idle
    }

    /// For when the live picture is back. Not while a photo is being read.
    func forgetTaken() {
        taken = nil
    }

    private func cancelJobs() {
        job?.cancel()
        lookup?.cancel()
        lookup = nil
    }

    /// Runs `work` off the main thread. Throws if the scan was given up meanwhile.
    private static func inBackground<Value>(_ work: @escaping @Sendable () -> Value) async throws -> Value {
        let value = await Task.detached(priority: .userInitiated, operation: work).value
        try Task.checkCancellation()
        return value
    }
}
