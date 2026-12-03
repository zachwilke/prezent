#include "ecosystem/byok_bible.hpp"
#include "importers/common/utf8_sanitize.hpp"
#include "scripture/reference_parser.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <unordered_map>

namespace prezent::ecosystem {

namespace {

// One API response / pasted passage is a chapter or less: a few KB of text and at most 176 verses.
constexpr size_t kMaxPassageBytes = 8 * 1024 * 1024;
constexpr size_t kMaxPassageVerses = 2000;

void write_cstr(char* dst, size_t cap, std::string_view src) {
    if (!dst || cap == 0) return;
    const size_t n = importers::utf8_truncated_length(src, cap - 1);  // never cut a UTF-8 sequence in half
    std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

std::string to_upper(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return out;
}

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

std::string collapse_spaces(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    bool prev_sp = false;
    for (char c : s) {
        const bool sp = std::isspace(static_cast<unsigned char>(c)) != 0;
        if (sp) {
            if (!prev_sp && !out.empty()) out.push_back(' ');
            prev_sp = true;
        } else {
            out.push_back(c);
            prev_sp = false;
        }
    }
    if (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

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

struct CanonicalTranslationMeta {
    const char* abbrev;
    const char* name;
    const char* provider;
    const char* default_api_id;
    const char* copyright_notice;
    bool is_public_domain;
    bool requires_api_key;
};

constexpr std::array<CanonicalTranslationMeta, 7> kCanonicalTranslations = {{
    {"BSB",  "Berean Standard Bible (CC0)",   "offline",   "",                     "Public Domain (CC0 1.0)", true,  false},
    {"ESV",  "English Standard Version",      "esv",       "esv",                  "Crossway Bibles (BYOK ESV API)", false, true},
    {"NIV",  "New International Version",     "api_bible", "78a9f6124f344018-01",  "Biblica, Inc. (BYOK API.Bible)", false, true},
    {"NLT",  "New Living Translation",        "nlt",       "NLT",                  "Tyndale House Foundation (NLT API)", false, false},
    {"NASB", "New American Standard Bible",   "api_bible", "a761ca71e0b3ddcf-01",  "The Lockman Foundation (BYOK API.Bible)", false, true},
    {"WEB",  "World English Bible",           "offline",   "",                     "Public Domain", true,  false},
    {"KJV",  "King James Version",            "api_bible", "de4e12af7f28f599-02",  "Public Domain (Offline / API.Bible)", true,  false}
}};

const CanonicalTranslationMeta* lookup_canonical_meta(std::string_view abbrev) {
    const std::string up = to_upper(abbrev);
    for (const auto& m : kCanonicalTranslations) {
        if (up == m.abbrev) return &m;
    }
    return nullptr;
}

std::string resolve_api_bible_id(std::string_view bible_id_or_abbrev) {
    const std::string up = to_upper(bible_id_or_abbrev);
    if (up == "NIV") return "78a9f6124f344018-01";
    if (up == "NASB" || up == "NASB95" || up == "NASB2020") return "a761ca71e0b3ddcf-01";
    if (up == "KJV") return "de4e12af7f28f599-02";
    if (up == "WEB") return "9879dbb7cfe39e4d-04";
    return std::string(bible_id_or_abbrev);
}

std::string decode_entities(std::string_view in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '&') {
            if (in.substr(i, 5) == "&amp;") { out.push_back('&'); i += 4; continue; }
            if (in.substr(i, 4) == "&lt;") { out.push_back('<'); i += 3; continue; }
            if (in.substr(i, 4) == "&gt;") { out.push_back('>'); i += 3; continue; }
            if (in.substr(i, 6) == "&quot;") { out.push_back('"'); i += 5; continue; }
            if (in.substr(i, 6) == "&apos;") { out.push_back('\''); i += 5; continue; }
            if (in.substr(i, 6) == "&nbsp;") { out.push_back(' '); i += 5; continue; }
            if (in.substr(i, 7) == "&ldquo;" || in.substr(i, 7) == "&rdquo;") { out.push_back('"'); i += 6; continue; }
            if (in.substr(i, 7) == "&lsquo;" || in.substr(i, 7) == "&rsquo;") { out.push_back('\''); i += 6; continue; }
            if (in.substr(i, 7) == "&mdash;" || in.substr(i, 7) == "&ndash;") { out.push_back('-'); i += 6; continue; }
        }
        out.push_back(in[i]);
    }
    return out;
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
    return collapse_spaces(decode_entities(out));
}

// Strip Tyndale NLT footnote spans (<span class="tn">...</span> and <a class="a-tn">...</a>) cleanly
std::string strip_nlt_footnotes(std::string_view html) {
    std::string out;
    out.reserve(html.size());
    // Once a terminator is not found it is absent for the rest of the text: never search for it
    // again (a run of unterminated "<h3" made every one of them scan to the end).
    bool span_end_missing = false;
    bool a_end_missing = false;
    bool h_end_missing = false;
    size_t i = 0;
    while (i < html.size()) {
        if (!span_end_missing && html.substr(i, 16) == "<span class=\"tn\"") {
            const size_t end = html.find("</span>", i + 16);
            if (end != std::string_view::npos) { i = end + 7; continue; }
            span_end_missing = true;
        }
        if (!a_end_missing && html.substr(i, 15) == "<a class=\"a-tn\"") {
            const size_t end = html.find("</a>", i + 15);
            if (end != std::string_view::npos) { i = end + 4; continue; }
            a_end_missing = true;
        }
        if (!h_end_missing && (html.substr(i, 3) == "<h2" || html.substr(i, 3) == "<h3")) {
            const size_t end = html.find("</h", i + 3);
            if (end != std::string_view::npos) {
                const size_t gt = html.find('>', end);
                if (gt != std::string_view::npos) { i = gt + 1; continue; }
            }
            h_end_missing = true;
        }
        out.push_back(html[i++]);
    }
    return out;
}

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
        const std::string t = collapse_spaces(current_buf);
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
                if (num < 100000) num = num * 10 + (raw_text[end] - '0');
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

    if (verses.empty()) {
        const std::string t = collapse_spaces(raw_text);
        if (!t.empty()) {
            verses.push_back(db::BibleVerseInput{ref.book_num, ref.chapter, std::max(1, ref.verse_start), t});
        }
    }
    return verses;
}

// Parses Tyndale api.nlt.to HTML (<verse_export orig="jhn_3_16" ...> ... <span class="vn">16</span> ...)
std::vector<db::BibleVerseInput> parse_nlt_html_passages(std::string_view html) {
    std::vector<db::BibleVerseInput> verses;

    // Strategy A: <verse_export ... bk="John" ch="3" vn="16"> or orig="jhn_3_16"
    size_t pos = 0;
    while ((pos = html.find("<verse_export", pos)) != std::string_view::npos) {
        const size_t gt = html.find('>', pos);
        if (gt == std::string_view::npos) break;
        const size_t close = html.find("</verse_export>", gt + 1);
        if (close == std::string_view::npos) break;

        const std::string_view tag = html.substr(pos, gt - pos);
        auto attr = [&](std::string_view name) -> std::string {
            const std::string needle = std::string(name) + "=\"";
            const size_t ap = tag.find(needle);
            if (ap == std::string_view::npos) return {};
            const size_t s = ap + needle.size();
            const size_t e = tag.find('"', s);
            return (e == std::string_view::npos) ? std::string{} : std::string(tag.substr(s, e - s));
        };

        std::string bk = attr("bk");
        std::string ch = attr("ch");
        std::string vn = attr("vn");
        if (bk.empty()) {
            const std::string orig = attr("orig"); // e.g. "jhn_3_16"
            const size_t u1 = orig.find('_');
            const size_t u2 = (u1 != std::string::npos) ? orig.find('_', u1 + 1) : std::string::npos;
            if (u1 != std::string::npos && u2 != std::string::npos) {
                bk = orig.substr(0, u1);
                ch = orig.substr(u1 + 1, u2 - u1 - 1);
                vn = orig.substr(u2 + 1);
            }
        }

        if (!bk.empty() && !ch.empty() && !vn.empty()) {
            if (auto parsed = scripture::parse_reference(bk + " " + ch + ":" + vn)) {
                std::string inner = strip_nlt_footnotes(html.substr(gt + 1, close - (gt + 1)));
                // Strip leading <span class="vn">16</span>
                const size_t vn_pos = inner.find("<span class=\"vn\">");
                if (vn_pos != std::string::npos) {
                    const size_t vn_end = inner.find("</span>", vn_pos);
                    if (vn_end != std::string::npos) inner.erase(vn_pos, (vn_end + 7) - vn_pos);
                }
                const std::string text = strip_html(inner);
                if (!text.empty()) {
                    verses.push_back(db::BibleVerseInput{parsed->book_num, parsed->chapter, parsed->verse_start, text});
                }
            }
        }
        pos = close + 15;
    }

    if (!verses.empty()) return verses;

    // Strategy B: Fallback <h2 class="bk_ch_vs_header">John 3:16-17, NLT</h2> + <span class="vn">16</span>
    const size_t h2 = html.find("<h2");
    std::optional<scripture::ParsedReference> header_ref;
    if (h2 != std::string_view::npos) {
        const size_t h2_gt = html.find('>', h2);
        const size_t h2_end = html.find("</h2>", h2_gt);
        if (h2_gt != std::string_view::npos && h2_end != std::string_view::npos) {
            std::string htxt = normalize_dashes(strip_html(html.substr(h2_gt + 1, h2_end - h2_gt - 1)));
            const size_t comma = htxt.find(',');
            if (comma != std::string::npos) htxt = htxt.substr(0, comma);
            header_ref = scripture::parse_reference(htxt);
        }
    }

    if (header_ref) {
        const std::string cleaned = strip_nlt_footnotes(html);
        // Convert <span class="vn">N</span> into [N] so split_bracketed_verses handles it cleanly!
        // (Built in one pass: an in-place replace per span is quadratic.)
        std::string bracketed;
        bracketed.reserve(cleaned.size());
        size_t p = 0;
        while (true) {
            const size_t open = cleaned.find("<span class=\"vn\">", p);
            const size_t end = (open == std::string::npos) ? open : cleaned.find("</span>", open);
            if (end == std::string::npos) break;
            bracketed.append(cleaned, p, open - p);
            bracketed += " [" + trim(std::string_view(cleaned).substr(open + 17, end - (open + 17))) + "] ";
            p = end + 7;
        }
        bracketed.append(cleaned, p, std::string::npos);
        return split_bracketed_verses(*header_ref, strip_html(bracketed));
    }

    return verses;
}

} // namespace

std::vector<PrezentBibleTranslationSummary> list_bible_translations(const db::Database& db) {
    std::unordered_map<std::string, db::InstalledBibleRecord> installed_map;
    for (const auto& rec : db.list_installed_bibles()) {
        installed_map[to_upper(rec.abbreviation)] = rec;
    }

    std::vector<PrezentBibleTranslationSummary> out;
    std::unordered_map<std::string, bool> emitted;

    for (const auto& meta : kCanonicalTranslations) {
        PrezentBibleTranslationSummary s{};
        write_cstr(s.abbreviation, sizeof(s.abbreviation), meta.abbrev);
        write_cstr(s.name, sizeof(s.name), meta.name);
        write_cstr(s.provider, sizeof(s.provider), meta.provider);
        write_cstr(s.default_api_bible_id, sizeof(s.default_api_bible_id), meta.default_api_id);
        write_cstr(s.copyright_notice, sizeof(s.copyright_notice), meta.copyright_notice);
        s.is_public_domain = meta.is_public_domain ? 1 : 0;
        s.requires_api_key = meta.requires_api_key ? 1 : 0;
        if (auto it = installed_map.find(meta.abbrev); it != installed_map.end()) {
            s.cached_verse_count = it->second.verse_count;
        }
        out.push_back(s);
        emitted[meta.abbrev] = true;
    }

    // Append any custom user-imported USFM/OSIS/Zefania Bible not already in canonical list
    for (const auto& [up, rec] : installed_map) {
        if (emitted.count(up) > 0) continue;
        PrezentBibleTranslationSummary s{};
        write_cstr(s.abbreviation, sizeof(s.abbreviation), rec.abbreviation);
        write_cstr(s.name, sizeof(s.name), rec.name);
        write_cstr(s.provider, sizeof(s.provider), "offline");
        write_cstr(s.copyright_notice, sizeof(s.copyright_notice), rec.copyright_notice);
        s.is_public_domain = (rec.license.find("Public") != std::string::npos || rec.license.find("CC0") != std::string::npos) ? 1 : 0;
        s.requires_api_key = 0;
        s.cached_verse_count = rec.verse_count;
        out.push_back(s);
    }
    return out;
}

std::string build_byok_bible_url(
    std::string_view provider,
    std::string_view bible_id,
    std::string_view reference_query) {
    if (provider == "esv") {
        return "https://api.esv.org/v3/passage/text/?q=" + url_encode(reference_query) +
               "&include-verse-numbers=true&include-headings=false&include-footnotes=false&include-passage-references=false";
    }
    if (provider == "nlt") {
        std::string ref_param(reference_query);
        if (auto parsed = scripture::parse_reference(reference_query)) {
            const std::string& bk = parsed->canonical_book;
            if (parsed->verse_start > 0 && parsed->verse_end > parsed->verse_start) {
                ref_param = bk + "." + std::to_string(parsed->chapter) + "." +
                            std::to_string(parsed->verse_start) + "-" + std::to_string(parsed->verse_end);
            } else if (parsed->verse_start > 0) {
                ref_param = bk + "." + std::to_string(parsed->chapter) + "." + std::to_string(parsed->verse_start);
            } else {
                ref_param = bk + "." + std::to_string(parsed->chapter);
            }
        }
        const std::string key = (bible_id.empty() || to_upper(bible_id) == "NLT") ? "TEST" : std::string(bible_id);
        return "https://api.nlt.to/api/passages?ref=" + url_encode(ref_param) +
               "&version=NLT&key=" + url_encode(key);
    }
    if (provider == "api_bible") {
        const std::string resolved_id = resolve_api_bible_id(bible_id);
        if (resolved_id.empty()) return {};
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
        return "https://rest.api.bible/v1/bibles/" + url_encode(resolved_id) +
               "/passages/" + url_encode(passage_id) +
               "?content-type=text&include-notes=false&include-titles=false&include-chapter-numbers=false&include-verse-numbers=true";
    }
    return {};
}

scripture::BibleImportReport ingest_byok_bible_json(
    db::ImportSink& db,
    std::string_view provider,
    std::string_view bible_abbrev,
    std::string_view response_body) {
    scripture::BibleImportReport rep;
    if (provider == "esv") rep.format_detected = "BYOK-ESV";
    else if (provider == "nlt") rep.format_detected = "BYOK-NLT";
    else rep.format_detected = "BYOK-APIBible";

    if (response_body.empty()) {
        rep.error_message = "Empty BYOK Bible API response.";
        return rep;
    }
    if (response_body.size() > kMaxPassageBytes) {
        rep.error_message = "BYOK Bible API response is too large (over 8 MB).";
        return rep;
    }

    std::string abbrev = to_upper(bible_abbrev);
    importers::sanitize_utf8(abbrev);
    if (abbrev.empty()) {
        if (provider == "esv") abbrev = "ESV";
        else if (provider == "nlt") abbrev = "NLT";
        else abbrev = "NIV";
    }

    const CanonicalTranslationMeta* meta = lookup_canonical_meta(abbrev);
    const std::string full_name = meta ? meta->name : (abbrev + " (BYOK)");
    const std::string license = meta ? meta->copyright_notice : "User BYOK API Cache";

    std::vector<db::BibleVerseInput> verses;

    if (provider == "nlt") {
        verses = parse_nlt_html_passages(response_body);
        if (verses.empty()) {
            rep.error_message = "No verses extracted from Tyndale NLT API response.";
            return rep;
        }
    } else if (provider == "esv") {
        const std::string ref_str = normalize_dashes(extract_json_string(response_body, "canonical"));
        const std::string passage_text = extract_json_string(response_body, "passages");
        auto parsed_ref = scripture::parse_reference(ref_str);
        if (!parsed_ref) {
            rep.error_message = "Unable to parse scripture reference from ESV response: " + ref_str;
            return rep;
        }
        verses = split_bracketed_verses(*parsed_ref, passage_text);
    } else if (provider == "api_bible") {
        const std::string ref_str = normalize_dashes(extract_json_string(response_body, "reference"));
        const std::string passage_text = strip_html(extract_json_string(response_body, "content"));
        auto parsed_ref = scripture::parse_reference(ref_str);
        if (!parsed_ref) {
            rep.error_message = "Unable to parse scripture reference from API.Bible response: " + ref_str;
            return rep;
        }
        verses = split_bracketed_verses(*parsed_ref, passage_text);
    } else {
        rep.error_message = "Unsupported BYOK Bible provider (use 'esv', 'nlt', or 'api_bible').";
        return rep;
    }

    if (verses.empty()) {
        rep.error_message = "No verse text extracted from BYOK API response.";
        return rep;
    }
    if (verses.size() > kMaxPassageVerses) {
        rep.error_message = "BYOK Bible API response is not a single passage (too many verses).";
        return rep;
    }
    for (auto& v : verses) importers::sanitize_utf8(v.text);

    const int32_t inserted = db.upsert_bible_verses_incremental(
        abbrev, full_name, "en", license, license, verses);
    rep.ok = inserted > 0;
    rep.verses_imported = inserted;
    rep.abbreviation = abbrev;
    if (!rep.ok) rep.error_message = "Failed to cache BYOK verses in SQLite.";
    return rep;
}

scripture::BibleImportReport ingest_scripture_paste(
    db::ImportSink& db,
    std::string_view bible_abbrev,
    std::string_view reference_hint,
    std::string_view raw_text) {
    scripture::BibleImportReport rep;
    rep.format_detected = "ScripturePaste";
    if (raw_text.size() > kMaxPassageBytes) {
        rep.error_message = "Pasted text is too large (over 8 MB) to be a scripture passage.";
        return rep;
    }

    std::string abbrev = to_upper(bible_abbrev.empty() ? "ESV" : bible_abbrev);
    importers::sanitize_utf8(abbrev);
    std::optional<scripture::ParsedReference> parsed_ref = scripture::parse_reference(normalize_dashes(reference_hint));

    std::istringstream iss{std::string(raw_text)};
    std::string line;
    std::ostringstream body_stream;
    bool checked_first_line = false;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string t = trim(line);
        if (t.empty()) continue;
        if (!checked_first_line) {
            checked_first_line = true;
            if (auto first_ref = scripture::parse_reference(normalize_dashes(t))) {
                if (!parsed_ref) parsed_ref = first_ref;
                continue;
            }
        }
        body_stream << t << " ";
    }

