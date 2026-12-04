import AppKit
import Foundation
import Metal

/// Anonymous usage statistics (opt-out; asked at onboarding, or once by a notice for existing installs).
///
/// What is sent is exactly what `TelemetryPayload` builds, and nothing else: the computer's hardware and OS,
/// Prezent's version and language, and once a day which features were used (yes/no) with a rough library size.
/// Never library content, titles, file paths, device or computer names, network details or account data.
/// Events go to PostHog without person profiles and without GeoIP; the PostHog project also discards IPs.
/// The ID is a random UUID made on this Mac, deleted when sharing is turned off.
/// See docs/TELEMETRY.md.
enum TelemetryKeys {
    static let enabled = "prezent.telemetry.enabled"
    static let noticeShown = "prezent.telemetry.noticeShown"
    static let installId = "prezent.telemetry.installId"
    static let usageDay = "prezent.telemetry.usageDay"
    static let usageFeatures = "prezent.telemetry.usageFeatures"
    static let usageMaxScreens = "prezent.telemetry.usageMaxScreens"
    static let usageLibrarySize = "prezent.telemetry.usageLibrarySize"

    /// Forget everything telemetry stored on this Mac except the on/off choice itself (sharing turned off).
    static func clearLocalData(_ defaults: UserDefaults = .standard) {
        defaults.removeObject(forKey: installId)
        clearUsage(defaults)
    }

    /// Start a new day's usage summary.
    static func clearUsage(_ defaults: UserDefaults) {
        for key in [usageDay, usageFeatures, usageMaxScreens, usageLibrarySize] {
            defaults.removeObject(forKey: key)
        }
    }
}

/// The computer Prezent runs on, as reported. Model class and parts, never names or serial numbers.
struct TelemetryDevice: Equatable {
    var osVersion: String
    var cpuArch: String
    var cpuModel: String
    var cpuCores: Int
    var ramGB: Int
    var machineModel: String
    var gpuModel: String
    var displays: [String]   // "3840x2160@60"
    var appVersion: String
    var language: String     // language only ("en"), no region

    @MainActor static func current() -> TelemetryDevice {
        let os = ProcessInfo.processInfo.operatingSystemVersion
        return TelemetryDevice(
            osVersion: "\(os.majorVersion).\(os.minorVersion).\(os.patchVersion)",
            cpuArch: sysctlInt("hw.optional.arm64") == 1 ? "arm64" : "x86_64",
            cpuModel: sysctlString("machdep.cpu.brand_string") ?? "unknown",
            cpuCores: ProcessInfo.processInfo.activeProcessorCount,
            ramGB: Int((Double(ProcessInfo.processInfo.physicalMemory) / 1_073_741_824).rounded()),
            machineModel: sysctlString("hw.model") ?? "unknown",
            gpuModel: MTLCreateSystemDefaultDevice()?.name ?? "unknown",
            displays: NSScreen.screens.map { screen in
                let scale = screen.backingScaleFactor
                return "\(Int(screen.frame.width * scale))x\(Int(screen.frame.height * scale))@\(screen.maximumFramesPerSecond)"
            },
            appVersion: Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? "dev",
            language: Locale.preferredLanguages.first.flatMap { Locale(identifier: $0).language.languageCode?.identifier } ?? "unknown"
        )
    }

    private static func sysctlString(_ name: String) -> String? {
        var size = 0
        guard sysctlbyname(name, nil, &size, nil, 0) == 0, size > 0 else { return nil }
        var buffer = [CChar](repeating: 0, count: size)
        guard sysctlbyname(name, &buffer, &size, nil, 0) == 0 else { return nil }
        return String(cString: buffer).trimmingCharacters(in: .whitespaces)
    }

    private static func sysctlInt(_ name: String) -> Int32? {
        var value: Int32 = 0
        var size = MemoryLayout<Int32>.size
        return sysctlbyname(name, &value, &size, nil, 0) == 0 ? value : nil
    }
}

/// Features the daily summary reports as used / not used. Sampled from app state, never from content.
enum TelemetryFeature: String, CaseIterable {
    case audienceOutput = "audience_output"
    case stageOutput = "stage_output"
    case lanServer = "lan_stage_display_or_remote"
    case ndi = "ndi_output"
    case recording = "recording"
    case streaming = "rtmp_streaming"
    case liveCaptions = "live_captions"
    case liveVideoInput = "live_video_input"
}

/// Builds the exact PostHog batch body. Pure, so tests can check that nothing beyond these fields is sent.
enum TelemetryPayload {
    static let endpoint = URL(string: "https://us.i.posthog.com/batch/")!
    /// Public, write-only project key (it can only add events, never read them).
    static let projectKey = "phc_kENhHMXx4xU5dPCELDAeADCfD7G8rbzsDBvhcDNLfke7"

