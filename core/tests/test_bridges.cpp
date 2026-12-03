// Reliability regressions for the optional bridges: MIDI, native plugins, text layout, captions,
// scripture search, edge blend, and the DeckLink / NDI loaders.
//
// SAFETY: nothing here opens an OS MIDI port or creates a PrezentEngine (which would publish
// CoreMIDI endpoints). MidiEngine is driven directly through its byte-level entry points.
#include "prezent/prezent_c.h"

#include "audio/worship_pad_synth.hpp"
#include "broadcast/decklink_engine.hpp"
#include "broadcast/ndi_dynamic.hpp"
#include "db/database.hpp"
#include "io/midi_engine.hpp"
#include "layout/text_layout.hpp"
#include "network/osc_dmx.hpp"
#include "plugins/plugin_host.hpp"
#include "production/captions_i18n.hpp"
#include "production/edge_blend.hpp"
#include "scripture/reference_parser.hpp"
#include "scripture/scripture_search.hpp"
#include "test_support.hpp"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <future>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <arpa/inet.h>
#include <dlfcn.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#else
#include <winsock2.h>
#include <ws2tcpip.h>
#endif

namespace {

using Clock = std::chrono::steady_clock;

double ms_since(Clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
}

// Runs fn on a helper thread; a hang fails the suite instead of stalling ctest until its timeout.
template <typename Fn>
void must_finish(const char* what, Fn fn, std::chrono::seconds limit = std::chrono::seconds(20)) {
    auto done = std::make_shared<std::promise<void>>();
    auto fut = done->get_future();
    std::thread([done, fn]() mutable {
        fn();
        done->set_value();
    }).detach();
    if (fut.wait_for(limit) != std::future_status::ready) {
        std::cerr << "[FAIL] hang: " << what << " did not finish within " << limit.count() << " s\n";
        std::_Exit(1);
    }
}

bool is_utf8_continuation(char c) {
    return (static_cast<unsigned char>(c) & 0xC0) == 0x80;
}

// ---------------------------------------------------------------------------------------------
// MIDI
// ---------------------------------------------------------------------------------------------

void test_midi_packet_walker() {
    prezent::io::MidiEngine midi; // start_os_ports() is never called
    std::vector<std::string> actions;
    midi.set_action_callback([&](const prezent::io::MidiActionCommand& c) { actions.push_back(c.action_id); });

    // A maximum-size packet that ends in a truncated Note On: a 16-bit offset wrapped to 0 here
    // and the CoreMIDI thread never returned.
    must_finish("65535-byte MIDI packet", [&midi] {
        std::vector<uint8_t> big(65535, 0x10);
        big[65533] = 0x90;
        big[65534] = 0x10;
        EXPECT_EQ(midi.process_incoming_buffer(big.data(), big.size()), static_cast<size_t>(0));
    });
    EXPECT_TRUE(actions.empty());

    // A maximum-size packet of nothing but valid messages is walked exactly once.
    must_finish("65535-byte packet of Note Ons", [&midi] {
        std::vector<uint8_t> full(65535);
        for (size_t i = 0; i < full.size(); ++i) full[i] = (i % 3 == 0) ? 0x9F : (i % 3 == 1 ? 120 : 100); // unmapped note
        EXPECT_EQ(midi.process_incoming_buffer(full.data(), full.size()), static_cast<size_t>(0));
    });

    const uint8_t two[] = {0x90, 16, 100, 0x90, 17, 100};
    EXPECT_EQ(midi.process_incoming_buffer(two, sizeof(two)), static_cast<size_t>(2));
    EXPECT_EQ(actions.size(), static_cast<size_t>(2));
    if (actions.size() == 2) {
        EXPECT_EQ(actions[0], "next_slide");
        EXPECT_EQ(actions[1], "prev_slide");
    }
    actions.clear();

    // SysEx, real-time and system-common bytes around a message are skipped, not misparsed.
    const uint8_t mixed[] = {0xF0, 0x7E, 0x10, 0x20, 0xF7, 0xF8, 0x90, 16, 100, 0xFE, 0xF2, 0x01, 0x02};
    EXPECT_EQ(midi.process_incoming_buffer(mixed, sizeof(mixed)), static_cast<size_t>(1));

    // A status byte where a data byte belongs drops that message and resynchronises on it.
    const uint8_t resync1[] = {0x90, 0x90, 16, 100};
    EXPECT_EQ(midi.process_incoming_buffer(resync1, sizeof(resync1)), static_cast<size_t>(1));
    const uint8_t resync2[] = {0x90, 16, 0xF8, 0x90, 17, 100};
    EXPECT_EQ(midi.process_incoming_buffer(resync2, sizeof(resync2)), static_cast<size_t>(1));
    EXPECT_EQ(actions.size(), static_cast<size_t>(3));
    if (actions.size() == 3) EXPECT_EQ(actions[2], "prev_slide");

    // Truncated tails and degenerate buffers.
    const uint8_t cut2[] = {0x90, 16};
    const uint8_t cut1[] = {0xC0};
    EXPECT_EQ(midi.process_incoming_buffer(cut2, sizeof(cut2)), static_cast<size_t>(0));
    EXPECT_EQ(midi.process_incoming_buffer(cut1, sizeof(cut1)), static_cast<size_t>(0));
    EXPECT_EQ(midi.process_incoming_buffer(nullptr, 16), static_cast<size_t>(0));
    EXPECT_EQ(midi.process_incoming_buffer(two, 0), static_cast<size_t>(0));

    // Two-byte Program Change followed by a Note On keeps the stream aligned.
    const uint8_t pc[] = {0xC5, 3, 0x90, 16, 100};
    EXPECT_EQ(midi.process_incoming_buffer(pc, sizeof(pc)), static_cast<size_t>(1));

    // The byte-level entry point (C ABI, winmm callback) rejects 8-bit "data" bytes.
    EXPECT_TRUE(!midi.process_incoming_bytes(0x90, 200, 100));
    EXPECT_TRUE(!midi.process_incoming_bytes(0x90, 16, 200));
    EXPECT_TRUE(!midi.process_incoming_bytes(0x10, 16, 100));
    EXPECT_TRUE(midi.process_incoming_bytes(0x90, 16, 100));

    // Learn mode must never bind an out-of-range note.
    midi.arm_midi_learn("toggle_logo");
    EXPECT_TRUE(!midi.process_incoming_bytes(0xB0, 0xF8, 1));
    EXPECT_EQ(midi.armed_learn_action(), "toggle_logo");
    EXPECT_TRUE(midi.process_incoming_bytes(0xB0, 64, 1));
    EXPECT_EQ(midi.armed_learn_action(), "");
}

void test_midi_fuzz() {
    prezent::io::MidiEngine midi;
    std::atomic<uint64_t> dispatched{0};
    midi.set_action_callback([&](const prezent::io::MidiActionCommand&) { ++dispatched; });

    must_finish("MIDI fuzz", [&midi] {
        uint64_t state = 0x9E3779B97F4A7C15ull;
        auto next = [&state]() {
            state ^= state << 13;
            state ^= state >> 7;
            state ^= state << 17;
            return state;
        };
        std::vector<uint8_t> buf;
        for (int iter = 0; iter < 20000; ++iter) {
            const size_t len = (iter % 997 == 0) ? 65535 : static_cast<size_t>(next() % 96);
            buf.resize(len);
            for (auto& b : buf) {
                const uint64_t r = next();
                // Bias towards status bytes and mapped notes so real dispatches happen.
                b = (r & 3) == 0 ? static_cast<uint8_t>(0x80 | (r >> 8)) : static_cast<uint8_t>((r >> 8) & 0x1F);
            }
            const size_t handled = midi.process_incoming_buffer(buf.data(), buf.size());
            EXPECT_TRUE(handled <= len / 3);
            midi.process_incoming_bytes(static_cast<uint8_t>(next()), static_cast<uint8_t>(next()), static_cast<uint8_t>(next()));
        }
    }, std::chrono::seconds(120));

    EXPECT_TRUE(dispatched.load() > 0);
    EXPECT_TRUE(midi.recent_log(100000).size() <= 64);
    for (const auto& m : midi.list_mappings()) {
        EXPECT_TRUE(m.note_or_cc >= 0 && m.note_or_cc <= 127);
    }
}

// A throwing action callback must not unwind into the OS MIDI thread.
void test_midi_callback_exception_is_contained() {
    prezent::io::MidiEngine midi;
    midi.set_action_callback([](const prezent::io::MidiActionCommand&) { throw std::runtime_error("boom"); });
    EXPECT_TRUE(midi.process_incoming_bytes(0x90, 16, 100));
}

// ---------------------------------------------------------------------------------------------
// Plugins
// ---------------------------------------------------------------------------------------------

struct HostState {
    std::atomic<int> captions{0};
};

PrezentPluginHostApi make_host_api(HostState* state) {
    PrezentPluginHostApi api{};
    api.api_version = PREZENT_PLUGIN_API_VERSION;
    api.host_context = state;
    api.log_info = [](void*, const char*, const char*) {};
    api.trigger_macro = [](void*, const char*) -> int32_t { return 0; };
    api.push_live_caption = [](void* ctx, const char*, uint8_t) -> int32_t {
        ++static_cast<HostState*>(ctx)->captions;
        return 0;
    };
    return api;
}

PrezentPluginEvent slide_event(const char* text) {
    PrezentPluginEvent ev{};
    ev.kind = PREZENT_PLUGIN_EVENT_SLIDE_CHANGED;
    ev.primary_text = text;
    ev.secondary_text = "item";
    return ev;
}

std::string faulty_plugin_path() {
    // Built next to the sample plugin (examples/sample_plugin/CMakeLists.txt).
    std::string path = PREZENT_SAMPLE_PLUGIN_PATH;
    const std::string from = "prezent_sample_plugin";
    const size_t pos = path.rfind(from);
    if (pos == std::string::npos) return {};
    path.replace(pos, from.size(), "prezent_test_faulty_plugin");
    return path;
}

void set_plugin_mode(const char* mode) {
#ifdef _WIN32
    _putenv_s("PREZENT_TEST_PLUGIN_MODE", mode);
#else
    setenv("PREZENT_TEST_PLUGIN_MODE", mode, 1);
#endif
}

#ifndef _WIN32
int32_t fixture_counter(const char* symbol) {
    void* h = dlopen(faulty_plugin_path().c_str(), RTLD_NOLOAD | RTLD_LAZY);
    if (!h) return -1;
    auto fn = reinterpret_cast<int32_t (*)(void)>(dlsym(h, symbol));
    return fn ? fn() : -1;
}
#endif

void test_plugin_duplicate_load_and_no_unload() {
    HostState state;
    const PrezentPluginHostApi api = make_host_api(&state);
    {
        prezent::plugins::PluginHost host;
        EXPECT_TRUE(host.load_plugin(PREZENT_SAMPLE_PLUGIN_PATH, api));
        // Same library again: rejected, still exactly one entry and one delivery per event.
        EXPECT_TRUE(!host.load_plugin(PREZENT_SAMPLE_PLUGIN_PATH, api));
        EXPECT_EQ(host.plugin_count(), 1);
        EXPECT_TRUE(!host.load_plugin("", api));
        EXPECT_TRUE(!host.load_plugin("/nonexistent/prezent_plugin.dylib", api));

        const PrezentPluginEvent ev = slide_event("Amazing grace\nhow sweet the sound");
        host.dispatch_event(ev);
        EXPECT_EQ(state.captions.load(), 1);
        const auto list = host.list_plugins();
        EXPECT_EQ(list.size(), static_cast<size_t>(1));
        if (!list.empty()) {
            EXPECT_EQ(list[0].events_received, 1u);
            EXPECT_TRUE(!list[0].disabled);
        }

        host.unload_all();
        EXPECT_EQ(host.plugin_count(), 0);
#ifndef _WIN32
        // The image must still be mapped after shutdown: a plugin thread (or an event still in
        // flight on another thread) may be executing its code. RTLD_NOLOAD only succeeds for an
        // image that is currently loaded.
        void* still = dlopen(PREZENT_SAMPLE_PLUGIN_PATH, RTLD_NOLOAD | RTLD_LAZY);
        EXPECT_TRUE(still != nullptr);
        if (still) {
            auto on_event = reinterpret_cast<PrezentPluginOnEventFn>(dlsym(still, "prezent_plugin_on_event"));
            EXPECT_TRUE(on_event != nullptr);
            if (on_event) on_event(&ev); // late event after shutdown: valid code, ignored by the plugin
        }
        EXPECT_EQ(state.captions.load(), 1);
#endif
        // Loading again after a shutdown works (init runs again on the same image).
        EXPECT_TRUE(host.load_plugin(PREZENT_SAMPLE_PLUGIN_PATH, api));
        host.dispatch_event(ev);
        EXPECT_EQ(state.captions.load(), 2);
    }
}

void test_plugin_descriptor_validation_and_fault_isolation() {
    const std::string faulty = faulty_plugin_path();
    std::error_code ec;
    EXPECT_TRUE(!faulty.empty() && std::filesystem::exists(faulty, ec));
    if (faulty.empty() || !std::filesystem::exists(faulty, ec)) return;

    HostState state;
    const PrezentPluginHostApi api = make_host_api(&state);
    prezent::plugins::PluginHost host;

    for (const char* mode : {"long_id", "null_name", "bad_version", "init_fail", "init_throw"}) {
        set_plugin_mode(mode);
        EXPECT_TRUE(!host.load_plugin(faulty, api));
    }
    EXPECT_EQ(host.plugin_count(), 0);

    set_plugin_mode("");
    EXPECT_TRUE(host.load_plugin(faulty, api));
    EXPECT_TRUE(host.load_plugin(PREZENT_SAMPLE_PLUGIN_PATH, api));
    EXPECT_EQ(host.plugin_count(), 2);

    auto faulty_info = [&host]() {
        for (const auto& p : host.list_plugins()) {
            if (p.id == "org.prezent.test.faulty") return p;
        }
        return prezent::plugins::LoadedPluginInfo{};
    };

    host.dispatch_event(slide_event("ok"));
    EXPECT_EQ(faulty_info().events_received, 1u);
    EXPECT_TRUE(!faulty_info().disabled);
    EXPECT_EQ(state.captions.load(), 1);

    // The plugin throws out of on_event: contained, and the plugin is disabled from then on.
    host.dispatch_event(slide_event("throw"));
    EXPECT_TRUE(faulty_info().disabled);
    EXPECT_EQ(faulty_info().failures, 1u);
    EXPECT_EQ(faulty_info().events_received, 2u);
    EXPECT_EQ(state.captions.load(), 2); // the healthy plugin after it still got the event

#ifndef _WIN32
    const int32_t events_before = fixture_counter("prezent_test_plugin_events");
#endif
    host.dispatch_event(slide_event("ok"));
    host.dispatch_event(slide_event("throw"));
    EXPECT_EQ(faulty_info().events_received, 2u); // skipped
    EXPECT_EQ(faulty_info().failures, 1u);
    EXPECT_EQ(state.captions.load(), 4);
    EXPECT_EQ(host.plugin_count(), 2); // still listed, flagged
#ifndef _WIN32
    EXPECT_EQ(fixture_counter("prezent_test_plugin_events"), events_before);
    const int32_t shutdowns_before = fixture_counter("prezent_test_plugin_shutdowns");
#endif

    // A throwing shutdown hook must not escape engine teardown.
    set_plugin_mode("shutdown_throw");
    host.unload_all();
    set_plugin_mode("");
    EXPECT_EQ(host.plugin_count(), 0);
#ifndef _WIN32
    EXPECT_EQ(fixture_counter("prezent_test_plugin_shutdowns"), shutdowns_before + 1);
#endif
}

// Events from two threads (UI + MIDI) while a third loads and lists plugins.
void test_plugin_concurrent_dispatch_and_load() {
    HostState state;
    const PrezentPluginHostApi api = make_host_api(&state);
    prezent::plugins::PluginHost host;
    EXPECT_TRUE(host.load_plugin(PREZENT_SAMPLE_PLUGIN_PATH, api));
    const std::string faulty = faulty_plugin_path();
    set_plugin_mode("");

    must_finish("concurrent plugin dispatch", [&] {
        constexpr int kEvents = 2000;
        auto pump = [&host] {
            const PrezentPluginEvent ev = slide_event("line");
            for (int i = 0; i < kEvents; ++i) host.dispatch_event(ev);
        };
        std::thread ui(pump);
        std::thread midi(pump);
        for (int i = 0; i < 200; ++i) {
            host.load_plugin(faulty, api);
            host.load_plugin(PREZENT_SAMPLE_PLUGIN_PATH, api);
            (void)host.list_plugins();
        }
        ui.join();
        midi.join();
        EXPECT_EQ(state.captions.load(), 2 * kEvents);
    }, std::chrono::seconds(120));
    EXPECT_TRUE(host.plugin_count() >= 1 && host.plugin_count() <= 2);
}

// ---------------------------------------------------------------------------------------------
// Text layout
// ---------------------------------------------------------------------------------------------

void test_layout_hostile_styles_and_sizes() {
    prezent::layout::DeterministicTextRenderer r;

    // Zero and absurd canvases: no allocation, no crash, self-consistent result.
    prezent::layout::SlideRenderStyle st;
    st.width = 0;
    st.height = 1080;
    EXPECT_TRUE(r.render_slide("text", "", st).rgba.empty());
    must_finish("oversized canvas", [&r] {
        prezent::layout::SlideRenderStyle huge;
        huge.width = 4000000000u;
        huge.height = 4000000000u;
        const auto bmp = r.render_slide("text", "ref", huge);
        EXPECT_TRUE(bmp.rgba.empty());
        EXPECT_EQ(bmp.width, 0u);
        huge.width = 100000;
        huge.height = 64;
        EXPECT_TRUE(r.render_slide("text", "ref", huge).rgba.empty());
        PrezentRenderSnapshot snap{};
        EXPECT_TRUE(r.render_styled_overlay(snap, 4000000000u, 4000000000u).rgba.empty());
        EXPECT_TRUE(r.render_styled_overlay(snap, 0, 0).rgba.empty());
    });

    if (!r.is_available()) {
        std::cout << "(no system font / HarfBuzz: glyph tests skipped)\n";
        return;
    }

    // The auto-fit loop used to step below the minimum and go negative with a tiny minimum
    // (FreeType then rendered at 65535 px: seconds of work and > 1 GB).
    must_finish("auto-fit undershoot", [&r] {
        prezent::layout::SlideRenderStyle s;
        s.width = 64;
        s.height = 64;
        s.base_font_size = 10.5f;
        s.min_font_size = 1.0f;
        s.margin_y_ratio = 0.6f; // can never fit: the loop runs to the bottom
        const auto bmp = r.render_slide("l.i-1", "", s);
        EXPECT_TRUE(bmp.final_font_size >= 1.0f);
        EXPECT_TRUE(bmp.final_font_size <= 10.5f);
        EXPECT_EQ(bmp.rgba.size(), static_cast<size_t>(64 * 64 * 4));

        // Never below the requested minimum.
        s.margin_y_ratio = 0.12f;
        s.base_font_size = 30.0f;
        s.min_font_size = 28.0f;
        std::string long_text;
        for (int i = 0; i < 200; ++i) long_text += "grace upon grace ";
        EXPECT_TRUE(r.render_slide(long_text, "", s).final_font_size >= 28.0f);
    });

    // NaN / inf / negative / gigantic style values.
    must_finish("hostile style values", [&r] {
        const float nan = std::numeric_limits<float>::quiet_NaN();
        const float inf = std::numeric_limits<float>::infinity();
        const float values[] = {nan, inf, -inf, -1.0f, 0.0f, 1e-30f, 1e30f, 65536.0f};
        for (float base : values) {
            for (float other : values) {
                prezent::layout::SlideRenderStyle s;
                s.width = 96;
                s.height = 54;
                s.base_font_size = base;
                s.min_font_size = other;
                s.margin_x_ratio = other;
                s.margin_y_ratio = base;
                s.line_spacing_ratio = other;
                const auto bmp = r.render_slide("Holy, holy, holy", "Rev 4:8", s);
                EXPECT_EQ(bmp.rgba.size(), static_cast<size_t>(96 * 54 * 4));
                EXPECT_TRUE(std::isfinite(bmp.final_font_size));
                EXPECT_TRUE(bmp.final_font_size >= 1.0f && bmp.final_font_size <= 1024.0f);
            }
        }
    }, std::chrono::seconds(120));

    // Pathological text: far more than a slide can show, zero-width tokens, invalid UTF-8.
    must_finish("pathological text", [&r] {
        prezent::layout::SlideRenderStyle s;
        s.width = 320;
        s.height = 180;
        std::string zero_width;
        for (int i = 0; i < 20000; ++i) zero_width += "\xE2\x80\x8B ";
        r.render_slide(zero_width, "", s);
        r.render_slide(std::string(300000, 'W'), std::string(300000, 'i'), s);
        std::string multibyte;
        for (int i = 0; i < 20000; ++i) multibyte += "\xE4\xB8\xAD";
        r.render_slide(multibyte, multibyte, s);
        r.render_slide("\xFF\xFE\xC0\x80\xF8 broken \xE4\xB8", "\x80\x80", s);
    }, std::chrono::seconds(120));
}

// Fonts with embedded 1-bit strikes return mono bitmaps (pitch = (width + 7) / 8); blending them
// as 8-bit coverage read past the glyph buffer.
void test_layout_embedded_bitmap_font() {
    const char* kFont = "/System/Library/Fonts/Supplemental/NISC18030.ttf";
    std::error_code ec;
    if (!std::filesystem::exists(kFont, ec)) {
        std::cout << "(no font with embedded bitmap strikes on this system: skipped)\n";
        return;
    }
    prezent::layout::DeterministicTextRenderer r;
    prezent::layout::SlideRenderStyle st;
    st.width = 640;
    st.height = 360;
    st.font_path = kFont;
    for (float px : {16.0f, 12.0f, 10.0f, 24.0f, 32.0f, 20.0f, 14.0f}) {
        st.base_font_size = px;
        st.min_font_size = px;
        const auto bmp = r.render_slide("Hello \xE4\xB8\xAD\xE6\x96\x87 World 1234", "", st);
        EXPECT_EQ(bmp.rgba.size(), static_cast<size_t>(640 * 360 * 4));
    }
    // A font file that is not a font keeps the previous face.
    st.font_path = PREZENT_SAMPLE_PLUGIN_PATH;
    EXPECT_EQ(r.render_slide("still renders", "", st).rgba.size(), static_cast<size_t>(640 * 360 * 4));
}

// The overlay renderer takes a caller-supplied C struct: unterminated text fields must not be
// read past their own storage.
void test_layout_unterminated_snapshot_fields() {
    prezent::layout::DeterministicTextRenderer r;
    for (PrezentThemeLayoutStyle style : {PREZENT_THEME_LOWER_THIRD, static_cast<PrezentThemeLayoutStyle>(0)}) {
        auto snap = std::make_unique<PrezentRenderSnapshot>();
        std::memset(static_cast<void*>(snap.get()), 'A', sizeof(*snap)); // no NUL anywhere
        snap->is_blackout = false;
        snap->is_logo_active = false;
        snap->mask_enabled = true;
        snap->transparent_background = false;
        snap->theme_style = style;
        snap->active_layers_mask = PREZENT_LAYER_ALL;
        must_finish("unterminated snapshot", [&r, &snap] {
            EXPECT_EQ(r.render_styled_overlay(*snap, 320, 180).rgba.size(), static_cast<size_t>(320 * 180 * 4));
        });
    }
}

// ---------------------------------------------------------------------------------------------
// Captions
// ---------------------------------------------------------------------------------------------

void test_caption_buffer_is_bounded() {
    prezent::production::LiveCaptionBuffer buf;
    must_finish("caption flood", [&buf] {
        // One unbroken megabyte, then megabytes of prose: both stored and re-wrapped per frame before.
        buf.push(std::string(1 << 20, 'a'), true);
        // A word longer than the line is cut to the two-line window like any other text.
        EXPECT_EQ(buf.formatted_two_line_window(), std::string(48, 'a') + "\n" + std::string(16, 'a'));
        std::string prose;
        while (prose.size() < (4u << 20)) prose += "and the word became flesh ";
        prose += "THE END";
        buf.push(prose, false);
        const auto t0 = Clock::now();
        std::string window;
        for (int i = 0; i < 2000; ++i) window = buf.formatted_two_line_window();
        EXPECT_TRUE(ms_since(t0) < 5000.0);
        EXPECT_TRUE(window.size() <= 200);
        // The newest words are the ones kept.
        EXPECT_TRUE(window.size() >= 7 && window.compare(window.size() - 7, 7, "THE END") == 0);
    });

    // Truncation never starts in the middle of a UTF-8 sequence.
    for (size_t pad = 0; pad < 4; ++pad) {
        prezent::production::LiveCaptionBuffer b;
        std::string text(pad, 'x');
        for (int i = 0; i < 2000; ++i) text += "\xE4\xB8\xAD";
        b.push(text, true);
        const std::string w = b.formatted_two_line_window();
        EXPECT_TRUE(!w.empty() && !is_utf8_continuation(w.front()));
        // Unbroken CJK is hard-wrapped too, and no line starts or ends inside a character.
        const size_t nl = w.find('\n');
        EXPECT_TRUE(nl != std::string::npos && nl <= 48 && w.size() - nl - 1 <= 48);
        if (nl != std::string::npos && nl + 1 < w.size()) {
            EXPECT_TRUE(nl % 3 == 0 || pad != 0);
            EXPECT_TRUE(!is_utf8_continuation(w[nl + 1]));
            EXPECT_TRUE((w.size() - nl - 1) % 3 == 0);
        }
    }

    prezent::production::LiveCaptionBuffer compact_buf;
    compact_buf.push("  hello world  ", true);
    compact_buf.push("again", false);
    EXPECT_EQ(compact_buf.formatted_two_line_window(), "hello world again");
    compact_buf.push("   ", true); // whitespace-only updates are ignored
    EXPECT_EQ(compact_buf.formatted_two_line_window(), "hello world again");
    compact_buf.clear();
    EXPECT_EQ(compact_buf.formatted_two_line_window(), "");
}

// ---------------------------------------------------------------------------------------------
// Scripture reference parsing and search
// ---------------------------------------------------------------------------------------------

void test_scripture_inputs_are_bounded() {
    using namespace prezent::scripture;

    EXPECT_EQ(damerau_levenshtein("jonh", "john"), 1);
    EXPECT_EQ(damerau_levenshtein("kitten", "sitting"), 3);
    EXPECT_EQ(damerau_levenshtein("", "abc"), 3);
    EXPECT_EQ(damerau_levenshtein("philipians", "philippians"), 1);
    const std::string a64(64, 'a');
    std::string b64 = a64;
    b64[10] = 'b';
    EXPECT_EQ(damerau_levenshtein(a64, b64), 1); // exact up to the cap

    // Normal behaviour is unchanged.
    auto ref = parse_reference("jonh 3 16");
    EXPECT_TRUE(ref.has_value());
    if (ref) {
        EXPECT_EQ(ref->book_num, 43);
        EXPECT_EQ(ref->chapter, 3);
        EXPECT_EQ(ref->verse_start, 16);
    }
    EXPECT_TRUE(parse_reference("1cor13:4").has_value());
    EXPECT_TRUE(!fuzzy_match_books("philipians").empty());

    for (size_t kb : {1, 64, 256}) {
        std::string blob(kb * 1024, 'a');
        for (size_t i = 0; i < blob.size(); ++i) blob[i] = static_cast<char>('a' + (i * 7 % 26));
        std::string prose;
        while (prose.size() < kb * 1024) prose += "for god so loved the world that he gave his only son ";

        must_finish("scripture parsing of a pasted blob", [&] {
            const auto t0 = Clock::now();
            // O(n*m) edit distance on a pasted blob used to allocate and fill megabytes per call.
            EXPECT_TRUE(damerau_levenshtein(blob, blob + "x") > 2);
            EXPECT_TRUE(!parse_reference(blob + " 3").has_value());
            EXPECT_TRUE(!parse_reference(prose + " john 3:16").has_value());
            EXPECT_TRUE(fuzzy_match_books(blob).empty());
            EXPECT_TRUE(fuzzy_match_books(prose).empty());
            EXPECT_TRUE(ms_since(t0) < 2000.0);
        });
    }

    // Search against a real (empty) database: bounded work and no split UTF-8 sequence.
    namespace fs = std::filesystem;
    std::error_code ec;
#ifdef _WIN32
    const std::string unique = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
#else
    const std::string unique = std::to_string(getpid());
#endif
    const fs::path db_path = fs::temp_directory_path(ec) / ("prezent_test_bridges_" + unique + ".db");
    fs::remove(db_path, ec);
    {
        prezent::db::Database db;
        EXPECT_TRUE(db.open(db_path.string()));
        if (db.is_open()) {
            must_finish("scripture suggestions for pasted blobs", [&db] {
                for (size_t kb : {1, 64, 256}) {
                    std::string blob(kb * 1024, 'q');
                    std::string prose;
                    while (prose.size() < kb * 1024) prose += "for god so loved the world that he gave his only son ";
                    std::string multibyte = "john ";
                    while (multibyte.size() < kb * 1024) multibyte += "\xE4\xB8\xAD\xC3\xA9 ";
                    const auto t0 = Clock::now();
                    (void)suggest_scripture(db, "BSB", blob + " 3", 14);
                    (void)suggest_scripture(db, "BSB", prose, 14);
                    (void)suggest_scripture(db, "BSB", multibyte, 14);
                    (void)suggest_scripture(db, std::string(kb * 1024, 'Z'), "john 3:16", 14);
                    EXPECT_TRUE(ms_since(t0) < 3000.0);
                }
                EXPECT_TRUE(suggest_scripture(db, "BSB", "john 3:16", 0).empty());
                EXPECT_TRUE(!suggest_scripture(db, "BSB", "john 3:16", 14).empty());
                EXPECT_TRUE(!suggest_scripture(db, "BSB", "jonh", 14).empty());
            }, std::chrono::seconds(120));
        }
    }
    fs::remove(db_path, ec);
    fs::remove(db_path.string() + "-wal", ec);
    fs::remove(db_path.string() + "-shm", ec);
}

// ---------------------------------------------------------------------------------------------
// Edge blend / warp math
// ---------------------------------------------------------------------------------------------

PrezentScreenWarpConfig identity_warp() {
    PrezentScreenWarpConfig c{};
    c.tr_x = 1.0f;
    c.br_x = 1.0f;
    c.br_y = 1.0f;
    c.bl_y = 1.0f;
    c.blend_gamma = 2.2f;
    c.led_crop_w = 1.0f;
    c.led_crop_h = 1.0f;
    return c;
}

void test_edge_blend_hostile_numbers() {
    using namespace prezent::production;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();

    // One NaN blend width used to black out the whole frame (alpha 0 everywhere).
    PrezentScreenWarpConfig c = identity_warp();
    c.blend_left = nan;
    EXPECT_TRUE(compute_edge_blend_alpha(0.5f, 0.5f, c) > 0.99f);
    c.blend_left = inf;
    EXPECT_TRUE(compute_edge_blend_alpha(0.5f, 0.5f, c) > 0.99f);
    c.blend_left = -0.25f; // negative overlap = no blend
    EXPECT_TRUE(compute_edge_blend_alpha(0.0f, 0.5f, c) > 0.99f);

    // Ordinary behaviour is unchanged.
    c = identity_warp();
    c.blend_left = 0.2f;
    EXPECT_TRUE(compute_edge_blend_alpha(0.0f, 0.5f, c) < 0.01f);
    EXPECT_TRUE(compute_edge_blend_alpha(0.5f, 0.5f, c) > 0.99f);
    float x = 0.0f, y = 0.0f;
    map_corner_pin_position(1.0f, 1.0f, c, x, y);
    EXPECT_TRUE(std::fabs(x - 1.0f) < 1e-5f && std::fabs(y - 1.0f) < 1e-5f);
    c.led_crop_x = 0.5f;
    c.led_crop_w = 0.5f;
    map_led_crop_uv(0.5f, 0.5f, c, x, y);
    EXPECT_TRUE(std::fabs(x - 0.75f) < 1e-5f && std::fabs(y - 0.5f) < 1e-5f);

    // Every field and both coordinates set to every hostile value: always finite, always in range.
    const float hostile[] = {nan, inf, -inf, -1.0f, 0.0f, 1e-38f, 1e38f, -1e38f, 0.5f};
    for (float h : hostile) {
        for (float uv : hostile) {
            PrezentScreenWarpConfig bad{};
            float* fields[] = {&bad.tl_x, &bad.tl_y, &bad.tr_x, &bad.tr_y, &bad.br_x, &bad.br_y, &bad.bl_x, &bad.bl_y,
                               &bad.blend_left, &bad.blend_right, &bad.blend_top, &bad.blend_bottom, &bad.blend_gamma,
                               &bad.black_level_lift, &bad.led_crop_x, &bad.led_crop_y, &bad.led_crop_w, &bad.led_crop_h};
            for (float* f : fields) *f = h;
            const float alpha = compute_edge_blend_alpha(uv, h, bad);
            EXPECT_TRUE(std::isfinite(alpha) && alpha >= 0.0f && alpha <= 1.0f);
            float ox = nan, oy = nan;
            map_corner_pin_position(uv, h, bad, ox, oy);
            EXPECT_TRUE(std::isfinite(ox) && std::isfinite(oy));
            float ou = nan, ov = nan;
            map_led_crop_uv(uv, h, bad, ou, ov);
            EXPECT_TRUE(ou >= 0.0f && ou <= 1.0f && ov >= 0.0f && ov <= 1.0f);
        }
    }
}

// ---------------------------------------------------------------------------------------------
// DeckLink / NDI loaders (no hardware or vendor runtime is assumed; the COM / NDI call paths are
// exercised against mock libraries outside ctest)
// ---------------------------------------------------------------------------------------------

void test_broadcast_bridges_without_runtime() {
    prezent::broadcast::DeckLinkEngine decklink;
    const bool has_decklink = decklink.probe();
    EXPECT_EQ(decklink.is_runtime_available(), has_decklink);
    must_finish("repeated DeckLink probes", [&decklink] {
        const auto t0 = Clock::now();
        for (int i = 0; i < 100000; ++i) decklink.probe(); // render-sync path: must stay cached
        EXPECT_TRUE(ms_since(t0) < 5000.0);
    });
    if (!has_decklink) {
        EXPECT_TRUE(decklink.list_devices().empty());
        EXPECT_TRUE(decklink.library_path().empty());
        EXPECT_TRUE(!decklink.probe(true));
    }

    // Frame sizes that would need gigabytes of key / fill scratch are refused.
    std::vector<uint8_t> fill, key;
    const uint8_t px[4] = {10, 20, 30, 128};
    EXPECT_TRUE(!prezent::broadcast::DeckLinkEngine::split_alpha_to_fill_and_key(px, 100000, 100000, true, fill, key));
    EXPECT_TRUE(!prezent::broadcast::DeckLinkEngine::split_alpha_to_fill_and_key(px, 0, 1, true, fill, key));
    EXPECT_TRUE(!prezent::broadcast::DeckLinkEngine::split_alpha_to_fill_and_key(nullptr, 1, 1, true, fill, key));
    EXPECT_TRUE(prezent::broadcast::DeckLinkEngine::split_alpha_to_fill_and_key(px, 1, 1, true, fill, key));
    EXPECT_EQ(key.size(), static_cast<size_t>(4));
    prezent::broadcast::DeckLinkOutputConfig cfg;
    cfg.enabled = true;
    decklink.set_config(cfg);
    EXPECT_TRUE(!decklink.submit_rgba_frame(px, 4000000000u, 4000000000u));
    EXPECT_TRUE(decklink.submit_rgba_frame(px, 1, 1));

    prezent::broadcast::NdiDynamicBridge ndi;
    if (!ndi.probe()) {
        EXPECT_TRUE(!ndi.is_runtime_available());
        EXPECT_TRUE(!ndi.start_sender("Prezent Test"));
        EXPECT_TRUE(!ndi.is_sender_active());
        EXPECT_TRUE(!ndi.send_rgba_frame(px, 1, 1));
        ndi.stop_sender();
        EXPECT_TRUE(!ndi.probe(true));
    }
}

void test_osc_artnet_and_midi_stage_only() {
    // OSC 1.0 packet validation: addresses must start with '/', no NULs, finite floats.
    EXPECT_TRUE(prezent::network::encode_osc_packet("", int32_t{1}).empty());
    EXPECT_TRUE(prezent::network::encode_osc_packet("no/leading/slash", int32_t{1}).empty());
    EXPECT_TRUE(prezent::network::encode_osc_packet("/bad", std::numeric_limits<float>::quiet_NaN()).empty());
    EXPECT_TRUE(prezent::network::encode_osc_packet("/bad", std::numeric_limits<float>::infinity()).empty());
    EXPECT_TRUE(prezent::network::encode_osc_packet("/ok", std::string_view("a\0b", 3)).empty());
    EXPECT_TRUE(!prezent::network::encode_osc_packet("/ch/01/mix/on", int32_t{1}).empty());
    EXPECT_EQ(prezent_send_osc_int("127.0.0.1", 9000, "missing_slash", 1), PREZENT_ERR_INVALID_ARG);

    // Art-Net 4 validation: universe is 15-bit (0..32767) and channel is 1..512.
    EXPECT_EQ(prezent_send_artnet_dmx_channel("127.0.0.1", 32768, 1, 255), PREZENT_ERR_INVALID_ARG);
    EXPECT_EQ(prezent_send_artnet_dmx_channel("127.0.0.1", 0, 0, 255), PREZENT_ERR_INVALID_ARG);
    EXPECT_EQ(prezent_send_artnet_dmx_channel("127.0.0.1", 0, 513, 255), PREZENT_ERR_INVALID_ARG);
    EXPECT_EQ(prezent_send_artnet_dmx_channel("127.0.0.1", 0, 1, 200), PREZENT_OK);
    EXPECT_EQ(prezent_send_artnet_dmx_channel("127.0.0.1", 0, 2, 128), PREZENT_OK);

    // MIDI Note 28 maps to toggle_stage_only.
    prezent::io::MidiEngine midi;
    std::string fired;
    midi.set_action_callback([&](const prezent::io::MidiActionCommand& c) { fired = c.action_id; });
    EXPECT_TRUE(midi.process_incoming_bytes(0x90, 28, 100));
    EXPECT_EQ(fired, "toggle_stage_only");
}

void test_phaseC_atem_udp_handshake_and_worship_pad_dsp() {
    // 1. Real Blackmagic ATEM 3-way UDP handshake + reliable command + PrgI feedback against mock loopback responder
#ifndef _WIN32
    int srv = socket(AF_INET, SOCK_DGRAM, 0);
    EXPECT_TRUE(srv >= 0);
    sockaddr_in bind_addr{};
    bind_addr.sin_family = AF_INET;
    bind_addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bind_addr.sin_port = htons(0);
    EXPECT_EQ(bind(srv, reinterpret_cast<const sockaddr*>(&bind_addr), sizeof(bind_addr)), 0);
    socklen_t alen = sizeof(bind_addr);
    EXPECT_EQ(getsockname(srv, reinterpret_cast<sockaddr*>(&bind_addr), &alen), 0);
    const uint16_t mock_port = ntohs(bind_addr.sin_port);

    std::atomic<bool> saw_syn{false};
    std::atomic<bool> saw_ack{false};
    std::atomic<bool> saw_cpgi{false};
    std::atomic<int> prog_input_received{0};

    std::thread responder([&]() {
        uint8_t buf[512]{};
        for (int step = 0; step < 6; ++step) {
            pollfd pfd{srv, POLLIN, 0};
            if (poll(&pfd, 1, 800) <= 0) break;
            sockaddr_in peer{};
            socklen_t plen = sizeof(peer);
            const ssize_t n = recvfrom(srv, buf, sizeof(buf), 0, reinterpret_cast<sockaddr*>(&peer), &plen);
            if (n < 12) continue;
            const uint8_t flags = static_cast<uint8_t>(buf[0] & 0xF8u);
            if (flags == 0x10) {
                saw_syn.store(true);
                // Reply with Hello assigning session_id 0x1234
                uint8_t reply[20]{};
                reply[0] = 0x10;
                reply[1] = 20;
                reply[2] = 0x12;
                reply[3] = 0x34;
                reply[12] = 0x02;
                (void)sendto(srv, reply, sizeof(reply), 0, reinterpret_cast<const sockaddr*>(&peer), plen);
            } else if (flags == 0x80) {
                saw_ack.store(true);
            } else if ((flags & 0x08) != 0 && n >= 24) {
                if (std::memcmp(&buf[16], "CPgI", 4) == 0) {
                    saw_cpgi.store(true);
                    const int in_num = (static_cast<int>(buf[22]) << 8) | buf[23];
                    prog_input_received.store(in_num);
                    // Send ACK + PrgI confirmation back
                    uint8_t fb[24]{};
                    fb[0] = 0x08;
                    fb[1] = 24;
                    fb[2] = 0x12;
                    fb[3] = 0x34;
                    fb[11] = 1;
                    fb[12] = 0x00;
                    fb[13] = 0x0C;
                    std::memcpy(&fb[16], "PrgI", 4);
                    fb[22] = buf[22];
                    fb[23] = buf[23];
                    (void)sendto(srv, fb, sizeof(fb), 0, reinterpret_cast<const sockaddr*>(&peer), plen);
                }
            }
        }
    });

    prezent::broadcast::DeckLinkEngine dl;
    prezent::broadcast::AtemSwitcherConfig acfg;
    acfg.enabled = true;
    acfg.ip_address = "127.0.0.1";
    acfg.port = mock_port;
    dl.set_atem_config(acfg);
    EXPECT_TRUE(dl.connect_atem());
    auto live_cfg = dl.atem_config();
    EXPECT_TRUE(live_cfg.connected);
    EXPECT_EQ(live_cfg.session_id, static_cast<uint16_t>(0x1234));
    EXPECT_TRUE(dl.send_atem_command("program", 3));
    live_cfg = dl.atem_config();
    EXPECT_EQ(live_cfg.last_program_input, 3);
    dl.disconnect_atem();
    EXPECT_TRUE(!dl.atem_config().connected);

    responder.join();
    close(srv);
    EXPECT_TRUE(saw_syn.load() && saw_ack.load() && saw_cpgi.load());
    EXPECT_EQ(prog_input_received.load(), 3);
#endif

    // 2. Worship Pad Synthesizer + Key Normalization + Crossfade + Stereo Delay + Multi-Channel Bus Map
    EXPECT_EQ(prezent::audio::WorshipPadSynth::normalize_key_name("gb"), "F#");
    EXPECT_EQ(prezent::audio::WorshipPadSynth::normalize_key_name("d#"), "Eb");
    EXPECT_EQ(prezent::audio::WorshipPadSynth::normalize_key_name("invalid"), "");

    prezent::audio::WorshipPadSynth pad;
    EXPECT_TRUE(pad.start("G", 0.7f, 100, "bus_foh"));
    EXPECT_TRUE(pad.is_audible());
    std::vector<float> pcm(2048 * 2, 0.0f);
    pad.render_interleaved_stereo(pcm.data(), 2048, 48000);
    float max_amp = 0.0f;
    for (float s : pcm) {
        EXPECT_TRUE(std::isfinite(s) && std::fabs(s) <= 1.0f);
        max_amp = std::max(max_amp, std::fabs(s));
    }
    EXPECT_TRUE(max_amp > 0.05f);

    // Crossfade smoothly to Key of A -> stays bounded & non-silent
    EXPECT_TRUE(pad.start("A", 0.7f, 100, "bus_stream"));
    EXPECT_EQ(pad.status().key_name, "A");
    pad.render_interleaved_stereo(pcm.data(), 2048, 48000);
    for (float s : pcm) EXPECT_TRUE(std::isfinite(s) && std::fabs(s) <= 1.0f);

    // Stereo Delay Line (10 ms @ 48kHz = 480 frames) delays impulse accurately
    prezent::audio::StereoDelayLine dl_line;
    dl_line.configure(48000, 10);
    std::vector<float> imp(600 * 2, 0.0f);
    imp[0] = 1.0f; imp[1] = -1.0f;
    dl_line.process_in_place(imp.data(), 600);
    EXPECT_TRUE(std::fabs(imp[0]) < 1e-6f);
    EXPECT_TRUE(std::fabs(imp[480 * 2] - 1.0f) < 1e-5f);
    EXPECT_TRUE(std::fabs(imp[480 * 2 + 1] + 1.0f) < 1e-5f);

    // Multi-channel bus router routes onto Ch 3-4 leaving Ch 1-2 untouched!
    std::vector<float> src = {0.5f, -0.5f, 0.25f, -0.25f};
    std::vector<float> multi(2 * 6, 0.0f);
    prezent::audio::mix_stereo_to_multichannel_bus(src.data(), multi.data(), 2, 6, 3, 2, 0.0f, false);
    EXPECT_TRUE(std::fabs(multi[0]) < 1e-6f && std::fabs(multi[1]) < 1e-6f);
    EXPECT_TRUE(std::fabs(multi[2] - 0.5f) < 1e-5f && std::fabs(multi[3] + 0.5f) < 1e-5f);
    EXPECT_TRUE(std::fabs(multi[4]) < 1e-6f && std::fabs(multi[5]) < 1e-6f);
}

} // namespace

int main() {
    EXPECT_EQ(prezent_abi_version(), static_cast<uint32_t>(PREZENT_ABI_VERSION));
    test_midi_packet_walker();
    test_midi_fuzz();
    test_midi_callback_exception_is_contained();
    test_plugin_duplicate_load_and_no_unload();
    test_plugin_descriptor_validation_and_fault_isolation();
    test_plugin_concurrent_dispatch_and_load();
    test_layout_hostile_styles_and_sizes();
    test_layout_embedded_bitmap_font();
    test_layout_unterminated_snapshot_fields();
    test_caption_buffer_is_bounded();
    test_scripture_inputs_are_bounded();
    test_edge_blend_hostile_numbers();
    test_broadcast_bridges_without_runtime();
    test_osc_artnet_and_midi_stage_only();
    test_phaseC_atem_udp_handshake_and_worship_pad_dsp();
    return PREZENT_TEST_MAIN_RESULT();
}
