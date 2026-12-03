#include "ecosystem/pco_sync.hpp"
#include "importers/formats/ecosystem_importers.hpp"
#include "importers/common/utf8_sanitize.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>
#include <sstream>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
  #define WIN32_LEAN_AND_MEAN
  #include <winsock2.h>
  #include <ws2tcpip.h>
#else
  #include <arpa/inet.h>
  #include <netinet/in.h>
  #include <poll.h>
  #include <sys/socket.h>
  #include <unistd.h>
#endif

namespace prezent::ecosystem {

namespace {

// Self-contained FIPS 180-4 SHA-256 for RFC 7636 PKCE S256 code_challenge
std::array<uint8_t, 32> sha256_bytes(std::string_view input) {
    static constexpr uint32_t kK[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
    };
    auto rotr = [](uint32_t x, uint32_t n) -> uint32_t { return (x >> n) | (x << (32u - n)); };

    uint32_t h[8] = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };

    std::vector<uint8_t> msg(input.begin(), input.end());
    const uint64_t bit_len = static_cast<uint64_t>(msg.size()) * 8ull;
    msg.push_back(0x80u);
    while ((msg.size() % 64) != 56) msg.push_back(0x00u);
    for (int i = 7; i >= 0; --i) {
        msg.push_back(static_cast<uint8_t>((bit_len >> (i * 8)) & 0xFFu));
    }

    for (size_t chunk = 0; chunk < msg.size(); chunk += 64) {
        uint32_t w[64]{};
        for (int i = 0; i < 16; ++i) {
            const size_t o = chunk + static_cast<size_t>(i) * 4;
            w[i] = (static_cast<uint32_t>(msg[o]) << 24) |
                   (static_cast<uint32_t>(msg[o + 1]) << 16) |
                   (static_cast<uint32_t>(msg[o + 2]) << 8) |
                   static_cast<uint32_t>(msg[o + 3]);
        }
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        uint32_t e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const uint32_t ch = (e & f) ^ ((~e) & g);
            const uint32_t temp1 = hh + S1 + ch + kK[i] + w[i];
            const uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t temp2 = S0 + maj;
            hh = g; g = f; f = e; e = d + temp1;
            d = c; c = b; b = a; a = temp1 + temp2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
        h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }

    std::array<uint8_t, 32> out{};
    for (int i = 0; i < 8; ++i) {
        out[i * 4 + 0] = static_cast<uint8_t>((h[i] >> 24) & 0xFFu);
        out[i * 4 + 1] = static_cast<uint8_t>((h[i] >> 16) & 0xFFu);
        out[i * 4 + 2] = static_cast<uint8_t>((h[i] >> 8) & 0xFFu);
        out[i * 4 + 3] = static_cast<uint8_t>(h[i] & 0xFFu);
    }
    return out;
}

std::string base64url_encode(const uint8_t* data, size_t len) {
    static constexpr char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    out.reserve((len * 4 + 2) / 3);
    size_t i = 0;
    while (i + 3 <= len) {
        const uint32_t v = (static_cast<uint32_t>(data[i]) << 16) |
                           (static_cast<uint32_t>(data[i + 1]) << 8) |
                           static_cast<uint32_t>(data[i + 2]);
        out.push_back(kAlphabet[(v >> 18) & 0x3Fu]);
        out.push_back(kAlphabet[(v >> 12) & 0x3Fu]);
        out.push_back(kAlphabet[(v >> 6) & 0x3Fu]);
        out.push_back(kAlphabet[v & 0x3Fu]);
        i += 3;
    }
    if (i < len) {
        const uint32_t v = (static_cast<uint32_t>(data[i]) << 16) |
                           ((i + 1 < len) ? (static_cast<uint32_t>(data[i + 1]) << 8) : 0u);
        out.push_back(kAlphabet[(v >> 18) & 0x3Fu]);
        out.push_back(kAlphabet[(v >> 12) & 0x3Fu]);
        if (i + 1 < len) out.push_back(kAlphabet[(v >> 6) & 0x3Fu]);
    }
    return out;
}

bool constant_time_equal(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    uint8_t diff = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        diff |= static_cast<uint8_t>(a[i] ^ b[i]);
    }
    return diff == 0;
}

std::string url_encode(std::string_view in) {
    std::string out;
    out.reserve(in.size() * 2);
    for (unsigned char c : in) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            char hex[4];
            std::snprintf(hex, sizeof(hex), "%%%02X", c);
            out.append(hex);
        }
    }
    return out;
}

