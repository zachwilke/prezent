#include "ecosystem/song_providers.hpp"
#include "importers/common/utf8_sanitize.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <sstream>

namespace prezent::ecosystem {

namespace {

std::string trim(std::string_view s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return std::string(s.substr(a, b - a));
}

std::string to_lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

// Text bound for the C API: valid UTF-8 (provider responses are untrusted), cut on a code-point boundary.
void write_cstr(char* dst, size_t cap, std::string src) {
    if (!dst || cap == 0) return;
    importers::sanitize_utf8(src);
    const size_t n = importers::utf8_truncated_length(src, cap - 1);
    std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

std::string url_encode(std::string_view in) {
    std::string out;
    out.reserve(in.size() * 2);
    for (unsigned char c : in) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else if (c == ' ') {
            out.push_back('+');
        } else {
            char hex[4];
            std::snprintf(hex, sizeof(hex), "%%%02X", c);
            out.append(hex);
        }
    }
    return out;
}

std::string color_for_section(std::string_view label) {
    const std::string low = to_lower(label);
    if (low.find("chorus") != std::string::npos) return "#0D9488";
    if (low.find("bridge") != std::string::npos) return "#7C3AED";
    if (low.find("pre") != std::string::npos) return "#0284C7";
    if (low.find("tag") != std::string::npos || low.find("ending") != std::string::npos || low.find("outro") != std::string::npos)
        return "#E11D48";
    return "#4F46E5";
}

bool is_section_header(std::string_view line) {
    const std::string low = to_lower(trim(line));
    if (low.empty() || low.size() > 36) return false;
    static constexpr const char* kPrefixes[] = {
        "verse", "chorus", "pre-chorus", "pre chorus", "bridge", "tag",
        "ending", "outro", "intro", "interlude", "misc", "refrain", "vamp", "channel"
    };
    for (const char* p : kPrefixes) {
        const size_t plen = std::strlen(p);
        if (low.rfind(p, 0) == 0) {
            if (low.size() == plen) return true;
            const char next = low[plen];
            if (next == ' ' || next == ':' || std::isdigit(static_cast<unsigned char>(next))) return true;
        }
    }
    return false;
}

// Auto-paginate a stanza into readable sanctuary projection slides (max 4 lines per slide)
void push_paginated_slides(
    std::vector<db::SlideInput>& out,
    const std::string& label,
    const std::vector<std::string>& lines,
    size_t max_lines_per_slide = 4) {
    if (lines.empty()) return;
    const std::string col = color_for_section(label);
    for (size_t i = 0; i < lines.size(); i += max_lines_per_slide) {
        const size_t end = std::min(lines.size(), i + max_lines_per_slide);
        std::ostringstream oss;
        for (size_t j = i; j < end; ++j) {
            if (j > i) oss << "\n";
            oss << lines[j];
        }
        db::SlideInput sl;
        sl.group_label = (i == 0) ? label : (label + " (cont.)");
        sl.group_color = col;
        sl.plain_text = oss.str();
        out.push_back(std::move(sl));
    }
}

std::string strip_lrc_timestamps(std::string_view lrc) {
    std::istringstream iss{std::string(lrc)};
    std::string line;
    std::ostringstream out;
    bool first = true;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t pos = 0;
        while (pos < line.size() && line[pos] == '[') {
            const size_t close = line.find(']', pos);
            if (close == std::string::npos) break;
            pos = close + 1;
        }
        const std::string cleaned = trim(std::string_view(line).substr(pos));
        if (!first) out << "\n";
        first = false;
        out << cleaned;
    }
    return out.str();
}

std::string parse_json_str(std::string_view s, size_t& pos) {
    while (pos < s.size() && s[pos] != '"') ++pos;
    if (pos >= s.size()) return {};
    ++pos;
    std::string out;
    while (pos < s.size()) {
        const char c = s[pos++];
        if (c == '\\' && pos < s.size()) {
            const char e = s[pos++];
            if (e == 'n') out.push_back('\n');
            else if (e == 'r') {}
            else if (e == 't') out.push_back(' ');
            else if (e == 'u' && pos + 4 <= s.size()) {
                const std::string_view h = s.substr(pos, 4);
                if (h == "2018" || h == "2019") out.push_back('\'');
                else if (h == "201c" || h == "201d" || h == "201C" || h == "201D") out.push_back('"');
                else if (h == "2013" || h == "2014") out.push_back('-');
                pos += 4;
            } else {
                out.push_back(e);
            }
        } else if (c == '"') {
            return out;
        } else {
            out.push_back(c);
        }
    }
    return out;
}

std::string extract_json_value(std::string_view obj, std::string_view key) {
    const std::string needle = "\"" + std::string(key) + "\"";
    const size_t kp = obj.find(needle);
    if (kp == std::string_view::npos) return {};
    size_t p = obj.find(':', kp + needle.size());
    if (p == std::string_view::npos) return {};
    ++p;
    while (p < obj.size() && std::isspace(static_cast<unsigned char>(obj[p]))) ++p;
    if (p >= obj.size()) return {};
    if (obj[p] == '"') return parse_json_str(obj, p);
    if (obj.substr(p, 4) == "null") return {};
    size_t e = p;
    while (e < obj.size() && obj[e] != ',' && obj[e] != '}' && obj[e] != ']') ++e;
    return trim(obj.substr(p, e - p));
}

// Calls visit(object) for each object of the top-level array until it returns false. (Collecting
// every object first let a response of millions of "{}" allocate without bound.)
template <class Visit>
void for_each_top_level_array_object(std::string_view json, Visit&& visit) {
    const size_t start_arr = json.find('[');
    if (start_arr == std::string_view::npos) return;
    int arr_depth = 0;
    int obj_depth = 0;
    bool in_str = false;
    bool esc = false;
    size_t obj_begin = 0;
    for (size_t i = start_arr; i < json.size(); ++i) {
        const char c = json[i];
        if (in_str) {
            if (esc) esc = false;
            else if (c == '\\') esc = true;
            else if (c == '"') in_str = false;
            continue;
        }
        if (c == '"') { in_str = true; continue; }
        if (c == '[') { ++arr_depth; continue; }
        if (c == ']') { if (--arr_depth == 0) break; continue; }
        if (c == '{') {
            if (arr_depth == 1 && obj_depth == 0) obj_begin = i;
            ++obj_depth;
        } else if (c == '}') {
            --obj_depth;
            if (arr_depth == 1 && obj_depth == 0) {
                if (!visit(json.substr(obj_begin, i - obj_begin + 1))) return;
            }
        }
    }
}

} // namespace

