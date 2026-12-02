#include "network/stage_server.hpp"

#include <cstring>
#include <sstream>
#include <string>

#ifdef _WIN32
  #define WIN32_LEAN_AND_MEAN
  #include <winsock2.h>
  #include <ws2tcpip.h>
  using SocketHandle = SOCKET;
  static constexpr SocketHandle kInvalidSocket = INVALID_SOCKET;
  static void close_socket(SocketHandle s) { closesocket(s); }
#else
  #include <arpa/inet.h>
  #include <netinet/in.h>
  #include <poll.h>
  #include <sys/socket.h>
  #include <unistd.h>
  using SocketHandle = int;
  static constexpr SocketHandle kInvalidSocket = -1;
  static void close_socket(SocketHandle s) { close(s); }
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
</style>
</head>
<body>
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
async function poll() {
  try {
    const r = await fetch('/api/stage/state', { cache: 'no-store' });
    if (!r.ok) return;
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
  } catch (e) {}
}
setInterval(poll, 250);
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
</style>
</head>
<body>
  <h1><span>PREZENT • REMOTE</span><a href="/stage" style="color:var(--coral);font-size:12px;text-decoration:none;">Stage View →</a></h1>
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
async function post(url) { await fetch(url, { method: 'POST' }); await refresh(); }
async function refresh() {
  try {
    const [st, mc] = await Promise.all([
      fetch('/v1/status', { cache: 'no-store' }).then(r => r.json()),
      fetch('/v1/macros', { cache: 'no-store' }).then(r => r.json())
    ]);
    document.getElementById('liveText').textContent = st.live_slide_text || '(Output Clear)';
    const box = document.getElementById('macros');
    box.innerHTML = '';
    for (const m of (mc.macros || [])) {
      const b = document.createElement('button');
      b.textContent = m.name;
      b.onclick = () => post('/v1/macro/' + encodeURIComponent(m.id) + '/trigger');
      box.appendChild(b);
    }
  } catch (e) {}
}
setInterval(refresh, 800);
refresh();
</script>
</body>
</html>
)HTML";

void send_all(SocketHandle fd, std::string_view data) {
    size_t sent = 0;
    while (sent < data.size()) {
        const auto n = send(fd, data.data() + sent, static_cast<int>(data.size() - sent), 0);
        if (n <= 0) break;
        sent += static_cast<size_t>(n);
    }
}

const char* status_text(int code) {
    switch (code) {
        case 200: return "OK";
        case 400: return "Bad Request";
        case 404: return "Not Found";
        default: return "Internal Server Error";
    }
}

} // namespace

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
    stop();
    if (!dispatcher) return false;
    dispatcher_ = std::move(dispatcher);

#ifdef _WIN32
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;
#endif

    SocketHandle fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd == kInvalidSocket) return false;

    int reuse = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(requested_port);

    if (bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        close_socket(fd);
        return false;
    }
    if (listen(fd, 16) != 0) {
        close_socket(fd);
        return false;
    }

    sockaddr_in bound{};
#ifdef _WIN32
    int blen = sizeof(bound);
#else
    socklen_t blen = sizeof(bound);
#endif
    if (getsockname(fd, reinterpret_cast<sockaddr*>(&bound), &blen) == 0) {
        bound_port_.store(ntohs(bound.sin_port));
    } else {
        bound_port_.store(requested_port);
    }

    listen_fd_ = static_cast<intptr_t>(fd);
    running_.store(true);
    worker_ = std::thread([this]() { serve_loop(); });
    return true;
}

void StageServer::stop() {
    running_.store(false);
    if (listen_fd_ != -1) {
        close_socket(static_cast<SocketHandle>(listen_fd_));
        listen_fd_ = -1;
    }
    if (worker_.joinable()) {
        worker_.join();
    }
    bound_port_.store(0);
}

void StageServer::serve_loop() {
    const SocketHandle sfd = static_cast<SocketHandle>(listen_fd_);
    while (running_.load()) {
#ifdef _WIN32
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(sfd, &rfds);
        timeval tv{0, 50000};
        if (select(0, &rfds, nullptr, nullptr, &tv) <= 0) continue;
#else
        pollfd pfd{};
        pfd.fd = sfd;
        pfd.events = POLLIN;
        if (poll(&pfd, 1, 50) <= 0) continue;
#endif
        sockaddr_in client_addr{};
#ifdef _WIN32
        int clen = sizeof(client_addr);
#else
        socklen_t clen = sizeof(client_addr);
#endif
        SocketHandle cfd = accept(sfd, reinterpret_cast<sockaddr*>(&client_addr), &clen);
        if (cfd == kInvalidSocket) continue;
        handle_client(static_cast<intptr_t>(cfd));
        close_socket(cfd);
    }
}

void StageServer::handle_client(intptr_t client_fd) {
    const SocketHandle cfd = static_cast<SocketHandle>(client_fd);
    char req[2048]{};
    const auto n = recv(cfd, req, sizeof(req) - 1, 0);
    if (n <= 0) return;

    std::string_view raw(req, static_cast<size_t>(n));
    const size_t eol = raw.find("\r\n");
    const std::string_view req_line = (eol == std::string_view::npos) ? raw : raw.substr(0, eol);

    const size_t sp1 = req_line.find(' ');
    if (sp1 == std::string_view::npos) return;
    const size_t sp2 = req_line.find(' ', sp1 + 1);
    const std::string_view method = req_line.substr(0, sp1);
    std::string_view path = (sp2 == std::string_view::npos)
        ? req_line.substr(sp1 + 1)
        : req_line.substr(sp1 + 1, sp2 - sp1 - 1);

    if (const size_t q = path.find('?'); q != std::string_view::npos) {
        path = path.substr(0, q);
    }

    HttpResponse res = dispatcher_ ? dispatcher_(method, path) : HttpResponse{500, "text/plain", "No dispatcher"};

    std::ostringstream resp;
    resp << "HTTP/1.1 " << res.status_code << " " << status_text(res.status_code) << "\r\n"
         << "Content-Type: " << res.content_type << "\r\n"
         << "Content-Length: " << res.body.size() << "\r\n"
         << "Access-Control-Allow-Origin: *\r\n"
         << "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
         << "Cache-Control: no-store\r\n"
         << "Connection: close\r\n\r\n"
         << res.body;
    send_all(cfd, resp.str());
}

} // namespace prezent::network
