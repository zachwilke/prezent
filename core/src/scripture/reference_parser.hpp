#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace prezent::scripture {

struct ParsedReference {
    int32_t book_num = 0;       // 1..66
    int32_t chapter = 0;        // 1-based
    int32_t verse_start = 0;    // 0 means whole chapter
    int32_t verse_end = 0;      // inclusive (equals verse_start for single verse, 0 for whole chapter)
    std::string canonical_book; // e.g. "John", "1 Corinthians"

    std::string format() const;
};

struct BookMatch {
    int32_t book_num = 0;       // 1..66
    std::string canonical_name; // e.g. "John", "1 John"
    int32_t chapter_count = 0;  // canonical chapter count
    int32_t score = 0;          // 0..1000 (higher is better)
};

// Parse an exact or typo-tolerant scripture reference (e.g. "jn 3:16-17", "jonh 3 16", "1cor13:4", "first john 4:8")
std::optional<ParsedReference> parse_reference(std::string_view input);

// Fuzzy-match partial, abbreviated, numbered, or misspelled Bible book names for instant autocomplete
std::vector<BookMatch> fuzzy_match_books(std::string_view raw_query, int32_t max_results = 6);

// Canonical 66-book metadata
std::string_view canonical_book_name(int32_t book_num);
int32_t book_chapter_count(int32_t book_num);

// Optimal string alignment (Damerau-Levenshtein) edit distance supporting adjacent transpositions (e.g. "jonh" <-> "john" = 1)
// Exact for strings up to 64 bytes; beyond that it returns max(len(a), len(b)), an upper bound.
int32_t damerau_levenshtein(std::string_view a, std::string_view b);

} // namespace prezent::scripture
