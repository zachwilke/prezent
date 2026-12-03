import CPrezentCore
import CPrezentEngine
import XCTest
@testable import PrezentApp

final class PhaseCTier2BroadcastAudioPcoTests: XCTestCase {
    func testWorshipPadModelDefaultsAndAllKeys() {
        XCTAssertEqual(WorshipPadModel.allKeys.count, 12)
        XCTAssertEqual(WorshipPadModel.allKeys.first, "C")
        XCTAssertEqual(WorshipPadModel.allKeys.last, "B")

        let model = WorshipPadModel()
        XCTAssertFalse(model.active)
        XCTAssertEqual(model.keyName, "G")
        XCTAssertEqual(model.crossfadeMs, 2000)
        XCTAssertEqual(model.busId, "bus_foh")
    }

    func testCoreServiceIntervalFormatting() {
        let interval = CoreServiceIntervalModel(
            id: "int_1",
            name: "Sunday Countdown",
            weekday: 0,
            hour24: 9,
            minute: 5,
            enabled: true,
            actionKind: "timer_start",
            targetId: "timer_countdown"
        )
        XCTAssertEqual(interval.formattedTime, "09:05")
        XCTAssertEqual(interval.weekdayLabel, "Sunday")

        let daily = CoreServiceIntervalModel(
            id: "int_2",
            name: "Daily Pad",
            weekday: -1,
            hour24: 18,
            minute: 30,
            enabled: true,
            actionKind: "worship_pad",
            targetId: "D"
        )
        XCTAssertEqual(daily.formattedTime, "18:30")
        XCTAssertEqual(daily.weekdayLabel, "Every Day")
    }

