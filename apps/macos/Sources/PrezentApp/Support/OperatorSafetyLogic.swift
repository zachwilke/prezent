import Foundation

// Pure decision logic behind the operator-facing reliability warnings.
// Foundation-only on purpose: every function here can be exercised from a standalone script.

/// Stable classification of a failed library open (PrezentCreateError in prezent_c.h).
public enum LibraryOpenFailureKind: Equatable {
    case alreadyOpen, readOnly, newerSchema, corrupt, io, internalError, unknown

    public init(code: Int32) {
        switch code {
        case 1: self = .alreadyOpen
        case 2: self = .readOnly
        case 3: self = .newerSchema
        case 4: self = .corrupt
        case 5: self = .io
        case 6: self = .internalError
        default: self = .unknown
        }
    }
}

/// Why the on-disk library could not be opened at launch, and what the operator may do about it.
public struct LibraryOpenFailureModel: Equatable {
    public let path: String
    public let reason: String
    /// What to do about it, in plain words; shown under the core's reason.
    public let guidance: String
    /// Offer "move the library aside and start a new one" only when that can actually help.
    public let canQuarantine: Bool
    /// Non-empty when moving aside is allowed but the library may well be intact: shown with the
    /// option and asked again before anything is moved.
    public let quarantineWarning: String

    public init(path: String, reason: String, guidance: String = "", canQuarantine: Bool, quarantineWarning: String = "") {
        self.path = path
        self.reason = reason
        self.guidance = guidance
        self.canQuarantine = canQuarantine
        self.quarantineWarning = quarantineWarning
    }
}

public struct LibraryRecoveryModel: Equatable {
    public let guidance: String
    public let canQuarantine: Bool
    public let quarantineWarning: String
}

/// One line of the operator notice history.
public struct OperatorNoticeEntry: Identifiable, Equatable {
    public let id: Int
    public let date: Date
    public let text: String
    /// File to offer "Reveal in Finder" for (a finished recording); empty for plain notices.
    public let revealPath: String

    public init(id: Int, date: Date, text: String, revealPath: String = "") {
        self.id = id
        self.date = date
        self.text = text
        self.revealPath = revealPath
    }
}

public enum ImportOutcome: Equatable {
    case failed, partial, complete
}

/// How far the payload remembered at drag start may be believed for the drag now over a target.
public enum DragPayloadTrust: Equatable {
    case none        // resolve the drop from its item providers
    case hoverOnly   // good enough for the cursor / insertion bar, not for the drop itself
    case verified    // provably the drag this app started: safe to drop without loading providers
}

public struct AudienceOutputStatusModel: Equatable {
    public var isOpen: Bool = false
    public var displayConnected: Bool = false
    public var isOnPrimary: Bool = false
    public var displayCount: Int = 0
    public var displayID: UInt32 = 0
    public var displayName: String = ""

    public init() {}
}

public enum OperatorSafety {
    public static let downloadBodyLimitBytes = 4 * 1024 * 1024

