#pragma once

#include "db/database.hpp"
#include "prezent/prezent_c.h"
#include "scripture/bible_importer.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace prezent::ecosystem {

// Returns the full Bible translation catalog (BSB, ESV, NIV, NLT, NASB, WEB, KJV + any custom installed Bibles)
// enriched with live local SQLite verse cache counts and official API routing metadata.
std::vector<PrezentBibleTranslationSummary> list_bible_translations(const db::Database& db);

// Builds HTTPS request URL for official Bible APIs:
// - "esv"       -> Crossway ESV API (api.esv.org/v3/passage/text)
// - "nlt"       -> Tyndale NLT API (api.nlt.to/api/passages, uses bible_id as API key or defaults to TEST)
// - "api_bible" -> American Bible Society API.Bible (rest.api.bible/v1/bibles/{id}/passages/{osis};
//                  maps "NIV" -> 78a9f6124f344018-01, "NASB" -> a761ca71e0b3ddcf-01, "KJV" -> de4e12af7f28f599-02)
std::string build_byok_bible_url(
    std::string_view provider,
    std::string_view bible_id,
    std::string_view reference_query);

// Parses Crossway ESV JSON, Tyndale NLT HTML/JSON, or API.Bible JSON and caches verses into SQLite + FTS5
scripture::BibleImportReport ingest_byok_bible_json(
    db::ImportSink& db,
    std::string_view provider,
    std::string_view bible_abbrev,
    std::string_view response_body);

// Parses pasted passage text (e.g. from BibleGateway, YouVersion, or Logos) into a specific translation (ESV/NIV/NLT/NASB/etc.)
scripture::BibleImportReport ingest_scripture_paste(
    db::ImportSink& db,
    std::string_view bible_abbrev,
    std::string_view reference_hint,
    std::string_view raw_text);

} // namespace prezent::ecosystem
