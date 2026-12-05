#include "prezent/prezent_c.h"
#include "bundle/mini_zip.hpp"
#include "hap_decoder.hpp"
#include "importers/formats/ecosystem_importers.hpp"
#include "network/osc_dmx.hpp"
#include "production/captions_i18n.hpp"
#include "production/edge_blend.hpp"
#include "show/show_engine.hpp"

#include <sqlite3.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

#ifndef _WIN32
  #include <arpa/inet.h>
  #include <netinet/in.h>
  #include <sys/socket.h>
  #include <unistd.h>
#endif

namespace {

int g_failures = 0;

#define EXPECT_TRUE(cond)                                                              \
    do {                                                                               \
        if (!(cond)) {                                                                 \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << " -> " << #cond   \
                      << "\n";                                                         \
            ++g_failures;                                                              \
        }                                                                              \
    } while (0)

#define EXPECT_EQ(a, b)                                                                \
    do {                                                                               \
        if (!((a) == (b))) {                                                           \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << " -> " << #a      \
                      << " == " << #b << "\n";                                         \
            ++g_failures;                                                              \
        }                                                                              \
    } while (0)

// Minimal protobuf wire encoder for building authentic ProPresenter 7/18+ binary fixtures
void pb_append_varint(std::vector<uint8_t>& out, uint64_t v) {
    while (v >= 0x80) {
        out.push_back(static_cast<uint8_t>((v & 0x7F) | 0x80));
        v >>= 7;
    }
    out.push_back(static_cast<uint8_t>(v));
}

void pb_append_bytes(std::vector<uint8_t>& out, uint32_t field_num, const std::vector<uint8_t>& payload) {
    pb_append_varint(out, (static_cast<uint64_t>(field_num) << 3) | 2u);
    pb_append_varint(out, payload.size());
    out.insert(out.end(), payload.begin(), payload.end());
}

void pb_append_string(std::vector<uint8_t>& out, uint32_t field_num, const std::string& s) {
    pb_append_bytes(out, field_num, std::vector<uint8_t>(s.begin(), s.end()));
}

void pb_append_uint(std::vector<uint8_t>& out, uint32_t field_num, uint64_t v) {
    pb_append_varint(out, (static_cast<uint64_t>(field_num) << 3) | 0u);
    pb_append_varint(out, v);
}

std::vector<uint8_t> build_pro7_fixture_bytes() {
    // Text { rtf_data [3] }
    std::vector<uint8_t> text_msg;
    pb_append_string(text_msg, 3, R"({\rtf1\ansi Holy, holy, holy\par Lord God Almighty\par})");

    // Graphics.Element { text [9] }
    std::vector<uint8_t> gfx_el;
    pb_append_bytes(gfx_el, 9, text_msg);

    // Slide.Element { element [1] }
    std::vector<uint8_t> slide_el;
    pb_append_bytes(slide_el, 1, gfx_el);

    // Slide { elements [1] }
    std::vector<uint8_t> base_slide;
    pb_append_bytes(base_slide, 1, slide_el);

    // PresentationSlide { base_slide [1] }
    std::vector<uint8_t> pres_slide;
    pb_append_bytes(pres_slide, 1, base_slide);

    // Action.SlideType { presentation [2] }
    std::vector<uint8_t> slide_type;
    pb_append_bytes(slide_type, 2, pres_slide);

    // Action { slide [12] }
    std::vector<uint8_t> action;
    pb_append_bytes(action, 12, slide_type);

    // UUID { string [1] }
    std::vector<uint8_t> cue_uuid;
    pb_append_string(cue_uuid, 1, "cue-uuid-001");

    // Cue { uuid [1], name [2], actions [10] }
    std::vector<uint8_t> cue;
    pb_append_bytes(cue, 1, cue_uuid);
    pb_append_string(cue, 2, "Slide 1");
    pb_append_bytes(cue, 10, action);

    // CueGroup { group [1] { name [2] = "Chorus" }, cue_identifiers [2] = cue_uuid }
    std::vector<uint8_t> grp;
    pb_append_string(grp, 2, "Chorus");
    std::vector<uint8_t> cue_group;
    pb_append_bytes(cue_group, 1, grp);
    pb_append_bytes(cue_group, 2, cue_uuid);

    // CCLI { author [1], copyright [5], song_number [6] }
    std::vector<uint8_t> ccli;
    pb_append_string(ccli, 1, "Reginald Heber");
    pb_append_string(ccli, 5, "Public Domain");
    pb_append_uint(ccli, 6, 1156);

    // Presentation { name [2], ccli [8], cues [12], cue_groups [13], plus future unknown field [999] }
    std::vector<uint8_t> pres;
    pb_append_string(pres, 2, "Holy Holy Holy");
    pb_append_bytes(pres, 8, ccli);
    pb_append_bytes(pres, 12, cue);
    pb_append_bytes(pres, 13, cue_group);
    pb_append_string(pres, 999, "future-pro22-unrecognized-field");
    return pres;
}

void test_scripture_reference_parser() {
    PrezentScriptureRef ref{};
    EXPECT_EQ(prezent_parse_scripture_ref("jn 3:16", &ref), PREZENT_OK);
    EXPECT_EQ(ref.book_num, 43);
    EXPECT_EQ(ref.chapter, 3);
    EXPECT_EQ(ref.verse_start, 16);
    EXPECT_EQ(std::string(ref.canonical_name), "John");

    EXPECT_EQ(prezent_parse_scripture_ref("1 cor 13:4-7", &ref), PREZENT_OK);
    EXPECT_EQ(ref.book_num, 46);
    EXPECT_EQ(ref.verse_start, 4);
    EXPECT_EQ(ref.verse_end, 7);

    EXPECT_EQ(prezent_parse_scripture_ref("ps 23", &ref), PREZENT_OK);
    EXPECT_EQ(ref.book_num, 19);
    EXPECT_EQ(ref.verse_start, 0);

    EXPECT_EQ(prezent_parse_scripture_ref("invalid nonsense", &ref), PREZENT_ERR_PARSE);
}

void test_bible_importers_and_fts5_search() {
    namespace fs = std::filesystem;
    const fs::path work = fs::current_path() / "prezent_bible_test_dir";
    std::error_code ec;
    fs::remove_all(work, ec);
    fs::create_directories(work, ec);

    PrezentEngine* engine = prezent_engine_create(":memory:");
    EXPECT_TRUE(engine != nullptr);
    EXPECT_EQ(prezent_seed_demo_data(engine), PREZENT_OK);

    // 1. FTS5 Keyword search on bundled BSB demo verses
    PrezentScriptureSearchHit hits[8]{};
    const int32_t found = prezent_search_scripture_keyword(engine, "BSB", "shepherd", hits, 8);
    EXPECT_TRUE(found >= 1);
    EXPECT_EQ(std::string(hits[0].reference), "Psalms 23:1");

    // 2. USFM Import
    const fs::path usfm_path = work / "43JHN.usfm";
    {
        std::ofstream ofs(usfm_path);
        ofs << "\\id JHN Berean Test\n"
            << "\\c 1\n"
            << "\\v 1 In the beginning was the Word, and the Word was with God.\\f + Note\\f*\n"
            << "\\v 14 The Word became flesh and dwelt among us.\n";
    }
    PrezentBibleImportResult bres{};
    EXPECT_EQ(prezent_import_bible_file(engine, usfm_path.string().c_str(), "TSTU", "Test USFM", &bres), PREZENT_OK);
    EXPECT_EQ(bres.ok, 1);
    EXPECT_EQ(bres.verses_imported, 2);
    EXPECT_EQ(std::string(bres.format_detected), "usfm");

    char ref_out[128]{};
    char txt_out[512]{};
    EXPECT_EQ(prezent_lookup_scripture_text(engine, "TSTU", "jn 1:14", ref_out, sizeof(ref_out), txt_out, sizeof(txt_out)), PREZENT_OK);
    EXPECT_TRUE(std::string(txt_out).find("dwelt among us") != std::string::npos);

    // 3. Zefania XML Import
    const fs::path zef_path = work / "sample_zefania.xml";
    {
        std::ofstream ofs(zef_path);
        ofs << "<XMLBIBLE biblename=\"Sample KJV\"><BIBLEBOOK bnumber=\"19\"><CHAPTER cnumber=\"100\">"
            << "<VERS vnumber=\"1\">Make a joyful noise unto the LORD, all ye lands.</VERS>"
            << "</CHAPTER></BIBLEBOOK></XMLBIBLE>";
    }
    EXPECT_EQ(prezent_import_bible_file(engine, zef_path.string().c_str(), "KJV", "King James Version", &bres), PREZENT_OK);
    EXPECT_EQ(bres.verses_imported, 1);
    EXPECT_EQ(std::string(bres.format_detected), "zefania");
    EXPECT_TRUE(prezent_search_scripture_keyword(engine, "KJV", "joyful noise", hits, 8) >= 1);

    // 4. OSIS XML Import (milestone format)
    const fs::path osis_path = work / "sample_osis.xml";
    {
        std::ofstream ofs(osis_path);
        ofs << "<osis><osisText osisIDWork=\"OEB\"><verse sID=\"Gen.1.3\" osisID=\"Gen.1.3\"/>"
            << "And God said, Let there be light.<verse eID=\"Gen.1.3\"/></osisText></osis>";
    }
    EXPECT_EQ(prezent_import_bible_file(engine, osis_path.string().c_str(), "OEB", "Open English Bible", &bres), PREZENT_OK);
    EXPECT_EQ(bres.verses_imported, 1);
    EXPECT_EQ(std::string(bres.format_detected), "osis");

    prezent_engine_destroy(engine);
    fs::remove_all(work, ec);
}

void test_propresenter_and_easyworship_importers() {
    namespace fs = std::filesystem;
    const fs::path work = fs::current_path() / "prezent_migration_test_dir";
    std::error_code ec;
    fs::remove_all(work, ec);
    fs::create_directories(work / "ProPresenter" / "Libraries" / "Worship", ec);
    fs::create_directories(work / "EasyWorship" / "Databases" / "Data", ec);

    // 1. Write synthetic ProPresenter 7 binary .pro + .pro6 + .proTheme + .proProps + .proStage
    fs::create_directories(work / "ProPresenter" / "Templates", ec);
    fs::create_directories(work / "ProPresenter" / "Props", ec);
    fs::create_directories(work / "ProPresenter" / "Stage", ec);
    {
        const auto pro7 = build_pro7_fixture_bytes();
        std::ofstream ofs(work / "ProPresenter" / "Libraries" / "Worship" / "Holy Holy Holy.pro", std::ios::binary);
        ofs.write(reinterpret_cast<const char*>(pro7.data()), static_cast<std::streamsize>(pro7.size()));
    }
    {
        std::vector<uint8_t> theme_pb;
        pb_append_string(theme_pb, 2, "Stream Lower Third Custom");
        std::ofstream ofs(work / "ProPresenter" / "Templates" / "Stream.proTheme", std::ios::binary);
        ofs.write(reinterpret_cast<const char*>(theme_pb.data()), static_cast<std::streamsize>(theme_pb.size()));
    }
    {
        std::vector<uint8_t> prop_item, props_doc;
        pb_append_string(prop_item, 2, "Corner Bug");
        pb_append_string(prop_item, 3, R"({\rtf1\ansi SUNDAY LIVE\par})");
        pb_append_bytes(props_doc, 2, prop_item);
        std::ofstream ofs(work / "ProPresenter" / "Props" / "Default.proProps", std::ios::binary);
        ofs.write(reinterpret_cast<const char*>(props_doc.data()), static_cast<std::streamsize>(props_doc.size()));
    }
    {
        std::vector<uint8_t> stage_item, stage_doc;
        pb_append_string(stage_item, 2, "Band Confidence Layout");
        pb_append_bytes(stage_doc, 2, stage_item);
        std::ofstream ofs(work / "ProPresenter" / "Stage" / "Layouts.proStage", std::ios::binary);
        ofs.write(reinterpret_cast<const char*>(stage_doc.data()), static_cast<std::streamsize>(stage_doc.size()));
    }
    {
        // Base64 of "Great is Thy faithfulness" -> "R3JlYXQgaXMgVGh5IGZhaXRoZnVsbmVzcw=="
        std::ofstream ofs(work / "ProPresenter" / "Libraries" / "Worship" / "Great Is Thy Faithfulness.pro6");
        ofs << "<RVPresentationDocument CCLISongTitle=\"Great Is Thy Faithfulness\" CCLIAuthor=\"Thomas Chisholm\" CCLISongNumber=\"18723\">"
            << "<RVSlideGrouping name=\"Verse 1\"><RVDisplaySlide>"
            << "<NSString rvXMLIvarName=\"PlainText\">R3JlYXQgaXMgVGh5IGZhaXRoZnVsbmVzcw==</NSString>"
            << "</RVDisplaySlide></RVSlideGrouping></RVPresentationDocument>";
    }

    // 2. Build real EasyWorship 7 SQLite Songs.db + SongWords.db + Themes.db
    {
        sqlite3* sdb = nullptr;
        EXPECT_EQ(sqlite3_open((work / "EasyWorship" / "Databases" / "Data" / "Songs.db").string().c_str(), &sdb), SQLITE_OK);
        sqlite3_exec(sdb,
            "CREATE TABLE song (rowid INTEGER PRIMARY KEY, title TEXT, author TEXT, copyright TEXT, reference_number TEXT);"
            "INSERT INTO song VALUES (1, 'How Great Thou Art', 'Carl Boberg', 'Public Domain', '14181');",
            nullptr, nullptr, nullptr);
        sqlite3_close(sdb);

        sqlite3* wdb = nullptr;
        EXPECT_EQ(sqlite3_open((work / "EasyWorship" / "Databases" / "Data" / "SongWords.db").string().c_str(), &wdb), SQLITE_OK);
        sqlite3_exec(wdb,
            "CREATE TABLE word (song_id INTEGER, words BLOB);"
            "INSERT INTO word VALUES (1, '{\\rtf1\\ansi Verse 1\\par O Lord my God\\par When I in awesome wonder\\par\\par Chorus\\par Then sings my soul\\par My Savior God to Thee\\par}');",
            nullptr, nullptr, nullptr);
        sqlite3_close(wdb);

        sqlite3* tdb = nullptr;
        EXPECT_EQ(sqlite3_open((work / "EasyWorship" / "Databases" / "Data" / "Themes.db").string().c_str(), &tdb), SQLITE_OK);
        sqlite3_exec(tdb,
            "CREATE TABLE theme (rowid INTEGER PRIMARY KEY, title TEXT);"
            "INSERT INTO theme VALUES (1, 'EW Lower Third Lyrics');",
            nullptr, nullptr, nullptr);
        sqlite3_close(tdb);
    }

    PrezentEngine* engine = prezent_engine_create(":memory:");
    EXPECT_TRUE(engine != nullptr);

    // Scan + Import ProPresenter (Songs + .proTheme + .proProps + .proStage)
    PrezentMigrationScan pscan{};
    EXPECT_EQ(prezent_scan_propresenter_workspace((work / "ProPresenter").string().c_str(), &pscan), PREZENT_OK);
    EXPECT_EQ(pscan.found, 1);
    EXPECT_EQ(pscan.presentations_count, 2);
    EXPECT_EQ(pscan.themes_count, 1);
    EXPECT_EQ(pscan.props_count, 1);
    EXPECT_EQ(pscan.stage_layouts_count, 1);

    PrezentMigrationResult pres{};
    EXPECT_EQ(prezent_import_propresenter_workspace(engine, (work / "ProPresenter").string().c_str(), &pres), PREZENT_OK);
    EXPECT_EQ(pres.ok, 1);
    EXPECT_EQ(pres.items_imported, 2);
    EXPECT_EQ(pres.slides_imported, 2);
    EXPECT_EQ(pres.themes_imported, 1);
    EXPECT_EQ(pres.props_imported, 1);
    EXPECT_EQ(pres.stage_layouts_imported, 1);

    // Scan + Import EasyWorship (strictly read-only Songs.db + SongWords.db + Themes.db!)
    PrezentMigrationScan ewscan{};
    EXPECT_EQ(prezent_scan_easyworship_workspace((work / "EasyWorship").string().c_str(), &ewscan), PREZENT_OK);
    EXPECT_EQ(ewscan.found, 1);
    EXPECT_EQ(ewscan.presentations_count, 1);
    EXPECT_EQ(ewscan.themes_count, 1);

    PrezentMigrationResult ewres{};
    EXPECT_EQ(prezent_import_easyworship_workspace(engine, (work / "EasyWorship").string().c_str(), &ewres), PREZENT_OK);
    EXPECT_EQ(ewres.ok, 1);
    EXPECT_EQ(ewres.items_imported, 1);
    EXPECT_EQ(ewres.slides_imported, 2);
    EXPECT_EQ(ewres.themes_imported, 1);

    // Verify FTS5 search finds migrated songs from BOTH ProPresenter and EasyWorship!
    PrezentLibraryItemSummary items[10]{};
    EXPECT_EQ(prezent_search_library_items(engine, "Almighty", items, 10), 1);
    EXPECT_EQ(std::string(items[0].title), "Holy Holy Holy");
    EXPECT_EQ(std::string(items[0].source_origin), "propresenter");

    EXPECT_EQ(prezent_search_library_items(engine, "awesome wonder", items, 10), 1);
    EXPECT_EQ(std::string(items[0].title), "How Great Thou Art");
    EXPECT_EQ(std::string(items[0].source_origin), "easyworship");

    prezent_engine_destroy(engine);
    fs::remove_all(work, ec);
}

void test_deterministic_harfbuzz_text_and_schedule_crud() {
    PrezentEngine* engine = prezent_engine_create(":memory:");
    EXPECT_TRUE(engine != nullptr);
    EXPECT_EQ(prezent_seed_demo_data(engine), PREZENT_OK);

    // Schedule reorder & remove + media background
    EXPECT_EQ(prezent_reorder_schedule_item(engine, 2, 0), PREZENT_OK);
    char id_buf[64]{}, title_buf[128]{}, kind_buf[32]{};
    EXPECT_EQ(prezent_get_schedule_item_summary(engine, 0, id_buf, sizeof(id_buf), title_buf, sizeof(title_buf), kind_buf, sizeof(kind_buf)), PREZENT_OK);
    EXPECT_EQ(std::string(title_buf), "Be Thou My Vision");

    EXPECT_EQ(prezent_set_active_media_background(engine, "/tmp/worship_loop.mp4"), PREZENT_OK);
    PrezentRenderSnapshot snap{};
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_EQ(std::string(snap.active_media_path), "/tmp/worship_loop.mp4");
    EXPECT_TRUE((snap.active_layers_mask & PREZENT_LAYER_MEDIA) != 0);

    // Deterministic HarfBuzz + FreeType rasterization test
    if (prezent_has_deterministic_text_engine(engine)) {
        const uint32_t w = 640, h = 360;
        std::vector<uint8_t> rgba(w * h * 4, 0);
        int32_t lines = 0;
        float font_px = 0.0f;
        EXPECT_EQ(prezent_render_slide_bitmap(
            engine,
            "For God so loved the world that He gave His one and only Son",
            "John 3:16 (BSB)",
            w, h, rgba.data(), rgba.size(), &lines, &font_px), PREZENT_OK);
        EXPECT_TRUE(lines >= 2);
        EXPECT_TRUE(font_px >= 18.0f);

        size_t non_zero_alpha = 0;
        for (size_t i = 3; i < rgba.size(); i += 4) {
            if (rgba[i] > 0) ++non_zero_alpha;
        }
        EXPECT_TRUE(non_zero_alpha > 500);
    }

    prezent_engine_destroy(engine);
}

void test_crash_journal_recovery_and_dual_mode_hot_switch() {
    namespace fs = std::filesystem;
    const fs::path tmp_db = fs::current_path() / "prezent_phase1_recovery.sqlite3";
    std::error_code ec;
    fs::remove(tmp_db, ec);

    PrezentEngine* engine = prezent_engine_create(tmp_db.string().c_str());
    EXPECT_TRUE(engine != nullptr);
    EXPECT_EQ(prezent_seed_demo_data(engine), PREZENT_OK);

    EXPECT_EQ(prezent_set_workspace_mode(engine, PREZENT_WORKSPACE_CLASSIC), PREZENT_OK);
    EXPECT_EQ(prezent_select_preview(engine, "item_amazing_grace", 0), PREZENT_OK);
    EXPECT_EQ(prezent_go_live_from_preview(engine), PREZENT_OK);

    PrezentRenderSnapshot snap{};
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    const uint64_t rev_before = snap.frame_revision;

    // Hot-switch Studio <-> Classic without dropping a frame
    EXPECT_EQ(prezent_set_workspace_mode(engine, PREZENT_WORKSPACE_STUDIO), PREZENT_OK);
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_EQ(snap.frame_revision, rev_before);
    EXPECT_EQ(std::string(snap.live_item_id), "item_amazing_grace");

    // Reopen and verify WAL recovery
    prezent_engine_destroy(engine);
    PrezentEngine* rec = prezent_engine_create(tmp_db.string().c_str());
    EXPECT_TRUE(rec != nullptr);
    EXPECT_EQ(prezent_get_render_snapshot(rec, &snap), PREZENT_OK);
    EXPECT_EQ(std::string(snap.live_item_id), "item_amazing_grace");
    EXPECT_EQ(snap.live_slide_index, 0);

    prezent_engine_destroy(rec);
    fs::remove(tmp_db, ec);
    fs::remove(tmp_db.string() + "-wal", ec);
    fs::remove(tmp_db.string() + "-shm", ec);
    fs::remove(tmp_db.string() + ".lock", ec);  // single-instance lock sidecar
}

void test_phase2_eight_layers_looks_timers_props_messages_stage() {
    PrezentEngine* engine = prezent_engine_create(":memory:");
    EXPECT_TRUE(engine != nullptr);
    EXPECT_EQ(prezent_seed_demo_data(engine), PREZENT_OK);

    // Fire Slide 0 of Amazing Grace + Media loop + Prop with live timer token + Real-time Alert
    EXPECT_EQ(prezent_fire_slide_live(engine, "item_amazing_grace", 0), PREZENT_OK);
    EXPECT_EQ(prezent_set_active_media_background(engine, "/tmp/loop.mp4"), PREZENT_OK);
    EXPECT_EQ(prezent_set_prop_active(engine, "prop_countdown", true), PREZENT_OK);
    EXPECT_EQ(prezent_fire_message(engine, "Nursery Alert: #204", 60), PREZENT_OK);
    EXPECT_EQ(prezent_set_stage_message(engine, "Band: modulate up on Verse 3"), PREZENT_OK);

    // 1. Verify Per-Screen Audience Look Routing under default 'look_worship'
    PrezentRenderSnapshot main_snap{}, stream_snap{}, lobby_snap{};
    EXPECT_EQ(prezent_get_screen_render_snapshot(engine, "screen_main", &main_snap), PREZENT_OK);
    EXPECT_EQ(prezent_get_screen_render_snapshot(engine, "screen_livestream", &stream_snap), PREZENT_OK);
    EXPECT_EQ(prezent_get_screen_render_snapshot(engine, "screen_lobby", &lobby_snap), PREZENT_OK);

    // Main Sanctuary: Full-Screen + Media + Slide + Props + Messages
    EXPECT_EQ(main_snap.theme_style, PREZENT_THEME_FULLSCREEN);
    EXPECT_TRUE(!main_snap.transparent_background);
    EXPECT_TRUE((main_snap.active_layers_mask & PREZENT_LAYER_MEDIA) != 0);
    EXPECT_TRUE((main_snap.active_layers_mask & PREZENT_LAYER_SLIDE) != 0);
    EXPECT_TRUE((main_snap.active_layers_mask & PREZENT_LAYER_PROPS) != 0);
    EXPECT_TRUE((main_snap.active_layers_mask & PREZENT_LAYER_MESSAGES) != 0);
    EXPECT_EQ(std::string(main_snap.active_props_text), "Service begins in 05:00");
    EXPECT_EQ(std::string(main_snap.active_message_text), "Nursery Alert: #204");

    // Livestream Key: Lower-Third Theme Override + Transparent Alpha Key (NO Media/ScreenColor!)
    EXPECT_EQ(stream_snap.theme_style, PREZENT_THEME_LOWER_THIRD);
    EXPECT_TRUE(stream_snap.transparent_background);
    EXPECT_TRUE((stream_snap.active_layers_mask & PREZENT_LAYER_MEDIA) == 0);
    EXPECT_TRUE((stream_snap.active_layers_mask & PREZENT_LAYER_SLIDE) != 0);
    EXPECT_TRUE((stream_snap.active_layers_mask & PREZENT_LAYER_PROPS) != 0);

    // Lobby Display: Announcements Layer active, Main Slide Layer masked off!
    EXPECT_TRUE((lobby_snap.active_layers_mask & PREZENT_LAYER_ANNOUNCEMENTS) != 0);
    EXPECT_TRUE((lobby_snap.active_layers_mask & PREZENT_LAYER_SLIDE) == 0);

    // 2. Switch Look to 'look_sermon' -> Livestream switches to Full-Screen with Media enabled!
    EXPECT_EQ(prezent_set_active_look(engine, "look_sermon"), PREZENT_OK);
    EXPECT_EQ(prezent_get_screen_render_snapshot(engine, "screen_livestream", &stream_snap), PREZENT_OK);
    EXPECT_EQ(stream_snap.theme_style, PREZENT_THEME_FULLSCREEN);
    EXPECT_TRUE(!stream_snap.transparent_background);
    EXPECT_TRUE((stream_snap.active_layers_mask & PREZENT_LAYER_MEDIA) != 0);

    // 3. Switch back to Worship Look & test HarfBuzz Lower-Third transparent upper alpha vs lower scrim!
    EXPECT_EQ(prezent_set_active_look(engine, "look_worship"), PREZENT_OK);
    EXPECT_EQ(prezent_clear_message(engine), PREZENT_OK);
    EXPECT_EQ(prezent_set_prop_active(engine, "prop_countdown", false), PREZENT_OK);
    EXPECT_EQ(prezent_get_screen_render_snapshot(engine, "screen_livestream", &stream_snap), PREZENT_OK);
    if (prezent_has_deterministic_text_engine(engine)) {
        const uint32_t w = 640, h = 360;
        std::vector<uint8_t> rgba(w * h * 4, 0);
        EXPECT_EQ(prezent_render_styled_overlay_bitmap(engine, &stream_snap, w, h, rgba.data(), rgba.size()), PREZENT_OK);
        // Upper center pixel (row 100, col 320) MUST remain fully transparent for alpha key!
        EXPECT_EQ(rgba[(100 * w + 320) * 4 + 3], 0);
        // Lower-third bar pixel (row 310, col 320) MUST be opaque scrim/text!
        EXPECT_TRUE(rgba[(310 * w + 320) * 4 + 3] > 180);
    }

    // 4. Timer Reset + Linked-Text Token Resolver
    EXPECT_EQ(prezent_timer_reset(engine, "timer_countdown", 120), PREZENT_OK);
    char resolved[256]{};
    EXPECT_EQ(prezent_resolve_linked_text(engine, "Starts in {timer:countdown} | {scripture:ref}", resolved, sizeof(resolved)), PREZENT_OK);
    EXPECT_EQ(std::string(resolved), "Starts in 02:00 | Amazing Grace");

    // 5. Stage Display Snapshot (Current Slide, Next Slide, Slide Notes, Stage Message, Timer)
    PrezentStageSnapshot stage{};
    EXPECT_EQ(prezent_get_stage_snapshot(engine, &stage), PREZENT_OK);
    EXPECT_TRUE(std::string(stage.current_slide_text).find("Amazing grace") != std::string::npos);
    EXPECT_TRUE(std::string(stage.next_slide_text).find("grace that taught") != std::string::npos);
    EXPECT_EQ(std::string(stage.slide_notes), "Acoustic guitar + pad intro");
    EXPECT_EQ(std::string(stage.stage_message), "Band: modulate up on Verse 3");
    EXPECT_EQ(std::string(stage.primary_timer_text), "02:00");

    prezent_engine_destroy(engine);
}

void test_phase3_macros_slide_actions_audio_broadcast_rest_hap_osc_dmx() {
    PrezentEngine* engine = prezent_engine_create(":memory:");
    EXPECT_TRUE(engine != nullptr);
    EXPECT_EQ(prezent_seed_demo_data(engine), PREZENT_OK);

    // 1. Default Sunday Macros & One-Click Trigger
    PrezentMacroSummary macros[16]{};
    const int32_t mcount = prezent_list_macros(engine, macros, 16);
    EXPECT_TRUE(mcount >= 4);

    EXPECT_EQ(prezent_trigger_macro(engine, "macro_sermon_mode"), PREZENT_OK);
    PrezentRenderSnapshot snap{};
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_EQ(std::string(snap.active_look_id), "look_sermon");
    EXPECT_TRUE((snap.active_layers_mask & PREZENT_LAYER_PROPS) != 0);

    PrezentTimerSummary timers[8]{};
    const int32_t tcount = prezent_list_timers(engine, timers, 8);
    bool sermon_running = false;
    for (int32_t i = 0; i < tcount; ++i) {
        if (std::string(timers[i].id) == "timer_sermon" && timers[i].state == PREZENT_TIMER_RUNNING) {
            sermon_running = true;
        }
    }
    EXPECT_TRUE(sermon_running);

    // 2. Slide Actions + Next/Previous Slide Navigation
    EXPECT_EQ(prezent_fire_slide_live(engine, "item_amazing_grace", 0), PREZENT_OK);
    EXPECT_EQ(prezent_attach_macro_to_slide(engine, "item_amazing_grace", 1, "macro_worship_mode"), PREZENT_OK);
    EXPECT_EQ(prezent_next_slide(engine), PREZENT_OK);
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_EQ(snap.live_slide_index, 1);
    EXPECT_EQ(std::string(snap.active_look_id), "look_worship");

    EXPECT_EQ(prezent_previous_slide(engine), PREZENT_OK);
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_EQ(snap.live_slide_index, 0);

    // 3. OpenAPI 3.1 REST / Bitfocus Companion Router + Mobile Remote HTML5
    int32_t status = 0;
    char body[8192]{};
    EXPECT_EQ(prezent_dispatch_http_request(engine, "GET", "/v1/status", &status, body, sizeof(body)), PREZENT_OK);
    EXPECT_EQ(status, 200);
    EXPECT_EQ(std::string(body).find("\"version\":\"" + std::string(prezent_version_string()) + "\"") != std::string::npos, true);

    EXPECT_EQ(prezent_dispatch_http_request(engine, "POST", "/v1/macro/macro_sermon_mode/trigger", &status, body, sizeof(body)), PREZENT_OK);
    EXPECT_EQ(status, 200);
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_EQ(std::string(snap.active_look_id), "look_sermon");

    EXPECT_EQ(prezent_dispatch_http_request(engine, "POST", "/v1/slide/next", &status, body, sizeof(body)), PREZENT_OK);
    EXPECT_EQ(status, 200);
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_EQ(snap.live_slide_index, 1);

    EXPECT_EQ(prezent_dispatch_http_request(engine, "GET", "/remote", &status, body, sizeof(body)), PREZENT_OK);
    EXPECT_EQ(status, 200);
    EXPECT_TRUE(std::string(body).find("Prezent Remote") != std::string::npos);

    EXPECT_EQ(prezent_dispatch_http_request(engine, "POST", "/v1/clear/all", &status, body, sizeof(body)), PREZENT_OK);
    EXPECT_EQ(status, 200);

    // 4. Multi-Channel Audio Buses, Track Routing & Live Video Input Layer 2
    PrezentAudioBusSummary buses[8]{};
    const int32_t bcount = prezent_list_audio_buses(engine, buses, 8);
    EXPECT_EQ(bcount, 3);

    char track_id[64]{};
    EXPECT_EQ(prezent_add_audio_track(engine, "Pre-Service Pad", "/tmp/walk_in.wav", "bus_stream", true, track_id, sizeof(track_id)), PREZENT_OK);
    EXPECT_EQ(prezent_play_audio_track(engine, track_id), PREZENT_OK);
    EXPECT_EQ(prezent_set_live_video_input_enabled(engine, true), PREZENT_OK);

    PrezentBroadcastStatus bstatus{};
    EXPECT_EQ(prezent_get_broadcast_status(engine, &bstatus), PREZENT_OK);
    EXPECT_EQ(std::string(bstatus.active_audio_bus_id), "bus_stream");
    EXPECT_EQ(bstatus.active_audio_channel_start, 3);
    EXPECT_EQ(std::string(bstatus.active_audio_track_path), "/tmp/walk_in.wav");
    EXPECT_EQ(bstatus.live_video_input_enabled, 1);

    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_TRUE((snap.active_layers_mask & PREZENT_LAYER_VIDEO_INPUT) != 0);

    EXPECT_EQ(prezent_stop_audio(engine), PREZENT_OK);
    EXPECT_EQ(prezent_get_broadcast_status(engine, &bstatus), PREZENT_OK);
    EXPECT_EQ(std::string(bstatus.active_audio_track_path), "");

    // 5. Pure C++20 HAP Alpha (BC3/DXT5) + Snappy Frame Unpacker & Software Fallback
    const std::array<uint8_t, 16> dxt5_red_alpha200 = {
        200, 100, 0, 0, 0, 0, 0, 0,   // Alpha block: all 16 pixels pick a0 = 200
        0x00, 0xF8, 0x00, 0x00,       // RGB565: c0 = pure red (0xF800), c1 = black
        0x00, 0x00, 0x00, 0x00        // All 16 pixels pick c0
    };

    // Uncompressed HAP Alpha packet (0xAE)
    std::vector<uint8_t> hap_raw = { 16, 0, 0, 0xAE };
    hap_raw.insert(hap_raw.end(), dxt5_red_alpha200.begin(), dxt5_red_alpha200.end());
    prezent::media::HapDecodedFrame decoded_raw;
    EXPECT_TRUE(prezent::media::hap_unpack_frame(hap_raw, decoded_raw));
    EXPECT_TRUE(decoded_raw.format == prezent::media::HapTextureFormat::Dxt5Rgba);
    EXPECT_TRUE(!decoded_raw.was_snappy_compressed);
    EXPECT_EQ(decoded_raw.dxt_blocks.size(), 16u);

    std::vector<uint8_t> rgba4x4;
    EXPECT_TRUE(prezent::media::hap_dxt5_to_rgba8(decoded_raw.dxt_blocks, 4, 4, rgba4x4));
    EXPECT_EQ(rgba4x4.size(), 64u);
    EXPECT_EQ(rgba4x4[0], 255); // R
    EXPECT_EQ(rgba4x4[1], 0);   // G
    EXPECT_EQ(rgba4x4[2], 0);   // B
    EXPECT_EQ(rgba4x4[3], 200); // A

    // Snappy-compressed HAP Alpha packet (0xBE) with a real 1-byte-offset copy op!
    // Uncompressed length = 16; Literal 2 bytes (200, 100), Literal 1 byte (0), Copy 5 bytes from offset 1 (five 0s),
    // Literal 4 bytes (0x00, 0xF8, 0x00, 0x00), Copy 4 bytes from offset 1 (four 0s) => 2+1+5+4+4 = 16 bytes!
    const std::vector<uint8_t> snappy_payload = {
        16,                         // varint uncompressed size = 16
        (2 << 2) | 0x00,            // literal len 3: 200, 100, 0
        200, 100, 0,
        (1 << 2) | 0x01, 1,         // copy1 len = 1+4 = 5, offset = 1 -> five 0s
        (3 << 2) | 0x00,            // literal len 4: 0x00, 0xF8, 0x00, 0x00
        0x00, 0xF8, 0x00, 0x00,
        (0 << 2) | 0x01, 1          // copy1 len = 0+4 = 4, offset = 1 -> four 0s
    };
    std::vector<uint8_t> hap_snappy = { static_cast<uint8_t>(snappy_payload.size()), 0, 0, 0xBE };
    hap_snappy.insert(hap_snappy.end(), snappy_payload.begin(), snappy_payload.end());
    prezent::media::HapDecodedFrame decoded_snappy;
    EXPECT_TRUE(prezent::media::hap_unpack_frame(hap_snappy, decoded_snappy));
    EXPECT_TRUE(decoded_snappy.was_snappy_compressed);
    EXPECT_EQ(decoded_snappy.dxt_blocks.size(), 16u);
    EXPECT_EQ(std::memcmp(decoded_snappy.dxt_blocks.data(), dxt5_red_alpha200.data(), 16), 0);

    // 6. Pure C++20 OSC 1.0 & Art-Net 4 DMX512 Binary Encoders
    const auto osc_pkt = prezent::network::encode_osc_packet("/cue/1/go", int32_t{42});
    EXPECT_EQ(osc_pkt.size(), 20u);
    EXPECT_EQ(std::string(reinterpret_cast<const char*>(osc_pkt.data())), "/cue/1/go");
    EXPECT_EQ(osc_pkt[12], static_cast<uint8_t>(','));
    EXPECT_EQ(osc_pkt[13], static_cast<uint8_t>('i'));
    EXPECT_EQ(osc_pkt[19], 42u);

    std::array<uint8_t, 512> dmx{};
    dmx[9] = 255; // Channel 10 (1-based)
    const auto artnet_pkt = prezent::network::encode_artnet_dmx_packet(2, 7, dmx);
    EXPECT_EQ(artnet_pkt.size(), 530u);
    EXPECT_EQ(std::memcmp(artnet_pkt.data(), "Art-Net\0", 8), 0);
    EXPECT_EQ(artnet_pkt[8], 0x00);
    EXPECT_EQ(artnet_pkt[9], 0x50);  // OpDmx 0x5000 LE
    EXPECT_EQ(artnet_pkt[11], 14);   // ProtVer 14
    EXPECT_EQ(artnet_pkt[12], 7);    // Sequence
    EXPECT_EQ(artnet_pkt[14], 2);    // Universe LE
    EXPECT_EQ(artnet_pkt[16], 0x02); // Length 512 BE
    EXPECT_EQ(artnet_pkt[17], 0x00);
    EXPECT_EQ(artnet_pkt[18 + 9], 255);

    prezent_engine_destroy(engine);
}

void test_phase4_ecosystem_formats_bundles_ccli_pco_byok() {
    namespace fs = std::filesystem;
    const fs::path work = fs::current_path() / "prezent_phase4_fixture";
    std::error_code ec;
    fs::remove_all(work, ec);
    fs::create_directories(work);

    PrezentEngine* engine = prezent_engine_create(":memory:");
    EXPECT_TRUE(engine != nullptr);
    EXPECT_EQ(prezent_seed_demo_data(engine), PREZENT_OK);

    // 1. OpenLyrics XML
    const fs::path openlyrics_path = work / "goodness.xml";
    {
        std::ofstream f(openlyrics_path);
        f << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
          << "<song xmlns=\"http://openlyrics.info/namespace/2009/song\">"
          << "<properties><titles><title>Goodness of God</title></titles>"
          << "<authors><author>Jenn Johnson</author></authors><ccliNo>7117726</ccliNo></properties>"
          << "<lyrics><verse name=\"v1\"><lines>I love You Lord<br/>Oh Your mercy never fails me</lines></verse>"
          << "<verse name=\"c1\"><lines>All my life You have been faithful</lines></verse></lyrics></song>";
    }
    PrezentFormatImportResult fmt_res{};
    EXPECT_EQ(prezent_import_format_file(engine, openlyrics_path.string().c_str(), &fmt_res), PREZENT_OK);
    EXPECT_EQ(fmt_res.ok, 1);
    EXPECT_EQ(fmt_res.slides_imported, 2);
    EXPECT_EQ(std::string(fmt_res.format_detected), "OpenLyrics XML");

    // 2. ChordPro (.cho)
    const fs::path chordpro_path = work / "blessed.cho";
    {
        std::ofstream f(chordpro_path);
        f << "{title: 10,000 Reasons}\n{artist: Matt Redman}\n{ccli: 6016351}\n"
          << "{soc}\n[C]Bless the [G]Lord O my [D]soul\n[Em]Worship His [C]holy [G]name\n{eoc}\n";
    }
    EXPECT_EQ(prezent_import_format_file(engine, chordpro_path.string().c_str(), &fmt_res), PREZENT_OK);
    EXPECT_EQ(fmt_res.ok, 1);
    EXPECT_EQ(std::string(fmt_res.format_detected), "ChordPro");
    const std::string chordpro_id = fmt_res.first_item_id;

    // 3. SongSelect (.usr)
    const fs::path usr_path = work / "waymaker.usr";
    {
        std::ofstream f(usr_path);
        f << "[File]\nType=SongSelect Import File\n[S A7115744]\nTitle=Way Maker\nAuthor=Osinachi Kalu Okoro Egbu\n"
          << "CCLI=7115744\nFields=Verse 1/tChorus\nWords=You are here moving in our midst/nI worship You/tWay maker miracle worker\n";
    }
    EXPECT_EQ(prezent_import_format_file(engine, usr_path.string().c_str(), &fmt_res), PREZENT_OK);
    EXPECT_EQ(fmt_res.ok, 1);
    EXPECT_EQ(fmt_res.slides_imported, 2);

    // 4. FreeShow (.show)
    const fs::path freeshow_path = work / "cornerstone.show";
    {
        std::ofstream f(freeshow_path);
        f << "{\"name\":\"Cornerstone\",\"meta\":{\"author\":\"Edward Mote\",\"CCLI\":\"6158927\"},"
          << "\"slides\":{\"s1\":{\"group\":\"Verse 1\",\"items\":[{\"lines\":[{\"text\":[{\"value\":\"My hope is built on nothing less\"}]}]}]}}}";
    }
    EXPECT_EQ(prezent_import_format_file(engine, freeshow_path.string().c_str(), &fmt_res), PREZENT_OK);
    EXPECT_EQ(fmt_res.ok, 1);
    EXPECT_EQ(std::string(fmt_res.format_detected), "FreeShow");

    // 5. OpenLP read-only SQLite (songs.sqlite)
    const fs::path openlp_path = work / "songs.sqlite";
    {
        sqlite3* odb = nullptr;
        EXPECT_EQ(sqlite3_open(openlp_path.string().c_str(), &odb), SQLITE_OK);
        sqlite3_exec(odb,
            "CREATE TABLE songs (id INTEGER PRIMARY KEY, title TEXT, lyrics TEXT, copyright TEXT, ccli_number TEXT);"
            "CREATE TABLE authors (id INTEGER PRIMARY KEY, display_name TEXT);"
            "CREATE TABLE authors_songs (author_id INTEGER, song_id INTEGER);"
            "INSERT INTO authors VALUES (1, 'Keith Getty');"
            "INSERT INTO songs VALUES (1, 'In Christ Alone', '<song><lyrics><verse type=\"v\" label=\"1\"><![CDATA[In Christ alone my hope is found]]></verse></lyrics></song>', '2001 Thankyou Music', '3350395');"
            "INSERT INTO authors_songs VALUES (1, 1);",
            nullptr, nullptr, nullptr);
        sqlite3_close(odb);
    }
    EXPECT_EQ(prezent_import_format_file(engine, openlp_path.string().c_str(), &fmt_res), PREZENT_OK);
    EXPECT_EQ(fmt_res.ok, 1);
    EXPECT_EQ(std::string(fmt_res.format_detected), "OpenLP");

    // 6. PowerPoint (.pptx) ZIP container
    const fs::path pptx_path = work / "SermonNotes.pptx";
    {
        const std::string s1 = "<p:sld><p:cSld><p:spTree><p:sp><p:txBody><a:p><a:r><a:t>Point 1: Walk in Grace</a:t></a:r></a:p></p:txBody></p:sp></p:spTree></p:cSld></p:sld>";
        const std::string s2 = "<p:sld><p:cSld><p:spTree><p:sp><p:txBody><a:p><a:r><a:t>Point 2: Love Your Neighbor</a:t></a:r></a:p></p:txBody></p:sp></p:spTree></p:cSld></p:sld>";
        std::vector<prezent::bundle::ZipEntry> z;
        z.push_back({"ppt/slides/slide1.xml", std::vector<uint8_t>(s1.begin(), s1.end())});
        z.push_back({"ppt/slides/slide2.xml", std::vector<uint8_t>(s2.begin(), s2.end())});
        EXPECT_TRUE(prezent::bundle::write_zip_file(pptx_path.string(), z));
    }
    EXPECT_EQ(prezent_import_format_file(engine, pptx_path.string().c_str(), &fmt_res), PREZENT_OK);
    EXPECT_EQ(fmt_res.ok, 1);
    EXPECT_EQ(fmt_res.slides_imported, 2);
    EXPECT_EQ(std::string(fmt_res.format_detected), "PowerPoint (.pptx)");

    // Verify FTS5 finds imported ChordPro lyrics with chords cleanly stripped!
    PrezentLibraryItemSummary found[8]{};
    EXPECT_TRUE(prezent_search_library_items(engine, "Worship His holy name", found, 8) >= 1);
    EXPECT_TRUE(prezent_search_library_items(engine, "Walk in Grace", found, 8) >= 1);

    // 7. CCLI Usage Auto-Reporting (fire ChordPro song 2x -> 1 deduplicated row with display_count == 2)
    EXPECT_EQ(prezent_fire_slide_live(engine, chordpro_id.c_str(), 0), PREZENT_OK);
    EXPECT_EQ(prezent_fire_slide_live(engine, chordpro_id.c_str(), 0), PREZENT_OK);
    PrezentCcliEntry ccli_rows[16]{};
    const int32_t ccli_n = prezent_list_ccli_usage(engine, ccli_rows, 16);
    EXPECT_EQ(ccli_n, 1);
    EXPECT_EQ(std::string(ccli_rows[0].song_title), "10,000 Reasons");
    EXPECT_EQ(std::string(ccli_rows[0].ccli_number), "6016351");
    EXPECT_EQ(ccli_rows[0].display_count, 2);

    const fs::path csv_report = work / "ccli.csv";
    const fs::path json_report = work / "ccli.json";
    EXPECT_EQ(prezent_export_ccli_report(engine, csv_report.string().c_str(), "csv"), PREZENT_OK);
    EXPECT_EQ(prezent_export_ccli_report(engine, json_report.string().c_str(), "json"), PREZENT_OK);
    {
        std::ifstream cf(csv_report);
        const std::string csv((std::istreambuf_iterator<char>(cf)), std::istreambuf_iterator<char>());
        EXPECT_TRUE(csv.find("6016351") != std::string::npos);
        EXPECT_TRUE(csv.find("\"10,000 Reasons\"") != std::string::npos); // RFC 4180 comma quoting!
    }

    // 8. Portable .pztpkg Self-Contained Bundle Export + Round-Trip Import into fresh Engine
    const fs::path bundle_path = work / "SundayService.pztpkg";
    PrezentBundleResult b_exp{}, b_imp{};
    EXPECT_EQ(prezent_export_pztpkg(engine, bundle_path.string().c_str(), true, &b_exp), PREZENT_OK);
    EXPECT_EQ(b_exp.ok, 1);
    EXPECT_EQ(b_exp.items_count, 3);

    PrezentEngine* clean_engine = prezent_engine_create(":memory:");
    EXPECT_TRUE(clean_engine != nullptr);
    EXPECT_EQ(prezent_import_pztpkg(clean_engine, bundle_path.string().c_str(), (work / "extracted").string().c_str(), &b_imp), PREZENT_OK);
    EXPECT_EQ(b_imp.ok, 1);
    EXPECT_EQ(b_imp.items_count, 3);
    EXPECT_TRUE(b_imp.slides_count >= 5);
    prezent_engine_destroy(clean_engine);

    // 9. Planning Center Services (PCO) OAuth 2.0 PKCE + JSON:API Plan Sync
    char pco_url[1024]{};
    EXPECT_EQ(prezent_build_pco_oauth_url("cid_123", "prezent://oauth/pco", "chal_xyz", "st_99", pco_url, sizeof(pco_url)), PREZENT_OK);
    EXPECT_TRUE(std::string(pco_url).find("code_challenge_method=S256") != std::string::npos);
    EXPECT_TRUE(std::string(pco_url).find("redirect_uri=prezent%3A%2F%2Foauth%2Fpco") != std::string::npos);

    const std::string pco_json = R"JSON({
      "meta": {"plan_title": "Easter Sunday 2026"},
      "data": [
        {"type":"Item","id":"10","attributes":{"title":"Opening Song","item_type":"song"},"relationships":{"song":{"data":{"type":"Song","id":"s1"}},"arrangement":{"data":{"type":"Arrangement","id":"a1"}}}},
        {"type":"Item","id":"11","attributes":{"title":"Welcome & Announcements","item_type":"item","description":"Welcome guests to Easter Worship"}}
      ],
      "included": [
        {"type":"Song","id":"s1","attributes":{"title":"Living Hope","author":"Phil Wickham","ccli_number":7106807}},
        {"type":"Arrangement","id":"a1","attributes":{"lyrics":"{soc}\n[G]Hallelujah praise the [C]One who set me free\n{eoc}"}}
      ]
    })JSON";
    PrezentPcoSyncResult pco_res{};
    EXPECT_EQ(prezent_import_pco_plan_json(engine, pco_json.data(), pco_json.size(), &pco_res), PREZENT_OK);
    EXPECT_EQ(pco_res.ok, 1);
    EXPECT_EQ(pco_res.items_imported, 2);
    EXPECT_EQ(pco_res.songs_imported, 1);
    EXPECT_TRUE(prezent_search_library_items(engine, "set me free", found, 8) >= 1);

    // 10. BYOK Bible APIs (Crossway ESV + API.Bible)
    char byok_url[1024]{};
    EXPECT_EQ(prezent_build_byok_bible_url("esv", "", "John 3:16-17", byok_url, sizeof(byok_url)), PREZENT_OK);
    EXPECT_TRUE(std::string(byok_url).find("api.esv.org/v3/passage/text") != std::string::npos);

    EXPECT_EQ(prezent_build_byok_bible_url("api_bible", "de4e12af7f28f599-02", "John 3:16-17", byok_url, sizeof(byok_url)), PREZENT_OK);
    EXPECT_TRUE(std::string(byok_url).find("JHN.3.16-JHN.3.17") != std::string::npos);

    const std::string esv_json = R"JSON({"canonical":"John 3:16\u201317","passages":["[16] For God so loved the world, that he gave his only Son. [17] For God did not send his Son into the world to condemn the world."]})JSON";
    PrezentBibleImportResult byok_res{};
    EXPECT_EQ(prezent_ingest_byok_bible_json(engine, "esv", "ESV", esv_json.data(), esv_json.size(), &byok_res), PREZENT_OK);
    EXPECT_EQ(byok_res.ok, 1);
    EXPECT_EQ(byok_res.verses_imported, 2);

    const std::string ab_json = R"JSON({"data":{"reference":"Romans 8:28","content":"<p>[28] And we know that for those who love God all things work together for good.</p>"}})JSON";
    EXPECT_EQ(prezent_ingest_byok_bible_json(engine, "api_bible", "ESV", ab_json.data(), ab_json.size(), &byok_res), PREZENT_OK);
    EXPECT_EQ(byok_res.ok, 1);

    char out_ref[128]{}, out_txt[1024]{};
    EXPECT_EQ(prezent_lookup_scripture_text(engine, "ESV", "John 3:16-17", out_ref, sizeof(out_ref), out_txt, sizeof(out_txt)), PREZENT_OK);
    EXPECT_TRUE(std::string(out_txt).find("condemn the world") != std::string::npos);
    EXPECT_EQ(prezent_lookup_scripture_text(engine, "ESV", "Romans 8:28", out_ref, sizeof(out_ref), out_txt, sizeof(out_txt)), PREZENT_OK);
    EXPECT_TRUE(std::string(out_txt).find("work together for good") != std::string::npos);

    prezent_engine_destroy(engine);
    fs::remove_all(work, ec);
}

