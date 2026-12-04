import AppKit
import Combine
import Sparkle

/// In-app updates through Sparkle: a signed appcast on GitHub Releases (SUFeedURL, SUPublicEDKey and the
/// defaults are written into Info.plist by packaging/macos/build_dmg.sh).
///
/// Defaults: check once a day and tell the operator; nothing downloads or installs until they choose to,
/// unless they turn on automatic installs. Show safety: while a show is in progress (audience output open,
/// recording or streaming) no scheduled check runs and no update window pops up — a found update waits as
/// a quiet "available" note in Settings and the app menu. Automatic installs only ever happen when Prezent
/// quits, never by relaunching it.
@MainActor
final class AppUpdater: NSObject, ObservableObject {
    /// False in development builds (`swift run`, tests) and any bundle without a feed URL and public key:
    /// the updater is then never started and the update controls are hidden.
    let isAvailable: Bool
    @Published private(set) var canCheckForUpdates = false
    @Published var automaticallyChecks = false {
        didSet {
            guard isAvailable, controller.updater.automaticallyChecksForUpdates != automaticallyChecks else { return }
            controller.updater.automaticallyChecksForUpdates = automaticallyChecks
        }
    }
    @Published var automaticallyInstalls = false {
        didSet {
            guard isAvailable, controller.updater.automaticallyDownloadsUpdates != automaticallyInstalls else { return }
            controller.updater.automaticallyDownloadsUpdates = automaticallyInstalls
        }
    }
    /// Version of an update a scheduled check found while a show was in progress (or that the operator has
    /// not looked at yet); empty when there is none.
    @Published private(set) var pendingUpdateVersion = ""

    var currentVersion: String {
        Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? "development build"
    }

    private var controller: SPUStandardUpdaterController!
    private var isShowLive: () -> Bool = { false }
    private var started = false
    private var observations: [NSKeyValueObservation] = []

    override init() {
        let info = Bundle.main.infoDictionary ?? [:]
        let feed = (info["SUFeedURL"] as? String) ?? ""
        let key = (info["SUPublicEDKey"] as? String) ?? ""
        isAvailable = Bundle.main.bundleURL.pathExtension == "app" && !feed.isEmpty && !key.isEmpty
        super.init()
        controller = SPUStandardUpdaterController(startingUpdater: false, updaterDelegate: self, userDriverDelegate: self)
    }

    /// Starts the updater once; `isShowLive` is asked before every scheduled check and update prompt.
    func start(isShowLive: @escaping () -> Bool) {
        self.isShowLive = isShowLive
        guard isAvailable, !started else { return }
        started = true
        controller.startUpdater()
        let updater = controller.updater
        automaticallyChecks = updater.automaticallyChecksForUpdates
        automaticallyInstalls = updater.automaticallyDownloadsUpdates
        canCheckForUpdates = updater.canCheckForUpdates
        observations = [
            updater.observe(\.canCheckForUpdates, options: [.new]) { [weak self] updater, _ in
                let value = updater.canCheckForUpdates
                Task { @MainActor in self?.canCheckForUpdates = value }
            }
        ]
    }

    /// A check the operator asked for: always allowed, and Sparkle shows its window (including "you're up to
    /// date"). Also how a pending update is brought up to install.
    func checkForUpdates() {
        guard isAvailable, started else { return }
        controller.checkForUpdates(nil)
    }
}

extension AppUpdater: SPUUpdaterDelegate {
    nonisolated func updater(_ updater: SPUUpdater, mayPerform updateCheck: SPUUpdateCheck) throws {
        // Only background (scheduled) checks are held back; a check the operator started is their call.
        guard updateCheck == .updatesInBackground else { return }
        let live = MainActor.assumeIsolated { isShowLive() }
        if live {
            throw NSError(domain: SUSparkleErrorDomain, code: Int(SUError.noUpdateError.rawValue),
                          userInfo: [NSLocalizedDescriptionKey: "Skipped the scheduled update check: a show is in progress."])
        }
    }

    /// An automatically downloaded update waits for Prezent to quit; it never relaunches the app by itself.
    nonisolated func updater(_ updater: SPUUpdater, willInstallUpdateOnQuit item: SUAppcastItem,
                             immediateInstallationBlock immediateInstallHandler: @escaping () -> Void) -> Bool {
        false
    }
}

extension AppUpdater: SPUStandardUserDriverDelegate {
    nonisolated var supportsGentleScheduledUpdateReminders: Bool { true }

    /// Sparkle may show its update window only when no show is in progress; otherwise the update is noted
    /// quietly (Settings and the app menu) and comes up when the operator chooses it.
    nonisolated func standardUserDriverShouldHandleShowingScheduledUpdate(_ update: SUAppcastItem,
                                                                         andInImmediateFocus immediateFocus: Bool) -> Bool {
        MainActor.assumeIsolated { !isShowLive() }
    }

    nonisolated func standardUserDriverWillHandleShowingUpdate(_ handleShowingUpdate: Bool, forUpdate update: SUAppcastItem,
                                                               state: SPUUserUpdateState) {
        let version = update.displayVersionString
        MainActor.assumeIsolated { pendingUpdateVersion = version }
    }

    nonisolated func standardUserDriverDidReceiveUserAttention(forUpdate update: SUAppcastItem) {
        MainActor.assumeIsolated { pendingUpdateVersion = "" }
    }

    nonisolated func standardUserDriverWillFinishUpdateSession() {
        MainActor.assumeIsolated { pendingUpdateVersion = "" }
    }
}
