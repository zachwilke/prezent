#include "ecosystem/pco_sync.hpp"
#include "importers/formats/ecosystem_importers.hpp"
#include "importers/common/utf8_sanitize.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <sstream>
#include <unordered_map>
#include <vector>

namespace prezent::ecosystem {

namespace {

std::string url_encode(std::string_view in) {
    std::string out;
    out.reserve(in.size() * 2);
    for (unsigned char c : in) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            char hex[4];
            std::snprintf(hex, sizeof(hex), "%%%02X", c);
            out.append(hex);
        }
    }
    return out;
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
            else if (e == 't') out.push_back('\t');
            else if (e == 'r') {}
            else out.push_back(e);
        } else if (c == '"') {
            return out;
        } else {
            out.push_back(c);
        }
    }
    return out;
}

std::string find_str_or_num_field(std::string_view obj, std::string_view key) {
    const std::string needle = "\"" + std::string(key) + "\"";
    size_t p = obj.find(needle);
    if (p == std::string_view::npos) return {};
    p = obj.find(':', p + needle.size());
    if (p == std::string_view::npos) return {};
    ++p;
    while (p < obj.size() && std::isspace(static_cast<unsigned char>(obj[p]))) ++p;
    if (p >= obj.size()) return {};
    if (obj[p] == '"') return parse_json_str(obj, p);
    if (std::isdigit(static_cast<unsigned char>(obj[p]))) {
        size_t e = p;
        while (e < obj.size() && std::isdigit(static_cast<unsigned char>(obj[e]))) ++e;
        return std::string(obj.substr(p, e - p));
    }
    return {};
}

std::string find_rel_id(std::string_view obj, std::string_view rel_name) {
    const std::string needle = "\"" + std::string(rel_name) + "\"";
    const size_t p = obj.find(needle);
    if (p == std::string_view::npos) return {};
    const size_t id_pos = obj.find("\"id\"", p);
    if (id_pos == std::string_view::npos || id_pos - p > 180) return {};
    return find_str_or_num_field(obj.substr(id_pos, std::min<size_t>(100, obj.size() - id_pos)), "id");
}

std::vector<std::string_view> extract_array_objects(std::string_view json, std::string_view key) {
    std::vector<std::string_view> objs;
    const std::string needle = "\"" + std::string(key) + "\"";
    const size_t kp = json.find(needle);
    if (kp == std::string_view::npos) return objs;
    const size_t arr = json.find('[', kp + needle.size());
    if (arr == std::string_view::npos) return objs;

    int arr_depth = 0;
    int obj_depth = 0;
    bool in_str = false;
    bool esc = false;
    size_t start = 0;
    for (size_t i = arr; i < json.size(); ++i) {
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
            if (arr_depth == 1 && obj_depth == 0) start = i;
            ++obj_depth;
        } else if (c == '}') {
            --obj_depth;
            if (arr_depth == 1 && obj_depth == 0) {
                objs.push_back(json.substr(start, i - start + 1));
            }
        }
    }
    return objs;
}

// A service plan has a few dozen items. Every item becomes a library row plus a schedule row, so
// an unbounded payload would stall the operator for minutes of database writes.
constexpr int32_t kMaxPlanItems = 500;

} // namespace

std::string build_pco_oauth_authorize_url(
    std::string_view client_id,
    std::string_view redirect_uri,
    std::string_view code_challenge,
    std::string_view state) {
    std::ostringstream oss;
    oss << "https://api.planningcenteronline.com/oauth/authorize"
        << "?client_id=" << url_encode(client_id)
        << "&redirect_uri=" << url_encode(redirect_uri)
        << "&response_type=code"
        << "&scope=services"
        << "&code_challenge=" << url_encode(code_challenge)
        << "&code_challenge_method=S256"
        << "&state=" << url_encode(state);
    return oss.str();
}

