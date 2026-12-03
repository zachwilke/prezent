#pragma once

#include "db/database.hpp"
#include "importers/formats/ecosystem_importers.hpp"
#include "prezent/prezent_c.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace prezent::ecosystem {

struct SmartPasteResult {
    bool detected = false;
    bool is_high_confidence_songselect = false;
    std::string format_kind;
    importers::ParsedEcosystemItem item;
};

// Inspects clipboard/pasted text from CCLI SongSelect, ChordPro, OpenLyrics, or plain lyric stanzas.
SmartPasteResult parse_smart_song_paste(std::string_view raw_text);

// Imports parsed smart-paste song into Prezent Library (and optionally active Schedule).
importers::FormatImportReport import_smart_song_paste(
    db::ImportSink& db,
    const std::string& schedule_id,
    std::string_view raw_text,
    bool add_to_schedule);

// Builds HTTPS query URLs for free online lyric/hymn providers ("lrclib" or "hymnary")
std::string build_online_song_search_url(std::string_view provider, std::string_view query);

// Parses JSON search responses from LRCLIB or Hymnary.org into uniform PrezentOnlineSongHit rows.
// Parsing stops at max_hits: each row is ~5 KB, so an unbounded parse of a hostile multi-megabyte
// response would allocate gigabytes. Pass the caller's own result capacity.
std::vector<PrezentOnlineSongHit> parse_online_song_search_json(
    std::string_view provider,
    std::string_view json,
    size_t max_hits = 64);

// Imports a selected online song hit (auto-splitting long stanzas into 4-line projection slides)
std::optional<std::string> import_online_song_hit(
    db::ImportSink& db,
    const std::string& schedule_id,
    const PrezentOnlineSongHit& hit,
    bool add_to_schedule);

} // namespace prezent::ecosystem
