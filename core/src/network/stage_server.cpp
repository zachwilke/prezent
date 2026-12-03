#include "network/stage_server.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
  #define WIN32_LEAN_AND_MEAN
  #include <winsock2.h>
  #include <ws2tcpip.h>
  using SocketHandle = SOCKET;
  static constexpr SocketHandle kInvalidSocket = INVALID_SOCKET;
  static void close_socket(SocketHandle s) { closesocket(s); }
  using PollFd = WSAPOLLFD;
  static constexpr short kPollRead = POLLRDNORM;
  static constexpr short kPollWrite = POLLWRNORM;
  static int poll_sockets(PollFd* fds, size_t count, int timeout_ms) { return WSAPoll(fds, static_cast<ULONG>(count), timeout_ms); }
  static bool set_nonblocking_and_cloexec(SocketHandle s) {
      u_long on = 1;
      return ioctlsocket(s, FIONBIO, &on) == 0;
  }
  static void set_tcp_nodelay(SocketHandle s) {
      const BOOL on = TRUE;
      setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof(on));
  }
  static bool accept_transient_abort() {
      const int e = WSAGetLastError();
      return e == WSAECONNRESET;
  }
  static bool accept_fd_exhausted() {
      return WSAGetLastError() == WSAEMFILE;
  }
  // Winsock is started once and kept for the life of the process: a WSAStartup per start() with
  // no matching WSACleanup leaked a reference on every restart and on every failed bind.
  static bool winsock_ready() {
      static const bool ok = [] { WSADATA wsa{}; return WSAStartup(MAKEWORD(2, 2), &wsa) == 0; }();
      return ok;
  }
#else
  #include <arpa/inet.h>
  #include <fcntl.h>
  #include <netinet/in.h>
  #include <netinet/tcp.h>
  #include <poll.h>
  #include <sys/socket.h>
  #include <unistd.h>
  using SocketHandle = int;
  static constexpr SocketHandle kInvalidSocket = -1;
  static void close_socket(SocketHandle s) { close(s); }
  using PollFd = pollfd;
  static constexpr short kPollRead = POLLIN;
  static constexpr short kPollWrite = POLLOUT;
  static int poll_sockets(PollFd* fds, size_t count, int timeout_ms) { return poll(fds, static_cast<nfds_t>(count), timeout_ms); }
  static bool set_nonblocking_and_cloexec(SocketHandle s) {
      const int fl = fcntl(s, F_GETFL, 0);
      if (fl < 0 || fcntl(s, F_SETFL, fl | O_NONBLOCK) < 0) return false;
      const int fd_fl = fcntl(s, F_GETFD, 0);
      if (fd_fl >= 0) (void)fcntl(s, F_SETFD, fd_fl | FD_CLOEXEC);
      return true;
  }
  static void set_tcp_nodelay(SocketHandle s) {
      const int on = 1;
      setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
  }
  static bool accept_transient_abort() {
      return errno == ECONNABORTED || errno == ECONNRESET;
  }
  static bool accept_fd_exhausted() {
      return errno == EMFILE || errno == ENFILE;
  }
#endif