    /// Which recoveries to offer for a failed library open. Moving the library aside must never be
    /// offered while another copy of Prezent has it open (it would pull a live database out from
    /// under that copy), for a library written by a newer version (the fix is to update the app) or
    /// for one that is intact but not writable (the fix is permissions / disk space). For a plain
    /// I/O or internal error the file may be perfectly fine, so the option carries a warning.
    public static func libraryRecovery(kind: LibraryOpenFailureKind, libraryFileExists: Bool, otherInstanceRunning: Bool) -> LibraryRecoveryModel {
        switch kind {
        case .alreadyOpen:
            return LibraryRecoveryModel(
                guidance: "Another copy of Prezent has this library open. Quit that copy (check the Dock and other user accounts on this Mac), then open Prezent again. Your library is intact.",
                canQuarantine: false, quarantineWarning: "")
        case .readOnly:
            return LibraryRecoveryModel(
                guidance: "The library file or its folder cannot be written. Check the folder’s permissions (Finder ▸ Get Info ▸ Sharing & Permissions) and that the disk is not locked or full, then open Prezent again. Your library is intact.",
                canQuarantine: false, quarantineWarning: "")
        case .newerSchema:
            return LibraryRecoveryModel(
                guidance: "This library was saved by a newer version of Prezent. Update Prezent on this Mac to open it. Your library is intact.",
                canQuarantine: false, quarantineWarning: "")
        case .corrupt:
            return LibraryRecoveryModel(
                guidance: "The library file is damaged or is not a Prezent library.",
                canQuarantine: libraryFileExists, quarantineWarning: "")
        case .io, .internalError:
            return LibraryRecoveryModel(
                guidance: "Prezent could not read the library because of a disk or system error. This is often temporary: check the disk, network share and free space, then open Prezent again.",
                canQuarantine: libraryFileExists && !otherInstanceRunning,
                quarantineWarning: "Your library may be perfectly fine — this kind of error is often temporary. Move it aside only if opening Prezent again keeps failing. Nothing is deleted, but Prezent will start with an empty library.")
        case .unknown:
            return LibraryRecoveryModel(guidance: "", canQuarantine: false, quarantineWarning: "")
        }
    }

    public static func libraryFailureReason(coreReason: String) -> String {
        let trimmed = coreReason.trimmingCharacters(in: .whitespacesAndNewlines)
        return trimmed.isEmpty ? "The library file could not be opened (no further detail was reported)." : trimmed
    }

    /// Text for the persistent red banner; empty when everything is being saved normally.
    public static func persistenceWarning(
        temporarySession: Bool,
        isInMemory: Bool,
        isReadOnly: Bool,
        isDegraded: Bool,
        failedWriteCount: Int,
        lastError: String,
        libraryProblem: String,
        sampleContentLoaded: Bool = false
    ) -> String {
        let detail = lastError.trimmingCharacters(in: .whitespacesAndNewlines)
        if temporarySession || isInMemory {
            let why = libraryProblem.trimmingCharacters(in: .whitespacesAndNewlines)
            let cause = why.isEmpty ? "" : " Your library was not opened: \(why)"
            let content = sampleContentLoaded
                ? "What you see is built-in sample content, not your library;"
                : "Your library is not loaded and this session starts empty;"
            return "TEMPORARY SESSION — NOTHING IS BEING SAVED. \(content) everything you add or change will be lost when Prezent quits.\(cause)"
        }
        if isReadOnly {
            return "LIBRARY IS READ-ONLY — your changes are not being saved." + (detail.isEmpty ? "" : " \(detail)")
        }
        if isDegraded {
            let count = failedWriteCount > 0 ? " (\(failedWriteCount) failed write\(failedWriteCount == 1 ? "" : "s"))" : ""
            return "SAVING IS FAILING\(count) — recent changes may not be stored in your library." + (detail.isEmpty ? "" : " \(detail)")
        }
        return ""
    }

    /// Text for the persistent audience-output banner; empty when there is nothing to warn about.
    public static func audienceOutputWarning(status: AudienceOutputStatusModel, startupOpenFailed: Bool) -> String {
        if status.isOpen && !status.displayConnected {
            let name = status.displayName.isEmpty ? "The audience display" : "“\(status.displayName)”"
            return "AUDIENCE DISPLAY DISCONNECTED — \(name) is not connected, so the audience sees nothing. Output resumes automatically when it is reconnected."
        }
        if !status.isOpen && startupOpenFailed {
            return "AUDIENCE OUTPUT IS OFF — it was set to open automatically, but no second display was found. Connect the projector, then press ⌘1."
        }
        return ""
    }

