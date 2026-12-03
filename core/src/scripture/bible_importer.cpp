#include "scripture/bible_importer.hpp"
#include "importers/common/fs_walk.hpp"
#include "importers/common/path_utf8.hpp"
#include "importers/common/utf8_sanitize.hpp"

#include "scripture/reference_parser.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <unordered_map>

namespace prezent::scripture {

namespace {

std::string to_upper_ascii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (std::isalnum(c)) out.push_back(static_cast<char>(std::toupper(c)));
    }
    return out;
}

std::string trim_copy(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return std::string(s);
}

std::string collapse_ws(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    bool in_ws = true;
    for (unsigned char c : s) {
        if (std::isspace(c)) {
            if (!in_ws) {
                out.push_back(' ');
                in_ws = true;
            }
        } else {
            out.push_back(static_cast<char>(c));
            in_ws = false;
        }
    }
    if (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

std::string decode_xml_entities(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '&') {
            // Entities are at most 10 chars: only look that far (a search to the end of the text
            // for every bare '&' is quadratic).
            const size_t rel = s.substr(i + 1, 10).find(';');
            const size_t semi = rel == std::string_view::npos ? rel : i + 1 + rel;
            if (semi != std::string_view::npos && semi - i <= 10) {
                const std::string_view ent = s.substr(i + 1, semi - i - 1);
                if (ent == "amp") { out.push_back('&'); i = semi; continue; }
                if (ent == "lt") { out.push_back('<'); i = semi; continue; }
                if (ent == "gt") { out.push_back('>'); i = semi; continue; }
                if (ent == "quot") { out.push_back('"'); i = semi; continue; }
                if (ent == "apos") { out.push_back('\''); i = semi; continue; }
                if (!ent.empty() && ent[0] == '#') {
                    int val = 0;
                    const bool hex = ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X');
                    const std::string_view num = hex ? ent.substr(2) : ent.substr(1);
                    auto [p, ec] = std::from_chars(num.data(), num.data() + num.size(), val, hex ? 16 : 10);
                    if (ec == std::errc{} && p == num.data() + num.size() && val > 0 && val < 128) {
                        out.push_back(static_cast<char>(val));
                        i = semi;
                        continue;
                    }
                }
            }
        }
        out.push_back(s[i]);
    }
    return out;
}

std::string strip_xml_tags(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    bool in_tag = false;
    for (char c : s) {
        if (c == '<') {
            in_tag = true;
            continue;
        }
        if (c == '>') {
            in_tag = false;
            continue;
        }
        if (!in_tag) out.push_back(c);
    }
    return collapse_ws(decode_xml_entities(out));
}

