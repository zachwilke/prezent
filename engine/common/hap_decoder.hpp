#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace prezent::media {

enum class HapTextureFormat : uint8_t {
    Unknown = 0,
    Dxt1Rgb = 0x0B,       // HAP (BC1, 8 bytes per 4x4 block)
    Dxt5Rgba = 0x0E,      // HAP Alpha (BC3, 16 bytes per 4x4 block — full alpha channel!)
    Dxt5YCoCg = 0x0F      // HAP Q (BC3 YCoCg)
};

struct HapDecodedFrame {
    HapTextureFormat format = HapTextureFormat::Unknown;
    bool was_snappy_compressed = false;
    // Raw DXT1/DXT5 blocks ready for direct GPU BC1/BC3 texture upload (zero CPU pixel conversion!)
    std::vector<uint8_t> dxt_blocks;
};

// Pure C++20 zero-dependency Snappy decompressor + HAP / HAP Alpha / HAP Q frame unpacker.
//
// Both take untrusted bytes straight from a media file. On failure they return false and leave the
// output empty (no partial data, no format). snappy_decompress stops as soon as the stream would
// produce more than the length its own header declares (capped at 256 MiB) and rejects headers
// that declare more than the input could expand to.
//
// hap_unpack_frame handles uncompressed (0xA_) and single-chunk Snappy (0xB_) frames only.
// Multi-chunk "complex" frames (0xC_, written by encoders asked for several chunks per frame) are
// rejected with false; callers must treat that as "cannot play this file", not as a blank frame.
bool snappy_decompress(std::span<const uint8_t> compressed, std::vector<uint8_t>& out_uncompressed);
bool hap_unpack_frame(std::span<const uint8_t> hap_packet, HapDecodedFrame& out_frame);

// Optional CPU BC3/DXT5 -> RGBA8 software fallback (useful for unit tests & non-BC preview paths)
bool hap_dxt5_to_rgba8(
    std::span<const uint8_t> dxt5_blocks,
    uint32_t width,
    uint32_t height,
    std::vector<uint8_t>& out_rgba);

} // namespace prezent::media
