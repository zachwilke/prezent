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

struct PreparedPztpkgItem {
    std::string title;
    std::string kind;
    std::string author;
    std::string ccli_number;
    std::vector<db::SlideRecord> slides;
};

struct PreparedPztpkgExport {
    std::vector<PreparedPztpkgItem> items;
    bool include_media = true;
    int32_t items_count = 0;
    int32_t slides_count = 0;
};

struct UnpackedPztpkgArchive {
    bool ok = false;
    std::string manifest_str;
    std::unordered_map<std::string, std::string> extracted_media;
    int32_t media_files_count = 0;
    int32_t media_files_failed = 0;  // damaged / unreadable media entries that were skipped
    std::string error;
};

// Import limits for untrusted .pztpkg archives (on top of the StreamingZipReader rules).
inline constexpr uint64_t kPztpkgMaxManifestBytes = 32ULL * 1024ULL * 1024ULL;
inline constexpr uint64_t kPztpkgMaxMediaEntryBytes = 64ULL * 1024ULL * 1024ULL * 1024ULL;
inline constexpr uint64_t kPztpkgMaxTotalMediaBytes = 256ULL * 1024ULL * 1024ULL * 1024ULL;
inline constexpr size_t kPztpkgMaxItems = 100000;          // manifest items, and slides per item

// Two-phase lock-free helpers so ShowEngine never holds its render mutex during multi-GB disk I/O!
PreparedPztpkgExport prepare_schedule_pztpkg(
    const db::Database& db,
    const std::string& schedule_id,
    bool include_media);

BundleReport write_prepared_pztpkg(
    const PreparedPztpkgExport& prep,
    const std::string& dest_pztpkg_path);

// Media is unpacked into "<media_extract_dir>/<16-hex archive identity>/", one directory per
// distinct bundle, so importing a bundle can never overwrite media that an earlier import's
// slides still point at; re-importing the same bundle reuses its directory. Each file is written
// under a temporary name and renamed into place only after its size and CRC-32 check out. The
// whole import is refused (nothing written) when the declared media exceeds
// kPztpkgMaxTotalMediaBytes or the free space of the destination volume; a single damaged media
// entry is skipped and counted in media_files_failed instead.
UnpackedPztpkgArchive unpack_pztpkg_archive(
    const std::string& src_pztpkg_path,
    const std::string& media_extract_dir);

BundleReport commit_unpacked_pztpkg(
    db::ImportSink& db,
    const std::string& schedule_id,
    const UnpackedPztpkgArchive& unpacked);

BundleReport export_schedule_pztpkg(
    const db::Database& db,
    const std::string& schedule_id,
    const std::string& dest_pztpkg_path,
    bool include_media);

BundleReport import_schedule_pztpkg(
    db::ImportSink& db,
    const std::string& schedule_id,
    const std::string& src_pztpkg_path,
    const std::string& media_extract_dir);

} // namespace prezent::bundle