    /// Returns the question to ask before quitting, or nil when quitting interrupts nothing.
    public static func terminationWarning(outputOpen: Bool, recording: Bool, streaming: Bool, backgroundJobRunning: Bool = false) -> String? {
        var parts: [String] = []
        if outputOpen { parts.append("the audience output is live") }
        if recording { parts.append("a program recording is running") }
        if streaming { parts.append("an RTMP stream is running") }
        if backgroundJobRunning { parts.append("an import or export is still running (it gets a few seconds to finish, then is abandoned)") }
        guard !parts.isEmpty else { return nil }
        let joined: String
        if parts.count == 1 {
            joined = parts[0]
        } else {
            joined = parts.dropLast().joined(separator: ", ") + " and " + (parts.last ?? "")
        }
        return "Quitting now will stop it: \(joined)."
    }

    public static func stageDisplayURL(host: String, port: UInt16) -> String {
        "http://\(host):\(port)/stage"
    }

    /// The phone remote needs the access code in its link; the stage display does not.
    public static func remoteControlURL(host: String, port: UInt16, token: String) -> String {
        var allowed = CharacterSet.alphanumerics
        allowed.insert(charactersIn: "-._~")
        let encoded = token.addingPercentEncoding(withAllowedCharacters: allowed) ?? token
        return "http://\(host):\(port)/remote?token=\(encoded)"
    }

    public static func programRecordingFileName(date: Date, timeZone: TimeZone = .current) -> String {
        let formatter = DateFormatter()
        formatter.locale = Locale(identifier: "en_US_POSIX")
        formatter.timeZone = timeZone
        formatter.dateFormat = "yyyy-MM-dd HH.mm.ss"
        return "Prezent Program \(formatter.string(from: date)).mp4"
    }

    /// Folder name for one imported bundle's media, so two bundles never overwrite each other's files.
    public static func bundleMediaFolderName(bundlePath: String, date: Date, timeZone: TimeZone = .current) -> String {
        let formatter = DateFormatter()
        formatter.locale = Locale(identifier: "en_US_POSIX")
        formatter.timeZone = timeZone
        formatter.dateFormat = "yyyy-MM-dd HH.mm.ss"
        let base = URL(fileURLWithPath: bundlePath).deletingPathExtension().lastPathComponent
        let safe = String(base.map { ch -> Character in
            (ch == "/" || ch == ":" || ch == "\0" || ch.isNewline) ? "_" : ch
        }.prefix(80)).trimmingCharacters(in: CharacterSet(charactersIn: ". "))
        return "\(safe.isEmpty ? "Bundle" : safe) \(formatter.string(from: date))"
    }

    /// A C list call must never be able to drive a Swift range out of bounds.
    public static func clampedCount<N: BinaryInteger>(_ reported: N, capacity: Int) -> Int {
        guard reported > 0 else { return 0 }
        return min(Int(clamping: reported), max(0, capacity))
    }

    /// Telemetry doubles come from divisions in the renderer; NaN/inf would trap in `Int(...)`.
    public static func finiteOrZero(_ value: Double, limit: Double = 100_000) -> Double {
        guard value.isFinite else { return 0 }
        return min(max(value, 0), limit)
    }

    public static func clampedAudioChannelCount(_ stored: Int?) -> Int {
        min(max(stored ?? 4, 1), 64)
    }

    public struct CacheFile: Equatable {
        public let path: String
        public let bytes: Int
        public let lastUsed: Date

        public init(path: String, bytes: Int, lastUsed: Date) {
            self.path = path
            self.bytes = bytes
            self.lastUsed = lastUsed
        }
    }

    /// Oldest-first eviction list that brings a cache folder back under both limits.
    public static func cacheFilesToEvict(_ files: [CacheFile], maxBytes: Int, maxCount: Int) -> [String] {
        var totalBytes = files.reduce(0) { $0 + max(0, $1.bytes) }
        var count = files.count
        guard totalBytes > maxBytes || count > maxCount else { return [] }
        // Trim to 80% so the next few thumbnails do not immediately trigger another sweep.
        let targetBytes = maxBytes / 5 * 4
        let targetCount = maxCount / 5 * 4
        var evict: [String] = []
        for file in files.sorted(by: { $0.lastUsed < $1.lastUsed }) {
            if totalBytes <= targetBytes && count <= targetCount { break }
            evict.append(file.path)
            totalBytes -= max(0, file.bytes)
            count -= 1
        }
        return evict
    }

