#pragma once

#include <filesystem>
#include "db/database.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace prezent::importers {

struct ParsedEcosystemItem {
    std::string title;
    std::string author;
    std::string copyright;
    std::string ccli_number;
    std::string source_origin;
    std::vector<db::SlideInput> slides;
};

struct FormatImportReport {
    bool ok = false;
    int32_t items_imported = 0;
    int32_t slides_imported = 0;
    std::string format_detected;
    std::string first_item_id;
    std::string message;
};

// Direct pure parsers (fuzz-safe, zero external deps)
std::optional<ParsedEcosystemItem> parse_openlyrics_xml(std::string_view xml, std::string_view fallback_title = "");
std::optional<ParsedEcosystemItem> parse_chordpro(std::string_view text, std::string_view fallback_title = "");
std::optional<ParsedEcosystemItem> parse_songselect(std::string_view text, std::string_view fallback_title = "");
std::optional<ParsedEcosystemItem> parse_freeshow_json(std::string_view json, std::string_view fallback_title = "");

struct UnpackedPptxPresentation {
    bool ok = false;
    std::string title;
    std::string author;
    std::vector<db::SlideInput> slides;
    int extracted_media_count = 0;
    int notes_slides_count = 0;
    bool truncated = false;  // some slides/text/media were dropped by the limits below
    std::string error;
};

// Limits for one untrusted .pptx (a few KB of ZIP can otherwise inflate to gigabytes of slide text).
inline constexpr size_t kPptxMaxSlides = 2000;
inline constexpr uint64_t kPptxMaxXmlPartBytes = 16ULL * 1024ULL * 1024ULL;     // one XML part, inflated
inline constexpr uint64_t kPptxMaxTotalXmlBytes = 256ULL * 1024ULL * 1024ULL;   // all XML parts read, inflated
inline constexpr size_t kPptxMaxSlideTextBytes = 64 * 1024;                     // text, and notes, per slide
inline constexpr uint64_t kPptxMaxTotalMediaBytes = 32ULL * 1024ULL * 1024ULL * 1024ULL;
inline constexpr char kPptxMediaDirName[] = "prezent_pptx_media";               // under the media cache root

// Lock-free two-phase PowerPoint helpers (streams multi-GB embedded media outside ShowEngine mutex!)
bool is_pptx_zip_file(const std::string& file_path);
// Graphics are extracted under `cache_root` (empty = media_cache_root()). `max_total_xml_bytes`
// is lowered by tests only.
UnpackedPptxPresentation unpack_pptx_presentation(const std::string& pptx_path,
                                                  const std::filesystem::path& cache_root = {},
                                                  uint64_t max_total_xml_bytes = kPptxMaxTotalXmlBytes);
FormatImportReport commit_unpacked_pptx(db::ImportSink& db, const UnpackedPptxPresentation& unpacked);

// Auto-detects & imports OpenLyrics (.xml), ChordPro (.cho/.chopro/.crd/.pro), SongSelect (.usr/.txt),
// FreeShow (.show/.json), ProPresenter 6 (.pro6) / 7 (.pro, told apart from ChordPro by content),
// OpenLP (songs.sqlite read-only), and PowerPoint (.pptx).
FormatImportReport import_ecosystem_format_file(db::ImportSink& db, const std::string& file_path);

// Root directory under which extracted presentation media (PPTX slide graphics, ...) is cached
// when unpack_pptx_presentation is given no cache_root.
// Defaults to the system temp directory; the engine points it at durable storage next to the
// database at start-up so imported graphics do not vanish when the OS purges temp files.
void set_media_cache_root(const std::filesystem::path& root);
std::filesystem::path media_cache_root();

// Bounds the PPTX graphics cache: deletes every extracted file under `cache_root` that none of
// `referenced_paths` points at (compared on "<archive id>/<file name>", so a library that was
// moved still matches). Returns the number of files removed.
int prune_pptx_media_cache(const std::filesystem::path& cache_root, const std::vector<std::string>& referenced_paths);

} // namespace prezent::importers
