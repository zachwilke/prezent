#include "importers/common/rtf_parser.hpp"
#include "importers/common/utf8_sanitize.hpp"

#include <cctype>
#include <cstdint>
#include <vector>

namespace prezent::importers {

namespace {

struct GroupState {
    int uc_skip = 1;
    bool skip_group = false;
};

void append_utf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

uint32_t win1252_to_codepoint(uint8_t byte) {
    static constexpr uint16_t kWin1252Extra[32] = {
        0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
        0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
        0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
        0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178
    };
    if (byte >= 0x80 && byte <= 0x9F) {
        return kWin1252Extra[byte - 0x80];
    }
    return byte;
}

int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

bool is_ignorable_destination(std::string_view word) {
    return word == "fonttbl" || word == "colortbl" || word == "stylesheet" ||
           word == "info" || word == "pict" || word == "object" ||
           word == "header" || word == "footer" || word == "expandedcolortbl" ||
           word == "listtable" || word == "listoverridetable" || word == "rsidtbl" ||
           word == "generator" || word == "themedata" || word == "colorschememapping";
}

} // namespace

std::string rtf_to_plain_text(std::string_view rtf) {
    // If input isn't RTF (e.g. plain text fallback), return directly.
    size_t start = 0;
    while (start < rtf.size() && std::isspace(static_cast<unsigned char>(rtf[start]))) {
        ++start;
    }
    if (start >= rtf.size() || rtf[start] != '{') {
        std::string plain(rtf);
        sanitize_utf8(plain);
        return plain;
    }

    std::string out;
    out.reserve(rtf.size() / 2);

    std::vector<GroupState> stack;
    stack.reserve(32);
    stack.push_back(GroupState{});

    size_t i = start;
    int pending_skip_chars = 0;
    // \uN carries UTF-16 code units, so an astral character (emoji) arrives as two \u words.
    // The high half is written as U+FFFD and remembered; a low half that follows with nothing
    // emitted in between replaces it with the combined code point.
    uint32_t high_surrogate = 0;
    size_t high_surrogate_end = 0;

    while (i < rtf.size()) {
        const char ch = rtf[i];

        if (ch == '{') {
            if (stack.size() < 256) {
                stack.push_back(stack.back());
            }
            ++i;
            continue;
        }

        if (ch == '}') {
            if (stack.size() > 1) {
                stack.pop_back();
            }
            ++i;
            continue;
        }

        if (ch == '\r' || ch == '\n') {
            ++i;
            continue;
        }

        if (ch == '\\') {
            ++i;
            if (i >= rtf.size()) break;

            const char next = rtf[i];
            if (next == '\\' || next == '{' || next == '}') {
                if (!stack.back().skip_group) {
                    if (pending_skip_chars > 0) {
                        --pending_skip_chars;
                    } else {
                        out.push_back(next);
                    }
                }
                ++i;
                continue;
            }
            if (next == '*') {
                stack.back().skip_group = true;
                ++i;
                continue;
            }
            if (next == '~') {
                if (!stack.back().skip_group) out.push_back(' ');
                ++i;
                continue;
            }
            if (next == '\n' || next == '\r') {
                if (!stack.back().skip_group) out.push_back('\n');
                ++i;
                continue;
            }
            if (next == '\'') {
                // Hex escape \'xx
                if (i + 2 < rtf.size()) {
                    const int hi = hex_val(rtf[i + 1]);
                    const int lo = hex_val(rtf[i + 2]);
                    if (hi >= 0 && lo >= 0) {
                        if (!stack.back().skip_group) {
                            if (pending_skip_chars > 0) {
                                --pending_skip_chars;
                            } else {
                                append_utf8(out, win1252_to_codepoint(static_cast<uint8_t>((hi << 4) | lo)));
                            }
                        }
                        i += 3;
                        continue;
                    }
                }
                ++i;
                continue;
            }

            // Parse ASCII control word + optional signed integer parameter
            const size_t word_start = i;
            while (i < rtf.size() && std::isalpha(static_cast<unsigned char>(rtf[i]))) {
                ++i;
            }
            const std::string_view word = rtf.substr(word_start, i - word_start);

            bool has_param = false;
            bool neg = false;
            int32_t param = 0;
            if (i < rtf.size() && (rtf[i] == '-' || std::isdigit(static_cast<unsigned char>(rtf[i])))) {
                has_param = true;
                if (rtf[i] == '-') {
                    neg = true;
                    ++i;
                }
                while (i < rtf.size() && std::isdigit(static_cast<unsigned char>(rtf[i]))) {
                    if (param < 1000000) {
                        param = param * 10 + (rtf[i] - '0');
                    }
                    ++i;
                }
                if (neg) param = -param;
            }

            // Single delimiter space after control word is consumed
            if (i < rtf.size() && rtf[i] == ' ') {
                ++i;
            }

            if (is_ignorable_destination(word)) {
                stack.back().skip_group = true;
                continue;
            }

            if (word == "uc" && has_param && param >= 0 && param <= 16) {
                stack.back().uc_skip = param;
                continue;
            }

            if (stack.back().skip_group) {
                continue;
            }

            if (word == "par" || word == "line") {
                out.push_back('\n');
            } else if (word == "tab") {
                out.push_back('\t');
            } else if (word == "u" && has_param) {
                uint32_t cp = static_cast<uint32_t>(param < 0 ? (65536 + param) : param);
                const bool is_high = cp >= 0xD800 && cp <= 0xDBFF;
                const bool is_low = cp >= 0xDC00 && cp <= 0xDFFF;
                if (is_low && high_surrogate != 0 && out.size() == high_surrogate_end) {
                    out.resize(out.size() - 3);
                    cp = 0x10000 + ((high_surrogate - 0xD800) << 10) + (cp - 0xDC00);
                } else if (is_high || is_low) {
                    cp = 0xFFFD;  // unpaired half: never emit CESU-8 surrogate bytes
                }
                append_utf8(out, cp);
                high_surrogate = is_high ? static_cast<uint32_t>(param < 0 ? (65536 + param) : param) : 0;
                high_surrogate_end = out.size();
                pending_skip_chars = stack.back().uc_skip;
            } else if (word == "emdash") {
                append_utf8(out, 0x2014);
            } else if (word == "endash") {
                append_utf8(out, 0x2013);
            } else if (word == "lquote") {
                append_utf8(out, 0x2018);
            } else if (word == "rquote") {
                append_utf8(out, 0x2019);
            } else if (word == "ldblquote") {
                append_utf8(out, 0x201C);
            } else if (word == "rdblquote") {
                append_utf8(out, 0x201D);
            }
            continue;
        }

        // Literal character
        if (!stack.back().skip_group) {
            if (pending_skip_chars > 0) {
                --pending_skip_chars;
            } else {
                out.push_back(ch);
            }
        }
        ++i;
    }

    // Trim trailing lone newline often emitted by final \par
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) {
        out.pop_back();
    }
    sanitize_utf8(out);  // raw 8-bit literals in the RTF body
    return out;
}

} // namespace prezent::importers
