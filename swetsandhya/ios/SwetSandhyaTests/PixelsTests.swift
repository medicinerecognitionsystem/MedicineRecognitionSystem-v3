import XCTest
@testable import SwetSandhya

/// The same cases as in the Android app's `ShrinkTest`.
final class PixelsTests: XCTestCase {
    private func grey(_ levels: [UInt8], width: Int) -> Pixels {
        Pixels(
            values: levels.flatMap { [$0, $0, $0, 255] }, width: width, height: levels.count / width
        )
    }

    private func blank(_ width: Int, _ height: Int) -> Pixels {
        Pixels(values: [UInt8](repeating: 0, count: width * height * 4), width: width, height: height)
    }

    private func levels(_ pixels: Pixels?) -> [UInt8]? {
        pixels.map { pixels in stride(from: 0, to: pixels.values.count, by: 4).map { pixels.values[$0] } }
    }

    func testNeverEnlarges() {
        XCTAssertNil(blank(1000, 600).shrunk(to: 1000))
        XCTAssertNil(blank(600, 1000).shrunk(to: 1000))
    }

    func testTheLongestSideGetsTheSizeAndTheShapeStays() throws {
        func size(_ width: Int, _ height: Int) throws -> [Int] {
            let small = try XCTUnwrap(blank(width, height).shrunk(to: 1000))
            return [small.width, small.height]
        }
        XCTAssertEqual(try size(2122, 1463), [1000, 689])
        XCTAssertEqual(try size(900, 1600), [563, 1000])
        XCTAssertEqual(try size(3000, 1), [1000, 1])
    }

    func testANewPixelIsTheAverageOfTheAreaItCovers() {
        XCTAssertEqual(levels(grey([0, 100, 200, 200], width: 4).shrunk(to: 2)), [50, 200])
        // The middle one of three belongs half to each side.
        XCTAssertEqual(levels(grey([0, 90, 135], width: 3).shrunk(to: 2)), [30, 120])
    }

    func testRowsAreAveragedLikeColumnsAndColoursStayApart() {
        let red: [UInt8] = [255, 0, 0, 255]
        let blue: [UInt8] = [0, 0, 255, 255]
        let tall = Pixels(
            values: [red, red, blue, blue, red, red, red, red].flatMap { $0 }, width: 2, height: 4
        )

        XCTAssertEqual(
            tall.shrunk(to: 2), Pixels(values: [128, 0, 128, 255] + red, width: 1, height: 2)
        )
    }

    func testAnEvenPictureStaysEvenAtAnySize() throws {
        for (width, height) in [(1601, 1199), (1003, 1001), (1999, 7)] {
            let even = grey([UInt8](repeating: 137, count: width * height), width: width)
            let small = try XCTUnwrap(levels(even.shrunk(to: 1000)))
            XCTAssertTrue(small.allSatisfy { $0 == 137 })
        }
    }
}