    /// Back-off between attempts to start the graphics engine: 1 s, 2 s, 5 s, then every 10 s.
    public static func rendererRetryDelaySeconds(attempt: Int) -> Double {
        let steps: [Double] = [1, 2, 5]
        return attempt >= 0 && attempt < steps.count ? steps[attempt] : 10
    }

    public static let noticeHistoryLimit = 20

    /// Appends to the notice history (oldest first), keeping the newest `limit` entries. The same
    /// notice repeated back-to-back is kept once, with the newest time.
    public static func appendingNotice(
        _ log: [OperatorNoticeEntry],
        text: String,
        revealPath: String = "",
        date: Date,
        limit: Int = noticeHistoryLimit
    ) -> [OperatorNoticeEntry] {
        var out = log
        let nextId = (log.last?.id ?? 0) + 1
        if let last = out.last, last.text == text, last.revealPath == revealPath { out.removeLast() }
        out.append(OperatorNoticeEntry(id: nextId, date: date, text: text, revealPath: revealPath))
        if out.count > limit { out.removeFirst(out.count - limit) }
        return out
    }

    /// An import that "succeeded" may still have left content out. The C result structs carry that
    /// only as message text ("… were skipped", "Stopped early …") and, for migrations, a warning
    /// count — so a result counts as complete only when none of those are present and something
    /// was actually imported.
    public static func importOutcome(ok: Bool, message: String, warningsCount: Int = 0, itemsImported: Int? = nil) -> ImportOutcome {
        guard ok else { return .failed }
        if warningsCount > 0 { return .partial }
        if let itemsImported, itemsImported <= 0 { return .partial }
        let text = message.lowercased()
        let partialHints = ["skipped", "stopped early", "damaged", "unreadable", "truncated"]
        return partialHints.contains(where: { text.contains($0) }) ? .partial : .complete
    }

    public static func importNotice(what: String, outcome: ImportOutcome, message: String, warningsCount: Int = 0) -> String {
        let detail = message.trimmingCharacters(in: .whitespacesAndNewlines)
        let suffix = detail.isEmpty ? "" : " \(detail)"
        switch outcome {
        case .failed:
            return "\(what) FAILED.\(suffix.isEmpty ? " No further detail was reported." : suffix)"
        case .partial:
            let warnings = warningsCount > 0
                ? " \(warningsCount) item\(warningsCount == 1 ? "" : "s") \(warningsCount == 1 ? "was" : "were") skipped or could not be converted."
                : ""
            return "\(what) FINISHED WITH PROBLEMS — some content was left out.\(suffix)\(warnings) Check the result before the service."
        case .complete:
            return "\(what) finished.\(suffix)"
        }
    }

    /// Whether the payload remembered when an internal drag began belongs to the drag now over a
    /// drop target. Every drag by any app gives the drag pasteboard a new change count, so a match
    /// with the count recorded for our own drag proves it is still that drag — without relying on
    /// the private pasteboard type being declared or exposed. The type marker alone cannot tell
    /// this copy's drag from another running copy's, so it is trusted for hover feedback only.
    public static func dragPayloadTrust(
        hasPayload: Bool,
        boundGeneration: Int?,
        currentGeneration: Int,
        carriesInternalMarker: Bool,
        carriesFiles: Bool
    ) -> DragPayloadTrust {
        guard hasPayload, !carriesFiles else { return .none }   // internal drags never carry files
        if let boundGeneration, boundGeneration == currentGeneration { return .verified }
        return carriesInternalMarker ? .hoverOnly : .none
    }
}
