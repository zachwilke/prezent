#include "scripture/scripture_search.hpp"

#include "scripture/reference_parser.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace prezent::scripture {

namespace {

std::string_view trim_sv(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

std::string to_lower_str(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) out.push_back(static_cast<char>(std::tolower(c)));
    return out;
}

bool eq_ignore_case(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

std::vector<std::string> tokenize_words(std::string_view s) {
    std::vector<std::string> out;
    std::string cur;
    for (unsigned char c : s) {
        if (std::isalnum(c)) {
            cur.push_back(static_cast<char>(std::tolower(c)));
        } else if (!cur.empty()) {
            out.push_back(std::move(cur));
            cur.clear();
        }
    }
    if (!cur.empty()) out.push_back(std::move(cur));
    return out;
}

// Limits applied here as well as in the engine, so this module is safe for any caller.
// No reference or keyword search needs more; unbounded input used to cost seconds per keystroke.
constexpr size_t kMaxQueryBytes = 256;
constexpr size_t kMaxQueryTokens = 12; // also bounds the FTS expression built from the tokens
constexpr size_t kMaxTokenBytes = 48;  // tokens are ASCII alphanumerics, so a byte cut is safe
constexpr size_t kMaxAbbrevBytes = 32; // "BSB", "KJV", "NIV2011"

// Cuts at `max_bytes` without splitting a UTF-8 sequence.
std::string_view clamp_utf8(std::string_view s, size_t max_bytes) {
    if (s.size() <= max_bytes) return s;
    size_t n = max_bytes;
    while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
    return s.substr(0, n);
}

std::vector<std::string> tokenize_query(std::string_view s) {
    std::vector<std::string> tokens = tokenize_words(s);
    if (tokens.size() > kMaxQueryTokens) tokens.resize(kMaxQueryTokens);
    for (auto& t : tokens) {
        if (t.size() > kMaxTokenBytes) t.resize(kMaxTokenBytes);
    }
    return tokens;
}

bool is_stopword(std::string_view w) {
    static const std::unordered_set<std::string_view> kStop = {
        "a", "an", "the", "and", "or", "of", "to", "in", "on", "at", "by", "for",
        "is", "are", "was", "were", "be", "am", "as", "it", "he", "she", "we", "me",
        "my", "so", "do", "no", "if", "up", "go", "us", "his", "her", "its", "our",
        "who", "that", "this", "with", "from", "into", "unto", "not", "but", "all",
        "you", "your", "they", "them", "will", "shall", "have", "has", "had"
    };
    return kStop.find(w) != kStop.end();
}

// Common English words that must not be treated as Bible book prefixes in multi-word verse queries
bool is_book_prefix_excluded_in_multiword(std::string_view w) {
    if (w.size() <= 2) {
        // Allow only unambiguous 2-char abbreviations like "jn", "ps", "mt", "lk", "mk", "gn", "ex", "dt", "rv"
        static const std::unordered_set<std::string_view> kAllow2 = {
            "jn", "ps", "mt", "lk", "mk", "gn", "ex", "dt", "rv", "pr", "rm", "hb"
        };
        return kAllow2.find(w) == kAllow2.end();
    }
    if (is_stopword(w)) return true;
    static const std::unordered_set<std::string_view> kCommonVerseWords = {
        "god", "lord", "love", "life", "good", "word", "song", "king", "kings",
        "judge", "judges", "numbers", "number", "acts", "mark", "job", "ruth"
    };
    return kCommonVerseWords.find(w) != kCommonVerseWords.end();
}

bool is_all_digits(std::string_view s) {
    if (s.empty()) return false;
    for (unsigned char c : s) {
        if (!std::isdigit(c)) return false;
    }
    return true;
}

bool parse_int_sv(std::string_view s, int32_t& out) {
    if (s.empty()) return false;
    int32_t val = 0;
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), val);
    if (ec != std::errc{} || ptr != s.data() + s.size() || val <= 0) return false;
    out = val;
    return true;
}

struct PartialRef {
    int32_t book_num = 0;
    std::string canonical_book;
    int32_t chapter_count = 0;
    int32_t chapter = 0;
    bool has_colon = false;
    std::string verse_prefix; // e.g. "1" in "John 3:1"
    int32_t exact_verse_start = 0;
    int32_t exact_verse_end = 0;
};

