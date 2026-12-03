import AppKit
import Foundation

/// Detected state of the local macOS Application Firewall / LAN reachability for Prezent's Phone Remote server.
public enum MacFirewallState: Equatable, Sendable {
    case unchecked
    case allowedFirewallOff
    case allowedByRule
    case allowedBySignedPolicy
    case blockedAllIncoming
    case blockedAppRule
    case blockedUnlistedApp
    case blockedLanProbe
    case unknown
}

public struct MacFirewallDiagnosis: Equatable, Sendable {
    public let state: MacFirewallState
    public let appPaths: [String]
    public let summary: String
    public let detail: String
    public let canAutoFix: Bool

    public static let unchecked = MacFirewallDiagnosis(
        state: .unchecked,
        appPaths: [],
        summary: "",
        detail: "",
        canAutoFix: false
    )

    public var isBlocking: Bool {
        switch state {
        case .blockedAllIncoming, .blockedAppRule, .blockedUnlistedApp, .blockedLanProbe:
            return true
        default:
            return false
        }
    }

    public var isAllowed: Bool {
        switch state {
        case .allowedFirewallOff, .allowedByRule, .allowedBySignedPolicy:
            return true
        default:
            return false
        }
    }

    public var fixButtonTitle: String {
        switch state {
        case .blockedAllIncoming:
            return "Disable Block-All & Allow Prezent…"
        default:
            return "Allow in macOS Firewall…"
        }
    }
}

public enum MacFirewallFixResult: Equatable, Sendable {
    case applied
    case cancelled
    case failed(String)
}

/// Pure parser & command builder for `/usr/libexec/ApplicationFirewall/socketfilterfw` — fully unit-testable.
public enum MacFirewallParser {
    public static let socketFilterFwPath = "/usr/libexec/ApplicationFirewall/socketfilterfw"

    public enum AppListRule: Equatable, Sendable {
        case allowed
        case blocked
        case notListed
    }

    /// Parses `--getglobalstate` output: returns 0 (disabled), 1 (enabled), 2 (block all), or nil if unknown.
    public static func parseGlobalState(_ output: String) -> Int? {
        let lower = output.lowercased()
        if lower.contains("state = 0") || lower.contains("firewall is disabled") {
            return 0
        }
        if lower.contains("state = 2") || lower.contains("block all") {
            return 2
        }
        if lower.contains("state = 1") || lower.contains("firewall is enabled") {
            return 1
        }
        return nil
    }

    /// Parses `--getblockall` output.
    public static func parseBlockAllEnabled(_ output: String) -> Bool {
        let lower = output.lowercased()
        return lower.contains("block all state set to enabled") || lower.contains("block all is enabled")
    }

    /// Parses `--getallowsigned` output for whether downloaded signed apps are automatically allowed.
    public static func parseAllowsDownloadedSigned(_ output: String) -> Bool {
        for line in output.split(whereSeparator: \.isNewline) {
            let lower = line.lowercased()
            if lower.contains("downloaded signed") {
                return lower.contains("enabled") && !lower.contains("disabled")
            }
        }
        return false
    }

    /// Parses `--getappblocked <path>` output.
    public static func parseGetAppBlocked(_ output: String) -> Bool {
        let lower = output.lowercased()
        if lower.contains("is blocked") || lower.contains("incoming connection to") && lower.contains("blocked") {
            return !lower.contains("not blocked") && !lower.contains("permitted")
        }
        return false
    }

    /// Parses `--listapps` output looking for any of `candidatePaths`.
    public static func parseAppRule(in listAppsOutput: String, candidatePaths: [String]) -> AppListRule {
        let normalizedCandidates = Set(candidatePaths.map { normalizePath($0) }.filter { !$0.isEmpty })
        guard !normalizedCandidates.isEmpty else { return .notListed }

        let lines = listAppsOutput.components(separatedBy: .newlines)
        var foundAllowed = false

        for idx in lines.indices {
            let line = lines[idx]
            // Typical line: "9 : /Applications/Prezent.app/Contents/MacOS/PrezentApp "
            guard let colon = line.firstIndex(of: ":") else { continue }
            let prefix = line[..<colon].trimmingCharacters(in: .whitespaces)
            guard !prefix.isEmpty, prefix.allSatisfy(\.isNumber) else { continue }
            let rawPath = line[line.index(after: colon)...].trimmingCharacters(in: .whitespacesAndNewlines)
            let normPath = normalizePath(rawPath)
            guard normalizedCandidates.contains(normPath) else { continue }

            // Rule state appears on the next indented line: "(Allow incoming connections)" or "(Block incoming connections)"
            let nextLine = (idx + 1 < lines.count) ? lines[idx + 1].lowercased() : ""
            if nextLine.contains("block") {
                return .blocked
            }
            if nextLine.contains("allow") {
                foundAllowed = true
            }
        }
        return foundAllowed ? .allowed : .notListed
    }

