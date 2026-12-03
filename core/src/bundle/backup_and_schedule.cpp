#include "bundle/backup_and_schedule.hpp"
#include "bundle/mini_zip.hpp"
#include "bundle/pztpkg.hpp"
#include "importers/common/path_utf8.hpp"
#include "importers/common/utf8_sanitize.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_set>

namespace prezent::bundle {

namespace {

std::atomic<uint64_t> g_temp_seq{1};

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

bool find_json_bool(std::string_view obj, std::string_view key, bool fallback = false) {
    const std::string needle = "\"" + std::string(key) + "\"";
    size_t p = obj.find(needle);
    if (p == std::string_view::npos) return fallback;
    p = obj.find(':', p + needle.size());
    if (p == std::string_view::npos) return fallback;
    ++p;
    while (p < obj.size() && (obj[p] == ' ' || obj[p] == '\t' || obj[p] == '\n' || obj[p] == '\r')) ++p;
    if (obj.substr(p, 4) == "true") return true;
    if (obj.substr(p, 5) == "false") return false;
    return fallback;
}

std::vector<std::string_view> extract_json_objects_in_array(std::string_view json, size_t array_start, size_t max_items = kPztpkgMaxItems) {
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
                if (objs.size() >= max_items) break;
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

std::string portable_file_name(std::string_view raw) {
    const size_t slash = raw.find_last_of("/\\");
    std::string name(slash == std::string_view::npos ? raw : raw.substr(slash + 1));
    if (name.size() > 180) name.erase(0, name.size() - 180);
    for (char& c : name) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u < 0x20 || u == 0x7F || std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos) c = '_';
    }
    while (!name.empty() && (name.back() == '.' || name.back() == ' ')) name.pop_back();
    importers::sanitize_utf8(name);
    if (name.empty()) return "media";
    return name;
}

std::string claim_unique_name(std::string name, std::unordered_map<std::string, int>& used) {
    const auto [it, fresh] = used.emplace(ascii_lower(name), 1);
    if (fresh) return name;
    int& counter = it->second;
    const size_t dot = name.rfind('.');
    const std::string stem = name.substr(0, dot);
    const std::string ext = (dot == std::string::npos) ? std::string{} : name.substr(dot);
    for (;;) {
        std::string candidate = stem + "~" + std::to_string(++counter) + ext;
        if (used.emplace(ascii_lower(candidate), 1).second) return candidate;
    }
}

bool atomic_replace_file(const std::filesystem::path& tmp_path, const std::filesystem::path& dst_path) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::rename(tmp_path, dst_path, ec);
    if (!ec) return true;
#ifdef _WIN32
    // On Windows std::filesystem::rename fails if target exists in some toolchains; remove then rename.
    fs::remove(dst_path, ec);
    ec.clear();
    fs::rename(tmp_path, dst_path, ec);
    if (!ec) return true;
#endif
    fs::remove(tmp_path, ec);
    return false;
}

} // namespace

std::string current_utc_iso8601() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &t);
#else
    gmtime_r(&t, &utc);
#endif
    char buf[32]{};
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &utc);
    return buf;
}

std::string make_temp_sqlite_path(const std::string& tag) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path dir = fs::temp_directory_path(ec);
    if (ec || dir.empty()) dir = fs::current_path(ec);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    const uint64_t seq = g_temp_seq.fetch_add(1, std::memory_order_relaxed);
    const std::string name = "prezent_" + tag + "_" + std::to_string(ms) + "_" + std::to_string(seq) + ".sqlite3";
    return importers::path_to_utf8(dir / importers::path_from_utf8(name));
}

void cleanup_temp_sqlite(const std::string& temp_sqlite_path) {
    if (temp_sqlite_path.empty()) return;
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::remove(importers::path_from_utf8(temp_sqlite_path), ec);
    fs::remove(importers::path_from_utf8(temp_sqlite_path + "-wal"), ec);
    fs::remove(importers::path_from_utf8(temp_sqlite_path + "-shm"), ec);
}

