import Foundation

/// What the phone read in one photo. No network was needed for it.
final class Reading: Equatable, Sendable {
    enum Outcome: Equatable {
        case found, uncertain, nothing, badImage
    }

    let outcome: Outcome
    /// The names, and what is known about them.
    let result: ScanResult
    /// "Could be X or Y. Check the packet", when the outcome is `uncertain`.
    let message: String
    /// Whether there were any letters at all.
    let hasText: Bool
    /// Only the largest lines were read so far. Then a name that was found is right,
    /// but others may follow, and any other outcome means nothing yet.
    let isEarly: Bool

    /// In no order: the first names can come in another one than all of them.
    var names: Set<String> { Set(result.names) }

    init(
        _ outcome: Outcome,
        result: ScanResult = ScanResult(medicines: []),
        message: String = "",
        hasText: Bool = true,
        isEarly: Bool = false
    ) {
        self.outcome = outcome
        self.result = result
        self.message = message
        self.hasText = hasText
        self.isEarly = isEarly
    }

    /// From the core's `scan_json`; its README lists the fields.
    convenience init(json: Data, isEarly: Bool = false, known: (String) -> Known) throws {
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
            result: ScanResult(found: medicines, known: known),
            message: json["message"] as? String ?? "",
            hasText: lines.contains { ($0["text"] as? String ?? "").contains(where: \.isLetter) },
            isEarly: isEarly
        )
    }

    static func == (one: Reading, other: Reading) -> Bool { one === other }
}
