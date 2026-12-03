import XCTest
@testable import PrezentApp

final class PhoneRemoteQRTests: XCTestCase {
    func testQRCodeGeneratorProducesSharpSquareBitmapForRemoteURL() {
        let sampleURL = "http://192.168.1.42:50050/remote?token=0123456789abcdef0123456789abcdef"
        let img = PrezentQRCodeGenerator.makeQRImage(for: sampleURL, size: 200)
        XCTAssertNotNil(img)
        XCTAssertEqual(img?.size.width, 200)
        XCTAssertEqual(img?.size.height, 200)
        XCTAssertFalse(img?.isTemplate ?? true)
    }

    func testQRCodeGeneratorRejectsEmptyString() {
        XCTAssertNil(PrezentQRCodeGenerator.makeQRImage(for: "", size: 200))
    }

    func testStageRemoteURLFormattingIncludesToken() {
        let url = OperatorSafety.remoteControlURL(host: "192.168.1.42", port: 50050, token: "abcdef0123456789")
        XCTAssertEqual(url, "http://192.168.1.42:50050/remote?token=abcdef0123456789")
        let stage = OperatorSafety.stageDisplayURL(host: "192.168.1.42", port: 50050)
        XCTAssertEqual(stage, "http://192.168.1.42:50050/stage")
    }

    func testMacFirewallParserDetectsDisabledBlockAllBlockedUnlistedAndAllowed() {
        let appPaths = ["/Applications/Prezent.app", "/Applications/Prezent.app/Contents/MacOS/PrezentApp"]

        // 1. Firewall disabled -> allowed
        let off = MacFirewallParser.evaluate(
            globalStateOutput: "Firewall is disabled. (State = 0)",
            blockAllOutput: "Firewall has block all state set to disabled.",
            allowSignedOutput: "Automatically allow downloaded signed software ENABLED.",
            listAppsOutput: "Total number of apps = 0",
            getAppBlockedOutputs: ["Incoming connection to /Applications/Prezent.app is permitted."],
            appPaths: appPaths,
            isProperlySigned: false,
            lanProbeBlocked: false,
            lanHost: "192.168.1.42",
            port: 50050
        )
        XCTAssertEqual(off.state, .allowedFirewallOff)
        XCTAssertFalse(off.isBlocking)

        // 2. Block-all incoming connections -> blocked with auto-fix
        let blockAll = MacFirewallParser.evaluate(
            globalStateOutput: "Firewall is enabled. (State = 2)",
            blockAllOutput: "Firewall has block all state set to enabled.",
            allowSignedOutput: "Automatically allow downloaded signed software ENABLED.",
            listAppsOutput: "",
            getAppBlockedOutputs: [],
            appPaths: appPaths,
            isProperlySigned: true,
            lanProbeBlocked: false,
            lanHost: "192.168.1.42",
            port: 50050
        )
        XCTAssertEqual(blockAll.state, .blockedAllIncoming)
        XCTAssertTrue(blockAll.isBlocking && blockAll.canAutoFix)

        // 3. Explicit block rule in --listapps -> blocked
        let listBlocked = """
        Total number of apps = 2
        1 : /Applications/Prezent.app
                     (Block incoming connections)
        """
        let blocked = MacFirewallParser.evaluate(
            globalStateOutput: "Firewall is enabled. (State = 1)",
            blockAllOutput: "Firewall has block all state set to disabled.",
            allowSignedOutput: "Automatically allow downloaded signed software ENABLED.",
            listAppsOutput: listBlocked,
            getAppBlockedOutputs: ["Incoming connection to /Applications/Prezent.app is blocked."],
            appPaths: appPaths,
            isProperlySigned: true,
            lanProbeBlocked: false,
            lanHost: "192.168.1.42",
            port: 50050
        )
        XCTAssertEqual(blocked.state, .blockedAppRule)
        XCTAssertTrue(blocked.isBlocking && blocked.canAutoFix)

        // 4. Unlisted unsigned/ad-hoc binary while Firewall ON -> blockedUnlistedApp
        let unlisted = MacFirewallParser.evaluate(
            globalStateOutput: "Firewall is enabled. (State = 1)",
            blockAllOutput: "Firewall has block all state set to disabled.",
            allowSignedOutput: "Automatically allow downloaded signed software ENABLED.",
            listAppsOutput: "Total number of apps = 0",
            getAppBlockedOutputs: ["Incoming connection to /Users/dev/PrezentApp is permitted."],
            appPaths: ["/Users/dev/PrezentApp"],
            isProperlySigned: false,
            lanProbeBlocked: false,
            lanHost: "192.168.1.42",
            port: 50050
        )
        XCTAssertEqual(unlisted.state, .blockedUnlistedApp)
        XCTAssertTrue(unlisted.isBlocking && unlisted.canAutoFix)

        // 5. Explicitly allowed in --listapps -> allowedByRule
        let listAllowed = """
        Total number of apps = 1
        1 : /Applications/Prezent.app/Contents/MacOS/PrezentApp
                     (Allow incoming connections)
        """
        let allowed = MacFirewallParser.evaluate(
            globalStateOutput: "Firewall is enabled. (State = 1)",
            blockAllOutput: "Firewall has block all state set to disabled.",
            allowSignedOutput: "Automatically allow downloaded signed software DISABLED.",
            listAppsOutput: listAllowed,
            getAppBlockedOutputs: ["Incoming connection to /Applications/Prezent.app is permitted."],
            appPaths: appPaths,
            isProperlySigned: false,
            lanProbeBlocked: false,
            lanHost: "192.168.1.42",
            port: 50050
        )
        XCTAssertEqual(allowed.state, .allowedByRule)
        XCTAssertTrue(allowed.isAllowed && !allowed.isBlocking)

        // 6. Shell escaping for paths with spaces & apostrophes
        let cmd = MacFirewallParser.buildFixShellCommand(
            appPaths: ["/Users/Zach's Mac/Applications/Prezent.app"],
            disableBlockAll: true
        )
        XCTAssertTrue(cmd.contains("--setblockall off"))
        XCTAssertTrue(cmd.contains("--add '/Users/Zach'\\''s Mac/Applications/Prezent.app'"))
        XCTAssertTrue(cmd.contains("--unblockapp '/Users/Zach'\\''s Mac/Applications/Prezent.app'"))
    }
}
