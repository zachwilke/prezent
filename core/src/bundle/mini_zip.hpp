#pragma once

#include <cstdint>
#include <fstream>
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

// Standard PKWARE ZIP reader supporting BOTH Store (method 0) and Deflate (method 8)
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
class StreamingZipReader {
public:
    bool open(const std::string& src_path);
    void close();

    const std::vector<ZipEntryInfo>& entries() const { return entries_; }
    const ZipEntryInfo* find(const std::string& name) const;
    bool is_zip64() const { return is_zip64_; }

    bool read_entry_memory(const ZipEntryInfo& info, std::vector<uint8_t>& out,
                           uint64_t max_bytes = 64ULL * 1024ULL * 1024ULL) const;
    bool extract_entry_to_file(const ZipEntryInfo& info, const std::string& dest_path,
                               uint64_t max_bytes = 64ULL * 1024ULL * 1024ULL * 1024ULL) const;

private:
    bool locate_entry_data_offset(std::ifstream& in, const ZipEntryInfo& info, uint64_t& out_data_offset) const;

    std::string src_path_;
    uint64_t file_size_ = 0;
    bool is_zip64_ = false;
    std::vector<ZipEntryInfo> entries_;
    std::unordered_map<std::string, size_t> index_by_name_;
};

} // namespace prezent::bundle
