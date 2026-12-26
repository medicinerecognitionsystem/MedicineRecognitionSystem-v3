import SwiftUI

@main
struct SwetSandhyaApp: App {
    /// One for the whole app.
    private static let core = MedicineCore()

    @StateObject private var scanner = ScannerModel(core: Self.core)

    var body: some Scene {
        WindowGroup {
            ScannerView(scanner: scanner, core: Self.core)
        }
    }
}