std::optional<PartialRef> parse_partial_reference(std::string_view raw) {
    raw = trim_sv(raw);
    if (raw.empty()) return std::nullopt;

    // 1. Check full valid reference first (handles "jn 3:16-17", "jonh 3 16", "1cor13:4", "ps 23")
    if (auto full = parse_reference(raw)) {
        PartialRef pr;
        pr.book_num = full->book_num;
        pr.canonical_book = full->canonical_book;
        pr.chapter_count = book_chapter_count(full->book_num);
        pr.chapter = full->chapter;
        pr.has_colon = (full->verse_start > 0);
        if (full->verse_start > 0) {
            pr.verse_prefix = std::to_string(full->verse_start);
            pr.exact_verse_start = full->verse_start;
            pr.exact_verse_end = full->verse_end;
        }
        return pr;
    }

    // 2. Handle trailing colon or dash partial ref (e.g. "john 3:", "ps 23:", "john 3:16-")
    std::string_view stripped = raw;
    bool trailing_colon = false;
    while (!stripped.empty() && (stripped.back() == ':' || stripped.back() == '.' || stripped.back() == '-' ||
                                 std::isspace(static_cast<unsigned char>(stripped.back())))) {
        if (stripped.back() == ':' || stripped.back() == '.') trailing_colon = true;
        stripped.remove_suffix(1);
    }
    if (trailing_colon && !stripped.empty()) {
        if (auto full = parse_reference(stripped)) {
            PartialRef pr;
            pr.book_num = full->book_num;
            pr.canonical_book = full->canonical_book;
            pr.chapter_count = book_chapter_count(full->book_num);
            pr.chapter = full->chapter;
            pr.has_colon = true;
            if (full->verse_start > 0) {
                pr.verse_prefix = std::to_string(full->verse_start);
                pr.exact_verse_start = full->verse_start;
                pr.exact_verse_end = full->verse_end;
            }
            return pr;
        }
    }

    return std::nullopt;
}

// Score how well a single query token matches a list of verse words (0..100)
int32_t score_token_against_verse(
    const std::string& qt,
    const std::vector<std::string>& verse_words,
    int32_t& out_match_pos) {
    out_match_pos = -1;
    int32_t best = 0;

    for (size_t i = 0; i < verse_words.size(); ++i) {
        const std::string& vw = verse_words[i];
        int32_t s = 0;
        if (vw == qt) {
            s = 100;
        } else if (qt.size() >= 2 && vw.rfind(qt, 0) == 0) {
            // Prefix match (e.g. "strength" -> "strengthens", "forgiv" -> "forgive")
            s = 88;
        } else if (qt.size() >= 4 && vw.find(qt) != std::string::npos) {
            // Substring match
            s = 76;
        } else if (qt.size() >= 4 && vw.size() >= 3) {
            const int32_t len_diff = std::abs(static_cast<int32_t>(qt.size()) - static_cast<int32_t>(vw.size()));
            const int32_t max_d = (qt.size() >= 6 && vw.size() >= 6) ? 2 : 1;
            if (len_diff <= max_d) {
                const int32_t dist = damerau_levenshtein(qt, vw);
                if (dist == 1) {
                    s = 72;
                } else if (dist == 2 && max_d == 2 && (qt[0] == vw[0] || qt.back() == vw.back())) {
                    s = 56;
                }
            }
        }
        if (s > best) {
            best = s;
            out_match_pos = static_cast<int32_t>(i);
            if (best == 100) break;
        }
    }
    return best;
}

