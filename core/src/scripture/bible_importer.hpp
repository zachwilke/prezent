#pragma once

#include "db/database.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace prezent::scripture {

struct ImportedVerse {
    int32_t book_num = 0;   // 1..66
    int32_t chapter = 0;
    int32_t verse = 0;
    std::string text;
};

struct ImportedBible {
    std::string abbreviation;
    std::string name;
    std::string language = "en";
    std::string license = "User Imported";
    std::string copyright_notice;
    std::vector<ImportedVerse> verses;
};

struct BibleImportReport {
    bool ok = false;
    std::string format_detected; // "usfm" | "osis" | "zefania"
    std::string abbreviation;
    int32_t verses_imported = 0;
    std::string error_message;
};

// Zero-dependency hardened parsers for open Scripture interchange standards:
// - USFM (Unified Standard Format Markers: \id, \c, \v)
// - OSIS XML (<div type="book" osisID="..."> <verse osisID="Gen.1.1"> or sID/eID milestones)
// - Zefania XML (<BIBLEBOOK bnumber="1"> <CHAPTER cnumber="1"> <VERS vnumber="1">)
ImportedBible parse_usfm_text(std::string_view content, std::string_view abbrev_hint, std::string_view name_hint);
ImportedBible parse_osis_xml(std::string_view xml, std::string_view abbrev_hint, std::string_view name_hint);
ImportedBible parse_zefania_xml(std::string_view xml, std::string_view abbrev_hint, std::string_view name_hint);

// Auto-detects file/directory format and imports transactionally into SQLite + FTS5.
BibleImportReport import_bible_from_path(
    db::ImportSink& db,
    const std::string& path,
    std::string_view abbrev_override = {},
    std::string_view name_override = {});

// Resolve USFM 3-letter book codes ("GEN", "1CO", "JHN", "PSA", "REV") or OSIS IDs ("Gen", "1Cor", "John") -> 1..66
int32_t book_number_from_code(std::string_view code);

} // namespace prezent::scripture
