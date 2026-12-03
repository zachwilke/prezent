#include "music/chord_transposer.hpp"

#include <algorithm>
#include <cctype>

namespace prezent::music {

namespace {

int mod12(int v) {
    int r = v % 12;
    return r < 0 ? r + 12 : r;
}

std::string nashville_degree(int interval) {
    static constexpr const char* kDegrees[12] = {
        "1", "b2", "2", "b3", "3", "4", "#4", "5", "b6", "6", "b7", "7"
    };
    return kDegrees[mod12(interval)];
}

bool is_chord_suffix_char(char c) {
    const unsigned char u = static_cast<unsigned char>(c);
    return std::isalnum(u) ||
           c == '#' || c == 'b' || c == '+' || c == '-' || c == '(' || c == ')' || c == '^' || u >= 0x80;
}

// Parses a chord token such as "G", "C#m7", "Dsus4/F#", "BbMaj7/D"
// Returns false if it doesn't look like a chord (e.g. "[Verse 1]").
bool transform_single_chord(
    std::string_view token,
    int semitones,
    bool prefer_flats,
    bool nashville_mode,
    int key_root,
    std::string& out) {
    if (token.empty() || token.size() > 24) return false;

    // Handle slash chord (root_part / bass_part)
    const size_t slash = token.find('/');
    const std::string_view main_part = (slash == std::string_view::npos) ? token : token.substr(0, slash);
    const std::string_view bass_part = (slash == std::string_view::npos) ? std::string_view{} : token.substr(slash + 1);

    size_t root_len = 0;
    const int root = parse_note_semitone(main_part, &root_len);
    if (root < 0) return false;

    const std::string_view quality = main_part.substr(root_len);
    for (char c : quality) {
        if (!is_chord_suffix_char(c)) return false;
    }

    // Reject common non-chord words starting with A-G (e.g. "Bridge", "Chorus", "End", "All", "Echo")
    if (quality.size() >= 3) {
        std::string ql(quality);
        std::transform(ql.begin(), ql.end(), ql.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (ql == "ridge" || ql == "horus" || ql == "nd" || ql == "ll" || ql == "cho" || ql == "ag" || ql == "utro") {
            return false;
        }
    }

    int bass = -1;
    if (!bass_part.empty()) {
        size_t bass_len = 0;
        bass = parse_note_semitone(bass_part, &bass_len);
        if (bass < 0 || bass_len != bass_part.size()) return false;
    }

    const int new_root = mod12(root + semitones);
    if (nashville_mode) {
        const int target_key = mod12(key_root + semitones);
        out = nashville_degree(new_root - target_key);
        out.append(quality);
        if (bass >= 0) {
            const int new_bass = mod12(bass + semitones);
            out.push_back('/');
            out.append(nashville_degree(new_bass - target_key));
        }
        return true;
    }

    out = format_note_name(new_root, prefer_flats);
    out.append(quality);
    if (bass >= 0) {
        const int new_bass = mod12(bass + semitones);
        out.push_back('/');
        out.append(format_note_name(new_bass, prefer_flats));
    }
    return true;
}

} // namespace

int parse_note_semitone(std::string_view note, size_t* consumed_len) {
    if (note.empty()) return -1;
    int base = -1;
    switch (note[0]) {
        case 'C': base = 0; break;
        case 'D': base = 2; break;
        case 'E': base = 4; break;
        case 'F': base = 5; break;
        case 'G': base = 7; break;
        case 'A': base = 9; break;
        case 'B': base = 11; break;
        default: return -1;
    }
    size_t len = 1;
    if (note.size() >= 2) {
        if (note[1] == '#') {
            base = mod12(base + 1);
            len = 2;
        } else if (note[1] == 'b') {
            base = mod12(base - 1);
            len = 2;
        }
    }
    if (consumed_len) *consumed_len = len;
    return base;
}

std::string format_note_name(int semitone, bool prefer_flats) {
    static constexpr const char* kSharps[12] = {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
    };
    static constexpr const char* kFlats[12] = {
        "C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B"
    };
    const int idx = mod12(semitone);
    return prefer_flats ? kFlats[idx] : kSharps[idx];
}

bool key_prefers_flats(std::string_view key_name) {
    if (key_name.empty()) return false;
    if (key_name.find('b') != std::string_view::npos) return true;
    size_t len = 0;
    const int root = parse_note_semitone(key_name, &len);
    const bool minor = (len < key_name.size() && key_name[len] == 'm');
    if (minor) {
        return root == 2 || root == 7 || root == 0 || root == 5 || root == 10 || root == 3;
    }
    return root == 5 || root == 10 || root == 3 || root == 8 || root == 1 || root == 6;
}

std::string detect_chordpro_key(std::string_view chordpro) {
    size_t pos = 0;
    while (pos < chordpro.size()) {
        const size_t open = chordpro.find('[', pos);
        if (open == std::string_view::npos) break;
        const size_t close = chordpro.find(']', open + 1);
        if (close == std::string_view::npos) break;
        const std::string_view token = chordpro.substr(open + 1, close - open - 1);
        std::string dummy;
        if (transform_single_chord(token, 0, false, false, 0, dummy)) {
            size_t len = 0;
            const int root = parse_note_semitone(token, &len);
            if (root >= 0) {
                return std::string(token.substr(0, len));
            }
        }
        pos = close + 1;
    }
    return "C";
}

std::string transpose_chordpro(
    std::string_view chordpro,
    int32_t semitones,
    bool nashville_mode,
    std::string_view song_key) {
    const std::string resolved_key = song_key.empty() ? detect_chordpro_key(chordpro) : std::string(song_key);
    size_t klen = 0;
    int key_root = parse_note_semitone(resolved_key, &klen);
    if (key_root < 0) key_root = 0;
    const int target_key_semi = mod12(key_root + semitones);
    const bool prefer_flats =
        (target_key_semi == 5 || target_key_semi == 10 || target_key_semi == 3 ||
         target_key_semi == 8 || target_key_semi == 1) ||
        (semitones == 0 && key_prefers_flats(resolved_key));

    std::string result;
    result.reserve(chordpro.size() + 32);
    size_t pos = 0;
    while (pos < chordpro.size()) {
        const size_t open = chordpro.find('[', pos);
        if (open == std::string_view::npos) {
            result.append(chordpro.substr(pos));
            break;
        }
        result.append(chordpro.substr(pos, open - pos));
        const size_t close = chordpro.find(']', open + 1);
        if (close == std::string_view::npos) {
            result.append(chordpro.substr(open));
            break;
        }
        const std::string_view token = chordpro.substr(open + 1, close - open - 1);
        std::string transformed;
        if (transform_single_chord(token, semitones, prefer_flats, nashville_mode, key_root, transformed)) {
            result.push_back('[');
            result.append(transformed);
            result.push_back(']');
        } else {
            result.append(chordpro.substr(open, close - open + 1));
        }
        pos = close + 1;
    }
    return result;
}

} // namespace prezent::music
