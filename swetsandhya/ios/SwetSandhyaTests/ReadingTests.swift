import XCTest
@testable import SwetSandhya

final class ReadingTests: XCTestCase {
    private func reading(
        _ status: String, medicines: String = "[]", lines: String = "[]", message: String = ""
    ) throws -> Reading {
        try Reading(json: Data("""
        {"status": "\(status)", "message": "\(message)", "medicines": \(medicines),
         "uncertain": [], "lines": \(lines)}
        """.utf8))
    }

    func testNamesAreThereAtOnceWithTheirLabelsStillToCome() throws {
        let found = try reading("found", medicines: """
        [{"name": "Paracetamol", "confidence": 94, "matchedBy": "ingredient",
          "printedAs": "paracetamo"},
         {"name": "Caffeine", "confidence": 100, "matchedBy": "brand", "printedAs": "x"}]
        """)

        XCTAssertEqual(found.outcome, .found)
        let medicines = found.result.medicines
        XCTAssertEqual(medicines.map(\.genericName), ["Paracetamol", "Caffeine"])
        XCTAssertEqual(medicines.map(\.isUnclear), [true, false])
        XCTAssertTrue(medicines.allSatisfy(\.isLabelPending))
        XCTAssertFalse(medicines[0].isLabelUnreachable)
    }

    func testOtherOutcomes() throws {
        let unsure = try reading("uncertain", message: "Could be X or Y. Check the packet")
        XCTAssertEqual(unsure.outcome, .uncertain)
        XCTAssertEqual(unsure.message, "Could be X or Y. Check the packet")
        XCTAssertEqual(try reading("nothing").outcome, .nothing)
        XCTAssertEqual(try reading("bad_image").outcome, .badImage)
        XCTAssertThrowsError(try Reading(json: Data("{}".utf8)))
    }

    func testOnlyLettersCountAsText() throws {
        XCTAssertFalse(try reading("nothing").hasText)
        XCTAssertFalse(try reading("nothing", lines: #"[{"text": "12-3"}]"#).hasText)
        XCTAssertTrue(
            try reading("nothing", lines: #"[{"text": "12-3"}, {"text": "Batch"}]"#).hasText
        )
    }

    func testATimeoutAFailedConnectionAndAFailingServiceAreToldApart() {
        XCTAssertEqual(Answer.timeout.problem, .timeout)
        XCTAssertEqual(Answer.failed.problem, .noConnection)
        XCTAssertEqual(Answer.response(status: 503, body: Data()).problem, .service)
        XCTAssertNil(Answer.response(status: 200, body: Data()).problem)
        XCTAssertNil(Answer.response(status: 404, body: Data()).problem)
    }
}