std::string extract_xml_attr(std::string_view tag, std::string_view attr_name) {
    // Case-insensitive attribute scan for name="value" or name='value'
    std::string lower_tag(tag.size(), '\0');
    std::transform(tag.begin(), tag.end(), lower_tag.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::string lower_attr(attr_name.size(), '\0');
    std::transform(attr_name.begin(), attr_name.end(), lower_attr.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    size_t pos = 0;
    while ((pos = lower_tag.find(lower_attr, pos)) != std::string::npos) {
        const bool boundary_ok = (pos == 0 || std::isspace(static_cast<unsigned char>(lower_tag[pos - 1])));
        size_t after = pos + lower_attr.size();
        while (after < tag.size() && std::isspace(static_cast<unsigned char>(tag[after]))) ++after;
        if (boundary_ok && after < tag.size() && tag[after] == '=') {
            ++after;
            while (after < tag.size() && std::isspace(static_cast<unsigned char>(tag[after]))) ++after;
            if (after < tag.size() && (tag[after] == '"' || tag[after] == '\'')) {
                const char quote = tag[after++];
                const size_t end = tag.find(quote, after);
                if (end != std::string_view::npos) {
                    return decode_xml_entities(tag.substr(after, end - after));
                }
            }
        }
        pos += lower_attr.size();
    }
    return {};
}

std::string clean_usfm_inline_markers(std::string_view raw) {
    // Strip footnotes (\f ... \f*), cross-refs (\x ... \x*), Strong's attributes (\w word|...\w*), and inline markers (\+wj ... \+wj*)
    std::string out;
    out.reserve(raw.size());
    // \f*, \fe*, \x*: once one is not found it is absent for the rest of the text, so it is
    // searched for at most once more (keeps a run of unterminated "\f " markers linear).
    bool end_missing[3] = {false, false, false};
    size_t i = 0;
    while (i < raw.size()) {
        if (raw[i] == '\\') {
            size_t j = i + 1;
            while (j < raw.size() && (std::isalnum(static_cast<unsigned char>(raw[j])) || raw[j] == '+' || raw[j] == '*')) {
                ++j;
            }
            const std::string_view marker = raw.substr(i + 1, j - (i + 1));
            const int note_kind = marker == "f" ? 0 : marker == "fe" ? 1 : marker == "x" ? 2 : -1;
            if (note_kind >= 0 && !end_missing[note_kind]) {
                const std::string end_marker = "\\" + std::string(marker) + "*";
                const size_t end_pos = raw.find(end_marker, j);
                if (end_pos != std::string_view::npos) {
                    i = end_pos + end_marker.size();
                    continue;
                }
                end_missing[note_kind] = true;
            }
            if (j < raw.size() && raw[j] == ' ') ++j;
            i = j;
            continue;
        }
        if (raw[i] == '|') {
            // Strip USFM word attribute payload until next marker (\w*)
            while (i < raw.size() && raw[i] != '\\') ++i;
            continue;
        }
        out.push_back(raw[i++]);
    }
    return collapse_ws(out);
}

int32_t parse_int_prefix(std::string_view s) {
    int32_t v = 0;
    size_t i = 0;
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) {
        if (v < 100000) v = v * 10 + (s[i] - '0');  // saturate: no real book/chapter/verse is larger
        ++i;
    }
    return v;
}

// Limits for one untrusted Bible import. A full Bible is ~31,000 verses and 5-60 MB even with
// Strong's numbers and morphology; anything beyond these is not a Bible and would only exhaust memory.
constexpr uintmax_t kMaxBibleBytes = 256ULL * 1024ULL * 1024ULL;  // one file, or one USFM folder in total
constexpr size_t kMaxBibleVerses = 200000;

// Reads `p` if it fits in `budget` (which is then reduced); empty otherwise.
std::string read_file_all(const std::filesystem::path& p, uintmax_t& budget) {
    std::error_code ec;
    const uintmax_t size = std::filesystem::file_size(p, ec);
    if (ec || size > budget) return {};
    budget -= size;
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs) return {};
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

// Importer output boundary: everything handed on must be valid UTF-8 (see utf8_sanitize.hpp).
void sanitize_bible_utf8(ImportedBible& bible) {
    importers::sanitize_utf8(bible.abbreviation);
    importers::sanitize_utf8(bible.name);
    for (auto& v : bible.verses) importers::sanitize_utf8(v.text);
}

} // namespace

