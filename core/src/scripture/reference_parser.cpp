#include "scripture/reference_parser.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <system_error>
#include <utility>
#include <vector>

namespace prezent::scripture {

namespace {

struct BookEntry {
    int32_t num;
    const char* canonical;
    int32_t chapters;
    std::vector<const char*> aliases;
};

const std::vector<BookEntry>& canon_books() {
    static const std::vector<BookEntry> kBooks = {
        {1, "Genesis", 50, {"gen", "ge", "gn"}},
        {2, "Exodus", 40, {"exod", "exo", "ex"}},
        {3, "Leviticus", 27, {"lev", "le", "lv"}},
        {4, "Numbers", 36, {"num", "nu", "nm", "nb"}},
        {5, "Deuteronomy", 34, {"deut", "deu", "dt"}},
        {6, "Joshua", 24, {"josh", "jos", "jsh"}},
        {7, "Judges", 21, {"judg", "jdg", "jg", "jdgs"}},
        {8, "Ruth", 4, {"rth", "ru"}},
        {9, "1 Samuel", 31, {"1sam", "1sa", "1s", "isam", "1sm"}},
        {10, "2 Samuel", 24, {"2sam", "2sa", "2s", "iisam", "2sm"}},
        {11, "1 Kings", 22, {"1kgs", "1ki", "1k", "ikgs"}},
        {12, "2 Kings", 25, {"2kgs", "2ki", "2k", "iikgs"}},
        {13, "1 Chronicles", 29, {"1chr", "1ch", "1chron", "ichr"}},
        {14, "2 Chronicles", 36, {"2chr", "2ch", "2chron", "iichr"}},
        {15, "Ezra", 10, {"ezr", "ez"}},
        {16, "Nehemiah", 13, {"neh", "ne"}},
        {17, "Esther", 10, {"esth", "est", "es"}},
        {18, "Job", 42, {"jb"}},
        {19, "Psalms", 150, {"psalm", "psa", "ps", "pss", "psm"}},
        {20, "Proverbs", 31, {"prov", "pro", "prv", "pr", "proverb"}},
        {21, "Ecclesiastes", 12, {"eccl", "ecc", "ec", "qoh"}},
        {22, "Song of Solomon", 8, {"song", "sng", "sos", "so", "cant", "canticles", "songofsongs"}},
        {23, "Isaiah", 66, {"isa", "is"}},
        {24, "Jeremiah", 52, {"jer", "je", "jr"}},
        {25, "Lamentations", 5, {"lam", "la"}},
        {26, "Ezekiel", 48, {"ezek", "eze", "ezk"}},
        {27, "Daniel", 12, {"dan", "da", "dn"}},
        {28, "Hosea", 14, {"hos", "ho"}},
        {29, "Joel", 3, {"jol", "jl", "joe"}},
        {30, "Amos", 9, {"amo", "am"}},
        {31, "Obadiah", 1, {"obad", "oba", "ob"}},
        {32, "Jonah", 4, {"jon", "jnh"}},
        {33, "Micah", 7, {"mic", "mc"}},
        {34, "Nahum", 3, {"nah", "nam", "na"}},
        {35, "Habakkuk", 3, {"hab", "hb"}},
        {36, "Zephaniah", 3, {"zeph", "zep", "zp"}},
        {37, "Haggai", 2, {"hag", "hg"}},
        {38, "Zechariah", 14, {"zech", "zec", "zc"}},
        {39, "Malachi", 4, {"mal", "ml"}},
        {40, "Matthew", 28, {"matt", "mat", "mt"}},
        {41, "Mark", 16, {"mrk", "mar", "mk", "mr"}},
        {42, "Luke", 24, {"luk", "lk"}},
        {43, "John", 21, {"joh", "jhn", "jn"}},
        {44, "Acts", 28, {"act", "ac"}},
        {45, "Romans", 16, {"rom", "ro", "rm"}},
        {46, "1 Corinthians", 16, {"1cor", "1co", "icor"}},
        {47, "2 Corinthians", 13, {"2cor", "2co", "iicor"}},
        {48, "Galatians", 6, {"gal", "ga"}},
        {49, "Ephesians", 6, {"eph", "ep"}},
        {50, "Philippians", 4, {"phil", "php", "pp"}},
        {51, "Colossians", 4, {"col", "co"}},
        {52, "1 Thessalonians", 5, {"1thess", "1thes", "1th", "ithess"}},
        {53, "2 Thessalonians", 3, {"2thess", "2thes", "2th", "iithess"}},
        {54, "1 Timothy", 6, {"1tim", "1ti", "itim"}},
        {55, "2 Timothy", 4, {"2tim", "2ti", "iitim"}},
        {56, "Titus", 3, {"tit", "ti"}},
        {57, "Philemon", 1, {"phlm", "phm", "pm"}},
        {58, "Hebrews", 13, {"heb", "he"}},
        {59, "James", 5, {"jas", "jm", "jam"}},
        {60, "1 Peter", 5, {"1pet", "1pe", "1pt", "1p", "ipet"}},
        {61, "2 Peter", 3, {"2pet", "2pe", "2pt", "2p", "iipet"}},
        {62, "1 John", 5, {"1jn", "1jo", "1jhn", "1j", "ijohn"}},
        {63, "2 John", 1, {"2jn", "2jo", "2jhn", "2j", "iijohn"}},
        {64, "3 John", 1, {"3jn", "3jo", "3jhn", "3j", "iiijohn"}},
        {65, "Jude", 1, {"jud", "jd"}},
        {66, "Revelation", 22, {"rev", "re", "rv", "revelations"}}
    };
    return kBooks;
}

std::string_view trim(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

std::string to_lower_ascii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

// Normalizes leading spoken/ordinal book prefixes ("first john" -> "1john", "2nd cor" -> "2cor", "ii tim" -> "2tim")
std::string normalize_book_token(std::string_view raw) {
    const std::string lower = to_lower_ascii(trim(raw));
    std::vector<std::string> words;
    std::string cur;
    for (unsigned char c : lower) {
        if (std::isalnum(c)) {
            cur.push_back(static_cast<char>(c));
        } else if (!cur.empty()) {
            words.push_back(std::move(cur));
            cur.clear();
        }
    }
    if (!cur.empty()) words.push_back(std::move(cur));
    if (words.empty()) return {};

    if (words.size() >= 2) {
        if (words[0] == "first" || words[0] == "1st" || words[0] == "i") {
            words[0] = "1";
        } else if (words[0] == "second" || words[0] == "2nd" || words[0] == "ii") {
            words[0] = "2";
        } else if (words[0] == "third" || words[0] == "3rd" || words[0] == "iii") {
            words[0] = "3";
        }
    }

    std::string out;
    for (const auto& w : words) out += w;
    return out;
}

// Strips leading '1'/'2'/'3' from numbered books ("1corinthians" -> "corinthians")
std::string_view strip_leading_book_digit(std::string_view norm) {
    if (norm.size() > 1 && (norm[0] == '1' || norm[0] == '2' || norm[0] == '3')) {
        return norm.substr(1);
    }
    return norm;
}

bool is_subsequence_match(std::string_view needle, std::string_view haystack, int32_t& out_bonus) {
    if (needle.empty() || needle.size() > haystack.size()) return false;
    // Require first character match to avoid noisy unrelated subsequences
    if (needle[0] != haystack[0]) return false;

    size_t ni = 0;
    int32_t gaps = 0;
    size_t last_match = 0;
    for (size_t hi = 0; hi < haystack.size() && ni < needle.size(); ++hi) {
        if (haystack[hi] == needle[ni]) {
            if (ni > 0 && hi > last_match + 1) {
                gaps += static_cast<int32_t>(hi - last_match - 1);
            }
            last_match = hi;
            ++ni;
        }
    }
    if (ni != needle.size()) return false;
    out_bonus = std::max(0, 80 - gaps * 8);
    return true;
}

int32_t score_book_candidate(std::string_view key, const BookEntry& b) {
    const std::string norm = normalize_book_token(b.canonical);
    const std::string_view base = strip_leading_book_digit(norm);
    const bool key_has_digit = !key.empty() && (key[0] == '1' || key[0] == '2' || key[0] == '3');
    const bool book_has_digit = (base.size() != norm.size());

    // 1. Exact canonical match
    if (norm == key) return 1000;

    // 2. Exact alias match
    for (const char* alias : b.aliases) {
        if (key == alias) return 980;
    }

    // 3. Exact base match on numbered book (e.g. "john" -> "1 John", "2 John", "3 John"; "corinthians" -> "1 Corinthians")
    if (!key_has_digit && book_has_digit && base == key) {
        return 860 - (norm[0] - '1') * 6;
    }

    // 4. Prefix match on canonical name
    if (norm.rfind(key, 0) == 0) {
        // Favor shorter/closer completions (e.g. "joh" -> "John" before "Jonah" wait "joh" only matches John; "jo" -> Job/Joel/John/Jonah/Joshua)
        const int32_t length_bonus = std::max(0, 30 - static_cast<int32_t>(norm.size() - key.size()) * 2);
        return 910 + length_bonus;
    }

    // 5. Prefix match on alias (when key >= 2 chars)
    if (key.size() >= 2) {
        for (const char* alias : b.aliases) {
            const std::string_view av(alias);
            if (av.rfind(key, 0) == 0) {
                return 885;
            }
        }
    }

    // 6. Prefix match on numbered book's main word (e.g. "cor" -> "1 Corinthians", "2 Corinthians"; "tim" -> "1 Timothy", "2 Timothy")
    if (!key_has_digit && book_has_digit && key.size() >= 2 && base.rfind(key, 0) == 0) {
        return 830 - (norm[0] - '1') * 6;
    }

    // 7. Numbered prefix match (e.g. "1j" -> "1 John", "2c" -> "2 Chronicles", "2 Corinthians")
    if (key_has_digit && book_has_digit && key[0] == norm[0] && key.size() >= 2) {
        const std::string_view rest = key.substr(1);
        if (base.rfind(rest, 0) == 0) {
            return 895;
        }
    }

    // 8. Typo-tolerant Damerau-Levenshtein match (for queries >= 3 chars)
    int32_t best = 0;
    if (key.size() >= 3) {
        auto eval_edit = [&](std::string_view target, int32_t base_score) {
            if (target.size() < 3) return;
            // Compare full target and same-length prefix (so "philipian" matches "philippians" and "jonh" matches "john")
            const int32_t d_full = damerau_levenshtein(key, target);
            const int32_t max_d = (key.size() >= 7 && target.size() >= 7) ? 2 : 1;
            if (d_full <= max_d) {
                // Require at least first char OR adjacent transposition of first two chars to cut false positives
                const bool head_ok = (key[0] == target[0]) ||
                    (key.size() >= 2 && target.size() >= 2 && key[0] == target[1] && key[1] == target[0]);
                if (head_ok) {
                    const int32_t s = base_score - d_full * 70 - std::abs(static_cast<int32_t>(key.size()) - static_cast<int32_t>(target.size())) * 6;
                    best = std::max(best, s);
                }
            }
            // Prefix typo tolerance for long books (e.g. "thesal" vs "thessal" in "1thessalonians")
            if (key.size() >= 4 && target.size() > key.size() + 1) {
                const std::string_view pref = target.substr(0, std::min(target.size(), key.size() + 1));
                const int32_t d_pref = damerau_levenshtein(key, pref);
                if (d_pref <= 1 && key[0] == target[0]) {
                    best = std::max(best, base_score - 115);
                }
            }
        };

        eval_edit(norm, 855);
        if (!key_has_digit && book_has_digit) {
            eval_edit(base, 815 - (norm[0] - '1') * 5);
        }
        for (const char* alias : b.aliases) {
            const std::string_view av(alias);
            if (av.size() >= 4) {
                eval_edit(av, 840);
            }
        }
    }

    // 9. Consonant / ordered subsequence match (e.g. "phlp" -> "Philippians", "rvl" -> "Revelation", "jhn" -> "John")
    if (key.size() >= 3) {
        int32_t bonus = 0;
        if (is_subsequence_match(key, norm, bonus)) {
            best = std::max(best, 560 + bonus);
        } else if (!key_has_digit && book_has_digit && is_subsequence_match(key, base, bonus)) {
            best = std::max(best, 535 + bonus - (norm[0] - '1') * 5);
        }
    }

    return best;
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

// Longest normalized book key is "1thessalonians" (14). Anything much longer is not a book name,
// and scoring it against all 66 books and their aliases is pure wasted work.
constexpr size_t kMaxBookKeyBytes = 32;
// A reference is "<book> <chapter>:<verse>-<verse>". Longer input (a pasted paragraph) is not one.
constexpr size_t kMaxReferenceBytes = 256;

const BookEntry* match_book_strict_or_fuzzy(std::string_view raw_book) {
    const std::string key = normalize_book_token(raw_book);
    if (key.empty() || key.size() > kMaxBookKeyBytes) return nullptr;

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
    // 3. Typo-tolerant fallback (score >= 700, e.g. "jonh 3:16", "philipians 4:13", "pslam 23", "mathew 5:14")
    if (key.size() >= 4) {
        const BookEntry* best_book = nullptr;
        int32_t best_score = 0;
        for (const auto& b : books) {
            const int32_t s = score_book_candidate(key, b);
            if (s > best_score) {
                best_score = s;
                best_book = &b;
            }
        }
        if (best_book && best_score >= 680) {
            return best_book;
        }
    }
    return nullptr;
}

} // namespace

int32_t damerau_levenshtein(std::string_view a, std::string_view b) {
    const size_t n = a.size();
    const size_t m = b.size();
    if (n == 0) return static_cast<int32_t>(m);
    if (m == 0) return static_cast<int32_t>(n);

    // Callers only ask "is this within 1-2 edits?" about words and book names. The work is
    // O(n*m), so past this length return the trivial upper bound instead of an exact distance:
    // a pasted 64 KB "word" used to allocate and fill a multi-megabyte matrix per candidate.
    constexpr size_t kMaxLen = 64;
    if (n > kMaxLen || m > kMaxLen) return static_cast<int32_t>(std::min<size_t>(std::max(n, m), INT32_MAX));

    // Three rolling rows on the stack: no heap allocation per comparison.
    std::array<int32_t, kMaxLen + 1> prev2{};
    std::array<int32_t, kMaxLen + 1> prev{};
    std::array<int32_t, kMaxLen + 1> cur{};
    for (size_t j = 0; j <= m; ++j) prev[j] = static_cast<int32_t>(j);

    for (size_t i = 1; i <= n; ++i) {
        cur[0] = static_cast<int32_t>(i);
        for (size_t j = 1; j <= m; ++j) {
            const int32_t cost = (a[i - 1] == b[j - 1]) ? 0 : 1;
            int32_t val = std::min({
                prev[j] + 1,        // deletion
                cur[j - 1] + 1,     // insertion
                prev[j - 1] + cost  // substitution
            });
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) {
                val = std::min(val, prev2[j - 2] + 1); // transposition
            }
            cur[j] = val;
        }
        prev2 = prev;
        prev = cur;
    }
    return prev[m];
}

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

int32_t book_chapter_count(int32_t book_num) {
    const auto& books = canon_books();
    if (book_num < 1 || book_num > static_cast<int32_t>(books.size())) {
        return 0;
    }
    return books[static_cast<size_t>(book_num - 1)].chapters;
}

std::vector<BookMatch> fuzzy_match_books(std::string_view raw_query, int32_t max_results) {
    std::vector<BookMatch> matches;
    if (max_results <= 0) return matches;

    if (raw_query.size() > kMaxReferenceBytes) return matches;
    const std::string key = normalize_book_token(raw_query);
    if (key.empty() || key.size() > kMaxBookKeyBytes) return matches;

    // Require at least 2 chars unless user typed a leading book number ("1", "2", "3")
    if (key.size() == 1 && key[0] != '1' && key[0] != '2' && key[0] != '3') {
        // Single letter still matches canonical names starting with that letter (e.g. "j" -> John, James, Joshua...)
        for (const auto& b : canon_books()) {
            const std::string norm = normalize_book_token(b.canonical);
            if (!norm.empty() && norm[0] == key[0]) {
                matches.push_back(BookMatch{b.num, b.canonical, b.chapters, 800 - b.num});
            }
        }
        if (static_cast<int32_t>(matches.size()) > max_results) {
            matches.resize(static_cast<size_t>(max_results));
        }
        return matches;
    }

    for (const auto& b : canon_books()) {
        const int32_t score = score_book_candidate(key, b);
        if (score >= 520) {
            matches.push_back(BookMatch{b.num, b.canonical, b.chapters, score});
        }
    }

    std::stable_sort(matches.begin(), matches.end(), [](const BookMatch& a, const BookMatch& b) {
        if (a.score != b.score) return a.score > b.score;
        return a.book_num < b.book_num;
    });

    if (static_cast<int32_t>(matches.size()) > max_results) {
        matches.resize(static_cast<size_t>(max_results));
    }
    return matches;
}

std::optional<ParsedReference> parse_reference(std::string_view input) {
    input = trim(input);
    // Rejected, not truncated: cutting a long string could turn its middle into a "reference".
    if (input.empty() || input.size() > kMaxReferenceBytes) return std::nullopt;

    // Locate the trailing chapter[:verse[-verse]] segment.
    size_t num_start = input.size();
    while (num_start > 0) {
        const unsigned char c = static_cast<unsigned char>(input[num_start - 1]);
        if (std::isdigit(c) || c == ':' || c == '-' || c == '.' || std::isspace(c)) {
            --num_start;
        } else {
            break;
        }
    }

    std::string_view book_part = trim(input.substr(0, num_start));
    std::string_view ref_part = trim(input.substr(num_start));
    if (book_part.empty() || ref_part.empty()) {
        return std::nullopt;
    }

    const BookEntry* book = match_book_strict_or_fuzzy(book_part);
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
        if (result.chapter > book->chapters) {
            return std::nullopt;
        }
        result.verse_start = 0;
        result.verse_end = 0;
        return result;
    }

    if (!parse_positive_int(std::string_view(cleaned_ref).substr(0, colon), result.chapter)) {
        return std::nullopt;
    }
    if (result.chapter > book->chapters) {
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