namespace prezent::network {

namespace {

constexpr const char* kStageHtml = R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8" />
<meta name="viewport" content="width=device-width,initial-scale=1" />
<title>Prezent Stage Display</title>
<style>
  :root { --bg:#080a0f; --panel:#121620; --border:#252c3d; --cyan:#22d3ee; --amber:#f59e0b; --live:#ef4444; --text:#f8fafc; --muted:#94a3b8; }
  * { box-sizing:border-box; margin:0; padding:0; }
  body { background:var(--bg); color:var(--text); font-family:-apple-system,BlinkMacSystemFont,'Segoe UI',Inter,sans-serif; height:100vh; display:grid; grid-template-rows:64px 1fr 110px; gap:12px; padding:14px; }
  header { display:flex; align-items:center; justify-content:space-between; background:var(--panel); border:1px solid var(--border); border-radius:10px; padding:0 18px; }
  .brand { font-weight:700; letter-spacing:-0.02em; color:var(--cyan); font-size:18px; }
  .metrics { display:flex; gap:28px; font-variant-numeric:tabular-nums; font-family:ui-monospace,SFMono-Regular,Consolas,monospace; }
  .timer { font-size:32px; font-weight:700; color:var(--amber); }
  .timer.overrun { color:var(--live); }
  .clock { font-size:28px; color:var(--text); opacity:0.9; }
  main { display:grid; grid-template-columns:1.35fr 1fr; gap:12px; min-height:0; }
  .card { background:var(--panel); border:1px solid var(--border); border-radius:12px; padding:20px; display:flex; flex-direction:column; overflow:hidden; }
  .card.current { border-color:var(--live); border-width:2px; }
  .label { font-size:12px; font-weight:700; letter-spacing:0.08em; text-transform:uppercase; color:var(--muted); margin-bottom:14px; }
  .slide { font-size:clamp(26px,3.6vw,54px); font-weight:600; line-height:1.28; white-space:pre-wrap; flex:1; display:flex; align-items:center; }
  .next-slide { font-size:clamp(20px,2.4vw,36px); color:#cbd5e1; line-height:1.35; white-space:pre-wrap; }
  footer { display:grid; grid-template-columns:1fr 1fr; gap:12px; }
  .note-box { background:var(--panel); border:1px solid var(--border); border-radius:10px; padding:12px 16px; }
  .alert-box { background:#1f1612; border:1px solid var(--amber); border-radius:10px; padding:12px 16px; }
  .msg { font-size:20px; font-weight:600; color:var(--amber); margin-top:4px; }
  #offline { display:none; position:fixed; top:0; left:0; right:0; z-index:10; background:var(--live); color:#fff; font-size:22px; font-weight:700; letter-spacing:0.04em; text-align:center; padding:12px; }
</style>
</head>
<body>
  <div id="offline"></div>
  <header>
    <div class="brand">PREZENT • STAGE DISPLAY</div>
    <div class="metrics">
      <div id="timer" class="timer">00:00</div>
      <div id="clock" class="clock">--:--</div>
    </div>
  </header>
  <main>
    <section class="card current">
      <div id="curLabel" class="label">CURRENT SLIDE</div>
      <div id="curSlide" class="slide">Waiting for live slide...</div>
    </section>
    <section class="card">
      <div id="nextLabel" class="label">NEXT SLIDE</div>
      <div id="nextSlide" class="next-slide">—</div>
    </section>
  </main>
  <footer>
    <div class="note-box">
      <div class="label" style="margin-bottom:4px;">SLIDE NOTES / CHORDS</div>
      <div id="notes" style="font-size:16px;color:#e2e8f0;">—</div>
    </div>
    <div class="alert-box">
      <div class="label" style="margin-bottom:4px;color:var(--amber);">STAGE MESSAGE</div>
      <div id="stageMsg" class="msg">—</div>
    </div>
  </footer>
<script>
// A dead server or dropped Wi-Fi must be obvious: stale lyrics look exactly like live ones.
// Use performance.now() so NTP / wall-clock jumps never falsely trigger or suppress the alert.
let lastOk = performance.now();
async function poll() {
  const ctl = new AbortController();
  const timer = setTimeout(() => ctl.abort(), 2000);
  try {
    const r = await fetch('/api/stage/state', { cache: 'no-store', signal: ctl.signal });
    if (!r.ok) throw new Error('HTTP ' + r.status);
    const s = await r.json();
    document.getElementById('curLabel').textContent = 'CURRENT' + (s.current_group ? ' • ' + s.current_group : '');
    document.getElementById('curSlide').textContent = s.current_slide || '(Clear)';
    document.getElementById('nextLabel').textContent = 'NEXT' + (s.next_group ? ' • ' + s.next_group : '');
    document.getElementById('nextSlide').textContent = s.next_slide || '—';
    document.getElementById('notes').textContent = s.notes || '—';
    document.getElementById('stageMsg').textContent = s.stage_message || '—';
    document.getElementById('clock').textContent = s.clock || '--:--';
    const tEl = document.getElementById('timer');
    tEl.textContent = s.timer || '00:00';
    tEl.className = s.timer_overrun ? 'timer overrun' : 'timer';
    lastOk = performance.now();
  } catch (e) {}
  clearTimeout(timer);
  const stale = Math.max(0, Math.round((performance.now() - lastOk) / 1000));
  const off = document.getElementById('offline');
  off.textContent = 'CONNECTION LOST • NOT LIVE • LAST UPDATE ' + stale + 's AGO';
  off.style.display = stale >= 2 ? 'block' : 'none';
  setTimeout(poll, 250);
}
poll();
</script>
</body>
</html>
)HTML";

constexpr const char* kRemoteHtml = R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8" />
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1" />
<title>Prezent Remote Control</title>
<style>
  :root { --bg:#0b0d12; --panel:#121620; --elev:#1a202e; --border:#252c3d; --cyan:#22d3ee; --coral:#fb923c; --live:#ef4444; --text:#f8fafc; --muted:#94a3b8; }
  * { box-sizing:border-box; margin:0; padding:0; }
  body { background:var(--bg); color:var(--text); font-family:-apple-system,BlinkMacSystemFont,'Segoe UI',Inter,sans-serif; padding:16px; max-width:640px; margin:0 auto; }
  h1 { font-size:18px; color:var(--cyan); margin-bottom:12px; display:flex; justify-content:space-between; align-items:center; }
  .live-card { background:var(--panel); border:2px solid var(--live); border-radius:12px; padding:16px; min-height:110px; margin-bottom:14px; white-space:pre-wrap; font-size:18px; font-weight:600; }
  .nav { display:grid; grid-template-columns:1fr 1fr; gap:10px; margin-bottom:14px; }
  button { background:var(--elev); color:var(--text); border:1px solid var(--border); border-radius:10px; padding:14px 12px; font-size:15px; font-weight:600; cursor:pointer; }
  button:active { opacity:0.75; }
  button.primary { background:var(--cyan); color:#080a0f; border:none; }
  button.danger { background:var(--live); color:#fff; border:none; }
  .grid { display:grid; grid-template-columns:repeat(2,1fr); gap:8px; margin-bottom:16px; }
  .section { font-size:11px; text-transform:uppercase; letter-spacing:0.08em; color:var(--muted); margin:12px 0 8px; font-weight:700; }
  #banner { display:none; background:var(--live); color:#fff; border-radius:10px; padding:12px; margin-bottom:12px; font-size:14px; font-weight:700; text-align:center; }
</style>
</head>
<body>
  <h1><span>PREZENT • REMOTE</span><a href="/stage" style="color:var(--coral);font-size:12px;text-decoration:none;">Stage View →</a></h1>
  <div id="banner"></div>
  <div id="liveText" class="live-card">Loading live status...</div>
  <div class="nav">
    <button onclick="post('/v1/slide/previous')">← Previous</button>
    <button class="primary" onclick="post('/v1/slide/next')">Next Slide →</button>
  </div>
  <div class="section">Quick Clear</div>
  <div class="grid">
    <button class="danger" onclick="post('/v1/clear/all')">Clear All</button>
    <button onclick="post('/v1/clear/slide')">Clear Slide</button>
    <button onclick="post('/v1/clear/media')">Clear Media</button>
    <button onclick="post('/v1/clear/messages')">Clear Alert</button>
  </div>
  <div class="section">Macros</div>
  <div id="macros" class="grid"></div>
<script>
// The access code arrives in this page's own URL (/remote?token=...), is stored in sessionStorage,
// scrubbed from the address bar, and sent via X-Prezent-Token header on API calls.
const urlParams = new URLSearchParams(location.search);
let token = urlParams.get('token') || '';
try {
  if (token) sessionStorage.setItem('prezentToken', token);
  else token = sessionStorage.getItem('prezentToken') || '';
} catch (e) {}
if (urlParams.has('token') && typeof history !== 'undefined' && history.replaceState) {
  try { history.replaceState(null, '', '/remote'); } catch (e) {}
}
const LOST = 'CONNECTION LOST • retrying…';
const DENIED = token
  ? 'ACCESS CODE WRONG • open the Web Remote link shown in Prezent again'
  : 'ACCESS CODE REQUIRED • open the Web Remote link shown in Prezent';
let lastMacrosKey = '';
function banner(text) {
  const b = document.getElementById('banner');
  b.textContent = text;
  b.style.display = text ? 'block' : 'none';
}
function api(url, method) {
  const ctl = new AbortController();
  const timer = setTimeout(() => ctl.abort(), 3000);
  const headers = token ? { 'X-Prezent-Token': token } : {};
  return fetch(url, { method: method || 'GET', headers, cache: 'no-store', signal: ctl.signal })
    .finally(() => clearTimeout(timer));
}
async function post(url) {
  try {
    const r = await api(url, 'POST');
    if (r.status === 401) { banner(DENIED); return; }
  } catch (e) { banner(LOST); return; }
  await refresh();
}
async function refresh() {
  try {
    const [sr, mr] = await Promise.all([api('/v1/status'), api('/v1/macros')]);
    if (sr.status === 401 || mr.status === 401) { banner(DENIED); return; }
    if (!sr.ok || !mr.ok) throw new Error('HTTP ' + sr.status);
    const st = await sr.json(), mc = await mr.json();
    document.getElementById('liveText').textContent = st.live_slide_text || '(Output Clear)';
    const macros = mc.macros || [];
    const macrosKey = JSON.stringify(macros.map(m => [m.id, m.name]));
    if (macrosKey !== lastMacrosKey) {
      lastMacrosKey = macrosKey;
      const box = document.getElementById('macros');
      box.innerHTML = '';
      for (const m of macros) {
        const b = document.createElement('button');
        b.textContent = m.name;
        b.onclick = () => post('/v1/macro/' + encodeURIComponent(m.id) + '/trigger');
        box.appendChild(b);
      }
    }
    banner('');
  } catch (e) { banner(LOST); }
}
(async function loop() { await refresh(); setTimeout(loop, 800); })();
</script>
</body>
</html>
)HTML";

// Never let a peer that vanished mid-response raise SIGPIPE: the default action kills the
// whole process. Linux and current Apple SDKs take the per-call MSG_NOSIGNAL flag; Apple/BSD
// also get SO_NOSIGPIPE on the listening socket (see start()); Winsock has no SIGPIPE.
#if defined(MSG_NOSIGNAL)
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

constexpr size_t kMaxRequestHeaderBytes = 16 * 1024;
constexpr size_t kMaxDrainBytes = 64 * 1024;
constexpr auto kRequestDeadline = std::chrono::seconds(3);
constexpr auto kResponseDeadline = std::chrono::seconds(5);
constexpr auto kDrainDeadline = std::chrono::seconds(1);
// Bounded so a connection flood cannot exhaust the process's descriptors (macOS GUI apps start
// with a soft limit of 256).
constexpr size_t kMaxConnections = 64;
constexpr size_t kMaxConnectionsPerIp = 12;
constexpr int kAcceptBurst = 16;

bool is_loopback_ipv4(uint32_t net_ip) {
    return (ntohl(net_ip) & 0xFF000000u) == 0x7F000000u;
}

SocketHandle open_listen_socket(uint16_t requested_port, uint16_t& out_bound_port) {
    SocketHandle fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd == kInvalidSocket) return kInvalidSocket;

#ifdef _WIN32
  #ifdef SO_EXCLUSIVEADDRUSE
    const BOOL exclusive = TRUE;
    setsockopt(fd, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));
  #endif
#else
    int reuse = 1;
    // POSIX only: lets a restarted server rebind a port that still has connections in TIME_WAIT.
    // Winsock rebinds such a port without it, and there SO_REUSEADDR means something else: two
    // servers may bind the same port at once and clients reach either one.
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));
#endif
#ifdef SO_NOSIGPIPE
    // Accepted sockets inherit this. Setting it after accept() is too late for a client that has
    // already reset: setsockopt() then fails (EINVAL) while its request is still readable, and
    // answering it would raise SIGPIPE.
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, reinterpret_cast<const char*>(&reuse), sizeof(reuse));
#endif

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(requested_port);

