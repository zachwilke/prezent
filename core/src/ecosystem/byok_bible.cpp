#include "ecosystem/byok_bible.hpp"
#include "scripture/reference_parser.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <sstream>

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

std::string trim(std::string_view s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return std::string(s.substr(a, b - a));
}

// USFM 3-letter book IDs (1..66) for API.Bible passage IDs
const char* usfm_code_for_book(int32_t book_num) {
    static constexpr std::array<const char*, 66> kCodes = {
        "GEN","EXO","LEV","NUM","DEU","JOS","JDG","RUT","1SA","2SA","1KI","2KI","1CH","2CH","EZR","NEH","EST",
        "JOB","PSA","PRO","ECC","SNG","ISA","JER","LAM","EZK","DAN","HOS","JOL","AMO","OBA","JON","MIC","NAM",
        "HAB","ZEP","HAG","ZEC","MAL",
        "MAT","MRK","LUK","JHN","ACT","ROM","1CO","2CO","GAL","EPH","PHP","COL","1TH","2TH","1TI","2TI","TIT",
        "PHM","HEB","JAS","1PE","2PE","1JN","2JN","3JN","JUD","REV"
    };
    if (book_num < 1 || book_num > 66) return "JHN";
    return kCodes[static_cast<size_t>(book_num - 1)];
}