void test_phase4_fuzz_and_soak_chaos_hardening() {
    namespace fs = std::filesystem;

    // 1. Deterministic Fuzzing across every parser/decoder (zero crashes, zero UB)
    uint32_t rng = 0x51A7C0DEu;
    auto next_byte = [&]() -> uint8_t {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return static_cast<uint8_t>(rng & 0xFFu);
    };

    char rtf_out[256]{};
    size_t rtf_written = 0;
    PrezentScriptureRef sref{};
    for (int iter = 0; iter < 300; ++iter) {
        const size_t len = static_cast<size_t>((next_byte() % 96) + 1);
        std::vector<uint8_t> junk(len);
        for (size_t i = 0; i < len; ++i) junk[i] = next_byte();
        const std::string as_str(reinterpret_cast<const char*>(junk.data()), junk.size());

        (void)prezent_rtf_to_plain_text(as_str.data(), as_str.size(), rtf_out, sizeof(rtf_out), &rtf_written);
        (void)prezent_parse_scripture_ref(as_str.c_str(), &sref);

        prezent::media::HapDecodedFrame hap_out;
        (void)prezent::media::hap_unpack_frame(junk, hap_out);
        std::vector<uint8_t> raw_out;
        (void)prezent::media::snappy_decompress(junk, raw_out);
        (void)prezent::bundle::inflate_raw(junk, raw_out, 4096);
        std::vector<prezent::bundle::ZipEntry> zentries;
        (void)prezent::bundle::read_zip_memory(junk, zentries);

        (void)prezent::importers::parse_openlyrics_xml(as_str);
        (void)prezent::importers::parse_chordpro(as_str);
        (void)prezent::importers::parse_songselect(as_str);
        (void)prezent::importers::parse_freeshow_json(as_str);

        PrezentExtractedWebLyrics fuzzed_web{};
        char fuzzed_lyrics[512]{};
        (void)prezent_extract_lyrics_from_web_html("https://example.org/song", as_str.data(), as_str.size(), &fuzzed_web, fuzzed_lyrics, sizeof(fuzzed_lyrics));
        char fuzzed_fmt[512]{};
        (void)prezent_format_lyrics(as_str.data(), as_str.size(), PREZENT_LYRIC_FMT_CLEAN_ALL, 4, fuzzed_fmt, sizeof(fuzzed_fmt));
    }

    // 2. Rapid Live Show Soak + Abrupt On-Disk WAL Crash-Recovery Test
    const fs::path soak_db = fs::current_path() / "prezent_phase4_soak.sqlite3";
    std::error_code ec;
    fs::remove(soak_db, ec);
    fs::remove(soak_db.string() + "-wal", ec);
    fs::remove(soak_db.string() + "-shm", ec);
    fs::remove(soak_db.string() + ".lock", ec);  // single-instance lock sidecar

    PrezentEngine* engine = prezent_engine_create(soak_db.string().c_str());
    EXPECT_TRUE(engine != nullptr);
    EXPECT_EQ(prezent_seed_demo_data(engine), PREZENT_OK);

    int32_t http_code = 0;
    char http_buf[512]{};
    for (int i = 0; i < 400; ++i) {
        EXPECT_EQ(prezent_fire_slide_live(engine, "item_amazing_grace", i % 2), PREZENT_OK);
        if (i % 20 == 0) {
            EXPECT_EQ(prezent_dispatch_http_request(
                engine, "POST", (i % 40 == 0) ? "/v1/macro/macro_sermon_mode/trigger" : "/v1/macro/macro_worship_mode/trigger",
                &http_code, http_buf, sizeof(http_buf)), PREZENT_OK);
            EXPECT_EQ(http_code, 200);
        }
    }
    EXPECT_EQ(prezent_fire_slide_live(engine, "item_amazing_grace", 1), PREZENT_OK);

    // Simulate crash reopen and verify WAL journal + deduplicated CCLI log
    prezent_engine_destroy(engine);
    PrezentEngine* recovered = prezent_engine_create(soak_db.string().c_str());
    EXPECT_TRUE(recovered != nullptr);
    PrezentRenderSnapshot snap{};
    EXPECT_EQ(prezent_get_render_snapshot(recovered, &snap), PREZENT_OK);
    EXPECT_EQ(std::string(snap.live_item_id), "item_amazing_grace");
    EXPECT_EQ(snap.live_slide_index, 1);

    PrezentCcliEntry ccli[8]{};
    EXPECT_EQ(prezent_list_ccli_usage(recovered, ccli, 8), 1);
    EXPECT_EQ(ccli[0].display_count, 401);

    prezent_engine_destroy(recovered);
    fs::remove(soak_db, ec);
    fs::remove(soak_db.string() + "-wal", ec);
    fs::remove(soak_db.string() + "-shm", ec);
    fs::remove(soak_db.string() + ".lock", ec);  // single-instance lock sidecar
}

