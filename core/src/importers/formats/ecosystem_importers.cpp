#include "importers/formats/ecosystem_importers.hpp"
#include "bundle/mini_zip.hpp"

#include <sqlite3.h>
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <unordered_map>

namespace prezent::importers {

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

std::string decode_xml_entities(std::string_view in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '&') {
            if (in.substr(i, 5) == "&amp;") { out.push_back('&'); i += 4; continue; }
            if (in.substr(i, 4) == "&lt;") { out.push_back('<'); i += 3; continue; }
            if (in.substr(i, 4) == "&gt;") { out.push_back('>'); i += 3; continue; }
            if (in.substr(i, 6) == "&quot;") { out.push_back('"'); i += 5; continue; }
            if (in.substr(i, 6) == "&apos;") { out.push_back('\''); i += 5; continue; }
        }
        out.push_back(in[i]);
    }
    return out;
}

std::string strip_xml_tags(std::string_view xml, bool br_to_newline = true) {
    std::string out;
    out.reserve(xml.size());
    bool in_tag = false;
    std::string tag_buf;
    for (size_t i = 0; i < xml.size(); ++i) {
        const char c = xml[i];
        if (c == '<') {
            // Handle <![CDATA[...]]>
            if (xml.substr(i, 9) == "<![CDATA[") {
                const size_t end = xml.find("]]>", i + 9);
                if (end != std::string_view::npos) {
                    out.append(xml.substr(i + 9, end - (i + 9)));
                    i = end + 2;
                    continue;
                }
            }
            in_tag = true;
            tag_buf.clear();
        } else if (c == '>' && in_tag) {
            in_tag = false;
            const std::string low = to_lower(trim(tag_buf));
            if (br_to_newline && (low == "br" || low == "br/" || low == "br /")) {
                out.push_back('\n');
            }
        } else if (in_tag) {
            tag_buf.push_back(c);
        } else {
            out.push_back(c);
        }
    }
    return trim(decode_xml_entities(out));
}

std::string extract_first_xml_tag(std::string_view xml, std::string_view tag_name) {
    const std::string open = "<" + std::string(tag_name);
    const std::string close = "</" + std::string(tag_name) + ">";
    const size_t start = xml.find(open);
    if (start == std::string_view::npos) return {};
    const size_t gt = xml.find('>', start);
    if (gt == std::string_view::npos) return {};
    const size_t end = xml.find(close, gt + 1);
    if (end == std::string_view::npos) return {};
    return strip_xml_tags(xml.substr(gt + 1, end - (gt + 1)), false);
}

std::string color_for_label(std::string_view label) {
    const std::string low = to_lower(label);
    if (low.find("chorus") != std::string::npos || low == "c" || (low.size() >= 2 && low[0] == 'c' && std::isdigit(static_cast<unsigned char>(low[1]))))
        return "#0D9488";
    if (low.find("bridge") != std::string::npos || low == "b")
        return "#7C3AED";
    if (low.find("pre") != std::string::npos)
        return "#0284C7";
    if (low.find("tag") != std::string::npos || low.find("outro") != std::string::npos)
        return "#E11D48";
    return "#4F46E5";
}

std::string pretty_verse_name(std::string_view raw) {
    const std::string low = to_lower(trim(raw));
    if (low.empty()) return "Verse";
    if (low[0] == 'v' && low.size() >= 2 && std::isdigit(static_cast<unsigned char>(low[1])))
        return "Verse " + low.substr(1);
    if (low[0] == 'c' && (low.size() == 1 || std::isdigit(static_cast<unsigned char>(low[1]))))
        return low.size() > 1 ? ("Chorus " + low.substr(1)) : "Chorus";
    if (low[0] == 'b' && (low.size() == 1 || std::isdigit(static_cast<unsigned char>(low[1]))))
        return low.size() > 1 ? ("Bridge " + low.substr(1)) : "Bridge";
    if (low[0] == 'p' && low.size() >= 2 && std::isdigit(static_cast<unsigned char>(low[1])))
        return "Pre-Chorus " + low.substr(1);
    return std::string(raw);
}

std::string strip_chordpro_chords(std::string_view line) {
    std::string out;
    out.reserve(line.size());
    bool in_chord = false;
    for (char c : line) {
        if (c == '[') { in_chord = true; continue; }
        if (c == ']' && in_chord) { in_chord = false; continue; }
        if (!in_chord) out.push_back(c);
    }
    return trim(out);
}

std::string extract_json_string_after(std::string_view json, size_t start_pos, size_t* out_end = nullptr) {
    size_t i = start_pos;
    while (i < json.size() && json[i] != '"') ++i;
    if (i >= json.size()) return {};
    ++i;
    std::string out;
    while (i < json.size()) {
        const char c = json[i++];
        if (c == '\\' && i < json.size()) {
            const char esc = json[i++];
            if (esc == 'n') out.push_back('\n');
            else if (esc == 'r') {}
            else if (esc == 't') out.push_back(' ');
            else out.push_back(esc);
        } else if (c == '"') {
            if (out_end) *out_end = i;
            return out;
        } else {
            out.push_back(c);
        }
    }
    return out;
}