std::string url_decode(std::string_view in) {
    std::string out;
    out.reserve(in.size());
    auto hex_val = [](char ch) -> int {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return 10 + (ch - 'a');
        if (ch >= 'A' && ch <= 'F') return 10 + (ch - 'A');
        return -1;
    };
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '+') {
            out.push_back(' ');
        } else if (in[i] == '%' && i + 2 < in.size()) {
            const int hi = hex_val(in[i + 1]);
            const int lo = hex_val(in[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
            out.push_back(in[i]);
        } else {
            out.push_back(in[i]);
        }
    }
    return out;
}

std::string extract_query_param(std::string_view query, std::string_view key) {
    size_t pos = 0;
    while (pos < query.size()) {
        size_t amp = query.find('&', pos);
        if (amp == std::string_view::npos) amp = query.size();
        const std::string_view part = query.substr(pos, amp - pos);
        const size_t eq = part.find('=');
        if (eq != std::string_view::npos && part.substr(0, eq) == key) {
            return url_decode(part.substr(eq + 1));
        }
        pos = amp + 1;
    }
    return {};
}

std::string parse_json_str(std::string_view s, size_t& pos) {
    while (pos < s.size() && s[pos] != '"') ++pos;
    if (pos >= s.size()) return {};
    ++pos;
    std::string out;
    while (pos < s.size()) {
        const char c = s[pos++];
        if (c == '\\' && pos < s.size()) {
            const char e = s[pos++];
            if (e == 'n') out.push_back('\n');
            else if (e == 't') out.push_back('\t');
            else if (e == 'r') {}
            else out.push_back(e);
        } else if (c == '"') {
            return out;
        } else {
            out.push_back(c);
        }
    }
    return out;
}

std::string find_str_or_num_field(std::string_view obj, std::string_view key) {
    const std::string needle = "\"" + std::string(key) + "\"";
    size_t p = obj.find(needle);
    if (p == std::string_view::npos) return {};
    p = obj.find(':', p + needle.size());
    if (p == std::string_view::npos) return {};
    ++p;
    while (p < obj.size() && std::isspace(static_cast<unsigned char>(obj[p]))) ++p;
    if (p >= obj.size()) return {};
    if (obj[p] == '"') return parse_json_str(obj, p);
    if (std::isdigit(static_cast<unsigned char>(obj[p]))) {
        size_t e = p;
        while (e < obj.size() && std::isdigit(static_cast<unsigned char>(obj[e]))) ++e;
        return std::string(obj.substr(p, e - p));
    }
    return {};
}

std::string find_rel_id(std::string_view obj, std::string_view rel_name) {
    const std::string needle = "\"" + std::string(rel_name) + "\"";
    const size_t p = obj.find(needle);
    if (p == std::string_view::npos) return {};
    const size_t id_pos = obj.find("\"id\"", p);
    if (id_pos == std::string_view::npos || id_pos - p > 180) return {};
    return find_str_or_num_field(obj.substr(id_pos, std::min<size_t>(100, obj.size() - id_pos)), "id");
}

std::vector<std::string_view> extract_array_objects(std::string_view json, std::string_view key) {
    std::vector<std::string_view> objs;
    const std::string needle = "\"" + std::string(key) + "\"";
    const size_t kp = json.find(needle);
    if (kp == std::string_view::npos) return objs;
    const size_t arr = json.find('[', kp + needle.size());
    if (arr == std::string_view::npos) return objs;

    int arr_depth = 0;
    int obj_depth = 0;
    bool in_str = false;
    bool esc = false;
    size_t start = 0;
    for (size_t i = arr; i < json.size(); ++i) {
        const char c = json[i];
        if (in_str) {
            if (esc) esc = false;
            else if (c == '\\') esc = true;
            else if (c == '"') in_str = false;
            continue;
        }
        if (c == '"') { in_str = true; continue; }
        if (c == '[') { ++arr_depth; continue; }
        if (c == ']') { if (--arr_depth == 0) break; continue; }
        if (c == '{') {
            if (arr_depth == 1 && obj_depth == 0) start = i;
            ++obj_depth;
        } else if (c == '}') {
            --obj_depth;
            if (arr_depth == 1 && obj_depth == 0) {
                objs.push_back(json.substr(start, i - start + 1));
            }
        }
    }
    return objs;
}

constexpr int32_t kMaxPlanItems = 500;

} // namespace