    /// Evaluates collected read-only firewall probe outputs into an operator-facing diagnosis.
    public static func evaluate(
        globalStateOutput: String,
        blockAllOutput: String,
        allowSignedOutput: String,
        listAppsOutput: String,
        getAppBlockedOutputs: [String],
        appPaths: [String],
        isProperlySigned: Bool,
        lanProbeBlocked: Bool,
        lanHost: String,
        port: UInt16
    ) -> MacFirewallDiagnosis {
        let globalState = parseGlobalState(globalStateOutput)
        let blockAll = (globalState == 2) || parseBlockAllEnabled(blockAllOutput)

        if blockAll {
            return MacFirewallDiagnosis(
                state: .blockedAllIncoming,
                appPaths: appPaths,
                summary: "macOS Firewall is set to “Block all incoming connections” — phones on Wi-Fi cannot reach Prezent.",
                detail: "macOS Firewall's Block All mode rejects every incoming network connection. Turn off Block All and allow Prezent in macOS Firewall so your phone can scan and connect.",
                canAutoFix: !appPaths.isEmpty
            )
        }

        if globalState == 1 {
            let listRule = parseAppRule(in: listAppsOutput, candidatePaths: appPaths)
            let explicitlyBlocked = (listRule == .blocked) || getAppBlockedOutputs.contains { parseGetAppBlocked($0) }
            if explicitlyBlocked {
                return MacFirewallDiagnosis(
                    state: .blockedAppRule,
                    appPaths: appPaths,
                    summary: "macOS Firewall is blocking incoming connections to Prezent — phones on Wi-Fi cannot connect.",
                    detail: "An incoming block rule for Prezent exists in macOS Application Firewall. Click “Allow in macOS Firewall…” to permit Phone Remote.",
                    canAutoFix: !appPaths.isEmpty
                )
            }
            if listRule == .allowed {
                if lanProbeBlocked {
                    return lanProbeDiagnosis(appPaths: appPaths, lanHost: lanHost, port: port, canAutoFix: !appPaths.isEmpty)
                }
                return MacFirewallDiagnosis(
                    state: .allowedByRule,
                    appPaths: appPaths,
                    summary: "macOS Firewall allows incoming connections to Prezent.",
                    detail: "Phones on the same Wi-Fi network can reach Prezent on port \(port).",
                    canAutoFix: false
                )
            }

            let allowsSigned = parseAllowsDownloadedSigned(allowSignedOutput)
            if !allowsSigned || !isProperlySigned {
                return MacFirewallDiagnosis(
                    state: .blockedUnlistedApp,
                    appPaths: appPaths,
                    summary: "macOS Firewall is active and Prezent does not yet have an allow rule — phones may not connect.",
                    detail: "Add Prezent to the macOS Application Firewall allow list so phones on your local Wi-Fi can reach the web remote on port \(port).",
                    canAutoFix: !appPaths.isEmpty
                )
            }

            if lanProbeBlocked {
                return lanProbeDiagnosis(appPaths: appPaths, lanHost: lanHost, port: port, canAutoFix: !appPaths.isEmpty)
            }
            return MacFirewallDiagnosis(
                state: .allowedBySignedPolicy,
                appPaths: appPaths,
                summary: "macOS Firewall permits signed incoming connections to Prezent.",
                detail: "Phones on the same Wi-Fi network can reach Prezent on port \(port).",
                canAutoFix: false
            )
        }

        if globalState == 0 {
            if lanProbeBlocked {
                return lanProbeDiagnosis(appPaths: appPaths, lanHost: lanHost, port: port, canAutoFix: false)
            }
            return MacFirewallDiagnosis(
                state: .allowedFirewallOff,
                appPaths: appPaths,
                summary: "macOS Application Firewall is off — Phone Remote is reachable on local Wi-Fi.",
                detail: "No macOS Application Firewall rule is blocking port \(port).",
                canAutoFix: false
            )
        }

        if lanProbeBlocked {
            return lanProbeDiagnosis(appPaths: appPaths, lanHost: lanHost, port: port, canAutoFix: !appPaths.isEmpty)
        }
        return MacFirewallDiagnosis(
            state: .unknown,
            appPaths: appPaths,
            summary: "Could not read macOS Firewall status.",
            detail: "If your phone cannot connect, check System Settings → Network → Firewall.",
            canAutoFix: !appPaths.isEmpty
        )
    }