int32_t book_number_from_code(std::string_view code) {
    static const std::unordered_map<std::string, int32_t> kCodes = {
        {"GEN", 1}, {"EXO", 2}, {"EXOD", 2}, {"LEV", 3}, {"NUM", 4}, {"DEU", 5}, {"DEUT", 5},
        {"JOS", 6}, {"JOSH", 6}, {"JDG", 7}, {"JUDG", 7}, {"RUT", 8}, {"RUTH", 8},
        {"1SA", 9}, {"1SAM", 9}, {"2SA", 10}, {"2SAM", 10}, {"1KI", 11}, {"1KGS", 11},
        {"2KI", 12}, {"2KGS", 12}, {"1CH", 13}, {"1CHR", 13}, {"2CH", 14}, {"2CHR", 14},
        {"EZR", 15}, {"EZRA", 15}, {"NEH", 16}, {"EST", 17}, {"ESTH", 17}, {"JOB", 18},
        {"PSA", 19}, {"PS", 19}, {"PRO", 20}, {"PROV", 20}, {"ECC", 21}, {"ECCL", 21},
        {"SNG", 22}, {"SONG", 22}, {"SOS", 22}, {"ISA", 23}, {"JER", 24}, {"LAM", 25},
        {"EZK", 26}, {"EZEK", 26}, {"DAN", 27}, {"HOS", 28}, {"JOL", 29}, {"JOEL", 29},
        {"AMO", 30}, {"AMOS", 30}, {"OBA", 31}, {"OBAD", 31}, {"JON", 32}, {"JONAH", 32},
        {"MIC", 33}, {"NAM", 34}, {"NAH", 34}, {"HAB", 35}, {"ZEP", 36}, {"ZEPH", 36},
        {"HAG", 37}, {"ZEC", 38}, {"ZECH", 38}, {"MAL", 39},
        {"MAT", 40}, {"MATT", 40}, {"MRK", 41}, {"MARK", 41}, {"LUK", 42}, {"LUKE", 42},
        {"JHN", 43}, {"JOHN", 43}, {"ACT", 44}, {"ACTS", 44}, {"ROM", 45},
        {"1CO", 46}, {"1COR", 46}, {"2CO", 47}, {"2COR", 47}, {"GAL", 48}, {"EPH", 49},
        {"PHP", 50}, {"PHIL", 50}, {"COL", 51}, {"1TH", 52}, {"1THESS", 52},
        {"2TH", 53}, {"2THESS", 53}, {"1TI", 54}, {"1TIM", 54}, {"2TI", 55}, {"2TIM", 55},
        {"TIT", 56}, {"TITUS", 56}, {"PHM", 57}, {"PHLM", 57}, {"HEB", 58}, {"JAS", 59},
        {"1PE", 60}, {"1PET", 60}, {"2PE", 61}, {"2PET", 61}, {"1JN", 62}, {"1JOHN", 62},
        {"2JN", 63}, {"2JOHN", 63}, {"3JN", 64}, {"3JOHN", 64}, {"JUD", 65}, {"JUDE", 65},
        {"REV", 66}
    };
    const std::string key = to_upper_ascii(code);
    if (auto it = kCodes.find(key); it != kCodes.end()) {
        return it->second;
    }
    if (auto parsed = parse_reference(std::string(code) + " 1:1")) {
        return parsed->book_num;
    }
    return 0;
}

ImportedBible parse_usfm_text(std::string_view content, std::string_view abbrev_hint, std::string_view name_hint) {
    ImportedBible bible;
    bible.abbreviation = abbrev_hint.empty() ? "USFM" : std::string(abbrev_hint);
    bible.name = name_hint.empty() ? bible.abbreviation : std::string(name_hint);

    int32_t current_book = 0;
    int32_t current_chapter = 0;
    int32_t current_verse = 0;
    std::string current_text;

    auto flush_verse = [&]() {
        if (current_book > 0 && current_chapter > 0 && current_verse > 0) {
            const std::string cleaned = clean_usfm_inline_markers(current_text);
            if (!cleaned.empty()) {
                bible.verses.push_back(ImportedVerse{current_book, current_chapter, current_verse, cleaned});
            }
        }
        current_verse = 0;
        current_text.clear();
    };

    std::istringstream iss{std::string(content)};
    std::string line;
    while (bible.verses.size() < kMaxBibleVerses && std::getline(iss, line)) {
        const std::string t = trim_copy(line);
        if (t.empty()) continue;

        if (t.rfind("\\id ", 0) == 0) {
            flush_verse();
            std::istringstream ls(t.substr(4));
            std::string code;
            ls >> code;
            current_book = book_number_from_code(code);
            current_chapter = 0;
        } else if (t.rfind("\\c ", 0) == 0) {
            flush_verse();
            current_chapter = parse_int_prefix(t.substr(3));
        } else if (t.rfind("\\v ", 0) == 0) {
            flush_verse();
            const std::string rest = trim_copy(t.substr(3));
            const size_t sp = rest.find_first_of(" \t");
            if (sp != std::string::npos) {
                current_verse = parse_int_prefix(rest.substr(0, sp));
                current_text = rest.substr(sp + 1);
            } else {
                current_verse = parse_int_prefix(rest);
            }
        } else if (t.rfind("\\p", 0) == 0 || t.rfind("\\q", 0) == 0 || t.rfind("\\m", 0) == 0 || t.rfind("\\li", 0) == 0) {
            // Paragraph / poetry continuation lines inside a verse
            if (current_verse > 0) {
                const size_t sp = t.find(' ');
                if (sp != std::string::npos) {
                    if (!current_text.empty()) current_text.push_back(' ');
                    current_text += t.substr(sp + 1);
                }
            }
        } else if (t[0] != '\\' && current_verse > 0) {
            if (!current_text.empty()) current_text.push_back(' ');
            current_text += t;
        }
    }
    flush_verse();
    sanitize_bible_utf8(bible);
    return bible;
}

