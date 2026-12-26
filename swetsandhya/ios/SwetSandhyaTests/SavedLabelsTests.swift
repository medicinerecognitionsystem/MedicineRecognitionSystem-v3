import XCTest
@testable import SwetSandhya

final class SavedLabelsTests: XCTestCase {
    func testLabelsAreKeptOutsideBackups() throws {
        let folder = URL.temporaryDirectory.appending(path: UUID().uuidString)
        defer { try? FileManager.default.removeItem(at: folder) }
        let labels = SavedLabels(folder: folder)
        XCTAssertNil(labels.read())

        try labels.write(Data("one".utf8))
        try labels.write(Data("two".utf8))

        XCTAssertEqual(SavedLabels(folder: folder).read(), Data("two".utf8))
        let values = try folder.resourceValues(forKeys: [.isExcludedFromBackupKey])
        XCTAssertEqual(values.isExcludedFromBackup, true)
    }
}