    private static func lanProbeDiagnosis(appPaths: [String], lanHost: String, port: UInt16, canAutoFix: Bool) -> MacFirewallDiagnosis {
        let hostLabel = lanHost.isEmpty ? "your Wi-Fi address" : "\(lanHost):\(port)"
        return MacFirewallDiagnosis(
            state: .blockedLanProbe,
            appPaths: appPaths,
            summary: "A local firewall appears to be blocking Prezent's Wi-Fi web server (\(hostLabel)).",
            detail: "Prezent is listening locally, but a probe to \(hostLabel) failed. Allow Prezent in your firewall or check third-party firewall software.",
            canAutoFix: canAutoFix
        )
    }

    /// Builds a safely single-quoted shell command using official `socketfilterfw` commands.
    public static func buildFixShellCommand(appPaths: [String], disableBlockAll: Bool) -> String {
        var cmds: [String] = []
        if disableBlockAll {
            cmds.append("\(socketFilterFwPath) --setblockall off")
        }
        var seen = Set<String>()
        for raw in appPaths {
            let trimmed = raw.trimmingCharacters(in: .whitespacesAndNewlines)
            guard !trimmed.isEmpty, seen.insert(trimmed).inserted else { continue }
            let q = posixSingleQuote(trimmed)
            cmds.append("\(socketFilterFwPath) --add \(q)")
            cmds.append("\(socketFilterFwPath) --unblockapp \(q)")
        }
        return cmds.joined(separator: " && ")
    }

    public static func posixSingleQuote(_ s: String) -> String {
        "'" + s.replacingOccurrences(of: "'", with: "'\\''") + "'"
    }

    public static func appleScriptEscape(_ s: String) -> String {
        s.replacingOccurrences(of: "\\", with: "\\\\")
            .replacingOccurrences(of: "\"", with: "\\\"")
    }

    private static func normalizePath(_ p: String) -> String {
        var s = p.trimmingCharacters(in: .whitespacesAndNewlines)
        while s.count > 1 && s.hasSuffix("/") { s.removeLast() }
        return s
    }
}

/// Runs read-only firewall inspection and user-initiated official macOS admin firewall updates.
public enum LocalFirewallManager {
    public static func currentAppPaths() -> [String] {
        var paths: [String] = []
        let bundleUrl = Bundle.main.bundleURL.standardizedFileURL
        if bundleUrl.pathExtension.lowercased() == "app" {
            paths.append(bundleUrl.path)
        }
        if let execUrl = Bundle.main.executableURL?.standardizedFileURL {
            if !paths.contains(execUrl.path) {
                paths.append(execUrl.path)
            }
        } else if let arg0 = CommandLine.arguments.first, !arg0.isEmpty {
            let resolved = URL(fileURLWithPath: arg0).standardizedFileURL.path
            if !paths.contains(resolved) {
                paths.append(resolved)
            }
        }
        return paths
    }

    public static func inspect(lanHost: String, port: UInt16) async -> MacFirewallDiagnosis {
        let paths = currentAppPaths()
        return await Task.detached(priority: .utility) {
            let fw = MacFirewallParser.socketFilterFwPath
            let globalOut = runProcess(fw, ["--getglobalstate"])
            let blockAllOut = runProcess(fw, ["--getblockall"])
            let allowSignedOut = runProcess(fw, ["--getallowsigned"])
            let listAppsOut = runProcess(fw, ["--listapps"])
            let perAppOut = paths.map { runProcess(fw, ["--getappblocked", $0]) }
            let signed = checkProperlySigned(paths.last ?? paths.first ?? "")
            let probeBlocked = checkLanProbeBlocked(lanHost: lanHost, port: port)

            return MacFirewallParser.evaluate(
                globalStateOutput: globalOut,
                blockAllOutput: blockAllOut,
                allowSignedOutput: allowSignedOut,
                listAppsOutput: listAppsOut,
                getAppBlockedOutputs: perAppOut,
                appPaths: paths,
                isProperlySigned: signed,
                lanProbeBlocked: probeBlocked,
                lanHost: lanHost,
                port: port
            )
        }.value
    }