std::string extract_json_field(std::string_view json, std::string_view key) {
    const std::string needle = "\"" + std::string(key) + "\"";
    size_t pos = json.find(needle);
    while (pos != std::string_view::npos) {
        size_t colon = json.find(':', pos + needle.size());
        if (colon == std::string_view::npos) return {};
        size_t v = colon + 1;
        while (v < json.size() && std::isspace(static_cast<unsigned char>(json[v]))) ++v;
        if (v < json.size() && json[v] == '"') {
            return extract_json_string_after(json, v);
        }
        pos = json.find(needle, pos + needle.size());
    }
    return {};
}

} // namespace

std::optional<ParsedEcosystemItem> parse_openlyrics_xml(std::string_view xml, std::string_view fallback_title) {
    if (xml.find("<song") == std::string_view::npos || xml.find("<lyrics") == std::string_view::npos) {
        return std::nullopt;
    }

    ParsedEcosystemItem item;
    item.source_origin = "openlyrics";
    item.title = extract_first_xml_tag(xml, "title");
    if (item.title.empty()) item.title = std::string(fallback_title.empty() ? "Imported OpenLyrics Song" : fallback_title);
    item.author = extract_first_xml_tag(xml, "author");
    item.copyright = extract_first_xml_tag(xml, "copyright");
    item.ccli_number = extract_first_xml_tag(xml, "ccliNo");

    size_t pos = 0;
    while ((pos = xml.find("<verse", pos)) != std::string_view::npos) {
        const size_t gt = xml.find('>', pos);
        if (gt == std::string_view::npos) break;
        const size_t close = xml.find("</verse>", gt + 1);
        if (close == std::string_view::npos) break;

        const std::string_view open_tag = xml.substr(pos, gt - pos);
        std::string vname = "Verse";
        const size_t name_attr = open_tag.find("name=");
        if (name_attr != std::string_view::npos && name_attr + 6 < open_tag.size()) {
            const char q = open_tag[name_attr + 5];
            const size_t q2 = open_tag.find(q, name_attr + 6);
            if (q2 != std::string_view::npos) {
                vname = pretty_verse_name(open_tag.substr(name_attr + 6, q2 - (name_attr + 6)));
            }
        } else {
            const size_t type_attr = open_tag.find("type=");
            const size_t lbl_attr = open_tag.find("label=");
            if (type_attr != std::string_view::npos && type_attr + 6 < open_tag.size()) {
                std::string t(1, open_tag[type_attr + 6]);
                if (lbl_attr != std::string_view::npos && lbl_attr + 7 < open_tag.size()) {
                    const char q = open_tag[lbl_attr + 6];
                    const size_t q2 = open_tag.find(q, lbl_attr + 7);
                    if (q2 != std::string_view::npos) t += std::string(open_tag.substr(lbl_attr + 7, q2 - (lbl_attr + 7)));
                }
                vname = pretty_verse_name(t);
            }
        }

        const std::string body = strip_xml_tags(xml.substr(gt + 1, close - (gt + 1)), true);
        if (!body.empty()) {
            db::SlideInput sl;
            sl.group_label = vname;
            sl.group_color = color_for_label(vname);
            sl.plain_text = body;
            item.slides.push_back(std::move(sl));
        }
        pos = close + 8;
    }

    if (item.slides.empty()) return std::nullopt;
    return item;
}

