#include "scripture/reference_parser.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <vector>

namespace prezent::scripture {

namespace {

struct BookEntry {
    int32_t num;
    const char* canonical;
    std::vector<const char*> aliases;
};

const std::vector<BookEntry>& canon_books() {
    static const std::vector<BookEntry> kBooks = {
        {1, "Genesis", {"gen", "ge", "gn"}},
        {2, "Exodus", {"exod", "exo", "ex"}},
        {3, "Leviticus", {"lev", "le", "lv"}},
        {4, "Numbers", {"num", "nu", "nm", "nb"}},
        {5, "Deuteronomy", {"deut", "deu", "dt"}},
        {6, "Joshua", {"josh", "jos", "jsh"}},
        {7, "Judges", {"judg", "jdg", "jg", "jdgs"}},
        {8, "Ruth", {"rth", "ru"}},
        {9, "1 Samuel", {"1sam", "1sa", "1s", "isam", "1sm"}},
        {10, "2 Samuel", {"2sam", "2sa", "2s", "iisam", "2sm"}},
        {11, "1 Kings", {"1kgs", "1ki", "1k", "ikgs"}},
        {12, "2 Kings", {"2kgs", "2ki", "2k", "iikgs"}},
        {13, "1 Chronicles", {"1chr", "1ch", "1chron", "ichr"}},
        {14, "2 Chronicles", {"2chr", "2ch", "2chron", "iichr"}},
        {15, "Ezra", {"ezr", "ez"}},
        {16, "Nehemiah", {"neh", "ne"}},
        {17, "Esther", {"esth", "est", "es"}},
        {18, "Job", {"jb"}},
        {19, "Psalms", {"psalm", "psa", "ps", "pss", "psm"}},
        {20, "Proverbs", {"prov", "pro", "prv", "pr"}},
        {21, "Ecclesiastes", {"eccl", "ecc", "ec", "qoh"}},
        {22, "Song of Solomon", {"song", "sng", "sos", "so", "cant", "canticles", "songofsongs"}},
        {23, "Isaiah", {"isa", "is"}},
        {24, "Jeremiah", {"jer", "je", "jr"}},
        {25, "Lamentations", {"lam", "la"}},
        {26, "Ezekiel", {"ezek", "eze", "ezk"}},
        {27, "Daniel", {"dan", "da", "dn"}},
        {28, "Hosea", {"hos", "ho"}},
        {29, "Joel", {"jol", "jl", "joe"}},
        {30, "Amos", {"amo", "am"}},
        {31, "Obadiah", {"obad", "oba", "ob"}},
        {32, "Jonah", {"jon", "jnh"}},
        {33, "Micah", {"mic", "mc"}},
        {34, "Nahum", {"nah", "nam", "na"}},
        {35, "Habakkuk", {"hab", "hb"}},
        {36, "Zephaniah", {"zeph", "zep", "zp"}},
        {37, "Haggai", {"hag", "hg"}},
        {38, "Zechariah", {"zech", "zec", "zc"}},
        {39, "Malachi", {"mal", "ml"}},
        {40, "Matthew", {"matt", "mat", "mt"}},
        {41, "Mark", {"mrk", "mar", "mk", "mr"}},
        {42, "Luke", {"luk", "lk"}},
        {43, "John", {"joh", "jhn", "jn"}},
        {44, "Acts", {"act", "ac"}},
        {45, "Romans", {"rom", "ro", "rm"}},
        {46, "1 Corinthians", {"1cor", "1co", "icor"}},
        {47, "2 Corinthians", {"2cor", "2co", "iicor"}},
        {48, "Galatians", {"gal", "ga"}},
        {49, "Ephesians", {"eph", "ep"}},
        {50, "Philippians", {"phil", "php", "pp"}},
        {51, "Colossians", {"col", "co"}},
        {52, "1 Thessalonians", {"1thess", "1thes", "1th", "ithess"}},
        {53, "2 Thessalonians", {"2thess", "2thes", "2th", "iithess"}},
        {54, "1 Timothy", {"1tim", "1ti", "itim"}},
        {55, "2 Timothy", {"2tim", "2ti", "iitim"}},
        {56, "Titus", {"tit", "ti"}},
        {57, "Philemon", {"phlm", "phm", "pm"}},
        {58, "Hebrews", {"heb", "he"}},
        {59, "James", {"jas", "jm", "jam"}},
        {60, "1 Peter", {"1pet", "1pe", "1pt", "1p", "ipet"}},
        {61, "2 Peter", {"2pet", "2pe", "2pt", "2p", "iipet"}},
        {62, "1 John", {"1jn", "1jo", "1jhn", "1j", "ijohn"}},
        {63, "2 John", {"2jn", "2jo", "2jhn", "2j", "iijohn"}},
        {64, "3 John", {"3jn", "3jo", "3jhn", "3j", "iiijohn"}},
        {65, "Jude", {"jud", "jd"}},
        {66, "Revelation", {"rev", "re", "rv", "revelations"}}
    };
    return kBooks;
}

std::string normalize_book_token(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (unsigned char c : raw) {
        if (std::isalnum(c)) {
            out.push_back(static_cast<char>(std::tolower(c)));
        }
    }
    return out;
}

bool parse_positive_int(std::string_view s, int32_t& out) {
    if (s.empty()) return false;
    int32_t val = 0;
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), val);
    if (ec != std::errc{} || ptr != s.data() + s.size() || val <= 0) {
        return false;
    }
    out = val;
    return true;
}

