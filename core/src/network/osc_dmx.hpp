#pragma once

#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

namespace prezent::network {

// Pure C++20 OSC 1.0 UDP binary packet encoder & sender (lighting / audio consoles: X32, Wing, GrandMA, QLab, Lightkey).
std::vector<uint8_t> encode_osc_packet(std::string_view address, int32_t int_arg);
std::vector<uint8_t> encode_osc_packet(std::string_view address, float float_arg);
std::vector<uint8_t> encode_osc_packet(std::string_view address, std::string_view str_arg);

// Pure C++20 Art-Net 4 DMX512 (OpDmx 0x5000) UDP binary packet encoder & sender (default port 6454).
std::vector<uint8_t> encode_artnet_dmx_packet(
    uint16_t universe,
    uint8_t sequence,
    const std::array<uint8_t, 512>& dmx_channels);

bool send_udp_datagram(std::string_view ipv4_host, uint16_t port, const std::vector<uint8_t>& packet);

} // namespace prezent::network
