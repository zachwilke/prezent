import XCTest
@testable import PrezentApp

final class PhaseAThemeArrangementTests: XCTestCase {
    func testThemeConfigModelSystemThemeProtectionAndDefaults() {
        var custom = ThemeConfigModel()
        XCTAssertFalse(custom.isSystemTheme)
        XCTAssertEqual(custom.fontFamily, "System Sans")
        XCTAssertEqual(custom.fontWeight, 700)
        XCTAssertEqual(custom.textAlign, 1)
        XCTAssertEqual(custom.verticalAlign, 1)
        XCTAssertEqual(custom.textColor, "#F8FAFC")

        custom.id = "theme_fullscreen"
        XCTAssertTrue(custom.isSystemTheme)
        custom.id = "theme_lower_third"
        XCTAssertTrue(custom.isSystemTheme)
        custom.id = "theme_scripture"
        XCTAssertTrue(custom.isSystemTheme)
        custom.id = "theme_custom_1"
        XCTAssertFalse(custom.isSystemTheme)
    }

    func testSlideModelPreservesMasterIndexForRepeatedArrangementSections() {
        let defaultSlide = SlideModel(
            id: "song_0",
            itemId: "song",
            index: 0,
            groupLabel: "Verse 1",
            groupColorHex: "#4F46E5",
            text: "Amazing grace"
        )
        XCTAssertEqual(defaultSlide.masterIndex, 0)

        let repeatedChorus = SlideModel(
            id: "song_e3_m1",
            itemId: "song",
            index: 3,
            masterIndex: 1,
            groupLabel: "Chorus",
            groupColorHex: "#10B981",
            text: "Sing hallelujah"
        )
        XCTAssertEqual(repeatedChorus.index, 3)
        XCTAssertEqual(repeatedChorus.masterIndex, 1)
    }

    func testCopyrightConfigModelDefaults() {
        let cfg = CopyrightConfigModel()
        XCTAssertEqual(cfg.mode, 1)
        XCTAssertTrue(cfg.showTitle)
        XCTAssertTrue(cfg.showAuthor)
        XCTAssertTrue(cfg.showCopyright)
        XCTAssertTrue(cfg.showCcli)
        XCTAssertTrue(cfg.ccliLicenseNumber.isEmpty)
    }
}
