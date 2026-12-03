// Regression tests for the importer / parser hardening pass: every input here is generated in the
// test, is hostile or damaged in one specific way, and used to crash, hang, exhaust memory or
// destroy existing media. Time bounds are deliberately loose (the old quadratic code needed tens
// of seconds to minutes for the same inputs).
#include "bundle/mini_zip.hpp"
#include "bundle/pztpkg.hpp"
#include "db/database.hpp"
#include "ecosystem/byok_bible.hpp"
#include "ecosystem/pco_sync.hpp"
#include "ecosystem/song_providers.hpp"
#include "ecosystem/web_lyric_extractor.hpp"
#include "hap_decoder.hpp"
#include "importers/common/path_utf8.hpp"
#include "importers/common/rtf_parser.hpp"
#include "importers/common/untrusted_sqlite.hpp"
#include "importers/common/utf8_sanitize.hpp"
#include "importers/formats/ecosystem_importers.hpp"
#include "importers/propresenter/propresenter_importer.hpp"
#include "prezent/prezent_c.h"
#include "scripture/bible_importer.hpp"
#include "test_support.hpp"

#include <sqlite3.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace prezent;
using Bytes = std::vector<uint8_t>;

namespace {

fs::path g_work;

// ---- small helpers ------------------------------------------------------------------------

std::string repeat(std::string_view s, size_t n) {
    std::string out;
    out.reserve(s.size() * n);
    for (size_t i = 0; i < n; ++i) out += s;
    return out;
}

Bytes bytes_of(std::string_view s) { return Bytes(s.begin(), s.end()); }

std::string slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

std::string spit(const fs::path& p, std::string_view data) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary).write(data.data(), static_cast<std::streamsize>(data.size()));
    return importers::path_to_utf8(p);
}

std::string spit(const fs::path& p, const Bytes& data) {
    return spit(p, std::string_view(reinterpret_cast<const char*>(data.data()), data.size()));
}

bool valid_utf8(std::string_view s) {
    for (size_t i = 0; i < s.size();) {
        const size_t n = importers::utf8_sequence_length(s, i);
        if (n == 0) return false;
        i += n;
    }
    return true;
}

size_t count_files(const fs::path& dir) {
    size_t n = 0;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec)) ++n;
    }
    return n;
}

// Runs fn and fails the test if it took longer than `limit_s`.
template <class Fn>
void expect_fast(const char* what, double limit_s, Fn&& fn) {
    // ThreadSanitizer slows these parsers ~10x; the quadratic code these limits guard against
    // was 100x+ slower, so a wider limit there still catches a regression.
#if defined(__has_feature)
#if __has_feature(thread_sanitizer)
    limit_s *= 6.0;
#endif
#endif
    const auto t0 = std::chrono::steady_clock::now();
    fn();
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (s > limit_s) {
        std::cerr << "[FAIL] " << what << " took " << s << " s (limit " << limit_s << " s)\n";
        ++prezent_test::g_failures;
    }
}

void open_db(db::Database& db) {
    EXPECT_TRUE(db.open(":memory:"));
    db.seed_demo_data();
}

// ---- hand-built ZIP archives --------------------------------------------------------------

void le16(Bytes& b, uint16_t v) { b.push_back(v & 0xFF); b.push_back(static_cast<uint8_t>(v >> 8)); }
void le32(Bytes& b, uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i))); }
void le64(Bytes& b, uint64_t v) { for (int i = 0; i < 8; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i))); }

struct ZipRec {
    std::string name;
    uint16_t method = 0;       // 0 = Store, 8 = Deflate
    Bytes data;                // bytes as stored in the archive
    uint32_t declared_size = 0;
    uint32_t crc = 0;
    int alias_of = -1;         // >= 0: no local record of its own, points at that record's
};

ZipRec stored_rec(std::string name, std::string_view content) {
    ZipRec r;
    r.name = std::move(name);
    r.data = bytes_of(content);
    r.declared_size = static_cast<uint32_t>(content.size());
    r.crc = bundle::crc32(r.data);
    return r;
}

// A valid raw-deflate stream made of stored blocks (no compressor needed to build hostile entries).
Bytes deflate_stored_blocks(std::string_view raw) {
    Bytes out;
    size_t pos = 0;
    do {
        const size_t n = std::min<size_t>(65535, raw.size() - pos);
        out.push_back(pos + n == raw.size() ? 1 : 0);
        le16(out, static_cast<uint16_t>(n));
        le16(out, static_cast<uint16_t>(~n));
        out.insert(out.end(), raw.begin() + static_cast<ptrdiff_t>(pos), raw.begin() + static_cast<ptrdiff_t>(pos + n));
        pos += n;
    } while (pos < raw.size());
    return out;
}

Bytes build_zip(const std::vector<ZipRec>& recs) {
    Bytes blob;
    std::vector<uint32_t> offsets;
    for (const ZipRec& r : recs) {
        if (r.alias_of >= 0) {
            offsets.push_back(offsets[static_cast<size_t>(r.alias_of)]);
            continue;
        }
        offsets.push_back(static_cast<uint32_t>(blob.size()));
        le32(blob, 0x04034B50); le16(blob, 20); le16(blob, 0); le16(blob, r.method); le16(blob, 0); le16(blob, 0);
        le32(blob, r.crc); le32(blob, static_cast<uint32_t>(r.data.size())); le32(blob, r.declared_size);
        le16(blob, static_cast<uint16_t>(r.name.size())); le16(blob, 0);
        blob.insert(blob.end(), r.name.begin(), r.name.end());
        blob.insert(blob.end(), r.data.begin(), r.data.end());
    }
    const uint32_t cd_off = static_cast<uint32_t>(blob.size());
    for (size_t i = 0; i < recs.size(); ++i) {
        const ZipRec& r = recs[i];
        const ZipRec& body = r.alias_of >= 0 ? recs[static_cast<size_t>(r.alias_of)] : r;
        le32(blob, 0x02014B50); le16(blob, 20); le16(blob, 20); le16(blob, 0); le16(blob, r.method); le16(blob, 0); le16(blob, 0);
        le32(blob, r.crc); le32(blob, static_cast<uint32_t>(body.data.size())); le32(blob, r.declared_size);
        le16(blob, static_cast<uint16_t>(r.name.size())); le16(blob, 0); le16(blob, 0); le16(blob, 0); le16(blob, 0); le32(blob, 0);
        le32(blob, offsets[i]);
        blob.insert(blob.end(), r.name.begin(), r.name.end());
    }
    const uint32_t cd_size = static_cast<uint32_t>(blob.size()) - cd_off;
    le32(blob, 0x06054B50); le16(blob, 0); le16(blob, 0);
    le16(blob, static_cast<uint16_t>(recs.size())); le16(blob, static_cast<uint16_t>(recs.size()));
    le32(blob, cd_size); le32(blob, cd_off); le16(blob, 0);
    return blob;
}

const char* const kManifestOneSlide =
    R"({"format":"prezent.pztpkg","version":"1.0","items":[{"title":"Song","slides":[{"plain_text":"x","media_rel":"media/bg.png"}]}]})";

// ---- 1. archive amplification ---------------------------------------------------------------

void test_zip_aliased_records_rejected() {
    // The "better zip bomb": many central records that all point at one local entry.
    std::vector<ZipRec> recs = {stored_rec("manifest.json", kManifestOneSlide), stored_rec("media/0.bin", std::string(4096, 'z'))};
    for (int i = 1; i < 50; ++i) {
        ZipRec alias = recs[1];
        alias.name = "media/" + std::to_string(i) + ".bin";
        alias.alias_of = 1;
        recs.push_back(alias);
    }
    const std::string path = spit(g_work / "alias.pztpkg", build_zip(recs));
    bundle::StreamingZipReader reader;
    EXPECT_TRUE(!reader.open(path));

    const fs::path media = g_work / "alias_media";
    const auto unpacked = bundle::unpack_pztpkg_archive(path, importers::path_to_utf8(media));
    EXPECT_TRUE(!unpacked.ok);
    EXPECT_EQ(count_files(media), size_t{0});
}

void test_zip_duplicate_names_collapse() {
    // Old Prezent exports could hold two entries with one name; such bundles must still open, and
    // the name must resolve to exactly one entry.
    const Bytes zip = build_zip({stored_rec("media/bg.png", "FIRST"), stored_rec("media/bg.png", "SECOND")});
    const std::string path = spit(g_work / "dup.zip", zip);
    bundle::StreamingZipReader reader;
    EXPECT_TRUE(reader.open(path));
    EXPECT_EQ(reader.entries().size(), size_t{1});
    Bytes out;
    const auto* info = reader.find("media/bg.png");
    EXPECT_TRUE(info && reader.read_entry_memory(*info, out));
    EXPECT_TRUE(out == bytes_of("SECOND"));
}

