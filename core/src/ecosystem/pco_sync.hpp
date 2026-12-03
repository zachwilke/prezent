#pragma once

#include "db/database.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace prezent::ecosystem {

struct PcoSyncReport {
    bool ok = false;
    int32_t items_imported = 0;
    int32_t songs_imported = 0;
    std::string plan_title;
    std::string message;
};

// RFC 7636 PKCE OAuth 2.0 Authorization URL builder for Planning Center Services
std::string build_pco_oauth_authorize_url(
    std::string_view client_id,
    std::string_view redirect_uri,
    std::string_view code_challenge,
    std::string_view state);

// Parses Planning Center Services v2 JSON:API plan response (with included Song & Arrangement resources)
// into Prezent Library songs + Schedule items.
PcoSyncReport import_pco_plan_json(
    db::ImportSink& db,
    const std::string& schedule_id,
    std::string_view pco_json);

} // namespace prezent::ecosystem
