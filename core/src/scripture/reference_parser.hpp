#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace prezent::scripture {

struct ParsedReference {
    int32_t book_num = 0;       // 1..66
    int32_t chapter = 0;        // 1-based
    int32_t verse_start = 0;    // 0 means whole chapter
    int32_t verse_end = 0;      // inclusive (equals verse_start for single verse, 0 for whole chapter)
    std::string canonical_book; // e.g. "John", "1 Corinthians"

    std::string format() const;
};

std::optional<ParsedReference> parse_reference(std::string_view input);
std::string_view canonical_book_name(int32_t book_num);

} // namespace prezent::scripture