PreparedBackupSnapshot prepare_backup_snapshot(
    const db::Database& db,
    const std::string& ui_prefs_json,
    bool include_media) {
    PreparedBackupSnapshot prep;
    prep.ui_prefs_json = ui_prefs_json;
    prep.include_media = include_media;
    prep.created_at = current_utc_iso8601();
    prep.stats = db.query_backup_stats();

    if (include_media) {
        std::vector<std::string> paths;
        if (db.list_slide_media_paths(paths)) {
            std::unordered_set<std::string> seen;
            for (auto& p : paths) {
                if (!p.empty() && seen.insert(p).second) {
                    prep.referenced_media_paths.push_back(std::move(p));
                }
            }
        }
    }

    prep.temp_sqlite_path = make_temp_sqlite_path("backup");
    std::string err;
    if (!db.snapshot_to_file(prep.temp_sqlite_path, &err)) {
        cleanup_temp_sqlite(prep.temp_sqlite_path);
        prep.temp_sqlite_path.clear();
        prep.error = err.empty() ? "Failed to snapshot database for backup." : err;
        return prep;
    }

    prep.ok = true;
    return prep;
}

BackupReport write_prepared_backup(
    const PreparedBackupSnapshot& prep,
    const std::string& dest_backup_path) {
    namespace fs = std::filesystem;
    BackupReport rep;
    rep.includes_media = prep.include_media;
    rep.items_count = prep.stats.items_count;
    rep.schedules_count = prep.stats.schedules_count;
    rep.screens_count = prep.stats.screens_count;
    rep.themes_count = prep.stats.themes_count;
    rep.macros_count = prep.stats.macros_count;
    rep.created_at = prep.created_at;

    struct TempGuard {
        std::string path;
        ~TempGuard() { cleanup_temp_sqlite(path); }
    } cleanup{prep.temp_sqlite_path};

    if (!prep.ok || prep.temp_sqlite_path.empty()) {
        rep.message = prep.error.empty() ? "Backup snapshot was not prepared." : prep.error;
        return rep;
    }
    if (dest_backup_path.empty()) {
        rep.message = "Backup destination path is empty.";
        return rep;
    }

    // Collect regular media files to pack (outside ShowEngine::mu_).
    std::vector<std::pair<std::string, std::string>> media_entries;  // (archive_rel, disk_path)
    if (prep.include_media) {
        std::unordered_map<std::string, int> used_names;
        for (const auto& disk_path : prep.referenced_media_paths) {
            std::error_code ec;
            const fs::path p = importers::path_from_utf8(disk_path);
            if (!fs::is_regular_file(p, ec) || ec) continue;
            const std::string rel = "media/" + claim_unique_name(
                portable_file_name(importers::path_to_utf8(p.filename())), used_names);
            media_entries.emplace_back(rel, disk_path);
        }
    }
    rep.media_files_count = static_cast<int32_t>(media_entries.size());

    // Build backup_manifest.json
    std::ostringstream json;
    json << "{\n"
         << "  \"format\": \"prezent.backup\",\n"
         << "  \"version\": \"1.0\",\n"
         << "  \"created_at\": \"" << json_escape(prep.created_at) << "\",\n"
         << "  \"schema_version\": " << db::Database::kSchemaVersion << ",\n"
         << "  \"includes_media\": " << (prep.include_media ? "true" : "false") << ",\n"
         << "  \"counts\": {\n"
         << "    \"items\": " << rep.items_count << ",\n"
         << "    \"schedules\": " << rep.schedules_count << ",\n"
         << "    \"screens\": " << rep.screens_count << ",\n"
         << "    \"themes\": " << rep.themes_count << ",\n"
         << "    \"macros\": " << rep.macros_count << ",\n"
         << "    \"media_files\": " << rep.media_files_count << "\n"
         << "  },\n"
         << "  \"media_map\": [\n";
    for (size_t i = 0; i < media_entries.size(); ++i) {
        if (i > 0) json << ",\n";
        json << "    {\"rel\": \"" << json_escape(media_entries[i].first)
             << "\", \"orig\": \"" << json_escape(media_entries[i].second) << "\"}";
    }
    json << "\n  ]\n}\n";
    const std::string manifest = json.str();

    // Ensure parent directory exists, write atomically via .part sibling.
    const fs::path dest_fs = importers::path_from_utf8(dest_backup_path);
    std::error_code dir_ec;
    if (dest_fs.has_parent_path()) {
        fs::create_directories(dest_fs.parent_path(), dir_ec);
    }
    const std::string part_path = dest_backup_path + ".part";

    StreamingZipWriter writer;
    if (!writer.open(part_path)) {
        rep.message = "Failed to open backup destination file for writing.";
        return rep;
    }

    if (!writer.add_entry_memory(
            "backup_manifest.json",
            std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(manifest.data()), manifest.size()))) {
        rep.message = "Failed to write backup_manifest.json.";
        fs::remove(importers::path_from_utf8(part_path), dir_ec);
        return rep;
    }

    if (!writer.add_entry_from_file("prezent.sqlite3", prep.temp_sqlite_path)) {
        rep.message = "Failed to write SQLite snapshot into backup archive.";
        fs::remove(importers::path_from_utf8(part_path), dir_ec);
        return rep;
    }

    if (!prep.ui_prefs_json.empty()) {
        if (!writer.add_entry_memory(
                "preferences.json",
                std::span<const uint8_t>(
                    reinterpret_cast<const uint8_t*>(prep.ui_prefs_json.data()),
                    prep.ui_prefs_json.size()))) {
            rep.message = "Failed to write UI preferences into backup archive.";
            fs::remove(importers::path_from_utf8(part_path), dir_ec);
            return rep;
        }
    }

    for (const auto& [rel, disk_path] : media_entries) {
        if (!writer.add_entry_from_file(rel, disk_path)) {
            rep.message = "Failed to pack media file into backup archive: " + rel;
            fs::remove(importers::path_from_utf8(part_path), dir_ec);
            return rep;
        }
    }

    if (!writer.finalize()) {
        rep.message = "Failed to finalize .pztbackup archive.";
        fs::remove(importers::path_from_utf8(part_path), dir_ec);
        return rep;
    }

    if (!atomic_replace_file(importers::path_from_utf8(part_path), dest_fs)) {
        rep.message = "Failed to move completed backup into destination path.";
        return rep;
    }

    std::error_code sz_ec;
    rep.total_bytes = static_cast<uint64_t>(fs::file_size(dest_fs, sz_ec));
    rep.ok = true;
    rep.message = "Backed up full configuration (" + std::to_string(rep.items_count) + " library items, " +
                  std::to_string(rep.schedules_count) + " schedule(s), " +
                  std::to_string(rep.screens_count) + " screen(s)).";
    return rep;
}

