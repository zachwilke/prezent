#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace prezent::music {

// Parses a musical pitch class ("C", "C#", "Db", ..., "B") into 0..11, or -1 if invalid.
int parse_note_semitone(std::string_view note, size_t* consumed_len = nullptr);

// Formats a pitch class (0..11) using flats (Eb, Bb, Ab, Db, Gb) or sharps (C#, D#, F#, G#, A#).
std::string format_note_name(int semitone, bool prefer_flats);

// Returns true if the musical key conventionally uses flats (F, Bb, Eb, Ab, Db, Gb, Dm, Gm, Cm, Fm).
bool key_prefers_flats(std::string_view key_name);

// Detects the most likely key from the first valid [Chord] token in a ChordPro string (default "C").
std::string detect_chordpro_key(std::string_view chordpro);

// Transposes every [Chord] token inside `chordpro` by `semitones` (-12..+12).
// If `nashville_mode` is true, renders chords relative to `song_key` (transposed by `semitones`)
// using the Nashville Number System (e.g. [1], [4/6], [6m7], [5sus4]).
std::string transpose_chordpro(
    std::string_view chordpro,
    int32_t semitones,
    bool nashville_mode,
    std::string_view song_key = "");

} // namespace prezent::music