SmartPasteResult parse_smart_song_paste(std::string_view raw_text) {
    SmartPasteResult res;
    if (raw_text.size() < 12) return res;

    // 1. Check OpenLyrics XML or ChordPro or SongSelect .usr first
    if (raw_text.find("<song") != std::string_view::npos && raw_text.find("<lyrics") != std::string_view::npos) {
        if (auto p = importers::parse_openlyrics_xml(raw_text)) {
            res.detected = true;
            res.is_high_confidence_songselect = true;
            res.format_kind = "OpenLyrics XML";
            res.item = std::move(*p);
            return res;
        }
    }
    if (raw_text.find("[File]") != std::string_view::npos && raw_text.find("Words=") != std::string_view::npos) {
        if (auto p = importers::parse_songselect(raw_text)) {
            res.detected = true;
            res.is_high_confidence_songselect = true;
            res.format_kind = "SongSelect (.usr)";
            res.item = std::move(*p);
            return res;
        }
    }
    if (raw_text.find("{title:") != std::string_view::npos ||
        raw_text.find("{t:") != std::string_view::npos ||
        raw_text.find("{soc}") != std::string_view::npos ||
        raw_text.find("{start_of_chorus}") != std::string_view::npos) {
        if (auto p = importers::parse_chordpro(raw_text)) {
            res.detected = true;
            res.is_high_confidence_songselect = true;
            res.format_kind = "ChordPro";
            res.item = std::move(*p);
            return res;
        }
    }

    // 2. Rich SongSelect Copy Lyrics / Plain Worship Lyrics Parser
    importers::ParsedEcosystemItem item;
    item.source_origin = "songselect";

    std::istringstream iss{std::string(raw_text)};
    std::string line;
    bool got_title = false;
    bool in_footer = false;
    bool saw_ccli_tag = false;
    bool saw_section_header = false;
    int verse_auto_num = 1;
    std::string current_label = "Verse 1";
    std::vector<std::string> stanza_lines;

    auto flush = [&]() {
        if (stanza_lines.empty()) return;
        push_paginated_slides(item.slides, current_label, stanza_lines, 4);
        stanza_lines.clear();
    };

    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string t = trim(line);

        if (t.empty()) {
            flush();
            if (!saw_section_header && !item.slides.empty()) {
                current_label = "Verse " + std::to_string(++verse_auto_num);
            }
            continue;
        }

        const std::string low = to_lower(t);

        // SongSelect CCLI footer detection
        if (low.rfind("ccli song #", 0) == 0 || low.rfind("ccli #", 0) == 0 || low.rfind("ccli song number", 0) == 0) {
            flush();
            in_footer = true;
            saw_ccli_tag = true;
            std::string digits;
            for (char c : t) {
                if (std::isdigit(static_cast<unsigned char>(c))) digits.push_back(c);
            }
            if (!digits.empty()) item.ccli_number = digits;
            continue;
        }

        if (low.rfind("for use solely", 0) == 0 ||
            low.rfind("ccli license", 0) == 0 ||
            low.find("songselect") != std::string::npos ||
            low.find("www.ccli.com") != std::string::npos) {
            flush();
            in_footer = true;
            saw_ccli_tag = true;
            continue;
        }

        if (t.rfind("©", 0) == 0 || low.rfind("(c)", 0) == 0 || low.rfind("copyright", 0) == 0) {
            flush();
            in_footer = true;
            if (item.copyright.empty()) item.copyright = t;
            continue;
        }

        if (in_footer) {
            // The line immediately following "CCLI Song # ..." on SongSelect is the pipe-separated Author list!
            if (item.author.empty() && t.size() < 160) {
                item.author = t;
            }
            continue;
        }

        if (is_section_header(t)) {
            flush();
            saw_section_header = true;
            current_label = t;
            if (!current_label.empty() && current_label.back() == ':') current_label.pop_back();
            continue;
        }

        if (!got_title && item.slides.empty() && stanza_lines.empty() && !saw_section_header && t.size() <= 96) {
            item.title = t;
            got_title = true;
            continue;
        }

        stanza_lines.push_back(t);
    }
    flush();

    if (item.slides.empty()) return res;
    if (item.title.empty()) item.title = "Imported Song";
    importers::sanitize_utf8(item.title);
    importers::sanitize_utf8(item.author);
    importers::sanitize_utf8(item.copyright);
    importers::sanitize_slides_utf8(item.slides);

    res.detected = true;
    res.is_high_confidence_songselect = saw_ccli_tag || (saw_section_header && item.slides.size() >= 2);
    res.format_kind = saw_ccli_tag ? "SongSelect" : (saw_section_header ? "Worship Lyrics" : "Plain Lyrics");
    if (!saw_ccli_tag) item.source_origin = "smart_paste";
    res.item = std::move(item);
    return res;
}

