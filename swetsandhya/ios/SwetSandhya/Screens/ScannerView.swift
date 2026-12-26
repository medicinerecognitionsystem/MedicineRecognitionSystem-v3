import PhotosUI
import SwiftUI

/// The single screen of the app: aim, capture, read. There is no home screen;
/// opening the app puts you in the viewfinder.
struct ScannerView: View {
    @ObservedObject var scanner: ScannerModel
    let core: MedicineCore
    @StateObject private var camera = CameraController()
    @StateObject private var speaker = Speaker()
    @Environment(\.scenePhase) private var scenePhase
    @Environment(\.openURL) private var openURL

    @State private var isPickingPhoto = false
    @State private var pickedPhoto: PhotosPickerItem?
    @State private var cropping: PickedPhoto?
    /// Started once the crop screen is gone, so the result sheet can open.
    @State private var chosen: (photo: PickedPhoto, part: CGRect)?
    @State private var previewSize = CGSize.zero
    /// The photo behind the result, small enough to show.
    @State private var scannedPhoto: UIImage?
    /// The photo that is being read, small enough to show.
    @State private var still: PickedPhoto?

    private var isBusy: Bool { scanner.state == .scanning }

    private var done: ScannerModel.Done? {
        if case .done(let done) = scanner.state { return done }
        return nil
    }

    private var unresolved: (message: String, photo: Photo)? {
        if case .unresolved(let message, let photo) = scanner.state { return (message, photo) }
        return nil
    }

    /// Stands in for the camera from the photo until the live picture is back.
    private var frozen: UIImage? {
        still?.photo == scanner.taken ? still?.image : nil
    }

    /// The camera makes way while a photo is read, once that photo is on screen.
    private var isCameraPaused: Bool { scanner.state.isReading && frozen != nil }

    /// When all are true, the live picture can take the photo's place.
    private struct Comeback: Equatable {
        let isCameraOn: Bool
        let isAllRead: Bool
        let hasPhoto: Bool

        var isDue: Bool { isCameraOn && isAllRead && hasPhoto }
    }

    private var comeback: Comeback {
        Comeback(
            isCameraOn: camera.isRunning,
            isAllRead: !scanner.state.isReading,
            hasPhoto: scanner.taken != nil
        )
    }

    private var shownPhoto: Photo? { done?.photo ?? unresolved?.photo }

    private var problem: CameraController.Problem? {
        if case .unavailable(let problem) = camera.status { return problem }
        return nil
    }

    /// The screen with the photo in the camera's place while it is read.
    private var screenThatReads: some View {
        screen
            .task(id: scanner.taken) {
                guard let photo = scanner.taken else {
                    still = nil
                    return
                }
                let image = await Task.detached { photo.preview() }.value
                if !Task.isCancelled { still = image.map { PickedPhoto(photo: photo, image: $0) } }
            }
            .onChange(of: isCameraPaused) { _, isPaused in camera.pause(isPaused) }
            .task(id: comeback) {
                guard comeback.isDue else { return }
                await camera.waitForPicture()
                if !Task.isCancelled { scanner.forgetTaken() }
            }
    }

    var body: some View {
        screenThatReads
            .onChange(of: scenePhase, initial: true) { _, phase in
                switch phase {
                case .active:
                    // Loads the models while someone aims, also after they were let go.
                    core.prepare()
                    Task { await camera.start() }
                case .background:
                    camera.stop()
                    speaker.stop()
                default: break
                }
            }
            .onChange(of: done) { _, new in
                guard let new else { return speaker.stop() }
                let isNew = scanner.isNew(new)
                let sentences = scanner.sentencesToSay(new)
                if isNew { speaker.speak(sentences) } else { speaker.add(sentences) }
            }
            .task(id: shownPhoto) {
                scannedPhoto = nil
                guard let photo = shownPhoto else { return }
                let preview = await Task.detached { photo.preview() }.value
                if !Task.isCancelled { scannedPhoto = preview }
            }
            .onReceive(
                NotificationCenter.default.publisher(
                    for: UIApplication.didReceiveMemoryWarningNotification
                )
            ) { _ in core.letGo() }
            .sensoryFeedback(.success, trigger: done?.photo) { _, new in new != nil }
            .sensoryFeedback(.error, trigger: scanner.message) { _, new in new != nil && !isBusy }
            // The white is the identity.
            .preferredColorScheme(.light)
    }

    /// The camera and its controls, and what opens over them.
    private var screen: some View {
        VStack(spacing: 16) {
            Wordmark()
                .frame(maxWidth: .infinity, alignment: .leading)
                .padding(.horizontal, 20)
                .padding(.top, 8)

            preview
                .overlay(alignment: .bottom) { messageBanner }
                // Edge to edge with square corners, like the system camera.
                .clipped()

            controls
                .frame(height: 84)
                .padding(.bottom, 12)
        }
        .background { Palette.sky.ignoresSafeArea() }
        // By item, so the sheet keeps its content while it slides away.
        .sheet(item: sheetContent) {
            ResultSheet(
                content: $0,
                photo: scannedPhoto,
                speaker: speaker,
                onTryAgain: { scanner.tryLabelsAgain() },
                onScanAgain: scanner.scanAgain
            )
        }
        .photosPicker(isPresented: $isPickingPhoto, selection: $pickedPhoto, matching: .images)
        .onChange(of: pickedPhoto) { _, item in
            guard let item else { return }
            pickedPhoto = nil
            Task { await open(item) }
        }
        .fullScreenCover(item: $cropping, onDismiss: scanChosen) { picked in
            CropView(
                image: picked.image,
                onScan: { part in
                    chosen = (picked, part)
                    cropping = nil
                },
                onCancel: { cropping = nil }
            )
        }
    }