    if (!parsed_ref) {
        rep.error_message = "Provide a scripture reference (e.g. John 3:16-17) to cache pasted verses.";
        return rep;
    }

    const std::string body = collapse_spaces(body_stream.str());
    if (body.empty()) {
        rep.error_message = "No verse text found to cache.";
        return rep;
    }

    // Parse inline verse numbers: either [16] Text [17] Text OR 16 Text 17 Text
    std::vector<db::BibleVerseInput> verses;
    if (body.find('[') != std::string::npos) {
        verses = split_bracketed_verses(*parsed_ref, body);
    } else {
        std::istringstream ws(body);
        std::string tok;
        int32_t cur_v = 0;
        std::string cur_txt;
        auto flush = [&]() {
            const std::string c = collapse_spaces(cur_txt);
            if (cur_v > 0 && !c.empty()) {
                verses.push_back(db::BibleVerseInput{parsed_ref->book_num, parsed_ref->chapter, cur_v, c});
            }
            cur_txt.clear();
        };
        while (ws >> tok) {
            bool all_digits = !tok.empty() && std::all_of(tok.begin(), tok.end(), [](unsigned char c) { return std::isdigit(c); });
            // Verse numbers are at most 3 digits; longer digit runs (phone numbers, ISBNs) are text.
            if (all_digits && tok.size() <= 3) {
                const int32_t num = std::atoi(tok.c_str());
                const int32_t expected_min = std::max(1, parsed_ref->verse_start);
                const int32_t expected_max = (parsed_ref->verse_end > 0) ? parsed_ref->verse_end : 176;
                if (num >= expected_min && num <= expected_max && (cur_v == 0 || num == cur_v + 1)) {
                    flush();
                    cur_v = num;
                    continue;
                }
            }
            if (!cur_txt.empty()) cur_txt.push_back(' ');
            cur_txt += tok;
        }
        flush();
        if (verses.empty()) {
            verses.push_back(db::BibleVerseInput{parsed_ref->book_num, parsed_ref->chapter, std::max(1, parsed_ref->verse_start), body});
        }
    }

    if (verses.size() > kMaxPassageVerses) {
        rep.error_message = "Pasted text is not a single passage (too many verses).";
        return rep;
    }
    for (auto& v : verses) importers::sanitize_utf8(v.text);

    const CanonicalTranslationMeta* meta = lookup_canonical_meta(abbrev);
    const std::string full_name = meta ? meta->name : abbrev;
    const std::string license = meta ? meta->copyright_notice : "User Cached Translation";

    const int32_t inserted = db.upsert_bible_verses_incremental(abbrev, full_name, "en", license, license, verses);
    rep.ok = inserted > 0;
    rep.verses_imported = inserted;
    rep.abbreviation = abbrev;
    return rep;
}

} // namespace prezent::ecosystem
