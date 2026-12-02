#include "importers/propresenter/propresenter_importer.hpp"
#include "importers/common/rtf_parser.hpp"

#include <sqlite3.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <sstream>
#include <unordered_map>

namespace prezent::importers {

namespace {

std::string to_lower_copy(std::string_view s) {
    std::string out(s.size(), '\0');
    std::transform(s.begin(), s.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::string trim_str(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return std::string(s);
}

std::string col_str(sqlite3_stmt* stmt, int idx) {
    const unsigned char* p = sqlite3_column_text(stmt, idx);
    return p ? reinterpret_cast<const char*>(p) : std::string{};
}

bool is_section_header(std::string_view line) {
    const std::string low = to_lower_copy(trim_str(line));
    if (low.empty() || low.size() > 36) return false;
    static constexpr const char* kPrefixes[] = {
        "verse", "chorus", "pre-chorus", "prechorus", "bridge", "tag", "outro",
        "intro", "ending", "refrain", "interlude", "vamp", "slide"
    };
    for (const char* p : kPrefixes) {
        if (low.rfind(p, 0) == 0) return true;
    }
    return false;
}

std::vector<ImportedSlide> split_lyrics_into_slides(std::string_view plain_lyrics) {
    std::vector<ImportedSlide> slides;
    std::istringstream iss{std::string(plain_lyrics)};
    std::string line;
    std::string current_label = "Verse 1";
    std::vector<std::string> block_lines;
    int slide_num = 1;

    auto flush_block = [&]() {
        if (block_lines.empty()) return;
        std::string body;
        for (size_t i = 0; i < block_lines.size(); ++i) {
            if (i > 0) body.push_back('\n');
            body += block_lines[i];
        }
        ImportedSlide sl;
        sl.group_label = current_label.empty() ? ("Slide " + std::to_string(slide_num)) : current_label;
        sl.group_color = group_color_for_label(sl.group_label);
        sl.plain_text = std::move(body);
        slides.push_back(std::move(sl));
        ++slide_num;
        block_lines.clear();
    };

    while (std::getline(iss, line)) {
        const std::string t = trim_str(line);
        if (t.empty()) {
            flush_block();
            continue;
        }
        if (is_section_header(t)) {
            flush_block();
            current_label = t;
            if (!current_label.empty() && current_label.back() == ':') {
                current_label.pop_back();
            }
            continue;
        }
        block_lines.push_back(t);
    }
    flush_block();
    return slides;
}

std::filesystem::path find_file_case_insensitive(const std::filesystem::path& root, std::string_view target_lower) {
    namespace fs = std::filesystem;
    std::error_code ec;
    for (const auto& entry : fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        if (to_lower_copy(entry.path().filename().string()) == target_lower) {
            return entry.path();
        }
    }
    return {};
}

} // namespace

MigrationScanSummary scan_easyworship_workspace(const std::string& root_dir) {
    namespace fs = std::filesystem;
    MigrationScanSummary summary;
    summary.source_kind = "easyworship";
    summary.root_path = root_dir;

    std::error_code ec;
    const fs::path root(root_dir);
    if (!fs::exists(root, ec)) {
        summary.summary_note = "EasyWorship directory not found.";
        return summary;
    }

    const fs::path songs_db = find_file_case_insensitive(root, "songs.db");
    const fs::path words_db = find_file_case_insensitive(root, "songwords.db");

    if (!songs_db.empty()) {
        sqlite3* sdb = nullptr;
        if (sqlite3_open_v2(songs_db.string().c_str(), &sdb, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK) {
            sqlite3_stmt* stmt = nullptr;
            if (sqlite3_prepare_v2(sdb, "SELECT COUNT(*) FROM song;", -1, &stmt, nullptr) == SQLITE_OK) {
                if (sqlite3_step(stmt) == SQLITE_ROW) {
                    summary.song_or_presentation_count = sqlite3_column_int(stmt, 0);
                    summary.library_count = 1;
                }
                sqlite3_finalize(stmt);
            }
            sqlite3_close_v2(sdb);
        }
    }

    for (const auto& entry : fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        const std::string ext = to_lower_copy(entry.path().extension().string());
        if (ext == ".ews" || ext == ".ewsx") ++summary.playlist_or_schedule_count;
        else if (to_lower_copy(entry.path().filename().string()) == "themes.db") ++summary.theme_count;
        else if (ext == ".mp4" || ext == ".mov" || ext == ".wmv" || ext == ".jpg" || ext == ".png") ++summary.media_count;
    }

    summary.found = (!songs_db.empty() && !words_db.empty()) || summary.playlist_or_schedule_count > 0;
    std::ostringstream oss;
    oss << "Found " << summary.song_or_presentation_count << " EasyWorship songs, "
        << summary.playlist_or_schedule_count << " schedules (.ews/.ewsx), and "
        << summary.media_count << " media files.";
    summary.summary_note = oss.str();
    return summary;
}

MigrationImportReport import_easyworship_workspace(db::Database& db, const std::string& root_dir) {
    namespace fs = std::filesystem;
    MigrationImportReport report;
    report.source_kind = "easyworship";

    std::error_code ec;
    const fs::path root(root_dir);
    if (!fs::exists(root, ec)) {
        report.error_message = "EasyWorship directory not found: " + root_dir;
        return report;
    }

    const fs::path songs_db_path = find_file_case_insensitive(root, "songs.db");
    const fs::path words_db_path = find_file_case_insensitive(root, "songwords.db");
    if (songs_db_path.empty() || words_db_path.empty()) {
        report.error_message = "Could not locate Songs.db and SongWords.db in " + root_dir;
        return report;
    }

    // Strictly READ-ONLY open — Prezent never modifies a church's existing EasyWorship database!
    sqlite3* songs_db = nullptr;
    sqlite3* words_db = nullptr;
    if (sqlite3_open_v2(songs_db_path.string().c_str(), &songs_db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
        report.error_message = "Failed to open EasyWorship Songs.db read-only.";
        return report;
    }
    if (sqlite3_open_v2(words_db_path.string().c_str(), &words_db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
        sqlite3_close_v2(songs_db);
        report.error_message = "Failed to open EasyWorship SongWords.db read-only.";
        return report;
    }

    // Index SongWords.db (song_id -> RTF lyrics blob)
    std::unordered_map<int64_t, std::string> words_by_song_id;
    {
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(words_db, "SELECT song_id, words FROM word;", -1, &stmt, nullptr) == SQLITE_OK) {
            while (sqlite3_step(stmt) == SQLITE_ROW) {
                const int64_t sid = sqlite3_column_int64(stmt, 0);
                const void* blob = sqlite3_column_blob(stmt, 1);
                const int bytes = sqlite3_column_bytes(stmt, 1);
                if (blob && bytes > 0) {
                    words_by_song_id[sid] = std::string(static_cast<const char*>(blob), static_cast<size_t>(bytes));
                }
            }
            sqlite3_finalize(stmt);
        } else {
            report.warnings.push_back("Could not query 'word' table in SongWords.db.");
        }
    }

    // Read Songs.db metadata and merge with parsed RTF lyrics
    {
        sqlite3_stmt* stmt = nullptr;
        const char* sql =
            "SELECT rowid, COALESCE(title, ''), COALESCE(author, ''), "
            "       COALESCE(copyright, ''), COALESCE(reference_number, '') "
            "FROM song ORDER BY title ASC;";
        if (sqlite3_prepare_v2(songs_db, sql, -1, &stmt, nullptr) == SQLITE_OK) {
            while (sqlite3_step(stmt) == SQLITE_ROW) {
                const int64_t sid = sqlite3_column_int64(stmt, 0);
                const std::string title = trim_str(col_str(stmt, 1));
                const std::string author = trim_str(col_str(stmt, 2));
                const std::string copyright = trim_str(col_str(stmt, 3));
                const std::string ccli = trim_str(col_str(stmt, 4));

                auto it = words_by_song_id.find(sid);
                if (title.empty() || it == words_by_song_id.end()) {
                    report.warnings.push_back("Skipped song without lyrics: " + (title.empty() ? std::to_string(sid) : title));
                    continue;
                }

                const std::string plain = rtf_to_plain_text(it->second);
                auto parsed_slides = split_lyrics_into_slides(plain);
                if (parsed_slides.empty()) {
                    report.warnings.push_back("Skipped empty lyrics for song: " + title);
                    continue;
                }

                std::vector<db::SlideInput> slides;
                slides.reserve(parsed_slides.size());
                for (const auto& s : parsed_slides) {
                    slides.push_back(db::SlideInput{s.group_label, s.group_color, s.plain_text, s.notes, ""});
                }

                if (db.import_song_item("EasyWorship", title, author, copyright, ccli, "easyworship", slides)) {
                    ++report.items_imported;
                    report.slides_imported += static_cast<int32_t>(slides.size());
                }
            }
            sqlite3_finalize(stmt);
        } else {
            report.error_message = "Could not query 'song' table in Songs.db.";
        }
    }

    sqlite3_close_v2(words_db);
    sqlite3_close_v2(songs_db);

    // Phase 2: Read-only EasyWorship Themes.db import (if present)
    const fs::path themes_db_path = find_file_case_insensitive(root, "themes.db");
    if (!themes_db_path.empty()) {
        sqlite3* tdb = nullptr;
        if (sqlite3_open_v2(themes_db_path.string().c_str(), &tdb, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK) {
            sqlite3_stmt* stmt = nullptr;
            if (sqlite3_prepare_v2(tdb, "SELECT COALESCE(title, '') FROM theme;", -1, &stmt, nullptr) == SQLITE_OK) {
                while (sqlite3_step(stmt) == SQLITE_ROW) {
                    const std::string tname = trim_str(col_str(stmt, 0));
                    if (tname.empty()) continue;
                    const std::string low = to_lower_copy(tname);
                    db::ThemeRecord theme;
                    theme.name = tname;
                    theme.layout_style = (low.find("lower") != std::string::npos)
                        ? PREZENT_THEME_LOWER_THIRD
                        : (low.find("scripture") != std::string::npos ? PREZENT_THEME_SCRIPTURE : PREZENT_THEME_FULLSCREEN);
                    theme.transparent_bg = (theme.layout_style == PREZENT_THEME_LOWER_THIRD);
                    theme.font_size_ratio = theme.transparent_bg ? 0.044f : 0.062f;
                    theme.scrim_color = theme.transparent_bg ? "#0B0D12CC" : "#00000000";
                    theme.source_origin = "easyworship";
                    if (db.upsert_theme(theme)) ++report.themes_imported;
                }
                sqlite3_finalize(stmt);
            }
            sqlite3_close_v2(tdb);
        }
    }

    report.warnings_count = static_cast<int32_t>(report.warnings.size());
    report.ok = (report.items_imported + report.themes_imported) > 0;
    return report;
}

ImportedSong parse_songselect_or_chordpro(std::string_view text, std::string_view fallback_title) {
    ImportedSong song;
    song.library_name = "Worship Songs";
    song.title = std::string(fallback_title);
    song.source_origin = "songselect";

    // Strip inline ChordPro brackets like [G], [D/F#], [Em7] while collecting metadata directives {title:...}
    std::ostringstream cleaned;
    std::istringstream iss{std::string(text)};
    std::string line;
    bool first_nonempty_is_title = true;

    while (std::getline(iss, line)) {
        const std::string t = trim_str(line);
        if (t.empty()) {
            cleaned << "\n";
            continue;
        }
        if (t.front() == '{' && t.back() == '}') {
            const std::string inner = t.substr(1, t.size() - 2);
            const size_t colon = inner.find(':');
            if (colon != std::string::npos) {
                const std::string k = to_lower_copy(trim_str(inner.substr(0, colon)));
                const std::string v = trim_str(inner.substr(colon + 1));
                if (k == "title" || k == "t") { song.title = v; first_nonempty_is_title = false; }
                else if (k == "artist" || k == "author" || k == "composer") song.author = v;
                else if (k == "copyright") song.copyright = v;
                else if (k == "ccli") song.ccli_number = v;
                else if (k == "comment" || k == "c") cleaned << v << "\n";
            }
            continue;
        }
        if (to_lower_copy(t).rfind("ccli song #", 0) == 0) {
            song.ccli_number = trim_str(t.substr(11));
            continue;
        }
        if (first_nonempty_is_title && !is_section_header(t) && fallback_title == "Untitled Song") {
            song.title = t;
            first_nonempty_is_title = false;
            continue;
        }
        first_nonempty_is_title = false;

        // Strip [Chord] brackets
        std::string stripped;
        stripped.reserve(t.size());
        bool in_chord = false;
        for (char c : t) {
            if (c == '[') { in_chord = true; continue; }
            if (c == ']') { in_chord = false; continue; }
            if (!in_chord) stripped.push_back(c);
        }
        cleaned << trim_str(stripped) << "\n";
    }

    song.slides = split_lyrics_into_slides(cleaned.str());
    return song;
}

} // namespace prezent::importers