PcoSyncReport import_pco_plan_json(
    db::ImportSink& db,
    const std::string& schedule_id,
    std::string_view pco_json) {
    PcoSyncReport rep;
    if (pco_json.empty() || pco_json.find('{') == std::string_view::npos) {
        rep.message = "Invalid or empty Planning Center JSON payload.";
        return rep;
    }

    rep.plan_title = find_str_or_num_field(pco_json, "plan_title");
    importers::sanitize_utf8(rep.plan_title);
    if (rep.plan_title.empty()) rep.plan_title = "Planning Center Plan";

    struct PcoSong {
        std::string title;
        std::string author;
        std::string copyright;
        std::string ccli;
    };
    std::unordered_map<std::string, PcoSong> songs;
    std::unordered_map<std::string, std::string> arrangement_lyrics;

    for (const auto inc : extract_array_objects(pco_json, "included")) {
        const std::string type = find_str_or_num_field(inc, "type");
        const std::string id = find_str_or_num_field(inc, "id");
        if (id.empty()) continue;

        if (type == "Song") {
            PcoSong s;
            s.title = find_str_or_num_field(inc, "title");
            s.author = find_str_or_num_field(inc, "author");
            s.copyright = find_str_or_num_field(inc, "copyright");
            s.ccli = find_str_or_num_field(inc, "ccli_number");
            songs[id] = std::move(s);
        } else if (type == "Arrangement") {
            std::string lyrics = find_str_or_num_field(inc, "lyrics");
            if (lyrics.empty()) lyrics = find_str_or_num_field(inc, "chord_chart");
            arrangement_lyrics[id] = std::move(lyrics);
        }
    }

    const auto items = extract_array_objects(pco_json, "data");
    for (const auto item : items) {
        if (rep.items_imported >= kMaxPlanItems) break;
        const std::string item_type = find_str_or_num_field(item, "item_type");
        if (item_type == "header") continue;

        const std::string title = find_str_or_num_field(item, "title");
        const std::string desc = find_str_or_num_field(item, "description");
        const std::string song_id = find_rel_id(item, "song");
        const std::string arr_id = find_rel_id(item, "arrangement");

        std::string final_title = title;
        std::string author;
        std::string copyright;
        std::string ccli;
        std::vector<db::SlideInput> slides;

        if (auto sit = songs.find(song_id); sit != songs.end()) {
            if (final_title.empty()) final_title = sit->second.title;
            author = sit->second.author;
            copyright = sit->second.copyright;
            ccli = sit->second.ccli;
        }
        if (auto ait = arrangement_lyrics.find(arr_id); ait != arrangement_lyrics.end() && !ait->second.empty()) {
            if (auto parsed = importers::parse_chordpro(ait->second, final_title)) {
                slides = std::move(parsed->slides);
            }
        }
        if (slides.empty()) {
            slides.push_back(db::SlideInput{
                item_type == "song" ? "Verse 1" : "Slide 1",
                item_type == "song" ? "#4F46E5" : "#0284C7",
                desc.empty() ? final_title : desc,
                "Synced from Planning Center Services",
                ""
            });
        }

        if (final_title.empty()) continue;
        importers::sanitize_utf8(final_title);
        importers::sanitize_utf8(author);
        importers::sanitize_utf8(copyright);
        importers::sanitize_utf8(ccli);
        importers::sanitize_slides_utf8(slides);

        if (auto new_id = db.import_song_item("Planning Center Services", final_title, author, copyright, ccli, "pco", slides)) {
            if (!schedule_id.empty()) {
                db.add_item_to_schedule(schedule_id, *new_id, -1);
            }
            rep.items_imported += 1;
            if (!song_id.empty() || item_type == "song") rep.songs_imported += 1;
        }
    }

    rep.ok = rep.items_imported > 0;
    rep.message = rep.ok
        ? ("Synced " + std::to_string(rep.items_imported) + " Planning Center plan item(s) (" +
           std::to_string(rep.songs_imported) + " song(s)).")
        : "No Planning Center plan items found in JSON payload.";
    return rep;
}

} // namespace prezent::ecosystem