void test_phase5_edge_blend_recording_captions_rtl_i18n_and_plugin_sdk() {
    PrezentEngine* engine = prezent_engine_create(":memory:");
    EXPECT_TRUE(engine != nullptr);
    EXPECT_EQ(prezent_seed_demo_data(engine), PREZENT_OK);

    // 1. Multi-Projector Edge Blending, Corner-Pin Warping & LED Pixel Mapping
    PrezentScreenWarpConfig warp{};
    EXPECT_EQ(prezent_get_screen_warp(engine, "screen_main", &warp), PREZENT_OK);
    EXPECT_TRUE(warp.tr_x > 0.99f && warp.blend_gamma > 2.1f && warp.led_crop_w > 0.99f);

    warp.tl_x = 0.04f;
    warp.blend_left = 0.20f;
    warp.blend_right = 0.20f;
    warp.led_crop_x = 0.50f;
    warp.led_crop_w = 0.50f;
    EXPECT_EQ(prezent_set_screen_warp(engine, &warp), PREZENT_OK);

    PrezentScreenWarpConfig loaded{};
    EXPECT_EQ(prezent_get_screen_warp(engine, "screen_main", &loaded), PREZENT_OK);
    EXPECT_TRUE(loaded.blend_left > 0.19f && loaded.led_crop_x > 0.49f);

    // Perceptual gamma edge blend math: 0.0 at edge, smooth mid-ramp, 1.0 in center!
    EXPECT_TRUE(prezent::production::compute_edge_blend_alpha(0.0f, 0.5f, loaded) < 0.01f);
    const float mid_blend = prezent::production::compute_edge_blend_alpha(0.10f, 0.5f, loaded);
    EXPECT_TRUE(mid_blend > 0.40f && mid_blend < 0.85f);
    EXPECT_TRUE(prezent::production::compute_edge_blend_alpha(0.50f, 0.5f, loaded) > 0.99f);

    float wx = 0.0f, wy = 0.0f;
    prezent::production::map_corner_pin_position(0.0f, 0.0f, loaded, wx, wy);
    EXPECT_TRUE(wx > 0.035f && wx < 0.045f);
    EXPECT_EQ(prezent_reset_screen_warp(engine, "screen_main"), PREZENT_OK);

    // 2. Local Hardware Program Recording & RTMP Stream State
    EXPECT_EQ(prezent_start_program_recording(engine, "/tmp/prezent_test_prog.mp4", 10000, true), PREZENT_OK);
    EXPECT_EQ(prezent_report_recorded_frame(engine), PREZENT_OK);
    EXPECT_EQ(prezent_report_recorded_frame(engine), PREZENT_OK);
    EXPECT_EQ(prezent_set_rtmp_stream(engine, true, "rtmp://a.rtmp.youtube.com/live2/test", 6000), PREZENT_OK);
    EXPECT_EQ(prezent_set_rtmp_stream(engine, true, "http://invalid-scheme", 6000), PREZENT_ERR_INVALID_ARG);

    PrezentProductionStatus prod{};
    EXPECT_EQ(prezent_get_production_status(engine, &prod), PREZENT_OK);
    EXPECT_EQ(prod.is_recording, 1);
    EXPECT_EQ(prod.use_hevc, 1);
    EXPECT_EQ(prod.recorded_frames, 2u);
    EXPECT_EQ(prod.is_streaming_rtmp, 1);
    EXPECT_EQ(prezent_stop_program_recording(engine), PREZENT_OK);

    // 3. Full i18n Localization + Automatic Arabic/Hebrew RTL Detection & HarfBuzz Shaping
    EXPECT_EQ(prezent_set_locale(engine, "es"), PREZENT_OK);
    char tr_buf[128]{};
    EXPECT_EQ(prezent_translate_ui_key(engine, "go_live", tr_buf, sizeof(tr_buf)), PREZENT_OK);
    EXPECT_EQ(std::string(tr_buf), "En Vivo");

    EXPECT_EQ(prezent_set_locale(engine, "ar"), PREZENT_OK);
    EXPECT_EQ(prezent_get_production_status(engine, &prod), PREZENT_OK);
    EXPECT_EQ(prod.locale_is_rtl, 1);
    EXPECT_EQ(prezent_translate_ui_key(engine, "live_captions", tr_buf, sizeof(tr_buf)), PREZENT_OK);
    EXPECT_TRUE(prezent::production::contains_rtl_script(tr_buf));
    EXPECT_TRUE(prezent::production::contains_rtl_script("\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D")); // Hebrew "Shalom"
    EXPECT_TRUE(!prezent::production::contains_rtl_script("Amazing Grace"));

    // 4. Live Captions + REAL Compiled Native C ABI Plugin Dynamic Load & Two-Way Callback!
    EXPECT_EQ(prezent_set_live_captions_enabled(engine, true), PREZENT_OK);
    EXPECT_EQ(prezent_push_live_caption(engine, "Welcome to Sunday service.", true), PREZENT_OK);
    EXPECT_EQ(prezent_get_production_status(engine, &prod), PREZENT_OK);
    EXPECT_EQ(std::string(prod.active_caption_text), "Welcome to Sunday service.");

#ifdef PREZENT_SAMPLE_PLUGIN_PATH
    EXPECT_EQ(prezent_load_plugin(engine, PREZENT_SAMPLE_PLUGIN_PATH), PREZENT_OK);
    PrezentPluginSummary plugins[4]{};
    EXPECT_EQ(prezent_list_plugins(engine, plugins, 4), 1);
    EXPECT_EQ(std::string(plugins[0].id), "org.prezent.sample.caption_echo");

    // Fire slide -> plugin receives PREZENT_PLUGIN_EVENT_SLIDE_CHANGED -> plugin calls host->push_live_caption()!
    EXPECT_EQ(prezent_fire_slide_live(engine, "item_amazing_grace", 0), PREZENT_OK);
    EXPECT_EQ(prezent_list_plugins(engine, plugins, 4), 1);
    EXPECT_EQ(plugins[0].events_received, 1u);

    EXPECT_EQ(prezent_get_production_status(engine, &prod), PREZENT_OK);
    EXPECT_TRUE(std::string(prod.active_caption_text).find("[Plugin]") != std::string::npos);

    // Live Caption also propagates cleanly into Layer 7 of RenderSnapshot when no alert overrides it!
    PrezentRenderSnapshot snap{};
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_TRUE(std::string(snap.active_message_text).find("[Plugin]") != std::string::npos);
#endif

    // Verify /v1/production OpenAPI endpoint
    int32_t http_code = 0;
    char body[2048]{};
    EXPECT_EQ(prezent_dispatch_http_request(engine, "GET", "/v1/production", &http_code, body, sizeof(body)), PREZENT_OK);
    EXPECT_EQ(http_code, 200);
    EXPECT_TRUE(std::string(body).find("\"loaded_plugins\":1") != std::string::npos);

    prezent_engine_destroy(engine);
}

