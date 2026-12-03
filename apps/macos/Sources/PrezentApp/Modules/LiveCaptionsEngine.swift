import AppKit
import AVFoundation
import Speech
import SwiftUI

/// Tier 4.2: On-Device Real-Time Live Captions Engine (100% free & offline via Apple Speech on-device recognition).
/// Captures microphone audio via AVAudioEngine and streams interim + final transcripts directly into the C++20
/// Prezent Core (`prezent_push_live_caption`), powering both the broadcast lower-third caption overlay and the
/// WCAG AAA `/captions` congregational phone reader web page.
@MainActor
public final class LiveCaptionsEngine: ObservableObject {
    @Published public private(set) var isListening: Bool = false
    @Published public private(set) var isOnDeviceSupported: Bool = false
    @Published public private(set) var statusText: String = "Ready (On-Device Speech Recognition)"
    @Published public private(set) var latestTranscript: String = ""
    @Published public var selectedLocaleId: String = "en-US"

    private var audioEngine: AVAudioEngine?
    private var recognitionRequest: SFSpeechAudioBufferRecognitionRequest?
    private var recognitionTask: SFSpeechRecognitionTask?
    private var speechRecognizer: SFSpeechRecognizer?
    private var lastPushedText: String = ""

    public static let supportedLocales: [(id: String, label: String)] = [
        ("en-US", "English (US)"),
        ("es-ES", "Español"),
        ("pt-BR", "Português"),
        ("fr-FR", "Français"),
        ("de-DE", "Deutsch"),
        ("ko-KR", "한국어")
    ]

    public init() {
        let rec = SFSpeechRecognizer(locale: Locale(identifier: "en-US"))
        self.isOnDeviceSupported = rec?.supportsOnDeviceRecognition ?? false
        if !self.isOnDeviceSupported {
            self.statusText = "Ready (macOS Speech Recognition)"
        }
    }

    public func start(onCaption: @escaping @MainActor (String, Bool) -> Void) {
        guard !isListening else { return }
        statusText = "Requesting Speech & Microphone permission…"

        SFSpeechRecognizer.requestAuthorization { [weak self] authStatus in
            Task { @MainActor [weak self] in
                guard let self else { return }
                switch authStatus {
                case .authorized:
                    self.requestMicAndBegin(onCaption: onCaption)
                case .denied:
                    self.statusText = "Speech Recognition permission denied in System Settings → Privacy."
                case .restricted:
                    self.statusText = "Speech Recognition is restricted on this Mac."
                case .notDetermined:
                    self.statusText = "Speech Recognition authorization was not completed."
                @unknown default:
                    self.statusText = "Speech Recognition unavailable."
                }
            }
        }
    }

    private func requestMicAndBegin(onCaption: @escaping @MainActor (String, Bool) -> Void) {
        AVCaptureDevice.requestAccess(for: .audio) { [weak self] granted in
            Task { @MainActor [weak self] in
                guard let self else { return }
                guard granted else {
                    self.statusText = "Microphone permission denied in System Settings → Privacy → Microphone."
                    return
                }
                self.beginAudioSession(onCaption: onCaption)
            }
        }
    }

    private func beginAudioSession(onCaption: @escaping @MainActor (String, Bool) -> Void) {
        stop()

        guard let recognizer = SFSpeechRecognizer(locale: Locale(identifier: selectedLocaleId)),
              recognizer.isAvailable else {
            statusText = "Speech recognizer for \(selectedLocaleId) is currently unavailable."
            return
        }
        self.speechRecognizer = recognizer
        self.isOnDeviceSupported = recognizer.supportsOnDeviceRecognition

        let engine = AVAudioEngine()
        let request = SFSpeechAudioBufferRecognitionRequest()
        request.shouldReportPartialResults = true
        if recognizer.supportsOnDeviceRecognition {
            request.requiresOnDeviceRecognition = true
        }
        if #available(macOS 14.0, *) {
            request.addsPunctuation = true
        }

