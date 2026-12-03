#include "bundle/mini_zip.hpp"
#include "importers/common/path_utf8.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <system_error>
#include <utility>

namespace prezent::bundle {

namespace {

constexpr uint32_t kZipLocalSig       = 0x04034B50u;
constexpr uint32_t kZipCentralSig     = 0x02014B50u;
constexpr uint32_t kZipEocdSig        = 0x06054B50u;
constexpr uint32_t kZip64EocdSig      = 0x06064B50u;
constexpr uint32_t kZip64LocatorSig   = 0x07064B50u;
constexpr uint64_t kZip32Max          = 0xFFFFFFFFULL;
constexpr size_t   kStreamChunkBytes  = 1024u * 1024u; // 1 MiB constant streaming buffer

using importers::path_from_utf8;

// True when [off, off + len) lies inside `size` bytes. Offsets and lengths come straight from the
// archive, so this is written to stay correct for values near 2^64 (`off + len > size` wraps).
constexpr bool range_fits(uint64_t off, uint64_t len, uint64_t size) {
    return off <= size && len <= size - off;
}

const std::array<uint32_t, 256>& crc32_table() {
    static const std::array<uint32_t, 256> kTable = []() {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
            }
            t[i] = c;
        }
        return t;
    }();
    return kTable;
}

