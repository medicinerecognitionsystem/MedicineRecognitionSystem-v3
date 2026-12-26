import ImageIO
import UIKit
import XCTest
@testable import SwetSandhya

final class PhotoTests: XCTestCase {
    func testRecognisesWhatTheCoreCanRead() {
        XCTAssertEqual(ImageFormat(signatureOf: Data([0xFF, 0xD8, 0xFF, 0xE0])), .jpeg)
        XCTAssertEqual(
            ImageFormat(signatureOf: Data([0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A])), .png
        )
        XCTAssertEqual(ImageFormat(signatureOf: Data("RIFF0000WEBP".utf8)), .webp)
    }

    func testAnythingElseIsUnrecognised() {
        XCTAssertNil(ImageFormat(signatureOf: Data()))
        XCTAssertNil(ImageFormat(signatureOf: Data("RIFF0000WAVE".utf8)))
        XCTAssertNil(ImageFormat(signatureOf: Data("0000ftypheic".utf8)))
    }

    func testReadablePhotosAreNotReencoded() throws {
        let data = Data([0xFF, 0xD8, 0xFF, 1, 2, 3])
        let photo = try XCTUnwrap(Photo(data: data))

        XCTAssertEqual(photo.data, data)
        XCTAssertEqual(photo.format, .jpeg)
    }

    func testOtherImagesAreConvertedToJPEG() throws {
        let image = UIGraphicsImageRenderer(size: CGSize(width: 8, height: 8)).image {
            UIColor.red.setFill()
            $0.fill(CGRect(x: 0, y: 0, width: 8, height: 8))
        }
        let tiff = NSMutableData()
        let destination = try XCTUnwrap(
            CGImageDestinationCreateWithData(tiff, "public.tiff" as CFString, 1, nil)
        )
        CGImageDestinationAddImage(destination, try XCTUnwrap(image.cgImage), nil)
        XCTAssertTrue(CGImageDestinationFinalize(destination))

        let photo = try XCTUnwrap(Photo(data: tiff as Data))

        XCTAssertEqual(ImageFormat(signatureOf: photo.data), .jpeg)
    }

    func testCropKeepsOnlyTheAreaAsked() throws {
        let photo = Photo(data: picture(width: 40, height: 40), format: .jpeg)

        let part = try XCTUnwrap(photo.crop { _ in CGRect(x: 10, y: 5, width: 20, height: 8) })

        XCTAssertEqual(part.format, .jpeg)
        XCTAssertEqual(UIImage(data: part.data)?.size, CGSize(width: 20, height: 8))
        XCTAssertNil(photo.crop { _ in nil })
    }

    func testOnlyALargePhotoIsShrunk() throws {
        XCTAssertNil(Photo(data: picture(width: 1000, height: 600), format: .jpeg).shrunk())

        let small = try XCTUnwrap(Photo(data: picture(width: 1500, height: 900), format: .jpeg).shrunk())

        XCTAssertEqual([small.width, small.height], [1000, 600])
        XCTAssertEqual(small.values.count, 1000 * 600 * 4)
    }

    func testAPhotoIsTurnedUprightWhenItIsCropped() throws {
        let lying = try XCTUnwrap(UIImage(data: picture(width: 40, height: 20))?.cgImage)
        let turned = NSMutableData()
        let destination = try XCTUnwrap(
            CGImageDestinationCreateWithData(turned, "public.jpeg" as CFString, 1, nil)
        )
        // 6: turn it a quarter to the right to see it upright.
        let note = [kCGImagePropertyOrientation: 6] as CFDictionary
        CGImageDestinationAddImage(destination, lying, note)
        XCTAssertTrue(CGImageDestinationFinalize(destination))

        var size = CGSize.zero
        _ = Photo(data: turned as Data, format: .jpeg).crop {
            size = $0
            return CGRect(origin: .zero, size: $0)
        }

        XCTAssertEqual(size, CGSize(width: 20, height: 40))
    }

    private func picture(width: Int, height: Int) -> Data {
        let format = UIGraphicsImageRendererFormat()
        format.scale = 1
        return UIGraphicsImageRenderer(size: CGSize(width: width, height: height), format: format)
            .jpegData(withCompressionQuality: 1) { _ in }
    }

    func testUnreadableDataIsRejected() {
        XCTAssertNil(Photo(data: Data("not an image".utf8)))
    }
}
