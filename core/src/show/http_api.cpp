// HTTP / LAN surface of ShowEngine: stage display, Wi-Fi remote and the /v1 REST API.
// Kept in its own translation unit so the network-facing code can be reviewed in isolation.
#if defined(_WIN32) && !defined(_CRT_RAND_S)
  #define _CRT_RAND_S  // rand_s(); must precede the first include of <stdlib.h>
#endif
#include "show/show_engine.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <random>
#include <string>
#if defined(__linux__)
  #include <sys/random.h>
#endif

namespace prezent::show {

namespace {

// 128 bits from the OS CSPRNG as 32 lowercase hex characters (URL-safe as is). Returns an empty
// string if the OS cannot supply randomness; an empty token never authenticates anything.
std::string generate_access_token() {
    unsigned char bytes[16];
#if defined(_WIN32)
    for (unsigned char& b : bytes) {
        unsigned int v = 0;
        if (rand_s(&v) != 0) return {};
        b = static_cast<unsigned char>(v);
    }
#elif defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
    arc4random_buf(bytes, sizeof(bytes));
#elif defined(__linux__)
    size_t filled = 0;
    while (filled < sizeof(bytes)) {
        const ssize_t r = getrandom(bytes + filled, sizeof(bytes) - filled, 0);
        if (r < 0) {
            if (errno == EINTR) continue;
            return {};
        }
        filled += static_cast<size_t>(r);
    }
#else
    std::random_device rd;
    for (unsigned char& b : bytes) b = static_cast<unsigned char>(rd());
#endif
    static constexpr char kHex[] = "0123456789abcdef";
    std::string token;
    token.reserve(sizeof(bytes) * 2);
    for (const unsigned char b : bytes) {
        token.push_back(kHex[b >> 4]);
        token.push_back(kHex[b & 0x0F]);
    }
    return token;
}

// Constant-time comparison in fixed expected.size() iterations so response timing does not reveal
// prefix matches or length, and oversized client tokens cannot spin CPU.
bool constant_time_equal(std::string_view presented, std::string_view expected) {
    if (expected.empty()) return false;
    volatile unsigned char diff = (presented.size() == expected.size()) ? 0u : 1u;
    const size_t n = expected.size();
    for (size_t i = 0; i < n; ++i) {
        const unsigned char p = i < presented.size() ? static_cast<unsigned char>(presented[i]) : 0u;
        diff = static_cast<unsigned char>(diff | (p ^ static_cast<unsigned char>(expected[i])));
    }
    return diff == 0;
}

int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// Decodes a single URL path segment (e.g. macro/look/timer ID). Rejects empty segments, malformed
// percent escapes, and embedded NUL (%00).
bool percent_decode_path_segment(std::string_view seg, std::string& out) {
    out.clear();
    if (seg.empty()) return false;
    out.reserve(seg.size());
    for (size_t i = 0; i < seg.size(); ++i) {
        if (seg[i] == '%') {
            if (i + 2 >= seg.size()) return false;
            const int hi = hex_nibble(seg[i + 1]);
            const int lo = hex_nibble(seg[i + 2]);
            if (hi < 0 || lo < 0) return false;
            const unsigned char ch = static_cast<unsigned char>((hi << 4) | lo);
            if (ch == 0) return false;
            out.push_back(static_cast<char>(ch));
            i += 2;
        } else {
            out.push_back(seg[i]);
        }
    }
    return !out.empty();
}

// Decodes a URL query parameter value (+ -> space, %XX -> byte). Empty values are permitted.
bool percent_decode_query_value(std::string_view raw, std::string& out, size_t max_bytes = 512) {
    out.clear();
    out.reserve(std::min(raw.size(), max_bytes));
    for (size_t i = 0; i < raw.size(); ++i) {
        if (out.size() >= max_bytes) break;
        if (raw[i] == '+') {
            out.push_back(' ');
        } else if (raw[i] == '%') {
            if (i + 2 >= raw.size()) return false;
            const int hi = hex_nibble(raw[i + 1]);
            const int lo = hex_nibble(raw[i + 2]);
            if (hi < 0 || lo < 0) return false;
            const unsigned char ch = static_cast<unsigned char>((hi << 4) | lo);
            if (ch == 0) return false;
            out.push_back(static_cast<char>(ch));
            i += 2;
        } else {
            out.push_back(raw[i]);
        }
    }
    return true;
}

std::optional<std::string_view> extract_query_param(std::string_view query, std::string_view key) {
    for (std::string_view rest = query; !rest.empty();) {
        const size_t amp = rest.find('&');
        const std::string_view pair = rest.substr(0, amp);
        const size_t eq = pair.find('=');
        if (eq != std::string_view::npos && pair.substr(0, eq) == key) {
            return pair.substr(eq + 1);
        }
        rest = (amp == std::string_view::npos) ? std::string_view{} : rest.substr(amp + 1);
    }
    return std::nullopt;
}

bool parse_nonneg_int32(std::string_view s, int32_t& out) {
    if (s.empty() || s.size() > 9) return false;
    int64_t val = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
        val = val * 10 + (c - '0');
    }
    if (val > 1000000) return false;
    out = static_cast<int32_t>(val);
    return true;
}

const char* timer_state_name(PrezentTimerState st) {
    switch (st) {
        case PREZENT_TIMER_RUNNING: return "running";
        case PREZENT_TIMER_PAUSED: return "paused";
        default: return "stopped";
    }
}

// A browser page on another site sends its own Origin ("scheme://host[:port]"); requests made by
// the pages this server serves carry an Origin that names the server itself, i.e. the Host header.
bool origin_matches_host(std::string_view origin, std::string_view host) {
    const size_t scheme_end = origin.find("://");
    if (scheme_end == std::string_view::npos || host.empty()) return false;
    origin.remove_prefix(scheme_end + 3);
    return origin.size() == host.size() && std::equal(origin.begin(), origin.end(), host.begin(), [](unsigned char a, unsigned char b) {
        return std::tolower(a) == std::tolower(b);
    });
}

// A route that exists, asked for with the wrong method: 405 naming the method it does take
// (RFC 9110 requires the Allow header), not a 404 that reads as "no such route".
network::HttpResponse method_not_allowed(const char* allow) {
    network::HttpResponse res{405, "application/json; charset=utf-8", "{\"error\":\"method not allowed\"}"};
    res.allow = allow;
    return res;
}

} // namespace