std::string extract_json_string(std::string_view json, std::string_view key) {
    const std::string needle = "\"" + std::string(key) + "\"";
    const size_t kp = json.find(needle);
    if (kp == std::string_view::npos) return {};
    size_t p = json.find(':', kp + needle.size());
    if (p == std::string_view::npos) return {};
    ++p;
    while (p < json.size() && (std::isspace(static_cast<unsigned char>(json[p])) || json[p] == '[')) ++p;
    if (p >= json.size() || json[p] != '"') return {};
    ++p;
    std::string out;
    while (p < json.size()) {
        const char c = json[p++];
        if (c == '\\' && p < json.size()) {
            const char e = json[p++];
            if (e == 'n') out.push_back(' ');
            else if (e == 'r') {}
            else if (e == 't') out.push_back(' ');
            else if (e == 'u' && p + 4 <= json.size()) {
                // Handle common Unicode escapes like \u2013 (en-dash) / \u2014 / \u201c / \u201d
                const std::string_view hex = json.substr(p, 4);
                if (hex == "2013" || hex == "2014") out.push_back('-');
                else if (hex == "2018" || hex == "2019") out.push_back('\'');
                else if (hex == "201c" || hex == "201d" || hex == "201C" || hex == "201D") out.push_back('"');
                p += 4;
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

std::string strip_html(std::string_view in) {
    std::string out;
    out.reserve(in.size());
    bool in_tag = false;
    for (char c : in) {
        if (c == '<') { in_tag = true; continue; }
        if (c == '>') { in_tag = false; out.push_back(' '); continue; }
        if (!in_tag) out.push_back(c);
    }
    return trim(out);
}

// Normalize en-dash / em-dash (UTF-8 E2 80 93 / E2 80 94) to ASCII '-' for parse_reference
std::string normalize_dashes(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (i + 2 < s.size() &&
            static_cast<unsigned char>(s[i]) == 0xE2 &&
            static_cast<unsigned char>(s[i + 1]) == 0x80 &&
            (static_cast<unsigned char>(s[i + 2]) == 0x93 || static_cast<unsigned char>(s[i + 2]) == 0x94)) {
            out.push_back('-');
            i += 2;
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

std::vector<db::BibleVerseInput> split_bracketed_verses(
    const scripture::ParsedReference& ref,
    std::string_view raw_text) {
    std::vector<db::BibleVerseInput> verses;

    size_t pos = 0;
    int32_t current_v = 0;
    std::string current_buf;

    auto flush = [&]() {
        const std::string t = trim(current_buf);
        if (current_v > 0 && !t.empty()) {
            verses.push_back(db::BibleVerseInput{ref.book_num, ref.chapter, current_v, t});
        }
        current_buf.clear();
    };

    while (pos < raw_text.size()) {
        if (raw_text[pos] == '[') {
            size_t end = pos + 1;
            int32_t num = 0;
            bool has_digits = false;
            while (end < raw_text.size() && std::isdigit(static_cast<unsigned char>(raw_text[end]))) {
                num = num * 10 + (raw_text[end] - '0');
                has_digits = true;
                ++end;
            }
            if (has_digits && end < raw_text.size() && raw_text[end] == ']') {
                flush();
                current_v = num;
                pos = end + 1;
                continue;
            }
        }
        current_buf.push_back(raw_text[pos++]);
    }
    flush();

    // Fallback: single-verse response without [N] markers
    if (verses.empty()) {
        const std::string t = trim(raw_text);
        if (!t.empty()) {
            verses.push_back(db::BibleVerseInput{ref.book_num, ref.chapter, std::max(1, ref.verse_start), t});
        }
    }
    return verses;
}

} // namespace

std::string build_byok_bible_url(
    std::string_view provider,
    std::string_view bible_id,
    std::string_view reference_query) {
    if (provider == "esv") {
        return "https://api.esv.org/v3/passage/text/?q=" + url_encode(reference_query) +
               "&include-verse-numbers=true&include-headings=false&include-footnotes=false&include-passage-references=false";
    }
    if (provider == "api_bible") {
        std::string passage_id(reference_query);
        if (auto parsed = scripture::parse_reference(reference_query)) {
            const std::string code = usfm_code_for_book(parsed->book_num);
            if (parsed->verse_start > 0 && parsed->verse_end > parsed->verse_start) {
                passage_id = code + "." + std::to_string(parsed->chapter) + "." + std::to_string(parsed->verse_start) +
                             "-" + code + "." + std::to_string(parsed->chapter) + "." + std::to_string(parsed->verse_end);
            } else if (parsed->verse_start > 0) {
                passage_id = code + "." + std::to_string(parsed->chapter) + "." + std::to_string(parsed->verse_start);
            } else {
                passage_id = code + "." + std::to_string(parsed->chapter);
            }
        }
        return "https://api.scripture.api.bible/v1/bibles/" + url_encode(bible_id) +
               "/passages/" + url_encode(passage_id) +
               "?content-type=text&include-notes=false&include-titles=false&include-chapter-numbers=false&include-verse-numbers=true";
    }
    return {};
}

scripture::BibleImportReport ingest_byok_bible_json(
    db::Database& db,
    std::string_view provider,
    std::string_view bible_abbrev,
    std::string_view response_json) {
    scripture::BibleImportReport rep;
    rep.format_detected = (provider == "esv") ? "BYOK-ESV" : "BYOK-APIBible";

    if (response_json.empty()) {
        rep.error_message = "Empty BYOK Bible API response.";
        return rep;
    }

    std::string ref_str;
    std::string passage_text;
    std::string abbrev(bible_abbrev);
    std::string full_name;
    std::string license;

    if (provider == "esv") {
        ref_str = normalize_dashes(extract_json_string(response_json, "canonical"));
        passage_text = extract_json_string(response_json, "passages");
        if (abbrev.empty()) abbrev = "ESV";
        full_name = "English Standard Version (BYOK)";
        license = "Crossway ESV API (User Key)";
    } else if (provider == "api_bible") {
        ref_str = normalize_dashes(extract_json_string(response_json, "reference"));
        passage_text = strip_html(extract_json_string(response_json, "content"));
        if (abbrev.empty()) abbrev = "NIV";
        full_name = abbrev + " (API.Bible BYOK)";
        license = "API.Bible (User Key)";
    } else {
        rep.error_message = "Unsupported BYOK Bible provider (use 'esv' or 'api_bible').";
        return rep;
    }

    auto parsed_ref = scripture::parse_reference(ref_str);
    if (!parsed_ref) {
        rep.error_message = "Unable to parse scripture reference from BYOK API response: " + ref_str;
        return rep;
    }

    auto verses = split_bracketed_verses(*parsed_ref, passage_text);
    if (verses.empty()) {
        rep.error_message = "No verse text extracted from BYOK API response.";
        return rep;
    }

    const int32_t inserted = db.upsert_bible_verses_incremental(
        abbrev, full_name, "en", license, "User BYOK API Cache", verses);
    rep.ok = inserted > 0;
    rep.verses_imported = inserted;
    rep.abbreviation = abbrev;
    if (!rep.ok) rep.error_message = "Failed to cache BYOK verses in SQLite.";
    return rep;
}

} // namespace prezent::ecosystem