    if (bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        close_socket(fd);
        return kInvalidSocket;
    }
    // A burst of connects (tablets reconnecting after a Wi-Fi blip) must not overflow the accept
    // queue and reset a well-behaved client before the poll loop gets to it.
    if (listen(fd, SOMAXCONN) != 0) {
        close_socket(fd);
        return kInvalidSocket;
    }

    // accept() must never block: a client can reset between poll() reporting it and accept().
    if (!set_nonblocking_and_cloexec(fd)) {
        close_socket(fd);
        return kInvalidSocket;
    }

    sockaddr_in bound{};
#ifdef _WIN32
    int blen = sizeof(bound);
#else
    socklen_t blen = sizeof(bound);
#endif
    if (getsockname(fd, reinterpret_cast<sockaddr*>(&bound), &blen) == 0) {
        out_bound_port = ntohs(bound.sin_port);
    } else {
        out_bound_port = requested_port;
    }
    return fd;
}

bool io_would_block() {
#ifdef _WIN32
    const int e = WSAGetLastError();
    return e == WSAETIMEDOUT || e == WSAEWOULDBLOCK || e == WSAEINTR;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
#endif
}

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

// Header names and auth schemes are case-insensitive (RFC 9110).
bool iequals(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](unsigned char x, unsigned char y) {
        return std::tolower(x) == std::tolower(y);
    });
}