PrezentStatus ShowEngine::start_stage_server(uint16_t port, uint16_t* out_bound_port) {
    const bool ok = stage_server_.start(port, [this](const network::HttpRequest& request) {
        return this->dispatch_http_request(request);
    });
    if (!ok) return PREZENT_ERR_IO;
    if (out_bound_port) *out_bound_port = stage_server_.bound_port();
    return PREZENT_OK;
}

PrezentStatus ShowEngine::stop_stage_server() {
    stage_server_.stop();
    return PREZENT_OK;
}

network::HttpResponse ShowEngine::dispatch_http_request(const network::HttpRequest& request) {
    const std::string_view method = request.method;
    const std::string_view path = request.path;
    using network::HttpResponse;
    using network::StageServer;

    if (method == "OPTIONS") {
        return HttpResponse{200, "text/plain", ""};
    }
    if (method != "GET" && method != "POST") {
        return HttpResponse{405, "application/json; charset=utf-8", "{\"error\":\"method not allowed\"}"};
    }
    const bool post = method == "POST";
    static constexpr char kReadOnly[] = "GET, HEAD";

    // Open without a token: the read-only confidence-monitor surface (stage tablets are passive
    // displays) and the static remote page, which is useless without the token in its URL.
    if (path == "/" || path == "/stage") {
        if (post) return method_not_allowed(kReadOnly);
        return HttpResponse{200, "text/html; charset=utf-8", StageServer::stage_html()};
    }
    if (path == "/remote") {
        if (post) return method_not_allowed(kReadOnly);
        return HttpResponse{200, "text/html; charset=utf-8", StageServer::remote_html()};
    }
    if (path == "/captions") {
        if (post) return method_not_allowed(kReadOnly);
        return HttpResponse{200, "text/html; charset=utf-8", StageServer::captions_html()};
    }
    if (path == "/api/captions/state") {
        if (post) return method_not_allowed(kReadOnly);
        const PrezentProductionStatus ps = production_status();
        const auto lines = caption_transcript_lines();
        std::string json = "{";
        json += "\"enabled\":" + std::string(ps.live_captions_enabled ? "true" : "false") + ",";
        json += "\"locale\":\"" + StageServer::json_escape(ps.active_locale) + "\",";
        json += "\"text\":\"" + StageServer::json_escape(ps.active_caption_text) + "\",";
        json += "\"history\":[";
        for (size_t i = 0; i < lines.size(); ++i) {
            if (i > 0) json += ",";
            json += "\"" + StageServer::json_escape(lines[i]) + "\"";
        }
        json += "]}";
        return HttpResponse{200, "application/json; charset=utf-8", json};
    }
    if (path == "/api/stage/state" || path == "/v1/stage/state") {
        if (post) return method_not_allowed(kReadOnly);
        const PrezentStageSnapshot s = stage_snapshot();
        const PrezentStageLayoutConfig layout = active_stage_layout();
        std::string json = "{";
        json += "\"layout\":\"" + StageServer::json_escape(s.layout_name) + "\",";
        json += "\"current_slide\":\"" + StageServer::json_escape(s.current_slide_text) + "\",";
        json += "\"current_secondary\":\"" + StageServer::json_escape(s.current_secondary_text) + "\",";
        json += "\"current_chords\":\"" + StageServer::json_escape(s.current_chords_text) + "\",";
        json += "\"current_group\":\"" + StageServer::json_escape(s.current_group_label) + "\",";
        json += "\"next_slide\":\"" + StageServer::json_escape(s.next_slide_text) + "\",";
        json += "\"next_chords\":\"" + StageServer::json_escape(s.next_chords_text) + "\",";
        json += "\"next_group\":\"" + StageServer::json_escape(s.next_group_label) + "\",";
        json += "\"song_key\":\"" + StageServer::json_escape(s.song_key) + "\",";
        json += "\"slide_progress\":" + std::to_string(s.slide_progress_0_to_1) + ",";
        json += "\"notes\":\"" + StageServer::json_escape(s.slide_notes) + "\",";
        json += "\"stage_message\":\"" + StageServer::json_escape(s.stage_message) + "\",";
        json += "\"clock\":\"" + StageServer::json_escape(s.system_clock) + "\",";
        json += "\"timer\":\"" + StageServer::json_escape(s.primary_timer_text) + "\",";
        json += "\"timer_overrun\":" + std::string(s.timer_is_overrun ? "true" : "false") + ",";
        json += "\"layout_widgets\":[";
        const int32_t wn = std::clamp<int32_t>(layout.widget_count, 0, 8);
        for (int32_t i = 0; i < wn; ++i) {
            if (i > 0) json += ",";
            const auto& w = layout.widgets[i];
            json += "{\"id\":\"" + StageServer::json_escape(w.widget_id) + "\",\"visible\":" +
                    std::string(w.visible ? "true" : "false") + "}";
        }
        json += "]}";
        return HttpResponse{200, "application/json; charset=utf-8", json};
    }

    if (path.rfind("/v1/", 0) != 0) {
        return HttpResponse{404, "application/json; charset=utf-8", "{\"error\":\"not found\"}"};
    }

    // Everything else under /v1 reads show data or drives the show (slides, clears, looks, timers,
    // macros that send MIDI / switcher commands): LAN clients must present the access token.
    if (!request.trusted_local) {
        if (post && !request.origin.empty() && !origin_matches_host(request.origin, request.host)) {
            return HttpResponse{403, "application/json; charset=utf-8", "{\"error\":\"cross-origin request refused\"}"};
        }
        if (!constant_time_equal(request.token, remote_access_token())) {
            return HttpResponse{401, "application/json; charset=utf-8", "{\"error\":\"access token required\"}"};
        }
    }

    if (path == "/v1/status") {
        if (post) return method_not_allowed(kReadOnly);
        const PrezentRenderSnapshot snap = render_snapshot();
        std::string json = "{";
        json += "\"version\":\"" + std::string(kCoreVersion) + "\",";
        json += "\"active_look_id\":\"" + StageServer::json_escape(snap.active_look_id) + "\",";
        json += "\"screen_id\":\"" + StageServer::json_escape(snap.screen_id) + "\",";
        json += "\"live_item_id\":\"" + StageServer::json_escape(snap.live_item_id) + "\",";
        json += "\"live_slide_index\":" + std::to_string(snap.live_slide_index) + ",";
        json += "\"live_slide_text\":\"" + StageServer::json_escape(snap.live_slide_text) + "\",";
        json += "\"is_blackout\":" + std::string(snap.is_blackout ? "true" : "false") + ",";
        json += "\"is_logo_active\":" + std::string(snap.is_logo_active ? "true" : "false") + ",";
        json += "\"stage_only\":" + std::string(stage_only_mode() ? "true" : "false") + ",";
        json += "\"active_layers_mask\":" + std::to_string(snap.active_layers_mask) + "}";
        return HttpResponse{200, "application/json; charset=utf-8", json};
    }

    // Unified low-latency phone remote state snapshot (all show controls in one request).
    if (path == "/v1/state") {
        if (post) return method_not_allowed(kReadOnly);
        const PrezentRenderSnapshot snap = render_snapshot();
        const PrezentStageSnapshot stage = stage_snapshot();
        const int32_t sched_n = schedule_item_count();
        std::string requested_item_id;
        if (auto raw_id = extract_query_param(request.query, "item_id")) {
            (void)percent_decode_query_value(*raw_id, requested_item_id, 128);
        }

        std::string active_item_id = !requested_item_id.empty()
            ? requested_item_id
            : (snap.live_item_id[0] != '\0' ? std::string(snap.live_item_id) : std::string{});
        std::string live_item_title;

        std::string sched_json = "[";
        for (int32_t i = 0; i < sched_n; ++i) {
            auto entry = schedule_item_at(i);
            if (!entry.has_value()) continue;
            if (sched_json.size() > 1) sched_json += ",";
            if (active_item_id.empty()) active_item_id = entry->item_id;
            if (entry->item_id == snap.live_item_id) live_item_title = entry->display_title;
            const int32_t sc = static_cast<int32_t>(list_effective_slides(entry->item_id).size());
            sched_json += "{\"index\":" + std::to_string(i)
                + ",\"item_id\":\"" + StageServer::json_escape(entry->item_id)
                + "\",\"title\":\"" + StageServer::json_escape(entry->display_title)
                + "\",\"kind\":\"" + StageServer::json_escape(entry->entry_kind)
                + "\",\"slide_count\":" + std::to_string(sc) + "}";
        }
        sched_json += "]";

        std::string slides_json = "[";
        const auto eff_deck = active_item_id.empty() ? std::vector<PrezentEffectiveSlideInfo>{} : list_effective_slides(active_item_id);
        for (size_t i = 0; i < eff_deck.size(); ++i) {
            const auto& sl = eff_deck[i];
            if (slides_json.size() > 1) slides_json += ",";
            slides_json += "{\"index\":" + std::to_string(sl.effective_index)
                + ",\"master_index\":" + std::to_string(sl.master_slide_index)
                + ",\"group_label\":\"" + StageServer::json_escape(sl.group_label)
                + "\",\"group_color\":\"" + StageServer::json_escape(sl.group_color)
                + "\",\"text\":\"" + StageServer::json_escape(sl.text) + "\"}";
        }
        slides_json += "]";

        const int32_t live_slide_count = snap.live_item_id[0] != '\0'
            ? static_cast<int32_t>(list_effective_slides(snap.live_item_id).size()) : 0;

        const auto looks = list_looks();
        std::string looks_json = "[";
        for (size_t i = 0; i < looks.size(); ++i) {
            if (i > 0) looks_json += ",";
            looks_json += "{\"id\":\"" + StageServer::json_escape(looks[i].id)
                + "\",\"name\":\"" + StageServer::json_escape(looks[i].name)
                + "\",\"is_active\":" + (looks[i].is_active ? "true" : "false") + "}";
        }
        looks_json += "]";

        const auto macros = list_macros();
        std::string macros_json = "[";
        for (size_t i = 0; i < macros.size(); ++i) {
            if (i > 0) macros_json += ",";
            macros_json += "{\"id\":\"" + StageServer::json_escape(macros[i].id)
                + "\",\"name\":\"" + StageServer::json_escape(macros[i].name)
                + "\",\"color\":\"" + StageServer::json_escape(macros[i].color)
                + "\",\"actions\":" + std::to_string(macros[i].actions.size()) + "}";
        }
        macros_json += "]";

        const auto timers = list_timers();
        std::string timers_json = "[";
        for (size_t i = 0; i < timers.size(); ++i) {
            if (i > 0) timers_json += ",";
            timers_json += "{\"id\":\"" + StageServer::json_escape(timers[i].id)
                + "\",\"name\":\"" + StageServer::json_escape(timers[i].name)
                + "\",\"time\":\"" + StageServer::json_escape(timers[i].formatted_time)
                + "\",\"state\":\"" + std::string(timer_state_name(timers[i].state))
                + "\",\"overrun\":" + (timers[i].is_overrun ? "true" : "false") + "}";
        }
        timers_json += "]";

        const auto props = list_props();
        std::string props_json = "[";
        for (size_t i = 0; i < props.size(); ++i) {
            if (i > 0) props_json += ",";
            props_json += "{\"id\":\"" + StageServer::json_escape(props[i].id)
                + "\",\"name\":\"" + StageServer::json_escape(props[i].name)
                + "\",\"active\":" + (props[i].is_active ? "true" : "false") + "}";
        }
        props_json += "]";

        const PrezentCoreMediaTelemetry mt = media_telemetry();
        std::string media_json = "{";
        media_json += "\"has_media\":" + std::string(mt.has_media ? "true" : "false") + ",";
        media_json += "\"is_video\":" + std::string(mt.is_video ? "true" : "false") + ",";
        media_json += "\"is_playing\":" + std::string(mt.is_playing ? "true" : "false") + ",";
        media_json += "\"is_foreground\":" + std::string(mt.is_foreground ? "true" : "false") + ",";
        media_json += "\"is_looping\":" + std::string(mt.is_looping ? "true" : "false") + ",";
        media_json += "\"is_muted\":" + std::string(mt.is_muted ? "true" : "false") + ",";
        media_json += "\"position_sec\":" + std::to_string(mt.position_sec) + ",";
        media_json += "\"duration_sec\":" + std::to_string(mt.duration_sec) + ",";
        media_json += "\"volume\":" + std::to_string(mt.volume) + ",";
        media_json += "\"media_path\":\"" + StageServer::json_escape(mt.media_path) + "\"}";

        std::string json = "{";
        json += "\"version\":\"" + std::string(kCoreVersion) + "\",";
        json += "\"revision\":" + std::to_string(state_revision()) + ",";
        json += "\"workspace_mode\":\"" + std::string(workspace_mode() == PREZENT_WORKSPACE_CLASSIC ? "classic" : "studio") + "\",";
        json += "\"live\":{";
        json += "\"item_id\":\"" + StageServer::json_escape(snap.live_item_id) + "\",";
        json += "\"item_title\":\"" + StageServer::json_escape(live_item_title) + "\",";
        json += "\"slide_index\":" + std::to_string(snap.live_slide_index) + ",";
        json += "\"slide_count\":" + std::to_string(live_slide_count) + ",";
        json += "\"group_label\":\"" + StageServer::json_escape(snap.live_group_label) + "\",";
        json += "\"text\":\"" + StageServer::json_escape(snap.live_slide_text) + "\",";
        json += "\"reference\":\"" + StageServer::json_escape(snap.live_reference) + "\",";
        json += "\"next_group\":\"" + StageServer::json_escape(stage.next_group_label) + "\",";
        json += "\"next_text\":\"" + StageServer::json_escape(stage.next_slide_text) + "\",";
        json += "\"notes\":\"" + StageServer::json_escape(stage.slide_notes) + "\",";
        json += "\"active_look_id\":\"" + StageServer::json_escape(snap.active_look_id) + "\",";
        json += "\"active_message\":\"" + StageServer::json_escape(snap.active_message_text) + "\",";
        json += "\"is_blackout\":" + std::string(snap.is_blackout ? "true" : "false") + ",";
        json += "\"is_logo\":" + std::string(snap.is_logo_active ? "true" : "false") + ",";
        json += "\"stage_only\":" + std::string(stage_only_mode() ? "true" : "false") + ",";
        json += "\"active_layers_mask\":" + std::to_string(snap.active_layers_mask) + "},";
        const auto pad = worship_pad_status();
        std::string pad_json = "{";
        pad_json += "\"active\":" + std::string(pad.active ? "true" : "false") + ",";
        pad_json += "\"key\":\"" + StageServer::json_escape(pad.key_name) + "\",";
        pad_json += "\"volume\":" + std::to_string(pad.volume) + "}";

        json += "\"media\":" + media_json + ",";
        json += "\"pad\":" + pad_json + ",";
        json += "\"stage_message\":\"" + StageServer::json_escape(stage.stage_message) + "\",";
        json += "\"clock\":\"" + StageServer::json_escape(stage.system_clock) + "\",";
        json += "\"primary_timer\":\"" + StageServer::json_escape(stage.primary_timer_text) + "\",";
        json += "\"timer_overrun\":" + std::string(stage.timer_is_overrun ? "true" : "false") + ",";
        json += "\"deck_item_id\":\"" + StageServer::json_escape(active_item_id) + "\",";
        json += "\"schedule\":" + sched_json + ",";
        json += "\"deck_slides\":" + slides_json + ",";
        json += "\"looks\":" + looks_json + ",";
        json += "\"macros\":" + macros_json + ",";
        json += "\"timers\":" + timers_json + ",";
        json += "\"props\":" + props_json + "}";
        return HttpResponse{200, "application/json; charset=utf-8", json};
    }

    if (path == "/v1/schedule") {
        if (post) return method_not_allowed(kReadOnly);
        const int32_t sched_n = schedule_item_count();
        std::string json = "{\"items\":[";
        bool first = true;
        for (int32_t i = 0; i < sched_n; ++i) {
            auto entry = schedule_item_at(i);
            if (!entry.has_value()) continue;
            if (!first) json += ",";
            first = false;
            json += "{\"index\":" + std::to_string(i)
                + ",\"item_id\":\"" + StageServer::json_escape(entry->item_id)
                + "\",\"title\":\"" + StageServer::json_escape(entry->display_title)
                + "\",\"kind\":\"" + StageServer::json_escape(entry->entry_kind)
                + "\",\"slide_count\":" + std::to_string(list_effective_slides(entry->item_id).size()) + "}";
        }
        json += "]}";
        return HttpResponse{200, "application/json; charset=utf-8", json};
    }

    if (path.rfind("/v1/item/", 0) == 0 && path.ends_with("/slides") && path.size() > 16) {
        if (post) return method_not_allowed(kReadOnly);
        std::string item_id;
        if (!percent_decode_path_segment(path.substr(9, path.size() - 9 - 7), item_id)) {
            return HttpResponse{400, "application/json; charset=utf-8", "{\"error\":\"invalid item id\"}"};
        }
        const auto eff = list_effective_slides(item_id);
        std::string json = "{\"item_id\":\"" + StageServer::json_escape(item_id) + "\",\"slides\":[";
        for (size_t i = 0; i < eff.size(); ++i) {
            if (i > 0) json += ",";
            json += "{\"index\":" + std::to_string(eff[i].effective_index)
                + ",\"master_index\":" + std::to_string(eff[i].master_slide_index)
                + ",\"group_label\":\"" + StageServer::json_escape(eff[i].group_label)
                + "\",\"group_color\":\"" + StageServer::json_escape(eff[i].group_color)
                + "\",\"text\":\"" + StageServer::json_escape(eff[i].text) + "\"}";
        }
        json += "]}";
        return HttpResponse{200, "application/json; charset=utf-8", json};
    }

    if (path == "/v1/looks") {
        if (post) return method_not_allowed(kReadOnly);
        auto looks = list_looks();
        std::string json = "{\"looks\":[";
        for (size_t i = 0; i < looks.size(); ++i) {
            if (i > 0) json += ",";
            json += "{\"id\":\"" + StageServer::json_escape(looks[i].id) + "\",\"name\":\"" +
                    StageServer::json_escape(looks[i].name) + "\",\"is_active\":" +
                    (looks[i].is_active ? "true" : "false") + "}";
        }
        json += "]}";
        return HttpResponse{200, "application/json; charset=utf-8", json};
    }

    if (path == "/v1/macros") {
        if (post) return method_not_allowed(kReadOnly);
        auto macros = list_macros();
        std::string json = "{\"macros\":[";
        for (size_t i = 0; i < macros.size(); ++i) {
            if (i > 0) json += ",";
            json += "{\"id\":\"" + StageServer::json_escape(macros[i].id) + "\",\"name\":\"" +
                    StageServer::json_escape(macros[i].name) + "\",\"actions\":" +
                    std::to_string(macros[i].actions.size()) + "}";
        }
        json += "]}";
        return HttpResponse{200, "application/json; charset=utf-8", json};
    }

    if (path == "/v1/timers") {
        if (post) return method_not_allowed(kReadOnly);
        auto timers = list_timers();
        std::string json = "{\"timers\":[";
        for (size_t i = 0; i < timers.size(); ++i) {
            if (i > 0) json += ",";
            json += "{\"id\":\"" + StageServer::json_escape(timers[i].id) + "\",\"name\":\"" +
                    StageServer::json_escape(timers[i].name) + "\",\"time\":\"" +
                    StageServer::json_escape(timers[i].formatted_time) + "\"}";
        }
        json += "]}";
        return HttpResponse{200, "application/json; charset=utf-8", json};
    }

    if (path == "/v1/production") {
        if (post) return method_not_allowed(kReadOnly);
        const PrezentProductionStatus st = production_status();
        std::string json = "{";
        json += "\"is_recording\":" + std::string(st.is_recording ? "true" : "false") + ",";
        json += "\"is_streaming_rtmp\":" + std::string(st.is_streaming_rtmp ? "true" : "false") + ",";
        json += "\"live_captions_enabled\":" + std::string(st.live_captions_enabled ? "true" : "false") + ",";
        json += "\"locale\":\"" + StageServer::json_escape(st.active_locale) + "\",";
        json += "\"loaded_plugins\":" + std::to_string(st.loaded_plugins_count) + ",";
        json += "\"caption\":\"" + StageServer::json_escape(st.active_caption_text) + "\"}";
        return HttpResponse{200, "application/json; charset=utf-8", json};
    }

    // Action routes take POST only.
    const auto action = [&](auto&& run) {
        if (!post) return method_not_allowed("POST");
        run();
        return HttpResponse{200, "application/json; charset=utf-8", "{\"ok\":true}"};
    };
    if (path == "/v1/slide/next") return action([&] { next_slide(); });
    if (path == "/v1/slide/previous") return action([&] { previous_slide(); });
    if (path == "/v1/go_live") return action([&] { go_live_from_preview(); });
    if (path == "/v1/clear/all") return action([&] { clear_layers(PREZENT_LAYER_ALL); });
    if (path == "/v1/clear/slide") return action([&] { clear_layers(PREZENT_LAYER_SLIDE); });
    if (path == "/v1/clear/media") return action([&] { clear_layers(PREZENT_LAYER_MEDIA); });
    if (path == "/v1/clear/props") return action([&] { clear_layers(PREZENT_LAYER_PROPS); });
    if (path == "/v1/clear/messages") return action([&] { clear_layers(PREZENT_LAYER_MESSAGES); });
    if (path == "/v1/blackout/on") return action([&] { set_blackout(true); });
    if (path == "/v1/blackout/off") return action([&] { set_blackout(false); });
    if (path == "/v1/blackout/toggle") return action([&] { set_blackout(!render_snapshot().is_blackout); });
    if (path == "/v1/logo/on") return action([&] { set_logo(true); });
    if (path == "/v1/logo/off") return action([&] { set_logo(false); });
    if (path == "/v1/logo/toggle") return action([&] { set_logo(!render_snapshot().is_logo_active); });
    if (path == "/v1/stage_only/toggle") return action([&] { set_stage_only_mode(!stage_only_mode()); });

    // Tier 1.4: Video & Media Transport Controls over LAN / Wi-Fi Phone Remote
    if (path == "/v1/media/play") return action([&] { enqueue_media_command(PREZENT_MEDIA_CMD_PLAY, 0.0, false); });
    if (path == "/v1/media/pause") return action([&] { enqueue_media_command(PREZENT_MEDIA_CMD_PAUSE, 0.0, false); });
    if (path == "/v1/media/toggle") return action([&] { enqueue_media_command(PREZENT_MEDIA_CMD_TOGGLE, 0.0, false); });
    if (path == "/v1/media/restart") return action([&] { enqueue_media_command(PREZENT_MEDIA_CMD_RESTART, 0.0, false); });
    if (path == "/v1/media/mute") return action([&] { enqueue_media_command(PREZENT_MEDIA_CMD_SET_MUTED, 0.0, true); });
    if (path == "/v1/media/unmute") return action([&] { enqueue_media_command(PREZENT_MEDIA_CMD_SET_MUTED, 0.0, false); });
    if (path == "/v1/media/mute/toggle") return action([&] { enqueue_media_command(PREZENT_MEDIA_CMD_TOGGLE_MUTE, 0.0, false); });
    if (path == "/v1/media/seek") {
        if (!post) return method_not_allowed("POST");
        double target_sec = 0.0;
        bool has_param = false;
        if (auto raw_sec = extract_query_param(request.query, "seconds")) {
            std::string dec;
            if (percent_decode_query_value(*raw_sec, dec, 32) && !dec.empty()) {
                char* end = nullptr;
                const double parsed = std::strtod(dec.c_str(), &end);
                if (end && end != dec.c_str() && std::isfinite(parsed)) {
                    target_sec = std::max(0.0, parsed);
                    has_param = true;
                }
            }
        }
        if (auto raw_delta = extract_query_param(request.query, "delta")) {
            std::string dec;
            if (percent_decode_query_value(*raw_delta, dec, 32) && !dec.empty()) {
                char* end = nullptr;
                const double parsed = std::strtod(dec.c_str(), &end);
                if (end && end != dec.c_str() && std::isfinite(parsed)) {
                    target_sec = std::max(0.0, media_telemetry().position_sec + parsed);
                    has_param = true;
                }
            }
        }
        if (!has_param) {
            return HttpResponse{400, "application/json; charset=utf-8", "{\"error\":\"seconds or delta parameter required\"}"};
        }
        enqueue_media_command(PREZENT_MEDIA_CMD_SEEK, target_sec, false);
        return HttpResponse{200, "application/json; charset=utf-8", "{\"ok\":true}"};
    }

    if (path == "/v1/message/clear") return action([&] { clear_message(); });
    if (path == "/v1/message/fire") {
        if (!post) return method_not_allowed("POST");
        auto raw_text = extract_query_param(request.query, "text");
        std::string text;
        if (!raw_text.has_value() || !percent_decode_query_value(*raw_text, text, 512) || text.empty()) {
            return HttpResponse{400, "application/json; charset=utf-8", "{\"error\":\"message text required\"}"};
        }
        int32_t seconds = 30;
        if (auto raw_sec = extract_query_param(request.query, "seconds")) {
            int32_t parsed = 30;
            if (parse_nonneg_int32(*raw_sec, parsed)) seconds = std::min<int32_t>(parsed, 3600);
        }
        fire_message(text, seconds);
        return HttpResponse{200, "application/json; charset=utf-8", "{\"ok\":true}"};
    }

    if (path == "/v1/pad/start") {
        if (!post) return method_not_allowed("POST");
        std::string key = "G";
        float vol = 0.55f;
        if (auto k = extract_query_param(request.query, "key")) {
            percent_decode_query_value(*k, key, 16);
        }
        if (auto v = extract_query_param(request.query, "volume")) {
            std::string vs;
            if (percent_decode_query_value(*v, vs, 32) && !vs.empty()) {
                vol = static_cast<float>(std::atof(vs.c_str()));
            }
        }
        const PrezentStatus rc = start_worship_pad(key, vol, 2000, "bus_foh");
        return HttpResponse{rc == PREZENT_OK ? 200 : 400, "application/json; charset=utf-8",
                            rc == PREZENT_OK ? "{\"ok\":true}" : "{\"error\":\"invalid pad key\"}"};
    }
    if (path == "/v1/pad/stop") {
        if (!post) return method_not_allowed("POST");
        stop_worship_pad(2000);
        return HttpResponse{200, "application/json; charset=utf-8", "{\"ok\":true}"};
    }

    if (path == "/v1/stage_message") {
        if (!post) return method_not_allowed("POST");
        std::string text;
        if (auto raw_text = extract_query_param(request.query, "text")) {
            if (!percent_decode_query_value(*raw_text, text, 512)) {
                return HttpResponse{400, "application/json; charset=utf-8", "{\"error\":\"invalid stage message\"}"};
            }
        }
        set_stage_message(text);
        return HttpResponse{200, "application/json; charset=utf-8", "{\"ok\":true}"};
    }

    // Direct slide control: POST /v1/item/{item_id}/slide/{index}/live (or /preview)
    if (path.rfind("/v1/item/", 0) == 0) {
        const bool is_live = path.ends_with("/live");
        const bool is_prev = !is_live && path.ends_with("/preview");
        if (is_live || is_prev) {
            if (!post) return method_not_allowed("POST");
            const size_t suffix_len = is_live ? 5 : 8;
            const std::string_view middle = path.substr(9, path.size() - 9 - suffix_len);
            const size_t marker = middle.rfind("/slide/");
            if (marker == std::string_view::npos || marker == 0) {
                return HttpResponse{400, "application/json; charset=utf-8", "{\"error\":\"invalid slide route\"}"};
            }
            std::string item_id;
            int32_t slide_idx = -1;
            if (!percent_decode_path_segment(middle.substr(0, marker), item_id) ||
                !parse_nonneg_int32(middle.substr(marker + 7), slide_idx)) {
                return HttpResponse{400, "application/json; charset=utf-8", "{\"error\":\"invalid item or slide index\"}"};
            }
            const PrezentStatus rc = is_live ? fire_slide_live(item_id, slide_idx) : select_preview(item_id, slide_idx);
            return HttpResponse{rc == PREZENT_OK ? 200 : 404, "application/json; charset=utf-8",
                                rc == PREZENT_OK ? "{\"ok\":true}" : "{\"error\":\"slide not found\"}"};
        }
    }

    if (path.rfind("/v1/prop/", 0) == 0 && path.size() > 16 && path.ends_with("/toggle")) {
        if (!post) return method_not_allowed("POST");
        std::string prop_id;
        if (!percent_decode_path_segment(path.substr(9, path.size() - 9 - 7), prop_id)) {
            return HttpResponse{400, "application/json; charset=utf-8", "{\"error\":\"invalid prop id\"}"};
        }
        const auto props = list_props();
        const auto it = std::find_if(props.begin(), props.end(), [&](const auto& p) { return p.id == prop_id; });
        if (it == props.end()) {
            return HttpResponse{404, "application/json; charset=utf-8", "{\"error\":\"prop not found\"}"};
        }
        const bool ok = set_prop_active(prop_id, !it->is_active) == PREZENT_OK;
        return HttpResponse{ok ? 200 : 404, "application/json; charset=utf-8", ok ? "{\"ok\":true}" : "{\"error\":\"prop update failed\"}"};
    }

    if (path.rfind("/v1/macro/", 0) == 0 && path.size() > 18 && path.ends_with("/trigger")) {
        if (!post) return method_not_allowed("POST");
        std::string id;
        if (!percent_decode_path_segment(path.substr(10, path.size() - 10 - 8), id)) {
            return HttpResponse{400, "application/json; charset=utf-8", "{\"error\":\"invalid macro id\"}"};
        }
        const bool ok = trigger_macro(id) == PREZENT_OK;
        return HttpResponse{ok ? 200 : 404, "application/json; charset=utf-8", ok ? "{\"ok\":true}" : "{\"error\":\"macro not found\"}"};
    }
    if (path.rfind("/v1/look/", 0) == 0 && path.size() > 17 && path.ends_with("/trigger")) {
        if (!post) return method_not_allowed("POST");
        std::string id;
        if (!percent_decode_path_segment(path.substr(9, path.size() - 9 - 8), id)) {
            return HttpResponse{400, "application/json; charset=utf-8", "{\"error\":\"invalid look id\"}"};
        }
        const bool ok = set_active_look(id) == PREZENT_OK;
        return HttpResponse{ok ? 200 : 404, "application/json; charset=utf-8", ok ? "{\"ok\":true}" : "{\"error\":\"look not found\"}"};
    }
    if (path.rfind("/v1/timer/", 0) == 0) {
        const std::string_view rest = path.substr(10);
        const size_t slash = rest.find('/');
        if (slash != std::string_view::npos) {
            if (!post) return method_not_allowed("POST");
            std::string id;
            if (!percent_decode_path_segment(rest.substr(0, slash), id)) {
                return HttpResponse{400, "application/json; charset=utf-8", "{\"error\":\"invalid timer id\"}"};
            }
            const std::string_view op = rest.substr(slash + 1);
            PrezentStatus rc = PREZENT_OK;
            if (op == "start") rc = timer_control(id, PREZENT_TIMER_RUNNING);
            else if (op == "pause") rc = timer_control(id, PREZENT_TIMER_PAUSED);
            else if (op == "stop") rc = timer_control(id, PREZENT_TIMER_STOPPED);
            else if (op == "reset") rc = timer_reset(id, -1);
            else return HttpResponse{400, "application/json; charset=utf-8", "{\"error\":\"unknown timer op\"}"};
            if (rc != PREZENT_OK) return HttpResponse{404, "application/json; charset=utf-8", "{\"error\":\"timer not found\"}"};
            return HttpResponse{200, "application/json; charset=utf-8", "{\"ok\":true}"};
        }
    }

    if (path == "/v1/sync/state") {
        if (post) return method_not_allowed(kReadOnly);
        return HttpResponse{200, "application/json; charset=utf-8", sync_export_leader_state_json()};
    }
    if (path == "/v1/sync/delta") {
        if (post) return method_not_allowed(kReadOnly);
        std::string since;
        if (auto raw = extract_query_param(request.query, "since")) {
            (void)percent_decode_query_value(*raw, since, 64);
        }
        return HttpResponse{200, "application/json; charset=utf-8", sync_export_delta_json(since)};
    }

    return HttpResponse{404, "application/json; charset=utf-8", "{\"error\":\"not found\"}"};
}