void test_songselect_dropin_lrclib_hymnary_and_offline_hymnal() {
    PrezentEngine* engine = prezent_engine_create(":memory:");
    EXPECT_TRUE(engine != nullptr);
    EXPECT_EQ(prezent_seed_demo_data(engine), PREZENT_OK);

    // 1. Smart SongSelect Clipboard Paste (real SongSelect copy format with 7-line verse auto-pagination & footer stripping!)
    const std::string ss_clipboard =
        "Goodness of God\n\n"
        "Verse 1\n"
        "I love You Lord\n"
        "Oh Your mercy never fails me\n"
        "All my days\n"
        "I've been held in Your hands\n"
        "From the moment that I wake up\n"
        "Until I lay my head\n"
        "I will sing of the goodness of God\n\n"
        "Chorus\n"
        "All my life You have been faithful\n"
        "All my life You have been so so good\n"
        "With every breath that I am able\n"
        "I will sing of the goodness of God\n\n"
        "CCLI Song # 7117726\n"
        "Ben Fielding | Brian Johnson | Ed Cash | Jason Ingram | Jenn Johnson\n"
        "© 2018 Bethel Music Publishing\n"
        "For use solely with the SongSelect Terms of Use. All rights reserved. www.ccli.com\n"
        "CCLI License # 999999\n";

    PrezentSmartPastePreview prev{};
    EXPECT_EQ(prezent_inspect_smart_paste(ss_clipboard.data(), ss_clipboard.size(), &prev), PREZENT_OK);
    EXPECT_EQ(prev.detected, 1);
    EXPECT_EQ(std::string(prev.format_kind), "SongSelect");
    EXPECT_EQ(std::string(prev.title), "Goodness of God");
    EXPECT_EQ(std::string(prev.ccli_number), "7117726");
    EXPECT_TRUE(std::string(prev.author).find("Jenn Johnson") != std::string::npos);
    EXPECT_EQ(prev.estimated_slides, 3); // 7-line Verse 1 paginated to 2 slides + 1 Chorus slide!

    PrezentFormatImportResult imp_res{};
    EXPECT_EQ(prezent_import_smart_paste(engine, ss_clipboard.data(), ss_clipboard.size(), true, &imp_res), PREZENT_OK);
    EXPECT_EQ(imp_res.ok, 1);
    EXPECT_EQ(imp_res.slides_imported, 3);
    EXPECT_EQ(prezent_get_schedule_item_count(engine), 4);

    // Fire imported SongSelect song -> verify CCLI #7117726 auto-logs in CCLI Usage Reporter!
    EXPECT_EQ(prezent_fire_slide_live(engine, imp_res.first_item_id, 0), PREZENT_OK);
    PrezentCcliEntry ccli[4]{};
    EXPECT_EQ(prezent_list_ccli_usage(engine, ccli, 4), 1);
    EXPECT_EQ(std::string(ccli[0].ccli_number), "7117726");

    // 2. LRCLIB Free Online Search URL + JSON Parser + Slide Import
    char url_buf[512]{};
    EXPECT_EQ(prezent_build_online_song_search_url("lrclib", "Way Maker Sinach", url_buf, sizeof(url_buf)), PREZENT_OK);
    EXPECT_EQ(std::string(url_buf), "https://lrclib.net/api/search?q=Way+Maker+Sinach");

    const std::string lrclib_json = R"JSON([
      {"id": 9012, "trackName": "Way Maker", "artistName": "Sinach",
       "plainLyrics": "You are here moving in our midst\nI worship You\n\nWay maker miracle worker\nPromise keeper light in the darkness"}
    ])JSON";
    PrezentOnlineSongHit hits[8]{};
    const int32_t hn = prezent_parse_online_song_search_json("lrclib", lrclib_json.data(), lrclib_json.size(), hits, 8);
    EXPECT_EQ(hn, 1);
    EXPECT_EQ(std::string(hits[0].title), "Way Maker");
    EXPECT_EQ(std::string(hits[0].author), "Sinach");

    char imported_id[64]{};
    EXPECT_EQ(prezent_import_online_song_hit(engine, &hits[0], true, imported_id, sizeof(imported_id)), PREZENT_OK);
    EXPECT_EQ(prezent_get_item_slide_count(engine, imported_id), 2);
    EXPECT_EQ(prezent_get_schedule_item_count(engine), 5);

    // 3. Hymnary.org Scripture-Linked Hymn Search URL + JSON Parser
    EXPECT_EQ(prezent_build_online_song_search_url("hymnary", "John 3:16", url_buf, sizeof(url_buf)), PREZENT_OK);
    EXPECT_TRUE(std::string(url_buf).find("hymnary.org/api/scripture?reference=John+3%3A16") != std::string::npos);

    const std::string hymnary_json = R"JSON({
      "To God Be the Glory": {"author": "Fanny J. Crosby", "text link": "https://hymnary.org/text/to_god_be_the_glory", "number of hymnals": "412"}
    })JSON";
    const int32_t hym_n = prezent_parse_online_song_search_json("hymnary", hymnary_json.data(), hymnary_json.size(), hits, 8);
    EXPECT_EQ(hym_n, 1);
    EXPECT_EQ(std::string(hits[0].title), "To God Be the Glory");
    EXPECT_EQ(hits[0].is_public_domain, 1);

    // 4. Built-In Offline Public-Domain Hymnal (the Open Hymnal's public-domain hymns + 10 more, idempotent)
    int32_t added1 = 0, added2 = 0;
    EXPECT_EQ(prezent_seed_public_domain_hymnal(engine, &added1), PREZENT_OK);
    EXPECT_TRUE(added1 >= 270);
    EXPECT_EQ(prezent_seed_public_domain_hymnal(engine, &added2), PREZENT_OK);
    EXPECT_EQ(added2, 0); // Strictly idempotent!

    PrezentLibraryItemSummary lib[8]{};
    EXPECT_TRUE(prezent_search_library_items(engine, "Ebenezer", lib, 8) >= 1);
    EXPECT_EQ(std::string(lib[0].title), "Come Thou Fount Of Every Blessing");
    EXPECT_EQ(std::string(lib[0].source_origin), "public_domain");

    prezent_engine_destroy(engine);
}

void test_first_class_bible_translations_esv_niv_nlt_nasb() {
    PrezentEngine* engine = prezent_engine_create(":memory:");
    EXPECT_TRUE(engine != nullptr);
    EXPECT_EQ(prezent_seed_demo_data(engine), PREZENT_OK);

    // 1. Canonical translation registry must expose BSB, ESV, NIV, NLT, NASB, WEB, KJV
    PrezentBibleTranslationSummary bibles[16]{};
    const int32_t count = prezent_list_bible_translations(engine, bibles, 16);
    EXPECT_TRUE(count >= 7);

    bool has_esv = false, has_niv = false, has_nlt = false, has_nasb = false, has_bsb = false;
    for (int32_t i = 0; i < count; ++i) {
        const std::string abb(bibles[i].abbreviation);
        if (abb == "BSB") { has_bsb = true; EXPECT_TRUE(bibles[i].cached_verse_count > 0); }
        if (abb == "ESV") { has_esv = true; EXPECT_EQ(std::string(bibles[i].provider), "esv"); }
        if (abb == "NIV") {
            has_niv = true;
            EXPECT_EQ(std::string(bibles[i].provider), "api_bible");
            EXPECT_EQ(std::string(bibles[i].default_api_bible_id), "78a9f6124f344018-01");
        }
        if (abb == "NLT") {
            has_nlt = true;
            EXPECT_EQ(std::string(bibles[i].provider), "nlt");
            EXPECT_EQ(bibles[i].requires_api_key, 0);
        }
        if (abb == "NASB") {
            has_nasb = true;
            EXPECT_EQ(std::string(bibles[i].provider), "api_bible");
            EXPECT_EQ(std::string(bibles[i].default_api_bible_id), "a761ca71e0b3ddcf-01");
        }
    }
    EXPECT_TRUE(has_bsb && has_esv && has_niv && has_nlt && has_nasb);

    // 2. Official URL builders for NLT (Tyndale), NIV & NASB (API.Bible auto-ID resolution), and ESV
    char url[1024]{};
    EXPECT_EQ(prezent_build_byok_bible_url("nlt", "", "John 3:16-17", url, sizeof(url)), PREZENT_OK);
    EXPECT_EQ(std::string(url), "https://api.nlt.to/api/passages?ref=John.3.16-17&version=NLT&key=TEST");

    EXPECT_EQ(prezent_build_byok_bible_url("nlt", "MYKEY", "1 Cor 13:4-5", url, sizeof(url)), PREZENT_OK);
    EXPECT_TRUE(std::string(url).find("ref=1%20Corinthians.13.4-5&version=NLT&key=MYKEY") != std::string::npos);

    EXPECT_EQ(prezent_build_byok_bible_url("api_bible", "NIV", "John 3:16-17", url, sizeof(url)), PREZENT_OK);
    EXPECT_TRUE(std::string(url).find("rest.api.bible/v1/bibles/78a9f6124f344018-01/passages/JHN.3.16-JHN.3.17") != std::string::npos);

    EXPECT_EQ(prezent_build_byok_bible_url("api_bible", "NASB", "Ps 23:1", url, sizeof(url)), PREZENT_OK);
    EXPECT_TRUE(std::string(url).find("rest.api.bible/v1/bibles/a761ca71e0b3ddcf-01/passages/PSA.23.1") != std::string::npos);

    // 3. Tyndale NLT HTML ingestion (<verse_export> + footnote stripping)
    const std::string nlt_html =
        "<section><h2 class=\"bk_ch_vs_header\">John 3:16-17, NLT</h2>"
        "<verse_export orig=\"jhn_3_16\" bk=\"John\" ch=\"3\" vn=\"16\">"
        "<p><span class=\"vn\">16</span>&ldquo;For this is how God loved the world: He gave<a class=\"a-tn\">*</a><span class=\"tn\">Or For God loved the world so much</span> his one and only Son.&rdquo;</p>"
        "</verse_export>"
        "<verse_export orig=\"jhn_3_17\" bk=\"John\" ch=\"3\" vn=\"17\">"
        "<p><span class=\"vn\">17</span>God sent his Son into the world not to judge the world.</p>"
        "</verse_export></section>";
    PrezentBibleImportResult res{};
    EXPECT_EQ(prezent_ingest_byok_bible_json(engine, "nlt", "NLT", nlt_html.data(), nlt_html.size(), &res), PREZENT_OK);
    EXPECT_EQ(res.ok, 1);
    EXPECT_EQ(res.verses_imported, 2);

    char out_ref[128]{}, out_txt[1024]{};
    EXPECT_EQ(prezent_lookup_scripture_text(engine, "NLT", "jn 3:16-17", out_ref, sizeof(out_ref), out_txt, sizeof(out_txt)), PREZENT_OK);
    EXPECT_TRUE(std::string(out_txt).find("one and only Son") != std::string::npos);
    EXPECT_TRUE(std::string(out_txt).find("so much") == std::string::npos); // Footnote stripped cleanly!

    // 4. API.Bible NIV & NASB ingestion
    const std::string niv_json = R"JSON({"data":{"reference":"Psalm 23:1","content":"<p>[1] The LORD is my shepherd, I lack nothing.</p>"}})JSON";
    EXPECT_EQ(prezent_ingest_byok_bible_json(engine, "api_bible", "NIV", niv_json.data(), niv_json.size(), &res), PREZENT_OK);
    EXPECT_EQ(res.ok, 1);
    EXPECT_EQ(prezent_lookup_scripture_text(engine, "NIV", "ps 23:1", out_ref, sizeof(out_ref), out_txt, sizeof(out_txt)), PREZENT_OK);
    EXPECT_TRUE(std::string(out_txt).find("I lack nothing") != std::string::npos);

    const std::string nasb_json = R"JSON({"data":{"reference":"Psalm 23:1","content":"<p>[1] The LORD is my shepherd, I will not be in need.</p>"}})JSON";
    EXPECT_EQ(prezent_ingest_byok_bible_json(engine, "api_bible", "NASB", nasb_json.data(), nasb_json.size(), &res), PREZENT_OK);
    EXPECT_EQ(res.ok, 1);
    EXPECT_EQ(prezent_lookup_scripture_text(engine, "NASB", "ps 23:1", out_ref, sizeof(out_ref), out_txt, sizeof(out_txt)), PREZENT_OK);
    EXPECT_TRUE(std::string(out_txt).find("will not be in need") != std::string::npos);

    // 5. Smart Scripture Paste (plain unbracketed inline verse numbers) into NIV + schedule insertion
    const std::string pasted =
        "John 3:16-17\n"
        "16 For God so loved the world that he gave his one and only Son. "
        "17 For God did not send his Son into the world to condemn the world.\n";
    EXPECT_EQ(prezent_ingest_scripture_paste(engine, "NIV", "", pasted.data(), pasted.size(), &res), PREZENT_OK);
    EXPECT_EQ(res.ok, 1);
    EXPECT_EQ(res.verses_imported, 2);

    char item_id[64]{};
    EXPECT_EQ(prezent_add_scripture_to_schedule(engine, "NIV", "John 3:16-17", -1, item_id, sizeof(item_id)), PREZENT_OK);
    EXPECT_EQ(prezent_get_item_slide_count(engine, item_id), 2);

    // 6. Verify cached_verse_count updates live in registry
    const int32_t count2 = prezent_list_bible_translations(engine, bibles, 16);
    int32_t nlt_cached = 0, niv_cached = 0, nasb_cached = 0;
    for (int32_t i = 0; i < count2; ++i) {
        if (std::string(bibles[i].abbreviation) == "NLT") nlt_cached = bibles[i].cached_verse_count;
        if (std::string(bibles[i].abbreviation) == "NIV") niv_cached = bibles[i].cached_verse_count;
        if (std::string(bibles[i].abbreviation) == "NASB") nasb_cached = bibles[i].cached_verse_count;
    }
    EXPECT_EQ(nlt_cached, 2);
    EXPECT_EQ(niv_cached, 3);
    EXPECT_EQ(nasb_cached, 1);

    prezent_engine_destroy(engine);
}

void test_web_url_lyric_extractor_and_lyric_editor() {
    PrezentEngine* engine = prezent_engine_create(":memory:");
    EXPECT_TRUE(engine != nullptr);
    EXPECT_EQ(prezent_seed_demo_data(engine), PREZENT_OK);

    // 1. Public URL Validator & SSRF / Scheme Guard
    char norm[512]{};
    EXPECT_EQ(prezent_validate_public_url("https://hymnary.org/text/be_thou_my_vision", norm, sizeof(norm)), PREZENT_OK);
    EXPECT_EQ(std::string(norm), "https://hymnary.org/text/be_thou_my_vision");
    EXPECT_EQ(prezent_validate_public_url("hymnary.org/text/amazing_grace", norm, sizeof(norm)), PREZENT_OK);
    EXPECT_EQ(std::string(norm), "https://hymnary.org/text/amazing_grace");
    EXPECT_EQ(prezent_validate_public_url("file:///etc/passwd", norm, sizeof(norm)), PREZENT_ERR_INVALID_ARG);
    EXPECT_EQ(prezent_validate_public_url("javascript:alert(1)", norm, sizeof(norm)), PREZENT_ERR_INVALID_ARG);
    EXPECT_EQ(prezent_validate_public_url("http://127.0.0.1:8080/local", norm, sizeof(norm)), PREZENT_ERR_INVALID_ARG);
    EXPECT_EQ(prezent_validate_public_url("http://localhost/admin", norm, sizeof(norm)), PREZENT_ERR_INVALID_ARG);
    EXPECT_EQ(prezent_validate_public_url("http://192.168.1.5/song", norm, sizeof(norm)), PREZENT_ERR_INVALID_ARG);

    // 2. Strategy 1: Schema.org JSON-LD MusicComposition page
    const std::string jsonld_html = R"HTML(
      <!doctype html><html><head>
        <title>Be Thou My Vision | Hymnary.org</title>
        <script type="application/ld+json">
          {"@type":"MusicComposition","name":"Be Thou My Vision","byArtist":{"@type":"Person","name":"Eleanor Hull"},
           "lyrics":{"@type":"CreativeWork","text":"[Verse 1]\nBe Thou my vision, O Lord of my heart;\nNaught be all else to me, save that Thou art.\n\n[Verse 2]\nBe Thou my wisdom, and Thou my true word;\nI ever with Thee and Thou with me, Lord."}}
        </script>
      </head><body><nav><a href="/">Home</a></nav></body></html>
    )HTML";
    PrezentExtractedWebLyrics ex{};
    char ex_lyrics[16384]{};
    EXPECT_EQ(prezent_extract_lyrics_from_web_html("https://hymnary.org/text/be_thou_my_vision", jsonld_html.data(), jsonld_html.size(), &ex, ex_lyrics, sizeof(ex_lyrics)), PREZENT_OK);
    EXPECT_EQ(ex.ok, 1);
    EXPECT_EQ(ex.blocked_by_captcha, 0);
    EXPECT_EQ(std::string(ex.title), "Be Thou My Vision");
    EXPECT_EQ(std::string(ex.author), "Eleanor Hull");
    EXPECT_EQ(std::string(ex.source_host), "hymnary.org");
    EXPECT_TRUE(std::string(ex_lyrics).find("Verse 1\nBe Thou my vision") != std::string::npos);

    // 3. Strategy 2: Multi-container Genius-style data-lyrics-container + Embed/noise stripping
    const std::string genius_html = R"HTML(
      <html><head><title>Phil Wickham - Living Hope | Genius Lyrics</title></head>
      <body>
        <nav><a href="/charts">Top Songs</a> <a href="/login">Sign In</a></nav>
        <div data-lyrics-container="true">
          [Verse 1: Phil Wickham]<br/>
          How great the chasm that lay between us<br/>
          How high the mountain I could not climb<br/>
          In desperation I turned to heaven<br/>
          And spoke Your name into the night
        </div>
        <div data-lyrics-container="true">
          You might also like<br/>
          [Chorus]<br/>
          <span>Hallelujah, praise the One who set me free</span><br/>
          Hallelujah, death has lost its grip on me42Embed
        </div>
        <footer>CCLI Song # 7106807 • © 2017 Phil Wickham Music</footer>
      </body></html>
    )HTML";
    EXPECT_EQ(prezent_extract_lyrics_from_web_html("https://genius.com/Phil-wickham-living-hope-lyrics", genius_html.data(), genius_html.size(), &ex, ex_lyrics, sizeof(ex_lyrics)), PREZENT_OK);
    EXPECT_EQ(ex.ok, 1);
    EXPECT_EQ(std::string(ex.title), "Living Hope");
    EXPECT_EQ(std::string(ex.author), "Phil Wickham");
    EXPECT_EQ(std::string(ex.ccli_number), "7106807");
    EXPECT_TRUE(std::string(ex_lyrics).find("Verse 1\nHow great the chasm that lay between us\nHow high the mountain") != std::string::npos);
    EXPECT_TRUE(std::string(ex_lyrics).find("grip on me") != std::string::npos);
    EXPECT_TRUE(std::string(ex_lyrics).find("42Embed") == std::string::npos);
    EXPECT_TRUE(std::string(ex_lyrics).find("You might also like") == std::string::npos);

    // 4. Strategy 4: Generic Lyric-Density Heuristic (no semantic class, strips nav/footer)
    const std::string blog_html = R"HTML(
      <html><head><title>Holy Forever - Chris Tomlin</title></head>
      <body>
        <header><nav><a href="/">Home</a><a href="/songs">Songs</a><a href="/about">About</a></nav></header>
        <article>
          <div>
            A thousand generations falling down in worship<br>
            To sing the song of ages to the Lamb<br>
            And all who&#39;ve gone before us and all who will believe<br>
            Will sing the song of ages to the Lamb<br><br>
            Your name is the highest<br>
            Your name is the greatest<br>
            Your name stands above them all
          </div>
        </article>
        <footer>Privacy Policy • Terms of Use • All Rights Reserved</footer>
      </body></html>
    )HTML";
    EXPECT_EQ(prezent_extract_lyrics_from_web_html("https://worshipblog.example.org/holy-forever", blog_html.data(), blog_html.size(), &ex, ex_lyrics, sizeof(ex_lyrics)), PREZENT_OK);
    EXPECT_EQ(ex.ok, 1);
    EXPECT_TRUE(std::string(ex_lyrics).find("all who've gone before us") != std::string::npos);
    EXPECT_TRUE(std::string(ex_lyrics).find("Privacy Policy") == std::string::npos);

    // 5. Honest CAPTCHA / Cloudflare Bot-Wall Detection (never bypasses)
    const std::string captcha_html = "<html><head><title>Just a moment...</title></head><body><div id=\"cf-browser-verification\">Checking your browser before accessing</div></body></html>";
    EXPECT_EQ(prezent_extract_lyrics_from_web_html("https://protected.example.com/lyrics", captcha_html.data(), captcha_html.size(), &ex, ex_lyrics, sizeof(ex_lyrics)), PREZENT_ERR_PARSE);
    EXPECT_EQ(ex.ok, 0);
    EXPECT_EQ(ex.blocked_by_captcha, 1);

    // 6. Lyric Editor Formatter (strip overhead chords + inline [G] chords, normalize sections, clean punctuation, capitalize, reflow to 2 lines/slide!)
    const std::string messy_lyrics =
        "[V1:]\n"
        "G        D/F#        Em7       Cadd9\n"
        "a mighty fortress is our God,\n"
        "[G]a bulwark never [C]failing;\n"
        "our helper He amid the flood,\n"
        "of mortal ills prevailing!\n"
        "CHORUS:\n"
        "Am  F  C  G\n"
        "lord Sabaoth His name?\n";
    char formatted[4096]{};
    EXPECT_EQ(prezent_format_lyrics(messy_lyrics.data(), messy_lyrics.size(), PREZENT_LYRIC_FMT_CLEAN_ALL, 2, formatted, sizeof(formatted)), PREZENT_OK);
    const std::string fmt_s(formatted);
    EXPECT_TRUE(fmt_s.find("Verse 1\nA mighty fortress is our God\nA bulwark never failing\n\nOur helper He amid the flood\nOf mortal ills prevailing!") != std::string::npos);
    EXPECT_TRUE(fmt_s.find("Chorus\nLord Sabaoth His name?") != std::string::npos);
    EXPECT_TRUE(fmt_s.find("Cadd9") == std::string::npos);
    EXPECT_TRUE(fmt_s.find("[G]") == std::string::npos);

    // 7. Save Edited Song to SQLite + Active Schedule with 2 lines/slide & verify CCLI auto-report
    char new_id[64]{};
    EXPECT_EQ(prezent_save_edited_song(
        engine, "A Mighty Fortress", "Martin Luther", "Public Domain", "42964",
        "hymnary.org", formatted, 2, true, new_id, sizeof(new_id)), PREZENT_OK);
    EXPECT_TRUE(std::strlen(new_id) > 0);
    EXPECT_EQ(prezent_get_item_slide_count(engine, new_id), 3); // 2 lines + 2 lines + 1 chorus line = 3 slides!

    EXPECT_EQ(prezent_fire_slide_live(engine, new_id, 0), PREZENT_OK);
    PrezentCcliEntry ccli[4]{};
    EXPECT_EQ(prezent_list_ccli_usage(engine, ccli, 4), 1);
    EXPECT_EQ(std::string(ccli[0].ccli_number), "42964");

    prezent_engine_destroy(engine);
}

