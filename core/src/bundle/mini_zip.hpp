#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace prezent::bundle {

struct ZipEntry {
    std::string name;
    std::vector<uint8_t> data;
};

// Pure C++20 IEEE 802.3 CRC-32
uint32_t crc32(std::span<const uint8_t> data);

// Pure C++20 RFC 1951 raw Deflate (Inflate) decompressor with strict 32 MiB bomb guard
bool inflate_raw(std::span<const uint8_t> compressed, std::vector<uint8_t>& out, size_t max_output_bytes = 32u * 1024u * 1024u);

// Standard PKWARE ZIP writer (Store method 0 — opens natively in macOS Finder, Windows Explorer, unzip, and Prezent)
bool write_zip_file(const std::string& dest_path, const std::vector<ZipEntry>& entries);
std::vector<uint8_t> write_zip_memory(const std::vector<ZipEntry>& entries);

// Standard PKWARE ZIP reader supporting BOTH Store (method 0) and Deflate (method 8)
bool read_zip_memory(std::span<const uint8_t> zip_bytes, std::vector<ZipEntry>& out_entries);
bool read_zip_file(const std::string& src_path, std::vector<ZipEntry>& out_entries);

} // namespace prezent::bundle