uint16_t read_u16_le(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t read_u32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

uint64_t read_u64_le(const uint8_t* p) {
    return static_cast<uint64_t>(read_u32_le(p)) |
           (static_cast<uint64_t>(read_u32_le(p + 4)) << 32);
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

void write_u64_le(std::vector<uint8_t>& out, uint64_t v) {
    write_u32_le(out, static_cast<uint32_t>(v & 0xFFFFFFFFULL));
    write_u32_le(out, static_cast<uint32_t>((v >> 32) & 0xFFFFFFFFULL));
}

// Streaming BitReader supporting both in-memory spans and chunked std::istream input
struct StreamBitReader {
    std::span<const uint8_t> mem_span;
    std::istream* stream = nullptr;
    uint64_t stream_remaining = 0;
    std::array<uint8_t, 65536> buf{};
    size_t buf_pos = 0;
    size_t buf_len = 0;
    uint32_t bit_buf = 0;
    int bit_count = 0;

    static StreamBitReader from_memory(std::span<const uint8_t> data) {
        StreamBitReader br;
        br.mem_span = data;
        br.buf_pos = 0;
        br.buf_len = data.size();
        return br;
    }

    static StreamBitReader from_stream(std::istream& in, uint64_t comp_bytes) {
        StreamBitReader br;
        br.stream = &in;
        br.stream_remaining = comp_bytes;
        return br;
    }

    bool next_byte(uint8_t& b) {
        if (!stream) {
            if (buf_pos >= mem_span.size()) return false;
            b = mem_span[buf_pos++];
            return true;
        }
        if (buf_pos >= buf_len) {
            if (stream_remaining == 0) return false;
            const size_t to_read = static_cast<size_t>(std::min<uint64_t>(buf.size(), stream_remaining));
            stream->read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(to_read));
            const std::streamsize got = stream->gcount();
            if (got <= 0) return false;
            buf_pos = 0;
            buf_len = static_cast<size_t>(got);
            stream_remaining -= static_cast<uint64_t>(got);
        }
        b = buf[buf_pos++];
        return true;
    }

    bool read_bits(int n, uint32_t& out) {
        while (bit_count < n) {
            uint8_t byte = 0;
            if (!next_byte(byte)) return false;
            bit_buf |= static_cast<uint32_t>(byte) << bit_count;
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

    bool decode(StreamBitReader& br, int& out_sym) const {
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

// Bounded 64 KiB rolling LZ77 sliding window: allows streaming multi-GB Deflate payloads in ~64 KiB RAM
struct SlidingOutputWindow {
    static constexpr size_t kWindowKeep = 32768;
    static constexpr size_t kFlushThreshold = 65536;

    std::vector<uint8_t> ring;
    size_t unflushed_start = 0;
    uint64_t total_emitted = 0;
    uint64_t max_output_bytes = 0;
    std::function<bool(const uint8_t*, size_t)> sink;

    SlidingOutputWindow(uint64_t limit, std::function<bool(const uint8_t*, size_t)> fn)
        : max_output_bytes(limit), sink(std::move(fn)) {
        ring.reserve(kFlushThreshold + 1024);
    }

    bool emit_byte(uint8_t b) {
        if (total_emitted >= max_output_bytes) return false;
        ring.push_back(b);
        ++total_emitted;
        if (ring.size() - unflushed_start >= kFlushThreshold) {
            return flush_chunk();
        }
        return true;
    }

    bool copy_backref(size_t distance, size_t length) {
        if (distance == 0 || distance > ring.size() || total_emitted + length > max_output_bytes) {
            return false;
        }
        for (size_t i = 0; i < length; ++i) {
            ring.push_back(ring[ring.size() - distance]);
            ++total_emitted;
            if (ring.size() - unflushed_start >= kFlushThreshold) {
                if (!flush_chunk()) return false;
            }
        }
        return true;
    }

    bool flush_chunk() {
        const size_t pending = ring.size() - unflushed_start;
        if (pending > 0) {
            if (!sink(ring.data() + unflushed_start, pending)) return false;
            unflushed_start = ring.size();
        }
        if (ring.size() > kWindowKeep) {
            const size_t drop = ring.size() - kWindowKeep;
            std::memmove(ring.data(), ring.data() + drop, kWindowKeep);
            ring.resize(kWindowKeep);
            unflushed_start = kWindowKeep;
        }
        return true;
    }

    bool finish() {
        const size_t pending = ring.size() - unflushed_start;
        if (pending > 0) {
            if (!sink(ring.data() + unflushed_start, pending)) return false;
            unflushed_start = ring.size();
        }
        return true;
    }
};

bool decode_huffman_block(StreamBitReader& br, const HuffmanTree& litlen, const HuffmanTree& dist,
                          SlidingOutputWindow& win) {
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
            if (!win.emit_byte(static_cast<uint8_t>(sym))) return false;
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
            if (!win.copy_backref(distance, length)) return false;
        }
    }
}

bool inflate_core(StreamBitReader& br, SlidingOutputWindow& win) {
    uint32_t bfinal = 0;
    do {
        uint32_t btype = 0;
        if (!br.read_bits(1, bfinal) || !br.read_bits(2, btype)) return false;

        if (btype == 0) {
            br.align_byte();
            uint8_t hdr[4]{};
            for (int i = 0; i < 4; ++i) {
                if (!br.next_byte(hdr[i])) return false;
            }
            const uint16_t len = read_u16_le(hdr);
            const uint16_t nlen = read_u16_le(hdr + 2);
            if (static_cast<uint16_t>(~len) != nlen) return false;
            for (uint16_t i = 0; i < len; ++i) {
                uint8_t byte = 0;
                if (!br.next_byte(byte)) return false;
                if (!win.emit_byte(byte)) return false;
            }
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
            if (!decode_huffman_block(br, lt, dt, win)) return false;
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
            if (!decode_huffman_block(br, lt, dt, win)) return false;
        } else {
            return false;
        }
    } while (bfinal == 0);

    return win.finish();
}

void parse_zip64_extra_field(
    std::span<const uint8_t> extra,
    uint64_t& uncomp_size,
    uint64_t& comp_size,
    uint64_t& local_offset) {
    size_t p = 0;
    while (p + 4 <= extra.size()) {
        const uint16_t header_id = read_u16_le(extra.data() + p);
        const uint16_t data_len = read_u16_le(extra.data() + p + 2);
        p += 4;
        if (p + data_len > extra.size()) break;
        if (header_id == 0x0001u) {
            size_t fp = p;
            const size_t fend = p + data_len;
            if (uncomp_size == kZip32Max && fp + 8 <= fend) {
                uncomp_size = read_u64_le(extra.data() + fp);
                fp += 8;
            }
            if (comp_size == kZip32Max && fp + 8 <= fend) {
                comp_size = read_u64_le(extra.data() + fp);
                fp += 8;
            }
            if (local_offset == kZip32Max && fp + 8 <= fend) {
                local_offset = read_u64_le(extra.data() + fp);
                fp += 8;
            }
            return;
        }
        p += data_len;
    }
}

} // namespace

uint32_t crc32_update(uint32_t running_crc, std::span<const uint8_t> data) {
    const auto& tbl = crc32_table();
    uint32_t crc = running_crc;
    for (uint8_t b : data) {
        crc = (crc >> 8) ^ tbl[(crc ^ b) & 0xFFu];
    }
    return crc;
}

uint32_t crc32(std::span<const uint8_t> data) {
    return ~crc32_update(0xFFFFFFFFu, data);
}

bool inflate_raw(std::span<const uint8_t> compressed, std::vector<uint8_t>& out, size_t max_output_bytes) {
    out.clear();
    StreamBitReader br = StreamBitReader::from_memory(compressed);
    SlidingOutputWindow win(max_output_bytes, [&](const uint8_t* ptr, size_t len) {
        out.insert(out.end(), ptr, ptr + len);
        return true;
    });
    return inflate_core(br, win);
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

        write_u32_le(out, kZipLocalSig);
        write_u16_le(out, 20);
        write_u16_le(out, 0x0800);
        write_u16_le(out, 0);
        write_u16_le(out, 0);
        write_u16_le(out, 0);
        write_u32_le(out, crc);
        write_u32_le(out, sz);
        write_u32_le(out, sz);
        write_u16_le(out, name_len);
        write_u16_le(out, 0);
        out.insert(out.end(), e.name.begin(), e.name.end());
        out.insert(out.end(), e.data.begin(), e.data.end());

        cdir.push_back(CentralDirItem{e.name, crc, sz, offset});
    }

    const uint32_t cd_offset = static_cast<uint32_t>(out.size());
    for (const auto& c : cdir) {
        write_u32_le(out, kZipCentralSig);
        write_u16_le(out, 20);
        write_u16_le(out, 20);
        write_u16_le(out, 0x0800);
        write_u16_le(out, 0);
        write_u16_le(out, 0);
        write_u16_le(out, 0);
        write_u32_le(out, c.crc);
        write_u32_le(out, c.size);
        write_u32_le(out, c.size);
        write_u16_le(out, static_cast<uint16_t>(c.name.size()));
        write_u16_le(out, 0);
        write_u16_le(out, 0);
        write_u16_le(out, 0);
        write_u16_le(out, 0);
        write_u32_le(out, 0);
        write_u32_le(out, c.local_offset);
        out.insert(out.end(), c.name.begin(), c.name.end());
    }
    const uint32_t cd_size = static_cast<uint32_t>(out.size()) - cd_offset;

    write_u32_le(out, kZipEocdSig);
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
    StreamingZipWriter writer;
    if (!writer.open(dest_path)) return false;
    for (const auto& e : entries) {
        if (!writer.add_entry_memory(e.name, e.data)) return false;
    }
    return writer.finalize();
}

bool read_zip_memory(std::span<const uint8_t> zip_bytes, std::vector<ZipEntry>& out_entries) {
    out_entries.clear();
    const uint64_t size = zip_bytes.size();
    if (size < 22) return false;
    const uint8_t* const base = zip_bytes.data();

    size_t eocd = std::string::npos;
    const size_t min_pos = zip_bytes.size() > 65557 ? zip_bytes.size() - 65557 : 0;
    for (size_t i = zip_bytes.size() - 22; ; --i) {
        if (read_u32_le(base + i) == kZipEocdSig) {
            eocd = i;
            break;
        }
        if (i == min_pos) break;
    }
    if (eocd == std::string::npos) return false;

    uint64_t total_entries = read_u16_le(base + eocd + 10);
    uint64_t cd_size = read_u32_le(base + eocd + 12);
    uint64_t cd_offset = read_u32_le(base + eocd + 16);

    // Optional ZIP64 EOCD Locator immediately before EOCD
    if (eocd >= 20 && read_u32_le(base + eocd - 20) == kZip64LocatorSig) {
        const uint64_t z64_off = read_u64_le(base + eocd - 12);
        if (range_fits(z64_off, 56, size) && read_u32_le(base + z64_off) == kZip64EocdSig) {
            total_entries = read_u64_le(base + z64_off + 32);
            cd_size = read_u64_le(base + z64_off + 40);
            cd_offset = read_u64_le(base + z64_off + 48);
        }
    }

    if (!range_fits(cd_offset, cd_size, size) || total_entries > StreamingZipReader::kMaxEntries) return false;

    // One shared budget: many records may point at the same compressed stream, so a per-entry cap
    // alone would let a tiny archive expand without limit.
    uint64_t budget = kZipMemoryReadBudget;
    uint64_t pos = cd_offset;
    for (uint64_t i = 0; i < total_entries; ++i) {
        if (!range_fits(pos, 46, size)) return false;
        const uint8_t* const rec = base + pos;
        if (read_u32_le(rec) != kZipCentralSig) return false;

        const uint16_t method = read_u16_le(rec + 10);
        const uint32_t expected_crc = read_u32_le(rec + 16);
        uint64_t comp_size = read_u32_le(rec + 20);
        uint64_t uncomp_size = read_u32_le(rec + 24);
        const uint16_t name_len = read_u16_le(rec + 28);
        const uint16_t extra_len = read_u16_le(rec + 30);
        const uint16_t comment_len = read_u16_le(rec + 32);
        uint64_t local_off = read_u32_le(rec + 42);

        const uint64_t rec_len = 46ULL + name_len + extra_len + comment_len;
        if (!range_fits(pos, rec_len, size)) return false;
        std::string name(reinterpret_cast<const char*>(rec + 46), name_len);
        if (extra_len > 0) {
            parse_zip64_extra_field(std::span<const uint8_t>(rec + 46 + name_len, extra_len),
                                    uncomp_size, comp_size, local_off);
        }
        pos += rec_len;

        if (!range_fits(local_off, 30, size)) return false;
        if (read_u32_le(base + local_off) != kZipLocalSig) return false;
        const uint16_t l_name_len = read_u16_le(base + local_off + 26);
        const uint16_t l_extra_len = read_u16_le(base + local_off + 28);
        const uint64_t data_off = local_off + 30 + l_name_len + l_extra_len;  // local_off <= size: cannot wrap
        if (!range_fits(data_off, comp_size, size)) return false;

        if (!name.empty() && name.back() == '/') continue;
        if (method != 0 && method != 8) continue;
        if (uncomp_size > budget) return false;

        ZipEntry entry;
        entry.name = std::move(name);
        const std::span<const uint8_t> comp_slice = zip_bytes.subspan(static_cast<size_t>(data_off), static_cast<size_t>(comp_size));
        if (method == 0) {
            if (comp_size != uncomp_size) return false;
            entry.data.assign(comp_slice.begin(), comp_slice.end());
        } else if (!inflate_raw(comp_slice, entry.data, static_cast<size_t>(uncomp_size)) ||
                   entry.data.size() != uncomp_size) {
            return false;  // inflating stops at the declared size; a stream that disagrees with it is rejected
        }
        if (crc32(entry.data) != expected_crc) return false;  // damaged in transit, like the streaming reader
        budget -= uncomp_size;
        out_entries.push_back(std::move(entry));
    }
    return true;
}

bool read_zip_file(const std::string& src_path, std::vector<ZipEntry>& out_entries) {
    out_entries.clear();
    StreamingZipReader reader;
    if (!reader.open(src_path)) return false;
    out_entries.reserve(reader.entries().size());
    uint64_t budget = kZipMemoryReadBudget;
    for (const auto& info : reader.entries()) {
        ZipEntry entry;
        entry.name = info.name;
        if (!reader.read_entry_memory(info, entry.data, budget)) {
            out_entries.clear();
            return false;
        }
        budget -= entry.data.size();
        out_entries.push_back(std::move(entry));
    }
    return true;
}

// =============================================================================
// StreamingZipWriter — 64-bit ZIP64, 1 MiB chunked file I/O (handles >100 GB)
// =============================================================================
StreamingZipWriter::~StreamingZipWriter() {
    if (out_.is_open() && !finalized_) {
        finalize();
    }
}

bool StreamingZipWriter::open(const std::string& dest_path) {
    out_.close();
    records_.clear();
    bytes_written_ = 0;
    finalized_ = false;
    out_.open(path_from_utf8(dest_path), std::ios::binary | std::ios::trunc);
    return out_.good();
}

bool StreamingZipWriter::add_entry_memory(const std::string& name, std::span<const uint8_t> data, bool force_zip64) {
    if (!out_.is_open() || finalized_ || name.size() > 65535) return false;
    const uint64_t local_off = bytes_written_;
    const uint64_t sz = data.size();
    const uint32_t crc = crc32(data);
    const bool use_z64_local = force_zip64 || (sz >= kZip32Max);

    std::vector<uint8_t> hdr;
    hdr.reserve(64 + name.size());
    write_u32_le(hdr, kZipLocalSig);
    write_u16_le(hdr, use_z64_local ? 45 : 20);
    write_u16_le(hdr, 0x0800); // UTF-8
    write_u16_le(hdr, 0);      // Store
    write_u16_le(hdr, 0);
    write_u16_le(hdr, 0);
    write_u32_le(hdr, crc);
    write_u32_le(hdr, use_z64_local ? static_cast<uint32_t>(kZip32Max) : static_cast<uint32_t>(sz));
    write_u32_le(hdr, use_z64_local ? static_cast<uint32_t>(kZip32Max) : static_cast<uint32_t>(sz));
    write_u16_le(hdr, static_cast<uint16_t>(name.size()));
    write_u16_le(hdr, use_z64_local ? 20 : 0);
    hdr.insert(hdr.end(), name.begin(), name.end());
    if (use_z64_local) {
        write_u16_le(hdr, 0x0001u);
        write_u16_le(hdr, 16u);
        write_u64_le(hdr, sz);
        write_u64_le(hdr, sz);
    }

    out_.write(reinterpret_cast<const char*>(hdr.data()), static_cast<std::streamsize>(hdr.size()));
    if (!data.empty()) {
        out_.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    }
    if (!out_.good()) return false;

    bytes_written_ += hdr.size() + sz;
    records_.push_back(CentralDirRecord{name, crc, sz, local_off, use_z64_local || local_off >= kZip32Max});
    return true;
}

bool StreamingZipWriter::add_entry_from_file(const std::string& name, const std::string& src_file_path, bool force_zip64) {
    if (!out_.is_open() || finalized_ || name.size() > 65535) return false;
    std::error_code ec;
    const std::filesystem::path src_fs = path_from_utf8(src_file_path);
    const uint64_t file_size = std::filesystem::file_size(src_fs, ec);
    if (ec) return false;

    std::ifstream in(src_fs, std::ios::binary);
    if (!in) return false;

    const uint64_t local_off = bytes_written_;
    const bool use_z64_local = force_zip64 || (file_size >= kZip32Max);

    std::vector<uint8_t> hdr;
    hdr.reserve(64 + name.size());
    write_u32_le(hdr, kZipLocalSig);
    write_u16_le(hdr, use_z64_local ? 45 : 20);
    write_u16_le(hdr, 0x0800); // UTF-8
    write_u16_le(hdr, 0);      // Store
    write_u16_le(hdr, 0);
    write_u16_le(hdr, 0);
    write_u32_le(hdr, 0);      // Placeholder CRC — patched in-place after 1-pass stream
    write_u32_le(hdr, use_z64_local ? static_cast<uint32_t>(kZip32Max) : static_cast<uint32_t>(file_size));
    write_u32_le(hdr, use_z64_local ? static_cast<uint32_t>(kZip32Max) : static_cast<uint32_t>(file_size));
    write_u16_le(hdr, static_cast<uint16_t>(name.size()));
    write_u16_le(hdr, use_z64_local ? 20 : 0);
    hdr.insert(hdr.end(), name.begin(), name.end());
    if (use_z64_local) {
        write_u16_le(hdr, 0x0001u);
        write_u16_le(hdr, 16u);
        write_u64_le(hdr, file_size);
        write_u64_le(hdr, file_size);
    }

    out_.write(reinterpret_cast<const char*>(hdr.data()), static_cast<std::streamsize>(hdr.size()));
    if (!out_.good()) return false;

    // Single-pass 1 MiB streaming copy + incremental CRC-32 (constant 1 MiB RAM for any multi-GB file!)
    std::vector<uint8_t> chunk(kStreamChunkBytes);
    uint32_t running_crc = 0xFFFFFFFFu;
    uint64_t copied = 0;
    while (copied < file_size) {
        const size_t want = static_cast<size_t>(std::min<uint64_t>(chunk.size(), file_size - copied));
        in.read(reinterpret_cast<char*>(chunk.data()), static_cast<std::streamsize>(want));
        const std::streamsize got = in.gcount();
        if (got <= 0) break;
        const size_t n = static_cast<size_t>(got);
        running_crc = crc32_update(running_crc, std::span<const uint8_t>(chunk.data(), n));
        out_.write(reinterpret_cast<const char*>(chunk.data()), got);
        if (!out_.good()) return false;
        copied += n;
    }
    if (copied != file_size) return false;

    const uint32_t final_crc = ~running_crc;
    bytes_written_ += hdr.size() + copied;

    // Patch the 4-byte CRC-32 directly inside the Local File Header (offset + 14)
    uint8_t crc_bytes[4] = {
        static_cast<uint8_t>(final_crc & 0xFFu),
        static_cast<uint8_t>((final_crc >> 8) & 0xFFu),
        static_cast<uint8_t>((final_crc >> 16) & 0xFFu),
        static_cast<uint8_t>((final_crc >> 24) & 0xFFu)
    };
    out_.seekp(static_cast<std::streamoff>(local_off + 14), std::ios::beg);
    out_.write(reinterpret_cast<const char*>(crc_bytes), 4);
    out_.seekp(static_cast<std::streamoff>(bytes_written_), std::ios::beg);
    if (!out_.good()) return false;

    records_.push_back(CentralDirRecord{name, final_crc, copied, local_off, use_z64_local || local_off >= kZip32Max});
    return true;
}

bool StreamingZipWriter::finalize(bool force_zip64_eocd) {
    if (!out_.is_open() || finalized_) return false;
    finalized_ = true;

    const uint64_t cd_offset = bytes_written_;
    uint64_t cd_bytes = 0;
    bool any_zip64 = force_zip64_eocd;

    for (const auto& c : records_) {
        const bool z64_size = c.zip64 || (c.size >= kZip32Max);
        const bool z64_off = c.zip64 || (c.local_offset >= kZip32Max);
        const bool need_extra = z64_size || z64_off;
        if (need_extra) any_zip64 = true;

        std::vector<uint8_t> extra;
        if (need_extra) {
            const uint16_t payload_bytes = static_cast<uint16_t>((z64_size ? 16 : 0) + (z64_off ? 8 : 0));
            write_u16_le(extra, 0x0001u);
            write_u16_le(extra, payload_bytes);
            if (z64_size) {
                write_u64_le(extra, c.size);
                write_u64_le(extra, c.size);
            }
            if (z64_off) {
                write_u64_le(extra, c.local_offset);
            }
        }

        std::vector<uint8_t> cd;
        cd.reserve(64 + c.name.size() + extra.size());
        write_u32_le(cd, kZipCentralSig);
        write_u16_le(cd, need_extra ? 45 : 20);
        write_u16_le(cd, need_extra ? 45 : 20);
        write_u16_le(cd, 0x0800);
        write_u16_le(cd, 0);
        write_u16_le(cd, 0);
        write_u16_le(cd, 0);
        write_u32_le(cd, c.crc);
        write_u32_le(cd, z64_size ? static_cast<uint32_t>(kZip32Max) : static_cast<uint32_t>(c.size));
        write_u32_le(cd, z64_size ? static_cast<uint32_t>(kZip32Max) : static_cast<uint32_t>(c.size));
        write_u16_le(cd, static_cast<uint16_t>(c.name.size()));
        write_u16_le(cd, static_cast<uint16_t>(extra.size()));
        write_u16_le(cd, 0);
        write_u16_le(cd, 0);
        write_u16_le(cd, 0);
        write_u32_le(cd, 0);
        write_u32_le(cd, z64_off ? static_cast<uint32_t>(kZip32Max) : static_cast<uint32_t>(c.local_offset));
        cd.insert(cd.end(), c.name.begin(), c.name.end());
        cd.insert(cd.end(), extra.begin(), extra.end());

        out_.write(reinterpret_cast<const char*>(cd.data()), static_cast<std::streamsize>(cd.size()));
        cd_bytes += cd.size();
    }
    bytes_written_ += cd_bytes;

    const bool write_z64_eocd = any_zip64 ||
                                (records_.size() >= 0xFFFFu) ||
                                (cd_offset >= kZip32Max) ||
                                (cd_bytes >= kZip32Max);

    std::vector<uint8_t> tail;
    tail.reserve(128);
    if (write_z64_eocd) {
        const uint64_t z64_eocd_offset = bytes_written_;
        // Zip64 EOCD Record (56 bytes)
        write_u32_le(tail, kZip64EocdSig);
        write_u64_le(tail, 44ULL);
        write_u16_le(tail, 45);
        write_u16_le(tail, 45);
        write_u32_le(tail, 0);
        write_u32_le(tail, 0);
        write_u64_le(tail, static_cast<uint64_t>(records_.size()));
        write_u64_le(tail, static_cast<uint64_t>(records_.size()));
        write_u64_le(tail, cd_bytes);
        write_u64_le(tail, cd_offset);

        // Zip64 EOCD Locator (20 bytes)
        write_u32_le(tail, kZip64LocatorSig);
        write_u32_le(tail, 0);
        write_u64_le(tail, z64_eocd_offset);
        write_u32_le(tail, 1);
    }

    // Standard EOCD (22 bytes)
    write_u32_le(tail, kZipEocdSig);
    write_u16_le(tail, 0);
    write_u16_le(tail, 0);
    const uint16_t cnt16 = records_.size() >= 0xFFFFu ? 0xFFFFu : static_cast<uint16_t>(records_.size());
    write_u16_le(tail, cnt16);
    write_u16_le(tail, cnt16);
    write_u32_le(tail, cd_bytes >= kZip32Max ? static_cast<uint32_t>(kZip32Max) : static_cast<uint32_t>(cd_bytes));
    write_u32_le(tail, cd_offset >= kZip32Max ? static_cast<uint32_t>(kZip32Max) : static_cast<uint32_t>(cd_offset));
    write_u16_le(tail, 0);

    out_.write(reinterpret_cast<const char*>(tail.data()), static_cast<std::streamsize>(tail.size()));
    out_.flush();
    const bool ok = out_.good();
    out_.close();
    return ok;
}

// =============================================================================
// StreamingZipReader — Random-access Central Directory + streaming extract
// =============================================================================
void StreamingZipReader::close() {
    src_path_.clear();
    file_size_ = 0;
    identity_ = 0;
    is_zip64_ = false;
    entries_.clear();
    index_by_name_.clear();
}

bool StreamingZipReader::open(const std::string& src_path) {
    close();
    const std::filesystem::path src_fs = path_from_utf8(src_path);
    std::error_code ec;
    file_size_ = std::filesystem::file_size(src_fs, ec);
    if (ec || file_size_ < 22) return false;

    std::ifstream in(src_fs, std::ios::binary);
    if (!in) return false;

    // Read only the tail window (<= 64 KiB + 22) to locate EOCD without reading the archive!
    const uint64_t tail_len = std::min<uint64_t>(file_size_, 65557ULL);
    const uint64_t tail_off = file_size_ - tail_len;
    std::vector<uint8_t> tail(static_cast<size_t>(tail_len));
    in.seekg(static_cast<std::streamoff>(tail_off), std::ios::beg);
    in.read(reinterpret_cast<char*>(tail.data()), static_cast<std::streamsize>(tail_len));
    if (in.gcount() != static_cast<std::streamsize>(tail_len)) return false;

    size_t eocd_rel = std::string::npos;
    for (size_t i = tail.size() - 22; ; --i) {
        if (read_u32_le(tail.data() + i) == kZipEocdSig) {
            eocd_rel = i;
            break;
        }
        if (i == 0) break;
    }
    if (eocd_rel == std::string::npos) return false;

    uint64_t total_entries = read_u16_le(tail.data() + eocd_rel + 10);
    uint64_t cd_size = read_u32_le(tail.data() + eocd_rel + 12);
    uint64_t cd_offset = read_u32_le(tail.data() + eocd_rel + 16);
    bool zip64 = false;

    // Check for ZIP64 EOCD Locator immediately preceding standard EOCD
    const uint64_t eocd_abs = tail_off + eocd_rel;
    if (eocd_abs >= 20) {
        uint8_t loc[20]{};
        in.seekg(static_cast<std::streamoff>(eocd_abs - 20), std::ios::beg);
        in.read(reinterpret_cast<char*>(loc), 20);
        if (in.gcount() == 20 && read_u32_le(loc) == kZip64LocatorSig) {
            const uint64_t z64_off = read_u64_le(loc + 8);
            if (range_fits(z64_off, 56, file_size_)) {
                uint8_t z64[56]{};
                in.seekg(static_cast<std::streamoff>(z64_off), std::ios::beg);
                in.read(reinterpret_cast<char*>(z64), 56);
                if (in.gcount() == 56 && read_u32_le(z64) == kZip64EocdSig) {
                    total_entries = read_u64_le(z64 + 32);
                    cd_size = read_u64_le(z64 + 40);
                    cd_offset = read_u64_le(z64 + 48);
                    zip64 = true;
                }
            }
        }
    }

    if (!range_fits(cd_offset, cd_size, file_size_) || cd_size > (256ULL * 1024ULL * 1024ULL) ||
        total_entries > kMaxEntries) {
        return false;
    }

    std::vector<uint8_t> cd_buf(static_cast<size_t>(cd_size));
    in.seekg(static_cast<std::streamoff>(cd_offset), std::ios::beg);
    in.read(reinterpret_cast<char*>(cd_buf.data()), static_cast<std::streamsize>(cd_size));
    if (in.gcount() != static_cast<std::streamsize>(cd_size)) return false;

    std::vector<ZipEntryInfo> entries;
    std::unordered_map<std::string, size_t> index_by_name;
    std::vector<std::pair<uint64_t, uint64_t>> extents;  // [local header offset, minimum end) of every record
    entries.reserve(static_cast<size_t>(total_entries));
    extents.reserve(static_cast<size_t>(total_entries));
    size_t pos = 0;
    for (uint64_t i = 0; i < total_entries; ++i) {
        if (!range_fits(pos, 46, cd_buf.size())) return false;
        if (read_u32_le(cd_buf.data() + pos) != kZipCentralSig) return false;

        ZipEntryInfo info;
        info.method = read_u16_le(cd_buf.data() + pos + 10);
        info.crc = read_u32_le(cd_buf.data() + pos + 16);
        info.comp_size = read_u32_le(cd_buf.data() + pos + 20);
        info.uncomp_size = read_u32_le(cd_buf.data() + pos + 24);
        const uint16_t name_len = read_u16_le(cd_buf.data() + pos + 28);
        const uint16_t extra_len = read_u16_le(cd_buf.data() + pos + 30);
        const uint16_t comment_len = read_u16_le(cd_buf.data() + pos + 32);
        info.local_header_offset = read_u32_le(cd_buf.data() + pos + 42);

        const size_t rec_len = size_t{46} + name_len + extra_len + comment_len;
        if (!range_fits(pos, rec_len, cd_buf.size())) return false;
        info.name.assign(reinterpret_cast<const char*>(cd_buf.data() + pos + 46), name_len);
        if (extra_len > 0) {
            parse_zip64_extra_field(
                std::span<const uint8_t>(cd_buf.data() + pos + 46 + name_len, extra_len),
                info.uncomp_size, info.comp_size, info.local_header_offset);
        }
        pos += rec_len;

        // Each record owns at least header + name + data, all of it before the central directory.
        const uint64_t min_len = 30ULL + name_len;
        if (!range_fits(info.local_header_offset, min_len, cd_offset) ||
            info.comp_size > cd_offset - info.local_header_offset - min_len) {
            return false;
        }
        extents.emplace_back(info.local_header_offset, info.local_header_offset + min_len + info.comp_size);

        if (!info.name.empty() && info.name.back() == '/') continue;
        const auto [it, inserted] = index_by_name.emplace(info.name, entries.size());
        if (inserted) {
            entries.push_back(std::move(info));
        } else {
            entries[it->second] = std::move(info);  // repeated name: the last record wins, as unzip does
        }
    }

    // Records that alias or overlap the same bytes are how a small archive expands without bound
    // (N directory records -> one deflate stream). No well-formed archive does this: refuse it.
    std::sort(extents.begin(), extents.end());
    for (size_t i = 1; i < extents.size(); ++i) {
        if (extents[i].first < extents[i - 1].second) return false;
    }

    uint64_t hash = 14695981039346656037ULL;
    const auto mix = [&hash](uint8_t b) { hash = (hash ^ b) * 1099511628211ULL; };
    for (const uint8_t b : cd_buf) mix(b);
    for (int shift = 0; shift < 64; shift += 8) mix(static_cast<uint8_t>(file_size_ >> shift));

    entries_ = std::move(entries);
    index_by_name_ = std::move(index_by_name);
    identity_ = hash;
    is_zip64_ = zip64;
    src_path_ = src_path;
    return true;
}

const ZipEntryInfo* StreamingZipReader::find(const std::string& name) const {
    auto it = index_by_name_.find(name);
    if (it == index_by_name_.end()) return nullptr;
    return &entries_[it->second];
}

bool StreamingZipReader::locate_entry_data_offset(std::ifstream& in, const ZipEntryInfo& info, uint64_t& out_data_offset) const {
    if (!range_fits(info.local_header_offset, 30, file_size_)) return false;
    uint8_t lhdr[30]{};
    in.seekg(static_cast<std::streamoff>(info.local_header_offset), std::ios::beg);
    in.read(reinterpret_cast<char*>(lhdr), 30);
    if (in.gcount() != 30 || read_u32_le(lhdr) != kZipLocalSig) return false;
    const uint16_t l_name = read_u16_le(lhdr + 26);
    const uint16_t l_extra = read_u16_le(lhdr + 28);
    out_data_offset = info.local_header_offset + 30 + l_name + l_extra;  // offset <= file size: cannot wrap
    return range_fits(out_data_offset, info.comp_size, file_size_);
}

// Streams one entry's uncompressed bytes into `sink`. The central directory's declared size is
// authoritative: inflating stops at it, and the entry only succeeds if the bytes produced match
// both the declared size and the CRC-32 — a truncated, bit-rotted or lying entry fails.
bool StreamingZipReader::stream_entry(const ZipEntryInfo& info, uint64_t max_bytes,
                                      const std::function<bool(const uint8_t*, size_t)>& sink) const {
    if (src_path_.empty() || info.uncomp_size > max_bytes) return false;
    std::ifstream in(path_from_utf8(src_path_), std::ios::binary);
    if (!in) return false;

    uint64_t data_off = 0;
    if (!locate_entry_data_offset(in, info, data_off)) return false;
    in.seekg(static_cast<std::streamoff>(data_off), std::ios::beg);

    uint32_t running_crc = 0xFFFFFFFFu;
    uint64_t produced = 0;
    const auto checked_sink = [&](const uint8_t* ptr, size_t len) {
        running_crc = crc32_update(running_crc, std::span<const uint8_t>(ptr, len));
        produced += len;
        return sink(ptr, len);
    };

    if (info.method == 0) {
        if (info.comp_size != info.uncomp_size) return false;
        std::vector<uint8_t> chunk(static_cast<size_t>(std::min<uint64_t>(kStreamChunkBytes, info.comp_size)));
        uint64_t rem = info.comp_size;
        while (rem > 0) {
            const size_t want = static_cast<size_t>(std::min<uint64_t>(chunk.size(), rem));
            in.read(reinterpret_cast<char*>(chunk.data()), static_cast<std::streamsize>(want));
            const std::streamsize got = in.gcount();
            if (got <= 0) return false;
            if (!checked_sink(chunk.data(), static_cast<size_t>(got))) return false;
            rem -= static_cast<uint64_t>(got);
        }
    } else if (info.method == 8) {
        StreamBitReader br = StreamBitReader::from_stream(in, info.comp_size);
        SlidingOutputWindow win(info.uncomp_size, checked_sink);
        if (!inflate_core(br, win)) return false;
    } else {
        return false;
    }
    return produced == info.uncomp_size && ~running_crc == info.crc;
}

bool StreamingZipReader::read_entry_memory(const ZipEntryInfo& info, std::vector<uint8_t>& out, uint64_t max_bytes) const {
    out.clear();
    const bool ok = stream_entry(info, max_bytes, [&](const uint8_t* ptr, size_t len) {
        out.insert(out.end(), ptr, ptr + len);
        return true;
    });
    if (!ok) out.clear();
    return ok;
}

bool StreamingZipReader::extract_entry_to_file(const ZipEntryInfo& info, const std::string& dest_path, uint64_t max_bytes) const {
    if (src_path_.empty() || dest_path.empty() || info.uncomp_size > max_bytes) return false;

    // Never open the destination itself for writing: it may be a file that slides already on
    // screen point at, and truncating it before the entry is known to be good destroys it.
    const std::filesystem::path dest_fs = path_from_utf8(dest_path);
    const std::filesystem::path part_fs = path_from_utf8(dest_path + ".part");
    bool ok = false;
    {
        std::ofstream out(part_fs, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        ok = stream_entry(info, max_bytes, [&](const uint8_t* ptr, size_t len) {
            out.write(reinterpret_cast<const char*>(ptr), static_cast<std::streamsize>(len));
            return out.good();
        });
        out.flush();
        ok = ok && out.good();
    }
    std::error_code ec;
    if (ok) {
        std::filesystem::rename(part_fs, dest_fs, ec);
        ok = !ec;
    }
    if (!ok) std::filesystem::remove(part_fs, ec);
    return ok;
}

bool has_free_disk_space(const std::string& dir_utf8, uint64_t bytes) {
    std::error_code ec;
    const std::filesystem::space_info info = std::filesystem::space(path_from_utf8(dir_utf8), ec);
    return ec || info.available == static_cast<std::uintmax_t>(-1) || bytes <= info.available;
}

} // namespace prezent::bundle