void test_schedule_drag_drop_reorder_stress() {
    PrezentEngine* engine = prezent_engine_create(":memory:");
    EXPECT_TRUE(engine != nullptr);
    EXPECT_EQ(prezent_seed_demo_data(engine), PREZENT_OK);

    auto read_titles = [&]() -> std::vector<std::string> {
        const int32_t n = prezent_get_schedule_item_count(engine);
        std::vector<std::string> out;
        for (int32_t i = 0; i < n; ++i) {
            char id[64]{}, title[256]{}, kind[32]{};
            EXPECT_EQ(prezent_get_schedule_item_summary(engine, i, id, sizeof(id), title, sizeof(title), kind, sizeof(kind)), PREZENT_OK);
            out.emplace_back(title);
        }
        return out;
    };

    // Baseline seeded order: [Sunday Welcome, Amazing Grace, Be Thou My Vision]
    auto t0 = read_titles();
    EXPECT_EQ(t0.size(), 3u);
    EXPECT_EQ(t0[0], "Sunday Welcome");
    EXPECT_EQ(t0[1], "Amazing Grace");
    EXPECT_EQ(t0[2], "Be Thou My Vision");

    // 1. Reorder immediately without prior add (verifies active_schedule_id guard!)
    // Move last -> first (2 -> 0)
    EXPECT_EQ(prezent_reorder_schedule_item(engine, 2, 0), PREZENT_OK);
    auto t1 = read_titles();
    EXPECT_EQ(t1[0], "Be Thou My Vision");
    EXPECT_EQ(t1[1], "Sunday Welcome");
    EXPECT_EQ(t1[2], "Amazing Grace");

    // 2. Move first -> last (0 -> 2)
    EXPECT_EQ(prezent_reorder_schedule_item(engine, 0, 2), PREZENT_OK);
    auto t2 = read_titles();
    EXPECT_EQ(t2[0], "Sunday Welcome");
    EXPECT_EQ(t2[1], "Amazing Grace");
    EXPECT_EQ(t2[2], "Be Thou My Vision");

    // 3. No-op move (1 -> 1) succeeds and preserves order
    EXPECT_EQ(prezent_reorder_schedule_item(engine, 1, 1), PREZENT_OK);
    EXPECT_EQ(read_titles()[1], "Amazing Grace");

    // 4. Out-of-bounds move fails cleanly without mutating schedule
    EXPECT_TRUE(prezent_reorder_schedule_item(engine, -1, 0) != PREZENT_OK);
    EXPECT_TRUE(prezent_reorder_schedule_item(engine, 0, 99) != PREZENT_OK);
    EXPECT_EQ(read_titles().size(), 3u);

    // 5. Drop Scripture directly into middle slot (index 1)
    char scr_id[64]{};
    EXPECT_EQ(prezent_add_scripture_to_schedule(engine, "BSB", "John 3:16", 1, scr_id, sizeof(scr_id)), PREZENT_OK);
    auto t3 = read_titles();
    EXPECT_EQ(t3.size(), 4u);
    EXPECT_EQ(t3[0], "Sunday Welcome");
    EXPECT_TRUE(t3[1].find("John 3:16") != std::string::npos);
    EXPECT_EQ(t3[2], "Amazing Grace");
    EXPECT_EQ(t3[3], "Be Thou My Vision");

    // 6. Drop duplicate song ("Amazing Grace") at index 0 & reorder safely
    EXPECT_EQ(prezent_add_item_to_schedule(engine, "item_amazing_grace", 0), PREZENT_OK);
    auto t4 = read_titles();
    EXPECT_EQ(t4.size(), 5u);
    EXPECT_EQ(t4[0], "Amazing Grace");
    EXPECT_EQ(t4[1], "Sunday Welcome");
    EXPECT_TRUE(t4[2].find("John 3:16") != std::string::npos);
    EXPECT_EQ(t4[3], "Amazing Grace");
    EXPECT_EQ(t4[4], "Be Thou My Vision");

    // Move first Amazing Grace (0) -> slot 4 (end) while second Amazing Grace remains untouched
    EXPECT_EQ(prezent_reorder_schedule_item(engine, 0, 4), PREZENT_OK);
    auto t5 = read_titles();
    EXPECT_EQ(t5[0], "Sunday Welcome");
    EXPECT_TRUE(t5[1].find("John 3:16") != std::string::npos);
    EXPECT_EQ(t5[2], "Amazing Grace");
    EXPECT_EQ(t5[3], "Be Thou My Vision");
    EXPECT_EQ(t5[4], "Amazing Grace");

    // 7. Remove middle item (index 1 = John 3:16) and verify compaction
    EXPECT_EQ(prezent_remove_schedule_item(engine, 1), PREZENT_OK);
    auto t6 = read_titles();
    EXPECT_EQ(t6.size(), 4u);
    EXPECT_EQ(t6[0], "Sunday Welcome");
    EXPECT_EQ(t6[1], "Amazing Grace");
    EXPECT_EQ(t6[2], "Be Thou My Vision");
    EXPECT_EQ(t6[3], "Amazing Grace");

    prezent_engine_destroy(engine);
}

void test_powerpoint_visual_notes_and_presentation() {
    namespace fs = std::filesystem;
    const fs::path work = fs::temp_directory_path() / "prezent_pptx_visual_test";
    std::error_code ec;
    fs::remove_all(work, ec);
    fs::create_directories(work, ec);

    const fs::path pptx_path = work / "EasterMessage.pptx";
    auto bytes_of = [](std::string_view s) {
        return std::vector<uint8_t>(s.begin(), s.end());
    };
    // Minimal 1x1 PNG bytes for embedded slide graphic testing
    const std::vector<uint8_t> dummy_png = {
        0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A,
        0x00, 0x00, 0x00, 0x0D, 'I', 'H', 'D', 'R',
        0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01,
        0x08, 0x06, 0x00, 0x00, 0x00, 0x1F, 0x15, 0xC4, 0x89
    };

    std::vector<prezent::bundle::ZipEntry> z;
    z.push_back({"docProps/core.xml", bytes_of("<cp:coreProperties><dc:title>Easter Sermon Deck</dc:title><dc:creator>Pastor Mike</dc:creator></cp:coreProperties>")});
    // Author order puts slide2 FIRST, slide1 SECOND, slide3 (image-only graphic) THIRD!
    z.push_back({"ppt/presentation.xml", bytes_of(
        "<p:presentation><p:sldIdLst>"
        "<p:sldId id=\"256\" r:id=\"rId2\"/>"
        "<p:sldId id=\"257\" r:id=\"rId1\"/>"
        "<p:sldId id=\"258\" r:id=\"rId3\"/>"
        "</p:sldIdLst></p:presentation>")});
    z.push_back({"ppt/_rels/presentation.xml.rels", bytes_of(
        "<Relationships>"
        "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/slide\" Target=\"slides/slide1.xml\"/>"
        "<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/slide\" Target=\"slides/slide2.xml\"/>"
        "<Relationship Id=\"rId3\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/slide\" Target=\"slides/slide3.xml\"/>"
        "</Relationships>")});

    // Slide 2 (first in presentation order): text with xml:space="preserve" + speaker notes
    z.push_back({"ppt/slides/slide2.xml", bytes_of(
        "<p:sld><a:p><a:r><a:t xml:space=\"preserve\">Point 1: </a:t></a:r><a:r><a:t>Grace Alone</a:t></a:r></a:p></p:sld>")});
    z.push_back({"ppt/slides/_rels/slide2.xml.rels", bytes_of(
        "<Relationships><Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/notesSlide\" Target=\"../notesSlides/notesSlide2.xml\"/></Relationships>")});
    z.push_back({"ppt/notesSlides/notesSlide2.xml", bytes_of(
        "<p:notes><a:p><a:r><a:t>Pause for congregational prayer here</a:t></a:r></a:p>"
        "<a:p><a:fld type=\"slidenum\"><a:t>2</a:t></a:fld></a:p></p:notes>")});

    // Slide 1 (second in order): text + embedded PNG visual graphic
    z.push_back({"ppt/slides/slide1.xml", bytes_of("<p:sld><a:p><a:r><a:t>Welcome Church</a:t></a:r></a:p></p:sld>")});
    z.push_back({"ppt/slides/_rels/slide1.xml.rels", bytes_of(
        "<Relationships><Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/image\" Target=\"../media/welcome_bg.png\"/></Relationships>")});
    z.push_back({"ppt/media/welcome_bg.png", dummy_png});

    // Slide 3 (third in order): PURE IMAGE-ONLY GRAPHIC SLIDE (zero text!)
    z.push_back({"ppt/slides/slide3.xml", bytes_of("<p:sld><p:cSld><p:spTree><p:pic/></p:spTree></p:cSld></p:sld>")});
    z.push_back({"ppt/slides/_rels/slide3.xml.rels", bytes_of(
        "<Relationships><Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/image\" Target=\"../media/sermon_chart.png\"/></Relationships>")});
    z.push_back({"ppt/media/sermon_chart.png", dummy_png});

    EXPECT_TRUE(prezent::bundle::write_zip_file(pptx_path.string(), z));

    PrezentEngine* engine = prezent_engine_create(":memory:");
    EXPECT_TRUE(engine != nullptr);
    EXPECT_EQ(prezent_seed_demo_data(engine), PREZENT_OK);

    PrezentFormatImportResult res{};
    EXPECT_EQ(prezent_import_format_file(engine, pptx_path.string().c_str(), &res), PREZENT_OK);
    EXPECT_EQ(res.ok, 1);
    EXPECT_EQ(res.slides_imported, 3);
    const std::string deck_id(res.first_item_id);
    EXPECT_TRUE(!deck_id.empty());

    // Verify exact <p:sldIdLst> order + speaker notes + extracted embedded PNG paths!
    char lbl[64]{}, col[16]{}, txt[512]{}, media[512]{}, notes[512]{};
    EXPECT_EQ(prezent_get_item_slide_summary(engine, deck_id.c_str(), 0, lbl, sizeof(lbl), col, sizeof(col), txt, sizeof(txt)), PREZENT_OK);
    EXPECT_EQ(std::string(txt), "Point 1: Grace Alone");
    EXPECT_EQ(prezent_get_item_slide_media_and_notes(engine, deck_id.c_str(), 0, media, sizeof(media), notes, sizeof(notes)), PREZENT_OK);
    EXPECT_EQ(std::string(notes), "Pause for congregational prayer here");
    EXPECT_TRUE(std::string(media).empty());

    EXPECT_EQ(prezent_get_item_slide_summary(engine, deck_id.c_str(), 1, lbl, sizeof(lbl), col, sizeof(col), txt, sizeof(txt)), PREZENT_OK);
    EXPECT_EQ(std::string(txt), "Welcome Church");
    EXPECT_EQ(prezent_get_item_slide_media_and_notes(engine, deck_id.c_str(), 1, media, sizeof(media), notes, sizeof(notes)), PREZENT_OK);
    const std::string media1(media);
    EXPECT_TRUE(media1.find("welcome_bg.png") != std::string::npos && fs::exists(media1));

    // Slide 3 (index 2): pure image-only graphic preserved!
    EXPECT_EQ(prezent_get_item_slide_summary(engine, deck_id.c_str(), 2, lbl, sizeof(lbl), col, sizeof(col), txt, sizeof(txt)), PREZENT_OK);
    EXPECT_TRUE(std::string(lbl).find("Graphic") != std::string::npos);
    EXPECT_EQ(prezent_get_item_slide_media_and_notes(engine, deck_id.c_str(), 2, media, sizeof(media), notes, sizeof(notes)), PREZENT_OK);
    const std::string media2(media);
    EXPECT_TRUE(media2.find("sermon_chart.png") != std::string::npos && fs::exists(media2));

    // Presenting Slide 1 live auto-loads welcome_bg.png; next_slide() switches to sermon_chart.png;
    // jumping back to text-only Slide 0 clears the per-slide PPTX graphic cleanly!
    PrezentRenderSnapshot snap{};
    EXPECT_EQ(prezent_fire_slide_live(engine, deck_id.c_str(), 1), PREZENT_OK);
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_EQ(std::string(snap.active_media_path), media1);

    EXPECT_EQ(prezent_next_slide(engine), PREZENT_OK);
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_EQ(std::string(snap.active_media_path), media2);

    EXPECT_EQ(prezent_fire_slide_live(engine, deck_id.c_str(), 0), PREZENT_OK);
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_TRUE(std::string(snap.active_media_path).empty());

    prezent_engine_destroy(engine);
    fs::remove_all(work, ec);
}

void test_propresenter_midi_and_blackmagic_integration() {
    PrezentEngine* engine = prezent_engine_create(":memory:");
    EXPECT_TRUE(engine != nullptr);
    EXPECT_EQ(prezent_seed_demo_data(engine), PREZENT_OK);

    // 1. Verify ProPresenter Standard MIDI Map (Notes 0..28)
    PrezentMidiMappingInfo maps[64]{};
    const int32_t map_count = prezent_midi_list_mappings(engine, maps, 64);
    EXPECT_TRUE(map_count >= 24);

    // Select Amazing Grace live first, then test Ableton/ProPresenter Note 15 (Trigger Slide by Velocity!)
    EXPECT_EQ(prezent_fire_slide_live(engine, "item_amazing_grace", 0), PREZENT_OK);
    EXPECT_EQ(prezent_midi_process_incoming(engine, 0x90, 15, 3), PREZENT_OK); // Vel 3 -> slide index 2
    PrezentRenderSnapshot snap{};
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_EQ(snap.live_slide_index, 2);

    // Note 17 = Previous Slide -> index 1
    EXPECT_EQ(prezent_midi_process_incoming(engine, 0x90, 17, 127), PREZENT_OK);
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_EQ(snap.live_slide_index, 1);

    // Note 26 = Toggle Blackout ON then OFF
    EXPECT_EQ(prezent_midi_process_incoming(engine, 0x90, 26, 127), PREZENT_OK);
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_TRUE(snap.is_blackout);
    EXPECT_EQ(prezent_midi_process_incoming(engine, 0x90, 26, 127), PREZENT_OK);
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_TRUE(!snap.is_blackout);

    // Channel filter (Ch 5 only) + Ableton C-1 Note Offset (+12: Note 28 == logical Note 16 Next Slide)
    PrezentMidiConfig mcfg{};
    EXPECT_EQ(prezent_midi_get_config(engine, &mcfg), PREZENT_OK);
    mcfg.input_channel = 5;
    mcfg.note_offset = 12;
    EXPECT_EQ(prezent_midi_set_config(engine, &mcfg), PREZENT_OK);
    EXPECT_TRUE(prezent_midi_process_incoming(engine, 0x90, 28, 127) != PREZENT_OK); // Ch 1 rejected
    EXPECT_EQ(prezent_midi_process_incoming(engine, 0x94, 28, 127), PREZENT_OK); // Ch 5 accepted -> Next Slide (index 2)
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_EQ(snap.live_slide_index, 2);

    // 1-Click MIDI Learn: arm "toggle_logo", send CC 64 on Ch 5 -> learns, then CC 64 toggles Logo!
    EXPECT_EQ(prezent_midi_arm_learn(engine, "toggle_logo"), PREZENT_OK);
    EXPECT_EQ(prezent_midi_process_incoming(engine, 0xB4, 64, 127), PREZENT_OK);
    char learned_buf[64]{};
    EXPECT_EQ(prezent_midi_get_armed_learn(engine, learned_buf, sizeof(learned_buf)), PREZENT_OK);
    EXPECT_TRUE(std::string(learned_buf).empty());
    EXPECT_EQ(prezent_midi_process_incoming(engine, 0xB4, 64, 127), PREZENT_OK);
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_TRUE(snap.is_logo_active);

    // Outbound MIDI cue + Live MIDI Monitor log verification
    EXPECT_EQ(prezent_midi_send_message(engine, 0, 1, 60, 127), PREZENT_OK);
    PrezentMidiLogItem logs[64]{};
    const int32_t log_n = prezent_midi_list_log(engine, logs, 64);
    EXPECT_TRUE(log_n >= 6);
    EXPECT_EQ(logs[log_n - 1].is_outbound, 1);
    EXPECT_EQ(logs[log_n - 1].data1, 60);

    // 2. Blackmagic Design DeckLink SDI + Pixel-Accurate External Key & Fill Alpha Splitter + ATEM Control
    PrezentDeckLinkConfig dl{};
    EXPECT_EQ(prezent_decklink_get_config(engine, &dl), PREZENT_OK);
    dl.enabled = 1;
    dl.keying_mode = 1; // External Key + Fill (Dual-Link SDI for ATEM)
    dl.premultiplied_alpha = 1;
    std::snprintf(dl.video_mode, sizeof(dl.video_mode), "%s", "2160p59.94");
    EXPECT_EQ(prezent_decklink_set_config(engine, &dl), PREZENT_OK);

    // 3 pixels: opaque white (255,200,100,255), 50% translucent (200,100,50,128), transparent (255,255,255,0)
    const uint8_t src_rgba[12] = {
        255, 200, 100, 255,
        200, 100,  50, 128,
        255, 255, 255,   0
    };
    uint8_t fill_out[12]{};
    uint8_t key_out[12]{};
    EXPECT_EQ(prezent_decklink_split_alpha_key_fill(src_rgba, 3, 1, true, fill_out, sizeof(fill_out), key_out, sizeof(key_out)), PREZENT_OK);
    // Pixel 0 (opaque): Fill RGB preserved, Key = 255
    EXPECT_EQ(fill_out[0], 255);
    EXPECT_EQ(fill_out[1], 200);
    EXPECT_EQ(key_out[0], 255);
    EXPECT_EQ(key_out[1], 255);
    EXPECT_EQ(key_out[2], 255);
    // Pixel 1 (50% alpha): Premultiplied Fill ~ (100, 50, 25), Key = 128
    EXPECT_EQ(fill_out[4], 100);
    EXPECT_EQ(fill_out[5], 50);
    EXPECT_EQ(key_out[4], 128);
    // Pixel 2 (transparent): Premultiplied Fill = (0,0,0), Key = 0
    EXPECT_EQ(fill_out[8], 0);
    EXPECT_EQ(key_out[8], 0);

    // Frame submission increments DeckLink counter
    EXPECT_EQ(prezent_decklink_submit_rgba_frame(engine, src_rgba, 3, 1), PREZENT_OK);
    EXPECT_EQ(prezent_decklink_get_config(engine, &dl), PREZENT_OK);
    EXPECT_EQ(dl.frames_submitted, 1u);
    EXPECT_EQ(std::string(dl.video_mode), "2160p59.94");

    // ATEM Switcher configuration & DSK/Cut commands
    PrezentAtemConfig atem{};
    EXPECT_EQ(prezent_atem_get_config(engine, &atem), PREZENT_OK);
    atem.enabled = 1;
    std::snprintf(atem.ip_address, sizeof(atem.ip_address), "%s", "192.168.10.240");
    EXPECT_EQ(prezent_atem_set_config(engine, &atem), PREZENT_OK);
    EXPECT_EQ(prezent_atem_send_command(engine, "dsk1", 1), PREZENT_OK);
    EXPECT_EQ(prezent_atem_send_command(engine, "program", 4), PREZENT_OK);
    EXPECT_EQ(prezent_atem_get_config(engine, &atem), PREZENT_OK);
    EXPECT_EQ(atem.dsk1_on_air, 1);
    EXPECT_EQ(atem.last_program_input, 4);
    EXPECT_EQ(atem.commands_sent, 2u);

    prezent_engine_destroy(engine);
}

