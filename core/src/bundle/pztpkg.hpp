#pragma once

#include "db/database.hpp"

#include <cstdint>
#include <string>

namespace prezent::bundle {

struct BundleReport {
    bool ok = false;
    int32_t items_count = 0;
    int32_t slides_count = 0;
    int32_t media_files_count = 0;
    std::string message;
};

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