UnpackedBackupArchive unpack_and_validate_backup(
    const std::string& src_backup_path,
    const std::string& media_extract_dir) {
    namespace fs = std::filesystem;
    UnpackedBackupArchive out;

    StreamingZipReader reader;
    if (!reader.open(src_backup_path)) {
        out.error = "Could not open backup archive (missing, corrupt, or not a .pztbackup file).";
        return out;
    }

    // 1. Verify backup_manifest.json
    std::string manifest_str;
    if (const ZipEntryInfo* mf = reader.find("backup_manifest.json")) {
        std::vector<uint8_t> buf;
        if (reader.read_entry_memory(*mf, buf, kBackupMaxManifestBytes)) {
            manifest_str.assign(reinterpret_cast<const char*>(buf.data()), buf.size());
        }
    }
    if (manifest_str.empty() || find_json_field(manifest_str, "format") != "prezent.backup") {
        out.error = "This file is not a valid Prezent backup (.pztbackup).";
        return out;
    }
    out.created_at = find_json_field(manifest_str, "created_at");
    out.includes_media = find_json_bool(manifest_str, "includes_media", false);

    // 2. Read optional preferences.json
    if (const ZipEntryInfo* pf = reader.find("preferences.json")) {
        std::vector<uint8_t> buf;
        if (reader.read_entry_memory(*pf, buf, kBackupMaxPrefsBytes)) {
            out.ui_prefs_json.assign(reinterpret_cast<const char*>(buf.data()), buf.size());
            importers::sanitize_utf8(out.ui_prefs_json);
        }
    }

    // 3. Extract and validate prezent.sqlite3 into a temp file
    const ZipEntryInfo* db_entry = reader.find("prezent.sqlite3");
    if (!db_entry) {
        out.error = "Backup archive is missing prezent.sqlite3.";
        return out;
    }
    const std::string tmp_db = make_temp_sqlite_path("restore");
    if (!reader.extract_entry_to_file(*db_entry, tmp_db, kBackupMaxDatabaseBytes)) {
        cleanup_temp_sqlite(tmp_db);
        out.error = "Failed to extract or verify prezent.sqlite3 from backup archive (CRC or size mismatch).";
        return out;
    }

    std::string val_err;
    if (!db::Database::validate_backup_sqlite_file(tmp_db, &out.stats, &val_err)) {
        cleanup_temp_sqlite(tmp_db);
        out.error = val_err.empty() ? "Backup database failed integrity validation." : val_err;
        return out;
    }

    // 4. Unpack any bundled media entries if media_extract_dir was provided
    std::unordered_map<std::string, std::string> rel_to_orig;
    if (const size_t mm_key = manifest_str.find("\"media_map\""); mm_key != std::string::npos) {
        if (const size_t arr = manifest_str.find('[', mm_key); arr != std::string::npos) {
            for (const auto obj : extract_json_objects_in_array(manifest_str, arr)) {
                const std::string rel = find_json_field(obj, "rel");
                const std::string orig = find_json_field(obj, "orig");
                if (!rel.empty() && !orig.empty()) rel_to_orig[rel] = orig;
            }
        }
    }

    std::vector<const ZipEntryInfo*> media_entries;
    uint64_t total_media_bytes = 0;
    for (const auto& entry : reader.entries()) {
        if (entry.name.rfind("media/", 0) != 0) continue;
        if (entry.uncomp_size > kPztpkgMaxMediaEntryBytes || entry.uncomp_size > kPztpkgMaxTotalMediaBytes - total_media_bytes) {
            cleanup_temp_sqlite(tmp_db);
            out.error = "Backup media exceeds safety size limits.";
            return out;
        }
        total_media_bytes += entry.uncomp_size;
        media_entries.push_back(&entry);
    }

    if (!media_entries.empty()) {
        if (!media_extract_dir.empty()) {
            char identity_hex[17]{};
            std::snprintf(identity_hex, sizeof(identity_hex), "%016llx", static_cast<unsigned long long>(reader.identity()));
            const fs::path dst_dir = importers::path_from_utf8(media_extract_dir) / ("backup_" + std::string(identity_hex));
            const std::string dst_dir_utf8 = importers::path_to_utf8(dst_dir);
            std::error_code ec;
            fs::create_directories(dst_dir, ec);
            if (ec || dst_dir_utf8.empty() || !has_free_disk_space(dst_dir_utf8, total_media_bytes)) {
                cleanup_temp_sqlite(tmp_db);
                out.error = "Not enough free disk space or permission to unpack backup media files.";
                return out;
            }
            std::unordered_map<std::string, int> used_names;
            for (const ZipEntryInfo* info : media_entries) {
                const std::string fname = claim_unique_name(portable_file_name(info->name), used_names);
                const std::string dst_file = importers::path_to_utf8(dst_dir / importers::path_from_utf8(fname));
                if (reader.extract_entry_to_file(*info, dst_file, kPztpkgMaxMediaEntryBytes)) {
                    out.media_files_count += 1;
                    if (auto it = rel_to_orig.find(info->name); it != rel_to_orig.end()) {
                        out.restored_media_map[it->second] = dst_file;
                    }
                }
            }
        } else {
            out.media_files_count = static_cast<int32_t>(media_entries.size());
        }
    }

    out.temp_sqlite_path = tmp_db;
    out.ok = true;
    return out;
}

