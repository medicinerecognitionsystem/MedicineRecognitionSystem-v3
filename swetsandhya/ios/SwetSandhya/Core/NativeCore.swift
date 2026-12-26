import Foundation

/// What came back from a label service. The core repeats a request that failed, but
/// not one that took too long.
enum Answer: Equatable {
    /// Any HTTP status, also 404 and 500.
    case response(status: Int, body: Data)
    case timeout
    case failed
}

/// The core failed, which says nothing about the photo.
struct ReadingError: Error {
    var reason = "The core could not read the photo"
}

/// The C++ core, which reads photos and chooses labels. Blocking, so for background
/// threads only. Its memory is freed when nothing refers to it any more; its steps
/// and lookups do.
final class NativeCore: @unchecked Sendable {
    private let core: MRCore

    /// Loads the models and lists in `folder`. Takes a moment.
    init(folder: String) throws {
        core = try MRCore(folder: folder)
    }

    /// The files are at the top of the app's bundle.
    static func bundled() throws -> NativeCore {
        guard let folder = Bundle.main.resourcePath else { throw ReadingError(reason: "No bundle") }
        return try NativeCore(folder: folder)
    }

    /// Opens a photo to be read in two steps. This part is quick.
    func steps(_ picture: Picture) throws -> NativeSteps {
        let opened: MRSteps?
        switch picture {
        case .photo(let photo):
            opened = core.steps(for: photo.data)
        case .pixels(let pixels):
            opened = core.steps(pixels: Data(pixels.values), width: pixels.width, height: pixels.height)
        }
        guard let steps = opened else {
            throw ReadingError(reason: "The core could not open the photo")
        }
        return NativeSteps(steps)
    }

    func lookUp(_ scan: NativeScan) throws -> NativeLookup {
        guard let lookup = core.lookup(for: scan.scan) else { throw ReadingError.noMemory }
        return NativeLookup(lookup)
    }

    /// The labels and names looked up so far, for `restore` after the next start.
    func saved() throws -> Data {
        guard let saved = core.savedLabels() else { throw ReadingError.noMemory }
        return saved
    }

    /// False if `saved` is damaged. Nothing is changed then.
    func restore(_ saved: Data) -> Bool { core.restore(saved) }
}

private extension ReadingError {
    static let noMemory = ReadingError(reason: "The core ran out of memory")
}

/// What the core read in one photo. It can stay with the result on screen for
/// another lookup.
final class NativeScan: @unchecked Sendable {
    fileprivate let scan: MRScan
    let json: Data

    fileprivate init(_ scan: MRScan) throws {
        guard let json = scan.json else { throw ReadingError.noMemory }
        self.scan = scan
        self.json = json
    }
}

/// One photo read in two steps: its largest lines first, then the rest. Both take
/// seconds and belong on one background thread; only `stop` is for any thread.
/// They give nil if the reading was stopped or failed.
final class NativeSteps: @unchecked Sendable {
    private let steps: MRSteps

    fileprivate init(_ steps: MRSteps) { self.steps = steps }

    func first() throws -> NativeScan? { try steps.first().map(NativeScan.init) }

    /// Whether `first` left lines unread, so that its result is an early one.
    var hasMore: Bool { steps.hasMore() }

    /// What all lines say together.
    func full() throws -> NativeScan? { try steps.full().map(NativeScan.init) }

    /// Ends the reading after the few lines it is at. Finding the lines cannot be stopped.
    func stop() { steps.stop() }
}

/// What the app asks for next while it looks up labels.
struct LabelRequest: Equatable {
    let url: String
    let timeoutMillis: Int
    let delayMillis: Int
}

/// The labels for one scan. The core says what to fetch, the app fetches it.
final class NativeLookup {
    private let lookup: MRLookup

    fileprivate init(_ lookup: MRLookup) { self.lookup = lookup }

    /// Nil when nothing is left to ask.
    func next() -> LabelRequest? {
        lookup.next().map {
            LabelRequest(url: $0.url, timeoutMillis: $0.timeoutMillis, delayMillis: $0.delayMillis)
        }
    }

    func answer(_ answer: Answer) {
        switch answer {
        case .response(let status, let body): lookup.answer(status: status, body: body)
        case .timeout: lookup.answerTimeout()
        case .failed: lookup.answerFailed()
        }
    }

    /// Names and labels as v2's server sent them. A label still to come is "unreachable".
    func json() throws -> Data {
        guard let json = lookup.json() else { throw ReadingError.noMemory }
        return json
    }
}
