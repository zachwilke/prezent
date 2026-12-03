#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace prezent::importers {

// UTF-8 std::string <-> std::filesystem::path.
//
// Every path string crossing the C API is UTF-8. On Windows `fs::path(std::string)` and
// `path::string()` convert through the ANSI code page instead: a UTF-8 name is mis-decoded on the
// way in, and `.string()` THROWS on the way out for any name the code page cannot represent
// (e.g. a Korean song title on a Western-locale PC). The char8_t overloads are UTF-8 on every
// platform, so always convert through these two functions, and open streams with the fs::path
// overload (`std::ifstream f(path_from_utf8(s))`) — never with a narrow string.

inline std::filesystem::path path_from_utf8(std::string_view utf8) {
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}

// Never throws: a name that cannot be converted (unpaired UTF-16 surrogate on Windows) yields an
// empty string, which callers treat like any other unusable file name.
inline std::string path_to_utf8(const std::filesystem::path& p) {
    try {
        const std::u8string s = p.u8string();
        return std::string(s.begin(), s.end());
    } catch (...) {
        return {};
    }
}

} // namespace prezent::importers