const char* status_text(int code) {
    switch (code) {
        case 200: return "OK";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 431: return "Request Header Fields Too Large";
        default: return "Internal Server Error";
    }
}

std::string serialize_response(const HttpResponse& res, bool include_body, bool list_methods) {
    // Deliberately no Access-Control-Allow-* headers: only pages this server itself serves may
    // script against it.
    std::ostringstream resp;
    resp << "HTTP/1.1 " << res.status_code << " " << status_text(res.status_code) << "\r\n"
         << "Content-Type: " << res.content_type << "\r\n"
         << "Content-Length: " << res.body.size() << "\r\n";
    if (list_methods) resp << "Allow: " << (res.allow.empty() ? "GET, HEAD, POST, OPTIONS" : res.allow) << "\r\n";
    if (res.status_code == 401) resp << "WWW-Authenticate: Bearer\r\n";
    resp << "Cache-Control: no-store\r\n"
         << "Referrer-Policy: no-referrer\r\n"
         << "X-Content-Type-Options: nosniff\r\n"
         << "X-Frame-Options: DENY\r\n";
    if (res.content_type.rfind("text/html", 0) == 0) {
        resp << "Content-Security-Policy: default-src 'self'; style-src 'unsafe-inline'; script-src 'unsafe-inline'\r\n";
    }
    resp << "Connection: close\r\n\r\n";
    if (include_body) resp << res.body;
    return resp.str();
}

} // namespace

