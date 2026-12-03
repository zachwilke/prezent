#include "hap_decoder.hpp"

#include <algorithm>
#include <cstring>

namespace prezent::media {

namespace {

bool read_snappy_varint(std::span<const uint8_t> src, size_t& pos, uint32_t& out) {
    out = 0;
    uint32_t shift = 0;
    while (pos < src.size() && shift < 32) {
        const uint8_t b = src[pos++];
        out |= static_cast<uint32_t>(b & 0x7Fu) << shift;
        if ((b & 0x80u) == 0) return true;
        shift += 7;
    }
    return false;
}

uint32_t read_u24_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16);
}

uint32_t read_u32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

bool snappy_decompress_into(std::span<const uint8_t> compressed, std::vector<uint8_t>& out) {
    out.clear();
    if (compressed.empty()) return false;

    size_t pos = 0;
    uint32_t expected_len = 0;
    // Allow up to 256 MiB uncompressed DXT blocks to support 8K / ultra-wide 16K LED wall HAP frames
    if (!read_snappy_varint(compressed, pos, expected_len) || expected_len > (256u * 1024u * 1024u)) {
        return false;
    }
    // Snappy cannot expand by more than 64 bytes per 3-byte copy element (~21x). A header that
    // claims more than the input could ever produce is rejected before anything is allocated.
    if (expected_len / 32 > compressed.size() - pos) return false;
    out.reserve(expected_len);

    while (pos < compressed.size()) {
        const uint8_t tag = compressed[pos++];
        const uint8_t type = tag & 0x03u;

        if (type == 0) {
            // Literal (64-bit length: a 4-byte length of 0xFFFFFFFF must not wrap to 0 on the +1)
            uint64_t len = (tag >> 2) + 1;
            if (len > 60) {
                const uint32_t extra_bytes = static_cast<uint32_t>(len - 60);
                if (extra_bytes > compressed.size() - pos) return false;
                len = 0;
                for (uint32_t i = 0; i < extra_bytes; ++i) {
                    len |= static_cast<uint64_t>(compressed[pos++]) << (i * 8);
                }
                len += 1;
            }
            if (len > compressed.size() - pos) return false;
            if (len > expected_len - out.size()) return false;  // would exceed the declared size
            out.insert(out.end(), compressed.begin() + static_cast<ptrdiff_t>(pos),
                       compressed.begin() + static_cast<ptrdiff_t>(pos + len));
            pos += len;
        } else {
            // Copy with 1-byte, 2-byte, or 4-byte offset
            uint32_t len = 0;
            uint32_t offset = 0;
            if (type == 1) {
                if (pos >= compressed.size()) return false;
                len = ((tag >> 2) & 0x07u) + 4;
                offset = (static_cast<uint32_t>(tag & 0xE0u) << 3) | compressed[pos++];
            } else if (type == 2) {
                if (pos + 2 > compressed.size()) return false;
                len = (tag >> 2) + 1;
                offset = static_cast<uint32_t>(compressed[pos]) | (static_cast<uint32_t>(compressed[pos + 1]) << 8);
                pos += 2;
            } else {
                if (pos + 4 > compressed.size()) return false;
                len = (tag >> 2) + 1;
                offset = read_u32_le(compressed.data() + pos);
                pos += 4;
            }
            if (offset == 0 || offset > out.size()) return false;
            if (len > expected_len - out.size()) return false;  // would exceed the declared size
            for (uint32_t i = 0; i < len; ++i) {
                out.push_back(out[out.size() - offset]);
            }
        }
    }

    return out.size() == expected_len;
}

bool hap_unpack_frame_into(std::span<const uint8_t> hap_packet, HapDecodedFrame& out_frame) {
    if (hap_packet.size() < 4) return false;

    uint32_t section_len = read_u24_le(hap_packet.data());
    const uint8_t section_type = hap_packet[3];
    size_t header_len = 4;

    if (section_len == 0) {
        if (hap_packet.size() < 8) return false;
        section_len = read_u32_le(hap_packet.data() + 4);
        header_len = 8;
    }
    if (section_len > hap_packet.size() - header_len) return false;

    const std::span<const uint8_t> payload = hap_packet.subspan(header_len, section_len);
    const uint8_t compressor = section_type & 0xF0u;
    const uint8_t format_nibble = section_type & 0x0Fu;

    switch (format_nibble) {
        case 0x0B: out_frame.format = HapTextureFormat::Dxt1Rgb; break;
        case 0x0E: out_frame.format = HapTextureFormat::Dxt5Rgba; break;
        case 0x0F: out_frame.format = HapTextureFormat::Dxt5YCoCg; break;
        default: return false;
    }

    if (compressor == 0xA0u) {
        // Uncompressed DXT blocks
        out_frame.was_snappy_compressed = false;
        out_frame.dxt_blocks.assign(payload.begin(), payload.end());
        return true;
    }
    if (compressor == 0xB0u) {
        // Single-chunk Snappy compressed DXT blocks
        out_frame.was_snappy_compressed = true;
        return snappy_decompress(payload, out_frame.dxt_blocks);
    }
    // 0xC0 ("complex": decode-instructions container with several independently compressed
    // chunks) is not supported; such frames are rejected, never partially decoded.
    return false;
}

} // namespace