importers::FormatImportReport import_smart_song_paste(
    db::ImportSink& db,
    const std::string& schedule_id,
    std::string_view raw_text,
    bool add_to_schedule) {
    importers::FormatImportReport rep;
    auto parsed = parse_smart_song_paste(raw_text);
    if (!parsed.detected || parsed.item.slides.empty()) {
        rep.message = "Clipboard text does not appear to contain formatted song lyrics.";
        return rep;
    }

    rep.format_detected = parsed.format_kind;
    const std::string lib_name = (parsed.format_kind.find("SongSelect") != std::string::npos)
        ? "SongSelect Imports"
        : "Songs";

    if (auto id = db.import_song_item(
            lib_name,
            parsed.item.title,
            parsed.item.author,
            parsed.item.copyright,
            parsed.item.ccli_number,
            parsed.item.source_origin,
            parsed.item.slides)) {
        if (add_to_schedule && !schedule_id.empty()) {
            db.add_item_to_schedule(schedule_id, *id, -1);
        }
        rep.ok = true;
        rep.items_imported = 1;
        rep.slides_imported = static_cast<int32_t>(parsed.item.slides.size());
        rep.first_item_id = *id;
        rep.message = "Imported '" + parsed.item.title + "' (" + std::to_string(rep.slides_imported) + " slides" +
                      (parsed.item.ccli_number.empty() ? "" : (", CCLI #" + parsed.item.ccli_number)) + ").";
    } else {
        rep.message = "Failed to store song in database.";
    }
    return rep;
}

std::string build_online_song_search_url(std::string_view provider, std::string_view query) {
    const std::string q = trim(query);
    if (q.empty()) return {};
    if (provider == "lrclib") {
        return "https://lrclib.net/api/search?q=" + url_encode(q);
    }
    if (provider == "hymnary") {
        return "https://hymnary.org/api/scripture?reference=" + url_encode(q);
    }
    return {};
}

