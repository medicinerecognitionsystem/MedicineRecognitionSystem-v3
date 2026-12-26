import XCTest
@testable import SwetSandhya

final class SharedTests: XCTestCase {
    private final class Thing {}
    private struct NoMemory: Error {}

    private var made = 0
    private lazy var shared = Shared<Thing> { [unowned self] in
        made += 1
        return Thing()
    }

    func testIsMadeOnceWhenItIsFirstNeeded() throws {
        _ = shared
        XCTAssertEqual(made, 0)
        try shared.use { first in try shared.use { XCTAssertTrue($0 === first) } }
        try shared.use { _ in }
        XCTAssertEqual(made, 1)
    }

    func testLetGoWhileIdleItIsFreedAndMadeAgainWhenNeeded() throws {
        weak var first: Thing?
        try shared.use { first = $0 }
        XCTAssertNotNil(first)

        shared.letGo()
        XCTAssertNil(first)

        try shared.use { _ in }
        XCTAssertEqual(made, 2)
    }

    func testLetGoWhileInUseItIsFreedOnlyAfterwards() throws {
        weak var thing: Thing?
        try shared.use {
            thing = $0
            shared.letGo()
            // Another user meanwhile gets the same one, and keeps it.
            try shared.use { _ in }
            shared.letGo()
        }
        XCTAssertNil(thing)
        XCTAssertEqual(made, 1)
    }

    func testANewUserKeepsIt() throws {
        try shared.use { outer in
            shared.letGo()
            try shared.use { XCTAssertTrue($0 === outer) }
        }
        try shared.use { _ in }
        XCTAssertEqual(made, 1)
    }

    func testFailingToMakeItCanBeTriedAgain() throws {
        var tries = 0
        let shaky = Shared<Thing> {
            tries += 1
            if tries == 1 { throw NoMemory() }
            return Thing()
        }

        XCTAssertThrowsError(try shaky.use { _ in })
        try shaky.use { _ in }
        XCTAssertEqual(tries, 2)
    }
}
