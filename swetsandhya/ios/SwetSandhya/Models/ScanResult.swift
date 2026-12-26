import Foundation

/// One medicine recognised on a package. Blank fields mean the label had none.
struct Medicine: Equatable {
    let genericName: String
    let purpose: String
    let warning: String
    /// How closely the printed name matched, 0 to 100.
    var confidence: Int?
    /// The label details could not be fetched, which is not the same as none.
    var isLabelUnreachable = false
    /// The label details are still being fetched.
    var isLabelPending = false

    /// openFDA has answered, also if it has no label.
    var isLabelAnswered: Bool { !isLabelPending && !isLabelUnreachable }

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
///
/// The core answers as v2's server did, with three parallel fields rather than a list
/// of objects:
///
/// ```json
/// {
///   "genericName": "Ibuprofen, Aspirin",
///   "purpose":     ["Pain reliever", "Fever reducer"],
///   "do_not_use":  ["If allergic to NSAIDs", "Stomach ulcers"]
/// }
/// ```
///
/// `medicines` adds, in the same order, how clearly each name was read and what
/// became of its label.
///
/// `init(json:)` zips them into one `Medicine` each. A short, missing or
/// wrongly-typed field gives blank text rather than an error: a card with an
/// empty section is better than a failed scan.
struct ScanResult: Equatable {
    let medicines: [Medicine]

    var names: [String] { medicines.map(\.genericName) }

    init(medicines: [Medicine]) {
        self.medicines = medicines
    }

    /// The medicines a photo was found to show, before anything is known about them.
    init(found: [[String: Any]]) {
        medicines = found.map { found in
            Medicine(
                genericName: found["name"] as? String ?? "Unnamed medicine",
                purpose: "",
                warning: "",
                confidence: Self.confidence(in: found),
                isLabelPending: true
            )
        }
    }

    /// While the lookup is not complete, what cannot be reached is still to come.
    init(json: [String: Any], isComplete: Bool = true) {
        let names = (json["genericName"] as? String ?? "")
            .split(separator: ",")
            .map { $0.trimmingCharacters(in: .whitespacesAndNewlines) }
            .filter { !$0.isEmpty }
        let purposes = Self.strings(json["purpose"])
        let warnings = Self.strings(json["do_not_use"])
        let readings = json["medicines"] as? [Any] ?? []

        // Trust whichever field describes the most medicines, so a name list
        // that failed to split still surfaces every purpose sent.
        let count = max(names.count, purposes.count, warnings.count)

        medicines = (0..<count).compactMap { index in
            let name = index < names.count ? names[index] : ""
            let purpose = index < purposes.count ? purposes[index] : ""
            let warning = index < warnings.count ? warnings[index] : ""

            if name.isEmpty && purpose.isEmpty && warning.isEmpty { return nil }
            let reading = index < readings.count ? readings[index] as? [String: Any] : nil
            let isMissing = reading?["labelStatus"] as? String == "unreachable"
            return Medicine(
                genericName: name.isEmpty ? "Unnamed medicine" : name,
                purpose: purpose,
                warning: warning,
                confidence: reading.flatMap(Self.confidence),
                isLabelUnreachable: isMissing && isComplete,
                isLabelPending: isMissing && !isComplete
            )
        }
    }

    /// With the medicines in `shown` first, in that order, so that nothing on screen moves.
    func inOrder(of shown: [String]) -> ScanResult {
        let known = shown.flatMap { name in medicines.filter { $0.genericName == name } }
        return ScanResult(medicines: known + medicines.filter { !shown.contains($0.genericName) })
    }

    /// The same medicines, with what `labels` say about those of the same name.
    func withLabels(_ labels: [Medicine]) -> ScanResult {
        ScanResult(medicines: medicines.map { own in
            guard var label = labels.first(where: { $0.genericName == own.genericName }) else {
                return own
            }
            label.confidence = own.confidence
            return label
        })
    }

    /// For another try. The labels that were found stay.
    func withLabelsPendingAgain() -> ScanResult {
        ScanResult(medicines: medicines.map { medicine in
            var medicine = medicine
            if medicine.isLabelUnreachable {
                medicine.isLabelUnreachable = false
                medicine.isLabelPending = true
            }
            return medicine
        })
    }

    /// For a lookup that broke off.
    func withoutPendingLabels() -> ScanResult {
        ScanResult(medicines: medicines.map { medicine in
            var medicine = medicine
            if medicine.isLabelPending {
                medicine.isLabelUnreachable = true
                medicine.isLabelPending = false
            }
            return medicine
        })
    }

    private static func confidence(in reading: [String: Any]) -> Int? {
        (reading["confidence"] as? NSNumber)?.intValue
    }

    private static func strings(_ value: Any?) -> [String] {
        guard let items = value as? [Any] else { return [] }
        return items.map { item in
            item is NSNull ? "" : "\(item)".trimmingCharacters(in: .whitespacesAndNewlines)
        }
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
