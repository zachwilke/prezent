#pragma once

#include "db/database.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace prezent::scripture {

enum class SuggestionKind : int32_t {
    Book = 0,
    Reference = 1,
    Verse = 2
};

struct ScriptureSuggestion {
    SuggestionKind kind = SuggestionKind::Verse;
    int32_t book_num = 0;
    int32_t chapter = 0;
    int32_t verse_start = 0;
    int32_t verse_end = 0;
    int32_t chapter_count = 0;
    int32_t score = 0;
    bool cached_in_active = false;
    std::string bible_abbrev;
    std::string completion;   // Text inserted into search box on Tab / click
    std::string display_ref;  // e.g. "John", "John 3", "John 3:16"
    std::string match_hint;   // e.g. "21 ch · 2 cached", "Book + Words", "Fuzzy Match"
    std::string snippet;      // Preview text
};

// Unified fuzzy scripture search & instant autocomplete across books, partial references,
// mixed book+word queries ("john loved world", "psalm 23 shepherd"), and typo-tolerant verse text.
std::vector<ScriptureSuggestion> suggest_scripture(
    const db::Database& db,
    std::string_view active_bible_abbrev,
    std::string_view raw_query,
    int32_t max_suggestions = 14);

} // namespace prezent::scripture
