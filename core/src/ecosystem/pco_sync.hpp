#pragma once

#include "db/database.hpp"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace prezent::ecosystem {

struct PcoSyncReport {
    bool ok = false;
    int32_t items_imported = 0;
    int32_t songs_imported = 0;
    std::string plan_title;
    std::string message;
};

struct PcoPkceBundle {
    std::string code_verifier;
    std::string code_challenge;
    std::string state;
};

struct PcoServiceTypeRecord {
    std::string id;
    std::string name;
};

struct PcoPlanSummaryRecord {
    std::string id;
    std::string service_type_id;
    std::string title;
    std::string dates;
    std::string sort_date;
};

// RFC 7636 PKCE S256 verifier + challenge + random state generator (pure C++20 SHA-256 + Base64URL)
PcoPkceBundle generate_pco_pkce();

// RFC 7636 PKCE OAuth 2.0 Authorization URL builder for Planning Center Services
std::string build_pco_oauth_authorize_url(
    std::string_view client_id,
    std::string_view redirect_uri,
    std::string_view code_challenge,
    std::string_view state);

// Parses Planning Center Services v2 JSON:API /service_types and /plans responses
std::vector<PcoServiceTypeRecord> parse_pco_service_types_json(std::string_view json);
std::vector<PcoPlanSummaryRecord> parse_pco_plans_json(std::string_view service_type_id, std::string_view json);

// Parses Planning Center Services v2 JSON:API plan response (with included Song & Arrangement resources)
// into Prezent Library songs + Schedule items, deduplicating existing songs by CCLI #.
PcoSyncReport import_pco_plan_json(
    db::ImportSink& db,
    const std::string& schedule_id,
    std::string_view pco_json);

// Ephemeral 127.0.0.1 HTTP listener capturing the OAuth2 redirect (/pco/callback?code=...&state=...)
class PcoOAuthListener {
public:
    PcoOAuthListener() = default;
    ~PcoOAuthListener();

    PcoOAuthListener(const PcoOAuthListener&) = delete;
    PcoOAuthListener& operator=(const PcoOAuthListener&) = delete;

    bool start(const std::string& expected_state, uint16_t& out_bound_port);
    void stop();
    bool poll_code(std::string& out_code) const;
    uint16_t bound_port() const;

private:
    void serve_loop();

    mutable std::mutex mu_;
    std::atomic<bool> running_{false};
    intptr_t listen_fd_ = -1;
    uint16_t port_ = 0;
    std::string expected_state_;
    std::string captured_code_;
    bool code_ready_ = false;
    std::thread worker_;
};

} // namespace prezent::ecosystem