ImportedBible parse_zefania_xml(std::string_view xml, std::string_view abbrev_hint, std::string_view name_hint) {
    ImportedBible bible;
    bible.abbreviation = abbrev_hint.empty() ? "ZEF" : std::string(abbrev_hint);
    bible.name = name_hint.empty() ? bible.abbreviation : std::string(name_hint);

    int32_t current_book = 0;
    int32_t current_chapter = 0;
    bool vers_close_missing = false;  // once no </VERS> follows, never search again (keeps this linear)

    size_t pos = 0;
    while (pos < xml.size() && bible.verses.size() < kMaxBibleVerses) {
        const size_t lt = xml.find('<', pos);
        if (lt == std::string_view::npos) break;
        const size_t gt = xml.find('>', lt + 1);
        if (gt == std::string_view::npos) break;

        const std::string_view tag = xml.substr(lt + 1, gt - lt - 1);
        pos = gt + 1;
        if (tag.empty() || tag[0] == '?' || tag[0] == '!') continue;

        // Extract upper-case element name
        size_t name_end = 0;
        while (name_end < tag.size() && !std::isspace(static_cast<unsigned char>(tag[name_end])) && tag[name_end] != '/') {
            ++name_end;
        }
        const std::string elem = to_upper_ascii(tag.substr(0, name_end));

        if (elem == "XMLBIBLE") {
            const std::string bname = extract_xml_attr(tag, "biblename");
            if (!bname.empty() && name_hint.empty()) bible.name = bname;
        } else if (elem == "IDENTIFIER" && abbrev_hint.empty()) {
            const size_t close = xml.find('<', pos);
            if (close != std::string_view::npos) {
                const std::string id = trim_copy(decode_xml_entities(xml.substr(pos, close - pos)));
                if (!id.empty()) bible.abbreviation = id;
            }
        } else if (elem == "BIBLEBOOK") {
            const std::string bnum = extract_xml_attr(tag, "bnumber");
            current_book = parse_int_prefix(bnum);
            if (current_book == 0) {
                current_book = book_number_from_code(extract_xml_attr(tag, "bname"));
            }
            current_chapter = 0;
        } else if (elem == "CHAPTER") {
            current_chapter = parse_int_prefix(extract_xml_attr(tag, "cnumber"));
        } else if (elem == "VERS" && current_book > 0 && current_chapter > 0 && !vers_close_missing) {
            const int32_t vnum = parse_int_prefix(extract_xml_attr(tag, "vnumber"));
            // Find matching </VERS> (case-insensitive search)
            size_t close_pos = pos;
            vers_close_missing = true;
            while (close_pos < xml.size()) {
                const size_t next_lt = xml.find("</", close_pos);
                if (next_lt == std::string_view::npos) { close_pos = xml.size(); break; }
                const size_t next_gt = xml.find('>', next_lt + 2);
                if (next_gt == std::string_view::npos) { close_pos = xml.size(); break; }
                if (to_upper_ascii(xml.substr(next_lt + 2, next_gt - (next_lt + 2))) == "VERS") {
                    const std::string body = strip_xml_tags(xml.substr(pos, next_lt - pos));
                    if (vnum > 0 && !body.empty()) {
                        bible.verses.push_back(ImportedVerse{current_book, current_chapter, vnum, body});
                    }
                    pos = next_gt + 1;
                    vers_close_missing = false;
                    break;
                }
                close_pos = next_gt + 1;
            }
        }
    }
    sanitize_bible_utf8(bible);
    return bible;
}

