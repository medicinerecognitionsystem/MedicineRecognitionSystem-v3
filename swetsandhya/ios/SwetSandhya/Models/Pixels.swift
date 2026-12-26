import CoreGraphics
import Foundation
import ImageIO

/// Something the core can read.
enum Picture: Equatable, Sendable {
    case photo(Photo)
    case pixels(Pixels)
}

/// A picture as red, green, blue and one unused byte for each pixel, row by row.
struct Pixels: Equatable, Sendable {
    let values: [UInt8]
    let width: Int
    let height: Int
}

extension Pixels {
    /// The photo turned upright, in ordinary sRGB colours, its longest side at most
    /// `maxEdge`. Nil if it cannot be decoded.
    init?(decoding data: Data, maxEdge: Int) {
        let options: [CFString: Any] = [
            kCGImageSourceCreateThumbnailFromImageAlways: true,
            kCGImageSourceCreateThumbnailWithTransform: true,
            kCGImageSourceThumbnailMaxPixelSize: maxEdge,
        ]
        guard let source = CGImageSourceCreateWithData(data as CFData, nil),
              let size = Self.size(of: source),
              max(size.width, size.height) > 0,
              let image = CGImageSourceCreateThumbnailAtIndex(source, 0, options as CFDictionary),
              let space = CGColorSpace(name: CGColorSpace.sRGB) else { return nil }

        let width = image.width
        let height = image.height
        var values = [UInt8](repeating: 0, count: width * height * 4)
        let isDrawn = values.withUnsafeMutableBytes { buffer -> Bool in
            guard let context = CGContext(
                data: buffer.baseAddress,
                width: width,
                height: height,
                bitsPerComponent: 8,
                bytesPerRow: width * 4,
                space: space,
                bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue
            ) else { return false }
            context.interpolationQuality = .none
            context.draw(image, in: CGRect(x: 0, y: 0, width: width, height: height))
            return true
        }
        guard isDrawn else { return nil }
        self.init(values: values, width: width, height: height)
    }

    /// The size of a picture file as it is stored, before it is turned upright.
    /// Reads only the start of the file.
    static func size(of source: CGImageSource) -> (width: Int, height: Int)? {
        let found = CGImageSourceCopyPropertiesAtIndex(source, 0, nil) as? [CFString: Any]
        guard let width = found?[kCGImagePropertyPixelWidth] as? Int,
              let height = found?[kCGImagePropertyPixelHeight] as? Int else { return nil }
        return (width, height)
    }

    var image: CGImage? {
        guard let data = CGDataProvider(data: Data(values) as CFData),
              let space = CGColorSpace(name: CGColorSpace.sRGB) else { return nil }
        return CGImage(
            width: width,
            height: height,
            bitsPerComponent: 8,
            bitsPerPixel: 32,
            bytesPerRow: width * 4,
            space: space,
            bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.noneSkipLast.rawValue),
            provider: data,
            decode: nil,
            shouldInterpolate: false,
            intent: .defaultIntent
        )
    }

    /// The picture with its longest side at `longest`, or nil if it is no longer than
    /// that already. Every new pixel is the average of the area it covers, which keeps
    /// small print readable where picking single pixels would break it up. Written out
    /// here, because Apple's own functions use other rules and Android's app uses these.
    func shrunk(to longest: Int) -> Pixels? {
        let edge = max(width, height)
        if edge <= longest { return nil }
        let newWidth = max(1, Int(Double(width * longest) / Double(edge) + 0.5))
        let newHeight = max(1, Int(Double(height * longest) / Double(edge) + 0.5))
        let columns = Shares(from: width, to: newWidth)
        let rows = Shares(from: height, to: newHeight)

        var out = [UInt8](repeating: 255, count: newWidth * newHeight * 4)
        var row = [Float](repeating: 0, count: newWidth * 3)
        var sums = row
        for y in 0..<height {
            for i in row.indices { row[i] = 0 }
            values.withUnsafeBufferPointer { values in
                for x in 0..<width {
                    let from = (y * width + x) * 4
                    let to = columns.first[x] * 3
                    let share = columns.share[x]
                    let rest = columns.rest[x]
                    for colour in 0..<3 {
                        let value = Float(values[from + colour])
                        row[to + colour] += value * share
                        if rest > 0 { row[to + 3 + colour] += value * rest }
                    }
                }
            }
            for i in row.indices { sums[i] += row[i] * rows.share[y] }
            let target = rows.first[y]
            if y == height - 1 || rows.first[y + 1] != target || rows.rest[y] > 0 {
                for x in 0..<newWidth {
                    for colour in 0..<3 {
                        let level = min(max(Int(sums[x * 3 + colour] + 0.5), 0), 255)
                        out[(target * newWidth + x) * 4 + colour] = UInt8(level)
                    }
                }
                for i in row.indices { sums[i] = row[i] * rows.rest[y] }
            }
        }
        return Pixels(values: out, width: newWidth, height: newHeight)
    }
}

/// How `from` old pixels are shared out over `to` new ones. One reaches two at most.
private struct Shares {
    /// The new pixel that each old one starts in.
    private(set) var first: [Int] = []
    /// Its part of that new pixel, and of the next one.
    private(set) var share: [Float] = []
    private(set) var rest: [Float] = []

    init(from: Int, to: Int) {
        for old in 0..<from {
            // In units of 1 / (from * to), so that nothing is rounded.
            let start = old * to
            let end = start + to
            let target = start / from
            let border = (target + 1) * from
            first.append(target)
            share.append(Float(min(end, border) - start) / Float(from))
            rest.append(Float(max(0, end - border)) / Float(from))
        }
    }
}