    static func librarySizeBucket(_ count: Int, truncated: Bool) -> String {
        if truncated { return "1000+" }
        switch count {
        case 0: return "0"
        case 1..<50: return "1-49"
        case 50..<200: return "50-199"
        case 200..<500: return "200-499"
        case 500..<1000: return "500-999"
        default: return "1000+"
        }
    }

    static func appStarted(installId: String, device: TelemetryDevice, workspaceMode: String, now: Date) -> [String: Any] {
        var props = baseProperties(installId: installId, appVersion: device.appVersion)
        props["$os"] = "macOS"
        props["$os_version"] = device.osVersion
        props["cpu_arch"] = device.cpuArch
        props["cpu_model"] = device.cpuModel
        props["cpu_cores"] = device.cpuCores
        props["ram_gb"] = device.ramGB
        props["machine_model"] = device.machineModel
        props["gpu_model"] = device.gpuModel
        props["display_count"] = device.displays.count
        props["displays"] = device.displays
        props["app_language"] = device.language
        props["workspace_mode"] = workspaceMode
        return event("app_started", props, now)
    }

    static func dailyUsage(installId: String, appVersion: String, day: String, features: Set<String>,
                           maxOpenScreens: Int, librarySize: String, now: Date) -> [String: Any] {
        var props = baseProperties(installId: installId, appVersion: appVersion)
        props["day"] = day
        for feature in TelemetryFeature.allCases {
            props["used_\(feature.rawValue)"] = features.contains(feature.rawValue)
        }
        props["max_open_screens"] = maxOpenScreens
        props["library_size"] = librarySize
        return event("daily_usage", props, now)
    }

    static func batchBody(_ events: [[String: Any]]) -> [String: Any] {
        ["api_key": projectKey, "batch": events]
    }

    private static func baseProperties(installId: String, appVersion: String) -> [String: Any] {
        [
            "distinct_id": installId,
            "$process_person_profile": false,   // anonymous events: PostHog makes no person profile
            "$geoip_disable": true,              // no location lookup
            "$lib": "prezent-macos",
            "$lib_version": appVersion,
            "platform": "macos",
            "app_version": appVersion
        ]
    }

    private static func event(_ name: String, _ properties: [String: Any], _ now: Date) -> [String: Any] {
        ["event": name, "properties": properties, "timestamp": ISO8601DateFormatter().string(from: now)]
    }

    static func dayString(_ date: Date) -> String {
        let f = DateFormatter()
        f.calendar = Calendar(identifier: .gregorian)
        f.locale = Locale(identifier: "en_US_POSIX")
        f.dateFormat = "yyyy-MM-dd"
        return f.string(from: date)
    }
}

/// Sends the events. Only from a release build in an .app bundle (never `swift run` or tests), only after the
/// choice was shown (onboarding or the one-time notice), and only while sharing is on.
@MainActor
final class TelemetryReporter: ObservableObject {
    let canSend: Bool
    private let defaults: UserDefaults
    private weak var store: EngineStore?
    private var timer: Timer?
    private var started = false
    private let session: URLSession = {
        let config = URLSessionConfiguration.ephemeral
        config.timeoutIntervalForRequest = 15
        config.httpCookieStorage = nil
        config.urlCache = nil
        return URLSession(configuration: config)
    }()

    init(defaults: UserDefaults = .standard) {
        self.defaults = defaults
        #if DEBUG
        canSend = false
        #else
        canSend = Bundle.main.bundleURL.pathExtension == "app"
        #endif
    }

    private var isActive: Bool {
        guard let store else { return false }
        return store.shareAnonymousUsage && store.telemetryNoticeShown
    }

    /// Called once the main window is up; does nothing until sharing is active, and starts sending once it is.
    func start(store: EngineStore) {
        guard !started else { return }
        started = true
        self.store = store
        // Every 5 minutes: note what is in use, send yesterday's summary once the day has turned over.
        let timer = Timer(timeInterval: 300, repeats: true) { [weak self] _ in
            MainActor.assumeIsolated { self?.tick() }
        }
        RunLoop.main.add(timer, forMode: .common)
        self.timer = timer
        // A little after launch, so the first frame and the library are ready.
        DispatchQueue.main.asyncAfter(deadline: .now() + 20) { [weak self] in self?.tick() }
    }

    private var sentLaunchEvent = false

