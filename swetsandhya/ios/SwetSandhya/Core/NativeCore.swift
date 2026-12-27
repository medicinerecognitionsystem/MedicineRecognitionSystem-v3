import Foundation

/// The core failed, which says nothing about the photo.
struct ReadingError: Error {
    var reason = "The core could not read the photo"
}

/// The C++ core, which reads photos. Blocking, so for background threads only. Its
/// memory is freed when nothing refers to it any more; its steps do.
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
}

/// What the core read in one photo.
struct NativeScan: Sendable {
    let json: Data

    fileprivate init(_ scan: MRScan) throws {
        guard let json = scan.json else { throw ReadingError(reason: "The core ran out of memory") }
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
