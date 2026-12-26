import Foundation

/// What the phone read in one photo. No network was needed for it.
final class Reading: Equatable, Sendable {
    enum Outcome: Equatable {
        case found, uncertain, nothing, badImage
    }

    let outcome: Outcome
    /// The names, with labels still to come.
    let result: ScanResult
    /// "Could be X or Y. Check the packet", when the outcome is `uncertain`.
    let message: String
    /// Whether there were any letters at all.
    let hasText: Bool
    /// Only the largest lines were read so far. Then a name that was found is right,
    /// but others may follow, and any other outcome means nothing yet.
    let isEarly: Bool
    let scan: NativeScan?

    /// In no order: the first names can come in another one than all of them.
    var names: Set<String> { Set(result.names) }

    init(
        _ outcome: Outcome,
        result: ScanResult = ScanResult(medicines: []),
        message: String = "",
        hasText: Bool = true,
        isEarly: Bool = false,
        scan: NativeScan? = nil
    ) {
        self.outcome = outcome
        self.result = result
        self.message = message
        self.hasText = hasText
        self.isEarly = isEarly
        self.scan = scan
    }

    /// From the core's `scan_json`; its README lists the fields.
    convenience init(json: Data, isEarly: Bool = false, scan: NativeScan? = nil) throws {
        let json = try object(json)
        guard let status = json["status"] as? String,
              let medicines = json["medicines"] as? [[String: Any]],
              let lines = json["lines"] as? [[String: Any]] else {
            throw ReadingError(reason: "The core's answer lacks a field")
        }
        let outcome: Outcome
        switch status {
        case "found": outcome = .found
        case "uncertain": outcome = .uncertain
        case "bad_image": outcome = .badImage
        default: outcome = .nothing
        }
        self.init(
            outcome,
            result: ScanResult(found: medicines),
            message: json["message"] as? String ?? "",
            hasText: lines.contains { ($0["text"] as? String ?? "").contains(where: \.isLetter) },
            isEarly: isEarly,
            scan: scan
        )
    }

    convenience init(scan: NativeScan, isEarly: Bool) throws {
        try self.init(json: scan.json, isEarly: isEarly, scan: scan)
    }

    static func == (one: Reading, other: Reading) -> Bool { one === other }
}

/// The names of a `Reading` with the labels that have arrived so far.
struct Labels: Equatable {
    let result: ScanResult
    let isComplete: Bool
    /// Why a label is missing, if one could not be fetched.
    var problem: LabelProblem?
}

/// Why the label service gave nothing, for the person holding the phone.
enum LabelProblem: String {
    case noConnection = "Can't reach the label service. Check your internet"
    case timeout = "The label service took too long"
    case service = "Can't reach the label service. Try again later"

    var text: String { rawValue }
}

extension Answer {
    /// Nil for an answer the core can use; 404 means that there is no such label.
    var problem: LabelProblem? {
        switch self {
        case .failed: return .noConnection
        case .timeout: return .timeout
        case .response(let status, _): return status == 200 || status == 404 ? nil : .service
        }
    }
}
