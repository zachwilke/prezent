#pragma once

#include "db/database.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace prezent::bundle {

struct BackupReport {
    bool ok = false;
    bool includes_media = false;
    int32_t items_count = 0;
    int32_t schedules_count = 0;
    int32_t screens_count = 0;
    int32_t themes_count = 0;
    int32_t macros_count = 0;
    int32_t media_files_count = 0;
    uint64_t total_bytes = 0;
    std::string created_at;
    std::string message;
};

struct PreparedBackupSnapshot {
    bool ok = false;
    std::string temp_sqlite_path;
    std::string ui_prefs_json;
    bool include_media = false;
    std::vector<std::string> referenced_media_paths;
    db::Database::BackupStats stats;
    std::string created_at;
    std::string error;
};

struct UnpackedBackupArchive {
    bool ok = false;
    bool includes_media = false;
    std::string temp_sqlite_path;
    std::string ui_prefs_json;
    std::string created_at;
    db::Database::BackupStats stats;
    int32_t media_files_count = 0;
    // Maps original source media path (from manifest) -> extracted local path on target machine.
    std::unordered_map<std::string, std::string> restored_media_map;
    std::string error;
};

struct ScheduleFileReport {
    bool ok = false;
    bool replaced_existing = false;
    int32_t items_count = 0;
    int32_t slides_count = 0;
    int32_t media_files_count = 0;
    std::string schedule_name;
    std::string message;
};

struct PreparedScheduleFileItem {
    std::string item_id;
    std::string title;
    std::string kind;
    std::string author;
    std::string copyright;
    std::string ccli_number;
    std::vector<db::SlideRecord> slides;
};

struct PreparedScheduleFileExport {
    std::string schedule_name;
    std::string service_date;
    std::string exported_at;
    std::vector<PreparedScheduleFileItem> items;
    int32_t items_count = 0;
    int32_t slides_count = 0;
};

struct ParsedScheduleFileItem {
    std::string item_id;
    std::string title;
    std::string kind;
    std::string author;
    std::string copyright;
    std::string ccli_number;
    std::vector<db::SlideInput> slides;
};

struct ParsedScheduleFile {
    bool ok = false;
    std::string schedule_name;
    std::string service_date;
    std::vector<ParsedScheduleFileItem> items;
    std::string error;
};

inline constexpr uint64_t kBackupMaxManifestBytes = 8ULL * 1024ULL * 1024ULL;
inline constexpr uint64_t kBackupMaxPrefsBytes = 4ULL * 1024ULL * 1024ULL;
inline constexpr uint64_t kBackupMaxDatabaseBytes = 4ULL * 1024ULL * 1024ULL * 1024ULL;
inline constexpr uint64_t kScheduleMaxFileBytes = 32ULL * 1024ULL * 1024ULL;

std::string current_utc_iso8601();
std::string make_temp_sqlite_path(const std::string& tag);

// Full-configuration .pztbackup helpers (two-phase: DB snapshot under lock, ZIP64 packing unlocked)
PreparedBackupSnapshot prepare_backup_snapshot(
    const db::Database& db,
    const std::string& ui_prefs_json,
    bool include_media);

BackupReport write_prepared_backup(
    const PreparedBackupSnapshot& prep,
    const std::string& dest_backup_path);

BackupReport inspect_backup_archive(const std::string& src_backup_path);

UnpackedBackupArchive unpack_and_validate_backup(
    const std::string& src_backup_path,
    const std::string& media_extract_dir);

void cleanup_temp_sqlite(const std::string& temp_sqlite_path);

// Lightweight portable .pztsched schedule file helpers
bool is_zip_or_pztpkg_path(const std::string& path);

PreparedScheduleFileExport prepare_schedule_file_export(
    const db::Database& db,
    const std::string& schedule_id,
    const std::string& schedule_name_override);

ScheduleFileReport write_prepared_schedule_file(
    const PreparedScheduleFileExport& prep,
    const std::string& dest_path);

ParsedScheduleFile parse_schedule_file(const std::string& src_path);

} // namespace prezent::bundle