PcoPkceBundle generate_pco_pkce() {
    std::random_device rd;
    uint8_t ver_bytes[32]{};
    uint8_t st_bytes[24]{};
    for (auto& b : ver_bytes) b = static_cast<uint8_t>(rd() & 0xFFu);
    for (auto& b : st_bytes) b = static_cast<uint8_t>(rd() & 0xFFu);

    PcoPkceBundle out;
    out.code_verifier = base64url_encode(ver_bytes, sizeof(ver_bytes));
    const auto digest = sha256_bytes(out.code_verifier);
    out.code_challenge = base64url_encode(digest.data(), digest.size());
    out.state = base64url_encode(st_bytes, sizeof(st_bytes));
    return out;
}

std::string build_pco_oauth_authorize_url(
    std::string_view client_id,
    std::string_view redirect_uri,
    std::string_view code_challenge,
    std::string_view state) {
    std::ostringstream oss;
    oss << "https://api.planningcenteronline.com/oauth/authorize"
        << "?client_id=" << url_encode(client_id)
        << "&redirect_uri=" << url_encode(redirect_uri)
        << "&response_type=code"
        << "&scope=services"
        << "&code_challenge=" << url_encode(code_challenge)
        << "&code_challenge_method=S256"
        << "&state=" << url_encode(state);
    return oss.str();
}

std::vector<PcoServiceTypeRecord> parse_pco_service_types_json(std::string_view json) {
    std::vector<PcoServiceTypeRecord> out;
    for (const auto obj : extract_array_objects(json, "data")) {
        if (out.size() >= 128) break;
        PcoServiceTypeRecord rec;
        rec.id = find_str_or_num_field(obj, "id");
        rec.name = find_str_or_num_field(obj, "name");
        importers::sanitize_utf8(rec.name);
        if (!rec.id.empty() && !rec.name.empty()) {
            out.push_back(std::move(rec));
        }
    }
    return out;
}

std::vector<PcoPlanSummaryRecord> parse_pco_plans_json(std::string_view service_type_id, std::string_view json) {
    std::vector<PcoPlanSummaryRecord> out;
    for (const auto obj : extract_array_objects(json, "data")) {
        if (out.size() >= 128) break;
        PcoPlanSummaryRecord rec;
        rec.id = find_str_or_num_field(obj, "id");
        rec.service_type_id = std::string(service_type_id);
        rec.title = find_str_or_num_field(obj, "title");
        rec.dates = find_str_or_num_field(obj, "dates");
        rec.sort_date = find_str_or_num_field(obj, "sort_date");
        if (rec.title.empty()) rec.title = rec.dates.empty() ? ("Plan #" + rec.id) : rec.dates;
        importers::sanitize_utf8(rec.title);
        importers::sanitize_utf8(rec.dates);
        if (!rec.id.empty()) {
            out.push_back(std::move(rec));
        }
    }
    return out;
}

