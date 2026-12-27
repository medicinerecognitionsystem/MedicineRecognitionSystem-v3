import XCTest
@testable import SwetSandhya

final class ReadingTests: XCTestCase {
    private func reading(
        _ status: String, medicines: String = "[]", lines: String = "[]", message: String = ""
    ) throws -> Reading {
        try Reading(json: Data("""
        {"status": "\(status)", "message": "\(message)", "medicines": \(medicines),
         "uncertain": [], "lines": \(lines)}
        """.utf8)) { name in
            switch name {
            case "Paracetamol": return .described(Description(purpose: "Pain", warning: "Liver"))
            case "Caffeine": return .nothing
            default: return .unavailable
            }
        }
    }

    func testNamesComeWithWhatIsKnownAboutThem() throws {
        let found = try reading("found", medicines: """
        [{"name": "Paracetamol", "confidence": 94, "matchedBy": "ingredient",
          "printedAs": "paracetamo"},
         {"name": "Caffeine", "confidence": 100, "matchedBy": "brand", "printedAs": "x"},
         {"name": "Aspirin", "matchedBy": "brand", "printedAs": "y"}]
        """)

        XCTAssertEqual(found.outcome, .found)
        let medicines = found.result.medicines
        XCTAssertEqual(medicines.map(\.genericName), ["Paracetamol", "Caffeine", "Aspirin"])
        XCTAssertEqual(medicines.map(\.isUnclear), [true, false, false])
        XCTAssertEqual(medicines.map(\.purpose), ["Pain", "", ""])
        XCTAssertEqual(medicines.map(\.warning), ["Liver", "", ""])
        XCTAssertEqual(medicines.map(\.isUnavailable), [false, false, true])
    }

    func testOtherOutcomes() throws {
        let unsure = try reading("uncertain", message: "Could be X or Y. Check the packet")
        XCTAssertEqual(unsure.outcome, .uncertain)
        XCTAssertEqual(unsure.message, "Could be X or Y. Check the packet")
        XCTAssertEqual(try reading("nothing").outcome, .nothing)
        XCTAssertEqual(try reading("bad_image").outcome, .badImage)
        XCTAssertThrowsError(try Reading(json: Data("{}".utf8)) { _ in .nothing })
    }

    func testOnlyLettersCountAsText() throws {
        XCTAssertFalse(try reading("nothing").hasText)
        XCTAssertFalse(try reading("nothing", lines: #"[{"text": "12-3"}]"#).hasText)
        XCTAssertTrue(
            try reading("nothing", lines: #"[{"text": "12-3"}, {"text": "Batch"}]"#).hasText
        )
    }
}
