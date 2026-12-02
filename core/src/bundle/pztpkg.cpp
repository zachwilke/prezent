#include "bundle/pztpkg.hpp"
#include "bundle/mini_zip.hpp"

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

// Extract balanced {...} object spans from an array starting at '['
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
            }
        }
    }
    return objs;
}

bool is_safe_archive_relpath(std::string_view name) {
    if (name.empty() || name.front() == '/' || name.front() == '\\') return false;
    if (name.find("..") != std::string_view::npos) return false;
    if (name.find(':') != std::string_view::npos) return false;
    return true;
}

} // namespace

BundleReport export_schedule_pztpkg(
    const db::Database& db,
    const std::string& schedule_id,
    const std::string& dest_pztpkg_path,
    bool include_media) {
    namespace fs = std::filesystem;
    BundleReport rep;
    if (dest_pztpkg_path.empty()) {
        rep.message = "Destination path is empty.";
        return rep;
    }

    const auto entries = db.list_schedule_entries(schedule_id);
    std::vector<ZipEntry> zip_entries;
    std::unordered_map<std::string, std::string> packed_media;

    std::ostringstream json;
    json << "{\n  \"format\": \"prezent.pztpkg\",\n  \"version\": \"1.0\",\n  \"items\": [\n";

    for (size_t i = 0; i < entries.size(); ++i) {
        const auto& se = entries[i];
        const auto meta = db.get_library_item(se.item_id);
        const auto slides = db.list_item_slides(se.item_id);

        if (i > 0) json << ",\n";
        json << "    {\n";
        json << "      \"title\": \"" << json_escape(meta ? meta->title : se.display_title) << "\",\n";
        json << "      \"kind\": \"" << json_escape(meta ? meta->kind : se.entry_kind) << "\",\n";
        json << "      \"author\": \"" << json_escape(meta ? meta->author : "") << "\",\n";
        json << "      \"ccli_number\": \"" << json_escape(meta ? meta->ccli_number : "") << "\",\n";
        json << "      \"slides\": [\n";

        for (size_t s = 0; s < slides.size(); ++s) {
            const auto& sl = slides[s];
            std::string media_rel;
            if (include_media && !sl.background_media_path.empty() && fs::exists(sl.background_media_path)) {
                auto it = packed_media.find(sl.background_media_path);
                if (it != packed_media.end()) {
                    media_rel = it->second;
                } else {
                    const std::string fname = fs::path(sl.background_media_path).filename().string();
                    const std::string rel = "media/" + fname;
                    std::ifstream mf(sl.background_media_path, std::ios::binary);
                    if (mf) {
                        ZipEntry ze;
                        ze.name = rel;
                        ze.data.assign(std::istreambuf_iterator<char>(mf), std::istreambuf_iterator<char>());
                        zip_entries.push_back(std::move(ze));
                        packed_media[sl.background_media_path] = rel;
                        media_rel = rel;
                        rep.media_files_count += 1;
                    }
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
            rep.slides_count += 1;
        }
        json << "\n      ]\n    }";
        rep.items_count += 1;
    }
    json << "\n  ]\n}\n";

    const std::string manifest = json.str();
    ZipEntry manifest_entry;
    manifest_entry.name = "manifest.json";
    manifest_entry.data.assign(manifest.begin(), manifest.end());
    zip_entries.insert(zip_entries.begin(), std::move(manifest_entry));

    if (!write_zip_file(dest_pztpkg_path, zip_entries)) {
        rep.message = "Failed to write .pztpkg ZIP file.";
        return rep;
    }

    rep.ok = true;
    rep.message = "Exported .pztpkg bundle (" + std::to_string(rep.items_count) + " items, " +
                  std::to_string(rep.slides_count) + " slides, " +
                  std::to_string(rep.media_files_count) + " media files).";
    return rep;
}

BundleReport import_schedule_pztpkg(
    db::Database& db,
    const std::string& schedule_id,
    const std::string& src_pztpkg_path,
    const std::string& media_extract_dir) {
    namespace fs = std::filesystem;
    BundleReport rep;

    std::vector<ZipEntry> entries;
    if (!read_zip_file(src_pztpkg_path, entries)) {
        rep.message = "Failed to read .pztpkg archive (corrupt or missing).";
        return rep;
    }

    std::string manifest_str;
    std::unordered_map<std::string, std::string> extracted_media;

    for (const auto& e : entries) {
        if (!is_safe_archive_relpath(e.name)) continue;
        if (e.name == "manifest.json") {
            manifest_str.assign(reinterpret_cast<const char*>(e.data.data()), e.data.size());
        } else if (e.name.rfind("media/", 0) == 0 && !media_extract_dir.empty()) {
            std::error_code ec;
            fs::create_directories(media_extract_dir, ec);
            const fs::path dst = fs::path(media_extract_dir) / fs::path(e.name).filename();
            std::ofstream mf(dst, std::ios::binary | std::ios::trunc);
            if (mf) {
                mf.write(reinterpret_cast<const char*>(e.data.data()), static_cast<std::streamsize>(e.data.size()));
                extracted_media[e.name] = dst.string();
                rep.media_files_count += 1;
            }
        }
    }

    if (manifest_str.empty() || manifest_str.find("prezent.pztpkg") == std::string::npos) {
        rep.message = "Missing or invalid manifest.json inside .pztpkg bundle.";
        return rep;
    }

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
        const std::string title = find_json_field(item_sv, "title");
        const std::string author = find_json_field(item_sv, "author");
        const std::string ccli = find_json_field(item_sv, "ccli_number");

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
    return rep;
}

} // namespace prezent::bundle