std::vector<PrezentOnlineSongHit> parse_online_song_search_json(
    std::string_view provider,
    std::string_view json,
    size_t max_hits) {
    std::vector<PrezentOnlineSongHit> hits;
    if (json.empty() || max_hits == 0) return hits;

    if (provider == "lrclib") {
        for_each_top_level_array_object(json, [&](std::string_view obj) {
            const std::string title = extract_json_value(obj, "trackName");
            const std::string artist = extract_json_value(obj, "artistName");
            std::string lyrics = extract_json_value(obj, "plainLyrics");
            if (lyrics.empty()) {
                const std::string synced = extract_json_value(obj, "syncedLyrics");
                if (!synced.empty()) lyrics = strip_lrc_timestamps(synced);
            }
            if (title.empty() || lyrics.empty()) return true;

            PrezentOnlineSongHit h{};
            write_cstr(h.provider, sizeof(h.provider), "lrclib");
            write_cstr(h.external_id, sizeof(h.external_id), extract_json_value(obj, "id"));
            write_cstr(h.title, sizeof(h.title), title);
            write_cstr(h.author, sizeof(h.author), artist);
            write_cstr(h.copyright, sizeof(h.copyright), "Requires church CCLI license for copyrighted projection");
            h.is_public_domain = 0;
            write_cstr(h.preview_lyrics, sizeof(h.preview_lyrics), lyrics);
            hits.push_back(h);
            return hits.size() < max_hits;
        });
        return hits;
    }

    if (provider == "hymnary") {
        // Hymnary scripture API returns: { "Hymn Title": { "author": "...", "number of hymnals": "42", ... }, ... }
        const size_t open = json.find('{');
        if (open == std::string_view::npos) return hits;

        size_t pos = open + 1;
        while (pos < json.size() && hits.size() < max_hits) {
            while (pos < json.size() && (std::isspace(static_cast<unsigned char>(json[pos])) || json[pos] == ',')) ++pos;
            if (pos >= json.size() || json[pos] == '}') break;
            if (json[pos] != '"') break;
            const std::string hymn_title = parse_json_str(json, pos);

            const size_t obj_start = json.find('{', pos);
            if (obj_start == std::string_view::npos) break;
            int depth = 0;
            bool in_str = false;
            bool esc = false;
            size_t obj_end = obj_start;
            for (size_t i = obj_start; i < json.size(); ++i) {
                const char c = json[i];
                if (in_str) {
                    if (esc) esc = false;
                    else if (c == '\\') esc = true;
                    else if (c == '"') in_str = false;
                    continue;
                }
                if (c == '"') { in_str = true; continue; }
                if (c == '{') ++depth;
                else if (c == '}') {
                    if (--depth == 0) { obj_end = i; break; }
                }
            }
            if (obj_end <= obj_start) break;

            const std::string_view obj = json.substr(obj_start, obj_end - obj_start + 1);
            const std::string author = extract_json_value(obj, "author");
            const std::string text_link = extract_json_value(obj, "text link");
            const std::string hymnals = extract_json_value(obj, "number of hymnals");

            PrezentOnlineSongHit h{};
            write_cstr(h.provider, sizeof(h.provider), "hymnary");
            write_cstr(h.external_id, sizeof(h.external_id), text_link);
            write_cstr(h.title, sizeof(h.title), hymn_title);
            write_cstr(h.author, sizeof(h.author), author);
            write_cstr(h.copyright, sizeof(h.copyright), "Hymnary.org reference (" + hymnals + " hymnals)");
            h.is_public_domain = 1;
            write_cstr(h.preview_lyrics, sizeof(h.preview_lyrics),
                       hymn_title + (author.empty() ? "" : ("\nBy " + author)));
            hits.push_back(h);

            pos = obj_end + 1;
        }
    }
    return hits;
}

std::optional<std::string> import_online_song_hit(
    db::ImportSink& db,
    const std::string& schedule_id,
    const PrezentOnlineSongHit& hit,
    bool add_to_schedule) {
    const std::string title(hit.title);
    const std::string lyrics(hit.preview_lyrics);
    if (title.empty() || lyrics.empty()) return std::nullopt;

    std::vector<db::SlideInput> slides;
    std::istringstream iss{lyrics};
    std::string line;
    std::vector<std::string> stanza;
    int vnum = 1;
    std::string cur_label = "Verse 1";

    auto flush = [&]() {
        if (stanza.empty()) return;
        push_paginated_slides(slides, cur_label, stanza, 4);
        stanza.clear();
    };

    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string t = trim(line);
        if (t.empty()) {
            flush();
            if (!slides.empty()) cur_label = "Verse " + std::to_string(++vnum);
            continue;
        }
        if (is_section_header(t)) {
            flush();
            cur_label = t;
            continue;
        }
        stanza.push_back(t);
    }
    flush();

    if (slides.empty()) return std::nullopt;
    importers::sanitize_slides_utf8(slides);

    // The hit comes back through the C API as fixed char arrays, possibly cut mid-character.
    const auto clean = [](std::string text) {
        importers::sanitize_utf8(text);
        return text;
    };
    const std::string provider(hit.provider);
    const std::string lib_name = hit.is_public_domain ? "Public Domain Hymnal" : "Online Song Imports";
    auto id = db.import_song_item(
        lib_name,
        clean(title),
        clean(hit.author),
        clean(hit.copyright),
        clean(hit.ccli_number),
        clean(provider.empty() ? "online" : provider),
        slides);
    if (id && add_to_schedule && !schedule_id.empty()) {
        db.add_item_to_schedule(schedule_id, *id, -1);
    }
    return id;
}

} // namespace prezent::ecosystem
