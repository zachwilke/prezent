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

const std::string& stage_html_doc() {
    static const std::string doc = []() {
        std::string s;
        s.reserve(13219);
        s += R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8" />
<meta name="viewport" content="width=device-width,initial-scale=1" />
<title>Prezent Stage Display</title>
<style>
  :root { --bg:#080a0f; --panel:#121620; --elev:#1a2130; --border:#252c3d; --cyan:#22d3ee; --amber:#f59e0b; --live:#ef4444; --text:#f8fafc; --muted:#94a3b8; }
  * { box-sizing:border-box; margin:0; padding:0; }
  body { background:var(--bg); color:var(--text); font-family:-apple-system,BlinkMacSystemFont,'Segoe UI',Inter,sans-serif; min-height:100vh; display:grid; grid-template-rows:auto 1fr auto; gap:12px; padding:14px; }
  header { display:flex; align-items:center; justify-content:space-between; flex-wrap:wrap; gap:10px; background:var(--panel); border:1px solid var(--border); border-radius:10px; padding:10px 18px; }
  .brand { font-weight:700; letter-spacing:-0.02em; color:var(--cyan); font-size:17px; }
  .band-bar { display:flex; align-items:center; gap:6px; flex-wrap:wrap; }
  .band-btn { background:var(--elev); color:var(--text); border:1px solid var(--border); border-radius:7px; padding:6px 11px; font-size:13px; font-weight:600; cursor:pointer; }
  .band-btn.active { background:var(--cyan); color:#07131a; border-color:var(--cyan); }
  .band-pill { font-family:ui-monospace,SFMono-Regular,Consolas,monospace; font-size:13px; color:var(--amber); padding:0 6px; font-weight:700; }
  .metrics { display:flex; gap:24px; font-variant-numeric:tabular-nums; font-family:ui-monospace,SFMono-Regular,Consolas,monospace; align-items:center; }
  .timer { font-size:30px; font-weight:700; color:var(--amber); }
  .timer.overrun { color:var(--live); }
  .clock { font-size:26px; color:var(--text); opacity:0.9; }
  main { display:grid; grid-template-columns:1.35fr 1fr; gap:12px; min-height:0; }
  @media (max-width:760px) { main { grid-template-columns:1fr; } }
  .card { background:var(--panel); border:1px solid var(--border); border-radius:12px; padding:20px; display:flex; flex-direction:column; overflow:auto; position:relative; }
  .card.current { border-color:var(--live); border-width:2px; }
  .label { font-size:12px; font-weight:700; letter-spacing:0.08em; text-transform:uppercase; color:var(--muted); margin-bottom:12px; }
  .slide { font-size:clamp(24px,3.4vw,50px); font-weight:600; line-height:1.32; white-space:pre-wrap; flex:1; display:flex; flex-direction:column; justify-content:center; gap:10px; }
  .secondary { font-size:clamp(18px,2.2vw,34px); color:#67e8f9; font-weight:500; line-height:1.3; white-space:pre-wrap; }
  .next-slide { font-size:clamp(18px,2.2vw,34px); color:#cbd5e1; line-height:1.38; white-space:pre-wrap; }
  .chord-line { display:flex; flex-wrap:wrap; align-items:flex-end; margin-bottom:0.35em; line-height:1.25; }
  .chord-seg { display:inline-flex; flex-direction:column; align-items:flex-start; margin-right:0.08em; }
  .chord-badge { font-family:ui-monospace,SFMono-Regular,Consolas,monospace; font-size:0.62em; font-weight:800; color:var(--cyan); letter-spacing:0.01em; min-height:1.15em; padding-right:6px; }
  .chord-lyric { white-space:pre; }
  .prog-track { height:5px; width:100%; background:#1f2937; border-radius:4px; overflow:hidden; margin-top:12px; }
  .prog-fill { height:100%; width:0%; background:var(--cyan); transition:width 200ms ease; }
  footer { display:grid; grid-template-columns:1fr 1fr; gap:12px; }
  @media (max-width:760px) { footer { grid-template-columns:1fr; } }
  .note-box { background:var(--panel); border:1px solid var(--border); border-radius:10px; padding:12px 16px; }
  .alert-box { background:#1f1612; border:1px solid var(--amber); border-radius:10px; padding:12px 16px; }
  .msg { font-size:20px; font-weight:600; color:var(--amber); margin-top:4px; }
  #offline { display:none; position:fixed; top:0; left:0; right:0; z-index:10; background:var(--live); color:#fff; font-size:20px; font-weight:700; letter-spacing:0.04em; text-align:center; padding:10px; }
</style>
</head>
<body>
  <div id="offline"></div>
  <header>
    <div class="brand" id="brandTitle">PREZENT • STAGE DISPLAY</div>
    <div class="band-bar">
      <button id="chordsToggle" class="band-btn" type="button">Chords</button>
      <button id="trDown" class="band-btn" type="button" title="Transpose down 1 semitone">−</button>
      <span id="trLabel" class="band-pill">Orig</span>
      <button id="trUp" class="band-btn" type="button" title="Transpose up 1 semitone">+</button>
      <button id="nashToggle" class="band-btn" type="button" title="Nashville Number System (1-4-5)">1-4-5</button>
    </div>
    <div class="metrics">
      <div id="timer" class="timer">00:00</div>
      <div id="clock" class="clock">--:--</div>
    </div>
  </header>
  <main>
    <section id="curCard" class="card current">
      <div id="curLabel" class="label">CURRENT SLIDE</div>
      <div id="curSlide" class="slide">Waiting for live slide...</div>
      <div id="progTrack" class="prog-track"><div id="progFill" class="prog-fill"></div></div>
    </section>
    <section id="nextCard" class="card">
      <div id="nextLabel" class="label">NEXT SLIDE</div>
      <div id="nextSlide" class="next-slide">—</div>
    </section>
  </main>
  <footer>
    <div id="noteBox" class="note-box">
      <div class="label" style="margin-bottom:4px;">SLIDE NOTES / CHORDS</div>
      <div id="notes" style="font-size:16px;color:#e2e8f0;white-space:pre-wrap;">—</div>
    </div>
    <div id="msgBox" class="alert-box">
      <div class="label" style="margin-bottom:4px;color:var(--amber);">STAGE MESSAGE</div>
      <div id="stageMsg" class="msg">—</div>
    </div>
  </footer>
<script>
const params = new URLSearchParams(location.search);
let showChords = params.get('mode') === 'chords' || localStorage.getItem('pzt_stage_chords') === '1';
let transposeSemi = Math.max(-6, Math.min(6, parseInt(localStorage.getItem('pzt_stage_transpose') || '0', 10) || 0));
let nashville = localStorage.getItem('pzt_stage_nashville') === '1';

const NOTES_SHARP = ['C','C#','D','D#','E','F','F#','G','G#','A','A#','B'];
const NOTES_FLAT  = ['C','Db','D','Eb','E','F','Gb','G','Ab','A','Bb','B'];
const NASH = ['1','b2','2','b3','3','4','#4','5','b6','6','b7','7'];
function parseNote(s) {
  if (!s) return null;
  const map = {C:0,D:2,E:4,F:5,G:7,A:9,B:11};
  const b = map[s[0]];
  if (b === undefined) return null;
  let len = 1, val = b;
  if (s[1] === '#') { val = (val + 1) % 12; len = 2; }
  else if (s[1] === 'b') { val = (val + 11) % 12; len = 2; }
  return { val, len };
}
function mod12(n) { return ((n % 12) + 12) % 12; }
function xformChord(tok, semi, nash, keyRoot) {
  const parts = tok.split('/');
  const main = parseNote(parts[0]);
  if (!main) return tok;
  const qual = parts[0].slice(main.len);
  const targetKey = mod12(keyRoot + semi);
  const useFlat = [5,10,3,8,1].includes(targetKey);
  const nr = mod12(main.val + semi);
  let out = nash ? NASH[mod12(nr - targetKey)] + qual : (useFlat ? NOTES_FLAT[nr] : NOTES_SHARP[nr]) + qual;
  if (parts.length === 2) {
    const bass = parseNote(parts[1]);
    if (bass) {
      const nb = mod12(bass.val + semi);
      out += '/' + (nash ? NASH[mod12(nb - targetKey)] : (useFlat ? NOTES_FLAT[nb] : NOTES_SHARP[nb]));
    }
  }
  return out;
}
function renderChordText(container, chordpro, fallbackPlain, secondaryText, songKey) {
  container.textContent = '';
  const krObj = parseNote(songKey || 'C');
  const keyRoot = krObj ? krObj.val : 0;
  if (showChords && chordpro && chordpro.includes('[')) {
)HTML";
        s += R"HTML(    const lines = chordpro.split('\n');
    for (const line of lines) {
      const lineDiv = document.createElement('div');
      lineDiv.className = 'chord-line';
      const re = /\[([^\]]+)\]/g;
      let last = 0, m;
      const tokens = [];
      while ((m = re.exec(line)) !== null) {
        if (m.index > last) tokens.push({ chord: '', text: line.slice(last, m.index) });
        tokens.push({ chord: xformChord(m[1], transposeSemi, nashville, keyRoot), text: '' });
        last = re.lastIndex;
      }
      if (last < line.length) tokens.push({ chord: '', text: line.slice(last) });
      // Attach trailing lyric chunk to preceding chord
      const merged = [];
      for (const tk of tokens) {
        if (tk.chord) merged.push({ chord: tk.chord, text: '' });
        else if (merged.length > 0 && merged[merged.length - 1].text === '') merged[merged.length - 1].text = tk.text;
        else merged.push({ chord: '', text: tk.text });
      }
      for (const seg of merged) {
        const s = document.createElement('span');
        s.className = 'chord-seg';
        const b = document.createElement('span');
        b.className = 'chord-badge';
        b.textContent = seg.chord || ' ';
        const l = document.createElement('span');
        l.className = 'chord-lyric';
        l.textContent = seg.text || ' ';
        s.appendChild(b); s.appendChild(l);
        lineDiv.appendChild(s);
      }
      container.appendChild(lineDiv);
    }
  } else {
    const mainDiv = document.createElement('div');
    mainDiv.textContent = fallbackPlain || '(Clear)';
    container.appendChild(mainDiv);
  }
  if (secondaryText) {
    const secDiv = document.createElement('div');
    secDiv.className = 'secondary';
    secDiv.textContent = secondaryText;
    container.appendChild(secDiv);
  }
}
function syncBandButtons(songKey) {
  document.getElementById('chordsToggle').className = 'band-btn' + (showChords ? ' active' : '');
  document.getElementById('nashToggle').className = 'band-btn' + (nashville ? ' active' : '');
  const krObj = parseNote(songKey || 'C');
  const keyStr = krObj ? NOTES_SHARP[mod12(krObj.val + transposeSemi)] : '';
  document.getElementById('trLabel').textContent = nashville ? 'Nashville' : (transposeSemi === 0 ? (keyStr ? 'Key ' + keyStr : 'Orig') : (transposeSemi > 0 ? '+' + transposeSemi : '' + transposeSemi) + (keyStr ? ' (' + keyStr + ')' : ''));
}
let latestState = null;
function renderFromState() {
  if (!latestState) return;
  const s = latestState;
  syncBandButtons(s.song_key);
  document.getElementById('curLabel').textContent = 'CURRENT' + (s.current_group ? ' • ' + s.current_group : '');
  renderChordText(document.getElementById('curSlide'), s.current_chords, s.current_slide || '(Clear)', s.current_secondary || '', s.song_key);
  document.getElementById('nextLabel').textContent = 'NEXT' + (s.next_group ? ' • ' + s.next_group : '');
  renderChordText(document.getElementById('nextSlide'), s.next_chords, s.next_slide || '—', '', s.song_key);
  document.getElementById('notes').textContent = s.notes || '—';
  document.getElementById('stageMsg').textContent = s.stage_message || '—';
  document.getElementById('clock').textContent = s.clock || '--:--';
  const tEl = document.getElementById('timer');
  tEl.textContent = s.timer || '00:00';
  tEl.className = s.timer_overrun ? 'timer overrun' : 'timer';
  const prog = Math.max(0, Math.min(1, Number(s.slide_progress) || 0));
  document.getElementById('progFill').style.width = Math.round(prog * 100) + '%';
  if (Array.isArray(s.layout_widgets) && s.layout_widgets.length > 0) {
    const vis = {};
    for (const w of s.layout_widgets) vis[w.id] = !!w.visible;
    const setVis = (id, key) => { const el = document.getElementById(id); if (el && key in vis) el.style.display = vis[key] ? '' : 'none'; };
    setVis('curCard', 'current_slide');
    setVis('nextCard', 'next_slide');
    setVis('clock', 'clock');
    setVis('timer', 'timer');
    setVis('noteBox', 'notes');
    setVis('msgBox', 'stage_message');
    setVis('progTrack', 'progress_bar');
  }
}
document.getElementById('chordsToggle').onclick = () => { showChords = !showChords; localStorage.setItem('pzt_stage_chords', showChords ? '1' : '0'); renderFromState(); };
document.getElementById('nashToggle').onclick = () => { nashville = !nashville; localStorage.setItem('pzt_stage_nashville', nashville ? '1' : '0'); if (nashville) { showChords = true; localStorage.setItem('pzt_stage_chords', '1'); } renderFromState(); };
document.getElementById('trDown').onclick = () => { transposeSemi = Math.max(-6, transposeSemi - 1); localStorage.setItem('pzt_stage_transpose', String(transposeSemi)); renderFromState(); };
document.getElementById('trUp').onclick = () => { transposeSemi = Math.min(6, transposeSemi + 1); localStorage.setItem('pzt_stage_transpose', String(transposeSemi)); renderFromState(); };
syncBandButtons('C');

let lastOk = performance.now();
async function poll() {
  const ctl = new AbortController();
  const timer = setTimeout(() => ctl.abort(), 2000);
  try {
    const r = await fetch('/api/stage/state', { cache: 'no-store', signal: ctl.signal });
    if (!r.ok) throw new Error('HTTP ' + r.status);
    latestState = await r.json();
    renderFromState();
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
        return s;
    }();
    return doc;
}

constexpr const char* kCaptionsHtml = R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8" />
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover" />
<title>Prezent Live Captions</title>
<style>
  :root { --bg:#05070b; --card:#101520; --border:#252f42; --text:#ffffff; --muted:#94a3b8; --accent:#22d3ee; }
  body.light { --bg:#ffffff; --card:#f8fafc; --border:#cbd5e1; --text:#0f172a; --muted:#475569; --accent:#0284c7; }
  * { box-sizing:border-box; margin:0; padding:0; }
  body { background:var(--bg); color:var(--text); font-family:-apple-system,BlinkMacSystemFont,'Segoe UI',Inter,sans-serif; min-height:100vh; display:flex; flex-direction:column; }
  header { display:flex; align-items:center; justify-content:space-between; padding:12px 16px; background:var(--card); border-bottom:1px solid var(--border); position:sticky; top:0; z-index:5; }
  .title { font-weight:700; font-size:15px; color:var(--accent); letter-spacing:0.04em; text-transform:uppercase; }
  .ctrls { display:flex; gap:8px; }
  button { background:var(--bg); color:var(--text); border:1px solid var(--border); border-radius:8px; padding:7px 12px; font-size:14px; font-weight:700; cursor:pointer; }
  main { flex:1; padding:20px 18px 40px; max-width:860px; width:100%; margin:0 auto; display:flex; flex-direction:column; gap:14px; }
  .status { font-size:13px; color:var(--muted); }
  .line { font-size:var(--cap-size, 28px); line-height:1.45; letter-spacing:0.015em; font-weight:600; opacity:0.78; }
  .line.latest { opacity:1; color:var(--text); border-left:4px solid var(--accent); padding-left:14px; }
</style>
</head>
<body>
  <header>
    <div class="title">Live Captions</div>
    <div class="ctrls">
      <button id="smaller" type="button">A−</button>
      <button id="larger" type="button">A+</button>
      <button id="contrast" type="button">Contrast</button>
    </div>
  </header>
  <main>
    <div id="status" class="status">Connecting to sanctuary captions…</div>
    <div id="feed"></div>
  </main>
<script>
let fontSize = parseInt(localStorage.getItem('pzt_cap_size') || '28', 10) || 28;
let lightMode = localStorage.getItem('pzt_cap_light') === '1';
function applyPrefs() {
  document.documentElement.style.setProperty('--cap-size', fontSize + 'px');
  document.body.className = lightMode ? 'light' : '';
}
document.getElementById('smaller').onclick = () => { fontSize = Math.max(18, fontSize - 4); localStorage.setItem('pzt_cap_size', String(fontSize)); applyPrefs(); };
document.getElementById('larger').onclick = () => { fontSize = Math.min(56, fontSize + 4); localStorage.setItem('pzt_cap_size', String(fontSize)); applyPrefs(); };
document.getElementById('contrast').onclick = () => { lightMode = !lightMode; localStorage.setItem('pzt_cap_light', lightMode ? '1' : '0'); applyPrefs(); };
applyPrefs();
async function poll() {
  try {
    const r = await fetch('/api/captions/state', { cache: 'no-store' });
    if (r.ok) {
      const s = await r.json();
      const feed = document.getElementById('feed');
      const status = document.getElementById('status');
      status.textContent = s.enabled ? 'Live captions active' : 'Live captions are currently paused';
      feed.textContent = '';
      const lines = (Array.isArray(s.history) && s.history.length > 0) ? s.history : (s.text ? [s.text] : []);
      lines.forEach((txt, i) => {
        const div = document.createElement('div');
        div.className = 'line' + (i === lines.length - 1 ? ' latest' : '');
        div.textContent = txt;
        feed.appendChild(div);
      });
      window.scrollTo({ top: document.body.scrollHeight, behavior: 'smooth' });
    }
  } catch (e) {
    document.getElementById('status').textContent = 'Reconnecting to sanctuary Wi-Fi…';
  }
  setTimeout(poll, 300);
}
poll();
</script>
</body>
</html>
)HTML";

const std::string& remote_html_doc() {
    static const std::string doc = []() {
        std::string s;
        s.reserve(41071);
        s += R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8" />
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1,viewport-fit=cover" />
<meta name="apple-mobile-web-app-capable" content="yes" />
<meta name="apple-mobile-web-app-status-bar-style" content="black-translucent" />
<meta name="theme-color" content="#0b0d12" />
<title>Prezent Remote Control</title>
<style>
  :root {
    --bg:#0b0d12;
    --panel:#131824;
    --elev:#1b2232;
    --elev-hi:#242d42;
    --border:#283146;
    --cyan:#22d3ee;
    --cyan-ink:#07131a;
    --coral:#fb923c;
    --live:#ef4444;
    --live-fill:#dc2626;
    --live-tint:rgba(239,68,68,0.14);
    --ok:#10b981;
    --amber:#f59e0b;
    --amber-tint:rgba(245,158,11,0.15);
    --text:#f8fafc;
    --secondary:#cbd5e1;
    --muted:#94a3b8;
    --radius:12px;
  }
  * { box-sizing:border-box; margin:0; padding:0; -webkit-tap-highlight-color:transparent; }
  ::selection { background:rgba(34,211,238,0.28); color:var(--text); }
  html, body { background:var(--bg); color:var(--text); font-family:-apple-system,BlinkMacSystemFont,'Segoe UI',Inter,Roboto,sans-serif; min-height:100%; caret-color:var(--cyan); }
  body { display:flex; flex-direction:column; padding-top:env(safe-area-inset-top); padding-bottom:calc(92px + env(safe-area-inset-bottom)); }
  button, input, select { font:inherit; touch-action:manipulation; }
  button:focus-visible, input:focus-visible, select:focus-visible, a:focus-visible { outline:2px solid var(--cyan); outline-offset:2px; }
  .num { font-variant-numeric:tabular-nums; }
  .shell { width:100%; max-width:680px; margin:0 auto; padding:0 14px; }

  /* Top App Bar */
  header.topbar {
    position:sticky; top:0; z-index:20;
    background:rgba(11,13,18,0.94);
    border-bottom:1px solid var(--border);
    padding:10px 14px;
  }
  .topbar-inner { max-width:680px; margin:0 auto; display:flex; align-items:center; justify-content:space-between; gap:10px; }
  .brand { display:flex; align-items:center; gap:9px; min-width:0; }
  .brand-mark { width:26px; height:26px; border-radius:7px; background:#121620; border:1px solid var(--border); display:grid; place-items:center; flex-shrink:0; }
  .brand-title { font-size:15px; font-weight:700; letter-spacing:-0.02em; color:var(--text); white-space:nowrap; }
  .top-right { display:flex; align-items:center; gap:8px; flex-shrink:0; }
  .status-pill {
    display:inline-flex; align-items:center; gap:6px;
    padding:4px 9px; border-radius:999px;
    background:var(--panel); border:1px solid var(--border);
    font-size:12px; font-weight:600; color:var(--secondary);
  }
  .status-dot { width:7px; height:7px; border-radius:50%; background:var(--muted); }
  .status-pill.ok .status-dot { background:var(--ok); }
  .status-pill.err { border-color:rgba(239,68,68,0.55); background:var(--live-tint); color:#fecaca; }
  .status-pill.err .status-dot { background:var(--live); }
  .stage-link {
    display:inline-flex; align-items:center; gap:4px;
    padding:5px 9px; border-radius:8px;
    background:var(--panel); border:1px solid var(--border);
    color:var(--secondary); text-decoration:none; font-size:12px; font-weight:600;
  }
  .stage-link:active { background:var(--elev); }

  /* Tabs */
  nav.tabs {
    display:grid; grid-template-columns:repeat(4,1fr); gap:6px;
    margin:12px auto 12px; padding:4px;
    background:var(--panel); border:1px solid var(--border); border-radius:12px;
  }
  nav.tabs button {
    display:flex; align-items:center; justify-content:center; gap:6px;
    background:transparent; color:var(--muted); border:none; border-radius:9px;
    padding:9px 6px; font-size:12.5px; font-weight:600; cursor:pointer;
    transition:background-color 140ms ease, color 140ms ease;
  }
  nav.tabs button.active { background:var(--elev-hi); color:var(--cyan); }

  /* Banner / Pairing */
  #banner {
    display:none; margin-bottom:12px; padding:11px 13px; border-radius:var(--radius);
    background:var(--live-tint); border:1px solid rgba(239,68,68,0.55);
    color:#fecaca; font-size:13px; font-weight:600;
  }
  #authCard {
    display:none; margin:16px 0; padding:18px; border-radius:14px;
    background:var(--panel); border:1px solid var(--border);
  }
  #authCard h2 { font-size:16px; font-weight:700; margin-bottom:6px; }
  #authCard p { font-size:13px; color:var(--secondary); line-height:1.45; margin-bottom:12px; }
  .input-row { display:flex; gap:8px; }
  input.field, select.field {
    flex:1; min-width:0; background:var(--bg); color:var(--text);
    border:1px solid var(--border); border-radius:10px;
    padding:10px 12px; font-size:14px;
  }
  input.field::placeholder { color:var(--muted); }

  /* Live On-Air Card */
  .live-card {
    background:var(--panel); border:1.5px solid var(--border); border-radius:14px;
    padding:14px 15px; margin-bottom:14px;
    transition:border-color 160ms ease;
  }
  .live-card.on-air { border-color:var(--live); }
  .live-card.blackout { border-color:var(--amber); }
  .live-card.logo { border-color:var(--cyan); }
  .live-meta { display:flex; align-items:center; justify-content:space-between; gap:8px; margin-bottom:10px; }
  .live-left { display:flex; align-items:center; gap:7px; min-width:0; }
  .state-chip {
    display:inline-flex; align-items:center; gap:5px;
    padding:3px 9px; border-radius:999px; font-size:12px; font-weight:700; letter-spacing:0.03em;
    background:var(--elev); color:var(--secondary); flex-shrink:0;
  }
  .state-chip.live { background:var(--live-fill); color:#fff; }
  .state-chip.blackout { background:var(--amber); color:#0b0d12; }
  .state-chip.logo { background:var(--cyan); color:var(--cyan-ink); }
  .live-title { font-size:13px; font-weight:600; color:var(--secondary); overflow:hidden; text-overflow:ellipsis; white-space:nowrap; }
  .live-counter { font-size:12px; font-weight:600; color:var(--muted); flex-shrink:0; }
  .live-text {
    font-size:19px; font-weight:600; line-height:1.35; white-space:pre-wrap;
    min-height:66px; color:var(--text); letter-spacing:-0.01em;
  }
  .live-text.empty { color:var(--muted); font-size:15px; font-weight:500; }
  .next-strip {
    margin-top:12px; padding-top:10px; border-top:1px solid var(--border);
    display:flex; align-items:baseline; gap:8px; font-size:12.5px; color:var(--muted);
  }
  .next-tag { font-weight:700; color:var(--secondary); flex-shrink:0; font-size:12px; letter-spacing:0.04em; text-transform:uppercase; }
  .next-body { overflow:hidden; text-overflow:ellipsis; white-space:nowrap; min-width:0; }

  /* Schedule Quick Strip */
  .section-head { display:flex; align-items:center; justify-content:space-between; margin:16px 0 8px; }
  .section-head h2 { font-size:12px; font-weight:700; letter-spacing:0.06em; text-transform:uppercase; color:var(--muted); }
  .section-head span { font-size:12px; color:var(--muted); }
  .pill-strip { display:flex; gap:7px; overflow-x:auto; padding-bottom:6px; scrollbar-width:thin; scrollbar-color:var(--border) transparent; }
  .pill-strip::-webkit-scrollbar { height:4px; }
  .pill-strip::-webkit-scrollbar-thumb { background:var(--border); border-radius:4px; }
  .sched-pill {
    flex-shrink:0; display:inline-flex; align-items:center; gap:6px;
    padding:8px 12px; border-radius:10px;
    background:var(--panel); border:1px solid var(--border);
    color:var(--secondary); font-size:13px; font-weight:600; cursor:pointer;
    max-width:220px;
  }
)HTML";
        s += R"HTML(  .sched-pill span { overflow:hidden; text-overflow:ellipsis; white-space:nowrap; }
  .sched-pill.selected { background:var(--elev-hi); border-color:var(--cyan); color:var(--text); }
  .sched-pill .live-dot { width:6px; height:6px; border-radius:50%; background:var(--live); flex-shrink:0; }

  /* Tap-to-fire Slide Deck */
  .slide-grid { display:grid; grid-template-columns:repeat(2,minmax(0,1fr)); gap:9px; }
  @media (min-width:560px) { .slide-grid { grid-template-columns:repeat(3,minmax(0,1fr)); } }
  .slide-btn {
    text-align:left; display:flex; flex-direction:column; gap:6px;
    background:var(--panel); border:1.5px solid var(--border); border-radius:var(--radius);
    padding:10px 11px; min-height:92px; color:var(--text); cursor:pointer;
    transition:border-color 120ms ease, background-color 120ms ease, transform 80ms ease;
  }
  .slide-btn:active { transform:scale(0.98); background:var(--elev); }
  .slide-btn.is-live { border-color:var(--live); background:linear-gradient(180deg, rgba(239,68,68,0.14), rgba(19,24,36,0.98)); }
  .slide-top { display:flex; align-items:center; justify-content:space-between; gap:6px; width:100%; }
  .slide-grp { display:inline-flex; align-items:center; gap:5px; font-size:12px; font-weight:700; color:var(--secondary); overflow:hidden; text-overflow:ellipsis; white-space:nowrap; }
  .grp-dot { width:7px; height:7px; border-radius:50%; flex-shrink:0; }
  .slide-idx { font-size:12px; font-weight:700; color:var(--muted); flex-shrink:0; }
  .slide-btn.is-live .slide-idx { color:#fca5a5; }
  .slide-snippet {
    font-size:13px; line-height:1.34; color:var(--text);
    display:-webkit-box; -webkit-line-clamp:3; -webkit-box-orient:vertical; overflow:hidden;
    white-space:pre-line;
  }

  /* Full Schedule List */
  .sched-list { display:flex; flex-direction:column; gap:8px; }
  .sched-row {
    display:flex; align-items:center; gap:10px;
    background:var(--panel); border:1px solid var(--border); border-radius:var(--radius);
    padding:10px 12px;
  }
  .sched-row.is-live { border-color:var(--live); }
  .sched-row-main { flex:1; min-width:0; background:none; border:none; color:inherit; text-align:left; cursor:pointer; padding:2px 0; }
  .sched-row-title { font-size:14.5px; font-weight:600; color:var(--text); overflow:hidden; text-overflow:ellipsis; white-space:nowrap; }
  .sched-row-sub { font-size:12px; color:var(--muted); margin-top:2px; }
  .btn {
    display:inline-flex; align-items:center; justify-content:center; gap:7px;
    background:var(--elev); color:var(--text); border:1px solid var(--border);
    border-radius:10px; padding:11px 13px; font-size:13.5px; font-weight:600; cursor:pointer;
    transition:background-color 120ms ease, border-color 120ms ease, transform 80ms ease;
  }
  .btn:active { transform:scale(0.98); background:var(--elev-hi); }
  .btn.primary { background:var(--cyan); color:var(--cyan-ink); border-color:var(--cyan); }
  .btn.danger { background:var(--live-fill); color:#fff; border-color:var(--live-fill); }
  .btn.amber { background:var(--amber); color:#0b0d12; border-color:var(--amber); }
  .btn.active-toggle { background:rgba(34,211,238,0.16); border-color:var(--cyan); color:var(--cyan); }
  .btn.active-amber { background:var(--amber-tint); border-color:var(--amber); color:#fde68a; }
  .btn.sm { padding:8px 11px; font-size:12.5px; border-radius:9px; }

  .grid-2 { display:grid; grid-template-columns:repeat(2,minmax(0,1fr)); gap:8px; }
  .grid-3 { display:grid; grid-template-columns:repeat(3,minmax(0,1fr)); gap:8px; }

  /* Cards for Stage/Timers */
  .panel-box {
    background:var(--panel); border:1px solid var(--border); border-radius:var(--radius);
    padding:13px; margin-bottom:10px;
  }
  .timer-row { display:flex; align-items:center; justify-content:space-between; gap:10px; margin-bottom:10px; }
  .timer-name { font-size:13.5px; font-weight:600; color:var(--text); }
  .timer-val { font-size:24px; font-weight:700; color:var(--amber); font-family:ui-monospace,SFMono-Regular,Consolas,monospace; }
  .timer-val.overrun { color:var(--live); }
  .empty-note { font-size:13px; color:var(--muted); padding:14px; text-align:center; background:var(--panel); border:1px dashed var(--border); border-radius:var(--radius); }
  .tab-pane { display:none; }
  .tab-pane.active { display:block; }

  /* Sticky Bottom Thumb Transport */
  footer.dock {
    position:fixed; left:0; right:0; bottom:0; z-index:30;
    background:rgba(11,13,18,0.96);
    border-top:1px solid var(--border);
    padding:10px 14px calc(10px + env(safe-area-inset-bottom));
  }
  .dock-inner { max-width:680px; margin:0 auto; display:grid; grid-template-columns:1fr auto 1.35fr; gap:9px; }
  .dock .btn { padding:14px 14px; font-size:15px; border-radius:12px; }
  .dock .btn.blackout-dock { min-width:84px; padding:14px 12px; font-size:13px; }
  svg.ico { width:16px; height:16px; fill:none; stroke:currentColor; stroke-width:1.9; stroke-linecap:round; stroke-linejoin:round; flex-shrink:0; }
</style>
</head>
<body>
  <header class="topbar">
    <div class="topbar-inner">
      <div class="brand">
        <div class="brand-mark" aria-hidden="true">
          <svg width="18" height="18" viewBox="0 0 512 512">
            <path d="M164 114H314V170H220V398L164 444Z" fill="#22D3EE"/>
            <path d="M412 138V278L310 348H224L280 300L354 246V170Z" fill="#FB923C"/>
            <polygon points="98,48 314,48 314,106 154,106" fill="#FFFFFF"/>
            <polygon points="98,62 154,118 154,292 98,334" fill="#FFFFFF"/>
            <path d="M98 350L336 172V232L154 368V414L98 460Z" fill="#E0F7FA"/>
          </svg>
        </div>
        <div class="brand-title">Prezent Remote</div>
      </div>
      <div class="top-right">
        <div id="connPill" class="status-pill"><span class="status-dot"></span><span id="connLabel" class="num">Connecting</span></div>
        <a class="stage-link" href="/stage">Stage</a>
      </div>
    </div>
  </header>

  <main class="shell">
    <div id="banner" role="alert"></div>

    <section id="authCard">
      <h2>Connect to Prezent</h2>
      <p>Scan the QR code in Prezent (Toolbar QR button or Settings → Network) or paste the access code below.</p>
      <div class="input-row">
        <input id="tokenInput" class="field" type="password" placeholder="Paste access code" autocomplete="off" />
        <button id="tokenSaveBtn" class="btn primary">Connect</button>
      </div>
    </section>

    <div id="appRoot">
      <nav class="tabs" role="tablist" aria-label="Remote Control Views">
        <button class="active" data-tab="show" role="tab" aria-selected="true">
          <svg class="ico" viewBox="0 0 24 24"><rect x="3" y="4" width="18" height="12" rx="2"/><path d="M8 20h8M12 16v4"/></svg>
          Show
        </button>
        <button data-tab="schedule" role="tab" aria-selected="false">
          <svg class="ico" viewBox="0 0 24 24"><path d="M8 6h13M8 12h13M8 18h13M3 6h.01M3 12h.01M3 18h.01"/></svg>
          Schedule
        </button>
        <button data-tab="controls" role="tab" aria-selected="false">
          <svg class="ico" viewBox="0 0 24 24"><path d="M4 21v-7M4 10V3M12 21v-9M12 8V3M20 21v-5M20 12V3M1 14h6M9 8h6M17 16h6"/></svg>
          Controls
        </button>
        <button data-tab="stage" role="tab" aria-selected="false">
          <svg class="ico" viewBox="0 0 24 24"><circle cx="12" cy="13" r="8"/><path d="M12 9v4l2.5 2.5M9 2h6"/></svg>
          Stage
        </button>
      </nav>

)HTML";
        s += R"HTML(      <!-- SHOW TAB -->
      <section id="pane-show" class="tab-pane active">
        <div id="liveCard" class="live-card">
          <div class="live-meta">
            <div class="live-left">
              <span id="stateChip" class="state-chip">CLEAR</span>
              <span id="liveTitle" class="live-title">Waiting for show…</span>
            </div>
            <span id="liveCounter" class="live-counter num"></span>
          </div>
          <div id="liveText" class="live-text empty">Output clear — tap any slide below to go live.</div>
          <div id="nextStrip" class="next-strip" style="display:none;">
            <span class="next-tag">Next</span>
            <span id="nextBody" class="next-body"></span>
          </div>
        </div>

        <div id="mediaCard" class="panel-box" style="display:none;margin-bottom:14px;">
          <div style="display:flex;align-items:center;justify-content:space-between;gap:8px;margin-bottom:8px;">
            <div style="display:flex;align-items:center;gap:6px;min-width:0;">
              <span id="mediaKindChip" class="state-chip">VIDEO</span>
              <span id="mediaName" class="live-title">Active Video</span>
            </div>
            <span id="mediaTime" class="live-counter num">00:00 / 00:00</span>
          </div>
          <div style="display:grid;grid-template-columns:1.25fr 1fr 1fr 1fr 1fr;gap:6px;">
            <button id="btnMediaPlay" class="btn sm primary" onclick="act('/v1/media/toggle')">Pause</button>
            <button class="btn sm" onclick="act('/v1/media/restart')">0:00</button>
            <button class="btn sm" onclick="act('/v1/media/seek?delta=-10')">-10s</button>
            <button class="btn sm" onclick="act('/v1/media/seek?delta=10')">+10s</button>
            <button id="btnMediaMute" class="btn sm" onclick="act('/v1/media/mute/toggle')">Audio</button>
          </div>
        </div>

        <div class="section-head">
          <h2>Service Schedule</h2>
          <span id="schedCountLabel" class="num"></span>
        </div>
        <div id="schedStrip" class="pill-strip"></div>

        <div class="section-head">
          <h2 id="deckHeading">Slides</h2>
          <span id="deckCountLabel" class="num">Tap any slide to fire live</span>
        </div>
        <div id="slideGrid" class="slide-grid"></div>
      </section>

      <!-- SCHEDULE TAB -->
      <section id="pane-schedule" class="tab-pane">
        <div class="section-head" style="margin-top:4px;">
          <h2>Active Service Playlist</h2>
          <span id="schedTabCount" class="num"></span>
        </div>
        <div id="schedList" class="sched-list"></div>
      </section>

      <!-- CONTROLS TAB -->
      <section id="pane-controls" class="tab-pane">
        <div class="section-head" style="margin-top:4px;"><h2>Output State</h2></div>
        <div class="grid-3">
          <button id="btnBlackout" class="btn" onclick="act('/v1/blackout/toggle')">Blackout</button>
          <button id="btnLogo" class="btn" onclick="act('/v1/logo/toggle')">Logo</button>
          <button id="btnStageOnly" class="btn" onclick="act('/v1/stage_only/toggle')">Stage Only</button>
        </div>

        <div class="section-head"><h2>Clear Layers</h2></div>
        <div class="grid-2">
          <button class="btn danger" onclick="act('/v1/clear/all')">Clear All</button>
          <button class="btn" onclick="act('/v1/clear/slide')">Clear Slide</button>
          <button class="btn" onclick="act('/v1/clear/media')">Clear Media</button>
          <button class="btn" onclick="act('/v1/clear/props')">Clear Props</button>
          <button class="btn" onclick="act('/v1/clear/messages')">Clear Alert</button>
          <button class="btn" onclick="act('/v1/go_live')">Go Live Preview</button>
        </div>

        <div class="section-head"><h2>Audience Looks</h2></div>
        <div id="looksBox" class="grid-2"></div>

        <div class="section-head"><h2>Macros</h2></div>
        <div id="macrosBox" class="grid-2"></div>

        <div class="section-head"><h2>Props</h2></div>
        <div id="propsBox" class="grid-2"></div>
      </section>

      <!-- STAGE TAB -->
      <section id="pane-stage" class="tab-pane">
        <div class="section-head" style="margin-top:4px;">
          <h2>Timers</h2>
          <span id="clockLabel" class="num">--:--</span>
        </div>
        <div id="timersBox"></div>

        <div class="section-head"><h2>Stage Confidence Message</h2></div>
        <div class="panel-box">
          <div id="curStageMsg" style="font-size:12.5px;color:var(--amber);margin-bottom:8px;display:none;"></div>
          <div class="input-row" style="margin-bottom:8px;">
            <input id="stageMsgInput" class="field" type="text" placeholder="Private message for stage display…" maxlength="240" />
          </div>
          <div class="grid-2">
            <button class="btn amber" onclick="sendStageMsg()">Send to Stage</button>
            <button class="btn" onclick="clearStageMsg()">Clear Stage Message</button>
          </div>
        </div>

        <div class="section-head"><h2>Live Audience Alert / Nursery Code</h2></div>
        <div class="panel-box">
          <div id="curAlertMsg" style="font-size:12.5px;color:var(--cyan);margin-bottom:8px;display:none;"></div>
          <div class="input-row" style="margin-bottom:8px;">
            <input id="alertInput" class="field" type="text" placeholder="e.g. Nursery Alert #104" maxlength="240" />
            <select id="alertDur" class="field" style="flex:0 0 86px;">
              <option value="30">30s</option>
              <option value="45" selected>45s</option>
              <option value="60">60s</option>
              <option value="0">Stay</option>
            </select>
          </div>
          <div class="grid-2">
            <button class="btn primary" onclick="sendAlert()">Show Alert</button>
            <button class="btn" onclick="act('/v1/message/clear')">Clear Alert</button>
          </div>
        </div>
      </section>
    </div>
  </main>

  <footer class="dock">
    <div class="dock-inner">
      <button class="btn" onclick="act('/v1/slide/previous')" aria-label="Previous slide">
        <svg class="ico" viewBox="0 0 24 24"><path d="M15 18l-6-6 6-6"/></svg>
        Prev
      </button>
      <button id="dockBlackout" class="btn blackout-dock" onclick="act('/v1/blackout/toggle')" aria-label="Toggle blackout">Black</button>
      <button class="btn primary" onclick="act('/v1/slide/next')" aria-label="Next slide">
        Next Slide
        <svg class="ico" viewBox="0 0 24 24"><path d="M9 18l6-6-6-6"/></svg>
      </button>
    </div>
  </footer>

<script>
const urlParams = new URLSearchParams(location.search);
let token = urlParams.get('token') || '';
try {
  if (token) sessionStorage.setItem('prezentToken', token);
  else token = sessionStorage.getItem('prezentToken') || '';
} catch (e) {}
if (urlParams.has('token') && typeof history !== 'undefined' && history.replaceState) {
  try { history.replaceState(null, '', '/remote'); } catch (e) {}
}

const LOST = 'CONNECTION LOST · make sure your phone is on the same Wi-Fi as Prezent';
const DENIED_REQUIRED = 'ACCESS CODE REQUIRED · scan the QR code in Prezent or enter the code below';
const DENIED_WRONG = 'ACCESS CODE WRONG · scan the QR code in Prezent again';
let selectedDeckItemId = '';
let userPinnedDeck = false;
let lastState = null;
let lastKeys = {};
let lastMacrosKey = '';
)HTML";
        s += R"HTML(let pollTimer = null;

function setBanner(msg) {
  const b = document.getElementById('banner');
  b.textContent = msg;
  b.style.display = msg ? 'block' : 'none';
}

function setConn(ok, label) {
  const pill = document.getElementById('connPill');
  pill.className = 'status-pill ' + (ok ? 'ok' : 'err');
  document.getElementById('connLabel').textContent = label;
}

function showAuth(show, reason) {
  document.getElementById('authCard').style.display = show ? 'block' : 'none';
  document.getElementById('appRoot').style.display = show ? 'none' : 'block';
  document.querySelector('footer.dock').style.display = show ? 'none' : 'block';
  if (reason) setBanner(reason);
}

function api(url, method) {
  const ctl = new AbortController();
  const timer = setTimeout(() => ctl.abort(), 3000);
  const headers = token ? { 'X-Prezent-Token': token } : {};
  return fetch(url, { method: method || 'GET', headers, cache: 'no-store', signal: ctl.signal })
    .finally(() => clearTimeout(timer));
}

async function act(url) {
  if (!token) { showAuth(true, DENIED_REQUIRED); return; }
  try {
    const r = await api(url, 'POST');
    if (r.status === 401) { showAuth(true, DENIED_WRONG); setConn(false, 'Locked'); return; }
    if (!r.ok) throw new Error('HTTP ' + r.status);
    setBanner('');
    await refresh(true);
  } catch (e) {
    setConn(false, 'Offline');
    setBanner(LOST);
  }
}

async function fireSlide(itemId, idx) {
  selectedDeckItemId = itemId;
  userPinnedDeck = false;
  await act('/v1/item/' + encodeURIComponent(itemId) + '/slide/' + idx + '/live');
}

function selectDeckItem(itemId, switchToShow) {
  selectedDeckItemId = itemId;
  userPinnedDeck = true;
  if (switchToShow) switchTab('show');
  refresh(true);
}

async function sendStageMsg() {
  const input = document.getElementById('stageMsgInput');
  const txt = input.value.trim();
  await act('/v1/stage_message?text=' + encodeURIComponent(txt));
  input.value = '';
}

async function clearStageMsg() {
  document.getElementById('stageMsgInput').value = '';
  await act('/v1/stage_message?text=');
}

async function sendAlert() {
  const input = document.getElementById('alertInput');
  const txt = input.value.trim();
  if (!txt) return;
  const sec = document.getElementById('alertDur').value || '45';
  await act('/v1/message/fire?text=' + encodeURIComponent(txt) + '&seconds=' + encodeURIComponent(sec));
  input.value = '';
}

function switchTab(name) {
  document.querySelectorAll('nav.tabs button').forEach(b => {
    const active = b.dataset.tab === name;
    b.classList.toggle('active', active);
    b.setAttribute('aria-selected', active ? 'true' : 'false');
  });
  document.querySelectorAll('.tab-pane').forEach(p => {
    p.classList.toggle('active', p.id === 'pane-' + name);
  });
}

document.querySelectorAll('nav.tabs button').forEach(b => {
  b.addEventListener('click', () => switchTab(b.dataset.tab));
});

document.getElementById('tokenSaveBtn').addEventListener('click', () => {
  const val = document.getElementById('tokenInput').value.trim();
  if (!val) return;
  token = val;
  try { sessionStorage.setItem('prezentToken', token); } catch (e) {}
  document.getElementById('tokenInput').value = '';
  showAuth(false, '');
  refresh(true);
});

// Swipe left/right on Live Card to step slides
(function wireSwipe() {
  let sx = 0, sy = 0;
  const card = document.getElementById('liveCard');
  card.addEventListener('touchstart', e => {
    if (!e.touches.length) return;
    sx = e.touches[0].clientX;
    sy = e.touches[0].clientY;
  }, { passive: true });
  card.addEventListener('touchend', e => {
    if (!e.changedTouches.length) return;
    const dx = e.changedTouches[0].clientX - sx;
    const dy = e.changedTouches[0].clientY - sy;
    if (Math.abs(dx) > 48 && Math.abs(dx) > Math.abs(dy) * 1.4) {
      act(dx < 0 ? '/v1/slide/next' : '/v1/slide/previous');
    }
  }, { passive: true });
})();

// Keyboard shortcuts when opened on an iPad / laptop browser
document.addEventListener('keydown', e => {
  if (e.target && (e.target.tagName === 'INPUT' || e.target.tagName === 'TEXTAREA' || e.target.tagName === 'SELECT')) return;
  if (e.key === 'ArrowRight' || e.key === ' ') { e.preventDefault(); act('/v1/slide/next'); }
  else if (e.key === 'ArrowLeft') { e.preventDefault(); act('/v1/slide/previous'); }
  else if (e.key === 'b' || e.key === 'B') { e.preventDefault(); act('/v1/blackout/toggle'); }
});

function renderState(s) {
  lastState = s;
  const live = s.live || {};
  const sched = s.schedule || [];
  if (!userPinnedDeck) {
    if (live.item_id) selectedDeckItemId = live.item_id;
    else if (!selectedDeckItemId && s.deck_item_id) selectedDeckItemId = s.deck_item_id;
  } else if (selectedDeckItemId && !sched.some(i => i.item_id === selectedDeckItemId) && s.deck_item_id) {
    selectedDeckItemId = s.deck_item_id;
    userPinnedDeck = false;
  }

  // Live Card
  const card = document.getElementById('liveCard');
  const chip = document.getElementById('stateChip');
  const liveText = document.getElementById('liveText');
  const liveTitle = document.getElementById('liveTitle');
  const counter = document.getElementById('liveCounter');

  card.className = 'live-card';
  chip.className = 'state-chip';
  if (live.is_blackout) {
    card.classList.add('blackout');
    chip.classList.add('blackout');
    chip.textContent = 'BLACKOUT';
  } else if (live.is_logo) {
    card.classList.add('logo');
    chip.classList.add('logo');
    chip.textContent = 'LOGO';
  } else if (live.text) {
    card.classList.add('on-air');
    chip.classList.add('live');
    chip.textContent = live.group_label ? live.group_label.toUpperCase() : 'ON AIR';
  } else {
    chip.textContent = 'CLEAR';
  }

  liveTitle.textContent = live.item_title || (live.item_id ? live.item_id : 'No item live');
  counter.textContent = (live.slide_index >= 0 && live.slide_count > 0)
    ? ((live.slide_index + 1) + ' / ' + live.slide_count)
    : '';

  if (live.text) {
    liveText.className = 'live-text';
    liveText.textContent = live.text;
  } else {
    liveText.className = 'live-text empty';
    liveText.textContent = live.is_blackout ? 'Audience output is blacked out.' : (live.is_logo ? 'Showing logo screen.' : 'Output clear — tap any slide below to go live.');
  }

  const nextStrip = document.getElementById('nextStrip');
  if (live.next_text) {
    nextStrip.style.display = 'flex';
    document.getElementById('nextBody').textContent = (live.next_group ? live.next_group + ' · ' : '') + live.next_text.replace(/\s+/g, ' ');
  } else {
    nextStrip.style.display = 'none';
  }

  // Output toggles & dock Blackout state
  const media = s.media || {};
  const mediaCard = document.getElementById('mediaCard');
  if (media.has_media && media.is_video) {
    mediaCard.style.display = 'block';
    const kindChip = document.getElementById('mediaKindChip');
    kindChip.textContent = media.is_foreground ? 'FG VIDEO' : 'BG LOOP';
    kindChip.className = media.is_foreground ? 'state-chip logo' : 'state-chip';
    const rawPath = media.media_path || '';
    const fname = rawPath.split(/[\\/]/).pop() || 'Video';
    document.getElementById('mediaName').textContent = fname;
    const fmtSec = sec => {
      const n = Math.max(0, Math.floor(sec || 0));
      const m = Math.floor(n / 60);
      const r = n % 60;
      return String(m).padStart(2, '0') + ':' + String(r).padStart(2, '0');
    };
)HTML";
        s += R"HTML(    document.getElementById('mediaTime').textContent = fmtSec(media.position_sec) + ' / ' + fmtSec(media.duration_sec);
    const playBtn = document.getElementById('btnMediaPlay');
    playBtn.textContent = media.is_playing ? 'Pause' : 'Play';
    playBtn.className = media.is_playing ? 'btn sm primary' : 'btn sm amber';
    const muteBtn = document.getElementById('btnMediaMute');
    muteBtn.textContent = media.is_muted ? 'Muted' : 'Audio';
    muteBtn.className = media.is_muted ? 'btn sm active-amber' : 'btn sm';
  } else {
    mediaCard.style.display = 'none';
  }

  const btnB = document.getElementById('btnBlackout');
  const dockB = document.getElementById('dockBlackout');
  btnB.className = live.is_blackout ? 'btn active-amber' : 'btn';
  dockB.className = live.is_blackout ? 'btn amber blackout-dock' : 'btn blackout-dock';
  document.getElementById('btnLogo').className = live.is_logo ? 'btn active-toggle' : 'btn';
  document.getElementById('btnStageOnly').className = live.stage_only ? 'btn active-toggle' : 'btn';

  // Schedule Strip + Schedule Tab
  document.getElementById('schedCountLabel').textContent = sched.length + (sched.length === 1 ? ' item' : ' items');
  document.getElementById('schedTabCount').textContent = sched.length + (sched.length === 1 ? ' item' : ' items');
  const schedKey = JSON.stringify([sched, s.deck_item_id, live.item_id]);
  if (lastKeys.sched !== schedKey) {
    lastKeys.sched = schedKey;
    const strip = document.getElementById('schedStrip');
    const list = document.getElementById('schedList');
    strip.innerHTML = '';
    list.innerHTML = '';
    if (!sched.length) {
      strip.innerHTML = '<div class="empty-note" style="width:100%;">No items in the active schedule.</div>';
      list.innerHTML = '<div class="empty-note">Add songs, scripture, or presentations in Prezent to see them here.</div>';
    } else {
      for (const item of sched) {
        const isLiveItem = item.item_id === live.item_id;
        const isSelected = item.item_id === s.deck_item_id;
        const p = document.createElement('button');
        p.className = 'sched-pill' + (isSelected ? ' selected' : '');
        if (isLiveItem) {
          const d = document.createElement('span');
          d.className = 'live-dot';
          p.appendChild(d);
        }
        const sp = document.createElement('span');
        sp.textContent = item.title || 'Untitled';
        p.appendChild(sp);
        p.onclick = () => selectDeckItem(item.item_id, false);
        strip.appendChild(p);

        const row = document.createElement('div');
        row.className = 'sched-row' + (isLiveItem ? ' is-live' : '');
        const mainBtn = document.createElement('button');
        mainBtn.className = 'sched-row-main';
        mainBtn.onclick = () => selectDeckItem(item.item_id, true);
        const t = document.createElement('div');
        t.className = 'sched-row-title';
        t.textContent = (item.index + 1) + '. ' + (item.title || 'Untitled');
        const sub = document.createElement('div');
        sub.className = 'sched-row-sub num';
        sub.textContent = (item.kind ? item.kind.toUpperCase() + ' · ' : '') + item.slide_count + ' slide' + (item.slide_count === 1 ? '' : 's') + (isLiveItem ? ' · LIVE' : '');
        mainBtn.appendChild(t);
        mainBtn.appendChild(sub);
        row.appendChild(mainBtn);

        const goBtn = document.createElement('button');
        goBtn.className = isLiveItem ? 'btn sm primary' : 'btn sm';
        goBtn.textContent = 'Go';
        goBtn.onclick = () => fireSlide(item.item_id, 0);
        row.appendChild(goBtn);
        list.appendChild(row);
      }
    }
  }

  // Slide Deck Grid
  const deckSlides = s.deck_slides || [];
  const deckItem = sched.find(i => i.item_id === s.deck_item_id);
  document.getElementById('deckHeading').textContent = deckItem ? deckItem.title : 'Slides';
  const deckKey = JSON.stringify([s.deck_item_id, deckSlides, live.item_id, live.slide_index]);
  if (lastKeys.deck !== deckKey) {
    lastKeys.deck = deckKey;
    const grid = document.getElementById('slideGrid');
    grid.innerHTML = '';
    if (!deckSlides.length) {
      grid.innerHTML = '<div class="empty-note" style="grid-column:1/-1;">Select a schedule item above to view its slides.</div>';
    } else {
      for (const sl of deckSlides) {
        const isLiveSlide = (s.deck_item_id === live.item_id && sl.index === live.slide_index);
        const b = document.createElement('button');
        b.className = 'slide-btn' + (isLiveSlide ? ' is-live' : '');
        b.onclick = () => fireSlide(s.deck_item_id, sl.index);

        const top = document.createElement('div');
        top.className = 'slide-top';
        const grp = document.createElement('span');
        grp.className = 'slide-grp';
        const dot = document.createElement('span');
        dot.className = 'grp-dot';
        dot.style.background = /^#[0-9a-fA-F]{6}$/.test(sl.group_color || '') ? sl.group_color : '#22d3ee';
        grp.appendChild(dot);
        grp.appendChild(document.createTextNode(sl.group_label || ('Slide ' + (sl.index + 1))));

        const idx = document.createElement('span');
        idx.className = 'slide-idx num';
        idx.textContent = isLiveSlide ? 'LIVE' : String(sl.index + 1);

        top.appendChild(grp);
        top.appendChild(idx);

        const body = document.createElement('div');
        body.className = 'slide-snippet';
        body.textContent = sl.text || '(Blank slide)';

        b.appendChild(top);
        b.appendChild(body);
        grid.appendChild(b);
      }
    }
  }

  // Looks, Macros, Props
  const looks = s.looks || [];
  const looksKey = JSON.stringify(looks);
  if (lastKeys.looks !== looksKey) {
    lastKeys.looks = looksKey;
    const box = document.getElementById('looksBox');
    box.innerHTML = '';
    for (const l of looks) {
      const b = document.createElement('button');
      b.className = l.is_active ? 'btn active-toggle' : 'btn';
      b.textContent = l.name;
      b.onclick = () => act('/v1/look/' + encodeURIComponent(l.id) + '/trigger');
      box.appendChild(b);
    }
    if (!looks.length) box.innerHTML = '<div class="empty-note" style="grid-column:1/-1;">No looks configured.</div>';
  }

  const macros = s.macros || [];
  const macrosKey = JSON.stringify(macros);
  if (lastMacrosKey !== macrosKey) {
    lastMacrosKey = macrosKey;
    const box = document.getElementById('macrosBox');
    box.innerHTML = '';
    for (const m of macros) {
      const b = document.createElement('button');
      b.className = 'btn';
      const dot = document.createElement('span');
      dot.className = 'grp-dot';
      dot.style.background = /^#[0-9a-fA-F]{6}$/.test(m.color || '') ? m.color : '#22d3ee';
      b.appendChild(dot);
      b.appendChild(document.createTextNode(m.name));
      b.onclick = () => act('/v1/macro/' + encodeURIComponent(m.id) + '/trigger');
      box.appendChild(b);
    }
    if (!macros.length) box.innerHTML = '<div class="empty-note" style="grid-column:1/-1;">No macros configured.</div>';
  }

  const props = s.props || [];
  const propsKey = JSON.stringify(props);
  if (lastKeys.props !== propsKey) {
    lastKeys.props = propsKey;
    const box = document.getElementById('propsBox');
    box.innerHTML = '';
    for (const pr of props) {
      const b = document.createElement('button');
      b.className = pr.active ? 'btn active-toggle' : 'btn';
      b.textContent = pr.name + (pr.active ? ' · ON' : '');
)HTML";
        s += R"HTML(      b.onclick = () => act('/v1/prop/' + encodeURIComponent(pr.id) + '/toggle');
      box.appendChild(b);
    }
    if (!props.length) box.innerHTML = '<div class="empty-note" style="grid-column:1/-1;">No props configured.</div>';
  }

  // Stage Timers & Messages
  document.getElementById('clockLabel').textContent = s.clock || '--:--';
  const timers = s.timers || [];
  const timersKey = JSON.stringify(timers);
  if (lastKeys.timers !== timersKey) {
    lastKeys.timers = timersKey;
    const box = document.getElementById('timersBox');
    box.innerHTML = '';
    if (!timers.length) {
      box.innerHTML = '<div class="empty-note">No timers configured.</div>';
    } else {
      for (const t of timers) {
        const cardEl = document.createElement('div');
        cardEl.className = 'panel-box';
        const row = document.createElement('div');
        row.className = 'timer-row';
        const nm = document.createElement('div');
        nm.className = 'timer-name';
        nm.textContent = t.name;
        const val = document.createElement('div');
        val.className = 'timer-val num' + (t.overrun ? ' overrun' : '');
        val.textContent = t.time || '00:00';
        row.appendChild(nm);
        row.appendChild(val);

        const ctrls = document.createElement('div');
        ctrls.className = 'grid-3';
        const bStart = document.createElement('button');
        bStart.className = t.state === 'running' ? 'btn sm active-toggle' : 'btn sm';
        bStart.textContent = 'Start';
        bStart.onclick = () => act('/v1/timer/' + encodeURIComponent(t.id) + '/start');
        const bPause = document.createElement('button');
        bPause.className = t.state === 'paused' ? 'btn sm active-amber' : 'btn sm';
        bPause.textContent = 'Pause';
        bPause.onclick = () => act('/v1/timer/' + encodeURIComponent(t.id) + '/pause');
        const bReset = document.createElement('button');
        bReset.className = 'btn sm';
        bReset.textContent = 'Reset';
        bReset.onclick = () => act('/v1/timer/' + encodeURIComponent(t.id) + '/reset');
        ctrls.appendChild(bStart);
        ctrls.appendChild(bPause);
        ctrls.appendChild(bReset);

        cardEl.appendChild(row);
        cardEl.appendChild(ctrls);
        box.appendChild(cardEl);
      }
    }
  }

  const curStage = document.getElementById('curStageMsg');
  if (s.stage_message) {
    curStage.style.display = 'block';
    curStage.textContent = 'Showing on stage: ' + s.stage_message;
  } else {
    curStage.style.display = 'none';
  }
  const curAlert = document.getElementById('curAlertMsg');
  if (live.active_message) {
    curAlert.style.display = 'block';
    curAlert.textContent = 'Live alert: ' + live.active_message;
  } else {
    curAlert.style.display = 'none';
  }
}

async function refresh(force) {
  if (!token) {
    setConn(false, 'Unpaired');
    showAuth(true, DENIED_REQUIRED);
    return;
  }
  try {
    const q = (userPinnedDeck && selectedDeckItemId) ? ('?item_id=' + encodeURIComponent(selectedDeckItemId)) : '';
    const r = await api('/v1/state' + q, 'GET');
    if (r.status === 401) {
      setConn(false, 'Locked');
      showAuth(true, DENIED_WRONG);
      return;
    }
    if (!r.ok) throw new Error('HTTP ' + r.status);
    const s = await r.json();
    showAuth(false, '');
    setConn(true, s.primary_timer && s.primary_timer !== '00:00' ? s.primary_timer : 'Connected');
    setBanner('');
    renderState(s);
  } catch (e) {
    setConn(false, 'Offline');
    if (lastState || force) setBanner(LOST);
  }
}

(async function loop() {
  await refresh(false);
  pollTimer = setTimeout(loop, 450);
})();
</script>
</body>
</html>
)HTML";
        return s;
    }();
    return doc;
}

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

const char* StageServer::stage_html() { return stage_html_doc().c_str(); }
const char* StageServer::remote_html() { return remote_html_doc().c_str(); }
const char* StageServer::captions_html() { return kCaptionsHtml; }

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