BackupReport inspect_backup_archive(const std::string& src_backup_path) {
    namespace fs = std::filesystem;
    BackupReport rep;
    auto unpacked = unpack_and_validate_backup(src_backup_path, "");
    cleanup_temp_sqlite(unpacked.temp_sqlite_path);

    if (!unpacked.ok) {
        rep.message = unpacked.error;
        return rep;
    }

    std::error_code ec;
    rep.ok = true;
    rep.includes_media = unpacked.includes_media;
    rep.items_count = unpacked.stats.items_count;
    rep.schedules_count = unpacked.stats.schedules_count;
    rep.screens_count = unpacked.stats.screens_count;
    rep.themes_count = unpacked.stats.themes_count;
    rep.macros_count = unpacked.stats.macros_count;
    rep.media_files_count = unpacked.media_files_count;
    rep.created_at = unpacked.created_at;
    rep.total_bytes = static_cast<uint64_t>(fs::file_size(importers::path_from_utf8(src_backup_path), ec));
    rep.message = "Valid Prezent backup (" + std::to_string(rep.items_count) + " items, " +
                  std::to_string(rep.schedules_count) + " schedule(s), " +
                  std::to_string(rep.screens_count) + " screen(s), " +
                  std::to_string(rep.themes_count) + " theme(s), " +
                  std::to_string(rep.macros_count) + " macro(s)).";
    return rep;
}

