#pragma once

#include "prezent/prezent_c.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace prezent::network {

// One parsed request. `path` excludes the query string. `token` is the access token presented by
// the client (query ?token=, "Authorization: Bearer", or "X-Prezent-Token"); `origin` and `host`
// are the raw header values (empty when absent).
struct HttpRequest {
    std::string_view method;
    std::string_view path;
    std::string_view query;
    std::string_view token;
    std::string_view origin;
    std::string_view host;
    bool trusted_local = false;  // true only for in-process calls through the C API, never for sockets
};

struct HttpResponse {
    int status_code = 200;
    std::string content_type = "application/json; charset=utf-8";
    std::string body;
    std::string allow;  // 405 only: the methods this route does accept (empty = every method the server knows)

    HttpResponse() = default;
    HttpResponse(int status, std::string type, std::string text)
        : status_code(status), content_type(std::move(type)), body(std::move(text)) {}
};

// Zero-dependency embedded HTTP server serving:
// - /stage & /api/stage/state (HTML5 Stage Display)
// - /remote (Mobile/Tablet Wi-Fi Remote Control)
// - /v1/* (OpenAPI 3.1 REST API for Bitfocus Companion & Stream Deck)
class StageServer {
public:
    using RestDispatcher = std::function<HttpResponse(const HttpRequest& request)>;

    StageServer() = default;
    ~StageServer();

    StageServer(const StageServer&) = delete;
    StageServer& operator=(const StageServer&) = delete;

    bool start(uint16_t requested_port, RestDispatcher dispatcher);
    void stop();

    bool is_running() const { return running_.load(); }
    uint16_t bound_port() const { return bound_port_.load(); }

    static std::string json_escape(std::string_view s);
    static const char* stage_html();
    static const char* remote_html();
    static const char* captions_html();

private:
    struct Connection;

    void stop_locked();
    void serve_loop(intptr_t listen_fd);
    bool advance(Connection& conn, std::chrono::steady_clock::time_point now, short revents);
    std::string respond_to(std::string_view raw_request) const;

    std::mutex lifecycle_mu_;
    RestDispatcher dispatcher_;
    std::atomic<bool> running_{false};
    std::atomic<uint16_t> bound_port_{0};
    intptr_t listen_fd_ = -1;
    std::thread worker_;
};

} // namespace prezent::network
