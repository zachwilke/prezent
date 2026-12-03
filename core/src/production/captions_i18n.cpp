#include "production/captions_i18n.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <sstream>
#include <unordered_map>
#include <utility>

namespace prezent::production {

namespace {

std::string trim(std::string_view s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return std::string(s.substr(a, b - a));
}

// One caption update / the stored caption. The on-screen window is two 48-character lines, so
// anything longer is never shown; without a cap a runaway speech bridge (or plugin) grows the
// buffer without bound and every render snapshot re-wraps all of it under the engine lock.
constexpr size_t kMaxCaptionBytes = 1024;

// Keeps the END of the text (captions scroll: the newest words matter) and never starts in the
// middle of a UTF-8 sequence.
std::string_view tail_utf8(std::string_view s, size_t max_bytes) {
    if (s.size() <= max_bytes) return s;
    size_t start = s.size() - max_bytes;
    while (start < s.size() && (static_cast<unsigned char>(s[start]) & 0xC0) == 0x80) ++start;
    return s.substr(start);
}

std::string wrap_tail_two_lines(std::string_view text, size_t max_chars_per_line = 48) {
    std::vector<std::string> words;
    std::istringstream iss{std::string(text)};
    std::string w;
    while (iss >> w) {
        // A word longer than a line (a URL, a stuck recogniser, a script written without spaces)
        // used to become one "line" of up to 1 KB: cut it into line-sized pieces, between code points.
        while (w.size() > max_chars_per_line) {
            size_t cut = max_chars_per_line;
            while (cut > 0 && (static_cast<unsigned char>(w[cut]) & 0xC0) == 0x80) --cut;
            if (cut == 0) cut = max_chars_per_line;  // not UTF-8 at all
            words.push_back(w.substr(0, cut));
            w.erase(0, cut);
        }
        words.push_back(std::move(w));
    }
    if (words.empty()) return {};

    std::vector<std::string> lines;
    std::string cur;
    for (const auto& word : words) {
        if (cur.empty()) {
            cur = word;
        } else if (cur.size() + 1 + word.size() <= max_chars_per_line) {
            cur += " " + word;
        } else {
            lines.push_back(cur);
            cur = word;
        }
    }
    if (!cur.empty()) lines.push_back(cur);

    if (lines.size() == 1) return lines[0];
    return lines[lines.size() - 2] + "\n" + lines[lines.size() - 1];
}

} // namespace

void LiveCaptionBuffer::push(std::string_view text, bool is_final) {
    const std::string cleaned = trim(tail_utf8(text, kMaxCaptionBytes));
    if (cleaned.empty()) return;
    if (is_final) {
        last_final_ = cleaned;
        current_partial_.clear();
        if (history_.empty() || history_.back() != cleaned) {
            history_.push_back(cleaned);
            if (history_.size() > 12) {
                history_.erase(history_.begin(), history_.begin() + static_cast<ptrdiff_t>(history_.size() - 12));
            }
        }
    } else {
        current_partial_ = cleaned;
    }
}

void LiveCaptionBuffer::clear() {
    last_final_.clear();
    current_partial_.clear();
    history_.clear();
}

std::vector<std::string> LiveCaptionBuffer::recent_transcript_lines() const {
    std::vector<std::string> out = history_;
    if (!current_partial_.empty()) {
        out.push_back(current_partial_);
    }
    return out;
}

std::string LiveCaptionBuffer::formatted_two_line_window() const {
    std::string combined;
    if (!last_final_.empty() && !current_partial_.empty()) {
        combined = last_final_ + " " + current_partial_;
    } else if (!current_partial_.empty()) {
        combined = current_partial_;
    } else {
        combined = last_final_;
    }
    if (combined.empty()) return {};
    return wrap_tail_two_lines(combined, 48);
}

bool contains_rtl_script(std::string_view utf8) {
    size_t i = 0;
    while (i < utf8.size()) {
        const uint8_t b0 = static_cast<uint8_t>(utf8[i]);
        uint32_t cp = 0;
        if ((b0 & 0x80u) == 0) {
            cp = b0;
            i += 1;
        } else if ((b0 & 0xE0u) == 0xC0u && i + 1 < utf8.size()) {
            cp = ((b0 & 0x1Fu) << 6) | (static_cast<uint8_t>(utf8[i + 1]) & 0x3Fu);
            i += 2;
        } else if ((b0 & 0xF0u) == 0xE0u && i + 2 < utf8.size()) {
            cp = ((b0 & 0x0Fu) << 12) |
                 ((static_cast<uint8_t>(utf8[i + 1]) & 0x3Fu) << 6) |
                 (static_cast<uint8_t>(utf8[i + 2]) & 0x3Fu);
            i += 3;
        } else if ((b0 & 0xF8u) == 0xF0u && i + 3 < utf8.size()) {
            cp = ((b0 & 0x07u) << 18) |
                 ((static_cast<uint8_t>(utf8[i + 1]) & 0x3Fu) << 12) |
                 ((static_cast<uint8_t>(utf8[i + 2]) & 0x3Fu) << 6) |
                 (static_cast<uint8_t>(utf8[i + 3]) & 0x3Fu);
            i += 4;
        } else {
            i += 1;
            continue;
        }

        // Hebrew (0590-05FF), Arabic (0600-06FF), Syriac (0700-074F), Arabic Supp (0750-077F),
        // Thaana (0780-07BF), Arabic Ext-A (08A0-08FF), Presentation Forms (FB50-FDFF, FE70-FEFF)
        if ((cp >= 0x0590 && cp <= 0x05FF) ||
            (cp >= 0x0600 && cp <= 0x07BF) ||
            (cp >= 0x08A0 && cp <= 0x08FF) ||
            (cp >= 0xFB50 && cp <= 0xFDFF) ||
            (cp >= 0xFE70 && cp <= 0xFEFF)) {
            return true;
        }
    }
    return false;
}

bool is_rtl_locale(std::string_view locale_code) {
    std::string loc(locale_code.substr(0, 2));
    std::transform(loc.begin(), loc.end(), loc.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return loc == "ar" || loc == "he" || loc == "iw" || loc == "fa" || loc == "ur";
}

std::string translate_ui_key(std::string_view locale_code, std::string_view key) {
    std::string loc(locale_code.substr(0, 2));
    std::transform(loc.begin(), loc.end(), loc.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    using Dict = std::unordered_map<std::string_view, std::string_view>;
    static const std::unordered_map<std::string, Dict> kCatalog = {
        {"en", {
            {"schedule", "Schedule"}, {"playlist", "Playlist"}, {"go_live", "Go Live"},
            {"clear_all", "Clear All"}, {"blackout", "Black"}, {"logo", "Logo"},
            {"scripture", "Scripture"}, {"macros", "Macros"}, {"stage_display", "Stage Display"},
            {"recording", "Recording"}, {"live_captions", "Live Captions"}
        }},
        {"es", {
            {"schedule", "Programa"}, {"playlist", "Lista"}, {"go_live", "En Vivo"},
            {"clear_all", "Limpiar Todo"}, {"blackout", "Negro"}, {"logo", "Logo"},
            {"scripture", "Escritura"}, {"macros", "Macros"}, {"stage_display", "Pantalla Escenario"},
            {"recording", "Grabación"}, {"live_captions", "Subtítulos en Vivo"}
        }},
        {"pt", {
            {"schedule", "Programação"}, {"playlist", "Lista"}, {"go_live", "Ao Vivo"},
            {"clear_all", "Limpar Tudo"}, {"blackout", "Tela Preta"}, {"logo", "Logo"},
            {"scripture", "Escrituras"}, {"macros", "Macros"}, {"stage_display", "Retorno de Palco"},
            {"recording", "Gravação"}, {"live_captions", "Legendas ao Vivo"}
        }},
        {"fr", {
            {"schedule", "Programme"}, {"playlist", "Liste"}, {"go_live", "En Direct"},
            {"clear_all", "Tout Effacer"}, {"blackout", "Noir"}, {"logo", "Logo"},
            {"scripture", "Écritures"}, {"macros", "Macros"}, {"stage_display", "Retour Scène"},
            {"recording", "Enregistrement"}, {"live_captions", "Sous-titres en Direct"}
        }},
        {"de", {
            {"schedule", "Ablaufplan"}, {"playlist", "Wiedergabeliste"}, {"go_live", "Live schalten"},
            {"clear_all", "Alles leeren"}, {"blackout", "Schwarz"}, {"logo", "Logo"},
            {"scripture", "Bibel"}, {"macros", "Makros"}, {"stage_display", "Bühnenanzeige"},
            {"recording", "Aufnahme"}, {"live_captions", "Live-Untertitel"}
        }},
        {"ko", {
            {"schedule", "예배 순서"}, {"playlist", "플레이리스트"}, {"go_live", "라이브 송출"},
            {"clear_all", "모두 지우기"}, {"blackout", "블랙아웃"}, {"logo", "로고"},
            {"scripture", "성경"}, {"macros", "매크로"}, {"stage_display", "스테이지 화면"},
            {"recording", "녹화"}, {"live_captions", "실시간 자막"}
        }},
        {"ar", {
            {"schedule", "البرنامج"}, {"playlist", "قائمة التشغيل"}, {"go_live", "بث مباشر"},
            {"clear_all", "مسح الكل"}, {"blackout", "شاشة سوداء"}, {"logo", "الشعار"},
            {"scripture", "الكتاب المقدس"}, {"macros", "ماكرو"}, {"stage_display", "شاشة المنصة"},
            {"recording", "تسجيل"}, {"live_captions", "الترجمة المباشرة"}
        }},
        {"he", {
            {"schedule", "לוח זמנים"}, {"playlist", "רשימת השמעה"}, {"go_live", "שידור חי"},
            {"clear_all", "נקה הכל"}, {"blackout", "החשכה"}, {"logo", "לוגו"},
            {"scripture", "כתבי הקודש"}, {"macros", "מאקרו"}, {"stage_display", "מסך במה"},
            {"recording", "הקלטה"}, {"live_captions", "כתוביות בזמן אמת"}
        }}
    };

    auto lit = kCatalog.find(loc);
    if (lit == kCatalog.end()) lit = kCatalog.find("en");
    if (lit != kCatalog.end()) {
        auto kit = lit->second.find(key);
        if (kit != lit->second.end()) return std::string(kit->second);
    }
    return std::string(key);
}

} // namespace prezent::production