std::optional<ParsedEcosystemItem> parse_chordpro(std::string_view text, std::string_view fallback_title) {
    if (text.empty()) return std::nullopt;

    ParsedEcosystemItem item;
    item.source_origin = "chordpro";
    item.title = std::string(fallback_title);

    std::string current_label = "Verse 1";
    int verse_num = 1;
    std::vector<std::string> buf_lines;

    auto flush = [&]() {
        if (buf_lines.empty()) return;
        std::ostringstream oss;
        for (size_t i = 0; i < buf_lines.size(); ++i) {
            if (i > 0) oss << "\n";
            oss << buf_lines[i];
        }
        db::SlideInput sl;
        sl.group_label = current_label;
        sl.group_color = color_for_label(current_label);
        sl.plain_text = oss.str();
        item.slides.push_back(std::move(sl));
        buf_lines.clear();
    };

    std::istringstream iss{std::string(text)};
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string t = trim(line);
        if (t.empty()) {
            flush();
            continue;
        }
        if (t.front() == '#') continue;

        if (t.front() == '{' && t.back() == '}') {
            const std::string inner = trim(std::string_view(t).substr(1, t.size() - 2));
            const size_t colon = inner.find(':');
            const std::string key = to_lower(trim(colon == std::string::npos ? std::string_view(inner) : std::string_view(inner).substr(0, colon)));
            const std::string val = colon == std::string::npos ? std::string{} : trim(std::string_view(inner).substr(colon + 1));

            if (key == "title" || key == "t") { if (!val.empty()) item.title = val; }
            else if (key == "artist" || key == "author" || key == "composer" || key == "subtitle" || key == "st") {
                if (item.author.empty() && !val.empty()) item.author = val;
            } else if (key == "copyright") { item.copyright = val; }
            else if (key == "ccli") { item.ccli_number = val; }
            else if (key == "start_of_chorus" || key == "soc") {
                flush();
                current_label = val.empty() ? "Chorus" : val;
            } else if (key == "start_of_verse" || key == "sov") {
                flush();
                current_label = val.empty() ? ("Verse " + std::to_string(verse_num++)) : val;
            } else if (key == "start_of_bridge" || key == "sob") {
                flush();
                current_label = val.empty() ? "Bridge" : val;
            } else if (key == "end_of_chorus" || key == "eoc" || key == "end_of_verse" || key == "eov" || key == "end_of_bridge" || key == "eob") {
                flush();
                current_label = "Verse " + std::to_string(verse_num++);
            } else if ((key == "comment" || key == "c") && !val.empty()) {
                flush();
                current_label = val;
            }
            continue;
        }

        const std::string clean = strip_chordpro_chords(t);
        if (!clean.empty()) buf_lines.push_back(clean);
    }
    flush();

    if (item.title.empty()) item.title = "Imported ChordPro Song";
    if (item.slides.empty()) return std::nullopt;
    return item;
}

std::optional<ParsedEcosystemItem> parse_songselect(std::string_view text, std::string_view fallback_title) {
    if (text.empty()) return std::nullopt;

    ParsedEcosystemItem item;
    item.source_origin = "songselect";
    item.title = std::string(fallback_title);

    // Format A: SongSelect .usr INI format
    if (text.find("[File]") != std::string_view::npos || text.find("Words=") != std::string_view::npos) {
        std::vector<std::string> fields;
        std::vector<std::string> words;
        std::istringstream iss{std::string(text)};
        std::string line;
        while (std::getline(iss, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            const size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            const std::string key = trim(std::string_view(line).substr(0, eq));
            const std::string val = trim(std::string_view(line).substr(eq + 1));
            if (key == "Title") item.title = val;
            else if (key == "Author") item.author = val;
            else if (key == "Copyright") item.copyright = val;
            else if (key == "CCLI" || key == "SongNumber") item.ccli_number = val;
            else if (key == "Fields") {
                // Delimited by /t
                size_t p = 0;
                while (p < val.size()) {
                    const size_t next = val.find("/t", p);
                    const std::string tok = trim(next == std::string::npos ? std::string_view(val).substr(p) : std::string_view(val).substr(p, next - p));
                    if (!tok.empty()) fields.push_back(tok);
                    if (next == std::string::npos) break;
                    p = next + 2;
                }
            } else if (key == "Words") {
                size_t p = 0;
                while (p < val.size()) {
                    const size_t next = val.find("/t", p);
                    std::string chunk(next == std::string::npos ? std::string_view(val).substr(p) : std::string_view(val).substr(p, next - p));
                    // Replace /n with real newline
                    size_t nl = 0;
                    while ((nl = chunk.find("/n", nl)) != std::string::npos) {
                        chunk.replace(nl, 2, "\n");
                        nl += 1;
                    }
                    chunk = trim(chunk);
                    if (!chunk.empty()) words.push_back(chunk);
                    if (next == std::string::npos) break;
                    p = next + 2;
                }
            }
        }
        for (size_t i = 0; i < words.size(); ++i) {
            db::SlideInput sl;
            sl.group_label = (i < fields.size()) ? fields[i] : ("Verse " + std::to_string(i + 1));
            sl.group_color = color_for_label(sl.group_label);
            sl.plain_text = words[i];
            item.slides.push_back(std::move(sl));
        }
        if (item.title.empty()) item.title = "Imported SongSelect Song";
        return item.slides.empty() ? std::nullopt : std::optional<ParsedEcosystemItem>(std::move(item));
    }

    // Format B: SongSelect .txt format
    std::istringstream iss{std::string(text)};
    std::string line;
    bool got_title = false;
    std::string current_label = "Verse 1";
    std::vector<std::string> buf;

    auto flush = [&]() {
        if (buf.empty()) return;
        std::ostringstream oss;
        for (size_t i = 0; i < buf.size(); ++i) {
            if (i > 0) oss << "\n";
            oss << buf[i];
        }
        db::SlideInput sl;
        sl.group_label = current_label;
        sl.group_color = color_for_label(current_label);
        sl.plain_text = oss.str();
        item.slides.push_back(std::move(sl));
        buf.clear();
    };

    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string t = trim(line);
        if (t.empty()) {
            flush();
            continue;
        }
        if (t.rfind("CCLI Song #", 0) == 0) {
            flush();
            item.ccli_number = trim(std::string_view(t).substr(11));
            continue;
        }
        if (t.rfind("©", 0) == 0 || t.rfind("CCLI License", 0) == 0 || t.rfind("For use solely", 0) == 0) {
            if (item.copyright.empty() && t.rfind("©", 0) == 0) item.copyright = t;
            continue;
        }
        if (!got_title) {
            item.title = t;
            got_title = true;
            continue;
        }
        const std::string low = to_lower(t);
        if (low.rfind("verse", 0) == 0 || low.rfind("chorus", 0) == 0 ||
            low.rfind("bridge", 0) == 0 || low.rfind("pre-chorus", 0) == 0 ||
            low.rfind("tag", 0) == 0 || low.rfind("outro", 0) == 0) {
            flush();
            current_label = t;
            continue;
        }
        buf.push_back(t);
    }
    flush();

    if (item.title.empty()) item.title = "Imported SongSelect Song";
    return item.slides.empty() ? std::nullopt : std::optional<ParsedEcosystemItem>(std::move(item));
}