        let inputNode = engine.inputNode
        let format = inputNode.outputFormat(forBus: 0)
        guard format.sampleRate > 0 && format.channelCount > 0 else {
            statusText = "No active audio input device detected."
            return
        }

        inputNode.installTap(onBus: 0, bufferSize: 2048, format: format) { [weak request] buffer, _ in
            request?.append(buffer)
        }

        do {
            engine.prepare()
            try engine.start()
        } catch {
            inputNode.removeTap(onBus: 0)
            statusText = "Audio engine error: \(error.localizedDescription)"
            return
        }

        self.audioEngine = engine
        self.recognitionRequest = request
        self.isListening = true
        self.statusText = recognizer.supportsOnDeviceRecognition
            ? "Listening offline (100% On-Device Speech)"
            : "Listening via macOS Speech Recognition"

        self.recognitionTask = recognizer.recognitionTask(with: request) { [weak self] result, error in
            Task { @MainActor [weak self] in
                guard let self else { return }
                if let result {
                    let full = result.bestTranscription.formattedString.trimmingCharacters(in: .whitespacesAndNewlines)
                    // Keep caption lines concise (last ~140 chars / last ~18 words) for clean lower-third readability
                    let words = full.split(separator: " ")
                    let recent = words.count > 18 ? words.suffix(18).joined(separator: " ") : full
                    if !recent.isEmpty && (recent != self.lastPushedText || result.isFinal) {
                        self.lastPushedText = recent
                        self.latestTranscript = recent
                        onCaption(recent, result.isFinal)
                    }
                    if result.isFinal && self.isListening {
                        // Restart task seamlessly to avoid Apple's 60-second single-task limit
                        self.restartTaskPreservingListening(onCaption: onCaption)
                    }
                }
                if let error, self.isListening {
                    let nsErr = error as NSError
                    // Code 1110 = no speech detected yet; silently recycle task so booth stays live
                    if nsErr.code == 1110 || nsErr.code == 216 {
                        self.restartTaskPreservingListening(onCaption: onCaption)
                    } else {
                        self.statusText = "Speech notice: \(error.localizedDescription)"
                    }
                }
            }
        }
    }

    private func restartTaskPreservingListening(onCaption: @escaping @MainActor (String, Bool) -> Void) {
        guard isListening else { return }
        stop()
        beginAudioSession(onCaption: onCaption)
    }

    public func stop() {
        if let engine = audioEngine {
            engine.stop()
            engine.inputNode.removeTap(onBus: 0)
        }
        recognitionRequest?.endAudio()
        recognitionTask?.cancel()
        audioEngine = nil
        recognitionRequest = nil
        recognitionTask = nil
        isListening = false
        statusText = isOnDeviceSupported
            ? "Stopped (On-Device Speech ready)"
            : "Stopped"
    }
}

/// Interactive On-Device Live Captions + Congregational Phone Reader (`/captions`) Sheet
public struct LiveCaptionsSheetView: View {
    @ObservedObject var store: EngineStore
    @ObservedObject var captions: LiveCaptionsEngine
    @Environment(\.dismiss) private var dismiss

    @State private var manualCaptionText: String = ""
    @State private var copiedCaptionsLink: Bool = false

    public var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            HStack(spacing: 10) {
                Image(systemName: "captions.bubble.fill")
                    .font(.system(size: 16, weight: .bold))
                    .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                VStack(alignment: .leading, spacing: 1) {
                    Text("Live Captions & Phone Accessibility Reader")
                        .font(.system(size: 14, weight: .bold))
                        .foregroundColor(BrandTokens.Surface.textPrimary.swiftUIColor)
                    Text("100% free & offline on-device transcription + WCAG AAA mobile caption page (/captions)")
                        .font(.system(size: 11))
                        .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                }
                Spacer()
                Button("Done") { dismiss() }
                    .keyboardShortcut(.escape, modifiers: [])
            }

