#pragma once

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <functional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace prezent::bundle {

struct ZipEntry {
    std::string name;
    std::vector<uint8_t> data;
};

struct ZipEntryInfo {
    std::string name;
    uint16_t method = 0;
    uint32_t crc = 0;
    uint64_t comp_size = 0;
    uint64_t uncomp_size = 0;
    uint64_t local_header_offset = 0;
};

// Fast table-driven IEEE 802.3 CRC-32 (one-shot & incremental streaming)
uint32_t crc32_update(uint32_t running_crc, std::span<const uint8_t> data);
uint32_t crc32(std::span<const uint8_t> data);

// Pure C++20 RFC 1951 raw Deflate (Inflate) decompressor with configurable guard
bool inflate_raw(std::span<const uint8_t> compressed, std::vector<uint8_t>& out, size_t max_output_bytes = 256u * 1024u * 1024u);

// Standard PKWARE ZIP writer (Store method 0 — opens natively in macOS Finder, Windows Explorer, unzip, and Prezent)
bool write_zip_file(const std::string& dest_path, const std::vector<ZipEntry>& entries);
std::vector<uint8_t> write_zip_memory(const std::vector<ZipEntry>& entries);

// Standard PKWARE ZIP reader supporting BOTH Store (method 0) and Deflate (method 8).
// Both whole-archive readers hold at most kZipMemoryReadBudget bytes of entry data in total.
inline constexpr uint64_t kZipMemoryReadBudget = 256ULL * 1024ULL * 1024ULL;
bool read_zip_memory(std::span<const uint8_t> zip_bytes, std::vector<ZipEntry>& out_entries);
bool read_zip_file(const std::string& src_path, std::vector<ZipEntry>& out_entries);

// Streaming 64-bit ZIP64 writer: writes multi-GB .pztpkg bundles directly from disk in 1 MiB chunks (~1 MiB peak RAM)
class StreamingZipWriter {
public:
    StreamingZipWriter() = default;
    ~StreamingZipWriter();

    bool open(const std::string& dest_path);
    bool add_entry_memory(const std::string& name, std::span<const uint8_t> data, bool force_zip64 = false);
    bool add_entry_from_file(const std::string& name, const std::string& src_file_path, bool force_zip64 = false);
    bool finalize(bool force_zip64_eocd = false);

private:
    struct CentralDirRecord {
        std::string name;
        uint32_t crc = 0;
        uint64_t size = 0;
        uint64_t local_offset = 0;
        bool zip64 = false;
    };

    std::ofstream out_;
    uint64_t bytes_written_ = 0;
    std::vector<CentralDirRecord> records_;
    bool finalized_ = false;
};

// Streaming 64-bit random-access ZIP64 reader: indexes only the Central Directory (KB in RAM),
// reads small XML/JSON entries on demand, and streams multi-GB Store/Deflate media entries directly to disk.
//
// Archives are untrusted. open() refuses an archive with more than kMaxEntries records or whose
// records overlap / alias the same local data (the classic way a few KB expand to gigabytes), and
// keeps only the last record of a repeated name so no name is ever extracted twice. Reading an
// entry enforces the central directory's declared size and CRC-32: output can never exceed
// min(max_bytes, declared size), and a damaged or lying entry fails instead of yielding bytes.
// Callers that extract many entries must still keep their own running byte total.
class StreamingZipReader {
public:
    static constexpr uint64_t kMaxEntries = 100000;

    bool open(const std::string& src_path);
    void close();

    const std::vector<ZipEntryInfo>& entries() const { return entries_; }
    const ZipEntryInfo* find(const std::string& name) const;
    bool is_zip64() const { return is_zip64_; }

    // FNV-1a hash of the central directory (names, sizes, CRC-32s): equal for re-opens of one
    // archive, different for archives with different content.
    uint64_t identity() const { return identity_; }

    bool read_entry_memory(const ZipEntryInfo& info, std::vector<uint8_t>& out,
                           uint64_t max_bytes = 64ULL * 1024ULL * 1024ULL) const;
    // Writes to "<dest_path>.part" and renames it over dest_path only once the whole entry has
    // been validated; on failure dest_path (and whatever it held before) is left untouched.
    bool extract_entry_to_file(const ZipEntryInfo& info, const std::string& dest_path,
                               uint64_t max_bytes = 64ULL * 1024ULL * 1024ULL * 1024ULL) const;

private:
    bool locate_entry_data_offset(std::ifstream& in, const ZipEntryInfo& info, uint64_t& out_data_offset) const;
    bool stream_entry(const ZipEntryInfo& info, uint64_t max_bytes,
                      const std::function<bool(const uint8_t*, size_t)>& sink) const;

    std::string src_path_;
    uint64_t file_size_ = 0;
    uint64_t identity_ = 0;
    bool is_zip64_ = false;
    std::vector<ZipEntryInfo> entries_;
    std::unordered_map<std::string, size_t> index_by_name_;
};

// False only when the volume holding `dir_utf8` is known to have fewer than `bytes` free
// (an unknown answer must not block an import).
bool has_free_disk_space(const std::string& dir_utf8, uint64_t bytes);

} // namespace prezent::bundle