ImportedBible parse_osis_xml(std::string_view xml, std::string_view abbrev_hint, std::string_view name_hint) {
    ImportedBible bible;
    bible.abbreviation = abbrev_hint.empty() ? "OSIS" : std::string(abbrev_hint);
    bible.name = name_hint.empty() ? bible.abbreviation : std::string(name_hint);

    auto parse_osis_id = [](std::string_view id, int32_t& b, int32_t& c, int32_t& v) -> bool {
        // Format: "Gen.1.1" or "1Cor.13.4"
        const size_t dot1 = id.find('.');
        if (dot1 == std::string_view::npos) return false;
        const size_t dot2 = id.find('.', dot1 + 1);
        if (dot2 == std::string_view::npos) return false;
        b = book_number_from_code(id.substr(0, dot1));
        c = parse_int_prefix(id.substr(dot1 + 1, dot2 - dot1 - 1));
        v = parse_int_prefix(id.substr(dot2 + 1));
        return b > 0 && c > 0 && v > 0;
    };

    // Milestone form: <verse sID="Gen.1.1" osisID="Gen.1.1"/> text <verse eID="Gen.1.1"/>.
    // The open verse is carried as state and closed by its eID tag, the next verse start, or the
    // end of the document, so the file is scanned once (searching ahead for each verse's eID was
    // quadratic whenever it was not found, e.g. with single-quoted attributes).
    struct {
        bool open = false;
        int32_t b = 0, c = 0, v = 0;
        std::string sid;
        size_t body_start = 0;
    } milestone;
    auto close_milestone = [&](size_t body_end) {
        if (!milestone.open) return;
        milestone.open = false;
        const std::string body = strip_xml_tags(xml.substr(milestone.body_start, body_end - milestone.body_start));
        if (!body.empty()) bible.verses.push_back(ImportedVerse{milestone.b, milestone.c, milestone.v, body});
    };
    bool verse_close_missing = false;  // once no </verse> follows, never search again

    size_t pos = 0;
    while (pos < xml.size() && bible.verses.size() < kMaxBibleVerses) {
        const size_t lt = xml.find('<', pos);
        if (lt == std::string_view::npos) break;
        const size_t gt = xml.find('>', lt + 1);
        if (gt == std::string_view::npos) break;

        const std::string_view tag = xml.substr(lt + 1, gt - lt - 1);
        pos = gt + 1;
        if (tag.empty() || tag[0] == '?' || tag[0] == '!' || tag[0] == '/') continue;

        size_t name_end = 0;
        while (name_end < tag.size() && !std::isspace(static_cast<unsigned char>(tag[name_end])) && tag[name_end] != '/') {
            ++name_end;
        }
        const std::string elem = to_upper_ascii(tag.substr(0, name_end));

        if (elem == "OSISTEXT" && abbrev_hint.empty()) {
            const std::string wid = extract_xml_attr(tag, "osisIDWork");
            if (!wid.empty()) {
                bible.abbreviation = wid;
                if (name_hint.empty()) bible.name = wid;
            }
        } else if (elem == "VERSE") {
            const std::string osis_id = extract_xml_attr(tag, "osisID");
            const std::string sid = extract_xml_attr(tag, "sID");
            const bool self_closing = !tag.empty() && tag.back() == '/';

            if (!osis_id.empty() || (milestone.open && extract_xml_attr(tag, "eID") == milestone.sid)) {
                close_milestone(lt);
            }

            int32_t b = 0, c = 0, v = 0;
            if (!osis_id.empty() && parse_osis_id(osis_id, b, c, v)) {
                if (!self_closing) {
                    const size_t close = verse_close_missing ? std::string_view::npos : xml.find("</verse>", pos);
                    verse_close_missing = close == std::string_view::npos;
                    if (close != std::string_view::npos) {
                        const std::string body = strip_xml_tags(xml.substr(pos, close - pos));
                        if (!body.empty()) bible.verses.push_back(ImportedVerse{b, c, v, body});
                        pos = close + 8;
                    }
                } else if (!sid.empty()) {
                    milestone.open = true;
                    milestone.b = b;
                    milestone.c = c;
                    milestone.v = v;
                    milestone.sid = sid;
                    milestone.body_start = pos;
                }
            }
        }
    }
    close_milestone(xml.size());
    sanitize_bible_utf8(bible);
    return bible;
}

