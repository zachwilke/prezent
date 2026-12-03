import CPrezentCore
import CPrezentEngine
import XCTest
@testable import PrezentApp

final class PhaseDTier3Tier4Tests: XCTestCase {
    func testPhaseDModelsAndDefaults() {
        XCTAssertEqual(TransitionKindOption.allCases.count, 6)
        XCTAssertEqual(TransitionKindOption.cut.title, "Cut (Instant)")
        XCTAssertEqual(TransitionKindOption.pushUp.cValue, PREZENT_TRANSITION_PUSH_UP)

        let theme = ThemeConfigModel()
        XCTAssertEqual(theme.secondaryFontSizeRatio, 0.044, accuracy: 0.001)
        XCTAssertEqual(theme.secondaryTextColor, "#67E8F9")

        let widget = StageWidgetRectModel(
            widgetId: "current_slide",
            visible: true,
            x: 0.05, y: 0.1, w: 0.9, h: 0.45,
            fontScale: 1.0,
            colorHex: "#F8FAFC"
        )
        XCTAssertEqual(widget.displayTitle, "Current Slide")

        XCTAssertEqual(SyncRoleOption.allCases.count, 3)
        XCTAssertEqual(PhoneRemoteQRTarget.allCases.count, 4)
    }

    func testAbiV16BilingualWatchUndoStageLayoutTransitionsSyncLockPreflightAndChords() {
        XCTAssertEqual(prezent_abi_version(), 16)

        guard let core = prezent_engine_create(":memory:") else {
            XCTFail("Failed to create in-memory core engine")
            return
        }
        defer { prezent_engine_destroy(core) }

        XCTAssertEqual(prezent_seed_demo_data(core), PREZENT_OK)

        // 1. Bilingual + ChordPro + Transposer + Nashville
        XCTAssertEqual(
            prezent_update_slide_bilingual_and_chords(
                core,
                "item_amazing_grace",
                0,
                "Sublime gracia del Señor",
                "[G]Amazing [C]grace, how [D]sweet the [G]sound"
            ),
            PREZENT_OK
        )
        var effBuf = [PrezentEffectiveSlideInfo](repeating: PrezentEffectiveSlideInfo(), count: 16)
        let effCount = prezent_list_effective_slides(core, "item_amazing_grace", &effBuf, 16)
        XCTAssertGreaterThan(effCount, 0)
        let sec = withUnsafePointer(to: effBuf[0].secondary_text) {
            $0.withMemoryRebound(to: CChar.self, capacity: 2048) { String(cString: $0) }
        }
        let ch = withUnsafePointer(to: effBuf[0].chords_text) {
            $0.withMemoryRebound(to: CChar.self, capacity: 2048) { String(cString: $0) }
        }
        XCTAssertEqual(sec, "Sublime gracia del Señor")
        XCTAssertTrue(ch.contains("[G]Amazing"))

        var transBuf = [CChar](repeating: 0, count: 512)
        XCTAssertEqual(prezent_transpose_chordpro("[G]Amazing [C]grace", 2, false, "G", &transBuf, transBuf.count), PREZENT_OK)
        XCTAssertEqual(String(cString: transBuf), "[A]Amazing [D]grace")

        XCTAssertEqual(prezent_transpose_chordpro("[G]Amazing [C]grace [D]sweet", 0, true, "G", &transBuf, transBuf.count), PREZENT_OK)
        XCTAssertEqual(String(cString: transBuf), "[1]Amazing [4]grace [5]sweet")

        // 2. Undo / Redo Command Stack
        XCTAssertTrue(prezent_can_undo(core))
        var undoLbl = [CChar](repeating: 0, count: 128)
        XCTAssertEqual(prezent_undo(core, &undoLbl, undoLbl.count), PREZENT_OK)
        XCTAssertTrue(prezent_can_redo(core))
        XCTAssertEqual(prezent_redo(core, &undoLbl, undoLbl.count), PREZENT_OK)

        // 3. Watch Folders & Smart Media Library
        let tmpDir = FileManager.default.temporaryDirectory.appendingPathComponent("prezent_swift_watch_\(UUID().uuidString)")
        try? FileManager.default.createDirectory(at: tmpDir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: tmpDir) }
        let sampleImg = tmpDir.appendingPathComponent("worship_motion.png")
        try? Data([0x89, 0x50, 0x4E, 0x47]).write(to: sampleImg)

        var wfId = [CChar](repeating: 0, count: 64)
        XCTAssertEqual(prezent_add_watch_folder(core, tmpDir.path, "Worship Media", "Motion", &wfId, wfId.count), PREZENT_OK)
        var totalAssets: Int32 = 0
        XCTAssertEqual(prezent_scan_watch_folders(core, &totalAssets), PREZENT_OK)
        XCTAssertEqual(totalAssets, 1)

        var assets = [PrezentMediaAssetInfo](repeating: PrezentMediaAssetInfo(), count: 16)
        let listedAssets = prezent_list_media_assets(core, "Motion", "", &assets, 16)
        XCTAssertEqual(listedAssets, 1)

        // 4. Custom Stage Layout Editor + HDMI Stage Bitmap
        var layout = PrezentStageLayoutConfig()
        XCTAssertEqual(prezent_get_active_stage_layout(core, &layout), PREZENT_OK)
        XCTAssertGreaterThanOrEqual(layout.widget_count, 5)
        XCTAssertEqual(prezent_save_stage_layout(core, &layout), PREZENT_OK)

        var stageRgba = [UInt8](repeating: 0, count: 320 * 180 * 4)
        XCTAssertEqual(prezent_render_stage_display_bitmap(core, 320, 180, &stageRgba, stageRgba.count), PREZENT_OK)
        XCTAssertTrue(stageRgba.contains(where: { $0 != 0 }))

        // 5. Global & Per-Slide Transitions
        XCTAssertEqual(prezent_set_transition_kind(core, PREZENT_TRANSITION_PUSH_UP), PREZENT_OK)
        XCTAssertEqual(prezent_get_transition_kind(core), PREZENT_TRANSITION_PUSH_UP)
        XCTAssertEqual(prezent_set_slide_transition(core, "item_amazing_grace", 0, true, PREZENT_TRANSITION_SLIDE_LEFT, 420), PREZENT_OK)

        // 6. Volunteer Booth Lock (SHA-256 salted PIN)
        XCTAssertEqual(prezent_set_booth_lock(core, true, "4829"), PREZENT_OK)
        var locked: UInt8 = 0
        var hasPin: UInt8 = 0
        XCTAssertEqual(prezent_get_booth_lock_status(core, &locked, &hasPin), PREZENT_OK)
        XCTAssertEqual(locked, 1)
        XCTAssertEqual(hasPin, 1)
        XCTAssertNotEqual(prezent_unlock_booth(core, "0000"), PREZENT_OK)
        XCTAssertEqual(prezent_unlock_booth(core, "4829"), PREZENT_OK)
        XCTAssertEqual(prezent_get_booth_lock_status(core, &locked, &hasPin), PREZENT_OK)
        XCTAssertEqual(locked, 0)

        // 7. Sunday Pre-Flight Check
        var checks = [PrezentPreflightCheckItem](repeating: PrezentPreflightCheckItem(), count: 16)
        let checkCount = prezent_run_preflight_check(core, &checks, 16)
        XCTAssertGreaterThanOrEqual(checkCount, 5)
    }
}
