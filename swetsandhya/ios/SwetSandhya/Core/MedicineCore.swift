import Foundation
import os

/// Everything v2's server did, on the phone and without internet: reads the names in a
/// photo and says what they are for. One for the whole app, because the models take a
/// second to load and a few hundred megabytes to run.
final class MedicineCore: Sendable {
    private static let log = Logger(subsystem: "np.edu.mrs.swetsandhya", category: "core")

    let descriptions = Descriptions()
    private let shared = Shared { try NativeCore.bundled() }
    /// One photo at a time: the next scan waits here until a stopped one is back.
    private let readingQueue = DispatchQueue(
        label: "np.edu.mrs.swetsandhya.reading", qos: .userInitiated, autoreleaseFrequency: .workItem
    )

    /// Loads the models ahead of the first scan. Returns at once.
    func prepare() {
        readingQueue.async { [shared] in
            do {
                try shared.use { _ in }
            } catch {
                MedicineCore.log.error("The models do not load: \(String(describing: error))")
            }
        }
    }

    /// Frees the models' memory until the next scan. A running scan is finished first.
    func letGo() {
        // It can have to wait for the models to finish loading.
        DispatchQueue.global(qos: .utility).async { [shared] in shared.letGo() }
    }

    /// The names in `picture`: first those in its largest lines, if there are many lines,
    /// and then all. Only the last reading counts. Cancelling stops the core.
    func read(_ picture: Picture) -> AsyncThrowingStream<Reading, Error> {
        AsyncThrowingStream { continuation in
            // The steps block their thread, so another one has to stop them.
            let stopper = Stopper()
            continuation.onTermination = { _ in stopper.stop() }
            readingQueue.async { [shared, descriptions] in
                do {
                    if stopper.isStopped { throw CancellationError() }
                    try shared.use { core in
                        let steps = try core.steps(picture)
                        stopper.watch(steps)
                        guard let first = try steps.first() else { throw ReadingError() }
                        let isEarly = steps.hasMore
                        continuation.yield(try Reading(json: first.json, isEarly: isEarly, known: descriptions.of))
                        if isEarly {
                            guard let full = try steps.full() else { throw ReadingError() }
                            continuation.yield(try Reading(json: full.json, known: descriptions.of))
                        }
                    }
                    continuation.finish()
                } catch {
                    // Nobody is listening any more if it was stopped.
                    continuation.finish(throwing: error)
                }
            }
        }
    }
}

/// The object in the core's JSON.
func object(_ json: Data) throws -> [String: Any] {
    guard let object = try JSONSerialization.jsonObject(with: json) as? [String: Any] else {
        throw ReadingError(reason: "The core's answer is not an object")
    }
    return object
}

/// Lets any thread stop steps that are running, or that have yet to begin.
private final class Stopper: @unchecked Sendable {
    private let lock = NSLock()
    private var steps: NativeSteps?
    private var hasStopped = false

    var isStopped: Bool { lock.withLock { hasStopped } }

    func watch(_ steps: NativeSteps) {
        lock.withLock {
            if hasStopped { steps.stop() } else { self.steps = steps }
        }
    }

    /// Also called when the reading is over, to let go of the photo.
    func stop() {
        lock.withLock {
            hasStopped = true
            steps?.stop()
            steps = nil
        }
    }
}