// One client connection, owned by the server thread. It is receiving its request while `out`
// is empty, then sending `out`, then draining until the peer closes.
struct StageServer::Connection {
    SocketHandle fd = kInvalidSocket;
    uint32_t peer_ip = 0;
    std::string in;
    size_t scan_pos = 0;
    std::string out;
    size_t sent = 0;
    bool draining = false;
    size_t drained = 0;
    std::chrono::steady_clock::time_point deadline;
};

std::string StageServer::json_escape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 16);
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c >= 0x20) out.push_back(static_cast<char>(c));
                break;
        }
    }
    return out;
}

const char* StageServer::stage_html() { return kStageHtml; }
const char* StageServer::remote_html() { return kRemoteHtml; }

StageServer::~StageServer() {
    stop();
}

bool StageServer::start(uint16_t requested_port, RestDispatcher dispatcher) {
    std::lock_guard<std::mutex> lock(lifecycle_mu_);
    if (!dispatcher) return false;

#ifdef _WIN32
    if (!winsock_ready()) return false;
#endif

    // When rebinding the exact same non-zero port we must release it first; otherwise bind the new
    // listener before stopping the existing server so a failed bind leaves live remotes working.
    const bool same_port_restart =
        requested_port != 0 && running_.load() && bound_port_.load() == requested_port;
    if (same_port_restart) {
        stop_locked();
    }

    uint16_t actual_port = requested_port;
    SocketHandle fd = open_listen_socket(requested_port, actual_port);
    if (fd == kInvalidSocket) {
        return false;
    }

    if (!same_port_restart) {
        stop_locked();
    }

    dispatcher_ = std::move(dispatcher);
    listen_fd_ = static_cast<intptr_t>(fd);
    bound_port_.store(actual_port);
    running_.store(true);
    // The worker gets the descriptor by value; listen_fd_ is only touched under lifecycle_mu_.
    worker_ = std::thread([this, fd]() { serve_loop(static_cast<intptr_t>(fd)); });
    return true;
}

void StageServer::stop() {
    std::lock_guard<std::mutex> lock(lifecycle_mu_);
    stop_locked();
}

void StageServer::stop_locked() {
    running_.store(false);
    // Join first, close second: closing a descriptor another thread is polling is a race (and
    // the number could be reused by an unrelated open() before the worker notices).
    if (worker_.joinable()) {
        worker_.join();
    }
    if (listen_fd_ != -1) {
        close_socket(static_cast<SocketHandle>(listen_fd_));
        listen_fd_ = -1;
    }
    bound_port_.store(0);
}