PcoSyncReport import_pco_plan_json(
    db::ImportSink& db,
    const std::string& schedule_id,
    std::string_view pco_json) {
    PcoSyncReport rep;
    if (pco_json.empty() || pco_json.find('{') == std::string_view::npos) {
        rep.message = "Invalid or empty Planning Center JSON payload.";
        return rep;
    }

    rep.plan_title = find_str_or_num_field(pco_json, "plan_title");
    importers::sanitize_utf8(rep.plan_title);
    if (rep.plan_title.empty()) rep.plan_title = "Planning Center Plan";

    struct PcoSong {
        std::string title;
        std::string author;
        std::string copyright;
        std::string ccli;
    };
    std::unordered_map<std::string, PcoSong> songs;
    std::unordered_map<std::string, std::string> arrangement_lyrics;

    for (const auto inc : extract_array_objects(pco_json, "included")) {
        const std::string type = find_str_or_num_field(inc, "type");
        const std::string id = find_str_or_num_field(inc, "id");
        if (id.empty()) continue;

        if (type == "Song") {
            PcoSong s;
            s.title = find_str_or_num_field(inc, "title");
            s.author = find_str_or_num_field(inc, "author");
            s.copyright = find_str_or_num_field(inc, "copyright");
            s.ccli = find_str_or_num_field(inc, "ccli_number");
            songs[id] = std::move(s);
        } else if (type == "Arrangement") {
            std::string lyrics = find_str_or_num_field(inc, "lyrics");
            if (lyrics.empty()) lyrics = find_str_or_num_field(inc, "chord_chart");
            arrangement_lyrics[id] = std::move(lyrics);
        }
    }

    int32_t reused_songs = 0;
    const auto items = extract_array_objects(pco_json, "data");
    for (const auto item : items) {
        if (rep.items_imported >= kMaxPlanItems) break;
        const std::string item_type = find_str_or_num_field(item, "item_type");
        if (item_type == "header") continue;

        const std::string title = find_str_or_num_field(item, "title");
        const std::string desc = find_str_or_num_field(item, "description");
        const std::string song_id = find_rel_id(item, "song");
        const std::string arr_id = find_rel_id(item, "arrangement");

        std::string final_title = title;
        std::string author;
        std::string copyright;
        std::string ccli;
        std::vector<db::SlideInput> slides;

        if (auto sit = songs.find(song_id); sit != songs.end()) {
            if (final_title.empty()) final_title = sit->second.title;
            author = sit->second.author;
            copyright = sit->second.copyright;
            ccli = sit->second.ccli;
        }
        if (auto ait = arrangement_lyrics.find(arr_id); ait != arrangement_lyrics.end() && !ait->second.empty()) {
            if (auto parsed = importers::parse_chordpro(ait->second, final_title)) {
                slides = std::move(parsed->slides);
            }
        }
        if (slides.empty()) {
            slides.push_back(db::SlideInput{
                item_type == "song" ? "Verse 1" : "Slide 1",
                item_type == "song" ? "#4F46E5" : "#0284C7",
                desc.empty() ? final_title : desc,
                "Synced from Planning Center Services",
                ""
            });
        }

        if (final_title.empty()) continue;
        importers::sanitize_utf8(final_title);
        importers::sanitize_utf8(author);
        importers::sanitize_utf8(copyright);
        importers::sanitize_utf8(ccli);
        importers::sanitize_slides_utf8(slides);

        // Deduplicate against existing library songs by CCLI # before creating a new library row!
        std::optional<std::string> resolved_id;
        if (!ccli.empty()) {
            resolved_id = db.find_item_id_by_ccli(ccli);
            if (resolved_id) ++reused_songs;
        }
        if (!resolved_id) {
            resolved_id = db.import_song_item("Planning Center Services", final_title, author, copyright, ccli, "pco", slides);
        }
        if (resolved_id) {
            if (!schedule_id.empty()) {
                db.add_item_to_schedule(schedule_id, *resolved_id, -1);
            }
            rep.items_imported += 1;
            if (!song_id.empty() || item_type == "song") rep.songs_imported += 1;
        }
    }

    rep.ok = rep.items_imported > 0;
    if (rep.ok) {
        rep.message = "Synced " + std::to_string(rep.items_imported) + " Planning Center plan item(s) (" +
            std::to_string(rep.songs_imported) + " song(s)";
        if (reused_songs > 0) {
            rep.message += ", " + std::to_string(reused_songs) + " matched by CCLI #";
        }
        rep.message += ").";
    } else {
        rep.message = "No Planning Center plan items found in JSON payload.";
    }
    return rep;
}

// ---- Loopback OAuth2 Callback Listener (127.0.0.1:<ephemeral>) ----

PcoOAuthListener::~PcoOAuthListener() {
    stop();
}

bool PcoOAuthListener::start(const std::string& expected_state, uint16_t& out_bound_port) {
    stop();
    if (expected_state.empty()) return false;

#ifdef _WIN32
    static const bool wsa_ok = []() {
        WSADATA wsa{};
        return WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
    }();
    if (!wsa_ok) return false;
    SOCKET fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd == INVALID_SOCKET) return false;
    BOOL reuse = TRUE;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));
#else
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return false;
    int reuse = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
#endif

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(0); // OS chooses an ephemeral free loopback port

    if (bind(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0 || listen(fd, 4) != 0) {
#ifdef _WIN32
        closesocket(fd);
#else
        close(fd);
#endif
        return false;
    }

    sockaddr_in bound{};
#ifdef _WIN32
    int blen = sizeof(bound);
#else
    socklen_t blen = sizeof(bound);
#endif
    if (getsockname(fd, reinterpret_cast<sockaddr*>(&bound), &blen) != 0) {
#ifdef _WIN32
        closesocket(fd);
#else
        close(fd);
#endif
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(mu_);
        listen_fd_ = static_cast<intptr_t>(fd);
        port_ = ntohs(bound.sin_port);
        expected_state_ = expected_state;
        captured_code_.clear();
        code_ready_ = false;
        out_bound_port = port_;
    }

    running_.store(true, std::memory_order_release);
    worker_ = std::thread([this]() { serve_loop(); });
    return true;
}

void PcoOAuthListener::stop() {
    running_.store(false, std::memory_order_release);
    intptr_t fd = -1;
    {
        std::lock_guard<std::mutex> lock(mu_);
        fd = listen_fd_;
        listen_fd_ = -1;
        port_ = 0;
    }
    if (fd != -1) {
#ifdef _WIN32
        closesocket(static_cast<SOCKET>(fd));
#else
        shutdown(static_cast<int>(fd), SHUT_RDWR);
        close(static_cast<int>(fd));
#endif
    }
    if (worker_.joinable()) {
        worker_.join();
    }
}