void test_zip_declared_size_and_crc_enforced() {
    // Declares 16 bytes, but the deflate stream carries 1 MiB.
    const std::string big(1024 * 1024, 'A');
    ZipRec lie;
    lie.name = "media/bg.png";
    lie.method = 8;
    lie.data = deflate_stored_blocks(big);
    lie.declared_size = 16;
    lie.crc = bundle::crc32(bytes_of(big));
    ZipRec bad_crc = stored_rec("media/crc.bin", "payload");
    bad_crc.crc ^= 1;
    ZipRec good = stored_rec("media/ok.bin", "payload");
    const Bytes zip = build_zip({lie, bad_crc, good});
    const std::string path = spit(g_work / "lie.zip", zip);

    bundle::StreamingZipReader reader;
    EXPECT_TRUE(reader.open(path));
    Bytes out = bytes_of("stale");
    EXPECT_TRUE(!reader.read_entry_memory(*reader.find("media/bg.png"), out));
    EXPECT_TRUE(out.empty());
    EXPECT_TRUE(!reader.read_entry_memory(*reader.find("media/crc.bin"), out));
    EXPECT_TRUE(reader.read_entry_memory(*reader.find("media/ok.bin"), out) && out == bytes_of("payload"));

    // Extraction never touches the destination unless the entry validates.
    const fs::path dest = g_work / "lie_out" / "bg.png";
    const std::string dest_utf8 = spit(dest, "PREVIOUS GOOD FILE");
    EXPECT_TRUE(!reader.extract_entry_to_file(*reader.find("media/bg.png"), dest_utf8));
    EXPECT_EQ(slurp(dest), std::string("PREVIOUS GOOD FILE"));
    EXPECT_EQ(count_files(dest.parent_path()), size_t{1});  // no ".part" left behind
    EXPECT_TRUE(reader.extract_entry_to_file(*reader.find("media/ok.bin"), dest_utf8));
    EXPECT_EQ(slurp(dest), std::string("payload"));

    std::vector<bundle::ZipEntry> entries;
    EXPECT_TRUE(!bundle::read_zip_memory(zip, entries));
    // The in-memory reader checks the CRC too: a wrong CRC alone used to be accepted.
    EXPECT_TRUE(!bundle::read_zip_memory(build_zip({good, bad_crc}), entries));
    EXPECT_TRUE(bundle::read_zip_memory(build_zip({good}), entries) && entries.size() == 1);
}

void test_zip_too_many_entries() {
    // 65535 is all a classic end-of-central-directory can announce; the cap is checked on the
    // ZIP64 count, so build that record by hand: no entries, but a count over the limit.
    Bytes z;
    le32(z, 0x06064B50); le64(z, 44); le16(z, 45); le16(z, 45); le32(z, 0); le32(z, 0);
    le64(z, bundle::StreamingZipReader::kMaxEntries + 1); le64(z, bundle::StreamingZipReader::kMaxEntries + 1);
    le64(z, 0); le64(z, 0);                                   // central directory size, offset
    le32(z, 0x07064B50); le32(z, 0); le64(z, 0); le32(z, 1);  // ZIP64 locator -> record at offset 0
    le32(z, 0x06054B50); le16(z, 0); le16(z, 0); le16(z, 0xFFFF); le16(z, 0xFFFF); le32(z, 0xFFFFFFFF); le32(z, 0xFFFFFFFF); le16(z, 0);
    std::vector<bundle::ZipEntry> entries;
    EXPECT_TRUE(!bundle::read_zip_memory(z, entries));
    bundle::StreamingZipReader reader;
    EXPECT_TRUE(!reader.open(spit(g_work / "many.zip", z)));
}

std::string pptx_with(const std::string& name, const std::string& presentation_xml, const std::string& pres_rels,
                      const std::vector<std::pair<std::string, std::string>>& parts) {
    std::vector<ZipRec> recs = {stored_rec("ppt/presentation.xml", presentation_xml),
                                stored_rec("ppt/_rels/presentation.xml.rels", pres_rels)};
    for (const auto& [part_name, xml] : parts) recs.push_back(stored_rec(part_name, xml));
    return spit(g_work / name, build_zip(recs));
}

void test_pptx_repeated_slide_and_text_cap() {
    // One 300 KB slide listed 64 times: used to become 64 slides of 300 KB each (16 MB slides in
    // the wild: >1 GB of text from a 17 KB file).
    const std::string slide = "<p:sld><a:p><a:r><a:t>" + repeat("\xC3\xA9", 150000) + "</a:t></a:r></a:p></p:sld>";
    const std::string pres = "<p:presentation><p:sldIdLst>" + repeat("<p:sldId id=\"256\" r:id=\"rId2\"/>", 64) + "</p:sldIdLst></p:presentation>";
    const std::string rels = R"(<Relationships><Relationship Id="rId2" Type="http://x/slide" Target="slides/slide1.xml"/></Relationships>)";
    const auto unpacked = importers::unpack_pptx_presentation(pptx_with("repeat.pptx", pres, rels, {{"ppt/slides/slide1.xml", slide}}));
    EXPECT_TRUE(unpacked.ok);
    EXPECT_EQ(unpacked.slides.size(), size_t{1});
    EXPECT_TRUE(unpacked.truncated);
    if (!unpacked.slides.empty()) {
        EXPECT_TRUE(unpacked.slides[0].plain_text.size() <= importers::kPptxMaxSlideTextBytes);
        EXPECT_TRUE(unpacked.slides[0].plain_text.size() > importers::kPptxMaxSlideTextBytes - 4);
        EXPECT_TRUE(valid_utf8(unpacked.slides[0].plain_text));  // cut on a character boundary
    }
    db::Database db;
    open_db(db);
    const auto rep = importers::commit_unpacked_pptx(db, unpacked);
    EXPECT_TRUE(rep.ok && rep.message.find("skipped") != std::string::npos);
}

void test_pptx_total_xml_budget() {
    // Three 4 KB slides against a 6 KB budget for all XML of the archive (256 MiB in production).
    const std::string pres = R"(<p:presentation><p:sldIdLst><p:sldId id="256" r:id="rId1"/><p:sldId id="257" r:id="rId2"/><p:sldId id="258" r:id="rId3"/></p:sldIdLst></p:presentation>)";
    const std::string rels = R"(<Relationships><Relationship Id="rId1" Type="http://x/slide" Target="slides/slide1.xml"/>)"
                             R"(<Relationship Id="rId2" Type="http://x/slide" Target="slides/slide2.xml"/>)"
                             R"(<Relationship Id="rId3" Type="http://x/slide" Target="slides/slide3.xml"/></Relationships>)";
    const std::string slide = "<p:sld><a:p><a:r><a:t>" + std::string(4000, 'a') + "</a:t></a:r></a:p></p:sld>";
    const std::string path = pptx_with("budget.pptx", pres, rels,
        {{"ppt/slides/slide1.xml", slide}, {"ppt/slides/slide2.xml", slide}, {"ppt/slides/slide3.xml", slide}});

    const auto all = importers::unpack_pptx_presentation(path);
    EXPECT_TRUE(all.ok && !all.truncated);
    EXPECT_EQ(all.slides.size(), size_t{3});

    const auto capped = importers::unpack_pptx_presentation(path, {}, 6000);
    EXPECT_TRUE(capped.ok && capped.truncated);
    EXPECT_EQ(capped.slides.size(), size_t{1});
}

// ---- 2. read_zip_memory bounds --------------------------------------------------------------

void central_zip64(Bytes& b, uint64_t uncomp, uint64_t comp, uint64_t local_off) {
    le32(b, 0x02014B50); le16(b, 45); le16(b, 45); le16(b, 0); le16(b, 0); le16(b, 0); le16(b, 0); le32(b, 0);
    le32(b, 0xFFFFFFFF); le32(b, 0xFFFFFFFF); le16(b, 1); le16(b, 28); le16(b, 0); le16(b, 0); le16(b, 0); le32(b, 0);
    le32(b, 0xFFFFFFFF); b.push_back('a');
    le16(b, 0x0001); le16(b, 24); le64(b, uncomp); le64(b, comp); le64(b, local_off);
}

void test_read_zip_memory_offsets_near_2_64() {
    std::vector<bundle::ZipEntry> entries;
    {   // ZIP64 locator pointing 48 bytes before the buffer
        Bytes z;
        le32(z, 0x07064B50); le32(z, 0); le64(z, 0xFFFFFFFFFFFFFFD0ull); le32(z, 1);
        le32(z, 0x06054B50); le16(z, 0); le16(z, 0); le16(z, 0); le16(z, 0); le32(z, 0); le32(z, 0); le16(z, 0);
        (void)bundle::read_zip_memory(z, entries);  // must not read out of bounds (ASan/UBSan)
        EXPECT_TRUE(entries.empty());
    }
    const struct { uint64_t comp, local_off; } cases[] = {
        {2, 0xFFFFFFFFFFFFFFFFull},       // local header offset wraps
        {0xFFFFFFFFFFFFFFFFull - 30, 0},  // data offset + size wraps
        {0xFFFFFFFFFFFFFFFFull, 0},
    };
    for (const auto& c : cases) {
        Bytes z;
        le32(z, 0x04034B50); le16(z, 20); le16(z, 0); le16(z, 0); le16(z, 0); le16(z, 0); le32(z, 0); le32(z, 2); le32(z, 2);
        le16(z, 1); le16(z, 0); z.push_back('a'); z.push_back('h'); z.push_back('i');
        const uint32_t cd_off = static_cast<uint32_t>(z.size());
        central_zip64(z, 2, c.comp, c.local_off);
        const uint32_t cd_size = static_cast<uint32_t>(z.size()) - cd_off;
        le32(z, 0x06054B50); le16(z, 0); le16(z, 0); le16(z, 1); le16(z, 1); le32(z, cd_size); le32(z, cd_off); le16(z, 0);
        EXPECT_TRUE(!bundle::read_zip_memory(z, entries));
        EXPECT_TRUE(entries.empty());
    }
}

// ---- 3. bundle media data loss --------------------------------------------------------------

