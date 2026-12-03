#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace prezent::production {

// Rolling 2-line broadcast closed-caption window (compatible with on-device Whisper / CoreML / DirectML / Speech bridges)
class LiveCaptionBuffer {
public:
    void push(std::string_view text, bool is_final);
    void clear();
    std::string formatted_two_line_window() const;
    std::vector<std::string> recent_transcript_lines() const;

private:
    std::string last_final_;
    std::string current_partial_;
    std::vector<std::string> history_;
};

// Detects UTF-8 RTL scripts (Hebrew, Arabic, Syriac, Thaana) for automatic HarfBuzz RTL shaping
bool contains_rtl_script(std::string_view utf8);
bool is_rtl_locale(std::string_view locale_code);

// Full multi-language operator UI string catalog (en, es, pt, fr, de, ko, ar, he)
std::string translate_ui_key(std::string_view locale_code, std::string_view key);

} // namespace prezent::production
