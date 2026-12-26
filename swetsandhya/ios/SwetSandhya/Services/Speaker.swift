import AVFoundation

/// Reads sentences aloud with the phone's own text-to-speech.
@MainActor
final class Speaker: NSObject, ObservableObject {
    @Published private(set) var isSpeaking = false

    private let synthesizer = AVSpeechSynthesizer()
    /// The end of the current reading. Tells it from one that was stopped.
    private var lastUtterance: AVSpeechUtterance?
    /// Someone wanted silence, so what comes later is not read either.
    private var isHushed = false

    override init() {
        super.init()
        synthesizer.delegate = self
        // The system then quietens music while we talk, and handles phone calls.
        synthesizer.usesApplicationAudioSession = false
    }

    func speak(_ sentences: [String]) {
        stop()
        isHushed = false
        queue(sentences)
    }

    /// Goes on with `more`, after what is being read. Not if the reading was stopped.
    func add(_ more: [String]) {
        if more.isEmpty || isHushed { return }
        queue(more)
    }

    private func queue(_ sentences: [String]) {
        let utterances = sentences.map { sentence in
            let utterance = AVSpeechUtterance(string: sentence)
            utterance.voice = Self.englishVoice
            return utterance
        }
        lastUtterance = utterances.last
        isSpeaking = lastUtterance != nil
        for utterance in utterances { synthesizer.speak(utterance) }
    }

    func stop() {
        isHushed = true
        lastUtterance = nil
        isSpeaking = false
        synthesizer.stopSpeaking(at: .immediate)
    }

    /// The labels are in English, whatever the phone is set to.
    private static var englishVoice: AVSpeechSynthesisVoice? {
        let phone = AVSpeechSynthesisVoice.currentLanguageCode()
        return AVSpeechSynthesisVoice(language: phone.hasPrefix("en") ? phone : "en-US")
    }

    private func ended(_ utterance: ObjectIdentifier) {
        guard let lastUtterance, ObjectIdentifier(lastUtterance) == utterance else { return }
        self.lastUtterance = nil
        isSpeaking = false
    }
}

extension Speaker: AVSpeechSynthesizerDelegate {
    nonisolated func speechSynthesizer(
        _ synthesizer: AVSpeechSynthesizer, didFinish utterance: AVSpeechUtterance
    ) {
        let id = ObjectIdentifier(utterance)
        Task { @MainActor in ended(id) }
    }

    nonisolated func speechSynthesizer(
        _ synthesizer: AVSpeechSynthesizer, didCancel utterance: AVSpeechUtterance
    ) {
        let id = ObjectIdentifier(utterance)
        Task { @MainActor in ended(id) }
    }
}