void test_large_media_zip64_streaming_and_guards() {
    namespace fs = std::filesystem;
    const fs::path work = fs::temp_directory_path() / "prezent_large_media_test";
    std::error_code ec;
    fs::remove_all(work, ec);
    fs::create_directories(work, ec);

    // 1. Stream a 12 MiB binary media file through StreamingZipWriter (forced ZIP64 records + 1 MiB chunked copy)
    const fs::path big_src = work / "4k_prores_clip.mov";
    constexpr size_t kBigBytes = 12u * 1024u * 1024u;
    uint32_t expected_crc = 0xFFFFFFFFu;
    {
        std::ofstream out(big_src, std::ios::binary | std::ios::trunc);
        EXPECT_TRUE(out.good());
        std::vector<uint8_t> block(1024u * 1024u);
        for (size_t m = 0; m < 12; ++m) {
            for (size_t i = 0; i < block.size(); ++i) {
                block[i] = static_cast<uint8_t>((i * 31u + m * 17u) & 0xFFu);
            }
            expected_crc = prezent::bundle::crc32_update(expected_crc, block);
            out.write(reinterpret_cast<const char*>(block.data()), static_cast<std::streamsize>(block.size()));
        }
    }
    expected_crc = ~expected_crc;

    const fs::path zip64_path = work / "service_bundle_zip64.pztpkg";
    {
        prezent::bundle::StreamingZipWriter writer;
        EXPECT_TRUE(writer.open(zip64_path.string()));
        const std::string meta = "{\"format\":\"prezent.pztpkg\",\"large\":true}";
        EXPECT_TRUE(writer.add_entry_memory(
            "manifest.json",
            std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(meta.data()), meta.size()),
            true));
        EXPECT_TRUE(writer.add_entry_from_file("media/4k_prores_clip.mov", big_src.string(), true));
        EXPECT_TRUE(writer.finalize(true));
    }

    // 2. Random-access Central Directory open + streaming extraction back to disk (constant 1 MiB RAM)
    prezent::bundle::StreamingZipReader reader;
    EXPECT_TRUE(reader.open(zip64_path.string()));
    EXPECT_TRUE(reader.is_zip64());
    const auto* media_info = reader.find("media/4k_prores_clip.mov");
    EXPECT_TRUE(media_info != nullptr);
    if (media_info) {
        EXPECT_EQ(media_info->uncomp_size, static_cast<uint64_t>(kBigBytes));
        EXPECT_EQ(media_info->crc, expected_crc);
        const fs::path extracted = work / "extracted_clip.mov";
        EXPECT_TRUE(reader.extract_entry_to_file(*media_info, extracted.string()));
        EXPECT_EQ(fs::file_size(extracted), static_cast<uint64_t>(kBigBytes));

        // Verify bit-for-bit integrity via streaming CRC-32
        std::ifstream in(extracted, std::ios::binary);
        std::vector<uint8_t> chunk(1024u * 1024u);
        uint32_t actual_crc = 0xFFFFFFFFu;
        while (in) {
            in.read(reinterpret_cast<char*>(chunk.data()), static_cast<std::streamsize>(chunk.size()));
            const std::streamsize got = in.gcount();
            if (got <= 0) break;
            actual_crc = prezent::bundle::crc32_update(actual_crc, std::span<const uint8_t>(chunk.data(), static_cast<size_t>(got)));
        }
        EXPECT_EQ(~actual_crc, expected_crc);
    }

    // 3. End-to-end lock-free .pztpkg export/import with large media attached to a slide
    PrezentEngine* engine = prezent_engine_create(":memory:");
    EXPECT_TRUE(engine != nullptr);
    EXPECT_EQ(prezent_seed_demo_data(engine), PREZENT_OK);

    // Build a .pptx containing our 12 MiB media clip to verify streaming .pptx extraction too
    const fs::path big_pptx = work / "LargeMediaSermon.pptx";
    {
        prezent::bundle::StreamingZipWriter w;
        EXPECT_TRUE(w.open(big_pptx.string()));
        auto add_str = [&](const std::string& name, const std::string& body) {
            EXPECT_TRUE(w.add_entry_memory(
                name, std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(body.data()), body.size())));
        };
        add_str("ppt/presentation.xml",
                "<p:presentation><p:sldIdLst><p:sldId id=\"256\" r:id=\"rId1\"/></p:sldIdLst></p:presentation>");
        add_str("ppt/_rels/presentation.xml.rels",
                "<Relationships><Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/slide\" Target=\"slides/slide1.xml\"/></Relationships>");
        add_str("ppt/slides/slide1.xml",
                "<p:sld><p:cSld><p:spTree><p:sp><p:txBody><a:p><a:r><a:t>4K Video Slide</a:t></a:r></a:p></p:txBody></p:sp></p:spTree></p:cSld></p:sld>");
        add_str("ppt/slides/_rels/slide1.xml.rels",
                "<Relationships><Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/video\" Target=\"../media/4k_prores_clip.mov\"/></Relationships>");
        EXPECT_TRUE(w.add_entry_from_file("ppt/media/4k_prores_clip.mov", big_src.string()));
        EXPECT_TRUE(w.finalize());
    }

    PrezentFormatImportResult fmt_res{};
    EXPECT_EQ(prezent_import_format_file(engine, big_pptx.string().c_str(), &fmt_res), PREZENT_OK);
    EXPECT_EQ(fmt_res.ok, 1);
    EXPECT_EQ(fmt_res.slides_imported, 1);

    char slide_media[512]{};
    char slide_notes[256]{};
    EXPECT_EQ(prezent_get_item_slide_media_and_notes(
        engine, fmt_res.first_item_id, 0, slide_media, sizeof(slide_media), slide_notes, sizeof(slide_notes)), PREZENT_OK);
    EXPECT_TRUE(std::strlen(slide_media) > 0);
    EXPECT_EQ(fs::file_size(slide_media), static_cast<uint64_t>(kBigBytes));

    // Export schedule containing the 12 MiB media slide to .pztpkg and re-import cleanly
    EXPECT_EQ(prezent_add_item_to_schedule(engine, fmt_res.first_item_id, -1), PREZENT_OK);
    const fs::path bundle_out = work / "sunday_big.pztpkg";
    PrezentBundleResult exp_res{};
    EXPECT_EQ(prezent_export_pztpkg(engine, bundle_out.string().c_str(), true, &exp_res), PREZENT_OK);
    EXPECT_EQ(exp_res.ok, 1);
    EXPECT_TRUE(exp_res.media_files_count >= 1);
    EXPECT_TRUE(fs::file_size(bundle_out) > static_cast<uint64_t>(kBigBytes));

    const fs::path unpack_dir = work / "unpacked_media";
    PrezentBundleResult imp_res{};
    EXPECT_EQ(prezent_import_pztpkg(engine, bundle_out.string().c_str(), unpack_dir.string().c_str(), &imp_res), PREZENT_OK);
    EXPECT_EQ(imp_res.ok, 1);
    EXPECT_TRUE(imp_res.media_files_count >= 1);

    prezent_engine_destroy(engine);
    fs::remove_all(work, ec);
}

void test_fuzzy_scripture_search_and_autocomplete() {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path db_path = fs::temp_directory_path() / "prezent_test_fuzzy_scripture.db";
    fs::remove(db_path, ec);

    PrezentEngine* engine = prezent_engine_create(db_path.string().c_str());
    EXPECT_TRUE(engine != nullptr);
    EXPECT_EQ(prezent_seed_demo_data(engine), PREZENT_OK);

    // 1. Typo-tolerant and spoken-ordinal reference parsing
    PrezentScriptureRef ref{};
    EXPECT_EQ(prezent_parse_scripture_ref("jonh 3:16", &ref), PREZENT_OK);
    EXPECT_EQ(ref.book_num, 43);
    EXPECT_EQ(ref.chapter, 3);
    EXPECT_EQ(ref.verse_start, 16);

    EXPECT_EQ(prezent_parse_scripture_ref("philipians 4:13", &ref), PREZENT_OK);
    EXPECT_EQ(ref.book_num, 50);
    EXPECT_EQ(ref.chapter, 4);
    EXPECT_EQ(ref.verse_start, 13);

    EXPECT_EQ(prezent_parse_scripture_ref("first cor 13:4", &ref), PREZENT_OK);
    EXPECT_EQ(ref.book_num, 46);
    EXPECT_EQ(ref.chapter, 13);
    EXPECT_EQ(ref.verse_start, 4);

    EXPECT_EQ(prezent_parse_scripture_ref("pslam 23", &ref), PREZENT_OK);
    EXPECT_EQ(ref.book_num, 19);
    EXPECT_EQ(ref.chapter, 23);

    // 2. Book autocomplete ("john" -> John, 1 John, 2 John, 3 John + immediate John verses!)
    PrezentScriptureSuggestion suggs[16]{};
    int32_t n = prezent_suggest_scripture(engine, "BSB", "john", suggs, 16);
    EXPECT_TRUE(n >= 5);
    bool has_book_john = false;
    bool has_book_1john = false;
    bool has_john_316 = false;
    for (int32_t i = 0; i < n; ++i) {
        if (suggs[i].kind == PREZENT_SCRIPTURE_SUGGEST_BOOK && std::string(suggs[i].display_ref) == "John") {
            has_book_john = true;
            EXPECT_EQ(std::string(suggs[i].completion), "John ");
            EXPECT_EQ(suggs[i].chapter_count, 21);
        }
        if (suggs[i].kind == PREZENT_SCRIPTURE_SUGGEST_BOOK && std::string(suggs[i].display_ref) == "1 John") {
            has_book_1john = true;
        }
        if (suggs[i].kind == PREZENT_SCRIPTURE_SUGGEST_VERSE && std::string(suggs[i].display_ref) == "John 3:16") {
            has_john_316 = true;
        }
    }
    EXPECT_TRUE(has_book_john);
    EXPECT_TRUE(has_book_1john);
    EXPECT_TRUE(has_john_316);

    // 3. Partial chapter & verse prefix completion ("john 3:1" -> John 3:16, John 3:17)
    n = prezent_suggest_scripture(engine, "BSB", "john 3:1", suggs, 16);
    EXPECT_TRUE(n >= 2);
    bool found_316 = false, found_317 = false;
    for (int32_t i = 0; i < n; ++i) {
        if (std::string(suggs[i].display_ref) == "John 3:16") found_316 = true;
        if (std::string(suggs[i].display_ref) == "John 3:17") found_317 = true;
    }
    EXPECT_TRUE(found_316);
    EXPECT_TRUE(found_317);

    // 4. Mixed book + keywords ("john loved world" -> John 3:16, "psalm 23 green pastures" -> Psalms 23:2, "philipians strength" -> Philippians 4:13)
    n = prezent_suggest_scripture(engine, "BSB", "john loved world", suggs, 12);
    EXPECT_TRUE(n >= 1);
    EXPECT_EQ(std::string(suggs[0].display_ref), "John 3:16");

    n = prezent_suggest_scripture(engine, "BSB", "psalm 23 green pastures", suggs, 12);
    EXPECT_TRUE(n >= 1);
    EXPECT_EQ(std::string(suggs[0].display_ref), "Psalms 23:2");

    n = prezent_suggest_scripture(engine, "BSB", "philipians strength", suggs, 12);
    EXPECT_TRUE(n >= 1);
    EXPECT_EQ(std::string(suggs[0].display_ref), "Philippians 4:13");

    // 5. Fuzzy multi-word / typo-tolerant verse text ("god so lovd wrld", "love is patint", "shepard", "trust in the lord heart")
    n = prezent_suggest_scripture(engine, "BSB", "god so lovd wrld", suggs, 12);
    EXPECT_TRUE(n >= 1);
    EXPECT_EQ(std::string(suggs[0].display_ref), "John 3:16");

    n = prezent_suggest_scripture(engine, "BSB", "love is patint", suggs, 12);
    EXPECT_TRUE(n >= 1);
    EXPECT_EQ(std::string(suggs[0].display_ref), "1 Corinthians 13:4");

    n = prezent_suggest_scripture(engine, "BSB", "shepard", suggs, 12);
    EXPECT_TRUE(n >= 1);
    EXPECT_EQ(std::string(suggs[0].display_ref), "Psalms 23:1");

    n = prezent_suggest_scripture(engine, "BSB", "trust in the lord heart", suggs, 12);
    EXPECT_TRUE(n >= 1);
    EXPECT_EQ(std::string(suggs[0].display_ref), "Proverbs 3:5");

    // 6. Cross-translation concordance fallback (NLT selected with 1 cached verse still resolves "john" in NLT AND "shepherd" via BSB -> Psalms 23:1)
    PrezentBibleImportResult paste_res{};
    const std::string nlt_text = "John 3:16 For this is how God loved the world: He gave his one and only Son.";
    EXPECT_EQ(prezent_ingest_scripture_paste(engine, "NLT", "John 3:16", nlt_text.data(), nlt_text.size(), &paste_res), PREZENT_OK);

    n = prezent_suggest_scripture(engine, "NLT", "john", suggs, 16);
    bool nlt_316_active = false;
    for (int32_t i = 0; i < n; ++i) {
        if (std::string(suggs[i].display_ref) == "John 3:16" &&
            std::string(suggs[i].bible_abbrev) == "NLT" &&
            suggs[i].cached_in_active == 1) {
            nlt_316_active = true;
        }
    }
    EXPECT_TRUE(nlt_316_active);

    n = prezent_suggest_scripture(engine, "NLT", "shepherd", suggs, 12);
    EXPECT_TRUE(n >= 1);
    EXPECT_EQ(std::string(suggs[0].display_ref), "Psalms 23:1");
    EXPECT_EQ(suggs[0].cached_in_active, 0);

    prezent_engine_destroy(engine);
    fs::remove(db_path, ec);
}


// Regressions from the reliability audit: every case below used to kill or hang the process.
void test_reliability_regressions() {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path dir = fs::temp_directory_path() / "prezent_reliability_regress";
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "sub", ec);
    const fs::path db_path = dir / "regress.sqlite3";

    PrezentEngine* engine = prezent_engine_create(db_path.string().c_str());
    EXPECT_TRUE(engine != nullptr);
    if (!engine) return;
    EXPECT_EQ(prezent_seed_demo_data(engine), PREZENT_OK);

    // 1. Dropping a folder used to throw std::length_error (file_size() == -1) through the C ABI.
    PrezentFormatImportResult fmt{};
    prezent_import_format_file(engine, (dir / "sub").string().c_str(), &fmt);
    EXPECT_EQ(fmt.ok, 0);

    // 2. FreeShow JSON with a "group" key that has no string value used to loop forever
    //    while holding the engine mutex.
    for (const char* body : {"{\"slides\":{\"a\":{\"group\":null}}}",
                             "{\"slides\":{\"a\":{\"group\"",
                             "{\"slides\":{\"a\":{\"group\":\"Verse"}) {
        const fs::path show = dir / "broken.show";
        { std::ofstream(show, std::ios::binary) << body; }
        fmt = PrezentFormatImportResult{};
        prezent_import_format_file(engine, show.string().c_str(), &fmt);
        EXPECT_EQ(fmt.ok, 0);
    }

    // 3. Pasted scripture containing a long digit run used to throw std::out_of_range from stoi.
    PrezentBibleImportResult paste{};
    const std::string paste_text =
        "16 For God so loved the world call 18005551234 or 99999999999999999999 "
        "17 For God did not send his Son [99999999999] into the world";
    prezent_ingest_scripture_paste(engine, "ESV", "John 3:16-17", paste_text.c_str(), paste_text.size(), &paste);
    const std::string bracket_text = "[16] For God so loved [99999999999] the world [17] For God did not send";
    prezent_ingest_scripture_paste(engine, "ESV", "John 3:16-17", bracket_text.c_str(), bracket_text.size(), &paste);

    // 4. Migration / Bible scans must survive an unreadable subfolder (EACCES/EPERM mid-walk).
    const fs::path locked = dir / "locked";
    fs::create_directories(locked / "inner", ec);
    { std::ofstream(dir / "song.pro6") << "<RVPresentationDocument></RVPresentationDocument>"; }
    fs::permissions(locked, fs::perms::none, ec);
    PrezentMigrationScan scan{};
    EXPECT_EQ(prezent_scan_propresenter_workspace(dir.string().c_str(), &scan), PREZENT_OK);
    EXPECT_TRUE(scan.presentations_count >= 1);
    scan = PrezentMigrationScan{};
    prezent_scan_easyworship_workspace(dir.string().c_str(), &scan);
    PrezentBibleImportResult bible{};
    prezent_import_bible_file(engine, dir.string().c_str(), "TST", "Test", &bible);
    fs::permissions(locked, fs::perms::owner_all, ec);

    // 5. Timer control for unknown ids must not create runtime state (unbounded growth via LAN API).
    EXPECT_EQ(prezent_timer_control(engine, "no_such_timer", PREZENT_TIMER_RUNNING), PREZENT_ERR_NOT_FOUND);
    EXPECT_EQ(prezent_timer_reset(engine, "no_such_timer", -1), PREZENT_ERR_NOT_FOUND);

    // 6. A pasted paragraph in the scripture box used to hold the engine mutex for minutes.
    {
        std::string huge;
        while (huge.size() < 256 * 1024) huge += "the lord is my shepherd i shall not want ";
        PrezentScriptureSuggestion suggs[8]{};
        const auto t0 = std::chrono::steady_clock::now();
        prezent_suggest_scripture(engine, "BSB", huge.c_str(), suggs, 8);
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        EXPECT_TRUE(ms < 2000);
    }

    // 7. LAN stage server: a silent client must not block other clients or stop(); a client that
    //    resets its connection before reading the response must not raise SIGPIPE.