// MARK: - Portable Lightweight Schedule Files (.pztsched)

bool is_zip_or_pztpkg_path(const std::string& path) {
    const std::string low = ascii_lower(path);
    if (low.size() >= 7 && low.compare(low.size() - 7, 7, ".pztpkg") == 0) return true;
    if (low.size() >= 4 && low.compare(low.size() - 4, 4, ".zip") == 0) return true;
    std::ifstream f(importers::path_from_utf8(path), std::ios::binary);
    if (!f) return false;
    char magic[4]{};
    f.read(magic, 4);
    return f.gcount() == 4 && magic[0] == 'P' && magic[1] == 'K' && magic[2] == 0x03 && magic[3] == 0x04;
}

PreparedScheduleFileExport prepare_schedule_file_export(
    const db::Database& db,
    const std::string& schedule_id,
    const std::string& schedule_name_override) {
    PreparedScheduleFileExport prep;
    prep.exported_at = current_utc_iso8601();

    if (auto meta = db.get_schedule_metadata(schedule_id)) {
        prep.schedule_name = meta->first;
        prep.service_date = meta->second;
    }
    if (!schedule_name_override.empty()) {
        prep.schedule_name = schedule_name_override;
    }
    if (prep.schedule_name.empty()) {
        prep.schedule_name = "Sunday Service";
    }

    const auto entries = db.list_schedule_entries(schedule_id);
    prep.items.reserve(entries.size());
    for (const auto& se : entries) {
        const auto meta = db.get_library_item(se.item_id);
        PreparedScheduleFileItem item;
        item.item_id = se.item_id;
        item.title = meta ? meta->title : se.display_title;
        item.kind = meta ? meta->kind : se.entry_kind;
        item.author = meta ? meta->author : "";
        item.ccli_number = meta ? meta->ccli_number : "";
        item.slides = db.list_item_slides(se.item_id);
        prep.items_count += 1;
        prep.slides_count += static_cast<int32_t>(item.slides.size());
        prep.items.push_back(std::move(item));
    }
    return prep;
}

