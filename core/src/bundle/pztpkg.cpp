#include "bundle/pztpkg.hpp"
#include "bundle/mini_zip.hpp"
#include "importers/common/path_utf8.hpp"
#include "importers/common/utf8_sanitize.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace prezent::bundle {

namespace {

std::string json_escape(std::string_view in) {
    std::string out;
    out.reserve(in.size() + 16);
    for (char c : in) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) >= 0x20) out.push_back(c);
                break;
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

std::string find_json_field(std::string_view obj, std::string_view key) {
    const std::string needle = "\"" + std::string(key) + "\"";
    size_t p = obj.find(needle);
    if (p == std::string_view::npos) return {};
    p = obj.find(':', p + needle.size());
    if (p == std::string_view::npos) return {};
    ++p;
    while (p < obj.size() && (obj[p] == ' ' || obj[p] == '\t' || obj[p] == '\n' || obj[p] == '\r')) ++p;
    if (p >= obj.size() || obj[p] != '"') return {};
    return parse_json_str(obj, p);
}

// Extract balanced {...} object spans from an array starting at '[' (at most kPztpkgMaxItems:
// a manifest of nothing but "{}" must not turn into hundreds of MB of bookkeeping)
std::vector<std::string_view> extract_json_objects_in_array(std::string_view json, size_t array_start) {
    std::vector<std::string_view> objs;
    if (array_start >= json.size() || json[array_start] != '[') return objs;
    int array_depth = 0;
    int obj_depth = 0;
    bool in_str = false;
    bool esc = false;
    size_t obj_begin = 0;

    for (size_t i = array_start; i < json.size(); ++i) {
        const char c = json[i];
        if (in_str) {
            if (esc) { esc = false; }
            else if (c == '\\') { esc = true; }
            else if (c == '"') { in_str = false; }
            continue;
        }
        if (c == '"') { in_str = true; continue; }
        if (c == '[') { ++array_depth; continue; }
        if (c == ']') {
            --array_depth;
            if (array_depth == 0) break;
            continue;
        }
        if (c == '{') {
            if (array_depth == 1 && obj_depth == 0) obj_begin = i;
            ++obj_depth;
        } else if (c == '}') {
            --obj_depth;
            if (array_depth == 1 && obj_depth == 0) {
                objs.push_back(json.substr(obj_begin, i - obj_begin + 1));
                if (objs.size() >= kPztpkgMaxItems) break;
            }
        }
    }
    return objs;
}

std::string ascii_lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

// Plain file name (never a path) for a media entry, used for the archive entry on export and for
// the extracted file on import. Only the last path component survives and every character a
// Windows or macOS volume would refuse or reinterpret is replaced, so a name taken from an
// archive cannot steer extraction outside the bundle's own directory.
std::string portable_file_name(std::string_view raw) {
    const size_t slash = raw.find_last_of("/\\");
    std::string name(slash == std::string_view::npos ? raw : raw.substr(slash + 1));
    if (name.size() > 180) name.erase(0, name.size() - 180);  // keep the extension, stay under NAME_MAX
    for (char& c : name) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u < 0x20 || u == 0x7F || std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos) c = '_';
    }
    while (!name.empty() && (name.back() == '.' || name.back() == ' ')) name.pop_back();  // also "." and ".."
    importers::sanitize_utf8(name);
    if (name.empty()) return "media";

    // Windows resolves these to devices with or without an extension.
    static constexpr const char* kReserved[] = {"con", "prn", "aux", "nul", "com1", "com2", "com3", "com4", "com5", "com6",
                                                "com7", "com8", "com9", "lpt1", "lpt2", "lpt3", "lpt4", "lpt5", "lpt6",
                                                "lpt7", "lpt8", "lpt9"};
    const std::string stem = ascii_lower(std::string_view(name).substr(0, name.find('.')));
    for (const char* r : kReserved) {
        if (stem == r) return "_" + name;
    }
    return name;
}