std::optional<ParsedEcosystemItem> parse_freeshow_json(std::string_view json, std::string_view fallback_title) {
    if (json.find('{') == std::string_view::npos || json.find("\"slides\"") == std::string_view::npos) {
        return std::nullopt;
    }

    ParsedEcosystemItem item;
    item.source_origin = "freeshow";
    item.title = extract_json_field(json, "name");
    if (item.title.empty()) item.title = std::string(fallback_title.empty() ? "Imported FreeShow Presentation" : fallback_title);
    item.author = extract_json_field(json, "author");
    item.copyright = extract_json_field(json, "copyright");
    item.ccli_number = extract_json_field(json, "CCLI");

    // Extract slide groups & "value" text runs inside "slides"
    const size_t slides_pos = json.find("\"slides\"");
    if (slides_pos == std::string_view::npos) return std::nullopt;

    size_t pos = slides_pos;
    int slide_idx = 1;
    while ((pos = json.find("\"group\"", pos)) != std::string_view::npos) {
        size_t end_group = pos;
        const std::string group_label = extract_json_string_after(json, json.find(':', pos) + 1, &end_group);
        const size_t next_group = json.find("\"group\"", end_group);
        const size_t slice_end = (next_group == std::string_view::npos) ? json.size() : next_group;
        const std::string_view block = json.substr(end_group, slice_end - end_group);

        std::ostringstream oss;
        size_t vpos = 0;
        int line_count = 0;
        while ((vpos = block.find("\"value\"", vpos)) != std::string_view::npos) {
            const size_t colon = block.find(':', vpos + 7);
            if (colon == std::string_view::npos) break;
            size_t end_val = colon;
            const std::string line_val = extract_json_string_after(block, colon + 1, &end_val);
            if (!line_val.empty()) {
                if (line_count++ > 0) oss << "\n";
                oss << line_val;
            }
            vpos = (end_val > vpos) ? end_val : (vpos + 7);
        }

        const std::string slide_text = trim(oss.str());
        if (!slide_text.empty()) {
            db::SlideInput sl;
            sl.group_label = group_label.empty() ? ("Slide " + std::to_string(slide_idx)) : group_label;
            sl.group_color = color_for_label(sl.group_label);
            sl.plain_text = slide_text;
            item.slides.push_back(std::move(sl));
            ++slide_idx;
        }
        pos = end_group;
    }

    return item.slides.empty() ? std::nullopt : std::optional<ParsedEcosystemItem>(std::move(item));
}

