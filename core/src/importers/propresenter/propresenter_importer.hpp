#pragma once

#include "db/database.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace prezent::importers {

struct ImportedSlide {
    std::string group_label;
    std::string group_color = "#4F46E5";
    std::string plain_text;
    std::string notes;
    std::string background_media_path;
};

struct ImportedSong {
    std::string library_name = "Imported";
    std::string title;
    std::string author;
    std::string copyright;
    std::string ccli_number;
    std::string source_origin; // "propresenter" | "easyworship" | "songselect" | "chordpro"
    std::vector<ImportedSlide> slides;
};

struct MigrationScanSummary {
    bool found = false;
    std::string source_kind; // "propresenter" | "easyworship"
    std::string root_path;
    int32_t song_or_presentation_count = 0;
    int32_t library_count = 0;
    int32_t playlist_or_schedule_count = 0;
    int32_t theme_count = 0;
    int32_t prop_count = 0;
    int32_t stage_layout_count = 0;
    int32_t media_count = 0;
    std::string summary_note;
};

struct MigrationImportReport {
    bool ok = false;
    std::string source_kind;
    int32_t items_imported = 0;
    int32_t slides_imported = 0;
    int32_t themes_imported = 0;
    int32_t props_imported = 0;
    int32_t stage_layouts_imported = 0;
    int32_t warnings_count = 0;
    std::vector<std::string> warnings;
    std::string error_message;
};

// ProPresenter 6 XML (.pro6) and ProPresenter 7/17-20+ Protobuf (.pro) parsers
ImportedSong parse_pro6_xml(std::string_view xml, std::string_view fallback_title = {}, std::string_view library_name = "ProPresenter");
ImportedSong parse_pro7_protobuf(std::span<const uint8_t> bytes, std::string_view fallback_title = {}, std::string_view library_name = "ProPresenter");

// Read-only workspace discovery + transactional bulk onboarding
MigrationScanSummary scan_propresenter_workspace(const std::string& root_dir);
MigrationImportReport import_propresenter_workspace(db::ImportSink& db, const std::string& root_dir);

// EasyWorship 6/7 read-only SQLite (Songs.db + SongWords.db) + .ews/.ewsx scanner & importer
MigrationScanSummary scan_easyworship_workspace(const std::string& root_dir);
MigrationImportReport import_easyworship_workspace(db::ImportSink& db, const std::string& root_dir);

// SongSelect (.txt / .usr / clipboard) & ChordPro parser
ImportedSong parse_songselect_or_chordpro(std::string_view text, std::string_view fallback_title = "Untitled Song");

// Base64 helper (used by ProPresenter 6 RTFData XML attributes)
std::string base64_decode(std::string_view encoded);

// Helper mapping section labels ("Chorus", "Bridge", "Verse 1") -> harmonized BrandTokens hex
std::string group_color_for_label(std::string_view label);

} // namespace prezent::importers