// Returns `name`, or "<stem>~N<ext>" when it is already taken. Names are compared without ASCII
// case because the volumes media lives on usually fold case; `used` maps each taken name to the
// last suffix tried for it so thousands of same-named files do not rescan from ~2 every time.
std::string claim_unique_name(std::string name, std::unordered_map<std::string, int>& used) {
    const auto [it, fresh] = used.emplace(ascii_lower(name), 1);
    if (fresh) return name;
    int& counter = it->second;  // references into unordered_map survive rehashing
    const size_t dot = name.rfind('.');
    const std::string stem = name.substr(0, dot);
    const std::string ext = (dot == std::string::npos) ? std::string{} : name.substr(dot);
    for (;;) {
        std::string candidate = stem + "~" + std::to_string(++counter) + ext;
        if (used.emplace(ascii_lower(candidate), 1).second) return candidate;
    }
}

} // namespace

PreparedPztpkgExport prepare_schedule_pztpkg(
    const db::Database& db,
    const std::string& schedule_id,
    bool include_media) {
    // Runs under ShowEngine::mu_: read SQLite only — never touch the filesystem here (SMB/NAS shares can stall).
    PreparedPztpkgExport prep;
    prep.include_media = include_media;
    const auto entries = db.list_schedule_entries(schedule_id);
    prep.items.reserve(entries.size());

    for (const auto& se : entries) {
        const auto meta = db.get_library_item(se.item_id);
        PreparedPztpkgItem item;
        item.title = meta ? meta->title : se.display_title;
        item.kind = meta ? meta->kind : se.entry_kind;
        item.author = meta ? meta->author : "";
        item.ccli_number = meta ? meta->ccli_number : "";
        item.slides = db.list_item_slides(se.item_id);
        prep.slides_count += static_cast<int32_t>(item.slides.size());
        prep.items_count += 1;
        prep.items.push_back(std::move(item));
    }
    return prep;
}

BundleReport write_prepared_pztpkg(
    const PreparedPztpkgExport& prep,
    const std::string& dest_pztpkg_path) {
    namespace fs = std::filesystem;
    BundleReport rep;
    rep.items_count = prep.items_count;
    rep.slides_count = prep.slides_count;
    if (dest_pztpkg_path.empty()) {
        rep.message = "Destination path is empty.";
        return rep;
    }

    // Stat referenced media files and assemble manifest.json completely OUTSIDE ShowEngine::mu_.
    std::unordered_map<std::string, std::string> packed_media;
    std::unordered_map<std::string, int> used_media_names;
    std::vector<std::pair<std::string, std::string>> media_to_pack;

    std::ostringstream json;
    json << "{\n  \"format\": \"prezent.pztpkg\",\n  \"version\": \"1.0\",\n  \"items\": [\n";
    for (size_t i = 0; i < prep.items.size(); ++i) {
        const auto& item = prep.items[i];
        if (i > 0) json << ",\n";
        json << "    {\n";
        json << "      \"title\": \"" << json_escape(item.title) << "\",\n";
        json << "      \"kind\": \"" << json_escape(item.kind) << "\",\n";
        json << "      \"author\": \"" << json_escape(item.author) << "\",\n";
        json << "      \"ccli_number\": \"" << json_escape(item.ccli_number) << "\",\n";
        json << "      \"slides\": [\n";

        for (size_t s = 0; s < item.slides.size(); ++s) {
            const auto& sl = item.slides[s];
            std::string media_rel;
            std::error_code media_ec;
            const fs::path media_fs = importers::path_from_utf8(sl.background_media_path);
            if (prep.include_media && !sl.background_media_path.empty() && fs::is_regular_file(media_fs, media_ec) && !media_ec) {
                auto it = packed_media.find(sl.background_media_path);
                if (it != packed_media.end()) {
                    media_rel = it->second;
                } else {
                    // Two different files often share a basename (bg.png in two folders): every
                    // distinct source file gets its own entry name.
                    const std::string rel = "media/" + claim_unique_name(
                        portable_file_name(importers::path_to_utf8(media_fs.filename())), used_media_names);
                    packed_media[sl.background_media_path] = rel;
                    media_to_pack.emplace_back(rel, sl.background_media_path);
                    media_rel = rel;
                    rep.media_files_count += 1;
                }
            }

            if (s > 0) json << ",\n";
            json << "        {"
                 << "\"group_label\": \"" << json_escape(sl.group_label) << "\", "
                 << "\"group_color\": \"" << json_escape(sl.group_color) << "\", "
                 << "\"plain_text\": \"" << json_escape(sl.plain_text) << "\", "
                 << "\"notes\": \"" << json_escape(sl.notes) << "\", "
                 << "\"media_rel\": \"" << json_escape(media_rel) << "\""
                 << "}";
        }
        json << "\n      ]\n    }";
    }
    json << "\n  ]\n}\n";
    const std::string manifest_json = json.str();

    StreamingZipWriter writer;
    if (!writer.open(dest_pztpkg_path)) {
        rep.message = "Failed to open .pztpkg destination file.";
        return rep;
    }

    if (!writer.add_entry_memory(
            "manifest.json",
            std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(manifest_json.data()), manifest_json.size()))) {
        rep.message = "Failed to write manifest.json to .pztpkg bundle.";
        return rep;
    }

    for (const auto& [rel, disk_path] : media_to_pack) {
        if (!writer.add_entry_from_file(rel, disk_path)) {
            rep.message = "Failed to stream media file into .pztpkg bundle: " + rel;
            return rep;
        }
    }

    if (!writer.finalize()) {
        rep.message = "Failed to finalize .pztpkg ZIP64 archive.";
        return rep;
    }

    rep.ok = true;
    rep.message = "Exported .pztpkg bundle (" + std::to_string(rep.items_count) + " items, " +
                  std::to_string(rep.slides_count) + " slides, " +
                  std::to_string(rep.media_files_count) + " media files).";
    return rep;
}