    private func tick() {
        guard let store, isActive else { return }
        if !sentLaunchEvent {
            // Once per launch (or once sharing is turned on / the notice accepted after launch).
            sentLaunchEvent = true
            send([TelemetryPayload.appStarted(installId: installId(), device: .current(),
                                              workspaceMode: store.workspaceMode == .classic ? "classic" : "studio", now: Date())])
        }
        let today = TelemetryPayload.dayString(Date())
        if let day = defaults.string(forKey: TelemetryKeys.usageDay), day != today {
            sendDailySummary(day: day)
        }
        sample(store, today: today)
    }

    private func sample(_ store: EngineStore, today: String) {
        if defaults.string(forKey: TelemetryKeys.usageDay) != today {
            TelemetryKeys.clearUsage(defaults)
            defaults.set(today, forKey: TelemetryKeys.usageDay)
        }
        var features = Set(defaults.stringArray(forKey: TelemetryKeys.usageFeatures) ?? [])
        let used: [(TelemetryFeature, Bool)] = [
            (.audienceOutput, store.isAudienceOutputOpen),
            (.stageOutput, store.isStageOutputEnabled),
            (.lanServer, store.stageServerRunning),
            (.ndi, store.broadcastStatus.ndiSenderActive),
            (.recording, store.productionStatus.isRecording),
            (.streaming, store.productionStatus.isStreamingRtmp),
            (.liveCaptions, store.productionStatus.liveCaptionsEnabled),
            (.liveVideoInput, store.broadcastStatus.liveVideoInputEnabled)
        ]
        for (feature, on) in used where on { features.insert(feature.rawValue) }
        defaults.set(Array(features).sorted(), forKey: TelemetryKeys.usageFeatures)
        let openScreens = store.activeScreenOutputs.filter(\.isOpen).count
        defaults.set(max(openScreens, defaults.integer(forKey: TelemetryKeys.usageMaxScreens)), forKey: TelemetryKeys.usageMaxScreens)
        // Only an unfiltered library list says how big the library is.
        if store.librarySearchQuery.isEmpty, store.isLibraryOpen {
            defaults.set(TelemetryPayload.librarySizeBucket(store.libraryItems.count, truncated: store.libraryListIsTruncated),
                         forKey: TelemetryKeys.usageLibrarySize)
        }
    }

    private func sendDailySummary(day: String) {
        let event = TelemetryPayload.dailyUsage(
            installId: installId(), appVersion: TelemetryDevice.current().appVersion, day: day,
            features: Set(defaults.stringArray(forKey: TelemetryKeys.usageFeatures) ?? []),
            maxOpenScreens: defaults.integer(forKey: TelemetryKeys.usageMaxScreens),
            librarySize: defaults.string(forKey: TelemetryKeys.usageLibrarySize) ?? "unknown",
            now: Date())
        // The day is closed either way: a summary that fails to send is dropped, not retried forever.
        defaults.removeObject(forKey: TelemetryKeys.usageDay)
        send([event])
    }

    private var installIdValue: String? { defaults.string(forKey: TelemetryKeys.installId) }

    private func installId() -> String {
        if let id = installIdValue { return id }
        let id = UUID().uuidString
        defaults.set(id, forKey: TelemetryKeys.installId)
        return id
    }

    private func send(_ events: [[String: Any]]) {
        guard canSend, isActive,
              let body = try? JSONSerialization.data(withJSONObject: TelemetryPayload.batchBody(events)) else { return }
        var request = URLRequest(url: TelemetryPayload.endpoint)
        request.httpMethod = "POST"
        request.setValue("application/json", forHTTPHeaderField: "Content-Type")
        request.httpBody = body
        session.dataTask(with: request).resume()
    }

    /// What this Mac sends, for Settings > General > "Show what's sent" (the launch event and today's summary).
    func preview(store: EngineStore) -> String {
        let id = installIdValue ?? "(created when sharing starts)"
        let device = TelemetryDevice.current()
        let events = [
            TelemetryPayload.appStarted(installId: id, device: device,
                                        workspaceMode: store.workspaceMode == .classic ? "classic" : "studio", now: Date()),
            TelemetryPayload.dailyUsage(
                installId: id, appVersion: device.appVersion, day: TelemetryPayload.dayString(Date()),
                features: Set(defaults.stringArray(forKey: TelemetryKeys.usageFeatures) ?? []),
                maxOpenScreens: defaults.integer(forKey: TelemetryKeys.usageMaxScreens),
                librarySize: defaults.string(forKey: TelemetryKeys.usageLibrarySize) ?? "unknown", now: Date())
        ]
        guard let data = try? JSONSerialization.data(withJSONObject: events, options: [.prettyPrinted, .sortedKeys]),
              let text = String(data: data, encoding: .utf8) else { return "" }
        return text
    }
}
