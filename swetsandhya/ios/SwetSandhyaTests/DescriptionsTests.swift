import XCTest
@testable import SwetSandhya

/// The descriptions that come with the app.
final class DescriptionsTests: XCTestCase {
    private let descriptions = Descriptions()

    func testDescribesAnIngredientByTheNameOnThePacket() {
        guard case .described(let paracetamol) = descriptions.of("Paracetamol") else {
            return XCTFail("\(descriptions.of("Paracetamol"))")
        }
        XCTAssertTrue(paracetamol.purpose.contains("pain reliever"), paracetamol.purpose)
        XCTAssertFalse(paracetamol.warning.lowercased().contains("acetaminophen"))
        XCTAssertEqual(descriptions.of("Not a medicine"), .nothing)
    }

    func testKnowsItsAge() throws {
        XCTAssertGreaterThan(try XCTUnwrap(descriptions.date), "2026-12-01")
    }

    func testAMissingOrDamagedFileIsNotTheSameAsNoDescription() throws {
        XCTAssertEqual(Descriptions(file: nil).of("Ibuprofen"), .unavailable)

        let damaged = FileManager.default.temporaryDirectory.appending(path: UUID().uuidString)
        try Data(repeating: 120, count: 5000).write(to: damaged)
        defer { try? FileManager.default.removeItem(at: damaged) }
        XCTAssertEqual(Descriptions(file: damaged).of("Ibuprofen"), .unavailable)
        XCTAssertNil(Descriptions(file: damaged).date)
    }
}