bool PcoOAuthListener::poll_code(std::string& out_code) const {
    std::lock_guard<std::mutex> lock(mu_);
    if (!code_ready_) return false;
    out_code = captured_code_;
    return true;
}

uint16_t PcoOAuthListener::bound_port() const {
    std::lock_guard<std::mutex> lock(mu_);
    return port_;
}

void PcoOAuthListener::serve_loop() {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(5);
    while (running_.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline) {
        intptr_t lfd = -1;
        {
            std::lock_guard<std::mutex> lock(mu_);
            lfd = listen_fd_;
        }
        if (lfd == -1) break;

#ifdef _WIN32
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(static_cast<SOCKET>(lfd), &rfds);
        timeval tv{0, 120000};
        if (select(0, &rfds, nullptr, nullptr, &tv) <= 0) continue;
        SOCKET cfd = accept(static_cast<SOCKET>(lfd), nullptr, nullptr);
        if (cfd == INVALID_SOCKET) continue;
#else
        pollfd pfd{};
        pfd.fd = static_cast<int>(lfd);
        pfd.events = POLLIN;
        if (poll(&pfd, 1, 120) <= 0) continue;
        int cfd = accept(static_cast<int>(lfd), nullptr, nullptr);
        if (cfd < 0) continue;
#endif

        char req_buf[4096]{};
#ifdef _WIN32
        const int r = recv(cfd, req_buf, sizeof(req_buf) - 1, 0);
#else
        const ssize_t r = recv(cfd, req_buf, sizeof(req_buf) - 1, 0);
#endif
        bool accepted = false;
        if (r > 0) {
            const std::string_view req(req_buf, static_cast<size_t>(r));
            const size_t sp1 = req.find(' ');
            const size_t sp2 = sp1 != std::string_view::npos ? req.find(' ', sp1 + 1) : std::string_view::npos;
            if (sp1 != std::string_view::npos && sp2 != std::string_view::npos) {
                const std::string_view target = req.substr(sp1 + 1, sp2 - sp1 - 1);
                const size_t q = target.find('?');
                const std::string_view path = (q == std::string_view::npos) ? target : target.substr(0, q);
                const std::string_view query = (q == std::string_view::npos) ? std::string_view{} : target.substr(q + 1);
                if (path == "/pco/callback") {
                    const std::string code = extract_query_param(query, "code");
                    const std::string state = extract_query_param(query, "state");
                    std::lock_guard<std::mutex> lock(mu_);
                    if (!code.empty() && constant_time_equal(state, expected_state_)) {
                        captured_code_ = code;
                        code_ready_ = true;
                        accepted = true;
                    }
                }
            }
        }

        const std::string html = accepted
            ? "<!doctype html><html><body style='background:#0B0D12;color:#F8FAFC;font-family:-apple-system,Segoe UI,sans-serif;display:flex;align-items:center;justify-content:center;height:100vh;margin:0'><div style='text-align:center;padding:28px 36px;background:#121620;border:1px solid #22D3EE;border-radius:14px'><h2 style='margin:0 0 8px;color:#22D3EE'>Planning Center Connected</h2><p style='margin:0;color:#94A3B8'>Authorization received by Prezent. You can close this browser tab.</p></div></body></html>"
            : "<!doctype html><html><body style='background:#0B0D12;color:#F8FAFC;font-family:-apple-system,Segoe UI,sans-serif;display:flex;align-items:center;justify-content:center;height:100vh;margin:0'><div style='text-align:center;padding:28px 36px;background:#121620;border:1px solid #EF4444;border-radius:14px'><h2 style='margin:0 0 8px;color:#EF4444'>Authorization Not Matched</h2><p style='margin:0;color:#94A3B8'>Invalid or mismatched OAuth callback state. Please retry from Prezent Settings.</p></div></body></html>";

        const std::string resp =
            std::string(accepted ? "HTTP/1.1 200 OK\r\n" : "HTTP/1.1 400 Bad Request\r\n") +
            "Content-Type: text/html; charset=utf-8\r\n"
            "Connection: close\r\n"
            "Content-Length: " + std::to_string(html.size()) + "\r\n\r\n" + html;

#ifdef _WIN32
        (void)send(cfd, resp.data(), static_cast<int>(resp.size()), 0);
        closesocket(cfd);
#else
        (void)send(cfd, resp.data(), resp.size(), 0);
        close(cfd);
#endif
        if (accepted) {
            running_.store(false, std::memory_order_release);
            break;
        }
    }
}

} // namespace prezent::ecosystem
