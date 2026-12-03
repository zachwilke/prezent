// Regression tests for the LAN HTTP surface (stage display, phone remote, /v1 REST API):
// access-token authentication, cross-origin policy, protocol edge cases and resistance to
// stalled clients. Every server here listens on an ephemeral loopback port with a throwaway DB.
#include "prezent/prezent_c.h"
#include "network/stage_server.hpp"
#include "test_support.hpp"

#include <sqlite3.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
  #define WIN32_LEAN_AND_MEAN
  #include <winsock2.h>
  #include <ws2tcpip.h>
#else
  #include <arpa/inet.h>
  #include <netinet/in.h>
  #include <sys/socket.h>
  #include <unistd.h>
#endif

namespace {

std::string access_token(PrezentEngine* engine) {
    char buf[128]{};
    EXPECT_EQ(prezent_get_remote_access_token(engine, buf, sizeof(buf)), PREZENT_OK);
    return buf;
}

// The token is created from the OS CSPRNG on first use, survives a restart, and can be replaced.
void test_access_token_lifecycle() {
    const auto db = std::filesystem::temp_directory_path() /
        ("prezent_remote_api_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".db");
    PrezentEngine* engine = prezent_engine_create(db.string().c_str());
    EXPECT_TRUE(engine != nullptr);
    const std::string first = access_token(engine);
    // 32 hex characters = 128 bits; must be usable verbatim in a URL.
    EXPECT_TRUE(first.size() >= 30);
    EXPECT_TRUE(std::all_of(first.begin(), first.end(), [](unsigned char c) { return std::isalnum(c) || c == '-' || c == '_'; }));
    EXPECT_EQ(access_token(engine), first);
    prezent_engine_destroy(engine);

    engine = prezent_engine_create(db.string().c_str());
    EXPECT_TRUE(engine != nullptr);
    EXPECT_EQ(access_token(engine), first);

    char buf[128]{};
    EXPECT_EQ(prezent_regenerate_remote_access_token(engine, buf, sizeof(buf)), PREZENT_OK);
    const std::string second = buf;
    EXPECT_TRUE(second.size() >= 30);
    EXPECT_TRUE(second != first);
    EXPECT_EQ(access_token(engine), second);
    prezent_engine_destroy(engine);

    PrezentEngine* other = prezent_engine_create(":memory:");
    EXPECT_TRUE(access_token(other) != second);
    prezent_engine_destroy(other);

    std::error_code ec;
    for (const char* suffix : {"", "-wal", "-shm", ".lock"}) std::filesystem::remove(db.string() + suffix, ec);
}

PrezentPersistenceStatus persistence(const PrezentEngine* engine) {
    PrezentPersistenceStatus st{};
    EXPECT_EQ(prezent_get_persistence_status(engine, &st), PREZENT_OK);
    return st;
}

// While the token cannot be stored (library locked, disk full) every call used to invent a new
// one, so no remote could ever authenticate; and a regenerated token was silently not in force.
void test_token_that_cannot_be_stored_stays_in_force() {
    const auto db = std::filesystem::temp_directory_path() /
        ("prezent_remote_token_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".db");
    PrezentEngine* engine = prezent_engine_create(db.string().c_str());
    EXPECT_TRUE(engine != nullptr);
    if (!engine) return;

    sqlite3* other = nullptr;
    EXPECT_EQ(sqlite3_open(db.string().c_str(), &other), SQLITE_OK);
    EXPECT_EQ(sqlite3_exec(other, "BEGIN IMMEDIATE; CREATE TABLE IF NOT EXISTS lock_holder (x);", nullptr, nullptr, nullptr), SQLITE_OK);

    const std::string first = access_token(engine);
    EXPECT_TRUE(first.size() >= 30);
    EXPECT_EQ(access_token(engine), first);
    // The failed write is visible to the operator UI for as long as the token is not on disk.
    EXPECT_EQ(persistence(engine).is_degraded, 1);
    EXPECT_TRUE(persistence(engine).failed_write_count > 0);

    char buf[128]{};
    EXPECT_EQ(prezent_regenerate_remote_access_token(engine, buf, sizeof(buf)), PREZENT_OK);
    const std::string second = buf;
    EXPECT_TRUE(second.size() >= 30 && second != first);
    EXPECT_EQ(access_token(engine), second);  // the old token is locked out at once
    EXPECT_EQ(persistence(engine).is_degraded, 1);

    // Once the library can be written again the token is stored without anyone asking for it.
    EXPECT_EQ(sqlite3_exec(other, "ROLLBACK;", nullptr, nullptr, nullptr), SQLITE_OK);
    sqlite3_close(other);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (persistence(engine).is_degraded != 0 && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    EXPECT_EQ(persistence(engine).is_degraded, 0);
    prezent_engine_destroy(engine);

    engine = prezent_engine_create(db.string().c_str());
    EXPECT_TRUE(engine != nullptr);
    EXPECT_EQ(access_token(engine), second);
    prezent_engine_destroy(engine);
    std::error_code ec;
    for (const char* suffix : {"", "-wal", "-shm", ".lock"}) std::filesystem::remove(db.string() + suffix, ec);
}

#ifdef _WIN32
using TestSocket = SOCKET;
constexpr TestSocket kBadSocket = INVALID_SOCKET;

void ensure_test_winsock() {
    static const bool ok = [] { WSADATA wsa{}; return WSAStartup(MAKEWORD(2, 2), &wsa) == 0; }();
    (void)ok;
}

void close_sock(TestSocket s) {
    if (s != kBadSocket) closesocket(s);
}

void shutdown_write_sock(TestSocket s) {
    shutdown(s, SD_SEND);
}

bool write_sock(TestSocket s, const char* data, size_t len) {
    return send(s, data, static_cast<int>(len), 0) >= 0;
}

int read_sock(TestSocket s, char* buf, size_t cap) {
    return recv(s, buf, static_cast<int>(cap), 0);
}
#else
using TestSocket = int;
constexpr TestSocket kBadSocket = -1;

void ensure_test_winsock() {}

void close_sock(TestSocket s) {
    if (s != kBadSocket) close(s);
}

void shutdown_write_sock(TestSocket s) {
    shutdown(s, SHUT_WR);
}

bool write_sock(TestSocket s, const char* data, size_t len) {
    return write(s, data, len) >= 0;
}

int read_sock(TestSocket s, char* buf, size_t cap) {
    return static_cast<int>(read(s, buf, cap));
}
#endif

long long ms_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
}

TestSocket connect_local(uint16_t port) {
    ensure_test_winsock();
    const TestSocket fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd == kBadSocket) return kBadSocket;
#ifdef _WIN32
    const DWORD timeout_ms = 8000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout_ms), sizeof(timeout_ms));
#else
    timeval tv{8, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  #ifdef SO_NOSIGPIPE
    int on = 1;  // the test's own writes to a server-closed socket must not kill the test
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
  #endif
#endif
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        close_sock(fd);
        return kBadSocket;
    }
    return fd;
}