BibleImportReport import_bible_from_path(
    db::ImportSink& db,
    const std::string& path,
    std::string_view abbrev_override,
    std::string_view name_override) {
    namespace fs = std::filesystem;
    BibleImportReport report;

    std::error_code ec;
    const fs::path p = importers::path_from_utf8(path);
    if (!fs::exists(p, ec)) {
        report.error_message = "Path does not exist: " + path;
        return report;
    }

    ImportedBible parsed;
    uintmax_t read_budget = kMaxBibleBytes;
    if (fs::is_directory(p, ec)) {
        // Directory of USFM files (e.g. official BSB / WEB / eBible USFM bundle)
        report.format_detected = "usfm";
        parsed.abbreviation = abbrev_override.empty() ? importers::path_to_utf8(p.filename()) : std::string(abbrev_override);
        parsed.name = name_override.empty() ? parsed.abbreviation : std::string(name_override);

        std::vector<fs::path> files;
        for (const fs::path& entry_path : importers::list_regular_files_recursive(p)) {
            std::string ext = importers::path_to_utf8(entry_path.extension());
            std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (ext == ".usfm" || ext == ".sfm") {
                files.push_back(entry_path);
            }
        }
        std::sort(files.begin(), files.end());
        for (const auto& f : files) {
            std::error_code size_ec;
            if (fs::file_size(f, size_ec) > read_budget && !size_ec) {
                report.error_message = "Bible folder exceeds the 256 MB import limit";
                return report;
            }
            auto part = parse_usfm_text(read_file_all(f, read_budget), parsed.abbreviation, parsed.name);
            parsed.verses.insert(parsed.verses.end(),
                                 std::make_move_iterator(part.verses.begin()),
                                 std::make_move_iterator(part.verses.end()));
            if (parsed.verses.size() >= kMaxBibleVerses) break;
        }
    } else {
        const std::string content = read_file_all(p, read_budget);
        if (content.empty()) {
            report.error_message = "Empty, unreadable, or oversized (over 256 MB) Bible file";
            return report;
        }
        const std::string stem = importers::path_to_utf8(p.stem());
        const std::string abbrev = abbrev_override.empty() ? stem : std::string(abbrev_override);
        const std::string name = name_override.empty() ? stem : std::string(name_override);

        if (content.find("<XMLBIBLE") != std::string::npos || content.find("<BIBLEBOOK") != std::string::npos ||
            content.find("<xmlbible") != std::string::npos) {
            report.format_detected = "zefania";
            parsed = parse_zefania_xml(content, abbrev, name);
        } else if (content.find("<osis") != std::string::npos || content.find("osisID") != std::string::npos) {
            report.format_detected = "osis";
            parsed = parse_osis_xml(content, abbrev, name);
        } else if (content.find("\\id ") != std::string::npos || content.find("\\v ") != std::string::npos) {
            report.format_detected = "usfm";
            parsed = parse_usfm_text(content, abbrev, name);
        } else {
            report.error_message = "Unrecognized Bible format (expected USFM, OSIS XML, or Zefania XML)";
            return report;
        }
    }

    if (parsed.verses.empty()) {
        report.error_message = "No verses parsed from " + path;
        return report;
    }
    if (parsed.verses.size() >= kMaxBibleVerses) {
        report.error_message = "Not a Bible: more than 200,000 verses in " + path;
        return report;
    }
    sanitize_bible_utf8(parsed);

    std::vector<db::BibleVerseInput> rows;
    rows.reserve(parsed.verses.size());
    for (const auto& v : parsed.verses) {
        rows.push_back(db::BibleVerseInput{v.book_num, v.chapter, v.verse, v.text});
    }

    const int32_t inserted = db.import_bible_verses(
        parsed.abbreviation,
        parsed.name,
        parsed.language,
        parsed.license,
        parsed.copyright_notice,
        rows);
    if (inserted <= 0) {
        report.error_message = "Failed to commit Bible verses to SQLite";
        return report;
    }

    report.ok = true;
    report.abbreviation = parsed.abbreviation;
    report.verses_imported = inserted;
    return report;
}

} // namespace prezent::scripture
