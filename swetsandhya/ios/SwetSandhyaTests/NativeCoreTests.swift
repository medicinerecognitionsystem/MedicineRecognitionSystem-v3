import UIKit
import XCTest
@testable import SwetSandhya

/// The real core through the Objective-C++ bridge, with the models in the app. Needs no
/// network. The same cases as in the Android app's `NativeCoreTest`.
final class NativeCoreTests: XCTestCase {
    private static var opened: Result<NativeCore, Error>!

    override class func setUp() {
        opened = Result { try NativeCore.bundled() }
    }

    override class func tearDown() {
        opened = nil
    }

    private func core() throws -> NativeCore { try Self.opened.get() }

    private func picture(_ size: CGSize, _ lines: [(text: String, at: CGPoint, height: CGFloat)]) -> Data {
        let format = UIGraphicsImageRendererFormat()
        format.scale = 1
        format.opaque = true
        return UIGraphicsImageRenderer(size: size, format: format).pngData { context in
            UIColor.white.setFill()
            context.fill(CGRect(origin: .zero, size: size))
            for line in lines {
                NSAttributedString(
                    string: line.text,
                    attributes: [
                        .font: UIFont.systemFont(ofSize: line.height), .foregroundColor: UIColor.black,
                    ]
                ).draw(at: line.at)
            }
        }
    }

    private func photo(of lines: String...) -> Data {
        picture(
            CGSize(width: 900, height: 160 * lines.count + 80),
            lines.enumerated().map { ($1, CGPoint(x: 40, y: 60 + 160 * $0), 90) }
        )
    }

    /// Whatever the data is: the core has to notice that it is no photo.
    private func picture(_ data: Data) -> Picture { .photo(Photo(data: data, format: .png)) }

    /// More lines than are read in the first step, the name in large print.
    private func manyLines() -> Data {
        let small = (0..<20).map { line in
            (
                text: "Keep this out of the reach of children \(line)",
                at: CGPoint(x: 40, y: 180 + line * 38),
                height: CGFloat(26)
            )
        }
        return picture(
            CGSize(width: 1000, height: 1000),
            [(text: "Ibuprofen", at: CGPoint(x: 40, y: 30), height: CGFloat(110))] + small
        )
    }

    private func reading(_ photo: Data) throws -> Reading {
        let steps = try core().steps(picture(photo))
        let first = try XCTUnwrap(steps.first())
        let scan = try steps.hasMore ? XCTUnwrap(steps.full()) : first
        return try Reading(json: scan.json) { _ in .nothing }
    }

    func testReadsAName() throws {
        let medicines = try reading(photo(of: "Ibuprofen 400 mg", "Tablets")).result.medicines

        XCTAssertEqual(medicines.map(\.genericName), ["Ibuprofen"])
    }

    func testReadsTheLargestLinesFirst() throws {
        let steps = try core().steps(picture(manyLines()))
        func lines(_ scan: NativeScan?) throws -> Int {
            let json = try object(XCTUnwrap(scan).json)
            XCTAssertEqual(json["status"] as? String, "found")
            return try XCTUnwrap(json["lines"] as? [Any]).count
        }

        let first = try lines(steps.first())
        XCTAssertTrue(steps.hasMore)
        XCTAssertGreaterThan(try lines(steps.full()), first)
    }

    /// Copies the core's files, changes them and tries to open a core with them.
    private func openCore(after change: (URL) throws -> Void) throws -> NativeCore {
        let folder = FileManager.default.temporaryDirectory.appending(path: UUID().uuidString)
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: folder) }
        let bundle = try XCTUnwrap(Bundle.main.resourceURL)
        for name in [
            "PP-OCRv6_det_small.onnx", "ch_ppocr_mobile_v2.0_cls_mobile.onnx", "PP-OCRv6_rec_small.onnx",
            "PP-OCRv6_rec_tiny.onnx", "ingredients.txt", "ingredients_extra.txt", "brands_nepal.csv",
        ] {
            try FileManager.default.copyItem(at: bundle.appending(path: name), to: folder.appending(path: name))
        }
        try change(folder)
        return try NativeCore(folder: folder.path(percentEncoded: false))
    }

    /// The core works without the tiny model, only slower, so nobody would notice.
    func testNeedsTheTinyModel() throws {
        let tiny = "PP-OCRv6_rec_tiny.onnx"
        XCTAssertNoThrow(try openCore { _ in })
        XCTAssertThrowsError(try openCore { try FileManager.default.removeItem(at: $0.appending(path: tiny)) })
        XCTAssertThrowsError(try openCore { try Data().write(to: $0.appending(path: tiny)) })
        // The core refuses a model of another kind, so it does open this one.
        XCTAssertThrowsError(try openCore {
            let direction = try Data(contentsOf: $0.appending(path: "ch_ppocr_mobile_v2.0_cls_mobile.onnx"))
            try direction.write(to: $0.appending(path: tiny))
        })
    }

    func testPixelsReadLikeTheirFile() throws {
        let file = manyLines()
        let pixels = try XCTUnwrap(Pixels(decoding: file, maxEdge: 1000))
        XCTAssertEqual([pixels.width, pixels.height], [1000, 1000])
        func lines(of picture: Picture) throws -> [String] {
            let json = try object(XCTUnwrap(core().steps(picture).full()).json)
            return try XCTUnwrap(json["lines"] as? [[String: Any]]).compactMap { $0["text"] as? String }
        }

        let fromFile = try lines(of: picture(file))
        XCTAssertGreaterThan(fromFile.count, 12)
        XCTAssertEqual(try lines(of: .pixels(pixels)), fromFile)
    }

    func testTooFewPixelsAreRefused() throws {
        let short = Pixels(values: [UInt8](repeating: 255, count: 4 * 99), width: 10, height: 10)
        XCTAssertThrowsError(try core().steps(.pixels(short)))
        XCTAssertThrowsError(try core().steps(.pixels(Pixels(values: [], width: 0, height: 0))))
    }

    func testStoppedStepsGiveNothing() throws {
        let steps = try core().steps(picture(manyLines()))
        _ = try steps.first()
        steps.stop()
        XCTAssertNil(try steps.full())
    }

    func testTellsNothingFromNotAPhoto() throws {
        let blank = try reading(photo(of: ""))
        XCTAssertEqual(blank.outcome, .nothing)
        XCTAssertFalse(blank.hasText)
        XCTAssertEqual(try reading(Data("not a photo".utf8)).outcome, .badImage)
        XCTAssertEqual(try reading(Data()).outcome, .badImage)
    }
}