std::string ShowEngine::remote_access_token() {
    // Fast path: once loaded or generated, auth checks never contend on mu_ or hit SQLite.
    {
        std::lock_guard<std::mutex> tlock(token_mu_);
        if (!cached_remote_token_.empty()) return cached_remote_token_;
    }
    std::lock_guard<std::mutex> lock(mu_);
    {
        std::lock_guard<std::mutex> tlock(token_mu_);
        if (!cached_remote_token_.empty()) return cached_remote_token_;
    }
    if (!unsaved_remote_token_.empty()) {
        std::lock_guard<std::mutex> tlock(token_mu_);
        cached_remote_token_ = unsaved_remote_token_;
        return cached_remote_token_;
    }
    std::string stored;
    bool found = false;
    if (!db_.get_setting_checked(kRemoteTokenSetting, stored, found)) {
        // Transient DB read error: never rotate/overwrite a stored token on disk.
        return {};
    }
    if (found && !stored.empty()) {
        std::lock_guard<std::mutex> tlock(token_mu_);
        cached_remote_token_ = stored;
        return cached_remote_token_;
    }
    // First use: create and persist it, so a configured Companion / bookmarked remote keeps working
    // across restarts. If it cannot be stored now (library locked, disk full) it is kept in memory:
    // a new token on every call would lock every remote out for as long as the write keeps failing.
    std::string token = generate_access_token();
    if (!token.empty()) {
        if (!db_.set_setting(kRemoteTokenSetting, token)) {
            unsaved_remote_token_ = token;
            persist_cv_.notify_one();
        }
        std::lock_guard<std::mutex> tlock(token_mu_);
        cached_remote_token_ = token;
    }
    return token;
}

std::string ShowEngine::regenerate_remote_access_token() {
    std::string token = generate_access_token();
    std::lock_guard<std::mutex> lock(mu_);
    if (token.empty()) {  // no OS randomness: the current token stays in force
        std::lock_guard<std::mutex> tlock(token_mu_);
        if (!cached_remote_token_.empty()) return cached_remote_token_;
        return !unsaved_remote_token_.empty() ? unsaved_remote_token_ : db_.get_setting(kRemoteTokenSetting).value_or(std::string{});
    }
    // In force at once, stored or not: the operator regenerates to lock a device out *now*.
    // persistence_status() reports the failed write until the retry writer has stored it.
    if (db_.set_setting(kRemoteTokenSetting, token)) {
        unsaved_remote_token_.clear();
    } else {
        unsaved_remote_token_ = token;
        persist_cv_.notify_one();
    }
    {
        std::lock_guard<std::mutex> tlock(token_mu_);
        cached_remote_token_ = token;
    }
    return token;
}

} // namespace prezent::show
