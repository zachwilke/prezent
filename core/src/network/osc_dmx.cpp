#include "network/osc_dmx.hpp"

#include <cmath>
#include <cstring>
#include <string>

#ifdef _WIN32
  #define WIN32_LEAN_AND_MEAN
  #include <winsock2.h>
  #include <ws2tcpip.h>
#else
  #include <arpa/inet.h>
  #include <fcntl.h>
  #include <netinet/in.h>
  #include <sys/socket.h>
  #include <unistd.h>
#endif

namespace prezent::network {

namespace {

constexpr size_t kMaxOscAddressBytes = 4096;
constexpr size_t kMaxUdpPayloadBytes = 65507;

bool valid_osc_address(std::string_view address) {
    return !address.empty() && address.front() == '/' && address.size() <= kMaxOscAddressBytes &&
           address.find('\0') == std::string_view::npos;
}

void append_osc_padded_string(std::vector<uint8_t>& out, std::string_view s) {
    out.insert(out.end(), s.begin(), s.end());
    out.push_back(0); // Mandatory null terminator
    while ((out.size() % 4) != 0) out.push_back(0);
}

#ifdef _WIN32
// Winsock must be initialised before any other Winsock call (inet_pton included), and every
// successful WSAStartup is owed one WSACleanup.
struct WinsockSession {
    WinsockSession() {
        WSADATA wsa{};
        ok = WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
    }
    ~WinsockSession() {
        if (ok) WSACleanup();
    }
    bool ok = false;
};
#endif

void append_be32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
}

} // namespace

std::vector<uint8_t> encode_osc_packet(std::string_view address, int32_t int_arg) {
    if (!valid_osc_address(address)) return {};
    std::vector<uint8_t> pkt;
    pkt.reserve(address.size() + 16);
    append_osc_padded_string(pkt, address);
    append_osc_padded_string(pkt, ",i");
    append_be32(pkt, static_cast<uint32_t>(int_arg));
    return pkt;
}

std::vector<uint8_t> encode_osc_packet(std::string_view address, float float_arg) {
    if (!valid_osc_address(address) || !std::isfinite(float_arg)) return {};
    std::vector<uint8_t> pkt;
    pkt.reserve(address.size() + 16);
    append_osc_padded_string(pkt, address);
    append_osc_padded_string(pkt, ",f");
    uint32_t bits = 0;
    std::memcpy(&bits, &float_arg, sizeof(bits));
    append_be32(pkt, bits);
    return pkt;
}

std::vector<uint8_t> encode_osc_packet(std::string_view address, std::string_view str_arg) {
    if (!valid_osc_address(address) || str_arg.find('\0') != std::string_view::npos) return {};
    if (address.size() + str_arg.size() + 16 > kMaxUdpPayloadBytes) return {};
    std::vector<uint8_t> pkt;
    pkt.reserve(address.size() + str_arg.size() + 16);
    append_osc_padded_string(pkt, address);
    append_osc_padded_string(pkt, ",s");
    append_osc_padded_string(pkt, str_arg);
    return pkt;
}

std::vector<uint8_t> encode_artnet_dmx_packet(
    uint16_t universe,
    uint8_t sequence,
    const std::array<uint8_t, 512>& dmx_channels) {
    std::vector<uint8_t> pkt;
    pkt.reserve(18 + 512);
    // "Art-Net\0" (8 bytes)
    static constexpr char kHeader[8] = {'A', 'r', 't', '-', 'N', 'e', 't', '\0'};
    pkt.insert(pkt.end(), kHeader, kHeader + 8);
    // OpDmx = 0x5000 (little-endian)
    pkt.push_back(0x00);
    pkt.push_back(0x50);
    // ProtVerHi = 0, ProtVerLo = 14 (Art-Net 4)
    pkt.push_back(0x00);
    pkt.push_back(14);
    // Sequence, Physical
    pkt.push_back(sequence);
    pkt.push_back(0x00);
    // SubUni (low byte), Net (high 7 bits) — little-endian universe
    pkt.push_back(static_cast<uint8_t>(universe & 0xFFu));
    pkt.push_back(static_cast<uint8_t>((universe >> 8) & 0x7Fu));
    // DMX length = 512 (big-endian: 0x02, 0x00)
    pkt.push_back(0x02);
    pkt.push_back(0x00);
    // 512 channel values
    pkt.insert(pkt.end(), dmx_channels.begin(), dmx_channels.end());
    return pkt;
}

bool send_udp_datagram(std::string_view ipv4_host, uint16_t port, const std::vector<uint8_t>& packet) {
    if (ipv4_host.empty() || port == 0 || packet.empty() || packet.size() > kMaxUdpPayloadBytes) return false;

#ifdef _WIN32
    const WinsockSession winsock;
    if (!winsock.ok) return false;
#endif
    std::string host(ipv4_host);
    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(port);
    if (inet_pton(AF_INET, host.c_str(), &dst.sin_addr) != 1) return false;

#ifdef _WIN32
    SOCKET fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd == INVALID_SOCKET) return false;
    const BOOL bcast = TRUE;
    setsockopt(fd, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&bcast), sizeof(bcast));
    u_long nonblock = 1;
    ioctlsocket(fd, FIONBIO, &nonblock);
    const int sent = sendto(fd, reinterpret_cast<const char*>(packet.data()), static_cast<int>(packet.size()), 0,
                            reinterpret_cast<const sockaddr*>(&dst), sizeof(dst));
    closesocket(fd);
    return sent == static_cast<int>(packet.size());
#else
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return false;
    const int fl = fcntl(fd, F_GETFL, 0);
    if (fl >= 0) (void)fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    const int fdf = fcntl(fd, F_GETFD, 0);
    if (fdf >= 0) (void)fcntl(fd, F_SETFD, fdf | FD_CLOEXEC);
    const int bcast = 1;
    setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &bcast, sizeof(bcast));
    const ssize_t sent = sendto(fd, packet.data(), packet.size(), 0,
                                reinterpret_cast<const sockaddr*>(&dst), sizeof(dst));
    close(fd);
    return sent == static_cast<ssize_t>(packet.size());
#endif
}

} // namespace prezent::network