            PrezentBrandAccentLine()

            HStack(alignment: .top, spacing: 16) {
                // Left column: Controls & Live Transcript
                VStack(alignment: .leading, spacing: 12) {
                    VStack(alignment: .leading, spacing: 8) {
                        HStack {
                            Toggle("Show Captions Overlay on Screens", isOn: Binding(
                                get: { store.productionStatus.liveCaptionsEnabled },
                                set: { store.setLiveCaptionsEnabled($0) }
                            ))
                            .toggleStyle(.switch)
                            .font(.system(size: 12, weight: .semibold))
                            Spacer()
                        }

                        HStack(spacing: 8) {
                            Text("Speech Language")
                                .font(.system(size: 11.5))
                                .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                            Spacer()
                            Picker("", selection: $captions.selectedLocaleId) {
                                ForEach(LiveCaptionsEngine.supportedLocales, id: \.id) { loc in
                                    Text(loc.label).tag(loc.id)
                                }
                            }
                            .labelsHidden()
                            .frame(width: 150)
                            .disabled(captions.isListening)
                        }

                        HStack(spacing: 8) {
                            Button {
                                if captions.isListening {
                                    store.stopLiveMicCaptions()
                                } else {
                                    store.startLiveMicCaptions()
                                }
                            } label: {
                                Label(
                                    captions.isListening ? "Stop Microphone Captions" : "Start On-Device Mic Captions",
                                    systemImage: captions.isListening ? "mic.slash.fill" : "mic.fill"
                                )
                                .frame(maxWidth: .infinity)
                            }
                            .buttonStyle(.borderedProminent)
                            .tint(captions.isListening
                                  ? BrandTokens.Semantic.tallyLive.swiftUIColor
                                  : BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                        }

                        HStack(spacing: 6) {
                            Circle()
                                .fill(captions.isListening ? BrandTokens.Semantic.tallyLive.swiftUIColor : BrandTokens.Surface.textMuted.swiftUIColor)
                                .frame(width: 7, height: 7)
                            Text(captions.statusText)
                                .font(.system(size: 10.5))
                                .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                                .lineLimit(2)
                        }
                    }
                    .padding(12)
                    .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                    .cornerRadius(8)
                    .overlay(RoundedRectangle(cornerRadius: 8).stroke(BrandTokens.Surface.borderSubtle.swiftUIColor, lineWidth: 1))

                    VStack(alignment: .leading, spacing: 6) {
                        HStack {
                            Text("CURRENT CAPTION OUTPUT")
                                .font(.system(size: 10, weight: .bold))
                                .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                            Spacer()
                            if !store.productionStatus.activeCaptionText.isEmpty {
                                Button("Clear") {
                                    store.pushLiveCaption("", isFinal: true)
                                }
                                .controlSize(.mini)
                            }
                        }

                        Text(store.productionStatus.activeCaptionText.isEmpty
                             ? "Waiting for live speech or manual caption line…"
                             : store.productionStatus.activeCaptionText)
                            .font(.system(size: 13.5, weight: .semibold))
                            .foregroundColor(store.productionStatus.activeCaptionText.isEmpty
                                             ? BrandTokens.Surface.textMuted.swiftUIColor
                                             : BrandTokens.Surface.textPrimary.swiftUIColor)
                            .frame(maxWidth: .infinity, minHeight: 54, alignment: .topLeading)
                            .padding(8)
                            .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                            .cornerRadius(6)

                        HStack(spacing: 6) {
                            TextField("Type manual caption / translation line…", text: $manualCaptionText)
                                .textFieldStyle(.roundedBorder)
                                .onSubmit {
                                    let trimmed = manualCaptionText.trimmingCharacters(in: .whitespacesAndNewlines)
                                    if !trimmed.isEmpty {
                                        if !store.productionStatus.liveCaptionsEnabled {
                                            store.setLiveCaptionsEnabled(true)
                                        }
                                        store.pushLiveCaption(trimmed, isFinal: true)
                                        manualCaptionText = ""
                                    }
                                }
                            Button("Send") {
                                let trimmed = manualCaptionText.trimmingCharacters(in: .whitespacesAndNewlines)
                                if !trimmed.isEmpty {
                                    if !store.productionStatus.liveCaptionsEnabled {
                                        store.setLiveCaptionsEnabled(true)
                                    }
                                    store.pushLiveCaption(trimmed, isFinal: true)
                                    manualCaptionText = ""
                                }
                            }
                            .buttonStyle(.borderedProminent)
                            .tint(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                        }
                    }
                    .padding(12)
                    .background(BrandTokens.Surface.surfaceElevated.swiftUIColor)
                    .cornerRadius(8)
                    .overlay(RoundedRectangle(cornerRadius: 8).stroke(BrandTokens.Surface.borderSubtle.swiftUIColor, lineWidth: 1))
                }
                .frame(maxWidth: .infinity)

                // Right column: Congregational /captions QR code
                VStack(alignment: .center, spacing: 10) {
                    Text("CONGREGATIONAL PHONE READER")
                        .font(.system(size: 10, weight: .bold))
                        .foregroundColor(BrandTokens.BrandAccents.prismCyan.swiftUIColor)

                    if store.stageServerRunning {
                        if let qr = PrezentQRCodeGenerator.makeQRImage(for: store.liveCaptionsURL, size: 170) {
                            Image(nsImage: qr)
                                .interpolation(.none)
                                .resizable()
                                .frame(width: 165, height: 165)
                                .padding(8)
                                .background(Color.white)
                                .cornerRadius(10)
                        }
                        Text(store.liveCaptionsURL)
                            .font(.system(size: 10.5, design: .monospaced))
                            .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                            .multilineTextAlignment(.center)
                            .textSelection(.enabled)

                        HStack(spacing: 8) {
                            Button(copiedCaptionsLink ? "Copied!" : "Copy URL") {
                                store.copyToClipboard(store.liveCaptionsURL)
                                copiedCaptionsLink = true
                                DispatchQueue.main.asyncAfter(deadline: .now() + 1.5) { copiedCaptionsLink = false }
                            }
                            .controlSize(.small)
                            Button("Open in Browser") {
                                if let url = URL(string: store.liveCaptionsURL) {
                                    NSWorkspace.shared.open(url)
                                }
                            }
                            .controlSize(.small)
                        }
                    } else {
                        VStack(spacing: 8) {
                            Image(systemName: "qrcode")
                                .font(.system(size: 36))
                                .foregroundColor(BrandTokens.Surface.textMuted.swiftUIColor)
                            Text("Enable Local Wi-Fi Server to share live high-contrast captions directly on congregants' phones.")
                                .font(.system(size: 11))
                                .foregroundColor(BrandTokens.Surface.textSecondary.swiftUIColor)
                                .multilineTextAlignment(.center)
                            Button("Enable Wi-Fi Server") {
                                store.toggleStageServer()
                            }
                            .buttonStyle(.borderedProminent)
                            .tint(BrandTokens.BrandAccents.prismCyan.swiftUIColor)
                            .controlSize(.small)
                        }
                        .padding(12)
                    }
                }
                .padding(12)
                .frame(width: 230)
                .background(BrandTokens.Surface.surfaceCanvas.swiftUIColor)
                .cornerRadius(8)
                .overlay(RoundedRectangle(cornerRadius: 8).stroke(BrandTokens.Surface.borderSubtle.swiftUIColor, lineWidth: 1))
            }
        }
        .padding(16)
        .frame(width: 680, height: 390)
        .background(BrandTokens.Surface.surfacePanel.swiftUIColor)
        .prezentAppearance(store: store)
    }
}
