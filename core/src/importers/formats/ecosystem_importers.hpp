#pragma once

#include "db/database.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace prezent::importers {

struct ParsedEcosystemItem {
    std::string title;
    std::string author;
    std::string copyright;
    std::string ccli_number;
    std::string source_origin;
    std::vector<db::SlideInput> slides;
};

struct FormatImportReport {
    bool ok = false;
    int32_t items_imported = 0;
    int32_t slides_imported = 0;
    std::string format_detected;
    std::string first_item_id;
    std::string message;
};

// Direct pure parsers (fuzz-safe, zero external deps)
std::optional<ParsedEcosystemItem> parse_openlyrics_xml(std::string_view xml, std::string_view fallback_title = "");
std::optional<ParsedEcosystemItem> parse_chordpro(std::string_view text, std::string_view fallback_title = "");
std::optional<ParsedEcosystemItem> parse_songselect(std::string_view text, std::string_view fallback_title = "");
std::optional<ParsedEcosystemItem> parse_freeshow_json(std::string_view json, std::string_view fallback_title = "");

// Auto-detects & imports OpenLyrics (.xml), ChordPro (.cho/.chopro/.crd), SongSelect (.usr/.txt),
// FreeShow (.show/.json), OpenLP (songs.sqlite read-only), and PowerPoint (.pptx).
FormatImportReport import_ecosystem_format_file(db::Database& db, const std::string& file_path);

} // namespace prezent::importers