int32_t score_verse_fuzzy(
    const db::ScriptureSearchHitRecord& hit,
    const std::vector<std::string>& query_tokens,
    std::string_view raw_lower_phrase,
    std::string_view active_bible_abbrev,
    bool book_boosted,
    bool chapter_boosted) {
    if (query_tokens.empty()) {
        int32_t base = 600;
        if (book_boosted) base += 180;
        if (chapter_boosted) base += 90;
        if (eq_ignore_case(hit.bible_abbrev, active_bible_abbrev)) base += 45;
        return base;
    }

    const std::string lower_text = to_lower_str(hit.text);
    const std::vector<std::string> verse_words = tokenize_words(lower_text);
    if (verse_words.empty()) return 0;

    int32_t total_weight = 0;
    int32_t weighted_score = 0;
    int32_t meaningful_tokens = 0;
    int32_t meaningful_matched = 0;
    int32_t matched_tokens = 0;

    std::vector<int32_t> match_positions;
    match_positions.reserve(query_tokens.size());

    for (const auto& qt : query_tokens) {
        const bool stop = is_stopword(qt);
        const int32_t w = stop ? 35 : 100;
        total_weight += w;
        if (!stop) ++meaningful_tokens;

        int32_t pos = -1;
        const int32_t tok_score = score_token_against_verse(qt, verse_words, pos);
        if (tok_score > 0) {
            ++matched_tokens;
            if (!stop) ++meaningful_matched;
            weighted_score += tok_score * w;
            match_positions.push_back(pos);
        }
    }

    // Require at least one meaningful word match (or all tokens if query was only stopwords)
    if (meaningful_tokens > 0 && meaningful_matched == 0) return 0;
    if (matched_tokens == 0 || total_weight == 0) return 0;

    // Average match quality * 7.2 => 0..720 range
    int32_t score = static_cast<int32_t>((static_cast<int64_t>(weighted_score) * 720) / (static_cast<int64_t>(total_weight) * 100));

    // Exact coverage bonus when all meaningful tokens matched
    if (meaningful_tokens > 0 && meaningful_matched == meaningful_tokens) {
        score += 95;
    }

    // Sequential order & tight proximity bonus (rewards phrase matches like "god so loved the world")
    if (match_positions.size() >= 2) {
        int32_t ordered_pairs = 0;
        int32_t adjacent_pairs = 0;
        for (size_t i = 1; i < match_positions.size(); ++i) {
            if (match_positions[i] > match_positions[i - 1]) {
                ++ordered_pairs;
                if (match_positions[i] - match_positions[i - 1] <= 3) {
                    ++adjacent_pairs;
                }
            }
        }
        score += std::min(55, ordered_pairs * 14 + adjacent_pairs * 12);
    }

    // Exact phrase substring bonus
    if (raw_lower_phrase.size() >= 5 && lower_text.find(raw_lower_phrase) != std::string::npos) {
        score += 55;
    }

    if (book_boosted) score += 170;
    if (chapter_boosted) score += 80;
    if (eq_ignore_case(hit.bible_abbrev, active_bible_abbrev)) score += 35;

    return std::min(995, score);
}

std::string build_verse_hint(
    const db::ScriptureSearchHitRecord& hit,
    std::string_view active_bible_abbrev,
    std::string_view reason) {
    if (eq_ignore_case(hit.bible_abbrev, active_bible_abbrev)) {
        return std::string(reason) + " · " + hit.bible_abbrev;
    }
    return std::string(reason) + " · via " + hit.bible_abbrev + " → " + std::string(active_bible_abbrev);
}

ScriptureSuggestion make_verse_suggestion(
    const db::ScriptureSearchHitRecord& hit,
    std::string_view active_bible_abbrev,
    int32_t score,
    std::string_view reason) {
    ScriptureSuggestion s;
    s.kind = SuggestionKind::Verse;
    s.book_num = hit.book_num;
    s.chapter = hit.chapter;
    s.verse_start = hit.verse;
    s.verse_end = hit.verse;
    s.chapter_count = book_chapter_count(hit.book_num);
    s.score = score;
    s.cached_in_active = eq_ignore_case(hit.bible_abbrev, active_bible_abbrev);
    s.bible_abbrev = hit.bible_abbrev;
    s.completion = hit.reference;
    s.display_ref = hit.reference;
    s.match_hint = build_verse_hint(hit, active_bible_abbrev, reason);
    s.snippet = hit.text;
    return s;
}

} // namespace

