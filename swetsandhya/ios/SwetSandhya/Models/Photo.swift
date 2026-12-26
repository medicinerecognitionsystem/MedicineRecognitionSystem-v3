import ImageIO
import UIKit

/// An image format the core can read.
enum ImageFormat {
    case jpeg
    case png
    case webp

    /// Identifies image bytes by their signature.
    init?(signatureOf data: Data) {
        let head = [UInt8](data.prefix(12))
        if head.starts(with: [0xFF, 0xD8, 0xFF]) {
            self = .jpeg
        } else if head.starts(with: [0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A]) {
            self = .png
        } else if head.starts(with: Array("RIFF".utf8)),
                  head.dropFirst(8).elementsEqual(Array("WEBP".utf8)) {
            // "RIFF", four length bytes, "WEBP".
            self = .webp
        } else {
            return nil
        }
    }
}

/// Image bytes ready for the core. The same object is the same photo.
final class Photo: Equatable, Sendable {
    /// The longest side of what is read first. On the 143 comparison photos this lost
    /// one of 136 right names and gave no wrong one, measured with the Android app's
    /// shrinking.
    static let readingEdge = 1000

    /// The core opens a photo in full, and needs 3 bytes for each pixel.
    private static let maxPixels = 25_000_000
    private static let maxEdge = 3000
    private static let previewEdge = 1600
    // Decoded in full, a 48 MP library photo would need 200 MB.
    private static let cropEdge = 4096
    private static let jpegQuality = 0.9

    let data: Data
    let format: ImageFormat

    init(data: Data, format: ImageFormat) {
        self.data = data
        self.format = format
    }

    /// Passes through anything the core can read, and converts the rest (HEIC, which is
    /// what iPhones shoot, or a photo over the limit) to JPEG. Returns nil if the data is
    /// not a readable image.
    convenience init?(data: Data) {
        if let format = ImageFormat(signatureOf: data), Self.pixels(in: data) <= Self.maxPixels {
            self.init(data: data, format: format)
            return
        }
        guard let image = Pixels(decoding: data, maxEdge: Self.maxEdge)?.image,
              let jpeg = Self.jpeg(image) else { return nil }
        self.init(data: jpeg, format: .jpeg)
    }

    static func == (one: Photo, other: Photo) -> Bool { one === other }

    /// The photo at screen size, or nil if it cannot be drawn.
    func preview() -> UIImage? {
        Pixels(decoding: data, maxEdge: Self.previewEdge)?.image.map(UIImage.init(cgImage:))
    }

    /// The part of the photo that `area` picks, given the size of the upright photo. Nil
    /// if there is no such part or the photo cannot be decoded.
    func crop(to area: (CGSize) -> CGRect?) -> Photo? {
        guard let whole = Pixels(decoding: data, maxEdge: Self.cropEdge),
              let part = area(CGSize(width: whole.width, height: whole.height)) else { return nil }
        let left = min(max(Int(part.minX), 0), whole.width - 1)
        let top = min(max(Int(part.minY), 0), whole.height - 1)
        let width = min(max(Int(part.width), 1), whole.width - left)
        let height = min(max(Int(part.height), 1), whole.height - top)
        let piece = CGRect(x: left, y: top, width: width, height: height)
        guard let image = whole.image?.cropping(to: piece), let jpeg = Self.jpeg(image) else {
            return nil
        }
        return Photo(data: jpeg, format: .jpeg)
    }

    /// A copy with its longest side at `readingEdge`, which is read much faster. Nil if
    /// the photo is no larger than that, or cannot be decoded. Not packed as a file again,
    /// which takes time and is only undone by the core.
    func shrunk() -> Pixels? {
        Pixels(decoding: data, maxEdge: Self.cropEdge)?.shrunk(to: Self.readingEdge)
    }

    private static func pixels(in data: Data) -> Int {
        guard let source = CGImageSourceCreateWithData(data as CFData, nil),
              let size = Pixels.size(of: source) else { return 0 }
        return size.width * size.height
    }

    private static func jpeg(_ image: CGImage) -> Data? {
        UIImage(cgImage: image).jpegData(compressionQuality: jpegQuality)
    }
}
