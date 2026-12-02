#include "ecosystem/web_lyric_extractor.hpp"
#include "ecosystem/song_providers.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <vector>

namespace prezent::ecosystem {

namespace {

void write_cstr(char* dst, size_t cap, std::string_view src) {
    if (!dst || cap == 0) return;
    const size_t n = std::min(cap - 1, src.size());
    std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

std::string trim(std::string_view s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return std::string(s.substr(a, b - a));
}

std::string to_lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::string collapse_spaces(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    bool prev_sp = false;
    for (char c : s) {
        const bool sp = (c == ' ' || c == '\t' || c == '\r');
        if (sp) {
            if (!prev_sp && !out.empty()) out.push_back(' ');
            prev_sp = true;
        } else {
            out.push_back(c);
            prev_sp = false;
        }
    }
    if (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

void append_utf8_codepoint(std::string& out, uint32_t cp) {
    // Normalize typographic punctuation to crisp ASCII where appropriate for lyrics
    if (cp == 0x2018 || cp == 0x2019 || cp == 0x02BC) { out.push_back('\''); return; }
    if (cp == 0x201C || cp == 0x201D) { out.push_back('"'); return; }
    if (cp == 0x2013 || cp == 0x2014) { out.push_back('-'); return; }
    if (cp == 0x00A0) { out.push_back(' '); return; }
    if (cp == 0x2026) { out.append("..."); return; }

    if (cp < 0x80) {
        if (cp >= 0x20 || cp == '\n' || cp == '\t') out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

std::string decode_html_entities(std::string_view in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '&') {
            const size_t semi = in.find(';', i + 1);
            if (semi != std::string_view::npos && semi - i <= 12) {
                const std::string_view ent = in.substr(i + 1, semi - i - 1);
                if (ent == "amp") { out.push_back('&'); i = semi; continue; }
                if (ent == "lt") { out.push_back('<'); i = semi; continue; }
                if (ent == "gt") { out.push_back('>'); i = semi; continue; }
                if (ent == "quot") { out.push_back('"'); i = semi; continue; }
                if (ent == "apos") { out.push_back('\''); i = semi; continue; }
                if (ent == "nbsp") { out.push_back(' '); i = semi; continue; }
                if (ent == "ldquo" || ent == "rdquo") { out.push_back('"'); i = semi; continue; }
                if (ent == "lsquo" || ent == "rsquo") { out.push_back('\''); i = semi; continue; }
                if (ent == "mdash" || ent == "ndash") { out.push_back('-'); i = semi; continue; }
                if (ent == "hellip") { out.append("..."); i = semi; continue; }
                if (ent == "copy") { out.append("©"); i = semi; continue; }
                if (ent.size() >= 2 && ent[0] == '#') {
                    uint32_t cp = 0;
                    bool valid = false;
                    if ((ent[1] == 'x' || ent[1] == 'X') && ent.size() >= 3) {
                        valid = true;
                        for (size_t k = 2; k < ent.size(); ++k) {
                            const char c = ent[k];
                            if (c >= '0' && c <= '9') cp = (cp << 4) | static_cast<uint32_t>(c - '0');
                            else if (c >= 'a' && c <= 'f') cp = (cp << 4) | static_cast<uint32_t>(10 + c - 'a');
                            else if (c >= 'A' && c <= 'F') cp = (cp << 4) | static_cast<uint32_t>(10 + c - 'A');
                            else { valid = false; break; }
                        }
                    } else {
                        valid = true;
                        for (size_t k = 1; k < ent.size(); ++k) {
                            const char c = ent[k];
                            if (c >= '0' && c <= '9') cp = cp * 10 + static_cast<uint32_t>(c - '0');
                            else { valid = false; break; }
                        }
                    }
                    if (valid && cp > 0 && cp <= 0x10FFFF) {
                        append_utf8_codepoint(out, cp);
                        i = semi;
                        continue;
                    }
                }
            }
        }
        out.push_back(in[i]);
    }
    return out;
}

bool is_private_or_loopback_host(std::string_view host) {
    const std::string low = to_lower(host);
    if (low.empty()) return true;
    if (low == "localhost" || low == "0.0.0.0" || low == "::1" || low == "[::1]") return true;
    if (low.rfind("127.", 0) == 0) return true;
    if (low.rfind("10.", 0) == 0) return true;
    if (low.rfind("192.168.", 0) == 0) return true;
    if (low.rfind("169.254.", 0) == 0) return true;
    if (low.rfind("172.", 0) == 0) {
        const size_t dot2 = low.find('.', 4);
        if (dot2 != std::string::npos) {
            const int second = std::atoi(low.substr(4, dot2 - 4).c_str());
            if (second >= 16 && second <= 31) return true;
        }
    }
    if (low.size() >= 6 && low.substr(low.size() - 6) == ".local") return true;
    return false;
}

std::string color_for_section(std::string_view label) {
    const std::string low = to_lower(label);
    if (low.find("chorus") != std::string::npos) return "#0D9488";
    if (low.find("bridge") != std::string::npos) return "#7C3AED";
    if (low.find("pre") != std::string::npos) return "#0284C7";
    if (low.find("tag") != std::string::npos || low.find("ending") != std::string::npos || low.find("outro") != std::string::npos)
        return "#E11D48";
    return "#4F46E5";
}

// Normalizes a candidate section header line (e.g. "[Verse 1]", "V1:", "PRE-CHORUS", "(Bridge)")
// Returns canonical label if recognized, or empty string otherwise.
std::string canonicalize_section_header(std::string_view raw_line) {
    std::string s = trim(raw_line);
    if (s.empty() || s.size() > 48) return {};

    // Strip surrounding brackets / parens / trailing colon
    if ((s.front() == '[' && s.back() == ']') || (s.front() == '(' && s.back() == ')')) {
        s = trim(std::string_view(s).substr(1, s.size() - 2));
    }
    if (!s.empty() && s.back() == ':') {
        s.pop_back();
        s = trim(s);
    }
    if (s.empty()) return {};

    // Drop Genius-style performer suffix after colon, e.g. "Verse 1: Brandon Lake" -> "Verse 1"
    const size_t colon = s.find(':');
    if (colon != std::string::npos) {
        const std::string before = trim(std::string_view(s).substr(0, colon));
        if (!before.empty() && before.size() <= 24) {
            s = before;
        }
    }

    const std::string low = to_lower(s);

    // Shorthand V1 / C1 / B1 / PC1
    if (low.size() >= 2 && low.size() <= 4 && std::isdigit(static_cast<unsigned char>(low[1]))) {
        if (low[0] == 'v') return "Verse " + s.substr(1);
        if (low[0] == 'c') return "Chorus " + s.substr(1);
        if (low[0] == 'b') return "Bridge " + s.substr(1);
    }
    if (low.rfind("pc", 0) == 0 && (low.size() == 2 || std::isdigit(static_cast<unsigned char>(low[2])))) {
        return low.size() == 2 ? "Pre-Chorus" : ("Pre-Chorus " + s.substr(2));
    }

    struct Mapping { const char* prefix; const char* canonical; };
    static constexpr Mapping kMap[] = {
        {"pre-chorus", "Pre-Chorus"},
        {"pre chorus", "Pre-Chorus"},
        {"prechorus",  "Pre-Chorus"},
        {"verse",      "Verse"},
        {"chorus",     "Chorus"},
        {"bridge",     "Bridge"},
        {"refrain",    "Chorus"},
        {"tag",        "Tag"},
        {"ending",     "Ending"},
        {"outro",      "Outro"},
        {"intro",      "Intro"},
        {"interlude",  "Interlude"},
        {"vamp",       "Vamp"},
        {"channel",    "Channel"},
        {"misc",       "Misc"}
    };

    for (const auto& m : kMap) {
        const size_t plen = std::strlen(m.prefix);
        if (low.rfind(m.prefix, 0) == 0) {
            if (low.size() == plen) return m.canonical;
            const char next = low[plen];
            if (next == ' ' || std::isdigit(static_cast<unsigned char>(next))) {
                const std::string rest = trim(std::string_view(s).substr(plen));
                // Ensure rest is a number or short suffix like "1", "2A", "B"
                if (rest.size() <= 6) {
                    return rest.empty() ? std::string(m.canonical) : (std::string(m.canonical) + " " + rest);
                }
            }
        }
    }
    return {};
}

bool is_chord_token(std::string_view tok) {
    if (tok.empty() || tok.size() > 11) return false;
    // Strip optional parens around a passing chord e.g. "(G/B)"
    if (tok.size() >= 3 && tok.front() == '(' && tok.back() == ')') {
        tok = tok.substr(1, tok.size() - 2);
    }
    if (tok.empty()) return false;
    const char root = tok[0];
    if (root < 'A' || root > 'G') return false;
    size_t i = 1;
    if (i < tok.size() && (tok[i] == '#' || tok[i] == 'b')) ++i;

    auto consume = [&](std::string_view lit) {
        if (tok.substr(i, lit.size()) == lit) { i += lit.size(); return true; }
        return false;
    };

    // Quality
    (void)(consume("maj") || consume("min") || consume("dim") || consume("aug") ||
           consume("sus") || consume("add") || consume("m") || consume("M"));
    // Extension digits (2, 4, 5, 6, 7, 9, 11, 13) + optional sus/add suffix
    while (i < tok.size() && std::isdigit(static_cast<unsigned char>(tok[i]))) ++i;
    (void)(consume("sus") || consume("add") || consume("maj") || consume("dim"));
    while (i < tok.size() && std::isdigit(static_cast<unsigned char>(tok[i]))) ++i;

    // Optional slash bass note e.g. /F# or /B
    if (i < tok.size() && tok[i] == '/') {
        ++i;
        if (i >= tok.size() || tok[i] < 'A' || tok[i] > 'G') return false;
        ++i;
        if (i < tok.size() && (tok[i] == '#' || tok[i] == 'b')) ++i;
    }
    return i == tok.size();
}

// Detects a standalone guitar-chord line above lyrics (e.g. "G   D/F#   Em7   C2")
bool is_chord_only_line(std::string_view line) {
    std::istringstream iss{std::string(line)};
    std::string tok;
    int total = 0;
    int chord_hits = 0;
    int complex_hits = 0;
    while (iss >> tok) {
        if (tok == "|" || tok == "-" || tok == "/" || tok == "x2" || tok == "x4" || tok == "N.C.") continue;
        ++total;
        if (is_chord_token(tok)) {
            ++chord_hits;
            if (tok.size() >= 2 && tok != "Am") ++complex_hits;
        }
    }
    if (total == 0 || chord_hits != total) return false;
    // Avoid stripping a 1-word lyric like "A" or "Am" unless it's a true multi-char chord like "G7" or "F#m"
    if (total == 1) return complex_hits >= 1;
    // Two or more pure chord tokens (e.g. "G D Em C" or "C F") with at least one non-"A" token
    return true;
}

// Strips inline ChordPro bracketed chords like [G], [D/F#], [Cadd9] while preserving non-chord brackets
std::string strip_inline_chords(std::string_view line) {
    std::string out;
    out.reserve(line.size());
    size_t i = 0;
    while (i < line.size()) {
        if (line[i] == '[') {
            const size_t close = line.find(']', i + 1);
            if (close != std::string_view::npos) {
                const std::string_view inside = line.substr(i + 1, close - i - 1);
                if (is_chord_token(inside)) {
                    i = close + 1;
                    continue;
                }
            }
        }
        out.push_back(line[i++]);
    }
    return collapse_spaces(out);
}

bool is_web_noise_line(std::string_view line) {
    const std::string low = to_lower(trim(line));
    if (low.empty()) return false;
    static constexpr const char* kNoiseExactOrPrefix[] = {
        "you might also like",
        "embed",
        "submit corrections",
        "writer(s):",
        "thanks to ",
        "privacy policy",
        "cookie policy",
        "terms of service",
        "terms of use",
        "all rights reserved",
        "related songs",
        "advertisement",
        "sign up for",
        "log in",
        "sign in",
        "share on ",
        "print lyrics",
        "download pdf"
    };
    for (const char* p : kNoiseExactOrPrefix) {
        if (low.rfind(p, 0) == 0) return true;
    }
    if (low.rfind("see ", 0) == 0 && low.find(" live") != std::string::npos && low.find("ticket") != std::string::npos) {
        return true;
    }
    return false;
}

std::string strip_genius_embed_suffix(std::string line) {
    // Genius appends "<digits>Embed" or "Embed" to the very last lyric line
    const std::string low = to_lower(line);
    if (low.size() >= 5 && low.substr(low.size() - 5) == "embed") {
        size_t cut = line.size() - 5;
        while (cut > 0 && std::isdigit(static_cast<unsigned char>(line[cut - 1]))) --cut;
        return trim(std::string_view(line).substr(0, cut));
    }
    return line;
}

// Strips <tag ...>...</tag> blocks case-insensitively
std::string remove_tag_blocks(std::string_view html, std::string_view tag_name) {
    const std::string lower_html = to_lower(html);
    const std::string open_needle = "<" + std::string(tag_name);
    const std::string close_needle = "</" + std::string(tag_name);

    std::string out;
    out.reserve(html.size());
    size_t pos = 0;
    while (pos < html.size()) {
        const size_t open = lower_html.find(open_needle, pos);
        if (open == std::string::npos) {
            out.append(html.substr(pos));
            break;
        }
        // Verify tag boundary after tag_name
        const size_t after = open + open_needle.size();
        if (after < lower_html.size() &&
            !std::isspace(static_cast<unsigned char>(lower_html[after])) &&
            lower_html[after] != '>' && lower_html[after] != '/') {
            out.append(html.substr(pos, after - pos));
            pos = after;
            continue;
        }
        out.append(html.substr(pos, open - pos));
        const size_t close = lower_html.find(close_needle, after);
        if (close == std::string::npos) break;
        const size_t close_gt = lower_html.find('>', close + close_needle.size());
        if (close_gt == std::string::npos) break;
        pos = close_gt + 1;
    }
    return out;
}

std::string html_fragment_to_text(std::string_view fragment, bool preserve_newlines = false) {
    std::string clean = remove_tag_blocks(fragment, "script");
    clean = remove_tag_blocks(clean, "style");
    clean = remove_tag_blocks(clean, "noscript");
    clean = remove_tag_blocks(clean, "svg");
    clean = remove_tag_blocks(clean, "button");
    clean = remove_tag_blocks(clean, "select");
    clean = remove_tag_blocks(clean, "textarea");

    std::string out;
    out.reserve(clean.size());
    int pre_depth = preserve_newlines ? 1 : 0;

    size_t i = 0;
    while (i < clean.size()) {
        if (clean[i] == '<') {
            // Skip HTML comments <!-- ... -->
            if (clean.compare(i, 4, "<!--") == 0) {
                const size_t end_c = clean.find("-->", i + 4);
                i = (end_c == std::string::npos) ? clean.size() : (end_c + 3);
                continue;
            }
            const size_t gt = clean.find('>', i + 1);
            if (gt == std::string::npos) break;

            std::string_view raw_tag = std::string_view(clean).substr(i + 1, gt - i - 1);
            const bool is_closing = (!raw_tag.empty() && raw_tag[0] == '/');
            if (is_closing) raw_tag.remove_prefix(1);
            size_t t_end = 0;
            while (t_end < raw_tag.size() && (std::isalnum(static_cast<unsigned char>(raw_tag[t_end])))) ++t_end;
            const std::string tag = to_lower(raw_tag.substr(0, t_end));

            if (tag == "pre") {
                if (is_closing) pre_depth = std::max(0, pre_depth - 1);
                else ++pre_depth;
                out.push_back('\n');
            } else if (tag == "br") {
                out.push_back('\n');
            } else if (tag == "p" || tag == "div" || tag == "li" || tag == "tr" ||
                       tag == "section" || tag == "article" || tag == "blockquote" ||
                       tag == "h1" || tag == "h2" || tag == "h3" || tag == "h4" || tag == "h5" || tag == "h6") {
                if (is_closing) {
                    if (tag == "p" || tag == "blockquote") out.append("\n\n");
                    else if (!out.empty() && out.back() != '\n') out.push_back('\n');
                } else if (!out.empty() && out.back() != '\n') {
                    out.push_back('\n');
                }
            }
            i = gt + 1;
            continue;
        }
        const char ch = clean[i++];
        // Outside <pre>, raw HTML source newlines are whitespace (standard browser HTML whitespace collapsing)
        if ((ch == '\n' || ch == '\r') && pre_depth == 0) {
            out.push_back(' ');
        } else {
            out.push_back(ch);
        }
    }

    const std::string decoded = decode_html_entities(out);

    // Clean per-line whitespace and collapse 3+ blank lines to 1 blank line
    std::istringstream iss{decoded};
    std::string line;
    std::ostringstream result;
    int blank_run = 0;
    bool emitted_any = false;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::string cleaned = strip_genius_embed_suffix(collapse_spaces(line));
        if (cleaned.empty()) {
            ++blank_run;
            continue;
        }
        if (is_web_noise_line(cleaned)) continue;

        if (emitted_any) {
            result << (blank_run >= 1 ? "\n\n" : "\n");
        }
        result << cleaned;
        emitted_any = true;
        blank_run = 0;
    }
    return result.str();
}

// Finds balanced closing tag </tag> starting right after the opening tag's '>'.
size_t find_matching_close_tag(std::string_view lower_html, size_t content_start, std::string_view tag_name) {
    const std::string open_tok = "<" + std::string(tag_name);
    const std::string close_tok = "</" + std::string(tag_name);
    int depth = 1;
    size_t pos = content_start;
    while (pos < lower_html.size() && depth > 0) {
        const size_t next_lt = lower_html.find('<', pos);
        if (next_lt == std::string_view::npos) break;
        if (lower_html.compare(next_lt, 4, "<!--") == 0) {
            const size_t end_c = lower_html.find("-->", next_lt + 4);
            pos = (end_c == std::string_view::npos) ? lower_html.size() : (end_c + 3);
            continue;
        }
        if (lower_html.compare(next_lt, close_tok.size(), close_tok) == 0) {
            const size_t after = next_lt + close_tok.size();
            if (after < lower_html.size() &&
                (lower_html[after] == '>' || std::isspace(static_cast<unsigned char>(lower_html[after])))) {
                if (--depth == 0) return next_lt;
            }
        } else if (lower_html.compare(next_lt, open_tok.size(), open_tok) == 0) {
            const size_t after = next_lt + open_tok.size();
            if (after < lower_html.size() &&
                (lower_html[after] == '>' || std::isspace(static_cast<unsigned char>(lower_html[after])))) {
                // Check not self-closing />
                const size_t gt = lower_html.find('>', after);
                if (gt != std::string_view::npos && gt > after && lower_html[gt - 1] != '/') {
                    ++depth;
                }
            }
        }
        pos = next_lt + 1;
    }
    return std::string_view::npos;
}

std::string extract_attr_value(std::string_view tag_inner, std::string_view attr_name) {
    const std::string low = to_lower(tag_inner);
    const std::string needle = to_lower(attr_name) + "=";
    size_t p = low.find(needle);
    while (p != std::string::npos) {
        if (p == 0 || std::isspace(static_cast<unsigned char>(low[p - 1]))) {
            size_t v = p + needle.size();
            if (v >= tag_inner.size()) return {};
            const char q = tag_inner[v];
            if (q == '"' || q == '\'') {
                const size_t end = tag_inner.find(q, v + 1);
                if (end != std::string_view::npos) {
                    return decode_html_entities(tag_inner.substr(v + 1, end - v - 1));
                }
            } else {
                size_t end = v;
                while (end < tag_inner.size() && !std::isspace(static_cast<unsigned char>(tag_inner[end]))) ++end;
                return decode_html_entities(tag_inner.substr(v, end - v));
            }
        }
        p = low.find(needle, p + needle.size());
    }
    return {};
}

std::string extract_simple_tag_text(std::string_view html, std::string_view tag_name) {
    const std::string low = to_lower(html);
    const std::string open = "<" + std::string(tag_name);
    const std::string close = "</" + std::string(tag_name);
    size_t pos = 0;
    while ((pos = low.find(open, pos)) != std::string::npos) {
        const size_t after = pos + open.size();
        if (after < low.size() && (low[after] == '>' || std::isspace(static_cast<unsigned char>(low[after])))) {
            const size_t gt = low.find('>', after);
            if (gt == std::string::npos) break;
            const size_t end = low.find(close, gt + 1);
            if (end == std::string::npos) break;
            return collapse_spaces(html_fragment_to_text(html.substr(gt + 1, end - gt - 1)));
        }
        pos = after;
    }
    return {};
}

std::string extract_meta_content(std::string_view html, std::string_view key_val) {
    const std::string low = to_lower(html);
    const std::string target = to_lower(key_val);
    size_t pos = 0;
    while ((pos = low.find("<meta", pos)) != std::string::npos) {
        const size_t gt = low.find('>', pos + 5);
        if (gt == std::string::npos) break;
        const std::string_view tag = html.substr(pos + 5, gt - (pos + 5));
        const std::string prop = to_lower(extract_attr_value(tag, "property"));
        const std::string name = to_lower(extract_attr_value(tag, "name"));
        if (prop == target || name == target) {
            return trim(extract_attr_value(tag, "content"));
        }
        pos = gt + 1;
    }
    return {};
}

// Lightweight JSON string value extractor for JSON-LD blocks
std::string parse_json_string_at(std::string_view s, size_t& pos) {
    while (pos < s.size() && s[pos] != '"') ++pos;
    if (pos >= s.size()) return {};
    ++pos;
    std::string out;
    while (pos < s.size()) {
        const char c = s[pos++];
        if (c == '\\' && pos < s.size()) {
            const char e = s[pos++];
            if (e == 'n') out.push_back('\n');
            else if (e == 'r') {}
            else if (e == 't') out.push_back(' ');
            else if (e == 'u' && pos + 4 <= s.size()) {
                uint32_t cp = 0;
                bool ok = true;
                for (int k = 0; k < 4; ++k) {
                    const char h = s[pos + static_cast<size_t>(k)];
                    if (h >= '0' && h <= '9') cp = (cp << 4) | static_cast<uint32_t>(h - '0');
                    else if (h >= 'a' && h <= 'f') cp = (cp << 4) | static_cast<uint32_t>(10 + h - 'a');
                    else if (h >= 'A' && h <= 'F') cp = (cp << 4) | static_cast<uint32_t>(10 + h - 'A');
                    else { ok = false; break; }
                }
                if (ok) append_utf8_codepoint(out, cp);
                pos += 4;
            } else {
                out.push_back(e);
            }
        } else if (c == '"') {
            return out;
        } else {
            out.push_back(c);
        }
    }
    return out;
}

std::string find_json_string_field(std::string_view json, std::string_view key) {
    const std::string needle = "\"" + std::string(key) + "\"";
    size_t pos = 0;
    while ((pos = json.find(needle, pos)) != std::string_view::npos) {
        size_t p = json.find(':', pos + needle.size());
        if (p == std::string_view::npos) return {};
        ++p;
        while (p < json.size() && std::isspace(static_cast<unsigned char>(json[p]))) ++p;
        if (p < json.size() && json[p] == '"') {
            return parse_json_string_at(json, p);
        }
        pos += needle.size();
    }
    return {};
}

// Scores an extracted text candidate on how closely it resembles song lyrics
int score_lyric_candidate(std::string_view text, size_t anchor_chars) {
    if (text.size() < 40) return -1000;
    std::istringstream iss{std::string(text)};
    std::string line;
    int good_lines = 0;
    int very_long_lines = 0;
    int section_headers = 0;
    int noise_hits = 0;
    int total_lines = 0;

    while (std::getline(iss, line)) {
        const std::string t = trim(line);
        if (t.empty()) continue;
        ++total_lines;

        if (!canonicalize_section_header(t).empty()) {
            ++section_headers;
            continue;
        }
        if (is_web_noise_line(t)) {
            ++noise_hits;
            continue;
        }
        bool has_alpha = false;
        for (unsigned char c : t) {
            if (std::isalpha(c)) { has_alpha = true; break; }
        }
        if (!has_alpha) continue;

        if (t.size() >= 8 && t.size() <= 92) {
            ++good_lines;
        } else if (t.size() > 145) {
            ++very_long_lines;
        }
    }

    if (good_lines < 4) return -500;

    // Link density penalty: navigation menus & song lists are mostly <a> text
    const double link_ratio = text.empty() ? 1.0 : static_cast<double>(anchor_chars) / static_cast<double>(text.size());
    int score = good_lines * 4 + section_headers * 16 - very_long_lines * 8 - noise_hits * 22;
    if (link_ratio > 0.45) score -= 120;
    else if (link_ratio > 0.25) score -= 40;
    if (total_lines > 220) score -= 40; // Probably whole-page wrapper div
    return score;
}

size_t count_anchor_text_chars(std::string_view fragment) {
    const std::string low = to_lower(fragment);
    size_t total = 0;
    size_t pos = 0;
    while ((pos = low.find("<a", pos)) != std::string::npos) {
        const size_t after = pos + 2;
        if (after < low.size() && (low[after] == '>' || std::isspace(static_cast<unsigned char>(low[after])))) {
            const size_t gt = low.find('>', after);
            if (gt == std::string::npos) break;
            const size_t end = low.find("</a>", gt + 1);
            if (end == std::string::npos) break;
            total += html_fragment_to_text(fragment.substr(gt + 1, end - gt - 1)).size();
            pos = end + 4;
            continue;
        }
        pos = after;
    }
    return total;
}

void clean_title_and_author(std::string& title, std::string& author) {
    title = collapse_spaces(title);
    author = collapse_spaces(author);

    // Strip common site suffixes like " | Genius Lyrics", " - AZLyrics.com", " Lyrics | WorshipTogether"
    static constexpr const char* kSuffixes[] = {
        " | genius lyrics",
        " lyrics | genius",
        " | genius",
        " - azlyrics.com",
        " - azlyrics",
        " | azlyrics",
        " | worshiptogether.com",
        " | worshiptogether",
        " | hymnary.org",
        " | praisecharts",
        " | songselect",
        " | lyrics.com",
        " - lyrics.com",
        " | musixmatch",
        " lyrics"
    };
    bool stripped = true;
    while (stripped) {
        stripped = false;
        const std::string low = to_lower(title);
        for (const char* suf : kSuffixes) {
            const size_t slen = std::strlen(suf);
            if (low.size() > slen + 2 && low.compare(low.size() - slen, slen, suf) == 0) {
                title = trim(std::string_view(title).substr(0, title.size() - slen));
                stripped = true;
                break;
            }
        }
    }

    // Handle "Artist - Song Title" or "Artist – Song Title" when author is still empty
    if (author.empty()) {
        const size_t sep = title.find(" - ");
        if (sep != std::string::npos && sep >= 2 && sep + 3 < title.size()) {
            const std::string left = trim(std::string_view(title).substr(0, sep));
            const std::string right = trim(std::string_view(title).substr(sep + 3));
            // Most lyric pages put "Artist - Song Title"
            if (!left.empty() && !right.empty() && left.size() <= 64) {
                author = left;
                title = right;
            }
        }
    }
}

void extract_ccli_and_copyright(std::string_view text, std::string& out_ccli, std::string& out_copyright) {
    std::istringstream iss{std::string(text)};
    std::string line;
    while (std::getline(iss, line)) {
        const std::string t = trim(line);
        const std::string low = to_lower(t);
        if (out_ccli.empty() && (low.find("ccli song #") != std::string::npos || low.find("ccli #") != std::string::npos)) {
            const size_t hash = low.find('#');
            if (hash != std::string::npos) {
                std::string digits;
                for (size_t i = hash + 1; i < t.size(); ++i) {
                    if (std::isdigit(static_cast<unsigned char>(t[i]))) digits.push_back(t[i]);
                    else if (!digits.empty()) break;
                }
                if (digits.size() >= 4 && digits.size() <= 10) out_ccli = digits;
            }
        }
        if (out_copyright.empty() && (t.rfind("©", 0) == 0 || low.rfind("copyright ©", 0) == 0)) {
            if (t.size() <= 200) out_copyright = t;
        }
    }
}

bool looks_like_captcha_or_bot_wall(std::string_view html) {
    const std::string low = to_lower(html);
    if (low.find("cf-browser-verification") != std::string::npos ||
        low.find("challenge-platform") != std::string::npos ||
        low.find("attention required! | cloudflare") != std::string::npos ||
        low.find("just a moment...") != std::string::npos ||
        low.find("verify you are human") != std::string::npos ||
        low.find("checking your browser before accessing") != std::string::npos ||
        low.find("g-recaptcha") != std::string::npos ||
        low.find("h-captcha") != std::string::npos ||
        low.find("cf-turnstile") != std::string::npos) {
        return true;
    }
    return false;
}

} // namespace

std::optional<std::string> validate_public_lyric_url(std::string_view raw_url, std::string* out_host) {
    std::string url = trim(raw_url);
    if (url.empty() || url.size() > 2048) return std::nullopt;

    // Reject control chars or spaces inside URL
    for (unsigned char c : url) {
        if (c <= 0x20 || c == 0x7F) return std::nullopt;
    }

    const std::string low = to_lower(url);
    size_t host_start = 0;
    if (low.rfind("https://", 0) == 0) {
        host_start = 8;
    } else if (low.rfind("http://", 0) == 0) {
        host_start = 7;
    } else if (low.find("://") != std::string::npos || low.rfind("javascript:", 0) == 0 ||
               low.rfind("file:", 0) == 0 || low.rfind("data:", 0) == 0) {
        return std::nullopt;
    } else if (url.find('.') != std::string::npos) {
        url = "https://" + url;
        host_start = 8;
    } else {
        return std::nullopt;
    }

    size_t host_end = url.find_first_of("/?#", host_start);
    if (host_end == std::string::npos) host_end = url.size();
    std::string host = url.substr(host_start, host_end - host_start);

    // Strip optional userinfo@ or :port
    if (const size_t at = host.rfind('@'); at != std::string::npos) return std::nullopt;
    if (const size_t colon = host.rfind(':'); colon != std::string::npos && host.front() != '[') {
        host = host.substr(0, colon);
    }

    if (host.empty() || host.find('.') == std::string::npos || is_private_or_loopback_host(host)) {
        return std::nullopt;
    }

    if (out_host) *out_host = to_lower(host);
    return url;
}

PrezentExtractedWebLyrics extract_lyrics_from_web_html(
    std::string_view source_url,
    std::string_view html_or_text,
    std::string* out_lyrics) {
    PrezentExtractedWebLyrics out{};
    if (out_lyrics) out_lyrics->clear();

    std::string host;
    if (!source_url.empty()) {
        (void)validate_public_lyric_url(source_url, &host);
        write_cstr(out.source_host, sizeof(out.source_host), host);
    }

    if (html_or_text.size() < 16) {
        write_cstr(out.message, sizeof(out.message), "Fetched page was empty or too short to contain lyrics.");
        return out;
    }

    const std::string low_full = to_lower(html_or_text);
    const bool looks_like_html =
        low_full.find("<html") != std::string::npos ||
        low_full.find("<body") != std::string::npos ||
        low_full.find("<div") != std::string::npos ||
        low_full.find("<p>") != std::string::npos ||
        low_full.find("<p ") != std::string::npos ||
        low_full.find("<br") != std::string::npos ||
        low_full.find("<!doctype") != std::string::npos;

    // Strategy 0: Direct plain text / ChordPro / SongSelect / OpenLyrics URL (e.g. raw .txt or .cho)
    if (!looks_like_html) {
        auto parsed = parse_smart_song_paste(html_or_text);
        if (parsed.detected && !parsed.item.slides.empty()) {
            std::ostringstream joined;
            for (size_t i = 0; i < parsed.item.slides.size(); ++i) {
                if (i > 0) joined << "\n\n";
                if (!parsed.item.slides[i].group_label.empty()) {
                    joined << parsed.item.slides[i].group_label << "\n";
                }
                joined << parsed.item.slides[i].plain_text;
            }
            out.ok = 1;
            write_cstr(out.title, sizeof(out.title), parsed.item.title);
            write_cstr(out.author, sizeof(out.author), parsed.item.author);
            write_cstr(out.ccli_number, sizeof(out.ccli_number), parsed.item.ccli_number);
            write_cstr(out.copyright, sizeof(out.copyright), parsed.item.copyright);
            write_cstr(out.extraction_method, sizeof(out.extraction_method), parsed.format_kind);
            if (out_lyrics) *out_lyrics = joined.str();
            write_cstr(out.message, sizeof(out.message), "Extracted lyrics directly from plain text / chord sheet.");
            return out;
        }
    }

    std::string title = extract_meta_content(html_or_text, "og:title");
    if (title.empty()) title = extract_simple_tag_text(html_or_text, "h1");
    if (title.empty()) title = extract_simple_tag_text(html_or_text, "title");
    std::string author = extract_meta_content(html_or_text, "author");
    std::string ccli;
    std::string copyright;
    std::string best_lyrics;
    std::string best_method;

    // Strategy 1: Schema.org JSON-LD (<script type="application/ld+json">)
    {
        size_t pos = 0;
        while ((pos = low_full.find("application/ld+json", pos)) != std::string::npos) {
            const size_t gt = low_full.find('>', pos);
            if (gt == std::string::npos) break;
            const size_t end = low_full.find("</script>", gt + 1);
            if (end == std::string::npos) break;
            const std::string_view json = html_or_text.substr(gt + 1, end - gt - 1);

            const std::string j_name = find_json_string_field(json, "name");
            if (title.empty() && !j_name.empty()) title = j_name;

            // Check byArtist / author / lyricist nested object or string
            for (const char* akey : {"byArtist", "lyricist", "author"}) {
                if (!author.empty()) break;
                const std::string needle = "\"" + std::string(akey) + "\"";
                const size_t ap = json.find(needle);
                if (ap != std::string_view::npos) {
                    const std::string_view tail = json.substr(ap + needle.size(), std::min<size_t>(256, json.size() - ap - needle.size()));
                    const std::string nested = find_json_string_field(tail, "name");
                    if (!nested.empty()) author = nested;
                    else {
                        const std::string direct = find_json_string_field(json.substr(ap, std::min<size_t>(200, json.size() - ap)), akey);
                        if (!direct.empty()) author = direct;
                    }
                }
            }

            // Look for "lyrics": "..." OR "lyrics": { "text": "..." }
            const size_t lp = json.find("\"lyrics\"");
            if (lp != std::string_view::npos) {
                const std::string_view sub = json.substr(lp);
                std::string cand = find_json_string_field(sub, "lyrics");
                if (cand.empty()) cand = find_json_string_field(sub, "text");
                if (cand.size() >= 40) {
                    best_lyrics = decode_html_entities(cand);
                    best_method = "Schema.org JSON-LD";
                    break;
                }
            }
            pos = end + 9;
        }
    }

    // Strategy 2: Genius multi-container data-lyrics-container="true"
    if (best_lyrics.empty()) {
        std::ostringstream genius_buf;
        size_t pos = 0;
        int containers = 0;
        while ((pos = low_full.find("data-lyrics-container", pos)) != std::string::npos) {
            const size_t lt = low_full.rfind('<', pos);
            const size_t gt = low_full.find('>', pos);
            if (lt == std::string::npos || gt == std::string::npos) break;
            const size_t close = find_matching_close_tag(low_full, gt + 1, "div");
            if (close == std::string::npos) break;
            const std::string chunk = html_fragment_to_text(html_or_text.substr(gt + 1, close - (gt + 1)));
            if (!chunk.empty()) {
                if (containers > 0) genius_buf << "\n\n";
                genius_buf << chunk;
                ++containers;
            }
            pos = close + 6;
        }
        if (containers > 0 && genius_buf.str().size() >= 30) {
            best_lyrics = genius_buf.str();
            best_method = "Lyric Container (data-lyrics)";
        }
    }

    // Strategy 3: Semantic class/id containers (lyrics, lyric-body, hymn-text, song-lyrics, lyricbox, <pre>)
    if (best_lyrics.empty()) {
        static constexpr const char* kContainerTags[] = {"div", "section", "article", "pre", "main"};
        static constexpr const char* kLyricHints[] = {
            "lyrics", "lyric-body", "lyric_body", "lyricbox", "song-lyrics",
            "song_lyrics", "hymn-text", "hymn_text", "song-text", "lyric-content", "chord-lyrics"
        };

        int best_score = 12;
        for (const char* tag : kContainerTags) {
            const std::string open_tok = "<" + std::string(tag);
            size_t pos = 0;
            while ((pos = low_full.find(open_tok, pos)) != std::string::npos) {
                const size_t after = pos + open_tok.size();
                if (after >= low_full.size() ||
                    (!std::isspace(static_cast<unsigned char>(low_full[after])) && low_full[after] != '>')) {
                    pos = after;
                    continue;
                }
                const size_t gt = low_full.find('>', after);
                if (gt == std::string::npos) break;
                const std::string_view tag_attrs = html_or_text.substr(after, gt - after);
                const std::string cls = to_lower(extract_attr_value(tag_attrs, "class"));
                const std::string id = to_lower(extract_attr_value(tag_attrs, "id"));

                bool semantic_match = (std::strcmp(tag, "pre") == 0);
                for (const char* h : kLyricHints) {
                    if (cls.find(h) != std::string::npos || id.find(h) != std::string::npos) {
                        semantic_match = true;
                        break;
                    }
                }
                if (semantic_match) {
                    const size_t close = find_matching_close_tag(low_full, gt + 1, tag);
                    if (close != std::string::npos && close > gt + 1) {
                        const std::string_view frag = html_or_text.substr(gt + 1, close - (gt + 1));
                        const std::string text = html_fragment_to_text(frag, std::strcmp(tag, "pre") == 0);
                        const int sc = score_lyric_candidate(text, count_anchor_text_chars(frag)) + 30;
                        if (sc > best_score) {
                            best_score = sc;
                            best_lyrics = text;
                            best_method = (std::strcmp(tag, "pre") == 0) ? "Preformatted Lyric Block" : "Semantic Lyric Container";
                        }
                    }
                }
                pos = gt + 1;
            }
        }
    }

    // Strategy 4: General Readability-style Lyric-Density Block Scorer (works on AZLyrics, church blogs, generic sites!)
    if (best_lyrics.empty()) {
        std::string stripped = remove_tag_blocks(html_or_text, "head");
        stripped = remove_tag_blocks(stripped, "script");
        stripped = remove_tag_blocks(stripped, "style");
        stripped = remove_tag_blocks(stripped, "nav");
        stripped = remove_tag_blocks(stripped, "header");
        stripped = remove_tag_blocks(stripped, "footer");
        stripped = remove_tag_blocks(stripped, "aside");
        stripped = remove_tag_blocks(stripped, "form");
        const std::string low_stripped = to_lower(stripped);

        int best_score = 16;
        for (const char* tag : {"div", "article", "section", "main"}) {
            const std::string open_tok = "<" + std::string(tag);
            size_t pos = 0;
            while ((pos = low_stripped.find(open_tok, pos)) != std::string::npos) {
                const size_t after = pos + open_tok.size();
                if (after >= low_stripped.size() ||
                    (!std::isspace(static_cast<unsigned char>(low_stripped[after])) && low_stripped[after] != '>')) {
                    pos = after;
                    continue;
                }
                const size_t gt = low_stripped.find('>', after);
                if (gt == std::string::npos) break;
                const size_t close = find_matching_close_tag(low_stripped, gt + 1, tag);
                if (close != std::string::npos && close > gt + 1 && (close - gt) < 40000) {
                    const std::string_view frag = std::string_view(stripped).substr(gt + 1, close - (gt + 1));
                    const std::string text = html_fragment_to_text(frag);
                    const int sc = score_lyric_candidate(text, count_anchor_text_chars(frag));
                    if (sc > best_score) {
                        best_score = sc;
                        best_lyrics = text;
                        best_method = "Lyric Density Heuristic";
                    }
                }
                pos = gt + 1;
            }
        }
    }

    // Honest CAPTCHA / bot-protection check when no lyrics could be extracted
    if (best_lyrics.empty()) {
        if (looks_like_captcha_or_bot_wall(html_or_text)) {
            out.blocked_by_captcha = 1;
            write_cstr(out.message, sizeof(out.message),
                       "This website requires human verification (CAPTCHA / bot protection). Open it in your browser, copy the lyrics, and paste them into the editor.");
        } else {
            write_cstr(out.message, sizeof(out.message),
                       "Could not locate song lyrics on this page. Try pasting the lyrics directly into the editor below.");
        }
        return out;
    }

    // Extract optional CCLI # & Copyright from full page text or lyric block
    extract_ccli_and_copyright(best_lyrics, ccli, copyright);
    if (ccli.empty() || copyright.empty()) {
        const std::string full_plain = html_fragment_to_text(html_or_text);
        extract_ccli_and_copyright(full_plain, ccli, copyright);
    }

    // Light default cleanup (normalize section headers + remove stray web chrome) while preserving user editability
    best_lyrics = format_lyrics_text(best_lyrics, PREZENT_LYRIC_FMT_NORMALIZE_SECTIONS, 0);

    clean_title_and_author(title, author);
    if (title.empty()) title = "Imported Web Song";

    out.ok = 1;
    write_cstr(out.title, sizeof(out.title), title);
    write_cstr(out.author, sizeof(out.author), author);
    write_cstr(out.ccli_number, sizeof(out.ccli_number), ccli);
    write_cstr(out.copyright, sizeof(out.copyright), copyright);
    write_cstr(out.extraction_method, sizeof(out.extraction_method), best_method);
    if (out_lyrics) *out_lyrics = best_lyrics;
    write_cstr(out.message, sizeof(out.message),
               "Extracted '" + title + "' via " + best_method + " — ready to edit and improve.");
    return out;
}

std::string format_lyrics_text(
    std::string_view raw_lyrics,
    uint32_t format_flags,
    int32_t max_lines_per_slide) {
    const bool norm_sections = (format_flags & PREZENT_LYRIC_FMT_NORMALIZE_SECTIONS) != 0;
    const bool strip_chords  = (format_flags & PREZENT_LYRIC_FMT_STRIP_CHORDS) != 0;
    const bool strip_punct   = (format_flags & PREZENT_LYRIC_FMT_STRIP_PUNCTUATION) != 0;
    const bool cap_lines     = (format_flags & PREZENT_LYRIC_FMT_TITLE_CASE_LINES) != 0;
    const bool reflow_slides = (format_flags & PREZENT_LYRIC_FMT_REFLOW_SLIDES) != 0 && max_lines_per_slide > 0;
    const size_t max_lines   = static_cast<size_t>(std::clamp(max_lines_per_slide, 1, 12));

    struct Block {
        std::string header;
        std::vector<std::string> lines;
    };

    std::vector<Block> blocks;
    Block current;

    auto flush_block = [&]() {
        if (!current.header.empty() || !current.lines.empty()) {
            blocks.push_back(std::move(current));
            current = Block{};
        }
    };

    std::istringstream iss{std::string(raw_lyrics)};
    std::string raw_line;
    while (std::getline(iss, raw_line)) {
        if (!raw_line.empty() && raw_line.back() == '\r') raw_line.pop_back();
        std::string line = strip_genius_embed_suffix(collapse_spaces(raw_line));

        if (line.empty()) {
            if (!current.lines.empty()) {
                flush_block();
            }
            continue;
        }
        if (is_web_noise_line(line)) continue;

        // Section header detection
        const std::string canon_hdr = canonicalize_section_header(line);
        if (!canon_hdr.empty()) {
            flush_block();
            current.header = norm_sections ? canon_hdr : line;
            continue;
        }

        // Strip guitar chords (both standalone overhead lines & inline [G] ChordPro brackets)
        if (strip_chords) {
            if (is_chord_only_line(line)) continue;
            line = strip_inline_chords(line);
            if (line.empty()) continue;
        }

        // Remove trailing line-end commas, periods, semicolons for clean projection slides
        if (strip_punct) {
            while (!line.empty() && (line.back() == ',' || line.back() == '.' || line.back() == ';' || line.back() == ':')) {
                line.pop_back();
            }
            line = trim(line);
            if (line.empty()) continue;
        }

        // Capitalize first letter of each lyric line
        if (cap_lines) {
            for (char& c : line) {
                if (std::isalpha(static_cast<unsigned char>(c))) {
                    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                    break;
                }
            }
        }

        current.lines.push_back(std::move(line));
    }
    flush_block();

    std::ostringstream out;
    bool first_chunk = true;
    for (const auto& blk : blocks) {
        if (blk.lines.empty()) {
            if (!blk.header.empty()) {
                if (!first_chunk) out << "\n\n";
                out << blk.header;
                first_chunk = false;
            }
            continue;
        }

        if (reflow_slides && blk.lines.size() > max_lines) {
            for (size_t i = 0; i < blk.lines.size(); i += max_lines) {
                if (!first_chunk) out << "\n\n";
                first_chunk = false;
                if (i == 0 && !blk.header.empty()) {
                    out << blk.header << "\n";
                }
                const size_t end = std::min(blk.lines.size(), i + max_lines);
                for (size_t j = i; j < end; ++j) {
                    if (j > i) out << "\n";
                    out << blk.lines[j];
                }
            }
        } else {
            if (!first_chunk) out << "\n\n";
            first_chunk = false;
            if (!blk.header.empty()) {
                out << blk.header << "\n";
            }
            for (size_t j = 0; j < blk.lines.size(); ++j) {
                if (j > 0) out << "\n";
                out << blk.lines[j];
            }
        }
    }
    return out.str();
}

std::optional<std::string> save_edited_song(
    db::Database& db,
    const std::string& schedule_id,
    std::string_view title,
    std::string_view author,
    std::string_view copyright,
    std::string_view ccli_number,
    std::string_view source_origin,
    std::string_view lyrics_text,
    int32_t max_lines_per_slide,
    bool add_to_schedule) {
    const std::string clean_title = trim(title).empty() ? "Untitled Song" : trim(title);
    const size_t max_lines = static_cast<size_t>(std::clamp(max_lines_per_slide <= 0 ? 4 : max_lines_per_slide, 1, 12));

    std::vector<db::SlideInput> slides;
    std::istringstream iss{std::string(lyrics_text)};
    std::string line;
    std::vector<std::string> stanza;
    std::string current_label = "Verse 1";
    int auto_verse = 1;
    bool explicit_sections = false;

    auto flush = [&]() {
        if (stanza.empty()) return;
        const std::string col = color_for_section(current_label);
        for (size_t i = 0; i < stanza.size(); i += max_lines) {
            const size_t end = std::min(stanza.size(), i + max_lines);
            std::ostringstream oss;
            for (size_t j = i; j < end; ++j) {
                if (j > i) oss << "\n";
                oss << stanza[j];
            }
            db::SlideInput sl;
            sl.group_label = (i == 0) ? current_label : (current_label + " (cont.)");
            sl.group_color = col;
            sl.plain_text = oss.str();
            slides.push_back(std::move(sl));
        }
        stanza.clear();
    };

    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string t = trim(line);
        if (t.empty()) {
            flush();
            if (!explicit_sections && !slides.empty()) {
                current_label = "Verse " + std::to_string(++auto_verse);
            }
            continue;
        }
        const std::string hdr = canonicalize_section_header(t);
        if (!hdr.empty()) {
            flush();
            explicit_sections = true;
            current_label = hdr;
            continue;
        }
        stanza.push_back(t);
    }
    flush();

    if (slides.empty()) return std::nullopt;

    const std::string origin = trim(source_origin).empty() ? "web_editor" : trim(source_origin);
    auto id = db.import_song_item(
        "Songs",
        clean_title,
        trim(author),
        trim(copyright),
        trim(ccli_number),
        origin,
        slides);

    if (id && add_to_schedule && !schedule_id.empty()) {
        db.add_item_to_schedule(schedule_id, *id, -1);
    }
    return id;
}

} // namespace prezent::ecosystem