std::string make_bundle(const std::string& file, std::string_view media_bytes, bool damage) {
    std::vector<bundle::ZipEntry> es;
    es.push_back({"manifest.json", bytes_of(kManifestOneSlide)});
    es.push_back({"media/bg.png", bytes_of(media_bytes)});
    Bytes zip = bundle::write_zip_memory(es);
    if (damage) {  // central record says Deflate, but the bytes are not a deflate stream
        const std::string needle = "media/bg.png";
        const auto it = std::find_end(zip.begin(), zip.end(), needle.begin(), needle.end());
        zip[static_cast<size_t>(it - zip.begin()) - 46 + 10] = 8;
    }
    return spit(g_work / file, zip);
}

void test_bundle_export_keeps_same_named_media_apart() {
    const std::string a = spit(g_work / "A" / "bg.png", "IMAGE-A-RED");
    const std::string b = spit(g_work / "B" / "bg.png", "IMAGE-B-BLUE");
    db::Database db;
    open_db(db);
    const std::vector<db::SlideInput> slides = {{"Verse 1", "#4F46E5", "red", "", a}, {"Verse 2", "#4F46E5", "blue", "", b}};
    const auto id = db.import_song_item("Lib", "Collision Song", "", "", "", "test", slides);
    EXPECT_TRUE(id.has_value());
    if (!id) return;
    const std::string sched = db.get_default_schedule_id();
    db.add_item_to_schedule(sched, *id, -1);
    const std::string pkg = importers::path_to_utf8(g_work / "collision.pztpkg");
    EXPECT_TRUE(bundle::export_schedule_pztpkg(db, sched, pkg, true).ok);

    const auto unpacked = bundle::unpack_pztpkg_archive(pkg, importers::path_to_utf8(g_work / "collision_media"));
    EXPECT_TRUE(unpacked.ok);
    std::vector<std::string> contents;
    for (const auto& [rel, path] : unpacked.extracted_media) contents.push_back(slurp(importers::path_from_utf8(path)));
    std::sort(contents.begin(), contents.end());
    EXPECT_TRUE((contents == std::vector<std::string>{"IMAGE-A-RED", "IMAGE-B-BLUE"}));

    // ...and the slides of the re-imported song point at their own image again.
    db::Database db2;
    open_db(db2);
    EXPECT_TRUE(bundle::commit_unpacked_pztpkg(db2, "", unpacked).ok);
}

void test_bundle_import_never_overwrites_other_bundles() {
    const std::string shared = importers::path_to_utf8(g_work / "PrezentBundleMedia");
    const auto sunday = bundle::unpack_pztpkg_archive(make_bundle("sunday.pztpkg", "SUNDAY-SERVICE-BACKGROUND", false), shared);
    EXPECT_TRUE(sunday.ok && sunday.extracted_media.count("media/bg.png") == 1);
    if (sunday.extracted_media.count("media/bg.png") == 0) return;
    const fs::path sunday_bg = importers::path_from_utf8(sunday.extracted_media.at("media/bg.png"));

    const auto youth = bundle::unpack_pztpkg_archive(make_bundle("youth.pztpkg", "YOUTH-NIGHT-BACKGROUND", false), shared);
    EXPECT_TRUE(youth.ok && youth.media_files_count == 1);
    EXPECT_EQ(slurp(sunday_bg), std::string("SUNDAY-SERVICE-BACKGROUND"));

    // A damaged entry is reported, extracts nothing, and leaves no empty or partial file anywhere.
    const auto bad = bundle::unpack_pztpkg_archive(make_bundle("damaged.pztpkg", "XXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXX", true), shared);
    EXPECT_TRUE(bad.ok);
    EXPECT_EQ(bad.media_files_count, 0);
    EXPECT_EQ(bad.media_files_failed, 1);
    EXPECT_EQ(slurp(sunday_bg), std::string("SUNDAY-SERVICE-BACKGROUND"));
    EXPECT_EQ(count_files(g_work / "PrezentBundleMedia"), size_t{2});
    db::Database db;
    open_db(db);
    const auto rep = bundle::commit_unpacked_pztpkg(db, "", bad);
    EXPECT_TRUE(rep.ok && rep.message.find("damaged") != std::string::npos);

    // Re-importing the very same bundle reuses its directory instead of piling up copies.
    const auto again = bundle::unpack_pztpkg_archive(make_bundle("sunday.pztpkg", "SUNDAY-SERVICE-BACKGROUND", false), shared);
    EXPECT_TRUE(again.ok && again.extracted_media == sunday.extracted_media);
    EXPECT_EQ(count_files(g_work / "PrezentBundleMedia"), size_t{2});
}

void test_bundle_hostile_and_legacy_entry_names() {
    // A legacy bundle with a repeated media name still imports; hostile names stay inside the
    // bundle's own directory under portable file names.
    const std::vector<ZipRec> recs = {
        stored_rec("manifest.json", kManifestOneSlide),
        stored_rec("media/bg.png", "OLD-A"),
        stored_rec("media/bg.png", "OLD-B"),
        stored_rec("media/../../escape.txt", "E"),
        stored_rec("media/CON", "C"),
        stored_rec("media/a:b|c?.png", "P"),
        stored_rec("media/\xFF\xFE.png", "U"),
        stored_rec("media/", ""),
    };
    const fs::path media = g_work / "names_media";
    const auto unpacked = bundle::unpack_pztpkg_archive(spit(g_work / "names.pztpkg", build_zip(recs)), importers::path_to_utf8(media));
    EXPECT_TRUE(unpacked.ok);
    EXPECT_EQ(unpacked.media_files_failed, 0);
    EXPECT_TRUE(unpacked.extracted_media.count("media/bg.png") == 1);
    EXPECT_TRUE(!fs::exists(g_work / "escape.txt") && !fs::exists(media / "escape.txt"));
    for (const auto& [rel, path] : unpacked.extracted_media) {
        const fs::path p = importers::path_from_utf8(path);
        EXPECT_TRUE(p.parent_path().parent_path() == media);  // <media>/<identity>/<file>
        const std::string file = importers::path_to_utf8(p.filename());
        EXPECT_TRUE(!file.empty() && valid_utf8(file) && file.find_first_of("<>:\"/\\|?*") == std::string::npos);
        EXPECT_TRUE(file != "CON");
    }
}

// ---- 4. quadratic scans ---------------------------------------------------------------------

void test_bible_parsers_are_linear() {
    expect_fast("zefania bare '&'", 2.0, [] {
        const std::string in = "<XMLBIBLE><BIBLEBOOK bnumber=\"1\"><CHAPTER cnumber=\"1\"><VERS vnumber=\"1\">" +
                               std::string(1000000, '&') + "</VERS></CHAPTER></BIBLEBOOK></XMLBIBLE>";
        EXPECT_EQ(scripture::parse_zefania_xml(in, "", "").verses.size(), size_t{1});
    });
    expect_fast("zefania unclosed <VERS>", 2.0, [] {
        const std::string in = "<XMLBIBLE><BIBLEBOOK bnumber=\"1\"><CHAPTER cnumber=\"1\">" + repeat("<VERS vnumber=\"1\">a</x>", 50000);
        EXPECT_TRUE(scripture::parse_zefania_xml(in, "", "").verses.empty());
    });
    expect_fast("usfm unterminated \\f", 2.0, [] {
        const std::string in = "\\id GEN\n\\c 1\n\\v 1 " + repeat("a \\f ", 200000) + "\n";
        EXPECT_EQ(scripture::parse_usfm_text(in, "", "").verses.size(), size_t{1});
    });
    expect_fast("osis unclosed <verse>", 2.0, [] {
        const std::string in = "<osis>" + repeat("<verse osisID=\"Gen.1.1\">In the beginning ", 50000);
        EXPECT_TRUE(scripture::parse_osis_xml(in, "", "").verses.empty());
    });
    // A whole Bible in milestone form with single-quoted attributes (well-formed XML): used to
    // find no verse at all, after ~50 s.
    expect_fast("osis single-quoted milestones", 3.0, [] {
        std::string in = "<osis><osisText osisIDWork='T'><div type='book' osisID='Gen'>";
        for (int i = 0; i < 31102; ++i) {
            const std::string id = "Gen." + std::to_string(1 + i / 100) + "." + std::to_string(1 + i % 100);
            in += "<verse osisID='" + id + "' sID='" + id + "'/>And God said, <note>n</note>let there be light " + std::to_string(i) + ".<verse eID='" + id + "'/>\n";
        }
        in += "</div></osisText></osis>";
        const auto bible = scripture::parse_osis_xml(in, "", "");
        EXPECT_EQ(bible.verses.size(), size_t{31102});
        if (bible.verses.size() == 31102) {
            EXPECT_EQ(bible.verses[0].text, std::string("And God said, nlet there be light 0."));
            EXPECT_EQ(bible.verses[31101].chapter, 312);
            EXPECT_EQ(bible.verses[31101].verse, 2);
        }
    });
    {   // Milestones without eID tags end at the next verse start / end of document.
        const auto bible = scripture::parse_osis_xml(
            "<osis><verse osisID=\"John.3.16\" sID=\"John.3.16\"/>For God so loved<verse osisID=\"John.3.17\" sID=\"John.3.17\"/>For God sent</osis>", "", "");
        EXPECT_EQ(bible.verses.size(), size_t{2});
        if (bible.verses.size() == 2) {
            EXPECT_EQ(bible.verses[0].text, std::string("For God so loved"));
            EXPECT_EQ(bible.verses[1].text, std::string("For God sent"));
        }
    }
}