std::vector<ScriptureSuggestion> suggest_scripture(
    const db::Database& db,
    std::string_view active_bible_abbrev,
    std::string_view raw_query,
    int32_t max_suggestions) {
    std::vector<ScriptureSuggestion> results;
    if (max_suggestions <= 0) return results;

    active_bible_abbrev = clamp_utf8(active_bible_abbrev, kMaxAbbrevBytes); // copied into every hint string
    const std::string active_abbrev = active_bible_abbrev.empty() ? "BSB" : std::string(active_bible_abbrev);
    const std::string_view trimmed = trim_sv(clamp_utf8(trim_sv(raw_query), kMaxQueryBytes));

    // Track verse deduplication across translations: (book << 24 | chapter << 12 | verse) -> index in results
    std::unordered_map<int64_t, size_t> seen_verses;

    auto verse_key = [](int32_t b, int32_t c, int32_t v) -> int64_t {
        return (static_cast<int64_t>(b) << 24) | (static_cast<int64_t>(c) << 12) | static_cast<int64_t>(v);
    };

    auto push_verse = [&](ScriptureSuggestion s) {
        const int64_t key = verse_key(s.book_num, s.chapter, s.verse_start);
        auto it = seen_verses.find(key);
        if (it == seen_verses.end()) {
            seen_verses[key] = results.size();
            results.push_back(std::move(s));
        } else {
            auto& existing = results[it->second];
            // Replace if new hit has higher score, or same/close score and cached in active translation
            if (s.score > existing.score || (s.cached_in_active && !existing.cached_in_active && s.score >= existing.score - 25)) {
                existing = std::move(s);
            }
        }
    };

    // -------------------------------------------------------------------------
    // Case 0: Empty query -> Quick starter verses (cached in active translation first)
    // -------------------------------------------------------------------------
    if (trimmed.empty()) {
        const auto starters = db.list_quick_starter_verses(active_abbrev, max_suggestions);
        int32_t rank = 800;
        for (const auto& h : starters) {
            const bool active = eq_ignore_case(h.bible_abbrev, active_abbrev);
            push_verse(make_verse_suggestion(h, active_abbrev, rank + (active ? 60 : 0), active ? "Cached" : "Popular"));
            rank -= 5;
        }
        if (static_cast<int32_t>(results.size()) > max_suggestions) {
            results.resize(static_cast<size_t>(max_suggestions));
        }
        return results;
    }

    // -------------------------------------------------------------------------
    // Case 1: Full or partial structured reference ("jn 3:16", "john 3", "john 3:", "john 3:1", "jonh 3:16")
    // -------------------------------------------------------------------------
    if (auto pr = parse_partial_reference(trimmed)) {
        // 1a. If user typed a full valid reference (with or without verse), check exact lookup first
        if (auto full = parse_reference(trimmed)) {
            const std::string formatted = full->format();
            if (auto exact = db.lookup_scripture(active_abbrev, *full)) {
                ScriptureSuggestion s;
                s.kind = SuggestionKind::Reference;
                s.book_num = full->book_num;
                s.chapter = full->chapter;
                s.verse_start = full->verse_start;
                s.verse_end = full->verse_end;
                s.chapter_count = pr->chapter_count;
                s.score = 1000;
                s.cached_in_active = true;
                s.bible_abbrev = exact->bible_abbrev;
                s.completion = formatted;
                s.display_ref = formatted;
                s.match_hint = "Exact Ref · " + exact->bible_abbrev;
                s.snippet = exact->combined_text;
                if (full->verse_start > 0 && full->verse_start == full->verse_end) {
                    push_verse(std::move(s));
                } else {
                    results.push_back(std::move(s));
                }
            } else {
                // Not cached in active translation yet — check BSB for preview text while keeping active completion!
                ScriptureSuggestion s;
                s.kind = SuggestionKind::Reference;
                s.book_num = full->book_num;
                s.chapter = full->chapter;
                s.verse_start = full->verse_start;
                s.verse_end = full->verse_end;
                s.chapter_count = pr->chapter_count;
                s.score = 985;
                s.cached_in_active = false;
                s.bible_abbrev = active_abbrev;
                s.completion = full->verse_start > 0 ? formatted : (formatted + ":");
                s.display_ref = formatted;
                if (auto bsb = db.lookup_scripture("BSB", *full)) {
                    s.match_hint = "Reference · Fetch " + active_abbrev;
                    s.snippet = bsb->combined_text;
                } else {
                    s.match_hint = full->verse_start > 0
                        ? ("Reference · Press Enter for " + active_abbrev)
                        : ("Chapter " + std::to_string(full->chapter) + " of " + std::to_string(pr->chapter_count));
                    s.snippet = full->verse_start > 0
                        ? ("Look up or fetch " + formatted + " in " + active_abbrev)
                        : ("Type verse number after colon (e.g. " + formatted + ":1) or press Enter");
                }
                if (full->verse_start > 0 && full->verse_start == full->verse_end) {
                    push_verse(std::move(s));
                } else {
                    results.push_back(std::move(s));
                }
            }
        }

        // 1b. Surface cached verses in that (book, chapter), filtered by verse prefix if typing "john 3:1"
        const auto chapter_verses = db.list_verses_for_book_chapter(active_abbrev, pr->book_num, pr->chapter, 24, true);
        for (const auto& h : chapter_verses) {
            const std::string vstr = std::to_string(h.verse);
            if (!pr->verse_prefix.empty() && vstr.rfind(pr->verse_prefix, 0) != 0) {
                continue;
            }
            int32_t sc = 920;
            if (!pr->verse_prefix.empty() && vstr == pr->verse_prefix) sc = 970;
            if (eq_ignore_case(h.bible_abbrev, active_abbrev)) sc += 25;
            push_verse(make_verse_suggestion(h, active_abbrev, sc, pr->has_colon ? "Verse Match" : "In Chapter"));
        }

        // Sort keeping exact top match first, then score desc, then verse asc
        std::stable_sort(results.begin(), results.end(), [](const ScriptureSuggestion& a, const ScriptureSuggestion& b) {
            if (a.score != b.score) return a.score > b.score;
            if (a.book_num != b.book_num) return a.book_num < b.book_num;
            if (a.chapter != b.chapter) return a.chapter < b.chapter;
            return a.verse_start < b.verse_start;
        });
        if (static_cast<int32_t>(results.size()) > max_suggestions) {
            results.resize(static_cast<size_t>(max_suggestions));
        }
        return results;
    }

    // -------------------------------------------------------------------------
    // Case 2: Tokenize query for Book autocomplete, Mixed Book+Words, and Fuzzy Text search
    // -------------------------------------------------------------------------
    const std::vector<std::string> tokens = tokenize_query(trimmed);
    if (tokens.empty()) return results;

    // 2a. Check if the ENTIRE query matches Bible book name(s) ("john", "jonh", "1 cor", "song of", "phlp", "ps")
    const bool has_any_number_after_first = [&]() {
        for (size_t i = 1; i < tokens.size(); ++i) {
            if (is_all_digits(tokens[i])) return true;
        }
        return false;
    }();

    std::vector<BookMatch> whole_book_matches;
    if (!has_any_number_after_first && tokens.size() <= 3) {
        whole_book_matches = fuzzy_match_books(trimmed, 4);
    }

    // Emit Book autocomplete chips when the whole query matches book(s) strongly
    // Guard: don't emit noisy book pills if user typed a normal non-book word with weak score
    if (!whole_book_matches.empty() && whole_book_matches.front().score >= 560) {
        for (const auto& bm : whole_book_matches) {
            if (bm.score < 540) continue;
            const int32_t cached_in_active = db.count_cached_verses_for_book(active_abbrev, bm.book_num);
            ScriptureSuggestion s;
            s.kind = SuggestionKind::Book;
            s.book_num = bm.book_num;
            s.chapter_count = bm.chapter_count;
            s.score = bm.score + (cached_in_active > 0 ? 15 : 0);
            s.cached_in_active = (cached_in_active > 0);
            s.bible_abbrev = active_abbrev;
            s.completion = bm.canonical_name + " ";
            s.display_ref = bm.canonical_name;
            s.match_hint = std::to_string(bm.chapter_count) + (bm.chapter_count == 1 ? " ch" : " ch") +
                (cached_in_active > 0 ? (" · " + std::to_string(cached_in_active) + " in " + active_abbrev) : "");
            s.snippet = "Tab to complete \"" + bm.canonical_name + " \" then type chapter:verse";
            results.push_back(std::move(s));
        }

        // Immediately surface cached verses from the top matched book(s) so typing "john" shows John 3:16-17 right away!
        const size_t books_to_preview = std::min<size_t>(whole_book_matches.size(), 2);
        for (size_t bi = 0; bi < books_to_preview; ++bi) {
            const auto& bm = whole_book_matches[bi];
            if (bi > 0 && bm.score < 780) break;
            const auto book_verses = db.list_verses_for_book_chapter(active_abbrev, bm.book_num, 0, 8, true);
            int32_t base_score = (bi == 0) ? 790 : 730;
            for (const auto& h : book_verses) {
                const bool in_active = eq_ignore_case(h.bible_abbrev, active_abbrev);
                push_verse(make_verse_suggestion(h, active_abbrev, base_score + (in_active ? 45 : 0), "In " + bm.canonical_name));
                base_score -= 3;
            }
        }
    }

    // -------------------------------------------------------------------------
    // Case 3: Mixed Book + Keywords / Chapter + Keywords ("john loved world", "psalm 23 shepherd", "corinthians patient", "philipians strength")
    // -------------------------------------------------------------------------
    std::vector<int32_t> scoped_books;
    int32_t scoped_chapter = 0;
    std::vector<std::string> keyword_tokens_for_scoped;

    if (tokens.size() >= 2) {
        // Try leading 2-token book ("1 cor", "1 john", "2 tim") then leading 1-token book ("john", "psalm", "corinthians")
        auto try_prefix_len = [&](size_t prefix_len) -> bool {
            if (tokens.size() <= prefix_len) return false;
            if (prefix_len == 1 && is_book_prefix_excluded_in_multiword(tokens[0])) return false;

            std::string cand = tokens[0];
            for (size_t i = 1; i < prefix_len; ++i) cand += " " + tokens[i];
            auto bms = fuzzy_match_books(cand, 3);
            if (bms.empty() || bms.front().score < 720) return false;

            // Collect top matching book (plus numbered siblings like "corinthians" -> 1 Cor & 2 Cor)
            scoped_books.clear();
            for (const auto& bm : bms) {
                if (bm.score >= 720) scoped_books.push_back(bm.book_num);
            }

            size_t rest_idx = prefix_len;
            scoped_chapter = 0;
            // Optional chapter number right after book name (e.g. "psalm 23 shepherd", "john 3 loved")
            if (rest_idx < tokens.size() && is_all_digits(tokens[rest_idx])) {
                int32_t ch = 0;
                if (parse_int_sv(tokens[rest_idx], ch) && ch <= book_chapter_count(scoped_books.front())) {
                    scoped_chapter = ch;
                    ++rest_idx;
                }
            }

            keyword_tokens_for_scoped.assign(tokens.begin() + static_cast<ptrdiff_t>(rest_idx), tokens.end());
            return !keyword_tokens_for_scoped.empty();
        };

        if (!try_prefix_len(2)) {
            (void)try_prefix_len(1);
        }
    }

    if (!scoped_books.empty() && !keyword_tokens_for_scoped.empty()) {
        std::string scoped_phrase;
        for (size_t i = 0; i < keyword_tokens_for_scoped.size(); ++i) {
            if (i > 0) scoped_phrase.push_back(' ');
            scoped_phrase += keyword_tokens_for_scoped[i];
        }
        const auto candidates = db.query_fuzzy_verse_candidates(
            active_abbrev, keyword_tokens_for_scoped, scoped_books, scoped_chapter, 120);
        const std::unordered_set<int32_t> book_set(scoped_books.begin(), scoped_books.end());
        for (const auto& h : candidates) {
            const bool in_book = (book_set.find(h.book_num) != book_set.end());
            const bool in_ch = in_book && (scoped_chapter > 0 && h.chapter == scoped_chapter);
            const int32_t sc = score_verse_fuzzy(
                h, keyword_tokens_for_scoped, scoped_phrase, active_abbrev, in_book, in_ch);
            if (sc >= 420) {
                push_verse(make_verse_suggestion(
                    h, active_abbrev, sc, in_book ? "Book + Words" : "Fuzzy Match"));
            }
        }
    }

    // -------------------------------------------------------------------------
    // Case 4: Global Fuzzy Verse Search across all tokens ("god so lovd wrld", "love is patint", "shepard", "trust heart")
    // -------------------------------------------------------------------------
    const std::string lower_phrase = to_lower_str(trimmed);
    const bool run_global_text = (trimmed.size() >= 3) && (tokens.size() >= 1);
    if (run_global_text) {
        std::vector<std::string> non_numeric_tokens;
        for (const auto& t : tokens) {
            if (!is_all_digits(t)) non_numeric_tokens.push_back(t);
        }
        if (!non_numeric_tokens.empty()) {
            const auto candidates = db.query_fuzzy_verse_candidates(
                active_abbrev, non_numeric_tokens, {}, 0, 140);
            for (const auto& h : candidates) {
                const int32_t sc = score_verse_fuzzy(
                    h, non_numeric_tokens, lower_phrase, active_abbrev, false, false);
                if (sc >= 390) {
                    push_verse(make_verse_suggestion(
                        h, active_abbrev, sc, non_numeric_tokens.size() > 1 ? "Fuzzy Phrase" : "Keyword"));
                }
            }
        }
    }

    // Sort: keep Book completions cleanly ranked alongside top Verses (books first if strong book prefix, else by score)
    std::stable_sort(results.begin(), results.end(), [](const ScriptureSuggestion& a, const ScriptureSuggestion& b) {
        if (a.score != b.score) return a.score > b.score;
        if (a.kind != b.kind) return static_cast<int32_t>(a.kind) < static_cast<int32_t>(b.kind);
        if (a.book_num != b.book_num) return a.book_num < b.book_num;
        if (a.chapter != b.chapter) return a.chapter < b.chapter;
        return a.verse_start < b.verse_start;
    });

    if (static_cast<int32_t>(results.size()) > max_suggestions) {
        results.resize(static_cast<size_t>(max_suggestions));
    }
    return results;
}

} // namespace prezent::scripture
