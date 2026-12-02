#pragma once

#include "db/database.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace prezent::bundle {

struct BundleReport {
    bool ok = false;
    int32_t items_count = 0;
    int32_t slides_count = 0;
    int32_t media_files_count = 0;
    std::string message;
};

struct PreparedPztpkgExport {
    std::string manifest_json;
    std::vector<std::pair<std::string, std::string>> media_to_pack;
    int32_t items_count = 0;
    int32_t slides_count = 0;
    int32_t media_files_count = 0;
};

struct UnpackedPztpkgArchive {
    bool ok = false;
    std::string manifest_str;
    std::unordered_map<std::string, std::string> extracted_media;
    int32_t media_files_count = 0;
    std::string error;
};

// Two-phase lock-free helpers so ShowEngine never holds its render mutex during multi-GB disk I/O!
PreparedPztpkgExport prepare_schedule_pztpkg(
    const db::Database& db,
    const std::string& schedule_id,
    bool include_media);

BundleReport write_prepared_pztpkg(
    const PreparedPztpkgExport& prep,
    const std::string& dest_pztpkg_path);

UnpackedPztpkgArchive unpack_pztpkg_archive(
    const std::string& src_pztpkg_path,
    const std::string& media_extract_dir);

BundleReport commit_unpacked_pztpkg(
    db::Database& db,
    const std::string& schedule_id,
    const UnpackedPztpkgArchive& unpacked);

BundleReport export_schedule_pztpkg(
    const db::Database& db,
    const std::string& schedule_id,
    const std::string& dest_pztpkg_path,
    bool include_media);

BundleReport import_schedule_pztpkg(
    db::Database& db,
    const std::string& schedule_id,
    const std::string& src_pztpkg_path,
    const std::string& media_extract_dir);

} // namespace prezent::bundle