BundleReport export_schedule_pztpkg(
    const db::Database& db,
    const std::string& schedule_id,
    const std::string& dest_pztpkg_path,
    bool include_media) {
    const auto prep = prepare_schedule_pztpkg(db, schedule_id, include_media);
    return write_prepared_pztpkg(prep, dest_pztpkg_path);
}

UnpackedPztpkgArchive unpack_pztpkg_archive(
    const std::string& src_pztpkg_path,
    const std::string& media_extract_dir) {
    namespace fs = std::filesystem;
    UnpackedPztpkgArchive out;

    StreamingZipReader reader;
    if (!reader.open(src_pztpkg_path)) {
        out.error = "Failed to read .pztpkg archive (corrupt or missing).";
        return out;
    }

    // Manifest first: nothing is written to disk for a file that is not a Prezent bundle.
    if (const ZipEntryInfo* manifest = reader.find("manifest.json")) {
        std::vector<uint8_t> buf;
        if (reader.read_entry_memory(*manifest, buf, kPztpkgMaxManifestBytes)) {
            out.manifest_str.assign(reinterpret_cast<const char*>(buf.data()), buf.size());
        }
    }
    if (out.manifest_str.empty() || out.manifest_str.find("prezent.pztpkg") == std::string::npos) {
        out.error = "Missing or invalid manifest.json inside .pztpkg bundle.";
        return out;
    }

    std::vector<const ZipEntryInfo*> media;
    uint64_t media_bytes = 0;
    if (!media_extract_dir.empty()) {
        for (const auto& info : reader.entries()) {
            if (info.name.rfind("media/", 0) != 0) continue;
            // Extraction enforces each entry's declared size, so this sum bounds what gets written.
            if (info.uncomp_size > kPztpkgMaxMediaEntryBytes || info.uncomp_size > kPztpkgMaxTotalMediaBytes - media_bytes) {
                out.error = "Bundle media exceeds the import size limit.";
                return out;
            }
            media_bytes += info.uncomp_size;
            media.push_back(&info);
        }
    }

    if (!media.empty()) {
        // One directory per distinct archive: a later bundle that also ships "media/bg.png" must
        // never replace the file an earlier import's slides are still showing.
        char identity_hex[17]{};
        std::snprintf(identity_hex, sizeof(identity_hex), "%016llx", static_cast<unsigned long long>(reader.identity()));
        const fs::path bundle_dir = importers::path_from_utf8(media_extract_dir) / identity_hex;
        const std::string bundle_dir_utf8 = importers::path_to_utf8(bundle_dir);
        std::error_code ec;
        fs::create_directories(bundle_dir, ec);
        if (ec || bundle_dir_utf8.empty()) {
            out.error = "Unable to create the media folder for this bundle.";
            return out;
        }
        if (!has_free_disk_space(bundle_dir_utf8, media_bytes)) {
            out.error = "Not enough free disk space to unpack this bundle's media (" +
                        std::to_string(media_bytes / (1024ULL * 1024ULL) + 1) + " MB needed).";
            return out;
        }

        std::unordered_map<std::string, int> used_names;
        for (const ZipEntryInfo* info : media) {
            const std::string file_name = claim_unique_name(portable_file_name(info->name), used_names);
            const std::string dst = importers::path_to_utf8(bundle_dir / importers::path_from_utf8(file_name));
            if (reader.extract_entry_to_file(*info, dst, kPztpkgMaxMediaEntryBytes)) {
                out.extracted_media[info->name] = dst;
                out.media_files_count += 1;
            } else {
                out.media_files_failed += 1;
            }
        }
    }

    out.ok = true;
    return out;
}

