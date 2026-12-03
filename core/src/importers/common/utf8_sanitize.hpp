#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

namespace prezent::importers {

// Length (1-4) of the well-formed UTF-8 sequence starting at s[i], or 0 if the bytes there are
// not one (stray continuation, truncated, overlong, UTF-16 surrogate, or above U+10FFFF).
inline size_t utf8_sequence_length(std::string_view s, size_t i) {
    const auto byte = [&](size_t k) { return static_cast<unsigned char>(s[k]); };
    const auto cont = [&](size_t k) { return k < s.size() && (byte(k) & 0xC0u) == 0x80u; };
    const unsigned char b0 = byte(i);
    if (b0 < 0x80u) return 1;
    if (b0 >= 0xC2u && b0 <= 0xDFu) return cont(i + 1) ? 2 : 0;
    if (b0 >= 0xE0u && b0 <= 0xEFu) {
        if (!cont(i + 1) || !cont(i + 2)) return 0;
        if (b0 == 0xE0u && byte(i + 1) < 0xA0u) return 0;  // overlong
        if (b0 == 0xEDu && byte(i + 1) > 0x9Fu) return 0;  // surrogate half
        return 3;
    }
    if (b0 >= 0xF0u && b0 <= 0xF4u) {
        if (!cont(i + 1) || !cont(i + 2) || !cont(i + 3)) return 0;
        if (b0 == 0xF0u && byte(i + 1) < 0x90u) return 0;  // overlong
        if (b0 == 0xF4u && byte(i + 1) > 0x8Fu) return 0;  // above U+10FFFF
        return 4;
    }
    return 0;
}

// Replaces every byte that is not part of a well-formed UTF-8 sequence with U+FFFD, in place.
// Imported files routinely carry Windows-1252 / Latin-1 bytes or split surrogates; the text
// renderers and the macOS string/file APIs reject or mangle invalid UTF-8, so every importer runs
// its output text through this before handing it to the database or the C API.
inline void sanitize_utf8(std::string& s) {
    size_t i = 0;
    while (i < s.size()) {
        const size_t n = utf8_sequence_length(s, i);
        if (n == 0) break;
        i += n;
    }
    if (i == s.size()) return;  // already valid: the overwhelmingly common case, no allocation

    std::string out;
    out.reserve(s.size() + 16);
    out.append(s, 0, i);
    while (i < s.size()) {
        const size_t n = utf8_sequence_length(s, i);
        if (n == 0) {
            out.append("\xEF\xBF\xBD");
            ++i;
        } else {
            out.append(s, i, n);
            i += n;
        }
    }
    s = std::move(out);
}

// Largest length <= max_bytes at which `s` can be cut without splitting a UTF-8 sequence.
inline size_t utf8_truncated_length(std::string_view s, size_t max_bytes) {
    if (s.size() <= max_bytes) return s.size();
    size_t n = max_bytes;
    while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0u) == 0x80u) --n;
    return n;
}

// Slide-shaped records (db::SlideInput, ImportedSlide): the text fields an importer fills in.
template <class Slides>
void sanitize_slides_utf8(Slides& slides) {
    for (auto& sl : slides) {
        sanitize_utf8(sl.group_label);
        sanitize_utf8(sl.group_color);
        sanitize_utf8(sl.plain_text);
        sanitize_utf8(sl.notes);
    }
}

} // namespace prezent::importers