namespace {

FormatImportReport import_openlp_sqlite(db::Database& db, const std::string& sqlite_path) {
    FormatImportReport rep;
    rep.format_detected = "OpenLP";

    sqlite3* odb = nullptr;
    if (sqlite3_open_v2(sqlite_path.c_str(), &odb, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
        if (odb) sqlite3_close(odb);
        rep.message = "Unable to open OpenLP SQLite database read-only.";
        return rep;
    }

    sqlite3_stmt* stmt = nullptr;
    const char* sql =
        "SELECT s.id, s.title, COALESCE(s.lyrics, ''), COALESCE(s.copyright, ''), COALESCE(s.ccli_number, ''), "
        "       COALESCE((SELECT GROUP_CONCAT(a.display_name, ', ') FROM authors a JOIN authors_songs l ON l.author_id = a.id WHERE l.song_id = s.id), '') "
        "FROM songs s ORDER BY s.id ASC;";
    if (sqlite3_prepare_v2(odb, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        sqlite3_close(odb);
        rep.message = "OpenLP songs table schema not found.";
        return rep;
    }

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        auto col = [&](int idx) -> std::string {
            const unsigned char* p = sqlite3_column_text(stmt, idx);
            return p ? reinterpret_cast<const char*>(p) : std::string{};
        };
        const std::string title = col(1);
        const std::string lyrics_xml = col(2);
        const std::string copyright = col(3);
        const std::string ccli = col(4);
        const std::string author = col(5);

        std::vector<db::SlideInput> slides;
        if (auto parsed = parse_openlyrics_xml(lyrics_xml, title)) {
            slides = std::move(parsed->slides);
        } else {
            const std::string plain = strip_xml_tags(lyrics_xml, true);
            if (!plain.empty()) {
                slides.push_back(db::SlideInput{"Verse 1", "#4F46E5", plain, "", ""});
            }
        }
        if (slides.empty()) continue;

        if (auto id = db.import_song_item("Imported from OpenLP", title, author, copyright, ccli, "openlp", slides)) {
            if (rep.first_item_id.empty()) rep.first_item_id = *id;
            rep.items_imported += 1;
            rep.slides_imported += static_cast<int32_t>(slides.size());
        }
    }
    sqlite3_finalize(stmt);
    sqlite3_close(odb);

    rep.ok = rep.items_imported > 0;
    rep.message = rep.ok
        ? ("Imported " + std::to_string(rep.items_imported) + " OpenLP song(s) (" + std::to_string(rep.slides_imported) + " slides).")
        : "No OpenLP songs imported.";
    return rep;
}

std::string extract_xml_attr(std::string_view tag, std::string_view attr_name) {
    const std::string needle = std::string(attr_name) + "=\"";
    size_t pos = tag.find(needle);
    if (pos == std::string_view::npos) return {};
    pos += needle.size();
    const size_t end = tag.find('"', pos);
    if (end == std::string_view::npos) return {};
    return decode_xml_entities(tag.substr(pos, end - pos));
}

std::string extract_drawingml_paragraphs(std::string_view xml, bool skip_slide_num_field = false) {
    std::ostringstream oss;
    size_t ppos = 0;
    int para_count = 0;
    while ((ppos = xml.find("<a:p", ppos)) != std::string_view::npos) {
        // Ensure tag boundary (<a:p> or <a:p ...>) and not <a:pPr>
        const size_t after = ppos + 4;
        if (after < xml.size() && xml[after] != '>' && !std::isspace(static_cast<unsigned char>(xml[after]))) {
            ppos = after;
            continue;
        }
        const size_t open_end = xml.find('>', ppos);
        if (open_end == std::string_view::npos) break;
        if (open_end > ppos && xml[open_end - 1] == '/') {
            ppos = open_end + 1;
            continue;
        }
        const size_t pend = xml.find("</a:p>", open_end);
        if (pend == std::string_view::npos) break;
        const std::string_view pblock = xml.substr(open_end + 1, pend - (open_end + 1));

        std::string para_text;
        size_t pos = 0;
        while (pos < pblock.size()) {
            const size_t tpos = pblock.find("<a:t", pos);
            if (tpos == std::string_view::npos) break;
            const size_t t_after = tpos + 4;
            if (t_after < pblock.size() && pblock[t_after] != '>' && !std::isspace(static_cast<unsigned char>(pblock[t_after]))) {
                pos = t_after;
                continue;
            }
            const size_t topen_end = pblock.find('>', tpos);
            if (topen_end == std::string_view::npos) break;
            const size_t tend = pblock.find("</a:t>", topen_end);
            if (tend == std::string_view::npos) break;

            // Optional skip for PowerPoint notes slide-number placeholder (<a:fld ... type="slidenum">)
            bool inside_slidenum = false;
            if (skip_slide_num_field) {
                const size_t fld_pos = pblock.rfind("<a:fld", tpos);
                const size_t fld_end = pblock.rfind("</a:fld>", tpos);
                if (fld_pos != std::string_view::npos && (fld_end == std::string_view::npos || fld_end < fld_pos)) {
                    const size_t fld_gt = pblock.find('>', fld_pos);
                    if (fld_gt != std::string_view::npos &&
                        pblock.substr(fld_pos, fld_gt - fld_pos).find("slidenum") != std::string_view::npos) {
                        inside_slidenum = true;
                    }
                }
            }
            if (!inside_slidenum) {
                para_text += decode_xml_entities(pblock.substr(topen_end + 1, tend - (topen_end + 1)));
            }
            pos = tend + 6;
        }
        const std::string cleaned = trim(para_text);
        if (!cleaned.empty()) {
            if (para_count++ > 0) oss << "\n";
            oss << cleaned;
        }
        ppos = pend + 6;
    }
    return trim(oss.str());
}

std::string normalize_ooxml_target(std::string_view base_dir, std::string_view target) {
    if (target.empty()) return {};
    std::string combined;
    if (target.front() == '/') {
        combined = std::string(target.substr(1));
    } else if (!base_dir.empty()) {
        combined = std::string(base_dir) + "/" + std::string(target);
    } else {
        combined = std::string(target);
    }
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= combined.size()) {
        size_t slash = combined.find('/', start);
        if (slash == std::string::npos) slash = combined.size();
        const std::string seg = combined.substr(start, slash - start);
        if (seg == "..") {
            if (!parts.empty()) parts.pop_back();
        } else if (!seg.empty() && seg != ".") {
            parts.push_back(seg);
        }
        if (slash == combined.size()) break;
        start = slash + 1;
    }
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) out.push_back('/');
        out += parts[i];
    }
    return out;
}

