import Foundation
import os

/// Everything v2's server did, on the phone: reads the names in a photo, then asks
/// RxNav and openFDA for their labels. One for the whole app, because the models take
/// a second to load and a few hundred megabytes to run.
final class MedicineCore: Sendable {
    private static let log = Logger(subsystem: "np.edu.mrs.swetsandhya", category: "core")

    private let web: LabelWeb
    private let savedLabels: SavedLabels
    private let shared: Shared<NativeCore>
    /// One photo at a time: the next scan waits here until a stopped one is back.
    private let readingQueue = DispatchQueue(
        label: "np.edu.mrs.swetsandhya.reading", qos: .userInitiated, autoreleaseFrequency: .workItem
    )

    init(web: LabelWeb = LabelWeb(), savedLabels: SavedLabels = SavedLabels()) {
        self.web = web
        self.savedLabels = savedLabels
        shared = Shared {
            let core = try NativeCore.bundled()
            if let labels = savedLabels.read(), !core.restore(labels) {
                MedicineCore.log.warning("The saved labels are damaged")
            }
            return core
        }
    }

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
            readingQueue.async { [shared] in
                do {
                    if stopper.isStopped { throw CancellationError() }
                    try shared.use { core in
                        let steps = try core.steps(picture)
                        stopper.watch(steps)
                        guard let first = try steps.first() else { throw ReadingError() }
                        let isEarly = steps.hasMore
                        continuation.yield(try Reading(scan: first, isEarly: isEarly))
                        if isEarly {
                            guard let full = try steps.full() else { throw ReadingError() }
                            continuation.yield(try Reading(scan: full, isEarly: false))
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

    /// The labels of what was read, after every request and when all are there.
    func labels(_ reading: Reading) -> AsyncThrowingStream<Labels, Error> {
        AsyncThrowingStream { continuation in
            let task = Task.detached(priority: .userInitiated) {
                do {
                    try await self.lookUp(reading) { continuation.yield($0) }
                    continuation.finish()
                } catch {
                    continuation.finish(throwing: error)
                }
            }
            continuation.onTermination = { _ in task.cancel() }
        }
    }

    private func lookUp(_ reading: Reading, found: (Labels) -> Void) async throws {
        guard let scan = reading.scan else { throw ReadingError(reason: "Nothing was read") }
        // Not here if the models must be loaded again: that would block Swift's own threads.
        let core = try await withCheckedThrowingContinuation {
            (continuation: CheckedContinuation<NativeCore, Error>) in
            DispatchQueue.global(qos: .userInitiated).async { [shared] in
                continuation.resume(with: Result { try shared.acquire() })
            }
        }
        defer { shared.release() }

        let lookup = try core.lookUp(scan)
        var problem: LabelProblem?
        var hasAsked = false
        func soFar(isComplete: Bool) throws -> Labels {
            Labels(
                result: ScanResult(json: try object(lookup.json()), isComplete: isComplete),
                isComplete: isComplete,
                problem: problem
            )
        }
        // Also when it was cancelled. Runs before `release`.
        defer { if hasAsked { save(core) } }

        while let request = lookup.next() {
            hasAsked = true
            try await Task.sleep(for: .milliseconds(request.delayMillis))
            let answer = try await web.get(request.url, timeoutMillis: request.timeoutMillis)
            problem = answer.problem ?? problem
            lookup.answer(answer)
            found(try soFar(isComplete: false))
        }
        found(try soFar(isComplete: true))
    }

    private func save(_ core: NativeCore) {
        do {
            try savedLabels.write(core.saved())
        } catch {
            // They are looked up again next time.
            MedicineCore.log.warning("Could not save the labels: \(String(describing: error))")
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

/// Labels already looked up, so that the same medicine needs no internet. The file
/// shows which medicines were scanned, so it stays out of backups.
final class SavedLabels: @unchecked Sendable {
    private let folder: URL
    private let lock = NSLock()

    private var file: URL { folder.appending(path: "labels.json") }

    init(folder: URL = URL.applicationSupportDirectory.appending(path: "SwetSandhya")) {
        self.folder = folder
    }

    /// Nil if nothing is saved yet.
    func read() -> Data? {
        lock.withLock { try? Data(contentsOf: file) }
    }

    func write(_ labels: Data) throws {
        try lock.withLock {
            var folder = self.folder
            try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
            // For the folder, because replacing a file loses its own mark.
            var values = URLResourceValues()
            values.isExcludedFromBackup = true
            try folder.setResourceValues(values)
            try labels.write(to: file, options: .atomic)
        }
    }
}
