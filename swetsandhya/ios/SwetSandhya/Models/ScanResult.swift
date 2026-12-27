import Foundation

/// One ingredient recognised on a package. Blank fields mean that its label had none.
struct Medicine: Equatable {
    let genericName: String
    let purpose: String
    let warning: String
    /// How closely the printed name matched, 0 to 100.
    var confidence: Int?
    /// The descriptions could not be opened, which is not the same as none.
    var isUnavailable = false

    var isUnclear: Bool { confidence.map { $0 < 100 } ?? false }

    var hasPurpose: Bool { !purpose.isBlank }
    var hasWarning: Bool { !warning.isBlank }

    /// The purpose without the word "Purpose" that labels open it with.
    var purposeText: String {
        (purpose.dropping(prefix: #"^\s*purposes?\b[\s:]*"#) ?? purpose)
            .trimmingCharacters(in: .whitespacesAndNewlines)
            .capitalisedFirst
    }

    /// "Do not use" when the label opens with it, so the text need not repeat it.
    var warningTitle: String { doNotUse == nil ? "Warning" : "Do not use" }
    var warningText: String { doNotUse ?? warning }

    var doNotUse: String? {
        guard
            let rest = warning.dropping(prefix: #"^\s*do not use\b[\s:]*"#),
            !rest.isBlank
        else { return nil }
        return rest.trimmingCharacters(in: .whitespacesAndNewlines).capitalisedFirst
    }
}

/// Everything recognised in a single photo.
struct ScanResult: Equatable {
    let medicines: [Medicine]

    var names: [String] { medicines.map(\.genericName) }

    init(medicines: [Medicine]) {
        self.medicines = medicines
    }

    /// The core's list of names, each with what is `known` about it.
    init(found: [[String: Any]], known: (String) -> Known) {
        medicines = found.map { found in
            let name = found["name"] as? String ?? "Unnamed medicine"
            let about = known(name)
            var description = Description(purpose: "", warning: "")
            if case .described(let found) = about { description = found }
            return Medicine(
                genericName: name,
                purpose: description.purpose,
                warning: description.warning,
                confidence: (found["confidence"] as? NSNumber)?.intValue,
                isUnavailable: about == .unavailable
            )
        }
    }

    /// With the medicines in `shown` first, in that order, so that nothing on screen moves.
    func inOrder(of shown: [String]) -> ScanResult {
        let known = shown.flatMap { name in medicines.filter { $0.genericName == name } }
        return ScanResult(medicines: known + medicines.filter { !shown.contains($0.genericName) })
    }
}

private extension String {
    var isBlank: Bool { trimmingCharacters(in: .whitespacesAndNewlines).isEmpty }

    var capitalisedFirst: String { prefix(1).uppercased() + dropFirst() }

    /// What follows a case-insensitive regular expression, or nil without a match.
    func dropping(prefix pattern: String) -> String? {
        range(of: pattern, options: [.regularExpression, .caseInsensitive])
            .map { String(self[$0.upperBound...]) }
    }
}
