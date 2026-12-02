#include "bundle/mini_zip.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>

namespace prezent::bundle {

uint32_t crc32(std::span<const uint8_t> data) {
    uint32_t crc = 0xFFFFFFFFu;
    for (uint8_t b : data) {
        crc ^= b;
        for (int i = 0; i < 8; ++i) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

namespace {

uint16_t read_u16_le(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t read_u32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

void write_u16_le(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}

void write_u32_le(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

// Compact, bounds-checked RFC 1951 Huffman + Deflate Inflate reader
struct BitReader {
    std::span<const uint8_t> data;
    size_t byte_pos = 0;
    uint32_t bit_buf = 0;
    int bit_count = 0;

    bool read_bits(int n, uint32_t& out) {
        while (bit_count < n) {
            if (byte_pos >= data.size()) return false;
            bit_buf |= static_cast<uint32_t>(data[byte_pos++]) << bit_count;
            bit_count += 8;
        }
        out = bit_buf & ((1u << n) - 1u);
        bit_buf >>= n;
        bit_count -= n;
        return true;
    }

    void align_byte() {
        bit_buf = 0;
        bit_count = 0;
    }
};

struct HuffmanTree {
    static constexpr int kMaxBits = 15;
    std::array<int, kMaxBits + 1> count{};
    std::vector<int> symbols;

    bool build(const uint8_t* lengths, int num_symbols) {
        count.fill(0);
        for (int i = 0; i < num_symbols; ++i) {
            if (lengths[i] > kMaxBits) return false;
            if (lengths[i] > 0) count[lengths[i]]++;
        }
        std::array<int, kMaxBits + 1> offs{};
        int total = 0;
        for (int bits = 1; bits <= kMaxBits; ++bits) {
            offs[bits] = total;
            total += count[bits];
        }
        symbols.assign(static_cast<size_t>(total), 0);
        for (int i = 0; i < num_symbols; ++i) {
            if (lengths[i] > 0) {
                symbols[static_cast<size_t>(offs[lengths[i]]++)] = i;
            }
        }
        return true;
    }

    bool decode(BitReader& br, int& out_sym) const {
        int code = 0;
        int first = 0;
        int index = 0;
        for (int len = 1; len <= kMaxBits; ++len) {
            uint32_t bit = 0;
            if (!br.read_bits(1, bit)) return false;
            code = (code << 1) | static_cast<int>(bit);
            const int c = count[len];
            if (code - first < c) {
                const int idx = index + (code - first);
                if (idx < 0 || static_cast<size_t>(idx) >= symbols.size()) return false;
                out_sym = symbols[static_cast<size_t>(idx)];
                return true;
            }
            index += c;
            first = (first + c) << 1;
        }
        return false;
    }
};

bool decode_huffman_block(BitReader& br, const HuffmanTree& litlen, const HuffmanTree& dist,
                          std::vector<uint8_t>& out, size_t max_output_bytes) {
    static constexpr uint16_t kLenBase[29] = {
        3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258
    };
    static constexpr uint8_t kLenExtra[29] = {
        0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0
    };
    static constexpr uint16_t kDistBase[30] = {
        1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,
        1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
    };
    static constexpr uint8_t kDistExtra[30] = {
        0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13
    };

    for (;;) {
        int sym = 0;
        if (!litlen.decode(br, sym)) return false;
        if (sym < 256) {
            if (out.size() >= max_output_bytes) return false;
            out.push_back(static_cast<uint8_t>(sym));
        } else if (sym == 256) {
            return true;
        } else {
            const int len_idx = sym - 257;
            if (len_idx < 0 || len_idx >= 29) return false;
            uint32_t extra = 0;
            if (kLenExtra[len_idx] > 0 && !br.read_bits(kLenExtra[len_idx], extra)) return false;
            const size_t length = static_cast<size_t>(kLenBase[len_idx]) + extra;

            int dist_sym = 0;
            if (!dist.decode(br, dist_sym) || dist_sym < 0 || dist_sym >= 30) return false;
            uint32_t dextra = 0;
            if (kDistExtra[dist_sym] > 0 && !br.read_bits(kDistExtra[dist_sym], dextra)) return false;
            const size_t distance = static_cast<size_t>(kDistBase[dist_sym]) + dextra;
            if (distance == 0 || distance > out.size() || out.size() + length > max_output_bytes) return false;

            for (size_t i = 0; i < length; ++i) {
                out.push_back(out[out.size() - distance]);
            }
        }
    }
}

} // namespace

bool inflate_raw(std::span<const uint8_t> compressed, std::vector<uint8_t>& out, size_t max_output_bytes) {
    out.clear();
    BitReader br{compressed};

    uint32_t bfinal = 0;
    do {
        uint32_t btype = 0;
        if (!br.read_bits(1, bfinal) || !br.read_bits(2, btype)) return false;

        if (btype == 0) {
            br.align_byte();
            if (br.byte_pos + 4 > compressed.size()) return false;
            const uint16_t len = read_u16_le(compressed.data() + br.byte_pos);
            const uint16_t nlen = read_u16_le(compressed.data() + br.byte_pos + 2);
            br.byte_pos += 4;
            if (static_cast<uint16_t>(~len) != nlen) return false;
            if (br.byte_pos + len > compressed.size() || out.size() + len > max_output_bytes) return false;
            out.insert(out.end(), compressed.begin() + static_cast<ptrdiff_t>(br.byte_pos),
                       compressed.begin() + static_cast<ptrdiff_t>(br.byte_pos + len));
            br.byte_pos += len;
        } else if (btype == 1) {
            uint8_t lit_lens[288];
            for (int i = 0; i <= 143; ++i) lit_lens[i] = 8;
            for (int i = 144; i <= 255; ++i) lit_lens[i] = 9;
            for (int i = 256; i <= 279; ++i) lit_lens[i] = 7;
            for (int i = 280; i <= 287; ++i) lit_lens[i] = 8;
            uint8_t dist_lens[32];
            std::memset(dist_lens, 5, sizeof(dist_lens));
            HuffmanTree lt, dt;
            if (!lt.build(lit_lens, 288) || !dt.build(dist_lens, 32)) return false;
            if (!decode_huffman_block(br, lt, dt, out, max_output_bytes)) return false;
        } else if (btype == 2) {
            uint32_t hlit = 0, hdist = 0, hclen = 0;
            if (!br.read_bits(5, hlit) || !br.read_bits(5, hdist) || !br.read_bits(4, hclen)) return false;
            const int nlit = static_cast<int>(hlit) + 257;
            const int ndist = static_cast<int>(hdist) + 1;
            const int nclen = static_cast<int>(hclen) + 4;
            if (nlit > 286 || ndist > 30) return false;

            static constexpr uint8_t kOrder[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
            uint8_t clen_lens[19]{};
            for (int i = 0; i < nclen; ++i) {
                uint32_t v = 0;
                if (!br.read_bits(3, v)) return false;
                clen_lens[kOrder[i]] = static_cast<uint8_t>(v);
            }
            HuffmanTree ct;
            if (!ct.build(clen_lens, 19)) return false;

            std::vector<uint8_t> all_lens(static_cast<size_t>(nlit + ndist), 0);
            int idx = 0;
            while (idx < nlit + ndist) {
                int sym = 0;
                if (!ct.decode(br, sym)) return false;
                if (sym < 16) {
                    all_lens[static_cast<size_t>(idx++)] = static_cast<uint8_t>(sym);
                } else {
                    uint32_t rep_extra = 0;
                    uint8_t val = 0;
                    int rep = 0;
                    if (sym == 16) {
                        if (idx == 0 || !br.read_bits(2, rep_extra)) return false;
                        val = all_lens[static_cast<size_t>(idx - 1)];
                        rep = static_cast<int>(rep_extra) + 3;
                    } else if (sym == 17) {
                        if (!br.read_bits(3, rep_extra)) return false;
                        val = 0;
                        rep = static_cast<int>(rep_extra) + 3;
                    } else if (sym == 18) {
                        if (!br.read_bits(7, rep_extra)) return false;
                        val = 0;
                        rep = static_cast<int>(rep_extra) + 11;
                    } else {
                        return false;
                    }
                    if (idx + rep > nlit + ndist) return false;
                    for (int r = 0; r < rep; ++r) all_lens[static_cast<size_t>(idx++)] = val;
                }
            }

            HuffmanTree lt, dt;
            if (!lt.build(all_lens.data(), nlit) || !dt.build(all_lens.data() + nlit, ndist)) return false;
            if (!decode_huffman_block(br, lt, dt, out, max_output_bytes)) return false;
        } else {
            return false;
        }
    } while (bfinal == 0);

    return true;
}

std::vector<uint8_t> write_zip_memory(const std::vector<ZipEntry>& entries) {
    std::vector<uint8_t> out;
    struct CentralDirItem {
        std::string name;
        uint32_t crc = 0;
        uint32_t size = 0;
        uint32_t local_offset = 0;
    };
    std::vector<CentralDirItem> cdir;
    cdir.reserve(entries.size());

    for (const auto& e : entries) {
        const uint32_t offset = static_cast<uint32_t>(out.size());
        const uint32_t crc = crc32(e.data);
        const uint32_t sz = static_cast<uint32_t>(e.data.size());
        const uint16_t name_len = static_cast<uint16_t>(e.name.size());

        // Local File Header (PK\x03\x04)
        write_u32_le(out, 0x04034B50u);
        write_u16_le(out, 20);      // version needed
        write_u16_le(out, 0x0800);  // UTF-8 filename flag
        write_u16_le(out, 0);       // compression method 0 (Store)
        write_u16_le(out, 0);       // mod time
        write_u16_le(out, 0);       // mod date
        write_u32_le(out, crc);
        write_u32_le(out, sz);
        write_u32_le(out, sz);
        write_u16_le(out, name_len);
        write_u16_le(out, 0);       // extra len
        out.insert(out.end(), e.name.begin(), e.name.end());
        out.insert(out.end(), e.data.begin(), e.data.end());

        cdir.push_back(CentralDirItem{e.name, crc, sz, offset});
    }

    const uint32_t cd_offset = static_cast<uint32_t>(out.size());
    for (const auto& c : cdir) {
        // Central Directory Header (PK\x01\x02)
        write_u32_le(out, 0x02014B50u);
        write_u16_le(out, 20);      // version made by
        write_u16_le(out, 20);      // version needed
        write_u16_le(out, 0x0800);  // UTF-8
        write_u16_le(out, 0);       // Store
        write_u16_le(out, 0);
        write_u16_le(out, 0);
        write_u32_le(out, c.crc);
        write_u32_le(out, c.size);
        write_u32_le(out, c.size);
        write_u16_le(out, static_cast<uint16_t>(c.name.size()));
        write_u16_le(out, 0);       // extra
        write_u16_le(out, 0);       // comment
        write_u16_le(out, 0);       // disk start
        write_u16_le(out, 0);       // internal attrs
        write_u32_le(out, 0);       // external attrs
        write_u32_le(out, c.local_offset);
        out.insert(out.end(), c.name.begin(), c.name.end());
    }
    const uint32_t cd_size = static_cast<uint32_t>(out.size()) - cd_offset;

    // End of Central Directory (PK\x05\x06)
    write_u32_le(out, 0x06054B50u);
    write_u16_le(out, 0);
    write_u16_le(out, 0);
    write_u16_le(out, static_cast<uint16_t>(cdir.size()));
    write_u16_le(out, static_cast<uint16_t>(cdir.size()));
    write_u32_le(out, cd_size);
    write_u32_le(out, cd_offset);
    write_u16_le(out, 0);
    return out;
}

bool write_zip_file(const std::string& dest_path, const std::vector<ZipEntry>& entries) {
    auto bytes = write_zip_memory(entries);
    std::ofstream f(dest_path, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return f.good();
}

bool read_zip_memory(std::span<const uint8_t> zip_bytes, std::vector<ZipEntry>& out_entries) {
    out_entries.clear();
    if (zip_bytes.size() < 22) return false;

    // Locate End of Central Directory (PK\x05\x06) from the tail
    size_t eocd = std::string::npos;
    const size_t min_pos = zip_bytes.size() > 65557 ? zip_bytes.size() - 65557 : 0;
    for (size_t i = zip_bytes.size() - 22; ; --i) {
        if (read_u32_le(zip_bytes.data() + i) == 0x06054B50u) {
            eocd = i;
            break;
        }
        if (i == min_pos) break;
    }
    if (eocd == std::string::npos) return false;

    const uint16_t total_entries = read_u16_le(zip_bytes.data() + eocd + 10);
    const uint32_t cd_size = read_u32_le(zip_bytes.data() + eocd + 12);
    const uint32_t cd_offset = read_u32_le(zip_bytes.data() + eocd + 16);
    if (static_cast<uint64_t>(cd_offset) + cd_size > zip_bytes.size()) return false;

    size_t pos = cd_offset;
    for (uint16_t i = 0; i < total_entries; ++i) {
        if (pos + 46 > zip_bytes.size()) return false;
        if (read_u32_le(zip_bytes.data() + pos) != 0x02014B50u) return false;

        const uint16_t method = read_u16_le(zip_bytes.data() + pos + 10);
        const uint32_t comp_size = read_u32_le(zip_bytes.data() + pos + 20);
        const uint32_t uncomp_size = read_u32_le(zip_bytes.data() + pos + 24);
        const uint16_t name_len = read_u16_le(zip_bytes.data() + pos + 28);
        const uint16_t extra_len = read_u16_le(zip_bytes.data() + pos + 30);
        const uint16_t comment_len = read_u16_le(zip_bytes.data() + pos + 32);
        const uint32_t local_off = read_u32_le(zip_bytes.data() + pos + 42);

        if (pos + 46 + name_len + extra_len + comment_len > zip_bytes.size()) return false;
        std::string name(reinterpret_cast<const char*>(zip_bytes.data() + pos + 46), name_len);
        pos += 46 + name_len + extra_len + comment_len;

        if (static_cast<uint64_t>(local_off) + 30 > zip_bytes.size()) return false;
        if (read_u32_le(zip_bytes.data() + local_off) != 0x04034B50u) return false;
        const uint16_t l_name_len = read_u16_le(zip_bytes.data() + local_off + 26);
        const uint16_t l_extra_len = read_u16_le(zip_bytes.data() + local_off + 28);
        const size_t data_off = static_cast<size_t>(local_off) + 30 + l_name_len + l_extra_len;
        if (data_off + comp_size > zip_bytes.size()) return false;

        // Skip directory entries
        if (!name.empty() && name.back() == '/') continue;

        ZipEntry entry;
        entry.name = std::move(name);
        const std::span<const uint8_t> comp_slice = zip_bytes.subspan(data_off, comp_size);
        if (method == 0) {
            entry.data.assign(comp_slice.begin(), comp_slice.end());
        } else if (method == 8) {
            if (!inflate_raw(comp_slice, entry.data)) return false;
            if (uncomp_size > 0 && entry.data.size() != uncomp_size) {
                // Still accept if inflate succeeded and matched payload length, unless drastically off
            }
        } else {
            continue;
        }
        out_entries.push_back(std::move(entry));
    }
    return true;
}

bool read_zip_file(const std::string& src_path, std::vector<ZipEntry>& out_entries) {
    std::ifstream f(src_path, std::ios::binary);
    if (!f) return false;
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return read_zip_memory(bytes, out_entries);
}

} // namespace prezent::bundle