    func testAbiV15PreviewRenderMultiBusAudioWorshipPadsPcoAndServiceIntervals() {
        XCTAssertEqual(prezent_abi_version(), UInt32(PREZENT_ABI_VERSION))

        guard let core = prezent_engine_create(":memory:") else {
            XCTFail("Failed to create in-memory core engine")
            return
        }
        defer { prezent_engine_destroy(core) }

        XCTAssertEqual(prezent_seed_demo_data(core), PREZENT_OK)

        // 1. Live vs Preview screen RGBA preview rendering
        XCTAssertEqual(prezent_fire_slide_live(core, "item_amazing_grace", 0), PREZENT_OK)
        XCTAssertEqual(prezent_select_preview(core, "item_amazing_grace", 1), PREZENT_OK)

        let w: UInt32 = 320
        let h: UInt32 = 180
        var liveRgba = [UInt8](repeating: 0, count: Int(w * h * 4))
        var prevRgba = [UInt8](repeating: 0, count: Int(w * h * 4))
        XCTAssertEqual(
            prezent_render_screen_preview_rgba(core, "screen_main", false, w, h, &liveRgba, liveRgba.count),
            PREZENT_OK
        )
        XCTAssertEqual(
            prezent_render_screen_preview_rgba(core, "screen_main", true, w, h, &prevRgba, prevRgba.count),
            PREZENT_OK
        )
        XCTAssertTrue(liveRgba.contains(where: { $0 != 0 }))
        XCTAssertTrue(prevRgba.contains(where: { $0 != 0 }))
        XCTAssertNotEqual(liveRgba, prevRgba)

        // 2. Multi-bus audio routing, A/V output delay & NDI audio embed
        var buses = [PrezentAudioBusSummary](repeating: PrezentAudioBusSummary(), count: 16)
        let busCount = prezent_list_audio_buses(core, &buses, 16)
        XCTAssertGreaterThan(busCount, 0)
        let firstBusId = withUnsafePointer(to: buses[0].id) { ptr in
            ptr.withMemoryRebound(to: CChar.self, capacity: 64) { String(cString: $0) }
        }
        XCTAssertEqual(prezent_update_audio_bus(core, firstBusId, 3, 2, -4.5, true), PREZENT_OK)
        let updatedCount = prezent_list_audio_buses(core, &buses, 16)
        XCTAssertEqual(updatedCount, busCount)
        XCTAssertEqual(buses[0].channel_start, 3)
        XCTAssertEqual(buses[0].channel_count, 2)
        XCTAssertEqual(buses[0].gain_db, -4.5, accuracy: 0.01)
        XCTAssertEqual(buses[0].muted, 1)

        XCTAssertEqual(prezent_set_audio_output_delay_ms(core, 135), PREZENT_OK)
        XCTAssertEqual(prezent_get_audio_output_delay_ms(core), 135)
        XCTAssertEqual(prezent_set_audio_ndi_embed(core, true), PREZENT_OK)
        XCTAssertTrue(prezent_get_audio_ndi_embed(core))

        // 3. Ambient Worship Pad synthesizer
        XCTAssertEqual(prezent_start_worship_pad(core, "Eb", 0.72, 120, firstBusId), PREZENT_OK)
        var padState = PrezentWorshipPadState()
        XCTAssertEqual(prezent_get_worship_pad_state(core, &padState), PREZENT_OK)
        XCTAssertEqual(padState.active, 1)
        XCTAssertEqual(padState.volume, 0.72, accuracy: 0.01)
        let padKey = withUnsafePointer(to: padState.key_name) { ptr in
            ptr.withMemoryRebound(to: CChar.self, capacity: 8) { String(cString: $0) }
        }
        XCTAssertEqual(padKey, "Eb")

        var pcm = [Float](repeating: 0, count: 4096 * 2)
        XCTAssertEqual(prezent_render_worship_pad_pcm(core, &pcm, 4096, 48000), PREZENT_OK)
        let peak = pcm.reduce(Float(0)) { max($0, abs($1)) }
        XCTAssertGreaterThan(peak, 0.05)

        XCTAssertEqual(prezent_stop_worship_pad(core, 200), PREZENT_OK)
        XCTAssertEqual(prezent_get_worship_pad_state(core, &padState), PREZENT_OK)
        XCTAssertEqual(padState.active, 0)

        // 4. PCO PKCE, JSON:API parsers & loopback OAuth listener
        var verifier = [CChar](repeating: 0, count: 128)
        var challenge = [CChar](repeating: 0, count: 128)
        var state = [CChar](repeating: 0, count: 128)
        XCTAssertEqual(
            prezent_pco_generate_pkce(&verifier, verifier.count, &challenge, challenge.count, &state, state.count),
            PREZENT_OK
        )
        let verifierStr = String(cString: verifier)
        let challengeStr = String(cString: challenge)
        let stateStr = String(cString: state)
        XCTAssertGreaterThanOrEqual(verifierStr.count, 43)
        XCTAssertEqual(challengeStr.count, 43)
        XCTAssertFalse(stateStr.isEmpty)

        var boundPort: UInt16 = 0
        XCTAssertEqual(prezent_pco_start_oauth_listener(core, stateStr, &boundPort), PREZENT_OK)
        XCTAssertGreaterThan(boundPort, 0)
        var codeBuf = [CChar](repeating: 0, count: 256)
        var ready: UInt8 = 1
        XCTAssertEqual(prezent_pco_poll_oauth_code(core, &codeBuf, codeBuf.count, &ready), PREZENT_OK)
        XCTAssertEqual(ready, 0)
        XCTAssertEqual(prezent_pco_stop_oauth_listener(core), PREZENT_OK)

        let serviceTypesJson = """
        {"data":[{"id":"st_1","type":"ServiceType","attributes":{"name":"Sunday Worship"}},{"id":"st_2","type":"ServiceType","attributes":{"name":"Midweek Prayer"}}]}
        """
        var parsedTypes = [PrezentPcoServiceType](repeating: PrezentPcoServiceType(), count: 8)
        let typeCount = prezent_pco_parse_service_types_json(serviceTypesJson, serviceTypesJson.utf8.count, &parsedTypes, 8)
        XCTAssertEqual(typeCount, 2)

        let plansJson = """
        {"data":[{"id":"pl_99","type":"Plan","attributes":{"title":"Easter Morning","dates":"April 12","sort_date":"2026-04-12T09:00:00Z"}}]}
        """
        var parsedPlans = [PrezentPcoPlanSummary](repeating: PrezentPcoPlanSummary(), count: 8)
        let planCount = prezent_pco_parse_plans_json("st_1", plansJson, plansJson.utf8.count, &parsedPlans, 8)
        XCTAssertEqual(planCount, 1)

        // 5. Automated Service Intervals CRUD
        var req = PrezentServiceInterval()
        req.weekday = 0
        req.hour_24 = 9
        req.minute = 45
        req.enabled = 1
        _ = withUnsafeMutablePointer(to: &req.name) { ptr in
            ptr.withMemoryRebound(to: CChar.self, capacity: 128) { strncpy($0, "Sunday Pre-Service Countdown", 127) }
        }
        _ = withUnsafeMutablePointer(to: &req.action_kind) { ptr in
            ptr.withMemoryRebound(to: CChar.self, capacity: 32) { strncpy($0, "timer_start", 31) }
        }
        _ = withUnsafeMutablePointer(to: &req.target_id) { ptr in
            ptr.withMemoryRebound(to: CChar.self, capacity: 64) { strncpy($0, "timer_countdown", 63) }
        }

        var savedIdBuf = [CChar](repeating: 0, count: 64)
        XCTAssertEqual(prezent_save_service_interval(core, &req, &savedIdBuf, savedIdBuf.count), PREZENT_OK)
        let savedId = String(cString: savedIdBuf)
        XCTAssertFalse(savedId.isEmpty)

        var listed = [PrezentServiceInterval](repeating: PrezentServiceInterval(), count: 16)
        let listedCount = prezent_list_service_intervals(core, &listed, 16)
        XCTAssertEqual(listedCount, 1)
        XCTAssertEqual(listed[0].hour_24, 9)
        XCTAssertEqual(listed[0].minute, 45)

        XCTAssertEqual(prezent_delete_service_interval(core, savedId), PREZENT_OK)
        XCTAssertEqual(prezent_list_service_intervals(core, &listed, 16), 0)

        // 6. ATEM config defaults & disconnect safety
        var atem = PrezentAtemConfig()
        XCTAssertEqual(prezent_atem_get_config(core, &atem), PREZENT_OK)
        XCTAssertEqual(atem.connected, 0)
        XCTAssertEqual(prezent_atem_disconnect(core), PREZENT_OK)
    }
}
