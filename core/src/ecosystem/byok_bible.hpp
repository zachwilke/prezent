#pragma once

#include "db/database.hpp"
#include "scripture/bible_importer.hpp"

#include <string>
#include <string_view>

namespace prezent::ecosystem {

// Builds HTTPS request URL for BYOK Bible APIs ("esv" for Crossway ESV API, "api_bible" for API.Bible)
std::string build_byok_bible_url(
    std::string_view provider,
    std::string_view bible_id,
    std::string_view reference_query);

// Parses Crossway ESV API or API.Bible JSON response and caches verses incrementally into SQLite + FTS5
scripture::BibleImportReport ingest_byok_bible_json(
    db::Database& db,
    std::string_view provider,
    std::string_view bible_abbrev,
    std::string_view response_json);

} // namespace prezent::ecosystem
