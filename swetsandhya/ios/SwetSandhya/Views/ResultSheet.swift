import SwiftUI

/// What was found, in a standard sheet that can be swiped away: the names and what
/// their labels say, as of `date`. Also why there is no name.
struct ResultSheet: View {
    struct Content: Identifiable {
        let done: ScannerModel.Done?
        /// Why there is no medicine to show.
        let unresolved: String?

        /// Always the same, so what is added later appears in the same sheet.
        var id: String { "scan" }
    }

    let content: Content
    /// Nil until it is decoded.
    let photo: UIImage?
    /// The day of the labels, such as "2026-12-25".
    let date: String?
    let speaker: Speaker
    let onScanAgain: () -> Void

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 28) {
                if let done = content.done {
                    let medicines = done.result.medicines
                    ForEach(Array(medicines.enumerated()), id: \.offset) { index, medicine in
                        if index > 0 { Divider() }
                        MedicineDetails(
                            medicine: medicine,
                            isFirst: index == 0,
                            photo: photo
                        ) {
                            SpeechButton(speaker: speaker, sentences: done.result.spokenSentences)
                        }
                    }
                    if let date, medicines.contains(where: { $0.hasPurpose || $0.hasWarning }) {
                        Source(date: date)
                    }
                } else if let message = content.unresolved {
                    Unresolved(message: message, photo: photo)
                }
            }
            .padding(.horizontal, 24)
            .padding(.top, 36)
            .padding(.bottom, 12)
        }
        .scrollBounceBehavior(.basedOnSize)
        .safeAreaInset(edge: .bottom) {
            VStack(spacing: 12) {
                // Outside the part that scrolls: a long label would hide it. It stays
                // when the rest is read, so that the sheet does not move.
                if let text = content.done?.restText { Status(text: text) }
                PrimaryButton(title: "Scan another", symbol: "viewfinder", action: onScanAgain)
            }
            .padding(.horizontal, 24)
            .padding(.vertical, 12)
            .background(.white)
        }
        .foregroundStyle(Palette.ink)
        .presentationDetents([.fraction(0.62), .large])
        .presentationDragIndicator(.visible)
        .presentationBackground(.white)
    }
}

/// A quiet line about the reading or a description, also spoken by VoiceOver when it changes.
private struct Status: View {
    let text: String

    var body: some View {
        Text(text)
            .foregroundStyle(Palette.inkMuted)
            .frame(maxWidth: .infinity, alignment: .leading)
            .onChange(of: text, initial: true) { _, new in
                AccessibilityNotification.Announcement(new).post()
            }
    }
}

/// Where the descriptions come from, and how old they are: they change only with the app.
private struct Source: View {
    let date: String

    private var day: String {
        guard let day = try? Date(date, strategy: .iso8601.year().month().day()) else { return date }
        // The date is read as midnight in London, wherever the phone is.
        var style = Date.FormatStyle(locale: Locale(identifier: "en_GB"), timeZone: .gmt)
        style = style.day().month(.wide).year()
        return day.formatted(style)
    }

    var body: some View {
        Text("From US drug labels, \(day)")
            .font(.footnote)
            .foregroundStyle(Palette.inkMuted)
    }
}

/// Why there is no medicine to show, beside the photo it is about.
private struct Unresolved: View {
    let message: String
    let photo: UIImage?

    var body: some View {
        HStack(spacing: 16) {
            // Keeps its place while the photo is decoded, so that nothing moves.
            ZStack { if let photo { Thumbnail(photo: photo) } }
                .frame(width: Thumbnail.size, height: Thumbnail.size)
            Text(message)
                .font(.screenTitle)
                .frame(maxWidth: .infinity, alignment: .leading)
        }
        .onAppear { AccessibilityNotification.Announcement(message).post() }
    }
}

private struct Thumbnail: View {
    static let size: CGFloat = 64

    let photo: UIImage

    var body: some View {
        Image(uiImage: photo)
            .resizable()
            .scaledToFill()
            .frame(width: Self.size, height: Self.size)
            .clipShape(RoundedRectangle(cornerRadius: Palette.radiusMedium, style: .continuous))
            .accessibilityLabel("Your photo")
    }
}

/// Only the first medicine gets the photo, the loud name and the speech button,
/// which covers them all.
private struct MedicineDetails: View {
    let medicine: Medicine
    let isFirst: Bool
    let photo: UIImage?
    @ViewBuilder let speechButton: () -> SpeechButton

    var body: some View {
        VStack(alignment: .leading, spacing: 20) {
            HStack(spacing: 16) {
                // The photo beside the name: is this the box in your hand?
                if isFirst, let photo { Thumbnail(photo: photo) }
                Text(medicine.genericName)
                    .font(isFirst ? .medicineName : .screenTitle)
                    // One line for one word, so it shrinks instead of breaking.
                    .lineLimit(medicine.genericName.contains(" ") ? 3 : 1)
                    .minimumScaleFactor(0.6)
                    .accessibilityAddTraits(.isHeader)
                    .frame(maxWidth: .infinity, alignment: .leading)
                // Its circle ends where the warning block ends.
                if isFirst { speechButton() }
            }

            // Below the row, because it can be long and needs the full width.
            if medicine.hasPurpose {
                Paragraph(text: medicine.purposeText, color: Palette.inkMuted)
            }

            if medicine.hasWarning {
                VStack(alignment: .leading, spacing: 8) {
                    Label {
                        Text(medicine.warningTitle).foregroundStyle(Palette.onGlow)
                    } icon: {
                        Image(systemName: "exclamationmark.triangle.fill")
                            .foregroundStyle(Palette.dusk)
                    }
                    .font(.sectionTitle)
                    Paragraph(text: medicine.warningText, color: Palette.ink)
                }
                .frame(maxWidth: .infinity, alignment: .leading)
                .padding(20)
                .background(
                    Palette.glow,
                    in: RoundedRectangle(cornerRadius: Palette.radiusLarge, style: .continuous)
                )
            }

            if medicine.isUnavailable {
                Status(text: "Can't open the description. Restart the app")
            } else if !medicine.hasPurpose && !medicine.hasWarning {
                Status(text: "No description")
            }
        }
    }
}

/// Shows whether the result is being read out, and changes it.
private struct SpeechButton: View {
    @ObservedObject var speaker: Speaker
    let sentences: [String]

    var body: some View {
        Button {
            if speaker.isSpeaking { speaker.stop() } else { speaker.speak(sentences) }
        } label: {
            Image(systemName: speaker.isSpeaking ? "speaker.wave.2.fill" : "speaker.slash.fill")
                .font(.system(size: 18, weight: .semibold))
                .foregroundStyle(Palette.dusk)
                .frame(width: 48, height: 48)
                .background(Palette.haze, in: Circle())
        }
        .buttonStyle(.plain)
        .accessibilityLabel(speaker.isSpeaking ? "Stop reading aloud" : "Read aloud")
    }
}