    /// Prompts the user with macOS's standard administrator authorization sheet to allow Prezent in macOS Firewall.
    public static func applyFix(for diagnosis: MacFirewallDiagnosis) async -> MacFirewallFixResult {
        let paths = diagnosis.appPaths.isEmpty ? currentAppPaths() : diagnosis.appPaths
        guard !paths.isEmpty else {
            return .failed("Could not determine Prezent's application path.")
        }
        let disableBlockAll = (diagnosis.state == .blockedAllIncoming)
        let shellCmd = MacFirewallParser.buildFixShellCommand(appPaths: paths, disableBlockAll: disableBlockAll)
        guard !shellCmd.isEmpty else {
            return .failed("No firewall command to execute.")
        }
        let escaped = MacFirewallParser.appleScriptEscape(shellCmd)
        let scriptSource = "do shell script \"\(escaped)\" with administrator privileges"

        return await Task.detached(priority: .userInitiated) {
            guard let script = NSAppleScript(source: scriptSource) else {
                return MacFirewallFixResult.failed("Could not create macOS authorization script.")
            }
            var errDict: NSDictionary?
            _ = script.executeAndReturnError(&errDict)
            if let errDict {
                let errNum = (errDict[NSAppleScript.errorNumber] as? Int) ?? 0
                if errNum == -128 {
                    return MacFirewallFixResult.cancelled
                }
                let msg = (errDict[NSAppleScript.errorMessage] as? String) ?? "Administrator authorization failed."
                return MacFirewallFixResult.failed(msg)
            }
            return MacFirewallFixResult.applied
        }.value
    }

    @MainActor
    public static func openSystemFirewallSettings() {
        let candidates = [
            "x-apple.systempreferences:com.apple.Network-Settings.extension?Firewall",
            "x-apple.systempreferences:com.apple.preference.security?Firewall"
        ]
        for raw in candidates {
            if let url = URL(string: raw), NSWorkspace.shared.open(url) {
                return
            }
        }
    }

    private static func runProcess(_ launchPath: String, _ args: [String]) -> String {
        let proc = Process()
        proc.executableURL = URL(fileURLWithPath: launchPath)
        proc.arguments = args
        let pipe = Pipe()
        proc.standardOutput = pipe
        proc.standardError = pipe
        do {
            try proc.run()
            proc.waitUntilExit()
            let data = pipe.fileHandleForReading.readDataToEndOfFile()
            return String(data: data, encoding: .utf8) ?? ""
        } catch {
            return ""
        }
    }

    private static func checkProperlySigned(_ execPath: String) -> Bool {
        guard !execPath.isEmpty else { return false }
        let out = runProcess("/usr/bin/codesign", ["-dv", execPath])
        let lower = out.lowercased()
        if lower.contains("signature=adhoc") || lower.contains("not signed") || out.isEmpty {
            return false
        }
        return lower.contains("authority=") || lower.contains("teamidentifier=")
    }

    /// Probes the server on the LAN IP while confirming loopback is healthy; catches strict pf / interface firewalls.
    private static func checkLanProbeBlocked(lanHost: String, port: UInt16) -> Bool {
        guard port > 0, !lanHost.isEmpty, lanHost != "localhost", lanHost != "127.0.0.1" else {
            return false
        }
        guard probeHttpHead(host: "127.0.0.1", port: port) else {
            return false
        }
        return !probeHttpHead(host: lanHost, port: port)
    }

    private static func probeHttpHead(host: String, port: UInt16) -> Bool {
        guard let url = URL(string: "http://\(host):\(port)/stage") else { return false }
        var req = URLRequest(url: url)
        req.httpMethod = "HEAD"
        req.timeoutInterval = 1.2
        req.cachePolicy = .reloadIgnoringLocalAndRemoteCacheData

        let cfg = URLSessionConfiguration.ephemeral
        cfg.timeoutIntervalForRequest = 1.2
        cfg.timeoutIntervalForResource = 1.5
        let session = URLSession(configuration: cfg)
        defer { session.invalidateAndCancel() }

        let sem = DispatchSemaphore(value: 0)
        var ok = false
        let task = session.dataTask(with: req) { _, resp, err in
            if err == nil, let http = resp as? HTTPURLResponse, http.statusCode == 200 {
                ok = true
            }
            sem.signal()
        }
        task.resume()
        _ = sem.wait(timeout: .now() + 1.6)
        return ok
    }
}