#ifndef _WIN32
    {
        uint16_t port = 0;
        EXPECT_EQ(prezent_start_stage_server(engine, 0, &port), PREZENT_OK);
        auto connect_local = [&]() {
            const int fd = socket(AF_INET, SOCK_STREAM, 0);
            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_port = htons(port);
            addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            if (connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) { close(fd); return -1; }
            return fd;
        };
        // Abortive closes: request, then RST without reading. Before the fix this delivered SIGPIPE.
        const std::string big_req = "GET /stage HTTP/1.1\r\nHost: x\r\n\r\n";
        for (int i = 0; i < 200; ++i) {
            const int fd = connect_local();
            if (fd < 0) continue;
            (void)!write(fd, big_req.data(), big_req.size());
            linger lg{1, 0};
            setsockopt(fd, SOL_SOCKET, SO_LINGER, &lg, sizeof(lg));
            close(fd);
        }
        // /v1/* needs the LAN access token since the remote API was locked down.
        char access_token[128]{};
        EXPECT_EQ(prezent_get_remote_access_token(engine, access_token, sizeof(access_token)), PREZENT_OK);
        const std::string token_header = std::string("X-Prezent-Token: ") + access_token + "\r\n";
        // Slow-loris: connect and send nothing.
        const int silent = connect_local();
        EXPECT_TRUE(silent >= 0);
        // A well-behaved client with large headers must still be served promptly and completely.
        const int good = connect_local();
        EXPECT_TRUE(good >= 0);
        if (good >= 0) {
            timeval tv{8, 0};
            setsockopt(good, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
            const std::string req = "GET /v1/status HTTP/1.1\r\nHost: x\r\n" + token_header + "Cookie: " + std::string(6000, 'c') + "\r\n\r\n";
            (void)!write(good, req.data(), req.size());
            std::string resp;
            char buf[4096];
            for (;;) {
                const auto n = read(good, buf, sizeof(buf));
                if (n <= 0) break;
                resp.append(buf, static_cast<size_t>(n));
            }
            EXPECT_TRUE(resp.rfind("HTTP/1.1 200", 0) == 0);
            EXPECT_TRUE(resp.find("\"live_slide_index\"") != std::string::npos);
            close(good);
        }
        // Unknown timer ids over HTTP are rejected instead of growing engine state.
        const int tfd = connect_local();
        if (tfd >= 0) {
            timeval tv{8, 0};
            setsockopt(tfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
            const std::string req = "POST /v1/timer/bogus_id/start HTTP/1.1\r\nHost: x\r\n" + token_header + "\r\n";
            (void)!write(tfd, req.data(), req.size());
            char buf[256]{};
            const auto n = read(tfd, buf, sizeof(buf) - 1);
            EXPECT_TRUE(n > 0 && std::string(buf).rfind("HTTP/1.1 404", 0) == 0);
            close(tfd);
        }
        // stop() must return promptly even though `silent` is still connected (a fresh one, in flight).
        const int silent2 = connect_local();
        const auto t0 = std::chrono::steady_clock::now();
        EXPECT_EQ(prezent_stop_stage_server(engine), PREZENT_OK);
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        EXPECT_TRUE(ms < 2000);
        if (silent >= 0) close(silent);
        if (silent2 >= 0) close(silent2);
    }
#endif

    prezent_engine_destroy(engine);
    fs::remove_all(dir, ec);
}

void test_phaseA_themes_copyright_arrangements_and_inline_edit() {
    PrezentEngine* engine = prezent_engine_create(":memory:");
    EXPECT_TRUE(engine != nullptr);
    EXPECT_EQ(prezent_seed_demo_data(engine), PREZENT_OK);

    // 1. Available fonts discovery
    char fonts_buf[2048]{};
    EXPECT_EQ(prezent_list_available_fonts(engine, fonts_buf, sizeof(fonts_buf)), PREZENT_OK);
    EXPECT_TRUE(std::string(fonts_buf).find("System Sans") != std::string::npos);

    // 2. Visual Theme CRUD, Item & Schedule assignment, Look precedence, and WYSIWYG Preview
    PrezentThemeConfig existing_themes[16]{};
    const int32_t initial_theme_count = prezent_list_theme_configs(engine, existing_themes, 16);
    EXPECT_TRUE(initial_theme_count >= 3);

    PrezentThemeConfig custom{};
    std::snprintf(custom.name, sizeof(custom.name), "Sanctuary Gold Bold");
    custom.layout_style = PREZENT_THEME_FULLSCREEN;
    custom.text_align = PREZENT_TEXT_ALIGN_LEFT;
    custom.vertical_align = PREZENT_VALIGN_TOP;
    custom.font_weight = 700;
    custom.font_size_ratio = 0.068f;
    custom.line_spacing_ratio = 1.32f;
    custom.box_x = 0.08f;
    custom.box_y = 0.14f;
    custom.box_w = 0.78f;
    custom.box_h = 0.68f;
    custom.outline_width = 3.5f;
    custom.shadow_offset_x = 4.0f;
    custom.shadow_offset_y = 5.0f;
    custom.transparent_bg = 0;
    custom.draw_shadow = 1;
    custom.uppercase = 1;
    std::snprintf(custom.font_family, sizeof(custom.font_family), "Georgia");
    std::snprintf(custom.text_color, sizeof(custom.text_color), "#FACC15");
    std::snprintf(custom.outline_color, sizeof(custom.outline_color), "#0F172A");
    std::snprintf(custom.shadow_color, sizeof(custom.shadow_color), "#000000CC");
    std::snprintf(custom.scrim_color, sizeof(custom.scrim_color), "#0B0D1299");
    std::snprintf(custom.background_color, sizeof(custom.background_color), "#101828");

    char theme_id[64]{};
    EXPECT_EQ(prezent_save_theme_config(engine, &custom, theme_id, sizeof(theme_id)), PREZENT_OK);
    EXPECT_TRUE(std::strlen(theme_id) > 0);

    PrezentThemeConfig loaded{};
    EXPECT_EQ(prezent_get_theme_config(engine, theme_id, &loaded), PREZENT_OK);
    EXPECT_EQ(std::string(loaded.name), "Sanctuary Gold Bold");
    EXPECT_EQ(loaded.text_align, PREZENT_TEXT_ALIGN_LEFT);
    EXPECT_EQ(loaded.vertical_align, PREZENT_VALIGN_TOP);
    EXPECT_EQ(loaded.uppercase, 1);
    EXPECT_TRUE(loaded.outline_width > 3.0f);
    EXPECT_EQ(std::string(loaded.text_color), "#FACC15");

    // Apply to Amazing Grace and verify Look precedence:
    // screen_main (baseline default theme_fullscreen) uses item theme; screen_livestream keeps theme_lower_third!
    EXPECT_EQ(prezent_apply_theme_to_item(engine, "item_amazing_grace", theme_id), PREZENT_OK);
    char got_theme[64]{};
    EXPECT_EQ(prezent_get_item_theme_id(engine, "item_amazing_grace", got_theme, sizeof(got_theme)), PREZENT_OK);
    EXPECT_EQ(std::string(got_theme), std::string(theme_id));

    EXPECT_EQ(prezent_fire_slide_live(engine, "item_amazing_grace", 0), PREZENT_OK);
    PrezentRenderSnapshot main_snap{}, stream_snap{};
    EXPECT_EQ(prezent_get_screen_render_snapshot(engine, "screen_main", &main_snap), PREZENT_OK);
    EXPECT_EQ(prezent_get_screen_render_snapshot(engine, "screen_livestream", &stream_snap), PREZENT_OK);
    EXPECT_EQ(std::string(main_snap.theme_id), std::string(theme_id));
    EXPECT_EQ(std::string(main_snap.theme_text_color), "#FACC15");
    EXPECT_EQ(main_snap.theme_uppercase, 1);
    EXPECT_EQ(main_snap.theme_text_align, PREZENT_TEXT_ALIGN_LEFT);
    EXPECT_EQ(stream_snap.theme_style, PREZENT_THEME_LOWER_THIRD);
    EXPECT_EQ(std::string(stream_snap.theme_id), "theme_lower_third");

    // Render WYSIWYG Theme Preview bitmap & styled live overlay bitmap
    if (prezent_has_deterministic_text_engine(engine)) {
        const uint32_t pw = 480, ph = 270;
        std::vector<uint8_t> preview_rgba(static_cast<size_t>(pw) * ph * 4, 0);
        EXPECT_EQ(prezent_render_theme_preview_rgba(
            engine, &loaded, "Amazing grace, how sweet the sound", "\"Amazing Grace\" — John Newton • CCLI #22025",
            pw, ph, preview_rgba.data(), preview_rgba.size()), PREZENT_OK);
        int yellow_pixels = 0;
        for (size_t i = 0; i < preview_rgba.size(); i += 4) {
            if (preview_rgba[i] > 200 && preview_rgba[i + 1] > 160 && preview_rgba[i + 2] < 80) ++yellow_pixels;
        }
        EXPECT_TRUE(yellow_pixels > 50);

        std::vector<uint8_t> overlay_rgba(static_cast<size_t>(pw) * ph * 4, 0);
        EXPECT_EQ(prezent_render_styled_overlay_bitmap(engine, &main_snap, pw, ph, overlay_rgba.data(), overlay_rgba.size()), PREZENT_OK);
        int lit = 0;
        for (size_t i = 3; i < overlay_rgba.size(); i += 4) if (overlay_rgba[i] > 20) ++lit;
        EXPECT_TRUE(lit > 100);
    }

    // 3. Legal Copyright / CCLI Footer Overlay across all placement modes
    PrezentCopyrightConfig cc{};
    cc.mode = PREZENT_COPYRIGHT_FIRST_SLIDE;
    cc.font_size_ratio = 0.022f;
    cc.show_title = 1;
    cc.show_author = 1;
    cc.show_copyright = 1;
    cc.show_ccli = 1;
    std::snprintf(cc.ccli_license_number, sizeof(cc.ccli_license_number), "11223344");
    EXPECT_EQ(prezent_set_copyright_config(engine, &cc), PREZENT_OK);

    PrezentCopyrightConfig cc_read{};
    EXPECT_EQ(prezent_get_copyright_config(engine, &cc_read), PREZENT_OK);
    EXPECT_EQ(cc_read.mode, PREZENT_COPYRIGHT_FIRST_SLIDE);
    EXPECT_EQ(std::string(cc_read.ccli_license_number), "11223344");

    EXPECT_EQ(prezent_fire_slide_live(engine, "item_amazing_grace", 0), PREZENT_OK);
    EXPECT_EQ(prezent_get_render_snapshot(engine, &main_snap), PREZENT_OK);
    const std::string c0(main_snap.copyright_overlay_text);
    EXPECT_TRUE(c0.find("Amazing Grace") != std::string::npos);
    EXPECT_TRUE(c0.find("John Newton") != std::string::npos);
    EXPECT_TRUE(c0.find("CCLI Song #22025") != std::string::npos);
    EXPECT_TRUE(c0.find("CCLI License #11223344") != std::string::npos);

    EXPECT_EQ(prezent_fire_slide_live(engine, "item_amazing_grace", 1), PREZENT_OK);
    EXPECT_EQ(prezent_get_render_snapshot(engine, &main_snap), PREZENT_OK);
    EXPECT_EQ(std::string(main_snap.copyright_overlay_text), "");

    cc.mode = PREZENT_COPYRIGHT_ALL_SLIDES;
    EXPECT_EQ(prezent_set_copyright_config(engine, &cc), PREZENT_OK);
    EXPECT_EQ(prezent_get_render_snapshot(engine, &main_snap), PREZENT_OK);
    EXPECT_TRUE(std::string(main_snap.copyright_overlay_text).find("CCLI Song #22025") != std::string::npos);

    cc.mode = PREZENT_COPYRIGHT_OFF;
    EXPECT_EQ(prezent_set_copyright_config(engine, &cc), PREZENT_OK);
    EXPECT_EQ(prezent_get_render_snapshot(engine, &main_snap), PREZENT_OK);
    EXPECT_EQ(std::string(main_snap.copyright_overlay_text), "");

    // Non-song items do not show song copyright overlay
    cc.mode = PREZENT_COPYRIGHT_ALL_SLIDES;
    EXPECT_EQ(prezent_set_copyright_config(engine, &cc), PREZENT_OK);
    EXPECT_EQ(prezent_fire_slide_live(engine, "item_welcome", 0), PREZENT_OK);
    EXPECT_EQ(prezent_get_render_snapshot(engine, &main_snap), PREZENT_OK);
    EXPECT_EQ(std::string(main_snap.copyright_overlay_text), "");

    // 4. Song Arrangements + Master Slide Sync + Quick Inline Slide Edit / Insert / Delete
    char song_id[64]{};
    const char* raw_song =
        "Verse 1\n"
        "Line one of verse one\n"
        "\n"
        "Chorus\n"
        "Sing hallelujah to the King\n"
        "\n"
        "Verse 2\n"
        "Line one of verse two\n"
        "\n"
        "Bridge\n"
        "Forever we will praise Your name\n";
    EXPECT_EQ(prezent_create_song_from_text(engine, "Test Arrangement Song", "Worship Team", raw_song, song_id, sizeof(song_id)), PREZENT_OK);
    EXPECT_EQ(prezent_add_item_to_schedule(engine, song_id, -1), PREZENT_OK);
    EXPECT_EQ(prezent_get_item_slide_count(engine, song_id), 4);

    char arr_id[64]{};
    EXPECT_EQ(prezent_save_item_arrangement(
        engine, song_id, "", "Sunday 9 AM", "Verse 1,Chorus,Verse 2,Chorus,Bridge,Chorus", true, arr_id, sizeof(arr_id)), PREZENT_OK);
    EXPECT_TRUE(std::strlen(arr_id) > 0);

    PrezentArrangementInfo arrs[8]{};
    EXPECT_EQ(prezent_list_item_arrangements(engine, song_id, arrs, 8), 1);
    EXPECT_EQ(arrs[0].effective_slide_count, 6);
    EXPECT_EQ(arrs[0].is_default, 1);

    char active_arr[64]{};
    EXPECT_EQ(prezent_get_active_item_arrangement(engine, song_id, active_arr, sizeof(active_arr)), PREZENT_OK);
    EXPECT_EQ(std::string(active_arr), std::string(arr_id));

    PrezentEffectiveSlideInfo eff[16]{};
    EXPECT_EQ(prezent_list_effective_slides(engine, song_id, eff, 16), 6);
    EXPECT_EQ(eff[0].master_slide_index, 0);
    EXPECT_EQ(eff[1].master_slide_index, 1);
    EXPECT_EQ(eff[2].master_slide_index, 2);
    EXPECT_EQ(eff[3].master_slide_index, 1);
    EXPECT_EQ(eff[4].master_slide_index, 3);
    EXPECT_EQ(eff[5].master_slide_index, 1);

    // Traverse arrangement via next_slide() and check Stage Display next_slide matches arranged order!
    EXPECT_EQ(prezent_fire_slide_live(engine, song_id, 2), PREZENT_OK); // Verse 2
    PrezentStageSnapshot stg{};
    EXPECT_EQ(prezent_get_stage_snapshot(engine, &stg), PREZENT_OK);
    EXPECT_EQ(std::string(stg.current_group_label), "Verse 2");
    EXPECT_EQ(std::string(stg.next_group_label), "Chorus");

    EXPECT_EQ(prezent_next_slide(engine), PREZENT_OK); // Effective index 3 -> second Chorus (master 1)
    EXPECT_EQ(prezent_get_render_snapshot(engine, &main_snap), PREZENT_OK);
    EXPECT_EQ(main_snap.live_slide_index, 3);
    EXPECT_EQ(std::string(main_snap.live_group_label), "Chorus");

    // Edit master Chorus (master_slide_index = 1) live: updates live slide AND every repeated Chorus!
    EXPECT_EQ(prezent_update_slide_details(
        engine, song_id, 1, "Sing HALLELUJAH forevermore", "Chorus", "#10B981", "Full band in!"), PREZENT_OK);
    EXPECT_EQ(prezent_get_render_snapshot(engine, &main_snap), PREZENT_OK);
    EXPECT_EQ(std::string(main_snap.live_slide_text), "Sing HALLELUJAH forevermore");
    EXPECT_EQ(prezent_list_effective_slides(engine, song_id, eff, 16), 6);
    EXPECT_EQ(std::string(eff[1].text), "Sing HALLELUJAH forevermore");
    EXPECT_EQ(std::string(eff[3].text), "Sing HALLELUJAH forevermore");
    EXPECT_EQ(std::string(eff[5].text), "Sing HALLELUJAH forevermore");
    EXPECT_EQ(std::string(eff[5].notes), "Full band in!");

    // Phone Remote /v1/item/{id}/slides serves the 6 arranged slides!
    int32_t http_status = 0;
    char http_body[8192]{};
    const std::string slides_route = std::string("/v1/item/") + song_id + "/slides";
    EXPECT_EQ(prezent_dispatch_http_request(engine, "GET", slides_route.c_str(), &http_status, http_body, sizeof(http_body)), PREZENT_OK);
    EXPECT_EQ(http_status, 200);
    EXPECT_TRUE(std::string(http_body).find("\"index\":5") != std::string::npos);

    // Switch back to Master order ("")
    EXPECT_EQ(prezent_set_active_item_arrangement(engine, song_id, ""), PREZENT_OK);
    EXPECT_EQ(prezent_list_effective_slides(engine, song_id, eff, 16), 4);

    // Insert & Delete slide
    EXPECT_EQ(prezent_insert_slide(engine, song_id, 2, "Pre-Chorus", "#EC4899", "Build up slowly", "Drums swell"), PREZENT_OK);
    EXPECT_EQ(prezent_get_item_slide_count(engine, song_id), 5);
    EXPECT_EQ(prezent_delete_slide(engine, song_id, 2), PREZENT_OK);
    EXPECT_EQ(prezent_get_item_slide_count(engine, song_id), 4);

    // Apply theme to whole schedule, then delete custom theme & verify system theme deletion is blocked
    EXPECT_EQ(prezent_apply_theme_to_schedule(engine, theme_id), PREZENT_OK);
    EXPECT_TRUE(prezent_delete_theme(engine, "theme_fullscreen") != PREZENT_OK);
    EXPECT_EQ(prezent_delete_theme(engine, theme_id), PREZENT_OK);
    EXPECT_EQ(prezent_get_item_theme_id(engine, "item_amazing_grace", got_theme, sizeof(got_theme)), PREZENT_OK);
    EXPECT_EQ(std::string(got_theme), "");

    prezent_engine_destroy(engine);
}

void test_phaseB_stage_display_foreground_media_auto_advance_and_remote_media() {
    PrezentEngine* engine = prezent_engine_create(":memory:");
    EXPECT_TRUE(engine != nullptr);
    EXPECT_EQ(prezent_seed_demo_data(engine), PREZENT_OK);

    // 1. Native HDMI Stage Display deterministic RGBA bitmap rendering
    EXPECT_EQ(prezent_fire_slide_live(engine, "item_amazing_grace", 0), PREZENT_OK);
    EXPECT_EQ(prezent_set_stage_message(engine, "2 MIN LEFT - BAND READY"), PREZENT_OK);
    std::vector<uint8_t> stage_rgba(640 * 360 * 4, 0);
    EXPECT_EQ(prezent_render_stage_display_bitmap(engine, 640, 360, stage_rgba.data(), stage_rgba.size()), PREZENT_OK);
    uint64_t bright_pixels = 0;
    for (size_t i = 0; i < stage_rgba.size(); i += 4) {
        EXPECT_EQ(stage_rgba[i + 3], 255); // fully opaque confidence display
        if (stage_rgba[i] > 140 || stage_rgba[i + 1] > 140 || stage_rgba[i + 2] > 140) ++bright_pixels;
    }
    EXPECT_TRUE(bright_pixels > 500);

    // 2. Per-screen display assignments (DB screens + virtual/native "screen_stage")
    int32_t assigned = -99;
    EXPECT_EQ(prezent_set_screen_display_assignment(engine, "screen_main", 1), PREZENT_OK);
    EXPECT_EQ(prezent_set_screen_display_assignment(engine, "screen_stage", 2), PREZENT_OK);
    EXPECT_EQ(prezent_get_screen_display_assignment(engine, "screen_main", &assigned), PREZENT_OK);
    EXPECT_EQ(assigned, 1);
    EXPECT_EQ(prezent_get_screen_display_assignment(engine, "screen_stage", &assigned), PREZENT_OK);
    EXPECT_EQ(assigned, 2);
    // DB screens list still has 3 seeded screens and reflects updated display_index on screen_main
    PrezentScreenSummary screens[8]{};
    EXPECT_EQ(prezent_list_screens(engine, screens, 8), 3);
    bool main_has_1 = false;
    for (int i = 0; i < 3; ++i) {
        if (std::string(screens[i].id) == "screen_main" && screens[i].display_index == 1) main_has_1 = true;
    }
    EXPECT_TRUE(main_has_1);

    // 3. Foreground vs Background Media Mode + End Action
    EXPECT_EQ(prezent_set_active_media_ex(engine, "/tmp/announcement_video.mp4", true, PREZENT_MEDIA_END_NEXT_SLIDE), PREZENT_OK);
    PrezentRenderSnapshot snap{};
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_EQ(std::string(snap.active_media_path), "/tmp/announcement_video.mp4");
    EXPECT_EQ(snap.media_is_foreground, 1);
    EXPECT_EQ(snap.media_end_action, static_cast<uint8_t>(PREZENT_MEDIA_END_NEXT_SLIDE));

    EXPECT_EQ(prezent_set_active_media_background(engine, "/tmp/worship_loop.mp4"), PREZENT_OK);
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_EQ(snap.media_is_foreground, 0);
    EXPECT_EQ(snap.media_end_action, static_cast<uint8_t>(PREZENT_MEDIA_END_HOLD));

    EXPECT_EQ(prezent_clear_layers(engine, PREZENT_LAYER_MEDIA), PREZENT_OK);
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_EQ(std::string(snap.active_media_path), "");
    EXPECT_EQ(snap.media_is_foreground, 0);

    // 4. Per-slide Go-to-Next Auto-Advance Timer (Announcement Loop w/ wrap-around)
    char loop_id[64]{};
    EXPECT_EQ(prezent_create_song_from_text(
        engine, "Sunday Announcements", "Media", "Slide 1\nWelcome to Church!\n\nSlide 2\nYouth Group Wednesday 6PM\n",
        loop_id, sizeof(loop_id)), PREZENT_OK);
    EXPECT_EQ(prezent_set_slide_auto_advance(engine, loop_id, 0, 5), PREZENT_OK);
    EXPECT_EQ(prezent_set_slide_auto_advance(engine, loop_id, 1, 5), PREZENT_OK);
    int32_t adv_sec = 0;
    EXPECT_EQ(prezent_get_slide_auto_advance(engine, loop_id, 0, &adv_sec), PREZENT_OK);
    EXPECT_EQ(adv_sec, 5);

    prezent::show::testing::set_wall_clock_offset_ms(0);
    EXPECT_EQ(prezent_fire_slide_live(engine, loop_id, 0), PREZENT_OK);
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_EQ(snap.live_slide_index, 0);
    EXPECT_EQ(snap.live_auto_advance_seconds, 5);

    // Advance virtual clock by 6 seconds -> auto-advances to slide 1
    prezent::show::testing::set_wall_clock_offset_ms(6000);
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_EQ(snap.live_slide_index, 1);

    // Advance another 6 seconds -> wraps back around to slide 0 for continuous loop!
    prezent::show::testing::set_wall_clock_offset_ms(12000);
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_EQ(snap.live_slide_index, 0);
    prezent::show::testing::set_wall_clock_offset_ms(0);

    // 5. LAN / Phone Remote Media Transport Bridge (/v1/media/* + /v1/state media block)
    PrezentCoreMediaTelemetry mt{};
    mt.has_media = 1;
    mt.is_video = 1;
    mt.is_playing = 1;
    mt.is_foreground = 1;
    mt.position_sec = 22.5;
    mt.duration_sec = 90.0;
    mt.volume = 0.85f;
    std::snprintf(mt.media_path, sizeof(mt.media_path), "/tmp/bumper.mp4");
    EXPECT_EQ(prezent_publish_media_telemetry(engine, &mt), PREZENT_OK);

    int32_t status = 0;
    char body[8192]{};
    EXPECT_EQ(prezent_dispatch_http_request(engine, "GET", "/v1/state", &status, body, sizeof(body)), PREZENT_OK);
    EXPECT_EQ(status, 200);
    EXPECT_TRUE(std::string(body).find("\"is_foreground\":true") != std::string::npos);
    EXPECT_TRUE(std::string(body).find("bumper.mp4") != std::string::npos);

    EXPECT_EQ(prezent_dispatch_http_request(engine, "POST", "/v1/media/pause", &status, body, sizeof(body)), PREZENT_OK);
    EXPECT_EQ(status, 200);
    EXPECT_EQ(prezent_dispatch_http_request(engine, "POST", "/v1/media/seek?seconds=45.0", &status, body, sizeof(body)), PREZENT_OK);
    EXPECT_EQ(status, 200);
    EXPECT_EQ(prezent_dispatch_http_request(engine, "POST", "/v1/media/mute/toggle", &status, body, sizeof(body)), PREZENT_OK);
    EXPECT_EQ(status, 200);

    PrezentMediaCommand cmd{};
    EXPECT_EQ(prezent_poll_media_command(engine, &cmd), PREZENT_OK);
    EXPECT_EQ(cmd.kind, PREZENT_MEDIA_CMD_PAUSE);
    EXPECT_EQ(prezent_poll_media_command(engine, &cmd), PREZENT_OK);
    EXPECT_EQ(cmd.kind, PREZENT_MEDIA_CMD_SEEK);
    EXPECT_TRUE(cmd.value > 44.9 && cmd.value < 45.1);
    EXPECT_EQ(prezent_poll_media_command(engine, &cmd), PREZENT_OK);
    EXPECT_EQ(cmd.kind, PREZENT_MEDIA_CMD_TOGGLE_MUTE);
    EXPECT_EQ(prezent_poll_media_command(engine, &cmd), PREZENT_ERR_NOT_FOUND);

    prezent_engine_destroy(engine);
}

void test_phaseC_preview_render_audio_buses_pads_pco_oauth_and_service_intervals() {
    EXPECT_TRUE(prezent_abi_version() >= 15u);
    PrezentEngine* engine = prezent_engine_create(":memory:");
    EXPECT_TRUE(engine != nullptr);
    EXPECT_EQ(prezent_seed_demo_data(engine), PREZENT_OK);

    // 1. Live & Preview Screen RGBA Preview Render (Windows WinUI 3 + macOS parity)
    EXPECT_EQ(prezent_select_preview(engine, "item_amazing_grace", 0), PREZENT_OK);
    EXPECT_EQ(prezent_fire_slide_live(engine, "item_amazing_grace", 1), PREZENT_OK);
    std::vector<uint8_t> live_bmp(320 * 180 * 4, 0);
    std::vector<uint8_t> prev_bmp(320 * 180 * 4, 0);
    EXPECT_EQ(prezent_render_screen_preview_rgba(engine, "screen_main", false, 320, 180, live_bmp.data(), live_bmp.size()), PREZENT_OK);
    EXPECT_EQ(prezent_render_screen_preview_rgba(engine, "screen_main", true, 320, 180, prev_bmp.data(), prev_bmp.size()), PREZENT_OK);
    EXPECT_TRUE(live_bmp != prev_bmp); // Slide 1 live != Slide 0 preview!

    // 2. Multi-Bus Audio Routing, Delay & Ambient Worship Pad + REST API
    EXPECT_EQ(prezent_update_audio_bus(engine, "bus_stream", 5, 2, -3.5f, true), PREZENT_OK);
    PrezentAudioBusSummary buses[8]{};
    const int32_t bn = prezent_list_audio_buses(engine, buses, 8);
    bool checked_stream = false;
    for (int32_t i = 0; i < bn; ++i) {
        if (std::string(buses[i].id) == "bus_stream") {
            checked_stream = true;
            EXPECT_EQ(buses[i].channel_start, 5);
            EXPECT_TRUE(buses[i].gain_db < -3.4f && buses[i].gain_db > -3.6f);
            EXPECT_EQ(buses[i].muted, 1);
        }
    }
    EXPECT_TRUE(checked_stream);

    EXPECT_EQ(prezent_set_audio_output_delay_ms(engine, 125), PREZENT_OK);
    EXPECT_EQ(prezent_get_audio_output_delay_ms(engine), 125);
    EXPECT_EQ(prezent_set_audio_ndi_embed(engine, true), PREZENT_OK);
    EXPECT_TRUE(prezent_get_audio_ndi_embed(engine));

    EXPECT_EQ(prezent_start_worship_pad(engine, "Eb", 0.65f, 120, "bus_foh"), PREZENT_OK);
    PrezentWorshipPadState pad{};
    EXPECT_EQ(prezent_get_worship_pad_state(engine, &pad), PREZENT_OK);
    EXPECT_EQ(pad.active, 1);
    EXPECT_EQ(std::string(pad.key_name), "Eb");
    std::vector<float> pad_pcm(4096 * 2, 0.0f);
    EXPECT_EQ(prezent_render_worship_pad_pcm(engine, pad_pcm.data(), 4096, 48000), PREZENT_OK);
    EXPECT_TRUE(std::any_of(pad_pcm.begin(), pad_pcm.end(), [](float f) { return std::fabs(f) > 0.05f; }));

    int32_t status = 0;
    char body[8192]{};
    EXPECT_EQ(prezent_dispatch_http_request(engine, "POST", "/v1/pad/start?key=G&volume=0.5", &status, body, sizeof(body)), PREZENT_OK);
    EXPECT_EQ(status, 200);
    EXPECT_EQ(prezent_get_worship_pad_state(engine, &pad), PREZENT_OK);
    EXPECT_EQ(std::string(pad.key_name), "G");
    EXPECT_EQ(prezent_dispatch_http_request(engine, "POST", "/v1/pad/stop", &status, body, sizeof(body)), PREZENT_OK);
    EXPECT_EQ(status, 200);
    EXPECT_EQ(prezent_get_worship_pad_state(engine, &pad), PREZENT_OK);
    EXPECT_EQ(pad.active, 0);

    // 3. Planning Center Online PKCE + Service Type/Plan Parsers + CCLI # Dedup
    char ver[128]{}, chal[128]{}, st[128]{};
    EXPECT_EQ(prezent_pco_generate_pkce(ver, sizeof(ver), chal, sizeof(chal), st, sizeof(st)), PREZENT_OK);
    EXPECT_TRUE(std::strlen(ver) == 43 && std::strlen(chal) == 43 && std::strlen(st) >= 24);
    EXPECT_TRUE(std::string(ver) != std::string(chal));

    const std::string st_json = R"JSON({"data":[{"type":"ServiceType","id":"101","attributes":{"name":"Sunday Worship"}},{"type":"ServiceType","id":"102","attributes":{"name":"Youth Night"}}]})JSON";
    PrezentPcoServiceType stypes[8]{};
    EXPECT_EQ(prezent_pco_parse_service_types_json(st_json.data(), st_json.size(), stypes, 8), 2);
    EXPECT_EQ(std::string(stypes[0].name), "Sunday Worship");

    const std::string plans_json = R"JSON({"data":[{"type":"Plan","id":"555","attributes":{"title":"Easter Sunday","dates":"April 5, 2026","sort_date":"2026-04-05T09:00:00Z"}}]})JSON";
    PrezentPcoPlanSummary plans[8]{};
    EXPECT_EQ(prezent_pco_parse_plans_json("101", plans_json.data(), plans_json.size(), plans, 8), 1);
    EXPECT_EQ(std::string(plans[0].title), "Easter Sunday");
    EXPECT_EQ(std::string(plans[0].service_type_id), "101");

    // CCLI # deduplication: Amazing Grace (CCLI 22025) already exists in demo library!
    PrezentLibraryItemSummary before_lib[32]{};
    const int32_t lib_before = prezent_search_library_items(engine, "Amazing Grace", before_lib, 32);
    const std::string pco_dedup = R"JSON({"data":[{"type":"Item","id":"1","attributes":{"title":"Amazing Grace","item_type":"song"},"relationships":{"song":{"data":{"type":"Song","id":"s1"}}}}],"included":[{"type":"Song","id":"s1","attributes":{"title":"Amazing Grace","author":"John Newton","ccli_number":22025}}]})JSON";
    PrezentPcoSyncResult pco_res{};
    EXPECT_EQ(prezent_import_pco_plan_json(engine, pco_dedup.data(), pco_dedup.size(), &pco_res), PREZENT_OK);
    EXPECT_EQ(pco_res.ok, 1);
    EXPECT_TRUE(std::string(pco_res.message).find("matched by CCLI") != std::string::npos);
    const int32_t lib_after = prezent_search_library_items(engine, "Amazing Grace", before_lib, 32);
    EXPECT_EQ(lib_after, lib_before); // Reused existing library song instead of duplicating!

    // Loopback OAuth2 listener lifecycle
    uint16_t oauth_port = 0;
    EXPECT_EQ(prezent_pco_start_oauth_listener(engine, st, &oauth_port), PREZENT_OK);
    EXPECT_TRUE(oauth_port > 0);
    uint8_t ready = 1;
    char code_buf[128]{};
    EXPECT_EQ(prezent_pco_poll_oauth_code(engine, code_buf, sizeof(code_buf), &ready), PREZENT_OK);
    EXPECT_EQ(ready, 0);
    EXPECT_EQ(prezent_pco_stop_oauth_listener(engine), PREZENT_OK);

    // 4. Automated Wall-Clock Service Intervals Scheduler
    const std::time_t now_t = std::time(nullptr);
    std::tm tm_now{};
#ifdef _WIN32
    localtime_s(&tm_now, &now_t);
#else
    localtime_r(&now_t, &tm_now);
#endif
    PrezentServiceInterval iv{};
    std::snprintf(iv.name, sizeof(iv.name), "Auto Countdown Test");
    iv.weekday = -1;
    iv.hour_24 = tm_now.tm_hour;
    iv.minute = tm_now.tm_min;
    iv.enabled = 1;
    std::snprintf(iv.action_kind, sizeof(iv.action_kind), "timer_start");
    std::snprintf(iv.target_id, sizeof(iv.target_id), "timer_countdown");
    char iv_id[64]{};
    EXPECT_EQ(prezent_save_service_interval(engine, &iv, iv_id, sizeof(iv_id)), PREZENT_OK);
    EXPECT_TRUE(std::strlen(iv_id) > 0);

    PrezentServiceInterval listed[8]{};
    EXPECT_EQ(prezent_list_service_intervals(engine, listed, 8), 1);

    // Tick snapshot -> interval fires timer_countdown automatically!
    PrezentRenderSnapshot snap{};
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    PrezentTimerSummary timers[8]{};
    const int32_t tn = prezent_list_timers(engine, timers, 8);
    bool countdown_running = false;
    for (int32_t i = 0; i < tn; ++i) {
        if (std::string(timers[i].id) == "timer_countdown" && timers[i].state == PREZENT_TIMER_RUNNING) {
            countdown_running = true;
        }
    }
    EXPECT_TRUE(countdown_running);
    EXPECT_EQ(prezent_delete_service_interval(engine, iv_id), PREZENT_OK);
    EXPECT_EQ(prezent_list_service_intervals(engine, listed, 8), 0);

    prezent_engine_destroy(engine);
}

void test_phaseD_tier3_tier4_bilingual_watch_undo_stage_transitions_sync_captions_chords_lock_preflight() {
    EXPECT_EQ(prezent_abi_version(), 16u);
    PrezentEngine* engine = prezent_engine_create(":memory:");
    EXPECT_TRUE(engine != nullptr);
    EXPECT_EQ(prezent_seed_demo_data(engine), PREZENT_OK);

    // 1. Tier 3.1 Bilingual Dual-Language Slide + Theme Styling + Tier 4.3 Chords & Transposer
    EXPECT_EQ(prezent_update_slide_bilingual_and_chords(
                  engine, "item_amazing_grace", 0,
                  "Sublime gracia del Señor",
                  "[G]Amazing grace, how [C/E]sweet the [G]sound"),
              PREZENT_OK);
    EXPECT_EQ(prezent_fire_slide_live(engine, "item_amazing_grace", 0), PREZENT_OK);

    PrezentRenderSnapshot snap{};
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_EQ(std::string(snap.live_secondary_text), "Sublime gracia del Señor");

    std::vector<uint8_t> bilingual_bmp(320 * 180 * 4, 0);
    EXPECT_EQ(prezent_render_screen_preview_rgba(engine, "screen_main", false, 320, 180, bilingual_bmp.data(), bilingual_bmp.size()), PREZENT_OK);
    EXPECT_TRUE(std::any_of(bilingual_bmp.begin(), bilingual_bmp.end(), [](uint8_t b) { return b != 0; }));

    // ChordPro transpose (+2 semitones G -> A, C/E -> D/F#) & Nashville Number System (G -> 1, C/E -> 4/6)
    char tr_buf[256]{};
    EXPECT_EQ(prezent_transpose_chordpro("[G]Amazing [C/E]grace [Em7]sweet [Dsus4]sound", 2, false, "G", tr_buf, sizeof(tr_buf)), PREZENT_OK);
    EXPECT_EQ(std::string(tr_buf), "[A]Amazing [D/F#]grace [F#m7]sweet [Esus4]sound");
    EXPECT_EQ(prezent_transpose_chordpro("[G]Amazing [C/E]grace [Em7]sweet [Dsus4]sound", 0, true, "G", tr_buf, sizeof(tr_buf)), PREZENT_OK);
    EXPECT_EQ(std::string(tr_buf), "[1]Amazing [4/6]grace [6m7]sweet [5sus4]sound");

    PrezentStageSnapshot stg{};
    EXPECT_EQ(prezent_get_stage_snapshot(engine, &stg), PREZENT_OK);
    EXPECT_EQ(std::string(stg.current_secondary_text), "Sublime gracia del Señor");
    EXPECT_EQ(std::string(stg.current_chords_text), "[G]Amazing grace, how [C/E]sweet the [G]sound");
    EXPECT_EQ(std::string(stg.song_key), "G");
    EXPECT_TRUE(stg.slide_progress_0_to_1 > 0.0f && stg.slide_progress_0_to_1 <= 1.0f);

    // 2. Tier 3.2 Watch Folders & Smart Media Library
    namespace fs = std::filesystem;
    const fs::path wf_dir = fs::temp_directory_path() / "prezent_phaseD_watch_test";
    std::error_code ec;
    fs::remove_all(wf_dir, ec);
    fs::create_directories(wf_dir, ec);
    {
        std::ofstream(wf_dir / "worship_motion.mp4") << "dummy mp4";
        std::ofstream(wf_dir / "welcome_still.png") << "dummy png";
        std::ofstream(wf_dir / "ignored.txt") << "not media";
    }
    char wf_id[64]{};
    EXPECT_EQ(prezent_add_watch_folder(engine, wf_dir.string().c_str(), "Sunday Loops", "Motion", wf_id, sizeof(wf_id)), PREZENT_OK);
    EXPECT_TRUE(std::strlen(wf_id) > 0);
    PrezentWatchFolderInfo folders[8]{};
    EXPECT_EQ(prezent_list_watch_folders(engine, folders, 8), 1);
    EXPECT_EQ(folders[0].item_count, 2);

    PrezentMediaAssetInfo assets[16]{};
    const int32_t an = prezent_list_media_assets(engine, "Motion", "", assets, 16);
    EXPECT_EQ(an, 2);
    EXPECT_EQ(prezent_set_media_asset_tag(engine, assets[0].id, "Announcements"), PREZENT_OK);
    EXPECT_EQ(prezent_list_media_assets(engine, "Announcements", "", assets, 16), 1);

    // Delete one file and re-scan -> pruned cleanly!
    fs::remove(wf_dir / "welcome_still.png", ec);
    int32_t scanned_total = 0;
    EXPECT_EQ(prezent_scan_watch_folders(engine, &scanned_total), PREZENT_OK);
    EXPECT_EQ(scanned_total, 1);
    EXPECT_EQ(prezent_remove_watch_folder(engine, wf_id), PREZENT_OK);
    fs::remove_all(wf_dir, ec);

    // 3. Tier 3.3 Bounded 50-Step Undo / Redo Command Stack
    const int32_t sched_before = prezent_get_schedule_item_count(engine);
    EXPECT_TRUE(sched_before >= 2);
    EXPECT_EQ(prezent_clear_schedule(engine), PREZENT_OK);
    EXPECT_EQ(prezent_get_schedule_item_count(engine), 0);
    EXPECT_TRUE(prezent_can_undo(engine));
    char undo_lbl[128]{};
    EXPECT_EQ(prezent_undo(engine, undo_lbl, sizeof(undo_lbl)), PREZENT_OK);
    EXPECT_EQ(std::string(undo_lbl), "Clear Schedule");
    EXPECT_EQ(prezent_get_schedule_item_count(engine), sched_before);
    EXPECT_TRUE(prezent_can_redo(engine));
    EXPECT_EQ(prezent_redo(engine, undo_lbl, sizeof(undo_lbl)), PREZENT_OK);
    EXPECT_EQ(prezent_get_schedule_item_count(engine), 0);
    EXPECT_EQ(prezent_undo(engine, undo_lbl, sizeof(undo_lbl)), PREZENT_OK);
    EXPECT_EQ(prezent_get_schedule_item_count(engine), sched_before);

    // 4. Tier 3.4 Custom Stage Display Layout Editor
    PrezentStageLayoutConfig slayout{};
    EXPECT_EQ(prezent_get_active_stage_layout(engine, &slayout), PREZENT_OK);
    EXPECT_TRUE(slayout.widget_count >= 6);
    slayout.widgets[0].font_scale = 1.35f;
    slayout.widgets[1].visible = 0; // Hide clock
    EXPECT_EQ(prezent_save_stage_layout(engine, &slayout), PREZENT_OK);
    PrezentStageLayoutConfig slayout_rd{};
    EXPECT_EQ(prezent_get_active_stage_layout(engine, &slayout_rd), PREZENT_OK);
    EXPECT_TRUE(slayout_rd.widgets[0].font_scale > 1.3f && slayout_rd.widgets[1].visible == 0);
    std::vector<uint8_t> custom_stage_bmp(320 * 180 * 4, 0);
    EXPECT_EQ(prezent_render_stage_display_bitmap(engine, 320, 180, custom_stage_bmp.data(), custom_stage_bmp.size()), PREZENT_OK);
    EXPECT_TRUE(std::any_of(custom_stage_bmp.begin(), custom_stage_bmp.end(), [](uint8_t b) { return b != 0; }));
    EXPECT_EQ(prezent_reset_stage_layout_default(engine), PREZENT_OK);

    // 5. Tier 3.5 Global & Per-Slide Transitions
    EXPECT_EQ(prezent_set_transition_kind(engine, PREZENT_TRANSITION_SLIDE_LEFT), PREZENT_OK);
    EXPECT_EQ(prezent_get_transition_kind(engine), PREZENT_TRANSITION_SLIDE_LEFT);
    EXPECT_EQ(prezent_set_slide_transition(engine, "item_amazing_grace", 0, true, PREZENT_TRANSITION_PUSH_UP, 600), PREZENT_OK);
    EXPECT_EQ(prezent_get_render_snapshot(engine, &snap), PREZENT_OK);
    EXPECT_EQ(snap.transition_kind, static_cast<uint8_t>(PREZENT_TRANSITION_PUSH_UP));
    EXPECT_EQ(snap.transition_duration_ms, 600u);

    // 6. Tier 4.2 Congregational /captions Web Page & /api/captions/state
    EXPECT_EQ(prezent_set_live_captions_enabled(engine, true), PREZENT_OK);
    EXPECT_EQ(prezent_push_live_caption(engine, "Welcome to Sunday worship.", true), PREZENT_OK);
    int32_t http_code = 0;
    char http_buf[16384]{};
    EXPECT_EQ(prezent_dispatch_http_request(engine, "GET", "/captions", &http_code, http_buf, sizeof(http_buf)), PREZENT_OK);
    EXPECT_EQ(http_code, 200);
    EXPECT_TRUE(std::string(http_buf).find("Live Captions") != std::string::npos);
    EXPECT_EQ(prezent_dispatch_http_request(engine, "GET", "/api/captions/state", &http_code, http_buf, sizeof(http_buf)), PREZENT_OK);
    EXPECT_EQ(http_code, 200);
    EXPECT_TRUE(std::string(http_buf).find("Welcome to Sunday worship.") != std::string::npos);
    EXPECT_EQ(prezent_dispatch_http_request(engine, "GET", "/api/stage/state", &http_code, http_buf, sizeof(http_buf)), PREZENT_OK);
    EXPECT_EQ(http_code, 200);
    EXPECT_TRUE(std::string(http_buf).find("current_chords") != std::string::npos && std::string(http_buf).find("layout_widgets") != std::string::npos);

    // 7. Tier 4.1 Zero-Config LAN Multi-Machine Sync (Leader -> Follower Live Cue + Library Delta)
    char sync_state_json[8192]{};
    EXPECT_EQ(prezent_sync_export_leader_state_json(engine, sync_state_json, sizeof(sync_state_json)), PREZENT_OK);
    char sync_delta_json[65536]{};
    EXPECT_EQ(prezent_sync_export_delta_json(engine, "", sync_delta_json, sizeof(sync_delta_json)), PREZENT_OK);

    PrezentEngine* follower = prezent_engine_create(":memory:");
    EXPECT_TRUE(follower != nullptr);
    PrezentSyncDeltaResult delta_res{};
    EXPECT_EQ(prezent_sync_import_delta_json(follower, sync_delta_json, std::strlen(sync_delta_json), &delta_res), PREZENT_OK);
    EXPECT_EQ(delta_res.ok, 1);
    EXPECT_TRUE(delta_res.items_merged >= 1 && delta_res.schedule_items_synced >= 1);
    EXPECT_EQ(prezent_sync_apply_leader_state_json(follower, sync_state_json, std::strlen(sync_state_json)), PREZENT_OK);
    PrezentRenderSnapshot fsnap{};
    EXPECT_EQ(prezent_get_render_snapshot(follower, &fsnap), PREZENT_OK);
    EXPECT_EQ(std::string(fsnap.live_item_id), "item_amazing_grace");
    EXPECT_EQ(fsnap.live_slide_index, 0);
    EXPECT_EQ(std::string(fsnap.live_secondary_text), "Sublime gracia del Señor");
    prezent_engine_destroy(follower);

    // 8. Tier 4.4 Volunteer Booth Lock (SHA-256 salted PIN)
    uint8_t locked = 0, has_pin = 0;
    EXPECT_EQ(prezent_set_booth_lock(engine, true, "1234"), PREZENT_OK);
    EXPECT_EQ(prezent_get_booth_lock_status(engine, &locked, &has_pin), PREZENT_OK);
    EXPECT_EQ(locked, 1);
    EXPECT_EQ(has_pin, 1);
    EXPECT_EQ(prezent_unlock_booth(engine, "9999"), PREZENT_ERR_INVALID_ARG);
    EXPECT_EQ(prezent_unlock_booth(engine, "1234"), PREZENT_OK);
    EXPECT_EQ(prezent_get_booth_lock_status(engine, &locked, &has_pin), PREZENT_OK);
    EXPECT_EQ(locked, 0);

    // 9. Tier 4.5 1-Click Sunday Pre-Flight Check
    PrezentPreflightCheckItem pf[16]{};
    const int32_t pf_n = prezent_run_preflight_check(engine, pf, 16);
    EXPECT_TRUE(pf_n >= 6);
    bool found_media = false, found_ccli = false;
    for (int32_t i = 0; i < pf_n; ++i) {
        if (std::string(pf[i].id) == "media_integrity") {
            found_media = true;
            EXPECT_EQ(pf[i].status, PREZENT_PREFLIGHT_PASS);
        }
        if (std::string(pf[i].id) == "ccli_license") found_ccli = true;
    }
    EXPECT_TRUE(found_media && found_ccli);

    prezent_engine_destroy(engine);
}

} // namespace