ScheduleFileReport write_prepared_schedule_file(
    const PreparedScheduleFileExport& prep,
    const std::string& dest_path) {
    namespace fs = std::filesystem;
    ScheduleFileReport rep;
    rep.items_count = prep.items_count;
    rep.slides_count = prep.slides_count;
    rep.schedule_name = prep.schedule_name;

    if (dest_path.empty()) {
        rep.message = "Schedule destination path is empty.";
        return rep;
    }

    std::ostringstream json;
    json << "{\n"
         << "  \"format\": \"prezent.schedule\",\n"
         << "  \"version\": \"1.0\",\n"
         << "  \"schedule_name\": \"" << json_escape(prep.schedule_name) << "\",\n"
         << "  \"service_date\": \"" << json_escape(prep.service_date) << "\",\n"
         << "  \"exported_at\": \"" << json_escape(prep.exported_at) << "\",\n"
         << "  \"items\": [\n";
    for (size_t i = 0; i < prep.items.size(); ++i) {
        const auto& item = prep.items[i];
        if (i > 0) json << ",\n";
        json << "    {\n"
             << "      \"item_id\": \"" << json_escape(item.item_id) << "\",\n"
             << "      \"title\": \"" << json_escape(item.title) << "\",\n"
             << "      \"kind\": \"" << json_escape(item.kind) << "\",\n"
             << "      \"author\": \"" << json_escape(item.author) << "\",\n"
             << "      \"copyright\": \"" << json_escape(item.copyright) << "\",\n"
             << "      \"ccli_number\": \"" << json_escape(item.ccli_number) << "\",\n"
             << "      \"slides\": [\n";
        for (size_t s = 0; s < item.slides.size(); ++s) {
            const auto& sl = item.slides[s];
            if (s > 0) json << ",\n";
            json << "        {"
                 << "\"group_label\": \"" << json_escape(sl.group_label) << "\", "
                 << "\"group_color\": \"" << json_escape(sl.group_color) << "\", "
                 << "\"plain_text\": \"" << json_escape(sl.plain_text) << "\", "
                 << "\"secondary_text\": \"" << json_escape(sl.secondary_text) << "\", "
                 << "\"chords_text\": \"" << json_escape(sl.chords_text) << "\", "
                 << "\"notes\": \"" << json_escape(sl.notes) << "\", "
                 << "\"background_media_path\": \"" << json_escape(sl.background_media_path) << "\""
                 << "}";
        }
        json << "\n      ]\n    }";
    }
    json << "\n  ]\n}\n";
    const std::string payload = json.str();

    const fs::path dest_fs = importers::path_from_utf8(dest_path);
    std::error_code ec;
    if (dest_fs.has_parent_path()) {
        fs::create_directories(dest_fs.parent_path(), ec);
    }
    const fs::path tmp_fs = importers::path_from_utf8(dest_path + ".part");
    {
        std::ofstream out(tmp_fs, std::ios::binary | std::ios::trunc);
        if (!out) {
            rep.message = "Could not open schedule file for writing.";
            return rep;
        }
        out.write(payload.data(), static_cast<std::streamsize>(payload.size()));
        out.flush();
        if (!out.good()) {
            rep.message = "Failed while writing schedule file.";
            return rep;
        }
    }

    if (!atomic_replace_file(tmp_fs, dest_fs)) {
        rep.message = "Failed to save schedule file to destination.";
        return rep;
    }

    rep.ok = true;
    rep.message = "Saved schedule \"" + prep.schedule_name + "\" (" +
                  std::to_string(rep.items_count) + " items, " +
                  std::to_string(rep.slides_count) + " slides).";
    return rep;
}