void test_song_parsers_are_linear() {
    expect_fast("pro6 unclosed RTFData", 2.0, [] {
        const std::string in = "<RVPresentationDocument>" + repeat("<NSString rvXMLIvarName=\"RTFData\">", 40000);
        EXPECT_TRUE(importers::parse_pro6_xml(in, "t").slides.empty());
    });
    expect_fast("openlyrics unterminated CDATA", 2.0, [] {
        const std::string in = "<song><lyrics><verse name=\"v1\"><lines>" + repeat("<![CDATA[", 100000) + "</lines></verse></lyrics></song>";
        (void)importers::parse_openlyrics_xml(in);
    });
    expect_fast("songselect /n run", 2.0, [] {
        const std::string in = "[File]\nTitle=T\nFields=Verse 1\nWords=" + repeat("a/n", 300000) + "\n";
        const auto item = importers::parse_songselect(in);
        EXPECT_TRUE(item && item->slides.size() == 1 && item->slides[0].plain_text.size() == 600000 - 1);
    });
    expect_fast("freeshow keys without values", 2.0, [] {
        const std::string in = "{\"slides\":{" + repeat("\"name\" ", 100000) + repeat("\"group\" ", 100000) + ": 5}}";
        (void)importers::parse_freeshow_json(in);
    });
}

