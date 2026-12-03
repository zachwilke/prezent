// HTTP / LAN surface of ShowEngine: stage display, Wi-Fi remote and the /v1 REST API.
// Kept in its own translation unit so the network-facing code can be reviewed in isolation.
#if defined(_WIN32) && !defined(_CRT_RAND_S)
  #define _CRT_RAND_S  // rand_s(); must precede the first include of <stdlib.h>
#endif
#include "show/show_engine.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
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
    if (path == "/api/stage/state" || path == "/v1/stage/state") {
        if (post) return method_not_allowed(kReadOnly);
        const PrezentStageSnapshot s = stage_snapshot();
        std::string json = "{";
        json += "\"layout\":\"" + StageServer::json_escape(s.layout_name) + "\",";
        json += "\"current_slide\":\"" + StageServer::json_escape(s.current_slide_text) + "\",";
        json += "\"current_group\":\"" + StageServer::json_escape(s.current_group_label) + "\",";
        json += "\"next_slide\":\"" + StageServer::json_escape(s.next_slide_text) + "\",";
        json += "\"next_group\":\"" + StageServer::json_escape(s.next_group_label) + "\",";
        json += "\"notes\":\"" + StageServer::json_escape(s.slide_notes) + "\",";
        json += "\"stage_message\":\"" + StageServer::json_escape(s.stage_message) + "\",";
        json += "\"clock\":\"" + StageServer::json_escape(s.system_clock) + "\",";
        json += "\"timer\":\"" + StageServer::json_escape(s.primary_timer_text) + "\",";
        json += "\"timer_overrun\":" + std::string(s.timer_is_overrun ? "true" : "false") + "}";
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
        json += "\"active_layers_mask\":" + std::to_string(snap.active_layers_mask) + "}";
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