std::unordered_map<std::string, std::pair<std::string, std::string>> parse_ooxml_rels(std::string_view rels_xml) {
    // Maps rId -> (Type, Target)
    std::unordered_map<std::string, std::pair<std::string, std::string>> out;
    size_t pos = 0;
    while ((pos = rels_xml.find("<Relationship", pos)) != std::string_view::npos) {
        const size_t end = rels_xml.find('>', pos);
        if (end == std::string_view::npos) break;
        const std::string_view tag = rels_xml.substr(pos, end - pos + 1);
        const std::string id = extract_xml_attr(tag, "Id");
        const std::string type = extract_xml_attr(tag, "Type");
        const std::string target = extract_xml_attr(tag, "Target");
        if (!id.empty() && !target.empty()) {
            out[id] = {type, target};
        }
        pos = end + 1;
    }
    return out;
}

bool is_supported_ppt_media_ext(std::string_view path) {
    const std::string low = to_lower(std::filesystem::path(path).extension().string());
    return low == ".png" || low == ".jpg" || low == ".jpeg" || low == ".webp" ||
           low == ".bmp" || low == ".gif" || low == ".tif" || low == ".tiff" ||
           low == ".mp4" || low == ".mov" || low == ".m4v";
}

FormatImportReport import_pptx_presentation(db::Database& db, const std::string& pptx_path) {
    const auto unpacked = unpack_pptx_presentation(pptx_path);
    return commit_unpacked_pptx(db, unpacked);
}

} // namespace

bool is_pptx_zip_file(const std::string& file_path) {
    if (file_path.empty()) return false;
    std::ifstream f(file_path, std::ios::binary);
    char magic[4]{};
    f.read(magic, 4);
    return f.gcount() == 4 && magic[0] == 'P' && magic[1] == 'K' && magic[2] == 3 && magic[3] == 4;
}