int main() {
    EXPECT_EQ(prezent_abi_version(), PREZENT_ABI_VERSION);
    test_scripture_reference_parser();
    test_bible_importers_and_fts5_search();
    test_propresenter_and_easyworship_importers();
    test_deterministic_harfbuzz_text_and_schedule_crud();
    test_crash_journal_recovery_and_dual_mode_hot_switch();
    test_phase2_eight_layers_looks_timers_props_messages_stage();
    test_phase3_macros_slide_actions_audio_broadcast_rest_hap_osc_dmx();
    test_phase4_ecosystem_formats_bundles_ccli_pco_byok();
    test_phase4_fuzz_and_soak_chaos_hardening();
    test_phase5_edge_blend_recording_captions_rtl_i18n_and_plugin_sdk();
    test_songselect_dropin_lrclib_hymnary_and_offline_hymnal();
    test_first_class_bible_translations_esv_niv_nlt_nasb();
    test_web_url_lyric_extractor_and_lyric_editor();
    test_schedule_drag_drop_reorder_stress();
    test_powerpoint_visual_notes_and_presentation();
    test_propresenter_midi_and_blackmagic_integration();
    test_large_media_zip64_streaming_and_guards();
    test_fuzzy_scripture_search_and_autocomplete();
    test_reliability_regressions();
    test_phaseA_themes_copyright_arrangements_and_inline_edit();
    test_phaseB_stage_display_foreground_media_auto_advance_and_remote_media();
    test_phaseC_preview_render_audio_buses_pads_pco_oauth_and_service_intervals();
    test_phaseD_tier3_tier4_bilingual_watch_undo_stage_transitions_sync_captions_chords_lock_preflight();

    if (g_failures > 0) {
        std::cerr << g_failures << " assertion(s) failed.\n";
        return 1;
    }
    std::cout << "All Prezent core tests passed (version " << prezent_version_string() << ", C ABI v" << PREZENT_ABI_VERSION << ").\n";
    return 0;
}