BundleReport commit_unpacked_pztpkg(
    db::ImportSink& db,
    const std::string& schedule_id,
    const UnpackedPztpkgArchive& unpacked) {
    BundleReport rep;
    rep.media_files_count = unpacked.media_files_count;
    if (!unpacked.ok) {
        rep.message = unpacked.error;
        return rep;
    }

    const std::string& manifest_str = unpacked.manifest_str;
    const auto& extracted_media = unpacked.extracted_media;

    const size_t items_key = manifest_str.find("\"items\"");
    if (items_key == std::string::npos) {
        rep.message = "Manifest has no items array.";
        return rep;
    }
    const size_t arr_start = manifest_str.find('[', items_key);
    if (arr_start == std::string::npos) {
        rep.message = "Malformed items array in manifest.";
        return rep;
    }

    const auto item_objs = extract_json_objects_in_array(manifest_str, arr_start);
    for (const auto item_sv : item_objs) {
        std::string title = find_json_field(item_sv, "title");
        std::string author = find_json_field(item_sv, "author");
        std::string ccli = find_json_field(item_sv, "ccli_number");
        importers::sanitize_utf8(title);
        importers::sanitize_utf8(author);
        importers::sanitize_utf8(ccli);

        std::vector<db::SlideInput> slides;
        const size_t sl_key = item_sv.find("\"slides\"");
        if (sl_key != std::string_view::npos) {
            const size_t sl_arr = item_sv.find('[', sl_key);
            if (sl_arr != std::string_view::npos) {
                for (const auto sl_sv : extract_json_objects_in_array(item_sv, sl_arr)) {
                    db::SlideInput s;
                    s.group_label = find_json_field(sl_sv, "group_label");
                    s.group_color = find_json_field(sl_sv, "group_color");
                    if (s.group_color.empty()) s.group_color = "#4F46E5";
                    s.plain_text = find_json_field(sl_sv, "plain_text");
                    s.notes = find_json_field(sl_sv, "notes");
                    const std::string media_rel = find_json_field(sl_sv, "media_rel");
                    if (auto it = extracted_media.find(media_rel); it != extracted_media.end()) {
                        s.background_media_path = it->second;
                    }
                    slides.push_back(std::move(s));
                }
            }
        }
        if (title.empty() || slides.empty()) continue;
        importers::sanitize_slides_utf8(slides);

        if (auto new_id = db.import_song_item("Imported Bundles", title, author, "", ccli, "pztpkg", slides)) {
            if (!schedule_id.empty()) {
                db.add_item_to_schedule(schedule_id, *new_id, -1);
            }
            rep.items_count += 1;
            rep.slides_count += static_cast<int32_t>(slides.size());
        }
    }

    rep.ok = rep.items_count > 0;
    rep.message = rep.ok
        ? ("Imported .pztpkg bundle (" + std::to_string(rep.items_count) + " items, " +
           std::to_string(rep.slides_count) + " slides, " +
           std::to_string(rep.media_files_count) + " media files).")
        : "No items imported from .pztpkg bundle.";
    if (unpacked.media_files_failed > 0) {
        rep.message += " " + std::to_string(unpacked.media_files_failed) +
                       " media file(s) were damaged or unreadable and were skipped.";
    }
    return rep;
}

BundleReport import_schedule_pztpkg(
    db::ImportSink& db,
    const std::string& schedule_id,
    const std::string& src_pztpkg_path,
    const std::string& media_extract_dir) {
    const auto unpacked = unpack_pztpkg_archive(src_pztpkg_path, media_extract_dir);
    return commit_unpacked_pztpkg(db, schedule_id, unpacked);
}

} // namespace prezent::bundle