bool snappy_decompress(std::span<const uint8_t> compressed, std::vector<uint8_t>& out) {
    if (snappy_decompress_into(compressed, out)) return true;
    out.clear();  // never hand back a partial block
    return false;
}

bool hap_unpack_frame(std::span<const uint8_t> hap_packet, HapDecodedFrame& out_frame) {
    out_frame = HapDecodedFrame{};
    if (hap_unpack_frame_into(hap_packet, out_frame)) return true;
    out_frame = HapDecodedFrame{};  // a rejected packet leaves no format or partial blocks behind
    return false;
}

bool hap_dxt5_to_rgba8(
    std::span<const uint8_t> dxt5_blocks,
    uint32_t width,
    uint32_t height,
    std::vector<uint8_t>& out_rgba) {
    if (width == 0 || height == 0) return false;
    // 64-bit so that neither width + 3 nor the block count can wrap for absurd dimensions.
    const uint32_t bx_count = static_cast<uint32_t>((static_cast<uint64_t>(width) + 3) / 4);
    const uint32_t by_count = static_cast<uint32_t>((static_cast<uint64_t>(height) + 3) / 4);
    if (static_cast<uint64_t>(bx_count) * by_count > dxt5_blocks.size() / 16) return false;

    out_rgba.assign(static_cast<size_t>(width) * height * 4, 0);

    for (uint32_t by = 0; by < by_count; ++by) {
        for (uint32_t bx = 0; bx < bx_count; ++bx) {
            const uint8_t* blk = dxt5_blocks.data() + (static_cast<size_t>(by) * bx_count + bx) * 16;

            // Decode DXT5 8-byte interpolated alpha block
            uint8_t a_pal[8]{};
            a_pal[0] = blk[0];
            a_pal[1] = blk[1];
            if (a_pal[0] > a_pal[1]) {
                for (int i = 1; i <= 6; ++i) {
                    a_pal[i + 1] = static_cast<uint8_t>(((7 - i) * a_pal[0] + i * a_pal[1]) / 7);
                }
            } else {
                for (int i = 1; i <= 4; ++i) {
                    a_pal[i + 1] = static_cast<uint8_t>(((5 - i) * a_pal[0] + i * a_pal[1]) / 5);
                }
                a_pal[6] = 0;
                a_pal[7] = 255;
            }
            uint64_t a_bits = 0;
            for (int i = 0; i < 6; ++i) a_bits |= static_cast<uint64_t>(blk[2 + i]) << (i * 8);

            // Decode DXT1 RGB565 color block
            const uint16_t c0 = static_cast<uint16_t>(blk[8] | (blk[9] << 8));
            const uint16_t c1 = static_cast<uint16_t>(blk[10] | (blk[11] << 8));
            auto unpack565 = [](uint16_t c, uint8_t rgb[3]) {
                rgb[0] = static_cast<uint8_t>(((c >> 11) & 0x1F) * 255 / 31);
                rgb[1] = static_cast<uint8_t>(((c >> 5) & 0x3F) * 255 / 63);
                rgb[2] = static_cast<uint8_t>((c & 0x1F) * 255 / 31);
            };
            uint8_t pal[4][3]{};
            unpack565(c0, pal[0]);
            unpack565(c1, pal[1]);
            for (int ch = 0; ch < 3; ++ch) {
                pal[2][ch] = static_cast<uint8_t>((2 * pal[0][ch] + pal[1][ch]) / 3);
                pal[3][ch] = static_cast<uint8_t>((pal[0][ch] + 2 * pal[1][ch]) / 3);
            }
            const uint32_t c_bits = read_u32_le(blk + 12);

            for (uint32_t py = 0; py < 4; ++py) {
                for (uint32_t px = 0; px < 4; ++px) {
                    const uint32_t x = bx * 4 + px;
                    const uint32_t y = by * 4 + py;
                    if (x >= width || y >= height) continue;
                    const uint32_t idx16 = py * 4 + px;
                    const uint8_t a_code = static_cast<uint8_t>((a_bits >> (idx16 * 3)) & 0x07u);
                    const uint8_t c_code = static_cast<uint8_t>((c_bits >> (idx16 * 2)) & 0x03u);
                    const size_t dst = (static_cast<size_t>(y) * width + x) * 4;
                    out_rgba[dst + 0] = pal[c_code][0];
                    out_rgba[dst + 1] = pal[c_code][1];
                    out_rgba[dst + 2] = pal[c_code][2];
                    out_rgba[dst + 3] = a_pal[a_code];
                }
            }
        }
    }
    return true;
}

} // namespace prezent::media