ParsedScheduleFile parse_schedule_file(const std::string& src_path) {
    namespace fs = std::filesystem;
    ParsedScheduleFile out;
    if (src_path.empty()) {
        out.error = "Schedule file path is empty.";
        return out;
    }

    std::error_code ec;
    const fs::path p = importers::path_from_utf8(src_path);
    if (!fs::is_regular_file(p, ec) || ec) {
        out.error = "Schedule file does not exist.";
        return out;
    }
    const uint64_t fsize = static_cast<uint64_t>(fs::file_size(p, ec));
    if (ec || fsize == 0 || fsize > kScheduleMaxFileBytes) {
        out.error = "Schedule file is empty or exceeds the 32 MB limit.";
        return out;
    }

    std::ifstream in(p, std::ios::binary);
    if (!in) {
        out.error = "Could not read schedule file.";
        return out;
    }
    std::string raw(static_cast<size_t>(fsize), '\0');
    in.read(raw.data(), static_cast<std::streamsize>(raw.size()));
    if (static_cast<size_t>(in.gcount()) != raw.size()) {
        out.error = "Could not read entire schedule file.";
        return out;
    }

    const std::string fmt = find_json_field(raw, "format");
    if (fmt != "prezent.schedule") {
        out.error = "File is not a valid Prezent schedule (.pztsched).";
        return out;
    }

    out.schedule_name = find_json_field(raw, "schedule_name");
    out.service_date = find_json_field(raw, "service_date");
    importers::sanitize_utf8(out.schedule_name);
    importers::sanitize_utf8(out.service_date);
    if (out.schedule_name.empty()) {
        out.schedule_name = importers::path_to_utf8(p.stem());
    }

    const size_t items_key = raw.find("\"items\"");
    if (items_key == std::string::npos) {
        out.error = "Schedule file is missing items array.";
        return out;
    }
    const size_t arr_start = raw.find('[', items_key);
    if (arr_start == std::string::npos) {
        out.error = "Malformed items array in schedule file.";
        return out;
    }

    for (const auto item_sv : extract_json_objects_in_array(raw, arr_start)) {
        ParsedScheduleFileItem item;
        item.item_id = find_json_field(item_sv, "item_id");
        item.title = find_json_field(item_sv, "title");
        item.kind = find_json_field(item_sv, "kind");
        item.author = find_json_field(item_sv, "author");
        item.copyright = find_json_field(item_sv, "copyright");
        item.ccli_number = find_json_field(item_sv, "ccli_number");
        importers::sanitize_utf8(item.item_id);
        importers::sanitize_utf8(item.title);
        importers::sanitize_utf8(item.kind);
        importers::sanitize_utf8(item.author);
        importers::sanitize_utf8(item.copyright);
        importers::sanitize_utf8(item.ccli_number);

        if (const size_t sl_key = item_sv.find("\"slides\""); sl_key != std::string_view::npos) {
            if (const size_t sl_arr = item_sv.find('[', sl_key); sl_arr != std::string_view::npos) {
                for (const auto sl_sv : extract_json_objects_in_array(item_sv, sl_arr)) {
                    db::SlideInput s;
                    s.group_label = find_json_field(sl_sv, "group_label");
                    s.group_color = find_json_field(sl_sv, "group_color");
                    if (s.group_color.empty()) s.group_color = "#4F46E5";
                    s.plain_text = find_json_field(sl_sv, "plain_text");
                    s.secondary_text = find_json_field(sl_sv, "secondary_text");
                    s.chords_text = find_json_field(sl_sv, "chords_text");
                    s.notes = find_json_field(sl_sv, "notes");
                    s.background_media_path = find_json_field(sl_sv, "background_media_path");
                    item.slides.push_back(std::move(s));
                }
            }
        }
        importers::sanitize_slides_utf8(item.slides);
        if (item.title.empty() && item.item_id.empty()) continue;
        if (item.slides.empty() && item.item_id.empty()) continue;
        out.items.push_back(std::move(item));
    }

    out.ok = true;
    return out;
}

} // namespace prezent::bundle