std::string read_to_eof(TestSocket fd) {
    std::string resp;
    char buf[4096];
    for (;;) {
        const int n = read_sock(fd, buf, sizeof(buf));
        if (n <= 0) break;
        resp.append(buf, static_cast<size_t>(n));
    }
    return resp;
}

// Sends one raw request and returns everything the server answers before closing.
std::string roundtrip(uint16_t port, const std::string& raw) {
    const TestSocket fd = connect_local(port);
    if (fd == kBadSocket) return {};
    (void)write_sock(fd, raw.data(), raw.size());
    std::string resp = read_to_eof(fd);
    close_sock(fd);
    return resp;
}

std::string request(const std::string& method, const std::string& target, const std::string& headers = {}) {
    return method + " " + target + " HTTP/1.1\r\nHost: stage.local:50050\r\n" + headers + "\r\n";
}

bool has_status(const std::string& resp, const char* status_line) {
    return resp.rfind(std::string("HTTP/1.1 ") + status_line + "\r\n", 0) == 0;
}

std::string body_of(const std::string& resp) {
    const size_t p = resp.find("\r\n\r\n");
    return p == std::string::npos ? std::string{} : resp.substr(p + 4);
}

std::string lowercase(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

void test_authentication_and_origin_policy() {
    PrezentEngine* engine = prezent_engine_create(":memory:");
    EXPECT_TRUE(engine != nullptr);
    EXPECT_EQ(prezent_seed_demo_data(engine), PREZENT_OK);
    EXPECT_EQ(prezent_fire_slide_live(engine, "item_amazing_grace", 0), PREZENT_OK);
    uint16_t port = 0;
    EXPECT_EQ(prezent_start_stage_server(engine, 0, &port), PREZENT_OK);
    const std::string token = access_token(engine);
    const std::string token_header = "X-Prezent-Token: " + token + "\r\n";

    PrezentRenderSnapshot before{};
    EXPECT_EQ(prezent_get_render_snapshot(engine, &before), PREZENT_OK);
    EXPECT_EQ(before.live_slide_index, 0);
    EXPECT_TRUE(before.active_layers_mask != 0);
    auto show_untouched = [&]() {
        PrezentRenderSnapshot now{};
        prezent_get_render_snapshot(engine, &now);
        return now.live_slide_index == before.live_slide_index && now.active_layers_mask == before.active_layers_mask &&
               std::string(now.active_look_id) == before.active_look_id;
    };

    // The passive confidence-monitor surface and the static remote page stay open.
    for (const char* path : {"/", "/stage", "/remote", "/api/stage/state", "/v1/stage/state"}) {
        EXPECT_TRUE(has_status(roundtrip(port, request("GET", path)), "200 OK"));
    }

    // Everything else under /v1 is refused without the token, and nothing happens on screen.
    for (const char* path : {"/v1/status", "/v1/looks", "/v1/macros", "/v1/timers", "/v1/production", "/v1/unknown"}) {
        const std::string resp = roundtrip(port, request("GET", path));
        EXPECT_TRUE(has_status(resp, "401 Unauthorized"));
        EXPECT_TRUE(body_of(resp).find("\"error\"") != std::string::npos);
        EXPECT_TRUE(body_of(resp).find("live_slide_text") == std::string::npos);
    }
    for (const char* path : {"/v1/clear/all", "/v1/clear/slide", "/v1/slide/next", "/v1/slide/previous", "/v1/go_live",
                             "/v1/macro/macro_sermon_mode/trigger", "/v1/look/look_sermon/trigger",
                             "/v1/timer/timer_sermon/start"}) {
        EXPECT_TRUE(has_status(roundtrip(port, request("POST", path)), "401 Unauthorized"));
        EXPECT_TRUE(show_untouched());
    }

    // Near misses are refused too.
    std::string flipped = token;
    flipped.back() = flipped.back() == '0' ? '1' : '0';
    for (const std::string& bad : {flipped, token.substr(0, token.size() - 1), token + "0", std::string{}, std::string("null")}) {
        EXPECT_TRUE(has_status(roundtrip(port, request("POST", "/v1/clear/all", "X-Prezent-Token: " + bad + "\r\n")), "401 Unauthorized"));
        EXPECT_TRUE(has_status(roundtrip(port, request("POST", "/v1/clear/all", "Authorization: Bearer " + bad + "\r\n")), "401 Unauthorized"));
        EXPECT_TRUE(has_status(roundtrip(port, request("POST", "/v1/clear/all?token=" + bad)), "401 Unauthorized"));
    }
    EXPECT_TRUE(show_untouched());

    // All three transports are accepted; header names and the auth scheme are case-insensitive.
    EXPECT_TRUE(has_status(roundtrip(port, request("GET", "/v1/status", "Authorization: Bearer " + token + "\r\n")), "200 OK"));
    EXPECT_TRUE(has_status(roundtrip(port, request("GET", "/v1/status", "aUTHORIZATION:bearer " + token + "\r\n")), "200 OK"));
    EXPECT_TRUE(has_status(roundtrip(port, request("GET", "/v1/status", token_header)), "200 OK"));
    EXPECT_TRUE(has_status(roundtrip(port, request("GET", "/v1/status", "x-prezent-token:\t" + token + " \r\n")), "200 OK"));
    EXPECT_TRUE(has_status(roundtrip(port, request("GET", "/v1/status?token=" + token)), "200 OK"));
    EXPECT_TRUE(has_status(roundtrip(port, request("GET", "/v1/status?pretty=1&token=" + token)), "200 OK"));

    // A page on another origin cannot drive the show even if it somehow holds the token.
    for (const char* origin : {"http://evil.example", "http://stage.local:50051", "null"}) {
        const std::string resp = roundtrip(port, request("POST", "/v1/slide/next", token_header + "Origin: " + origin + "\r\n"));
        EXPECT_TRUE(has_status(resp, "403 Forbidden"));
        EXPECT_TRUE(show_untouched());
    }
    // ... and no response grants cross-origin access, including the preflight.
    for (const std::string& raw : {request("OPTIONS", "/v1/slide/next", "Origin: http://evil.example\r\nAccess-Control-Request-Method: POST\r\n"),
                                   request("GET", "/api/stage/state", "Origin: http://evil.example\r\n"),
                                   request("GET", "/v1/status", token_header + "Origin: http://evil.example\r\n")}) {
        const std::string resp = roundtrip(port, raw);
        EXPECT_TRUE(!resp.empty());
        EXPECT_TRUE(lowercase(resp).find("access-control-allow") == std::string::npos);
    }

    // The remote page's own same-origin request with the token goes through.
    EXPECT_TRUE(has_status(roundtrip(port, request("POST", "/v1/slide/next", token_header + "Origin: http://stage.local:50050\r\n")), "200 OK"));
    PrezentRenderSnapshot after{};
    EXPECT_EQ(prezent_get_render_snapshot(engine, &after), PREZENT_OK);
    EXPECT_EQ(after.live_slide_index, 1);

    // In-process callers (the operator app itself) are trusted and need no token.
    int32_t status = 0;
    char body[4096]{};
    EXPECT_EQ(prezent_dispatch_http_request(engine, "POST", "/v1/slide/previous", &status, body, sizeof(body)), PREZENT_OK);
    EXPECT_EQ(status, 200);

    // Regenerating the token locks out everyone holding the old one, immediately.
    char fresh[128]{};
    EXPECT_EQ(prezent_regenerate_remote_access_token(engine, fresh, sizeof(fresh)), PREZENT_OK);
    EXPECT_TRUE(has_status(roundtrip(port, request("GET", "/v1/status", token_header)), "401 Unauthorized"));
    EXPECT_TRUE(has_status(roundtrip(port, request("GET", "/v1/status?token=" + std::string(fresh))), "200 OK"));

    EXPECT_EQ(prezent_stop_stage_server(engine), PREZENT_OK);
    prezent_engine_destroy(engine);
}

void test_protocol_edges() {
    PrezentEngine* engine = prezent_engine_create(":memory:");
    EXPECT_EQ(prezent_seed_demo_data(engine), PREZENT_OK);
    uint16_t port = 0;
    EXPECT_EQ(prezent_start_stage_server(engine, 0, &port), PREZENT_OK);
    const std::string token_header = "X-Prezent-Token: " + access_token(engine) + "\r\n";

    // Unknown methods are refused outright (they used to be served like GET).
    for (const char* method : {"PUT", "DELETE", "PATCH", "TRACE"}) {
        const std::string resp = roundtrip(port, request(method, "/v1/status", token_header));
        EXPECT_TRUE(has_status(resp, "405 Method Not Allowed"));
        EXPECT_TRUE(resp.find("\r\nAllow: GET, HEAD, POST, OPTIONS\r\n") != std::string::npos);
    }

    // A route asked for with the wrong method names the right one (GET on an action was a 404,
    // POST on a read was served).
    for (const char* target : {"/v1/slide/next", "/v1/slide/previous", "/v1/go_live", "/v1/clear/all",
                               "/v1/macro/any/trigger", "/v1/look/any/trigger", "/v1/timer/any/start"}) {
        const std::string resp = roundtrip(port, request("GET", target, token_header));
        EXPECT_TRUE(has_status(resp, "405 Method Not Allowed"));
        EXPECT_TRUE(resp.find("\r\nAllow: POST\r\n") != std::string::npos);
    }
    for (const char* target : {"/v1/status", "/v1/looks", "/v1/macros", "/v1/timers", "/v1/production",
                               "/v1/stage/state", "/api/stage/state", "/stage", "/remote"}) {
        const std::string resp = roundtrip(port, request("POST", target, token_header));
        EXPECT_TRUE(has_status(resp, "405 Method Not Allowed"));
        EXPECT_TRUE(resp.find("\r\nAllow: GET, HEAD\r\n") != std::string::npos);
    }
    EXPECT_TRUE(has_status(roundtrip(port, request("HEAD", "/v1/go_live", token_header)), "405 Method Not Allowed"));
    EXPECT_TRUE(has_status(roundtrip(port, request("GET", "/v1/go_live")), "401 Unauthorized"));  // routes are not revealed without the token
    EXPECT_TRUE(has_status(roundtrip(port, request("GET", "/v1/no_such_route", token_header)), "404 Not Found"));
    EXPECT_TRUE(has_status(roundtrip(port, request("POST", "/v1/no_such_route", token_header)), "404 Not Found"));
    EXPECT_TRUE(has_status(roundtrip(port, request("POST", "/v1/slide/next", token_header)), "200 OK"));

    // HEAD: same headers as GET, no body.
    const std::string get = roundtrip(port, request("GET", "/stage"));
    const std::string head = roundtrip(port, request("HEAD", "/stage"));
    EXPECT_TRUE(has_status(head, "200 OK"));
    EXPECT_TRUE(body_of(get).size() > 1000);
    EXPECT_TRUE(head.find("Content-Length: " + std::to_string(body_of(get).size()) + "\r\n") != std::string::npos);
    EXPECT_TRUE(head.size() > 4 && head.compare(head.size() - 4, 4, "\r\n\r\n") == 0);
    EXPECT_TRUE(has_status(roundtrip(port, request("HEAD", "/v1/status")), "401 Unauthorized"));

    // Oversized requests get an answer instead of silence or a reset, with or without a terminator.
    auto t0 = std::chrono::steady_clock::now();
    EXPECT_TRUE(has_status(roundtrip(port, "GET /" + std::string(20000, 'A')), "431 Request Header Fields Too Large"));
    EXPECT_TRUE(has_status(roundtrip(port, request("GET", "/" + std::string(20000, 'A'))), "431 Request Header Fields Too Large"));
    EXPECT_TRUE(has_status(roundtrip(port, request("GET", "/stage", "Cookie: " + std::string(20000, 'c') + "\r\n")), "431 Request Header Fields Too Large"));
    EXPECT_TRUE(ms_since(t0) < 2000);
    // ... while ordinary browser-sized headers still work.
    EXPECT_TRUE(has_status(roundtrip(port, request("GET", "/stage", "Cookie: " + std::string(12000, 'c') + "\r\n")), "200 OK"));
    EXPECT_TRUE(has_status(roundtrip(port, "GARBAGE\r\n\r\n"), "400 Bad Request"));
    // Header-less one-line request from a client that then finishes sending (netcat style).
    const TestSocket oneliner = connect_local(port);
    EXPECT_TRUE(oneliner != kBadSocket);
    (void)write_sock(oneliner, "GET /api/stage/state\n", 21);
    shutdown_write_sock(oneliner);
    EXPECT_TRUE(has_status(read_to_eof(oneliner), "200 OK"));
    close_sock(oneliner);

    // Security headers are always emitted; HTML pages also carry a strict CSP.
    EXPECT_TRUE(get.find("\r\nReferrer-Policy: no-referrer\r\n") != std::string::npos);
    EXPECT_TRUE(get.find("\r\nX-Content-Type-Options: nosniff\r\n") != std::string::npos);
    EXPECT_TRUE(get.find("\r\nX-Frame-Options: DENY\r\n") != std::string::npos);
    EXPECT_TRUE(get.find("\r\nContent-Security-Policy: ") != std::string::npos);

    // The pages surface failures instead of showing stale content silently, and the remote page
    // scrubs ?token= from the address bar, sends X-Prezent-Token headers, and diffs macro DOM.
    EXPECT_TRUE(body_of(get).find("CONNECTION LOST") != std::string::npos);
    EXPECT_TRUE(body_of(get).find("performance.now()") != std::string::npos);
    const std::string remote = body_of(roundtrip(port, request("GET", "/remote?token=abc")));
    EXPECT_TRUE(remote.find("CONNECTION LOST") != std::string::npos);
    EXPECT_TRUE(remote.find("ACCESS CODE REQUIRED") != std::string::npos);
    EXPECT_TRUE(remote.find("ACCESS CODE WRONG") != std::string::npos);
    EXPECT_TRUE(remote.find("'X-Prezent-Token'") != std::string::npos);
    EXPECT_TRUE(remote.find("history.replaceState") != std::string::npos);
    EXPECT_TRUE(remote.find("lastMacrosKey") != std::string::npos);

    // Route-prefix underflow guards and percent-decoding validation.
    EXPECT_TRUE(has_status(roundtrip(port, request("POST", "/v1/macro/trigger", token_header)), "404 Not Found"));
    EXPECT_TRUE(has_status(roundtrip(port, request("POST", "/v1/look/trigger", token_header)), "404 Not Found"));
    EXPECT_TRUE(has_status(roundtrip(port, request("POST", "/v1/macro/%ZZ/trigger", token_header)), "400 Bad Request"));
    EXPECT_TRUE(has_status(roundtrip(port, request("POST", "/v1/macro/abc%00def/trigger", token_header)), "400 Bad Request"));
    EXPECT_TRUE(has_status(roundtrip(port, request("POST", "/v1/look/look%5Fsermon/trigger", token_header)), "200 OK"));

    // Header smuggling defenses: duplicate Host / Origin rejected with 400, and a whitespace-only
    // line must never prematurely end header parsing before a cross-origin Origin header.
    EXPECT_TRUE(has_status(roundtrip(port, request("POST", "/v1/slide/next",
        token_header + "Host: other.local\r\n")), "400 Bad Request"));
    EXPECT_TRUE(has_status(roundtrip(port, request("POST", "/v1/slide/next",
        token_header + "Origin: http://stage.local:50050\r\nOrigin: http://evil.example\r\n")), "400 Bad Request"));
    EXPECT_TRUE(has_status(roundtrip(port, request("POST", "/v1/slide/next",
        token_header + "   \r\nOrigin: http://evil.example\r\n")), "403 Forbidden"));

    // Stage-only mode suppresses audience slide layer while keeping stage display slides populated.
    EXPECT_EQ(prezent_fire_slide_live(engine, "item_amazing_grace", 0), PREZENT_OK);
    EXPECT_TRUE(!prezent_get_stage_only_mode(engine));
    EXPECT_EQ(prezent_set_stage_only_mode(engine, true), PREZENT_OK);
    EXPECT_TRUE(prezent_get_stage_only_mode(engine));
    PrezentRenderSnapshot aud_snap{};
    EXPECT_EQ(prezent_get_render_snapshot(engine, &aud_snap), PREZENT_OK);
    EXPECT_EQ(aud_snap.active_layers_mask & PREZENT_LAYER_SLIDE, 0u);
    const std::string stage_json = body_of(roundtrip(port, request("GET", "/api/stage/state")));
    EXPECT_TRUE(stage_json.find("Amazing grace") != std::string::npos);
    EXPECT_EQ(prezent_set_stage_only_mode(engine, false), PREZENT_OK);
    EXPECT_EQ(prezent_get_render_snapshot(engine, &aud_snap), PREZENT_OK);
    EXPECT_TRUE((aud_snap.active_layers_mask & PREZENT_LAYER_SLIDE) != 0u);

    EXPECT_EQ(prezent_stop_stage_server(engine), PREZENT_OK);
    prezent_engine_destroy(engine);
}

// Stalled clients used to be served one at a time, each holding the only thread for up to its
// 3 s deadline (and filling the 16-entry accept backlog), so the remote went dead for minutes.
void test_stalled_clients_do_not_starve_others() {
    PrezentEngine* engine = prezent_engine_create(":memory:");
    EXPECT_EQ(prezent_seed_demo_data(engine), PREZENT_OK);
    uint16_t port = 0;
    EXPECT_EQ(prezent_start_stage_server(engine, 0, &port), PREZENT_OK);

    const auto flood_start = std::chrono::steady_clock::now();
    std::vector<TestSocket> stalled;
    const std::string partial = "GET /api/stage/state HTTP/1.1\r\nX-Slow: ";
    for (int i = 0; i < 100; ++i) {
        const TestSocket fd = connect_local(port);
        if (fd == kBadSocket) continue;
        if (i % 2) (void)write_sock(fd, partial.data(), partial.size());  // half silent, half mid-request
        stalled.push_back(fd);
    }
    EXPECT_TRUE(stalled.size() >= 90);

    long long worst_ms = 0;
    for (int i = 0; i < 10; ++i) {
        const auto t0 = std::chrono::steady_clock::now();
        const std::string resp = roundtrip(port, request("GET", "/api/stage/state"));
        worst_ms = std::max(worst_ms, ms_since(t0));
        EXPECT_TRUE(has_status(resp, "200 OK"));
        EXPECT_TRUE(resp.find("\"current_slide\"") != std::string::npos);
    }
    EXPECT_TRUE(worst_ms < 1000);

    // A request that arrives in pieces (slow but honest client) is still assembled and served.
    const TestSocket slow = connect_local(port);
    EXPECT_TRUE(slow != kBadSocket);
    for (const char* piece : {"GET /api/sta", "ge/state HTTP/1.1\r\nHo", "st: stage.local\r\n", "\r\n"}) {
        (void)write_sock(slow, piece, std::char_traits<char>::length(piece));
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
    }
    EXPECT_TRUE(has_status(read_to_eof(slow), "200 OK"));
    close_sock(slow);

    // The newest stalled client (request line sent, headers never finished) is disconnected at
    // the request deadline without its truncated request being acted on.
    char byte = 0;
    EXPECT_TRUE(read_sock(stalled.back(), &byte, 1) <= 0);
    const long long dropped_after = ms_since(flood_start);
    EXPECT_TRUE(dropped_after >= 2000 && dropped_after < 6000);

    // stop() stays prompt with stalled clients still connected.
    std::vector<TestSocket> late;
    for (int i = 0; i < 20; ++i) late.push_back(connect_local(port));
    const auto t0 = std::chrono::steady_clock::now();
    EXPECT_EQ(prezent_stop_stage_server(engine), PREZENT_OK);
    EXPECT_TRUE(ms_since(t0) < 1000);

    for (const TestSocket fd : stalled) close_sock(fd);
    for (const TestSocket fd : late) close_sock(fd);
    prezent_engine_destroy(engine);
}

// While the server thread is busy, a client sends a request and resets. The socket is then
// already dead when the server accept()s it, but its request is still readable; answering it
// must not raise SIGPIPE (which would kill the whole app: this test would die with signal 13).
void test_reset_before_accept_is_harmless() {
    prezent::network::StageServer server;
    std::atomic<int> dispatched{0};
    EXPECT_TRUE(server.start(0, [&](const prezent::network::HttpRequest&) {
        if (dispatched++ == 0) std::this_thread::sleep_for(std::chrono::milliseconds(300));
        return prezent::network::HttpResponse{200, "text/plain", "ok"};
    }));
    const uint16_t port = server.bound_port();
    const std::string req = request("GET", "/stage");

    const TestSocket busy = connect_local(port);
    EXPECT_TRUE(busy != kBadSocket);
    (void)write_sock(busy, req.data(), req.size());
    std::this_thread::sleep_for(std::chrono::milliseconds(100));  // server is inside the slow dispatch
    for (int i = 0; i < 5; ++i) {
        const TestSocket fd = connect_local(port);
        if (fd == kBadSocket) continue;
        (void)write_sock(fd, req.data(), req.size());
        linger lg{1, 0};
        setsockopt(fd, SOL_SOCKET, SO_LINGER, reinterpret_cast<const char*>(&lg), sizeof(lg));
        close_sock(fd);  // RST
    }
    EXPECT_TRUE(has_status(read_to_eof(busy), "200 OK"));
    close_sock(busy);
    EXPECT_TRUE(has_status(roundtrip(port, req), "200 OK"));
#ifdef _WIN32
    // Winsock discards unread receive buffers on TCP RST (WSAECONNRESET) rather than delivering
    // buffered request bytes before EPIPE on send(). Verify the server survived the RST burst and
    // served both live clients cleanly.
    EXPECT_TRUE(dispatched.load() >= 2);
#else
    // The reset clients' requests were still read and answered: the dangerous path really ran.
    EXPECT_TRUE(dispatched.load() >= 3);
#endif
    server.stop();
}

// Failed rebind on another occupied port must leave the existing server running, and concurrent
// start()/stop() calls from multiple threads must remain race-free.
void test_stage_server_lifecycle_safety() {
    prezent::network::StageServer primary;
    prezent::network::StageServer blocker;
    auto ok_handler = [](const prezent::network::HttpRequest&) {
        return prezent::network::HttpResponse{200, "text/plain", "alive"};
    };
    EXPECT_TRUE(primary.start(0, ok_handler));
    EXPECT_TRUE(blocker.start(0, ok_handler));
    const uint16_t primary_port = primary.bound_port();
    const uint16_t blocker_port = blocker.bound_port();
    EXPECT_TRUE(primary_port != 0 && blocker_port != 0 && primary_port != blocker_port);

    // Trying to rebind `primary` onto `blocker`'s occupied port fails cleanly while keeping `primary` live.
    EXPECT_TRUE(!primary.start(blocker_port, ok_handler));
    EXPECT_TRUE(primary.is_running());
    EXPECT_EQ(primary.bound_port(), primary_port);
    EXPECT_TRUE(has_status(roundtrip(primary_port, request("GET", "/stage")), "200 OK"));

    blocker.stop();

    std::thread t1([&]() {
        for (int i = 0; i < 6; ++i) {
            (void)primary.start(0, ok_handler);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    });
    std::thread t2([&]() {
        for (int i = 0; i < 6; ++i) {
            primary.stop();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    });
    t1.join();
    t2.join();
    primary.stop();
    EXPECT_TRUE(!primary.is_running());
}

void test_phone_remote_full_control_api() {
    PrezentEngine* engine = prezent_engine_create(":memory:");
    EXPECT_TRUE(engine != nullptr);
    EXPECT_EQ(prezent_seed_demo_data(engine), PREZENT_OK);
    uint16_t port = 0;
    EXPECT_EQ(prezent_start_stage_server(engine, 0, &port), PREZENT_OK);
    const std::string token = access_token(engine);
    const std::string auth = "X-Prezent-Token: " + token + "\r\n";

    // Unauthenticated calls to new routes must be rejected with 401.
    EXPECT_TRUE(has_status(roundtrip(port, request("GET", "/v1/state")), "401 Unauthorized"));
    EXPECT_TRUE(has_status(roundtrip(port, request("GET", "/v1/schedule")), "401 Unauthorized"));
    EXPECT_TRUE(has_status(roundtrip(port, request("POST", "/v1/blackout/toggle")), "401 Unauthorized"));
    EXPECT_TRUE(has_status(roundtrip(port, request("POST", "/v1/item/item_amazing_grace/slide/0/live")), "401 Unauthorized"));

    // Static phone remote HTML loads without token and carries the upgraded phone remote UI.
    const std::string remote_page = roundtrip(port, request("GET", "/remote"));
    EXPECT_TRUE(has_status(remote_page, "200 OK"));
    EXPECT_TRUE(body_of(remote_page).find("Prezent Remote") != std::string::npos);
    EXPECT_TRUE(body_of(remote_page).find("/v1/state") != std::string::npos);

    // Unified /v1/state and /v1/schedule return the seeded schedule and slide deck.
    const std::string state_resp = roundtrip(port, request("GET", "/v1/state", auth));
    EXPECT_TRUE(has_status(state_resp, "200 OK"));
    EXPECT_TRUE(body_of(state_resp).find("item_amazing_grace") != std::string::npos);
    EXPECT_TRUE(body_of(state_resp).find("\"deck_slides\"") != std::string::npos);

    const std::string sched_resp = roundtrip(port, request("GET", "/v1/schedule", auth));
    EXPECT_TRUE(has_status(sched_resp, "200 OK"));
    EXPECT_TRUE(body_of(sched_resp).find("Amazing Grace") != std::string::npos);

    const std::string slides_resp = roundtrip(port, request("GET", "/v1/item/item_amazing_grace/slides", auth));
    EXPECT_TRUE(has_status(slides_resp, "200 OK"));
    EXPECT_TRUE(body_of(slides_resp).find("Amazing grace") != std::string::npos);

    // Direct 1-tap slide fire works and rejects invalid slide indices cleanly.
    EXPECT_TRUE(has_status(roundtrip(port, request("POST", "/v1/item/item_amazing_grace/slide/1/live", auth)), "200 OK"));
    PrezentRenderSnapshot snap{};
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_EQ(std::string(snap.live_item_id), std::string("item_amazing_grace"));
    EXPECT_EQ(snap.live_slide_index, 1);
    EXPECT_TRUE(has_status(roundtrip(port, request("POST", "/v1/item/item_amazing_grace/slide/bad/live", auth)), "400 Bad Request"));

    // Blackout, Logo, Stage-Only, Prop toggle, Live Alert & Stage Message work over HTTP.
    EXPECT_TRUE(has_status(roundtrip(port, request("POST", "/v1/blackout/toggle", auth)), "200 OK"));
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_TRUE(snap.is_blackout);
    EXPECT_TRUE(has_status(roundtrip(port, request("POST", "/v1/blackout/off", auth)), "200 OK"));
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_TRUE(!snap.is_blackout);

    EXPECT_TRUE(has_status(roundtrip(port, request("POST", "/v1/logo/toggle", auth)), "200 OK"));
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_TRUE(snap.is_logo_active);
    EXPECT_TRUE(has_status(roundtrip(port, request("POST", "/v1/logo/off", auth)), "200 OK"));

    EXPECT_TRUE(has_status(roundtrip(port, request("POST", "/v1/stage_only/toggle", auth)), "200 OK"));
    EXPECT_TRUE(prezent_get_stage_only_mode(engine));
    EXPECT_TRUE(has_status(roundtrip(port, request("POST", "/v1/stage_only/toggle", auth)), "200 OK"));
    EXPECT_TRUE(!prezent_get_stage_only_mode(engine));

    EXPECT_TRUE(has_status(roundtrip(port, request("POST", "/v1/prop/prop_countdown/toggle", auth)), "200 OK"));
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_TRUE(std::string(snap.active_props_text).find("Service begins") != std::string::npos);

    EXPECT_TRUE(has_status(roundtrip(port, request("POST", "/v1/message/fire?text=Nursery+Tag+108&seconds=45", auth)), "200 OK"));
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_EQ(std::string(snap.active_message_text), std::string("Nursery Tag 108"));

    EXPECT_TRUE(has_status(roundtrip(port, request("POST", "/v1/stage_message?text=Repeat%20Chorus", auth)), "200 OK"));
    PrezentStageSnapshot stage{};
    EXPECT_EQ(prezent_get_stage_snapshot(engine, &stage), PREZENT_OK);
    EXPECT_EQ(std::string(stage.stage_message), std::string("Repeat Chorus"));

    EXPECT_EQ(prezent_stop_stage_server(engine), PREZENT_OK);
    prezent_engine_destroy(engine);
}

} // namespace

int main() {
    EXPECT_EQ(prezent_abi_version(), static_cast<uint32_t>(PREZENT_ABI_VERSION));
    test_access_token_lifecycle();
    test_token_that_cannot_be_stored_stays_in_force();
    test_authentication_and_origin_policy();
    test_protocol_edges();
    test_stalled_clients_do_not_starve_others();
    test_reset_before_accept_is_harmless();
    test_stage_server_lifecycle_safety();
    test_phone_remote_full_control_api();
    return PREZENT_TEST_MAIN_RESULT();
}