void StageServer::serve_loop(intptr_t listen_fd) {
    const SocketHandle sfd = static_cast<SocketHandle>(listen_fd);
    // One thread multiplexes every client over non-blocking sockets, so a stalled or slow client
    // costs a table slot until its deadline, never the server's attention.
    std::vector<Connection> conns;
    std::vector<PollFd> pfds;

    auto find_evict_index = [&](bool restrict_to_ip, uint32_t target_ip) -> size_t {
        // 1. Draining connections (response already sent; only waiting for peer FIN).
        for (size_t i = 0; i < conns.size(); ++i) {
            if (restrict_to_ip && conns[i].peer_ip != target_ip) continue;
            if (conns[i].draining) return i;
        }
        // 2. Idle reading connections that have sent 0 bytes (browser preconnects / port scans).
        for (size_t i = 0; i < conns.size(); ++i) {
            if (restrict_to_ip && conns[i].peer_ip != target_ip) continue;
            if (conns[i].out.empty() && conns[i].in.empty()) return i;
        }
        if (restrict_to_ip) return conns.size();
        // 3. Oldest reading connection from the most-populated IP (never evict active response writers).
        std::unordered_map<uint32_t, size_t> counts;
        uint32_t heaviest_ip = 0;
        size_t heaviest_count = 0;
        for (const Connection& c : conns) {
            if (!c.out.empty()) continue;
            const size_t n = ++counts[c.peer_ip];
            if (n > heaviest_count) {
                heaviest_count = n;
                heaviest_ip = c.peer_ip;
            }
        }
        if (heaviest_count > 0) {
            for (size_t i = 0; i < conns.size(); ++i) {
                if (conns[i].out.empty() && conns[i].peer_ip == heaviest_ip) return i;
            }
        }
        return conns.size();
    };

    while (running_.load()) {
        pfds.clear();
        pfds.push_back(PollFd{sfd, kPollRead, 0});
        for (const Connection& c : conns) {
            const bool sending = !c.out.empty() && !c.draining;
            pfds.push_back(PollFd{c.fd, sending ? kPollWrite : kPollRead, 0});
        }
        const int poll_rc = poll_sockets(pfds.data(), pfds.size(), 50);
        if (poll_rc < 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        const auto now = std::chrono::steady_clock::now();
        for (size_t i = 0, pfd_idx = 1; i < conns.size(); ++pfd_idx) {
            const short revents = (poll_rc > 0 && pfd_idx < pfds.size()) ? pfds[pfd_idx].revents : 0;
            bool keep = false;
            if ((revents & POLLNVAL) != 0) {
                keep = false;
            } else if (revents == 0) {
                keep = (now < conns[i].deadline);
            } else {
                // Nothing thrown while serving one client may escape the thread (std::terminate).
                try {
                    keep = advance(conns[i], now, revents);
                } catch (...) {
                }
            }
            if (keep) {
                ++i;
                continue;
            }
            close_socket(conns[i].fd);
            conns.erase(conns.begin() + static_cast<std::ptrdiff_t>(i));
        }

        const bool listen_ready = (poll_rc > 0 && !pfds.empty() && (pfds[0].revents & kPollRead) != 0);
        if (!listen_ready) continue;

        // Bounded burst so a connection flood cannot keep the loop away from established clients.
        for (int burst = 0; burst < kAcceptBurst; ++burst) {
            sockaddr_in client_addr{};
#ifdef _WIN32
            int clen = sizeof(client_addr);
#else
            socklen_t clen = sizeof(client_addr);
#endif
            SocketHandle cfd = accept(sfd, reinterpret_cast<sockaddr*>(&client_addr), &clen);
            if (cfd == kInvalidSocket) {
                if (io_would_block()) break;
                if (accept_transient_abort()) continue;
                if (accept_fd_exhausted()) {
                    // Shed finished draining connections immediately to reclaim file descriptors.
                    for (size_t i = 0; i < conns.size();) {
                        if (conns[i].draining) {
                            close_socket(conns[i].fd);
                            conns.erase(conns.begin() + static_cast<std::ptrdiff_t>(i));
                        } else {
                            ++i;
                        }
                    }
                }
                // Persistent failure (e.g. EMFILE) with a connection still pending would otherwise spin a core.
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                break;
            }
            // Non-blocking: a client that connects and then stalls (dropped Wi-Fi, port scanner,
            // idle browser preconnect) must never park the server thread.
            if (!set_nonblocking_and_cloexec(cfd)) {
                close_socket(cfd);
                continue;
            }
            set_tcp_nodelay(cfd);

            const uint32_t peer_ip = client_addr.sin_addr.s_addr;
            if (!is_loopback_ipv4(peer_ip)) {
                size_t ip_count = 0;
                for (const Connection& c : conns) {
                    if (c.peer_ip == peer_ip) ++ip_count;
                }
                if (ip_count >= kMaxConnectionsPerIp) {
                    const size_t victim = find_evict_index(true, peer_ip);
                    if (victim < conns.size()) {
                        close_socket(conns[victim].fd);
                        conns.erase(conns.begin() + static_cast<std::ptrdiff_t>(victim));
                    } else {
                        close_socket(cfd);
                        continue;
                    }
                }
            }
            if (conns.size() >= kMaxConnections) {
                const size_t victim = find_evict_index(false, 0);
                if (victim < conns.size()) {
                    close_socket(conns[victim].fd);
                    conns.erase(conns.begin() + static_cast<std::ptrdiff_t>(victim));
                } else {
                    // Every slot is actively sending a response; reject unproven newcomer.
                    close_socket(cfd);
                    continue;
                }
            }
            Connection conn;
            conn.fd = cfd;
            conn.peer_ip = peer_ip;
            conn.deadline = now + kRequestDeadline;
            conns.push_back(std::move(conn));
        }
    }
    for (const Connection& c : conns) close_socket(c.fd);
}

// Moves one connection as far as it can go without blocking. Returns false once the connection
// is finished (or failed, or ran out of time) and must be closed.
bool StageServer::advance(Connection& conn, std::chrono::steady_clock::time_point now, short revents) {
    if (conn.out.empty()) {
        // Read until the end of the request headers. Requests are tiny, but browsers attach
        // cookies and long header sets, so they can arrive in several segments.
        char chunk[2048];
        const auto n = recv(conn.fd, chunk, static_cast<int>(sizeof(chunk)), 0);
        if (n > 0) conn.in.append(chunk, static_cast<size_t>(n));
        else if (n < 0 && !io_would_block()) return false;

        const size_t search_from = conn.scan_pos > 3 ? conn.scan_pos - 3 : 0;
        const size_t header_end = conn.in.find("\r\n\r\n", search_from);
        conn.scan_pos = conn.in.size();

        if (header_end != std::string::npos) {
            if (header_end + 4 > kMaxRequestHeaderBytes) {
                conn.out = serialize_response(
                    HttpResponse{431, "application/json; charset=utf-8", "{\"error\":\"request too large\"}"}, true, false);
            } else {
                conn.out = respond_to(std::string_view(conn.in.data(), header_end + 4));
            }
        } else if (conn.in.size() >= kMaxRequestHeaderBytes) {
            conn.out = serialize_response(
                HttpResponse{431, "application/json; charset=utf-8", "{\"error\":\"request too large\"}"}, true, false);
        } else if (n == 0) {
            // Peer finished sending without a blank line: tolerate header-less one-line requests
            // (HTTP/0.9 style tools) if a full line arrived.
            if (conn.in.find('\n') == std::string::npos) return false;
            conn.out = respond_to(conn.in);
        } else {
            // Still arriving. A client that stalls is dropped at the deadline; never act on a
            // request whose headers (token, Origin) did not fully arrive.
            return now < conn.deadline;
        }
        conn.deadline = now + kResponseDeadline;
    }

    if (!conn.draining) {
        const auto n = send(conn.fd, conn.out.data() + conn.sent, static_cast<int>(conn.out.size() - conn.sent), kSendFlags);
        if (n > 0) conn.sent += static_cast<size_t>(n);
        else if (n == 0 || !io_would_block()) return false;
        // Slow reader: keep trying until the deadline.
        if (conn.sent < conn.out.size()) return now < conn.deadline;

        // Half-close and briefly drain: closing with unread bytes (e.g. a POST body) makes the
        // kernel send RST, which can discard the response before the client has read it.
#ifdef _WIN32
        shutdown(conn.fd, SD_SEND);
#else
        shutdown(conn.fd, SHUT_WR);
#endif
        conn.draining = true;
        conn.deadline = now + kDrainDeadline;
        return true;
    }

    if ((revents & (POLLERR | POLLHUP)) != 0 && (revents & kPollRead) == 0) return false;
    char sink[2048];
    const auto n = recv(conn.fd, sink, static_cast<int>(sizeof(sink)), 0);
    if (n > 0) conn.drained += static_cast<size_t>(n);
    else if (n == 0 || !io_would_block()) return false;
    return conn.drained < kMaxDrainBytes && now < conn.deadline;
}

std::string StageServer::respond_to(std::string_view raw_request) const {
    const size_t eol = raw_request.find_first_of("\r\n");
    const std::string_view req_line = raw_request.substr(0, eol);

    const size_t sp1 = req_line.find(' ');
    if (sp1 == std::string_view::npos || sp1 == 0) {
        return serialize_response(
            HttpResponse{400, "application/json; charset=utf-8", "{\"error\":\"malformed request\"}"}, true, false);
    }
    const size_t sp2 = req_line.find(' ', sp1 + 1);
    const std::string_view method = req_line.substr(0, sp1);
    std::string_view path = (sp2 == std::string_view::npos)
        ? req_line.substr(sp1 + 1)
        : req_line.substr(sp1 + 1, sp2 - sp1 - 1);

    HttpRequest request;
    // HEAD is GET without the body; the dispatcher only needs to know GET.
    const bool head = method == "HEAD";
    request.method = head ? std::string_view("GET") : method;
    if (const size_t q = path.find('?'); q != std::string_view::npos) {
        request.query = path.substr(q + 1);
        path = path.substr(0, q);
    }
    request.path = path;

    for (std::string_view rest = request.query; !rest.empty();) {
        const size_t amp = rest.find('&');
        const std::string_view pair = rest.substr(0, amp);
        if (pair.rfind("token=", 0) == 0) request.token = pair.substr(6);
        rest = (amp == std::string_view::npos) ? std::string_view{} : rest.substr(amp + 1);
    }

    // Header lines follow the request line, up to the first truly empty line (not whitespace-only).
    const size_t first_nl = raw_request.find('\n');
    std::string_view rest = (first_nl == std::string_view::npos) ? std::string_view{} : raw_request.substr(first_nl + 1);
    bool seen_host = false;
    bool seen_origin = false;
    while (!rest.empty()) {
        const size_t nl = rest.find('\n');
        std::string_view raw_line = rest.substr(0, nl);
        rest = (nl == std::string_view::npos) ? std::string_view{} : rest.substr(nl + 1);
        if (!raw_line.empty() && raw_line.back() == '\r') raw_line.remove_suffix(1);
        if (raw_line.empty()) break;
        const size_t colon = raw_line.find(':');
        if (colon == std::string_view::npos) continue;
        const std::string_view name = trim(raw_line.substr(0, colon));
        const std::string_view value = trim(raw_line.substr(colon + 1));
        if (iequals(name, "Authorization")) {
            if (value.size() > 7 && iequals(value.substr(0, 7), "Bearer ")) request.token = trim(value.substr(7));
        } else if (iequals(name, "X-Prezent-Token")) {
            request.token = value;
        } else if (iequals(name, "Origin")) {
            if (seen_origin) {
                return serialize_response(
                    HttpResponse{400, "application/json; charset=utf-8", "{\"error\":\"duplicate Origin header\"}"}, true, false);
            }
            seen_origin = true;
            request.origin = value;
        } else if (iequals(name, "Host")) {
            if (seen_host) {
                return serialize_response(
                    HttpResponse{400, "application/json; charset=utf-8", "{\"error\":\"duplicate Host header\"}"}, true, false);
            }
            seen_host = true;
            request.host = value;
        }
    }

    HttpResponse res;
    try {
        res = dispatcher_ ? dispatcher_(request) : HttpResponse{500, "text/plain", "No dispatcher"};
    } catch (...) {
        res = HttpResponse{500, "application/json; charset=utf-8", "{\"error\":\"internal error\"}"};
    }
    return serialize_response(res, !head, method == "OPTIONS" || res.status_code == 405);
}

} // namespace prezent::network
