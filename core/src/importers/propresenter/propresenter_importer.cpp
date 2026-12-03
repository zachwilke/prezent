#include "importers/propresenter/propresenter_importer.hpp"
#include "importers/common/fs_walk.hpp"
#include "importers/common/path_utf8.hpp"

#include "importers/common/protobuf_reader.hpp"
#include "importers/common/rtf_parser.hpp"
#include "importers/common/utf8_sanitize.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace prezent::importers {

namespace {

std::string to_lower(std::string_view s) {
    std::string out(s.size(), '\0');
    std::transform(s.begin(), s.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::string trim(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return std::string(s);
}

// Presentation documents are text plus references to media; anything larger than this is not one,
// and reading it whole would only exhaust memory.
constexpr uintmax_t kMaxDocumentBytes = 128ULL * 1024ULL * 1024ULL;

std::string read_bytes_string(const std::filesystem::path& p) {
    std::error_code ec;
    if (std::filesystem::file_size(p, ec) > kMaxDocumentBytes || ec) return {};
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs) return {};
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

std::string xml_attr(std::string_view tag, std::string_view name) {
    const std::string needle = std::string(name) + "=\"";
    const size_t pos = tag.find(needle);
    if (pos == std::string_view::npos) return {};
    const size_t val_start = pos + needle.size();
    const size_t val_end = tag.find('"', val_start);
    if (val_end == std::string_view::npos) return {};
    return std::string(tag.substr(val_start, val_end - val_start));
}

// Parse rv.data.Graphics.Element (text -> field 9, rtf_data -> field 3)
void extract_text_from_graphics_element(std::span<const uint8_t> data, int depth, std::vector<std::string>& texts) {
    ProtoReader r(data, depth);
    ProtoField f;
    while (r.next_field(f)) {
        if (f.wire_type != WireType::LengthDelimited) continue;
        // Field 9 is Text message; inside Text, field 3 is rtf_data bytes
        if (f.field_number == 9) {
            ProtoReader tr = r.sub_reader(f.bytes);
            ProtoField tf;
            while (tr.next_field(tf)) {
                if (tf.field_number == 3 && tf.wire_type == WireType::LengthDelimited) {
                    const std::string plain = trim(rtf_to_plain_text(tf.as_string()));
                    if (!plain.empty()) texts.push_back(plain);
                }
            }
        }
    }
}

// Parse rv.data.Slide (elements -> field 1 -> rv.data.Slide.Element { element [1] })
void extract_text_from_slide(std::span<const uint8_t> data, int depth, std::vector<std::string>& texts) {
    ProtoReader r(data, depth);
    ProtoField f;
    while (r.next_field(f)) {
        if (f.wire_type != WireType::LengthDelimited) continue;
        if (f.field_number == 1) {
            // Slide.Element wrapper: field 1 is Graphics.Element
            ProtoReader er = r.sub_reader(f.bytes);
            ProtoField ef;
            while (er.next_field(ef)) {
                if (ef.field_number == 1 && ef.wire_type == WireType::LengthDelimited) {
                    extract_text_from_graphics_element(ef.bytes, er.depth() + 1, texts);
                }
            }
        }
    }
}

// Parse rv.data.Action (slide [12] -> presentation [2] -> base_slide [1], or notes)
void extract_from_action(std::span<const uint8_t> data, int depth, std::vector<std::string>& texts, std::string& notes) {
    ProtoReader r(data, depth);
    ProtoField f;
    while (r.next_field(f)) {
        if (f.wire_type != WireType::LengthDelimited) continue;
        if (f.field_number == 12) { // Action.SlideType
            ProtoReader sr = r.sub_reader(f.bytes);
            ProtoField sf;
            while (sr.next_field(sf)) {
                if (sf.field_number == 2 && sf.wire_type == WireType::LengthDelimited) { // PresentationSlide
                    ProtoReader pr = sr.sub_reader(sf.bytes);
                    ProtoField pf;
                    while (pr.next_field(pf)) {
                        if (pf.field_number == 1 && pf.wire_type == WireType::LengthDelimited) { // base_slide
                            extract_text_from_slide(pf.bytes, pr.depth() + 1, texts);
                        } else if (pf.field_number == 2 && pf.wire_type == WireType::LengthDelimited) { // notes
                            ProtoReader nr = pr.sub_reader(pf.bytes);
                            ProtoField nf;
                            while (nr.next_field(nf)) {
                                if (nf.field_number == 1 && nf.wire_type == WireType::LengthDelimited) {
                                    const std::string n = trim(rtf_to_plain_text(nf.as_string()));
                                    if (!n.empty()) notes = n;
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

// Forward-compatible recursive RTF collector used as fallback for future Pro19/20+ schema shifts
void scan_embedded_rtf_fallback(std::span<const uint8_t> data, int depth, std::vector<std::string>& out) {
    if (depth > 16) return;
    ProtoReader r(data, depth);
    ProtoField f;
    while (r.next_field(f)) {
        if (f.wire_type != WireType::LengthDelimited || f.bytes.size() < 6) continue;
        const std::string_view sv = f.as_string();
        if (sv.rfind("{\\rtf", 0) == 0) {
            const std::string plain = trim(rtf_to_plain_text(sv));
            if (!plain.empty()) out.push_back(plain);
        } else {
            scan_embedded_rtf_fallback(f.bytes, depth + 1, out);
        }
    }
}

struct ParsedCue {
    std::string uuid;
    std::string name;
    std::string text;
    std::string notes;
};

ParsedCue parse_pro7_cue(std::span<const uint8_t> data, int depth) {
    ParsedCue cue;
    std::vector<std::string> texts;
    ProtoReader r(data, depth);
    ProtoField f;
    while (r.next_field(f)) {
        if (f.wire_type != WireType::LengthDelimited) continue;
        if (f.field_number == 1) {
            // UUID message: field 1 is string
            ProtoReader ur = r.sub_reader(f.bytes);
            ProtoField uf;
            while (ur.next_field(uf)) {
                if (uf.field_number == 1 && uf.wire_type == WireType::LengthDelimited) {
                    cue.uuid = std::string(uf.as_string());
                }
            }
        } else if (f.field_number == 2) {
            cue.name = std::string(f.as_string());
        } else if (f.field_number == 10) {
            extract_from_action(f.bytes, r.depth() + 1, texts, cue.notes);
        }
    }
    for (size_t i = 0; i < texts.size(); ++i) {
        if (i > 0) cue.text += "\n";
        cue.text += texts[i];
    }
    return cue;
}

// Importer output boundary: everything handed on must be valid UTF-8 (see utf8_sanitize.hpp).
void sanitize_song_utf8(ImportedSong& song) {
    sanitize_utf8(song.library_name);
    sanitize_utf8(song.title);
    sanitize_utf8(song.author);
    sanitize_utf8(song.copyright);
    sanitize_utf8(song.ccli_number);
    sanitize_slides_utf8(song.slides);
}

} // namespace

std::string group_color_for_label(std::string_view label) {
    const std::string low = to_lower(label);
    if (low.find("pre-chorus") != std::string::npos || low.find("prechorus") != std::string::npos) return "#0284C7";
    if (low.find("chorus") != std::string::npos || low.find("refrain") != std::string::npos) return "#0D9488";
    if (low.find("bridge") != std::string::npos) return "#7C3AED";
    if (low.find("tag") != std::string::npos || low.find("outro") != std::string::npos || low.find("ending") != std::string::npos) return "#E11D48";
    if (low.find("intro") != std::string::npos || low.find("interlude") != std::string::npos) return "#475569";
    if (low.find("scripture") != std::string::npos) return "#D97706";
    return "#4F46E5"; // Verse default
}

std::string base64_decode(std::string_view encoded) {
    static constexpr std::array<int8_t, 256> kTable = [] {
        std::array<int8_t, 256> t{};
        t.fill(-1);
        for (int i = 'A'; i <= 'Z'; ++i) t[static_cast<size_t>(i)] = static_cast<int8_t>(i - 'A');
        for (int i = 'a'; i <= 'z'; ++i) t[static_cast<size_t>(i)] = static_cast<int8_t>(i - 'a' + 26);
        for (int i = '0'; i <= '9'; ++i) t[static_cast<size_t>(i)] = static_cast<int8_t>(i - '0' + 52);
        t['+'] = 62;
        t['/'] = 63;
        return t;
    }();

    std::string out;
    out.reserve(encoded.size() * 3 / 4);
    uint32_t val = 0;
    int bits = -8;
    for (unsigned char c : encoded) {
        if (c == '=') break;
        const int8_t d = kTable[c];
        if (d < 0) continue;
        val = (val << 6) | static_cast<uint32_t>(d);
        bits += 6;
        if (bits >= 0) {
            out.push_back(static_cast<char>((val >> bits) & 0xFFu));
            bits -= 8;
        }
    }
    return out;
}

ImportedSong parse_pro6_xml(std::string_view xml, std::string_view fallback_title, std::string_view library_name) {
    ImportedSong song;
    song.library_name = std::string(library_name);
    song.title = std::string(fallback_title);
    song.source_origin = "propresenter";

    // Header metadata from <RVPresentationDocument ...>
    if (const size_t doc_pos = xml.find("<RVPresentationDocument"); doc_pos != std::string_view::npos) {
        const size_t doc_end = xml.find('>', doc_pos);
        if (doc_end != std::string_view::npos) {
            const std::string_view tag = xml.substr(doc_pos, doc_end - doc_pos);
            const std::string t = xml_attr(tag, "CCLISongTitle");
            if (!t.empty()) song.title = t;
            song.author = xml_attr(tag, "CCLIAuthor");
            song.copyright = xml_attr(tag, "CCLICopyrightYear");
            song.ccli_number = xml_attr(tag, "CCLISongNumber");
        }
    }

    std::string current_group = "Slide";
    bool nsstring_close_missing = false;  // once no "</NSString>" follows, never search again (keeps this linear)
    size_t pos = 0;
    while (pos < xml.size()) {
        const size_t lt = xml.find('<', pos);
        if (lt == std::string_view::npos) break;
        const size_t gt = xml.find('>', lt + 1);
        if (gt == std::string_view::npos) break;
        const std::string_view tag = xml.substr(lt + 1, gt - lt - 1);
        pos = gt + 1;

        if (tag.rfind("RVSlideGrouping", 0) == 0) {
            const std::string gname = xml_attr(tag, "name");
            if (!gname.empty()) current_group = gname;
        } else if (tag.rfind("NSString", 0) == 0) {
            const std::string rv_name = xml_attr(tag, "rvXMLIvarName");
            if (!nsstring_close_missing && (rv_name == "RTFData" || rv_name == "PlainText")) {
                const size_t close = xml.find("</NSString>", pos);
                nsstring_close_missing = close == std::string_view::npos;
                if (close != std::string_view::npos) {
                    const std::string raw = base64_decode(xml.substr(pos, close - pos));
                    const std::string plain = trim(rv_name == "RTFData" ? rtf_to_plain_text(raw) : raw);
                    if (!plain.empty()) {
                        ImportedSlide sl;
                        sl.group_label = current_group;
                        sl.group_color = group_color_for_label(current_group);
                        sl.plain_text = plain;
                        song.slides.push_back(std::move(sl));
                    }
                    pos = close + 11;
                }
            }
        }
    }
    sanitize_song_utf8(song);
    return song;
}

ImportedSong parse_pro7_protobuf(std::span<const uint8_t> bytes, std::string_view fallback_title, std::string_view library_name) {
    ImportedSong song;
    song.library_name = std::string(library_name);
    song.title = std::string(fallback_title);
    song.source_origin = "propresenter";

    std::vector<ParsedCue> cues;
    std::unordered_map<std::string, std::string> cue_uuid_to_group;

    ProtoReader r(bytes);
    ProtoField f;
    while (r.next_field(f)) {
        if (f.wire_type != WireType::LengthDelimited) continue;

        if (f.field_number == 2) {
            // Presentation.name
            const std::string n = trim(f.as_string());
            if (!n.empty()) song.title = n;
        } else if (f.field_number == 8) {
            // Presentation.ccli
            ProtoReader cr = r.sub_reader(f.bytes);
            ProtoField cf;
            while (cr.next_field(cf)) {
                if (cf.wire_type == WireType::LengthDelimited) {
                    if (cf.field_number == 1) song.author = trim(cf.as_string());
                    else if (cf.field_number == 4 && song.title.empty()) song.title = trim(cf.as_string());
                    else if (cf.field_number == 5) song.copyright = trim(cf.as_string());
                } else if (cf.wire_type == WireType::Varint && cf.field_number == 6) {
                    song.ccli_number = std::to_string(cf.varint);
                }
            }
        } else if (f.field_number == 12) {
            // Presentation.cues (repeated Cue)
            cues.push_back(parse_pro7_cue(f.bytes, r.depth() + 1));
        } else if (f.field_number == 13) {
            // Presentation.cue_groups (CueGroup { group [1] { name [2] }, cue_identifiers [2] { string [1] } })
            std::string group_name;
            std::vector<std::string> uuids;
            ProtoReader gr = r.sub_reader(f.bytes);
            ProtoField gf;
            while (gr.next_field(gf)) {
                if (gf.wire_type != WireType::LengthDelimited) continue;
                if (gf.field_number == 1) {
                    ProtoReader inner = gr.sub_reader(gf.bytes);
                    ProtoField inf;
                    while (inner.next_field(inf)) {
                        if (inf.field_number == 2 && inf.wire_type == WireType::LengthDelimited) {
                            group_name = trim(inf.as_string());
                        }
                    }
                } else if (gf.field_number == 2) {
                    ProtoReader ur = gr.sub_reader(gf.bytes);
                    ProtoField uf;
                    while (ur.next_field(uf)) {
                        if (uf.field_number == 1 && uf.wire_type == WireType::LengthDelimited) {
                            uuids.emplace_back(uf.as_string());
                        }
                    }
                }
            }
            if (!group_name.empty()) {
                for (const auto& u : uuids) cue_uuid_to_group[u] = group_name;
            }
        }
    }

    for (const auto& cue : cues) {
        if (cue.text.empty()) continue;
        ImportedSlide sl;
        if (auto it = cue_uuid_to_group.find(cue.uuid); it != cue_uuid_to_group.end()) {
            sl.group_label = it->second;
        } else {
            sl.group_label = cue.name.empty() ? "Slide" : cue.name;
        }
        sl.group_color = group_color_for_label(sl.group_label);
        sl.plain_text = cue.text;
        sl.notes = cue.notes;
        song.slides.push_back(std::move(sl));
    }

    // Forward-compatibility fallback if future ProPresenter moves Cue field IDs
    if (song.slides.empty()) {
        std::vector<std::string> fallback_texts;
        scan_embedded_rtf_fallback(bytes, 0, fallback_texts);
        for (size_t i = 0; i < fallback_texts.size(); ++i) {
            ImportedSlide sl;
            sl.group_label = "Slide " + std::to_string(i + 1);
            sl.group_color = "#4F46E5";
            sl.plain_text = fallback_texts[i];
            song.slides.push_back(std::move(sl));
        }
    }

    sanitize_song_utf8(song);
    return song;
}

MigrationScanSummary scan_propresenter_workspace(const std::string& root_dir) {
    namespace fs = std::filesystem;
    MigrationScanSummary summary;
    summary.source_kind = "propresenter";
    summary.root_path = root_dir;

    std::error_code ec;
    const fs::path root = path_from_utf8(root_dir);
    if (!fs::exists(root, ec)) {
        summary.summary_note = "Directory not found.";
        return summary;
    }

    std::unordered_map<std::string, bool> libraries_seen;
    for (const fs::path& entry_path : importers::list_regular_files_recursive(root)) {
        const std::string ext = to_lower(path_to_utf8(entry_path.extension()));
        if (ext == ".pro" || ext == ".pro6") {
            ++summary.song_or_presentation_count;
            libraries_seen[path_to_utf8(entry_path.parent_path().filename())] = true;
        } else if (ext == ".proplaylist") {
            ++summary.playlist_or_schedule_count;
        } else if (ext == ".protheme") {
            ++summary.theme_count;
        } else if (ext == ".proprops") {
            ++summary.prop_count;
        } else if (ext == ".prostage") {
            ++summary.stage_layout_count;
        } else if (ext == ".mp4" || ext == ".mov" || ext == ".jpg" || ext == ".jpeg" || ext == ".png" || ext == ".mp3" || ext == ".wav") {
            ++summary.media_count;
        }
    }

    summary.library_count = static_cast<int32_t>(libraries_seen.size());
    summary.found = summary.song_or_presentation_count > 0 || summary.playlist_or_schedule_count > 0;
    std::ostringstream oss;
    oss << "Found " << summary.song_or_presentation_count << " presentations across "
        << summary.library_count << " libraries, " << summary.playlist_or_schedule_count
        << " playlists, " << summary.theme_count << " themes, " << summary.media_count << " media files.";
    summary.summary_note = oss.str();
    return summary;
}

MigrationImportReport import_propresenter_workspace(db::ImportSink& db, const std::string& root_dir) {
    namespace fs = std::filesystem;
    MigrationImportReport report;
    report.source_kind = "propresenter";

    std::error_code ec;
    const fs::path root = path_from_utf8(root_dir);
    if (!fs::exists(root, ec)) {
        report.error_message = "ProPresenter workspace not found: " + root_dir;
        return report;
    }

    std::vector<fs::path> pres_files;
    std::vector<fs::path> theme_files;
    std::vector<fs::path> prop_files;
    std::vector<fs::path> stage_files;

    for (const fs::path& entry_path : importers::list_regular_files_recursive(root)) {
        const std::string ext = to_lower(path_to_utf8(entry_path.extension()));
        if (ext == ".pro" || ext == ".pro6") pres_files.push_back(entry_path);
        else if (ext == ".protheme") theme_files.push_back(entry_path);
        else if (ext == ".proprops") prop_files.push_back(entry_path);
        else if (ext == ".prostage") stage_files.push_back(entry_path);
    }
    std::sort(pres_files.begin(), pres_files.end());
    std::sort(theme_files.begin(), theme_files.end());
    std::sort(prop_files.begin(), prop_files.end());
    std::sort(stage_files.begin(), stage_files.end());

    if (pres_files.empty() && theme_files.empty() && prop_files.empty() && stage_files.empty()) {
        report.error_message = "No ProPresenter (.pro, .pro6, .proTheme, .proProps, .proStage) files found in " + root_dir;
        return report;
    }

    for (const auto& file : pres_files) {
        const std::string ext = to_lower(path_to_utf8(file.extension()));
        const std::string lib_name = path_to_utf8(file.parent_path().filename()).empty()
            ? "ProPresenter"
            : path_to_utf8(file.parent_path().filename());
        const std::string fallback_title = path_to_utf8(file.stem());
        const std::string raw = read_bytes_string(file);
        if (raw.empty()) {
            report.warnings.push_back("Empty or oversized file skipped: " + path_to_utf8(file.filename()));
            continue;
        }

        ImportedSong song = (ext == ".pro6")
            ? parse_pro6_xml(raw, fallback_title, lib_name)
            : parse_pro7_protobuf(
                  std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(raw.data()), raw.size()),
                  fallback_title,
                  lib_name);

        if (song.slides.empty()) {
            report.warnings.push_back("No text slides extracted from: " + path_to_utf8(file.filename()));
            continue;
        }

        std::vector<db::SlideInput> slides;
        slides.reserve(song.slides.size());
        for (const auto& s : song.slides) {
            slides.push_back(db::SlideInput{s.group_label, s.group_color, s.plain_text, s.notes, s.background_media_path});
        }

        if (db.import_song_item(song.library_name, song.title, song.author, song.copyright, song.ccli_number, "propresenter", slides)) {
            ++report.items_imported;
            report.slides_imported += static_cast<int32_t>(slides.size());
        } else {
            report.warnings.push_back("Database error importing: " + song.title);
        }
    }

    // Phase 2: Import .proTheme templates (schema-tolerant Protobuf)
    for (const auto& tf : theme_files) {
        const std::string raw = read_bytes_string(tf);
        std::string theme_name = path_to_utf8(tf.stem());
        if (!raw.empty()) {
            ProtoReader r(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(raw.data()), raw.size()));
            ProtoField f;
            while (r.next_field(f)) {
                if (f.field_number == 2 && f.wire_type == WireType::LengthDelimited) {
                    const std::string n = trim(f.as_string());
                    if (!n.empty()) theme_name = n;
                    break;
                }
            }
        }
        sanitize_utf8(theme_name);
        const std::string low = to_lower(theme_name);
        db::ThemeRecord theme;
        theme.name = theme_name;
        theme.layout_style = (low.find("lower") != std::string::npos || low.find("stream") != std::string::npos)
            ? PREZENT_THEME_LOWER_THIRD
            : (low.find("scripture") != std::string::npos ? PREZENT_THEME_SCRIPTURE : PREZENT_THEME_FULLSCREEN);
        theme.transparent_bg = (theme.layout_style == PREZENT_THEME_LOWER_THIRD);
        theme.font_size_ratio = theme.transparent_bg ? 0.044f : 0.062f;
        theme.scrim_color = theme.transparent_bg ? "#0B0D12CC" : "#00000000";
        theme.source_origin = "propresenter";
        if (db.upsert_theme(theme)) ++report.themes_imported;
    }

    // Phase 2: Import .proProps persistent overlays
    for (const auto& pf : prop_files) {
        const std::string raw = read_bytes_string(pf);
        if (raw.empty()) continue;
        std::span<const uint8_t> bytes(reinterpret_cast<const uint8_t*>(raw.data()), raw.size());
        ProtoReader r(bytes);
        ProtoField f;
        int extracted = 0;
        while (r.next_field(f)) {
            if (f.field_number == 2 && f.wire_type == WireType::LengthDelimited) {
                std::string prop_name;
                std::vector<std::string> texts;
                ProtoReader pr = r.sub_reader(f.bytes);
                ProtoField pf2;
                while (pr.next_field(pf2)) {
                    if (pf2.field_number == 2 && pf2.wire_type == WireType::LengthDelimited) {
                        prop_name = trim(pf2.as_string());
                        sanitize_utf8(prop_name);
                    }
                }
                scan_embedded_rtf_fallback(f.bytes, 1, texts);
                if (!prop_name.empty() || !texts.empty()) {
                    db::PropRecord prop;
                    prop.name = prop_name.empty() ? path_to_utf8(pf.stem()) : prop_name;
                    prop.text_content = texts.empty() ? prop.name : texts[0];
                    prop.position = "bottom_left";
                    prop.source_origin = "propresenter";
                    if (db.upsert_prop(prop)) {
                        ++report.props_imported;
                        ++extracted;
                    }
                }
            }
        }
        if (extracted == 0) {
            db::PropRecord prop;
            prop.name = path_to_utf8(pf.stem());
            prop.text_content = prop.name;
            prop.source_origin = "propresenter";
            if (db.upsert_prop(prop)) ++report.props_imported;
        }
    }

    // Phase 2: Import .proStage confidence monitor layouts
    for (const auto& sf : stage_files) {
        const std::string raw = read_bytes_string(sf);
        int imported_here = 0;
        if (!raw.empty()) {
            ProtoReader r(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(raw.data()), raw.size()));
            ProtoField f;
            while (r.next_field(f)) {
                if (f.field_number == 2 && f.wire_type == WireType::LengthDelimited) {
                    std::string layout_name;
                    ProtoReader lr = r.sub_reader(f.bytes);
                    ProtoField lf;
                    while (lr.next_field(lf)) {
                        if (lf.field_number == 2 && lf.wire_type == WireType::LengthDelimited) {
                            layout_name = trim(lf.as_string());
                            sanitize_utf8(layout_name);
                            break;
                        }
                    }
                    if (!layout_name.empty()) {
                        db::StageLayoutRecord lay;
                        lay.name = layout_name;
                        lay.source_origin = "propresenter";
                        if (db.upsert_stage_layout(lay)) {
                            ++report.stage_layouts_imported;
                            ++imported_here;
                        }
                    }
                }
            }
        }
        if (imported_here == 0) {
            db::StageLayoutRecord lay;
            lay.name = path_to_utf8(sf.stem());
            lay.source_origin = "propresenter";
            if (db.upsert_stage_layout(lay)) ++report.stage_layouts_imported;
        }
    }

    report.warnings_count = static_cast<int32_t>(report.warnings.size());
    report.ok = (report.items_imported + report.themes_imported + report.props_imported + report.stage_layouts_imported) > 0;
    if (!report.ok && report.error_message.empty()) {
        report.error_message = "No importable ProPresenter assets extracted.";
    }
    return report;
}

} // namespace prezent::importers