UnpackedPptxPresentation unpack_pptx_presentation(const std::string& pptx_path) {
    namespace fs = std::filesystem;
    UnpackedPptxPresentation out;

    bundle::StreamingZipReader reader;
    if (!reader.open(pptx_path)) {
        out.error = "Unable to unpack .pptx ZIP archive.";
        return out;
    }

    auto read_entry_str = [&](const std::string& key) -> std::string {
        const auto* info = reader.find(key);
        if (!info) return {};
        std::vector<uint8_t> buf;
        if (!reader.read_entry_memory(*info, buf, 16ULL * 1024ULL * 1024ULL)) return {};
        return std::string(reinterpret_cast<const char*>(buf.data()), buf.size());
    };

    out.title = fs::path(pptx_path).stem().string();
    if (const std::string core_xml = read_entry_str("docProps/core.xml"); !core_xml.empty()) {
        auto grab_tag = [&](std::string_view tag_name) -> std::string {
            const std::string open = "<" + std::string(tag_name);
            const std::string close = "</" + std::string(tag_name) + ">";
            const size_t a = core_xml.find(open);
            if (a == std::string_view::npos) return {};
            const size_t gt = core_xml.find('>', a);
            if (gt == std::string_view::npos) return {};
            const size_t b = core_xml.find(close, gt + 1);
            if (b == std::string_view::npos) return {};
            return trim(decode_xml_entities(std::string_view(core_xml).substr(gt + 1, b - (gt + 1))));
        };
        if (const std::string t = grab_tag("dc:title"); !t.empty()) out.title = t;
        if (const std::string c = grab_tag("dc:creator"); !c.empty()) out.author = c;
    }

    std::vector<std::string> ordered_slide_paths;
    const std::string pres_xml = read_entry_str("ppt/presentation.xml");
    const std::string pres_rels_xml = read_entry_str("ppt/_rels/presentation.xml.rels");
    if (!pres_xml.empty() && !pres_rels_xml.empty()) {
        const auto pres_rels = parse_ooxml_rels(pres_rels_xml);
        size_t pos = 0;
        while ((pos = pres_xml.find("<p:sldId", pos)) != std::string::npos) {
            const size_t after = pos + 8;
            if (after < pres_xml.size() && !std::isspace(static_cast<unsigned char>(pres_xml[after])) && pres_xml[after] != '>' && pres_xml[after] != '/') {
                pos = after;
                continue;
            }
            const size_t end = pres_xml.find('>', pos);
            if (end == std::string::npos) break;
            const std::string_view tag = std::string_view(pres_xml).substr(pos, end - pos + 1);
            const std::string rid = extract_xml_attr(tag, "r:id");
            auto rit = pres_rels.find(rid);
            if (rit != pres_rels.end()) {
                const std::string resolved = normalize_ooxml_target("ppt", rit->second.second);
                if (reader.find(resolved) != nullptr) {
                    ordered_slide_paths.push_back(resolved);
                }
            }
            pos = end + 1;
        }
    }

    if (ordered_slide_paths.empty()) {
        std::vector<std::pair<int, std::string>> numbered;
        for (const auto& info : reader.entries()) {
            if (info.name.rfind("ppt/slides/slide", 0) != 0 || !info.name.ends_with(".xml")) continue;
            const std::string num_str = info.name.substr(16, info.name.size() - 16 - 4);
            try {
                numbered.emplace_back(std::stoi(num_str), info.name);
            } catch (...) {}
        }
        std::sort(numbered.begin(), numbered.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (auto& [_, p] : numbered) ordered_slide_paths.push_back(std::move(p));
    }

    uint64_t hash = 14695981039346656037ULL;
    for (unsigned char c : pptx_path) {
        hash ^= c;
        hash *= 1099511628211ULL;
    }
    std::ostringstream hash_oss;
    hash_oss << std::hex << hash;
    const fs::path media_cache_dir = fs::temp_directory_path() / "prezent_pptx_media" / hash_oss.str();
    std::unordered_map<std::string, std::string> already_extracted;

    for (size_t idx = 0; idx < ordered_slide_paths.size(); ++idx) {
        const std::string& slide_path = ordered_slide_paths[idx];
        const std::string slide_xml = read_entry_str(slide_path);
        if (slide_xml.empty()) continue;

        const std::string stext = extract_drawingml_paragraphs(slide_xml, false);
        const std::string slide_filename = fs::path(slide_path).filename().string();
        const std::string rels_path = "ppt/slides/_rels/" + slide_filename + ".rels";
        std::string slide_notes;
        std::string slide_media_path;

        if (const std::string srels_xml = read_entry_str(rels_path); !srels_xml.empty()) {
            const auto srels = parse_ooxml_rels(srels_xml);
            uint64_t best_media_bytes = 0;
            const bundle::ZipEntryInfo* best_media_info = nullptr;
            std::string best_media_key;

            for (const auto& [_, pair_tt] : srels) {
                const auto& [rel_type, rel_target] = pair_tt;
                const std::string resolved = normalize_ooxml_target("ppt/slides", rel_target);
                if (rel_type.find("notesSlide") != std::string::npos) {
                    const std::string notes_xml = read_entry_str(resolved);
                    if (!notes_xml.empty()) {
                        slide_notes = extract_drawingml_paragraphs(notes_xml, true);
                    }
                } else if (rel_type.find("/image") != std::string::npos ||
                           rel_type.find("/video") != std::string::npos ||
                           rel_type.find("/media") != std::string::npos ||
                           is_supported_ppt_media_ext(resolved)) {
                    if (const auto* minfo = reader.find(resolved); minfo && is_supported_ppt_media_ext(resolved)) {
                        const uint64_t sz = std::max(minfo->uncomp_size, minfo->comp_size);
                        if (sz > best_media_bytes) {
                            best_media_bytes = sz;
                            best_media_info = minfo;
                            best_media_key = resolved;
                        }
                    }
                }
            }

            if (best_media_info && !best_media_key.empty()) {
                auto cached = already_extracted.find(best_media_key);
                if (cached != already_extracted.end()) {
                    slide_media_path = cached->second;
                } else {
                    std::error_code ec;
                    fs::create_directories(media_cache_dir, ec);
                    const std::string fname = fs::path(best_media_key).filename().string();
                    const fs::path dest = media_cache_dir / ("slide_" + std::to_string(idx + 1) + "_" + fname);
                    if (reader.extract_entry_to_file(*best_media_info, dest.string())) {
                        slide_media_path = dest.string();
                        already_extracted[best_media_key] = slide_media_path;
                        ++out.extracted_media_count;
                    }
                }
            }
        }

        if (!slide_notes.empty()) ++out.notes_slides_count;
        if (stext.empty() && slide_media_path.empty()) continue;

        const bool graphic_only = stext.empty() && !slide_media_path.empty();
        const std::string label = graphic_only
            ? ("Slide " + std::to_string(idx + 1) + " · Graphic")
            : ("Slide " + std::to_string(idx + 1));
        const std::string color = graphic_only ? "#7C3AED" : "#0284C7";
        out.slides.push_back(db::SlideInput{label, color, stext, slide_notes, slide_media_path});
    }

    if (out.slides.empty()) {
        out.error = "No text or graphic slides found inside .pptx presentation.";
        return out;
    }
    out.ok = true;
    return out;
}

FormatImportReport commit_unpacked_pptx(db::Database& db, const UnpackedPptxPresentation& unpacked) {
    FormatImportReport rep;
    rep.format_detected = "PowerPoint (.pptx)";
    if (!unpacked.ok) {
        rep.message = unpacked.error.empty() ? "Unable to unpack .pptx presentation." : unpacked.error;
        return rep;
    }
    const std::string final_title = unpacked.title.empty() ? "PowerPoint Deck" : unpacked.title;
    if (auto id = db.import_song_item("Imported Presentations", final_title,
                                      unpacked.author, "", "", "pptx", unpacked.slides)) {
        rep.ok = true;
        rep.items_imported = 1;
        rep.slides_imported = static_cast<int32_t>(unpacked.slides.size());
        rep.first_item_id = *id;
        std::ostringstream msg;
        msg << "Imported PowerPoint '" << final_title << "' (" << unpacked.slides.size() << " slides";
        if (unpacked.extracted_media_count > 0) msg << ", " << unpacked.extracted_media_count << " visual graphics";
        if (unpacked.notes_slides_count > 0) msg << ", " << unpacked.notes_slides_count << " speaker notes";
        msg << ").";
        rep.message = msg.str();
    }
    return rep;
}

FormatImportReport import_ecosystem_format_file(db::Database& db, const std::string& file_path) {
    namespace fs = std::filesystem;
    FormatImportReport rep;
    if (file_path.empty() || !fs::exists(file_path)) {
        rep.message = "File not found.";
        return rep;
    }

    const std::string ext = to_lower(fs::path(file_path).extension().string());
    const std::string stem = fs::path(file_path).stem().string();

    // Check binary magic first (SQLite = OpenLP, ZIP = PPTX) — never reads full multi-GB file!
    {
        std::ifstream f(file_path, std::ios::binary);
        char magic[16]{};
        f.read(magic, sizeof(magic));
        const std::streamsize got = f.gcount();
        if (got >= 15 && std::string_view(magic, 15) == "SQLite format 3") {
            return import_openlp_sqlite(db, file_path);
        }
        if (got >= 4 && magic[0] == 'P' && magic[1] == 'K' && magic[2] == 3 && magic[3] == 4) {
            return import_pptx_presentation(db, file_path);
        }
    }

    // Safety guard: text/lyrics formats (ChordPro, SongSelect, OpenLyrics, FreeShow JSON) should never read multi-GB media binaries into RAM
    std::error_code sz_ec;
    const uint64_t fsize = fs::file_size(file_path, sz_ec);
    if (!sz_ec && fsize > 64ULL * 1024ULL * 1024ULL) {
        rep.message = "File exceeds 64 MB text-import limit — drop video/image files directly onto Media or Live Monitor.";
        return rep;
    }

    std::ifstream f(file_path, std::ios::binary);
    if (!f) {
        rep.message = "Unable to open file.";
        return rep;
    }
    std::string content(static_cast<size_t>(fsize), '\0');
    if (fsize > 0) {
        f.read(content.data(), static_cast<std::streamsize>(fsize));
        content.resize(static_cast<size_t>(f.gcount()));
    }
    if (content.empty()) {
        rep.message = "Empty file.";
        return rep;
    }

    std::optional<ParsedEcosystemItem> parsed;
    if (ext == ".xml" || content.find("<song") != std::string::npos) {
        parsed = parse_openlyrics_xml(content, stem);
        if (parsed) rep.format_detected = "OpenLyrics XML";
    }
    if (!parsed && (ext == ".show" || ext == ".json" || content.find("\"slides\"") != std::string::npos)) {
        parsed = parse_freeshow_json(content, stem);
        if (parsed) rep.format_detected = "FreeShow";
    }
    if (!parsed && (ext == ".cho" || ext == ".chopro" || ext == ".crd" || ext == ".pro" ||
                    content.find("{title:") != std::string::npos || content.find("{t:") != std::string::npos ||
                    content.find("{soc}") != std::string::npos)) {
        parsed = parse_chordpro(content, stem);
        if (parsed) rep.format_detected = "ChordPro";
    }
    if (!parsed) {
        parsed = parse_songselect(content, stem);
        if (parsed) rep.format_detected = "SongSelect";
    }

    if (!parsed) {
        rep.message = "Unrecognized song or presentation format.";
        return rep;
    }

    if (auto id = db.import_song_item("Imported Songs", parsed->title, parsed->author,
                                      parsed->copyright, parsed->ccli_number,
                                      parsed->source_origin, parsed->slides)) {
        rep.ok = true;
        rep.items_imported = 1;
        rep.slides_imported = static_cast<int32_t>(parsed->slides.size());
        rep.first_item_id = *id;
        rep.message = "Imported '" + parsed->title + "' via " + rep.format_detected +
                      " (" + std::to_string(parsed->slides.size()) + " slides).";
    } else {
        rep.message = "Database failed to store imported item.";
    }
    return rep;
}

} // namespace prezent::importers
