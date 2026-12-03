import CPrezentCore
import CPrezentEngine
import XCTest
@testable import PrezentApp

final class PhaseBMultiOutputMediaTests: XCTestCase {
    @MainActor
    func testLogicalOutputDefinitionsCoverAllSimultaneousTargets() {
        let defs = EngineStore.logicalOutputDefinitions
        XCTAssertEqual(defs.count, 4)
        XCTAssertEqual(defs.map(\.id), ["screen_main", "screen_stage", "screen_livestream", "screen_lobby"])
        XCTAssertEqual(defs.map(\.role), ["audience", "stage", "livestream", "lobby"])
    }

    func testMediaTransportModelDefaults() {
        let model = EngineStore.MediaTransportModel()
        XCTAssertFalse(model.hasMedia)
        XCTAssertFalse(model.isVideo)
        XCTAssertFalse(model.isPlaying)
        XCTAssertFalse(model.isForeground)
        XCTAssertTrue(model.isLooping)
        XCTAssertTrue(model.isMuted)
        XCTAssertEqual(model.endAction, 1)
        XCTAssertEqual(model.volume, 1.0, accuracy: 0.001)
        XCTAssertEqual(model.positionSec, 0.0, accuracy: 0.001)
        XCTAssertEqual(model.durationSec, 0.0, accuracy: 0.001)
    }

    func testCoreAndEngineAbiV14MultiOutputStageAndMediaTransportRoundTrip() {
        XCTAssertGreaterThanOrEqual(prezent_abi_version(), 14)
        XCTAssertEqual(prezent_abi_version(), UInt32(PREZENT_ABI_VERSION))

        guard let core = prezent_engine_create(":memory:") else {
            XCTFail("Failed to create in-memory core engine")
            return
        }
        defer { prezent_engine_destroy(core) }

        XCTAssertEqual(prezent_seed_demo_data(core), PREZENT_OK)

        // 1. Persisted physical display assignments for both DB screens and virtual Native Stage Display
        XCTAssertEqual(prezent_set_screen_display_assignment(core, "screen_main", 1), PREZENT_OK)
        XCTAssertEqual(prezent_set_screen_display_assignment(core, "screen_stage", 2), PREZENT_OK)
        var mainIdx: Int32 = -99
        var stageIdx: Int32 = -99
        XCTAssertEqual(prezent_get_screen_display_assignment(core, "screen_main", &mainIdx), PREZENT_OK)
        XCTAssertEqual(prezent_get_screen_display_assignment(core, "screen_stage", &stageIdx), PREZENT_OK)
        XCTAssertEqual(mainIdx, 1)
        XCTAssertEqual(stageIdx, 2)

        // 2. Foreground media mode + end action reflected in PrezentRenderSnapshot
        XCTAssertEqual(
            prezent_set_active_media_ex(core, "/tmp/announcement_intro.mp4", true, PREZENT_MEDIA_END_NEXT_SLIDE),
            PREZENT_OK
        )
        var snap = PrezentRenderSnapshot()
        XCTAssertEqual(prezent_get_render_snapshot(core, &snap), PREZENT_OK)
        XCTAssertEqual(snap.media_is_foreground, 1)
        XCTAssertEqual(snap.media_end_action, UInt8(PREZENT_MEDIA_END_NEXT_SLIDE.rawValue))

        // 3. Per-slide auto-advance round-trip
        var itemIdBuf = [CChar](repeating: 0, count: 64)
        var titleBuf = [CChar](repeating: 0, count: 256)
        var kindBuf = [CChar](repeating: 0, count: 32)
        XCTAssertEqual(
            prezent_get_schedule_item_summary(core, 0, &itemIdBuf, itemIdBuf.count, &titleBuf, titleBuf.count, &kindBuf, kindBuf.count),
            PREZENT_OK
        )
        let firstItemId = String(cString: itemIdBuf)
        XCTAssertFalse(firstItemId.isEmpty)
        XCTAssertEqual(prezent_set_slide_auto_advance(core, firstItemId, 0, 12), PREZENT_OK)
        var sec: Int32 = -1
        XCTAssertEqual(prezent_get_slide_auto_advance(core, firstItemId, 0, &sec), PREZENT_OK)
        XCTAssertEqual(sec, 12)

        // 4. Native HDMI Stage Display deterministic rasterizer
        let w: UInt32 = 320
        let h: UInt32 = 180
        var rgba = [UInt8](repeating: 0, count: Int(w * h * 4))
        XCTAssertEqual(prezent_render_stage_display_bitmap(core, w, h, &rgba, rgba.count), PREZENT_OK)
        XCTAssertTrue(rgba.contains(where: { $0 != 0 }))

        // 5. Metal GPU Renderer multi-output NDI screen routing & media transport controls
        if let renderer = prezent_render_create(core) {
            defer { prezent_render_destroy(renderer) }

            XCTAssertEqual(prezent_render_set_ndi_screen_id(renderer, "screen_stage"), PREZENT_OK)
            var ndiBuf = [CChar](repeating: 0, count: 64)
            XCTAssertEqual(prezent_render_get_ndi_screen_id(renderer, &ndiBuf, ndiBuf.count), PREZENT_OK)
            XCTAssertEqual(String(cString: ndiBuf), "screen_stage")

            XCTAssertEqual(prezent_render_media_set_volume(renderer, 0.65), PREZENT_OK)
            XCTAssertEqual(prezent_render_media_set_muted(renderer, false), PREZENT_OK)
            XCTAssertEqual(prezent_render_media_set_loop(renderer, false), PREZENT_OK)
            XCTAssertEqual(prezent_render_media_set_trim(renderer, 2.5, 18.0), PREZENT_OK)
            XCTAssertEqual(prezent_render_media_set_end_action(renderer, UInt8(PREZENT_MEDIA_END_NEXT_SLIDE.rawValue)), PREZENT_OK)

            var transport = PrezentMediaTransportState()
            XCTAssertEqual(prezent_render_get_media_transport_state(renderer, &transport), PREZENT_OK)
            XCTAssertEqual(transport.volume, 0.65, accuracy: 0.01)
            XCTAssertEqual(transport.is_muted, 0)
            XCTAssertEqual(transport.is_looping, 0)
            XCTAssertEqual(transport.trim_in_sec, 2.5, accuracy: 0.01)
            XCTAssertEqual(transport.trim_out_sec, 18.0, accuracy: 0.01)
            XCTAssertEqual(transport.end_action, UInt8(PREZENT_MEDIA_END_NEXT_SLIDE.rawValue))
        }
    }
}
