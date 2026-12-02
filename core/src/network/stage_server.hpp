#pragma once

#include "prezent/prezent_c.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <thread>

namespace prezent::network {

struct HttpResponse {
    int status_code = 200;
    std::string content_type = "application/json; charset=utf-8";
    std::string body;
};

// Zero-dependency embedded HTTP server serving:
// - /stage & /api/stage/state (HTML5 Stage Display)
// - /remote (Mobile/Tablet Wi-Fi Remote Control)
// - /v1/* (OpenAPI 3.1 REST API for Bitfocus Companion & Stream Deck)
class StageServer {
public:
    using RestDispatcher = std::function<HttpResponse(std::string_view method, std::string_view path)>;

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

private:
    void serve_loop();
    void handle_client(intptr_t client_fd);

    RestDispatcher dispatcher_;
    std::atomic<bool> running_{false};
    std::atomic<uint16_t> bound_port_{0};
    intptr_t listen_fd_ = -1;
    std::thread worker_;
};

} // namespace prezent::network