    private var sheetContent: Binding<ResultSheet.Content?> {
        Binding(
            get: {
                guard done != nil || unresolved != nil else { return nil }
                return ResultSheet.Content(done: done, unresolved: unresolved?.message)
            },
            set: { new in
                // Not while a scan is running: that one did not close the sheet.
                if new == nil, done != nil || unresolved != nil { scanner.scanAgain() }
            }
        )
    }

    @ViewBuilder private var preview: some View {
        if let problem {
            noCamera(problem)
        } else {
            CameraPreview(camera: camera)
                .background(.black)
                // Filled and centred like the live picture, so that it seems to stand still.
                .overlay {
                    if let frozen {
                        Image(uiImage: frozen)
                            .resizable()
                            .scaledToFill()
                            .accessibilityHidden(true)
                    }
                }
                .overlay { ViewfinderFrame(isBusy: isBusy) }
                .background {
                    GeometryReader { proxy in
                        Color.clear.onChange(of: proxy.size, initial: true) { _, size in
                            previewSize = size
                        }
                    }
                }
        }
    }

    @ViewBuilder private var controls: some View {
        if problem != nil && !isBusy {
            PrimaryButton(title: "Choose a photo", symbol: "photo.on.rectangle") {
                isPickingPhoto = true
            }
            .padding(.horizontal, 16)
        } else {
            CaptureBar(
                canCapture: camera.status == .ready,
                isBusy: isBusy,
                isTorchOn: camera.isTorchOn,
                hasTorch: camera.hasTorch,
                onCapture: takePhoto,
                onStop: scanner.scanAgain,
                onPickPhoto: { isPickingPhoto = true },
                onToggleTorch: camera.toggleTorch
            )
        }
    }

    private static let unreadable = ScannerModel.Message(text: "Couldn't open that photo")

    private func open(_ item: PhotosPickerItem) async {
        guard let data = try? await item.loadTransferable(type: Data.self) else {
            scanner.message = Self.unreadable
            return
        }
        // Converting a large HEIC takes long enough to stall the screen.
        let picked = await Task.detached { () -> PickedPhoto? in
            guard let photo = Photo(data: data), let image = photo.preview() else { return nil }
            return PickedPhoto(photo: photo, image: image)
        }.value
        if let picked { cropping = picked } else { scanner.message = Self.unreadable }
    }

    /// Scans only the chosen part. What was left out is never read: it may be
    /// another medicine.
    private func scanChosen() {
        guard let (picked, part) = chosen else { return }
        chosen = nil
        // Cropping a large photo takes long enough to stall the screen.
        scanner.scan { try await Task.detached { try picked.data(of: part) }.value }
    }

    private func takePhoto() {
        let preview = previewSize
        scanner.scan(camera.takePhoto) { photo in
            photo.crop { ViewfinderFrame.crop(of: $0, preview: preview) }
        }
    }

    private func noCamera(_ problem: CameraController.Problem) -> some View {
        VStack(spacing: 20) {
            Image(systemName: "camera.fill")
                .font(.system(size: 42))
                .foregroundStyle(Palette.sun)
                .frame(width: 112, height: 112)
                .background(.white, in: Circle())
                .accessibilityHidden(true)
            Text(problem.title)
                .font(.screenTitle)
                .foregroundStyle(Palette.ink)
            if problem == .permission {
                Button("Open Settings") {
                    if let url = URL(string: UIApplication.openSettingsURLString) { openURL(url) }
                }
                .font(.action)
                .buttonStyle(.bordered)
                .buttonBorderShape(.capsule)
                .controlSize(.large)
                .tint(Palette.dusk)
            }
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .background(Palette.haze)
    }

    @ViewBuilder private var messageBanner: some View {
        if let message = scanner.message {
            HStack(spacing: 16) {
                Text(message.text)
                if message.canScanAnyway {
                    Button("Scan anyway") { scanner.scanAnyway() }
                        .foregroundStyle(Palette.dusk)
                }
            }
                .font(.message)
                .foregroundStyle(Palette.ink)
                .padding(.horizontal, 20)
                .padding(.vertical, 14)
                .background(.regularMaterial, in: Capsule())
                .padding(20)
                .onTapGesture { scanner.message = nil }
                .task(id: message) {
                    AccessibilityNotification.Announcement(message.text).post()
                    try? await Task.sleep(for: .seconds(message.canScanAnyway ? 10 : 4))
                    if !Task.isCancelled { scanner.message = nil }
                }
        }
    }
}
