import XCTest
@testable import SwetSandhya

final class ScanResultTests: XCTestCase {
    private func purpose(_ text: String) -> Medicine {
        Medicine(genericName: "X", purpose: text, warning: "")
    }

    private func warning(_ text: String) -> Medicine {
        Medicine(genericName: "X", purpose: "", warning: text)
    }

    func testThePurposeDropsItsOwnLabel() {
        XCTAssertEqual(
            purpose("Purpose pain reliever/fever reducer").purposeText,
            "Pain reliever/fever reducer"
        )
        XCTAssertEqual(purpose("Purposes: antacid").purposeText, "Antacid")
        XCTAssertEqual(purpose("Pain reliever").purposeText, "Pain reliever")
        XCTAssertEqual(purpose("").purposeText, "")
    }

    func testDoNotUseMovesFromTheTextToTheTitle() {
        let medicine = warning("Do not use if you have ever had an allergic reaction")

        XCTAssertEqual(medicine.warningTitle, "Do not use")
        XCTAssertEqual(medicine.warningText, "If you have ever had an allergic reaction")
    }

    func testAnyOtherWarningIsUntouched() {
        for text in ["Liver warning: contains acetaminophen", "Do not use"] {
            XCTAssertEqual(warning(text).warningTitle, "Warning")
            XCTAssertEqual(warning(text).warningText, text)
        }
    }

    func testWhatIsOnScreenKeepsItsPlaceAndNewNamesComeLast() {
        let all = ScanResult(medicines: ["A", "B", "C"].map {
            Medicine(genericName: $0, purpose: "", warning: "")
        })

        XCTAssertEqual(all.inOrder(of: ["C", "Gone", "B"]).names, ["C", "B", "A"])
    }
}
