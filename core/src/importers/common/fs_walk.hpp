#pragma once

#include <cstddef>
#include <filesystem>
#include <system_error>
#include <utility>
#include <vector>

namespace prezent::importers {

// Recursively lists regular files under `root` without ever throwing.
//
// std::filesystem::recursive_directory_iterator only reports construction errors through its
// error_code; a range-for over it increments with the throwing operator++, and
// skip_permission_denied covers EACCES but not the EPERM that macOS returns for privacy-protected
// folders (Photos Library, ~/Library, ...). An escaping filesystem_error would take the whole
// operator app down mid-scan, so unreadable directories are skipped here instead.
inline std::vector<std::filesystem::path> list_regular_files_recursive(const std::filesystem::path& root) {
    namespace fs = std::filesystem;
    constexpr size_t kMaxFiles = 500000;  // bounds memory if someone points a scan at a whole volume
    std::vector<fs::path> files;
    std::vector<fs::path> pending{root};
    while (!pending.empty() && files.size() < kMaxFiles) {
        const fs::path dir = std::move(pending.back());
        pending.pop_back();
        std::error_code ec;
        fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
        if (ec) continue;
        for (const fs::directory_iterator end; it != end && files.size() < kMaxFiles; it.increment(ec)) {
            std::error_code entry_ec;
            const bool is_link = it->is_symlink(entry_ec);
            if (entry_ec) continue;
            if (it->is_directory(entry_ec) && !entry_ec) {
                if (!is_link) pending.push_back(it->path());  // never follow directory symlinks (cycles)
            } else if (it->is_regular_file(entry_ec) && !entry_ec) {
                files.push_back(it->path());
            }
        }
    }
    return files;
}

} // namespace prezent::importers