void test_pptx_notes_field_scan_is_linear() {
    // One long notes paragraph: every text run used to rfind() back to the start of the paragraph
    // looking for an enclosing slide-number field (26 s for this input).
    const std::string notes = "<p:notes><a:p><a:fld type=\"slidenum\"><a:t>7</a:t></a:fld>" + repeat("<a:r><a:t>x</a:t></a:r>", 60000) +
                              "<a:fld type=\"slidenum\"><a:t>8</a:t></a:fld></a:p></p:notes>";
    const std::string pres = R"(<p:presentation><p:sldIdLst><p:sldId id="256" r:id="rId2"/></p:sldIdLst></p:presentation>)";
    const std::string rels = R"(<Relationships><Relationship Id="rId2" Type="http://x/slide" Target="slides/slide1.xml"/></Relationships>)";
    const std::string path = pptx_with("notes.pptx", pres, rels, {
        {"ppt/slides/slide1.xml", "<p:sld><a:p><a:r><a:t>Hello</a:t></a:r></a:p></p:sld>"},
        {"ppt/slides/_rels/slide1.xml.rels", R"(<Relationships><Relationship Id="rId1" Type="http://x/notesSlide" Target="../notesSlides/notesSlide1.xml"/></Relationships>)"},
        {"ppt/notesSlides/notesSlide1.xml", notes},
    });
    expect_fast("pptx notes <a:fld> scan", 3.0, [&] {
        const auto unpacked = importers::unpack_pptx_presentation(path);
        EXPECT_TRUE(unpacked.ok && unpacked.slides.size() == 1);
        if (unpacked.slides.size() == 1) {
            EXPECT_EQ(unpacked.slides[0].plain_text, std::string("Hello"));
            EXPECT_EQ(unpacked.slides[0].notes, std::string(60000, 'x'));  // slide numbers skipped, text kept
        }
    });
}

PrezentExtractedWebLyrics extract(const std::string& html, std::string* lyrics = nullptr) {
    return ecosystem::extract_lyrics_from_web_html("https://example.org/x", html, lyrics);
}

const char* const kLyricDiv =
    "<div class=\"lyrics\">Amazing grace how sweet the sound<br>That saved a wretch like me<br>"
    "I once was lost but now am found<br>Was blind but now I see<br>Twas grace that taught my heart to fear</div>";

void test_web_extractor_is_linear() {
    const auto nested = [](const char* open, const char* close, size_t levels) {
        return "<html><body>" + repeat(open, levels) + "Amazing grace how sweet the sound\n" + repeat(close, levels) + "</body></html>";
    };
    // (These three cost the same at any depth now: the per-strategy work budget bounds them.)
    expect_fast("nested <div class=lyrics>", 5.0, [&] { (void)extract(nested("<div class=\"lyrics\">", "</div>", 8000)); });
    expect_fast("nested <pre>", 5.0, [&] { (void)extract(nested("<pre>", "</pre>", 12000)); });
    expect_fast("nested <div>", 5.0, [&] { (void)extract(nested("<div>", "</div>", 12000)); });
    expect_fast("unclosed <pre> run", 3.0, [&] { (void)extract("<html><body>" + repeat("<pre>", 60000)); });
    expect_fast("unclosed <div x> run", 3.0, [&] { (void)extract("<html><body>" + repeat("<div class=\"lyrics\" ", 40000)); });
    expect_fast("bare '&' run", 3.0, [&] {
        std::string lyrics;
        const auto res = extract("<html><body>" + std::string(kLyricDiv) + "<p>" + std::string(800000, '&') + "</p></body></html>", &lyrics);
        EXPECT_TRUE(res.ok == 1 && lyrics.find("Amazing grace") != std::string::npos);
    });
    expect_fast("title suffix loop", 3.0, [&] {
        const auto res = extract("<html><head><title>Grace" + repeat(" lyrics", 100000) + "</title></head><body>" + kLyricDiv + "</body></html>");
        EXPECT_TRUE(res.ok == 1);
    });
    expect_fast("json-ld keys without values", 3.0, [&] {
        (void)extract("<html><body><script type=\"application/ld+json\">{" + repeat("\"name\" ", 150000) + ": 5}</script>" + kLyricDiv + "</body></html>");
    });
    expect_fast("unterminated chord brackets", 3.0, [] {
        (void)ecosystem::format_lyrics_text(std::string(400000, '['), PREZENT_LYRIC_FMT_STRIP_CHORDS, 0);
    });

    // The balanced-tag index still finds the same container the old per-tag scan did.
    std::string lyrics;
    const auto res = extract("<html><body><div class=\"nav\"><div class=\"x\">menu</div></div>" + std::string(kLyricDiv) +
                             "<div class=\"footer\">bye</div></body></html>", &lyrics);
    EXPECT_TRUE(res.ok == 1);
    EXPECT_EQ(std::string(res.extraction_method), std::string("Semantic Lyric Container"));
    EXPECT_TRUE(lyrics.rfind("Amazing grace how sweet the sound\nThat saved a wretch like me", 0) == 0);
    EXPECT_TRUE(lyrics.find("menu") == std::string::npos && lyrics.find("bye") == std::string::npos);

    // Oversized pages are refused outright.
    const auto big = extract(std::string(8 * 1024 * 1024 + 1, 'a'));
    EXPECT_TRUE(big.ok == 0 && std::string(big.message).find("too large") != std::string::npos);
}

void test_byok_is_linear_and_bounded() {
    db::Database db;
    open_db(db);
    expect_fast("nlt unclosed <h3", 2.0, [&] {
        EXPECT_TRUE(!ecosystem::ingest_byok_bible_json(db, "nlt", "NLT", repeat("<h3", 80000)).ok);
    });
    expect_fast("nlt verse-number spans", 3.0, [&] {
        const std::string body = "<h2 class=\"bk_ch_vs_header\">John 3:16-17, NLT</h2>" + repeat("<span class=\"vn\">16</span> For God so ", 30000);
        const auto rep = ecosystem::ingest_byok_bible_json(db, "nlt", "NLT", body);
        EXPECT_TRUE(!rep.ok && rep.error_message.find("too many verses") != std::string::npos);
    });
    // Normal responses still work.
    const auto ok = ecosystem::ingest_byok_bible_json(
        db, "nlt", "NLT", "<h2 class=\"bk_ch_vs_header\">John 3:16-17, NLT</h2><span class=\"vn\">16</span> For God so loved <span class=\"vn\">17</span> God sent his Son");
    EXPECT_TRUE(ok.ok);
    EXPECT_EQ(ok.verses_imported, 2);
    EXPECT_TRUE(!ecosystem::ingest_byok_bible_json(db, "esv", "ESV", std::string(8 * 1024 * 1024 + 1, ' ')).ok);
    EXPECT_TRUE(!ecosystem::ingest_scripture_paste(db, "ESV", "John 3:16", std::string(8 * 1024 * 1024 + 1, 'a')).ok);
    EXPECT_TRUE(!ecosystem::ingest_scripture_paste(db, "ESV", "John 3", repeat("[1] a ", 2500)).ok);
}

// ---- 5. untrusted SQLite --------------------------------------------------------------------

int nocase_stub(void*, int la, const void* a, int lb, const void* b) {
    const int c = sqlite3_strnicmp(static_cast<const char*>(a), static_cast<const char*>(b), la < lb ? la : lb);
    return c != 0 ? c : la - lb;
}

void make_sqlite(const fs::path& path, const char* sql) {
    fs::create_directories(path.parent_path());
    fs::remove(path);
    sqlite3* db = nullptr;
    EXPECT_EQ(sqlite3_open(importers::path_to_utf8(path).c_str(), &db), SQLITE_OK);
    sqlite3_create_collation(db, "UTF8_U_CI", SQLITE_UTF8, nullptr, nocase_stub);  // what EasyWorship itself registers
    char* err = nullptr;
    if (sqlite3_exec(db, sql, nullptr, nullptr, &err) != SQLITE_OK) {
        std::cerr << "[FAIL] test database setup: " << (err ? err : "?") << "\n";
        ++prezent_test::g_failures;
    }
    sqlite3_free(err);
    sqlite3_close(db);
}

const char* const kEndlessView =
    "WITH RECURSIVE c(x) AS (SELECT 1 UNION ALL SELECT x + 1 FROM c) ";

void test_openlp_sqlite_is_untrusted() {
    db::Database db;
    open_db(db);
    {   // "songs" is a view over an endless recursive query: used to spin inside sqlite3_step forever.
        const fs::path p = g_work / "openlp_view.sqlite";
        make_sqlite(p, (std::string("CREATE VIEW songs AS ") + kEndlessView +
                        "SELECT x AS id, 'T' AS title, '' AS lyrics, '' AS copyright, '' AS ccli_number FROM c;").c_str());
        expect_fast("openlp recursive view", 3.0, [&] {
            const auto rep = importers::import_ecosystem_format_file(db, importers::path_to_utf8(p));
            EXPECT_TRUE(!rep.ok);
            EXPECT_EQ(rep.format_detected, std::string("OpenLP"));
        });
    }
    {   // Real tables, but the optional authors join targets a hostile view: imported without it.
        const fs::path p = g_work / "openlp_authors_view.sqlite";
        make_sqlite(p, (std::string(
            "CREATE TABLE songs (id INTEGER PRIMARY KEY, title TEXT, lyrics TEXT, copyright TEXT, ccli_number TEXT);"
            "INSERT INTO songs VALUES (1, 'Grace', 'Amazing grace', 'PD', '22025');"
            "CREATE TABLE authors_songs (author_id INTEGER, song_id INTEGER);"
            "CREATE VIEW authors AS ") + kEndlessView + "SELECT x AS id, 'A' AS display_name FROM c;").c_str());
        expect_fast("openlp hostile authors view", 3.0, [&] {
            const auto rep = importers::import_ecosystem_format_file(db, importers::path_to_utf8(p));
            EXPECT_TRUE(rep.ok);
            EXPECT_EQ(rep.items_imported, 1);
        });
    }
    {   // A genuine OpenLP database imports as before, authors included.
        const fs::path p = g_work / "openlp_ok.sqlite";
        make_sqlite(p,
            "CREATE TABLE songs (id INTEGER PRIMARY KEY, title TEXT, lyrics TEXT, copyright TEXT, ccli_number TEXT);"
            "CREATE TABLE authors (id INTEGER PRIMARY KEY, display_name TEXT);"
            "CREATE TABLE authors_songs (author_id INTEGER, song_id INTEGER);"
            "INSERT INTO songs VALUES (1, 'Be Thou My Vision', '<song><lyrics><verse name=\"v1\"><lines>Be Thou my vision</lines></verse></lyrics></song>', 'PD', '30639');"
            "INSERT INTO songs VALUES (2, 'Bad' || x'ff' || 'Title', 'plain words', '', '');"
            "INSERT INTO authors VALUES (7, 'Dallan Forgaill');"
            "INSERT INTO authors_songs VALUES (7, 1);");
        const auto rep = importers::import_ecosystem_format_file(db, importers::path_to_utf8(p));
        EXPECT_TRUE(rep.ok);
        EXPECT_EQ(rep.items_imported, 2);
        const auto slides = db.list_item_slides(rep.first_item_id);
        EXPECT_TRUE(slides.size() == 1 && slides[0].plain_text == "Be Thou my vision");
    }
}

void test_easyworship_sqlite_is_untrusted() {
    {   // Real EasyWorship schema: columns carry a collation only EasyWorship registers.
        const fs::path root = g_work / "ew_ok";
        make_sqlite(root / "Databases" / "Data" / "Songs.db",
            "CREATE TABLE song (rowid INTEGER PRIMARY KEY, title TEXT COLLATE UTF8_U_CI, author TEXT COLLATE UTF8_U_CI,"
            " copyright TEXT, reference_number TEXT);"
            "INSERT INTO song VALUES (1, 'amazing Grace', 'John Newton', 'PD', '22025');"
            "INSERT INTO song VALUES (2, 'Be Thou My Vision', '', '', '');");
        make_sqlite(root / "Databases" / "Data" / "SongWords.db",
            "CREATE TABLE word (rowid INTEGER PRIMARY KEY, song_id INTEGER, words TEXT COLLATE UTF8_U_CI);"
            "INSERT INTO word VALUES (1, 1, '{\\rtf1\\ansi Amazing grace\\par how sweet the sound}');"
            "INSERT INTO word VALUES (2, 2, '{\\rtf1\\ansi Be Thou my vision}');");
        make_sqlite(root / "Databases" / "Data" / "Themes.db",
            "CREATE TABLE theme (rowid INTEGER PRIMARY KEY, title TEXT COLLATE UTF8_U_CI); INSERT INTO theme VALUES (1, 'Lower Third');");
        db::Database db;
        open_db(db);
        const auto scan = importers::scan_easyworship_workspace(importers::path_to_utf8(root));
        EXPECT_TRUE(scan.found);
        EXPECT_EQ(scan.song_or_presentation_count, 2);
        const auto rep = importers::import_easyworship_workspace(db, importers::path_to_utf8(root));
        EXPECT_TRUE(rep.ok);
        EXPECT_EQ(rep.items_imported, 2);   // used to fail: "Could not query 'song' table"
        EXPECT_EQ(rep.themes_imported, 1);
    }
    {   // Hostile: every table the importer reads is an endless view.
        const fs::path root = g_work / "ew_bad";
        make_sqlite(root / "Songs.db", (std::string("CREATE VIEW song AS ") + kEndlessView +
                                        "SELECT x AS rowid, 'T' AS title, '' AS author, '' AS copyright, '' AS reference_number FROM c;").c_str());
        make_sqlite(root / "SongWords.db", (std::string("CREATE VIEW word AS ") + kEndlessView + "SELECT x AS song_id, 'w' AS words FROM c;").c_str());
        make_sqlite(root / "Themes.db", (std::string("CREATE VIEW theme AS ") + kEndlessView + "SELECT 'T' || x AS title FROM c;").c_str());
        db::Database db;
        open_db(db);
        expect_fast("easyworship recursive views", 3.0, [&] {
            EXPECT_EQ(importers::scan_easyworship_workspace(importers::path_to_utf8(root)).song_or_presentation_count, 0);
            const auto rep = importers::import_easyworship_workspace(db, importers::path_to_utf8(root));
            EXPECT_TRUE(!rep.ok && rep.items_imported == 0 && rep.themes_imported == 0);
        });
    }
}

// ---- 6. online song search amplification ----------------------------------------------------

// A deck with one slide that shows `image_bytes`; different bytes give a different archive id.
std::string pptx_with_graphic(const std::string& name, const std::string& image_bytes) {
    const std::string pres = R"(<p:presentation><p:sldIdLst><p:sldId id="256" r:id="rId1"/></p:sldIdLst></p:presentation>)";
    const std::string rels = R"(<Relationships><Relationship Id="rId1" Type="http://x/slide" Target="slides/slide1.xml"/></Relationships>)";
    const std::string slide_rels = R"(<Relationships><Relationship Id="rId9" Type="http://x/image" Target="../media/image1.png"/></Relationships>)";
    return pptx_with(name, pres, rels, {{"ppt/slides/slide1.xml", "<p:sld><a:p><a:r><a:t>Welcome</a:t></a:r></a:p></p:sld>"},
                                         {"ppt/slides/_rels/slide1.xml.rels", slide_rels},
                                         {"ppt/media/image1.png", image_bytes}});
}

void test_pptx_media_cache_is_pruned() {
    const fs::path folder = g_work / "prune_library";
    fs::create_directories(folder);
    PrezentEngine* e = prezent_engine_create(importers::path_to_utf8(folder / "library.db").c_str());
    EXPECT_TRUE(e != nullptr);
    if (!e) return;
    const fs::path cache = folder / "Media" / importers::kPptxMediaDirName;

    auto import_deck = [&](const std::string& file, const std::string& image) {
        PrezentFormatImportResult res{};
        EXPECT_EQ(prezent_import_format_file(e, pptx_with_graphic(file, image).c_str(), &res), PREZENT_OK);
        EXPECT_TRUE(res.ok);
        return std::string(res.first_item_id);
    };
    auto graphic_of = [&](const std::string& item_id) {
        PrezentRenderSnapshot snap{};
        EXPECT_EQ(prezent_fire_slide_live(e, item_id.c_str(), 0), PREZENT_OK);
        EXPECT_EQ(prezent_get_render_snapshot(e, &snap), PREZENT_OK);
        return std::string(snap.active_media_path);
    };

    // There is no "delete item" in the API yet; a second connection stands in for it.
    auto drop_slides = [&](const std::string& item_id) {
        sqlite3* raw = nullptr;
        EXPECT_EQ(sqlite3_open(importers::path_to_utf8(folder / "library.db").c_str(), &raw), SQLITE_OK);
        sqlite3_busy_timeout(raw, 5000);
        const std::string sql = "DELETE FROM slides WHERE item_id = '" + item_id + "';";
        EXPECT_EQ(sqlite3_exec(raw, sql.c_str(), nullptr, nullptr, nullptr), SQLITE_OK);
        EXPECT_EQ(sqlite3_changes(raw), 1);
        sqlite3_close(raw);
    };

    const std::string first = import_deck("deck_v1.pptx", "PNG-ONE");
    const std::string second = import_deck("deck_v2.pptx", "PNG-TWO");
    EXPECT_EQ(count_files(cache), size_t{2});  // both decks still have their slides

    // The first deck leaves the library while its graphic is on screen: the file must stay.
    const std::string first_graphic = graphic_of(first);
    EXPECT_EQ(slurp(importers::path_from_utf8(first_graphic)), std::string("PNG-ONE"));
    drop_slides(first);
    import_deck("deck_v3.pptx", "PNG-THREE");
    EXPECT_EQ(count_files(cache), size_t{3});
    EXPECT_EQ(slurp(importers::path_from_utf8(first_graphic)), std::string("PNG-ONE"));

    // Once something else is on screen, the next import removes it and nothing else.
    const std::string second_graphic = graphic_of(second);
    import_deck("deck_v4.pptx", "PNG-FOUR");
    EXPECT_EQ(count_files(cache), size_t{3});
    EXPECT_TRUE(!fs::exists(importers::path_from_utf8(first_graphic)));
    EXPECT_EQ(slurp(importers::path_from_utf8(second_graphic)), std::string("PNG-TWO"));

    // Another library file in the folder (a backup copy) may reference anything: no pruning at all.
    make_sqlite(folder / "library-backup.db", "CREATE TABLE t (x);");
    drop_slides(second);
    graphic_of(import_deck("deck_v5.pptx", "PNG-FIVE"));
    import_deck("deck_v6.pptx", "PNG-SIX");
    EXPECT_EQ(count_files(cache), size_t{5});
    EXPECT_EQ(slurp(importers::path_from_utf8(second_graphic)), std::string("PNG-TWO"));
    prezent_engine_destroy(e);
}

// ---- import caps that had no test ------------------------------------------------------------

// Plain tables only (views are refused): song 2's author sub-query joins 20000 x 20000 rows, so
// the import sits inside sqlite3_step until the time budget stops it.
std::string slow_openlp_database() {
    const fs::path p = g_work / "openlp_slow.sqlite";
    if (!fs::exists(p)) {
        make_sqlite(p,
            "CREATE TABLE songs (id INTEGER PRIMARY KEY, title TEXT, lyrics TEXT, copyright TEXT, ccli_number TEXT);"
            "INSERT INTO songs VALUES (1, 'Quick', 'first song', '', '');"
            "INSERT INTO songs VALUES (2, 'Slow', 'second song', '', '');"
            "CREATE TABLE authors (id INTEGER, display_name TEXT);"
            "CREATE TABLE authors_songs (author_id INTEGER, song_id INTEGER);"
            "WITH RECURSIVE c(n) AS (SELECT 1 UNION ALL SELECT n + 1 FROM c WHERE n < 20000) INSERT INTO authors SELECT 7, NULL FROM c;"
            "INSERT INTO authors_songs SELECT 7, 2 FROM authors;");
    }
    return importers::path_to_utf8(p);
}

void test_untrusted_sqlite_time_budget() {
    db::Database db;
    open_db(db);
    const std::string path = slow_openlp_database();
    importers::UntrustedSqlite::test_time_budget_ms = 300;  // 15 s in production
    expect_fast("openlp query over the time budget", 5.0, [&] {
        const auto rep = importers::import_ecosystem_format_file(db, path);
        EXPECT_TRUE(rep.ok);
        EXPECT_EQ(rep.items_imported, 1);  // what was read before the deadline is kept
        EXPECT_TRUE(rep.message.find("Stopped early") != std::string::npos);
    });
    importers::UntrustedSqlite::test_time_budget_ms = 0;
}

void test_bible_verse_cap() {
    std::string usfm = "\\id GEN\n";
    for (int i = 0; i < 200001; ++i) {
        if (i % 100 == 0) usfm += "\\c " + std::to_string(i / 100 + 1) + "\n";
        usfm += "\\v " + std::to_string(i % 100 + 1) + " a\n";
    }
    db::Database db;
    open_db(db);
    const auto rep = scripture::import_bible_from_path(db, spit(g_work / "endless.usfm", usfm), "END", "Endless");
    EXPECT_TRUE(!rep.ok);
    EXPECT_TRUE(rep.error_message.find("200,000") != std::string::npos);
    EXPECT_EQ(db.count_cached_verses_for_book("END", 1), 0);
}

// ---- the engine stays live while an import runs ------------------------------------------------

void test_engine_stays_responsive_during_slow_import() {
    const std::string slow = slow_openlp_database();
    const fs::path folder = g_work / "responsive_library";
    fs::create_directories(folder);
    PrezentEngine* e = prezent_engine_create(importers::path_to_utf8(folder / "library.db").c_str());
    EXPECT_TRUE(e != nullptr);
    if (!e) return;
    char item_id[64]{};
    EXPECT_EQ(prezent_create_song_from_text(e, "Live Song", "A", "Verse 1\nline a\n\nChorus\nline b\n", item_id, sizeof(item_id)), PREZENT_OK);

    using Clock = std::chrono::steady_clock;
    auto ms_since = [](Clock::time_point t0) { return std::chrono::duration<double, std::milli>(Clock::now() - t0).count(); };
    importers::UntrustedSqlite::test_time_budget_ms = 1500;
    std::atomic<bool> done{false};
    PrezentFormatImportResult result{};
    double import_ms = 0.0;
    std::thread importer([&] {
        const auto t0 = Clock::now();
        prezent_import_format_file(e, slow.c_str(), &result);
        import_ms = ms_since(t0);
        done = true;
    });

    // The operator keeps working: each action used to wait for the whole import (it held the engine lock).
    std::vector<double> latencies_ms;
    PrezentRenderSnapshot snap{};
    while (!done) {
        const auto t0 = Clock::now();
        EXPECT_EQ(prezent_fire_slide_live(e, item_id, static_cast<int32_t>(latencies_ms.size() % 2)), PREZENT_OK);
        EXPECT_EQ(prezent_get_render_snapshot(e, &snap), PREZENT_OK);
        latencies_ms.push_back(ms_since(t0));
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    importer.join();
    importers::UntrustedSqlite::test_time_budget_ms = 0;

    EXPECT_TRUE(result.ok && result.items_imported == 1);
    EXPECT_TRUE(import_ms >= 1000.0);  // the import really was slow
    std::sort(latencies_ms.begin(), latencies_ms.end());
    EXPECT_TRUE(latencies_ms.size() >= 50);
    if (!latencies_ms.empty()) {
        const double p95 = latencies_ms[latencies_ms.size() * 95 / 100];
        std::cout << "[info] during a " << import_ms << " ms import: " << latencies_ms.size() << " fire+snapshot calls, median "
                  << latencies_ms[latencies_ms.size() / 2] << " ms, p95 " << p95 << " ms, worst " << latencies_ms.back() << " ms\n";
        EXPECT_TRUE(p95 < 50.0);
        // One scheduler hiccup on a busy machine may exceed 50 ms; waiting for the import cannot hide in that.
        EXPECT_TRUE(latencies_ms.back() < import_ms / 4.0);
    }
    prezent_engine_destroy(e);
}

void test_song_search_stops_at_hit_cap() {
    // Each hit is ~5 KB; a 4 MB response used to become 1.17 GB of rows before the caller's cap applied.
    const std::string lrclib = "[" + repeat("{\"id\":1,\"trackName\":\"T\",\"artistName\":\"A\",\"plainLyrics\":\"la la\"},", 50000) + "{}]";
    EXPECT_EQ(ecosystem::parse_online_song_search_json("lrclib", lrclib, 8).size(), size_t{8});
    EXPECT_EQ(ecosystem::parse_online_song_search_json("lrclib", lrclib).size(), size_t{64});
    EXPECT_TRUE(ecosystem::parse_online_song_search_json("lrclib", lrclib, 0).empty());
    const std::string hymnary = "{" + repeat("\"Hymn\":{\"author\":\"A\"},", 50000) + "\"Last\":{}}";
    EXPECT_EQ(ecosystem::parse_online_song_search_json("hymnary", hymnary, 8).size(), size_t{8});
    EXPECT_EQ(ecosystem::parse_online_song_search_json("hymnary", hymnary).size(), size_t{64});
    // The C API hands its caller's capacity to the parser (it used to parse 64 whatever was asked).
    std::vector<PrezentOnlineSongHit> rows(100);
    EXPECT_EQ(prezent_parse_online_song_search_json("lrclib", lrclib.data(), lrclib.size(), rows.data(), 100), 100);
    EXPECT_EQ(prezent_parse_online_song_search_json("lrclib", lrclib.data(), lrclib.size(), rows.data(), 3), 3);
    expect_fast("lrclib empty objects", 2.0, [] {
        EXPECT_TRUE(ecosystem::parse_online_song_search_json("lrclib", "[" + repeat("{},", 200000) + "{}]").empty());
    });
}

// ---- 7. public URL validation ---------------------------------------------------------------

void test_public_url_validator() {
    static const char* const kAccepted[] = {
        "https://hymnary.org/text/amazing_grace", "hymnary.org", "http://example.org./x", "https://sub.lyrics.co.uk:8443/a?b#c",
        "https://93.184.216.34/", "http://172.32.0.1/", "http://100.128.0.1/", "https://[2606:4700:4700::1111]/x",
        "https://[2606:4700:4700::1111]:8443/", "http://[::ffff:93.184.216.34]/", "https://xn--bcher-kva.example.com/",
        "https://10.example.com/",
    };
    static const char* const kRejected[] = {
        // schemes, credentials, ports
        "", "ftp://example.org/", "file:///etc/passwd", "javascript:alert(1)", "http://user@example.org/",
        "http://example.org@127.0.0.1/", "http://example.org:99999/", "http://example.org:80a/", "http://example.org:/",
        "http://exa mple.org/", "http://example.org\\@127.0.0.1/",
        // loopback / private / special IPv4 in every spelling
        "http://127.0.0.1/", "http://127.0.0.1:8080/", "http://0x7f.0.0.1/", "http://0177.0.0.1/", "http://2130706433/",
        "http://127.1/", "http://0x7f000001/", "http://010.0.0.1/", "http://10.0.0.1/", "http://0.0.0.0/",
        "http://100.64.0.1/", "http://169.254.169.254/latest/meta-data/", "http://172.16.0.1/", "http://172.31.255.255/",
        "http://192.168.1.5/", "http://192.0.2.1/", "http://198.18.0.1/", "http://224.0.0.1/", "http://255.255.255.255/",
        "http://1.2.3.4.5/", "http://1.2.3/", "http://256.1.1.1/",
        // IPv6
        "http://[::1]/", "http://[::]/", "http://[::ffff:127.0.0.1]/", "http://[::ffff:192.168.1.1]:50050/v1/status",
        "http://[::ffff:7f00:1]/", "http://[fe80::1]/", "http://[fe80::1%25en0]/", "http://[fc00::1]/", "http://[fd12:3456::1]/",
        "http://[fec0::1]/", "http://[ff02::1]/", "http://[64:ff9b::7f00:1]/", "http://[2002:c0a8:101::1]/", "http://[2001:db8::1]/",
        "http://[2001::1]/", "http://[::127.0.0.1]/", "http://[1:2:3]/", "http://[1::2::3]/", "http://[12345::1]/", "http://[::1/",
        // names that are not public web sites
        "http://localhost/", "http://localhost./x", "http://LOCALHOST/", "http://intranet/", "http://printer.lan/",
        "http://nas.local/", "http://nas.local./", "http://router.home.arpa/", "http://db.internal/", "http://a.corp/",
        "http://x.test/", "http://x.invalid/", "http://x.onion/", "http://a..b.org/", "http://.example.org/", "http://-/",
        "http://192.168.1.1.nip.io/", "http://127.0.0.1.nip.io/", "http://example.org%2e/", "http://ex%61mple.org/",
        "http://\xEF\xBC\x91\xEF\xBC\x92\xEF\xBC\x97.0.0.1/", ("http://127\xE3\x80\x82" "0.0.1/"),
    };
    for (const char* url : kAccepted) {
        if (!ecosystem::validate_public_lyric_url(url)) {
            std::cerr << "[FAIL] public URL rejected: " << url << "\n";
            ++prezent_test::g_failures;
        }
    }
    for (const char* url : kRejected) {
        if (ecosystem::validate_public_lyric_url(url)) {
            std::cerr << "[FAIL] non-public URL accepted: " << url << "\n";
            ++prezent_test::g_failures;
        }
    }
    std::string host;
    EXPECT_TRUE(ecosystem::validate_public_lyric_url("HTTPS://Hymnary.ORG.:443/x", &host).has_value());
    EXPECT_EQ(host, std::string("hymnary.org"));
}

// ---- 8. HAP / Snappy ------------------------------------------------------------------------

void test_snappy_and_hap_bounds() {
    Bytes out;
    {   // literal-only stream decodes
        const Bytes ok = {5, 0x10, 'h', 'e', 'l', 'l', 'o'};
        EXPECT_TRUE(media::snappy_decompress(ok, out) && out == bytes_of("hello"));
    }
    {   // header claims 256 MiB for a 6-byte input: refused before allocating
        const Bytes bomb = {0x80, 0x80, 0x80, 0x80, 0x01, 0x00};
        out = bytes_of("stale");
        EXPECT_TRUE(!media::snappy_decompress(bomb, out));
        EXPECT_TRUE(out.empty() && out.capacity() < 1024 * 1024);
    }
    {   // declares 100 bytes, then 3 MB of copy elements (64 output bytes per 3 input bytes)
        Bytes bomb = {100, 0x0C, 'a', 'b', 'c', 'd'};
        for (int i = 0; i < 1000000; ++i) { bomb.push_back(0xFE); bomb.push_back(4); bomb.push_back(0); }
        expect_fast("snappy overrun", 1.0, [&] { EXPECT_TRUE(!media::snappy_decompress(bomb, out)); });
        EXPECT_TRUE(out.empty() && out.capacity() < 1024 * 1024);  // stopped at the declared size, nothing handed back
    }
    {   // 4-byte literal length 0xFFFFFFFF (+1 used to wrap to 0)
        const Bytes wrap = {10, 0xFC, 0xFF, 0xFF, 0xFF, 0xFF, 'x'};
        EXPECT_TRUE(!media::snappy_decompress(wrap, out) && out.empty());
    }
    media::HapDecodedFrame frame;
    {   // multi-chunk ("complex", 0xC_) frames are rejected cleanly: no format, no blocks
        const Bytes complex_frame = {4, 0, 0, 0xCE, 1, 2, 3, 4};
        EXPECT_TRUE(!media::hap_unpack_frame(complex_frame, frame));
        EXPECT_TRUE(frame.format == media::HapTextureFormat::Unknown && frame.dxt_blocks.empty() && !frame.was_snappy_compressed);
    }
    {   // snappy frame whose payload overruns its declared size: nothing partial is left in the frame
        const Bytes bad = {9, 0, 0, 0xBE, 4, 0x0C, 'a', 'b', 'c', 'd', 0xFE, 4, 0};
        EXPECT_TRUE(!media::hap_unpack_frame(bad, frame));
        EXPECT_TRUE(frame.format == media::HapTextureFormat::Unknown && frame.dxt_blocks.empty());
    }
    {   // uncompressed frame still unpacks
        const Bytes plain = {4, 0, 0, 0xAB, 1, 2, 3, 4};
        EXPECT_TRUE(media::hap_unpack_frame(plain, frame) && frame.format == media::HapTextureFormat::Dxt1Rgb && frame.dxt_blocks.size() == 4);
    }
    {   // width + 3 used to wrap to 0 blocks, then allocate width * height * 4 bytes
        const Bytes one_block(16, 0);
        Bytes rgba;
        EXPECT_TRUE(!media::hap_dxt5_to_rgba8(one_block, 0xFFFFFFFEu, 1, rgba));
        EXPECT_TRUE(!media::hap_dxt5_to_rgba8(one_block, 4, 0xFFFFFFFFu, rgba));
        EXPECT_TRUE(media::hap_dxt5_to_rgba8(one_block, 4, 4, rgba) && rgba.size() == 64);
    }
}

// ---- 9. correctness: ProPresenter routing, surrogates, UTF-8 --------------------------------

void test_pro_files_reach_the_propresenter_parsers() {
    db::Database db;
    open_db(db);
    {   // ProPresenter 7: protobuf. field 2 = name, an embedded RTF blob carries the slide text.
        const std::string rtf = "{\\rtf1\\ansi Amazing grace how sweet}";
        std::string pb = "\x12\x07My Song";
        pb += "\x7A";
        pb.push_back(static_cast<char>(rtf.size()));
        pb += rtf;
        const auto rep = importers::import_ecosystem_format_file(db, spit(g_work / "song.pro", pb));
        EXPECT_TRUE(rep.ok);
        EXPECT_EQ(rep.format_detected, std::string("ProPresenter 7"));
        const auto slides = db.list_item_slides(rep.first_item_id);
        EXPECT_TRUE(slides.size() == 1 && slides[0].plain_text == "Amazing grace how sweet");
        EXPECT_EQ(db.get_item_title(rep.first_item_id).value_or(""), std::string("My Song"));
    }
    {   // ProPresenter 6: XML with base64 RTF
        const std::string xml =
            "<RVPresentationDocument CCLISongTitle=\"Six\"><RVSlideGrouping name=\"Verse 1\">"
            "<NSString rvXMLIvarName=\"RTFData\">e1xydGYxXGFuc2kgSGVsbG8gd29ybGR9</NSString></RVSlideGrouping></RVPresentationDocument>";
        const auto rep = importers::import_ecosystem_format_file(db, spit(g_work / "six.pro6", xml));
        EXPECT_TRUE(rep.ok);
        EXPECT_EQ(rep.format_detected, std::string("ProPresenter 6"));
        const auto slides = db.list_item_slides(rep.first_item_id);
        EXPECT_TRUE(slides.size() == 1 && slides[0].plain_text == "Hello world");
    }
    {   // A ChordPro text file that happens to be named .pro is still ChordPro
        const auto rep = importers::import_ecosystem_format_file(db, spit(g_work / "chords.pro", "{title: Grace}\n[G]Amazing [C]grace\nhow sweet the sound\n"));
        EXPECT_TRUE(rep.ok);
        EXPECT_EQ(rep.format_detected, std::string("ChordPro"));
    }
}

void test_rtf_surrogate_pairs() {
    EXPECT_EQ(importers::rtf_to_plain_text("{\\rtf1 Joy \\u-10179?\\u-8704?!}"), std::string("Joy \xF0\x9F\x98\x80!"));
    EXPECT_EQ(importers::rtf_to_plain_text("{\\rtf1 \\uc0 \\u55357\\u56832 ok}"), std::string("\xF0\x9F\x98\x80ok"));
    EXPECT_EQ(importers::rtf_to_plain_text("{\\rtf1 a\\u-10179?b}"), std::string("a\xEF\xBF\xBD" "b"));              // lone high
    EXPECT_EQ(importers::rtf_to_plain_text("{\\rtf1 a\\u-8704?b}"), std::string("a\xEF\xBF\xBD" "b"));               // lone low
    EXPECT_EQ(importers::rtf_to_plain_text("{\\rtf1 \\u-10179?x\\u-8704?}"), std::string("\xEF\xBF\xBDx\xEF\xBF\xBD")); // not adjacent
    EXPECT_EQ(importers::rtf_to_plain_text("{\\rtf1 caf\\u233?}"), std::string("caf\xC3\xA9"));
}

void test_importers_emit_valid_utf8() {
    std::string s = "ok \xC3\xA9 \xF0\x9F\x98\x80";
    importers::sanitize_utf8(s);
    EXPECT_EQ(s, std::string("ok \xC3\xA9 \xF0\x9F\x98\x80"));  // valid text is untouched
    s = "a\xFF" "b\xC0\x80" "c\xED\xA0\x80" "d\xE2\x82";
    importers::sanitize_utf8(s);
    EXPECT_TRUE(valid_utf8(s) && s.find('a') == 0 && s.find('d') != std::string::npos && s.find("\xEF\xBF\xBD") != std::string::npos);
    EXPECT_EQ(importers::utf8_truncated_length("a\xC3\xA9", 2), size_t{1});

    const std::string latin1 = "Caf\xE9 L\xE9on \xFF";
    EXPECT_TRUE(valid_utf8(importers::rtf_to_plain_text(latin1)));
    EXPECT_TRUE(valid_utf8(importers::rtf_to_plain_text("{\\rtf1 " + latin1 + "}")));

    const auto check_item = [](const std::optional<importers::ParsedEcosystemItem>& item) {
        EXPECT_TRUE(item.has_value());
        if (!item) return;
        EXPECT_TRUE(valid_utf8(item->title) && valid_utf8(item->author) && valid_utf8(item->copyright));
        for (const auto& sl : item->slides) EXPECT_TRUE(valid_utf8(sl.plain_text) && valid_utf8(sl.group_label));
    };
    check_item(importers::parse_chordpro("{title: " + latin1 + "}\n{artist: " + latin1 + "}\n" + latin1 + "\n"));
    check_item(importers::parse_songselect("[File]\nTitle=" + latin1 + "\nFields=" + latin1 + "\nWords=" + latin1 + "\n"));
    check_item(importers::parse_songselect(latin1 + "\n\nVerse 1\n" + latin1 + "\n"));
    check_item(importers::parse_openlyrics_xml("<song><properties><titles><title>" + latin1 + "</title></titles></properties><lyrics><verse name=\"v1\"><lines>" + latin1 + "</lines></verse></lyrics></song>"));
    check_item(importers::parse_freeshow_json("{\"name\":\"" + latin1 + "\",\"slides\":{\"a\":{\"group\":\"" + latin1 + "\",\"items\":[{\"lines\":[{\"text\":[{\"value\":\"" + latin1 + "\"}]}]}]}}}"));

    const auto song = importers::parse_songselect_or_chordpro("{title: " + latin1 + "}\nVerse 1\n" + latin1 + "\n");
    EXPECT_TRUE(valid_utf8(song.title) && !song.slides.empty() && valid_utf8(song.slides[0].plain_text));
    const auto pro6 = importers::parse_pro6_xml("<RVPresentationDocument CCLISongTitle=\"" + latin1 + "\"><RVSlideGrouping name=\"" + latin1 +
                                                "\"><NSString rvXMLIvarName=\"PlainText\">/w==</NSString></RVSlideGrouping></RVPresentationDocument>");
    EXPECT_TRUE(valid_utf8(pro6.title) && pro6.slides.size() == 1 && valid_utf8(pro6.slides[0].plain_text) && valid_utf8(pro6.slides[0].group_label));

    for (const auto& bible : {scripture::parse_usfm_text("\\id GEN\n\\c 1\n\\v 1 " + latin1 + "\n", latin1, latin1),
                              scripture::parse_osis_xml("<osis><verse osisID=\"Gen.1.1\">" + latin1 + "</verse></osis>", latin1, ""),
                              scripture::parse_zefania_xml("<XMLBIBLE><BIBLEBOOK bnumber=\"1\"><CHAPTER cnumber=\"1\"><VERS vnumber=\"1\">" + latin1 + "</VERS></CHAPTER></BIBLEBOOK></XMLBIBLE>", "", latin1)}) {
        EXPECT_TRUE(bible.verses.size() == 1 && valid_utf8(bible.verses[0].text) && valid_utf8(bible.name) && valid_utf8(bible.abbreviation));
    }

    // Web page in Latin-1, and a title long enough that the fixed-size C field cuts it.
    std::string lyrics;
    const auto res = extract("<html><head><title>" + repeat("\xC3\xA9", 300) + "</title></head><body><div class=\"lyrics\">Am\xE9zing grace how sweet<br>"
                             "That saved a wretch like m\xE9<br>I once was lost but now am found<br>Was blind but now I s\xE9" "e<br>Twas grace that taught</div></body></html>", &lyrics);
    EXPECT_TRUE(res.ok == 1 && valid_utf8(lyrics) && valid_utf8(res.title) && valid_utf8(res.message));
    EXPECT_TRUE(std::strlen(res.title) >= 250);

    const auto hits = ecosystem::parse_online_song_search_json(
        "lrclib", "[{\"id\":1,\"trackName\":\"" + repeat("\xC3\xA9", 200) + "\",\"artistName\":\"" + latin1 + "\",\"plainLyrics\":\"" + repeat("\xE2\x99\xAA", 2000) + "\"}]");
    EXPECT_TRUE(hits.size() == 1 && valid_utf8(hits[0].title) && valid_utf8(hits[0].author) && valid_utf8(hits[0].preview_lyrics));
    const auto paste = ecosystem::parse_smart_song_paste(latin1 + " title\n\nVerse 1\n" + latin1 + " line one\n" + latin1 + " line two\n");
    EXPECT_TRUE(paste.detected && valid_utf8(paste.item.title) && !paste.item.slides.empty() && valid_utf8(paste.item.slides[0].plain_text));

    // Planning Center payloads: valid UTF-8 out, and a bounded number of items per plan.
    db::Database db;
    open_db(db);
    const auto pco = ecosystem::import_pco_plan_json(db, "", "{\"plan_title\":\"" + latin1 + "\",\"data\":[" +
                                                             repeat("{\"item_type\":\"item\",\"title\":\"" + latin1 + "\"},", 600) + "{}]}");
    EXPECT_TRUE(pco.ok && valid_utf8(pco.plan_title));
    EXPECT_EQ(pco.items_imported, 500);
}

// ---- 10. UTF-8 paths ------------------------------------------------------------------------

void test_utf8_paths_round_trip() {
    const std::string name = "Gr\xC3\xBC\xC3\x9F" "e \xEC\xB0\xAC\xEC\x96\x91 \xF0\x9F\x8E\xB5.cho";
    EXPECT_EQ(importers::path_to_utf8(importers::path_from_utf8(name)), name);
    EXPECT_EQ(importers::path_to_utf8(importers::path_from_utf8(name).extension()), std::string(".cho"));
    const std::string path = spit(g_work / importers::path_from_utf8(name), "{title: Praise}\n[G]Praise the Lord\nall ye nations\n");
    db::Database db;
    open_db(db);
    const auto rep = importers::import_ecosystem_format_file(db, path);
    EXPECT_TRUE(rep.ok);
    EXPECT_EQ(rep.format_detected, std::string("ChordPro"));
    // Bundles and Bibles go through the same helper.
    const std::string usfm = spit(g_work / importers::path_from_utf8("\xEC\x84\xB1\xEA\xB2\xBD.usfm"), "\\id GEN\n\\c 1\n\\v 1 In the beginning\n");
    const auto bible = scripture::import_bible_from_path(db, usfm);
    EXPECT_TRUE(bible.ok);
    EXPECT_EQ(bible.abbreviation, std::string("\xEC\x84\xB1\xEA\xB2\xBD"));
}

} // namespace

int main() {
    EXPECT_EQ(prezent_abi_version(), static_cast<uint32_t>(PREZENT_ABI_VERSION));

    std::error_code ec;
    g_work = fs::temp_directory_path(ec) / ("prezent_test_importers_hardening_" +
             std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::remove_all(g_work, ec);
    fs::create_directories(g_work, ec);
    importers::set_media_cache_root(g_work / "media_cache");

    test_zip_aliased_records_rejected();
    test_zip_duplicate_names_collapse();
    test_zip_declared_size_and_crc_enforced();
    test_zip_too_many_entries();
    test_pptx_repeated_slide_and_text_cap();
    test_pptx_total_xml_budget();
    test_read_zip_memory_offsets_near_2_64();
    test_bundle_export_keeps_same_named_media_apart();
    test_bundle_import_never_overwrites_other_bundles();
    test_bundle_hostile_and_legacy_entry_names();
    test_bible_parsers_are_linear();
    test_song_parsers_are_linear();
    test_pptx_notes_field_scan_is_linear();
    test_web_extractor_is_linear();
    test_byok_is_linear_and_bounded();
    test_openlp_sqlite_is_untrusted();
    test_easyworship_sqlite_is_untrusted();
    test_pptx_media_cache_is_pruned();
    test_untrusted_sqlite_time_budget();
    test_bible_verse_cap();
    test_engine_stays_responsive_during_slow_import();
    test_song_search_stops_at_hit_cap();
    test_public_url_validator();
    test_snappy_and_hap_bounds();
    test_pro_files_reach_the_propresenter_parsers();
    test_rtf_surrogate_pairs();
    test_importers_emit_valid_utf8();
    test_utf8_paths_round_trip();

    fs::remove_all(g_work, ec);
    return PREZENT_TEST_MAIN_RESULT();
}
