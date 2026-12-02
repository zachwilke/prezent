#pragma once

#include "db/database.hpp"
#include "prezent/prezent_c.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace prezent::ecosystem {

// Validates and normalizes a user-supplied public HTTP(S) URL (blocks non-HTTP schemes and loopback/private IPs).
std::optional<std::string> validate_public_lyric_url(std::string_view raw_url, std::string* out_host = nullptr);

// Extracts song title, author, CCLI #, copyright, and clean lyrics from a fetched web page (HTML, JSON-LD, or plain text).
PrezentExtractedWebLyrics extract_lyrics_from_web_html(
    std::string_view source_url,
    std::string_view html_or_text,
    std::string* out_lyrics = nullptr);

// Applies worship-projection lyric cleanup & formatting transforms (section normalization, chord stripping,
// trailing punctuation cleanup, line capitalization, and 2/4/6-line slide reflow).
std::string format_lyrics_text(
    std::string_view raw_lyrics,
    uint32_t format_flags,
    int32_t max_lines_per_slide);

// Saves a song from the Lyric Editor into SQLite + FTS5 (and optionally appends it to the active Schedule).
std::optional<std::string> save_edited_song(
    db::Database& db,
    const std::string& schedule_id,
    std::string_view title,
    std::string_view author,
    std::string_view copyright,
    std::string_view ccli_number,
    std::string_view source_origin,
    std::string_view lyrics_text,
    int32_t max_lines_per_slide,
    bool add_to_schedule);

} // namespace prezent::ecosystem