std::string_view trim(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

const BookEntry* match_book(std::string_view raw_book) {
    const std::string key = normalize_book_token(raw_book);
    if (key.empty()) return nullptr;

    const auto& books = canon_books();
    // 1. Exact canonical normalized match or exact alias match
    for (const auto& b : books) {
        if (normalize_book_token(b.canonical) == key) {
            return &b;
        }
        for (const char* alias : b.aliases) {
            if (key == alias) {
                return &b;
            }
        }
    }
    // 2. Prefix match on canonical normalized name (at least 2 chars)
    if (key.size() >= 2) {
        for (const auto& b : books) {
            const std::string norm = normalize_book_token(b.canonical);
            if (norm.rfind(key, 0) == 0) {
                return &b;
            }
        }
    }
    return nullptr;
}

} // namespace

std::string ParsedReference::format() const {
    std::string out = canonical_book + " " + std::to_string(chapter);
    if (verse_start > 0) {
        out += ":" + std::to_string(verse_start);
        if (verse_end > verse_start) {
            out += "-" + std::to_string(verse_end);
        }
    }
    return out;
}

std::string_view canonical_book_name(int32_t book_num) {
    const auto& books = canon_books();
    if (book_num < 1 || book_num > static_cast<int32_t>(books.size())) {
        return {};
    }
    return books[static_cast<size_t>(book_num - 1)].canonical;
}

std::optional<ParsedReference> parse_reference(std::string_view input) {
    input = trim(input);
    if (input.empty()) return std::nullopt;

    // Locate the trailing chapter[:verse[-verse]] segment.
    // Find the last whitespace before digits, or scan backwards across digits/:/-/.
    size_t num_start = input.size();
    while (num_start > 0) {
        const unsigned char c = static_cast<unsigned char>(input[num_start - 1]);
        if (std::isdigit(c) || c == ':' || c == '-' || c == '.' || std::isspace(c)) {
            --num_start;
        } else {
            break;
        }
    }

    // Backtrack if we ate digits belonging to a book prefix (unlikely since letters precede)
    // Now split book_part and numeric_part cleanly
    std::string_view book_part = trim(input.substr(0, num_start));
    std::string_view ref_part = trim(input.substr(num_start));
    if (book_part.empty() || ref_part.empty()) {
        return std::nullopt;
    }

    const BookEntry* book = match_book(book_part);
    if (!book) {
        return std::nullopt;
    }

    // Normalize '.' or space between chapter and verse ("John 3.16" or "John 3 16")
    std::string cleaned_ref;
    cleaned_ref.reserve(ref_part.size());
    bool seen_sep = false;
    for (size_t i = 0; i < ref_part.size(); ++i) {
        char c = ref_part[i];
        if (std::isspace(static_cast<unsigned char>(c))) {
            // Space between chapter and verse acts as ':' if no colon yet and next char is digit
            if (!seen_sep && !cleaned_ref.empty() && i + 1 < ref_part.size() &&
                std::isdigit(static_cast<unsigned char>(ref_part[i + 1]))) {
                cleaned_ref.push_back(':');
                seen_sep = true;
            }
            continue;
        }
        if (c == '.') {
            c = ':';
        }
        if (c == ':') {
            seen_sep = true;
        }
        cleaned_ref.push_back(c);
    }

    ParsedReference result;
    result.book_num = book->num;
    result.canonical_book = book->canonical;

    const size_t colon = cleaned_ref.find(':');
    if (colon == std::string::npos) {
        if (!parse_positive_int(cleaned_ref, result.chapter)) {
            return std::nullopt;
        }
        result.verse_start = 0;
        result.verse_end = 0;
        return result;
    }

    if (!parse_positive_int(std::string_view(cleaned_ref).substr(0, colon), result.chapter)) {
        return std::nullopt;
    }

    const std::string_view verses = std::string_view(cleaned_ref).substr(colon + 1);
    const size_t dash = verses.find('-');
    if (dash == std::string::npos) {
        if (!parse_positive_int(verses, result.verse_start)) {
            return std::nullopt;
        }
        result.verse_end = result.verse_start;
    } else {
        if (!parse_positive_int(verses.substr(0, dash), result.verse_start) ||
            !parse_positive_int(verses.substr(dash + 1), result.verse_end)) {
            return std::nullopt;
        }
        if (result.verse_end < result.verse_start) {
            return std::nullopt;
        }
    }

    return result;
}

} // namespace prezent::scripture
