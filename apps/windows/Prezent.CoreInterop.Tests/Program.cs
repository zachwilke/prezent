using Prezent.CoreInterop;

static void AssertTrue(bool condition, string message)
{
    if (!condition)
    {
        Console.Error.WriteLine($"[FAIL] {message}");
        Environment.Exit(1);
    }
}

AssertTrue(PrezentNative.AbiVersion() == 10, "ABI version must equal 10");
AssertTrue(PrezentNative.VersionString().StartsWith("1.3.0"), "Version string must start with 1.3.0");

var plain = PrezentNative.ConvertRtfToPlainText(@"{\rtf1\ansi{\fonttbl{\f0 Arial;}}Be Thou my Vision\par O Lord of my heart\par}");
AssertTrue(plain.Contains("Be Thou my Vision\nO Lord of my heart"), $"Unexpected RTF output: {plain}");

using var vm = new EngineViewModel(":memory:", enableGpuRenderer: false);
AssertTrue(vm.ScheduleItems.Count == 3, "Demo schedule should contain 3 items");
AssertTrue(vm.HasDeterministicTextEngine, "HarfBuzz + FreeType deterministic text engine should be enabled");

// Classic Mode -> Go Live -> Hot-switch to Studio
vm.SetWorkspaceMode(PrezentWorkspaceMode.Classic);
vm.SelectScheduleItem("item_amazing_grace");
AssertTrue(vm.LiveSlideIndex == -1, "Preview selection in Classic mode must not disturb Live");
vm.GoLiveFromPreview();
AssertTrue(vm.LiveItemId == "item_amazing_grace" && vm.LiveSlideIndex == 0, "GoLive must commit Preview to Live");

vm.SetWorkspaceMode(PrezentWorkspaceMode.Studio);
AssertTrue(vm.LiveItemId == "item_amazing_grace" && vm.LiveSlideIndex == 0, "Hot-switch must keep Live untouched");

// Phase 2: Multi-Screen Audience Looks + Props + Messages + Stage Display via C# P/Invoke!
vm.SetActiveMediaBackground("/tmp/loop.mp4");
AssertTrue(vm.SetPropActive("prop_countdown", true), "Activating prop_countdown must succeed");
vm.FireMessage("Nursery Alert: #104", 30);
vm.SetStageMessage("Repeat Chorus 2x");

var mainSnap = vm.GetSnapshotForScreen("screen_main");
var streamSnap = vm.GetSnapshotForScreen("screen_livestream");
AssertTrue(mainSnap.ThemeStyle == PrezentThemeLayoutStyle.Fullscreen && !mainSnap.TransparentBackground,
    "Main Sanctuary must use Fullscreen opaque theme");
AssertTrue(mainSnap.GetActivePropsText() == "Service begins in 05:00",
    $"Prop linked timer token must resolve, got: {mainSnap.GetActivePropsText()}");
AssertTrue(mainSnap.GetActiveMessageText() == "Nursery Alert: #104",
    "Active message text must propagate");
AssertTrue(streamSnap.ThemeStyle == PrezentThemeLayoutStyle.LowerThird && streamSnap.TransparentBackground,
    "Livestream screen must receive Lower-Third transparent alpha-key Look override");
AssertTrue((streamSnap.ActiveLayersMask & (uint)PrezentLayerFlags.Media) == 0,
    "Livestream Lower-Third Look must suppress background media layer");

var stage = vm.GetStageSnapshot();
AssertTrue(stage.GetCurrentSlideText().Contains("Amazing grace"), "Stage current slide must match Live");
AssertTrue(stage.GetNextSlideText().Contains("grace that taught"), "Stage next slide must show Verse 2");
AssertTrue(stage.GetStageMessage() == "Repeat Chorus 2x", "Stage message must match");
AssertTrue(stage.GetPrimaryTimerText() == "05:00", "Stage primary timer must report 05:00");

// Phase 3: Macros, Slide Actions, Multi-Channel Audio, Live Camera Input & OpenAPI 3.1 REST via C# P/Invoke!
AssertTrue(vm.Macros.Count >= 4, "Default Sunday macros must be seeded");
AssertTrue(vm.AudioBuses.Count == 3, "Default 3 audio buses (FOH, Stream, Stage) must be seeded");

AssertTrue(vm.TriggerMacro("macro_sermon_mode"), "Triggering macro_sermon_mode must succeed");
var sermonSnap = vm.GetSnapshotForScreen("screen_main");
AssertTrue(sermonSnap.GetActiveLookId() == "look_sermon", "Sermon macro must switch Look to look_sermon");

AssertTrue(vm.AttachMacroToSlide("item_amazing_grace", 1, "macro_worship_mode"), "Attaching macro to slide 1 must succeed");
AssertTrue(vm.NextSlide(), "NextSlide must advance to slide 1");
AssertTrue(vm.LiveSlideIndex == 1, "Live slide index must now be 1");
AssertTrue(vm.GetSnapshotForScreen("screen_main").GetActiveLookId() == "look_worship",
    "Advancing to slide 1 must auto-fire attached macro_worship_mode");

var (httpCode, httpBody) = vm.DispatchHttpRequest("POST", "/v1/macro/macro_sermon_mode/trigger");
AssertTrue(httpCode == 200 && httpBody.Contains("\"ok\":true"), $"OpenAPI macro trigger failed: {httpCode} {httpBody}");
AssertTrue(vm.GetSnapshotForScreen("screen_main").GetActiveLookId() == "look_sermon",
    "OpenAPI REST macro trigger must update active look");

var (remoteCode, remoteHtml) = vm.DispatchHttpRequest("GET", "/remote");
AssertTrue(remoteCode == 200 && remoteHtml.Contains("Prezent Remote"), "Wi-Fi Remote HTML5 page must render");

var trackId = vm.AddAudioTrack("Walk-In Acoustic", "/tmp/walk_in.wav", "bus_stream", loopEnabled: true);
AssertTrue(!string.IsNullOrEmpty(trackId) && vm.PlayAudioTrack(trackId!), "Adding & playing audio track must succeed");
AssertTrue(vm.SetLiveVideoInputEnabled(true), "Enabling live video input Layer 2 must succeed");

var bstatus = vm.GetBroadcastStatus();
AssertTrue(bstatus.GetActiveAudioBusId() == "bus_stream" && bstatus.ActiveAudioChannelStart == 3,
    "Stream audio bus must route to channel 3");
AssertTrue(bstatus.LiveVideoInputEnabled == 1, "Live video input Layer 2 flag must be active");
AssertTrue((vm.GetSnapshotForScreen("screen_main").ActiveLayersMask & (uint)PrezentLayerFlags.VideoInput) != 0,
    "Main snapshot must include Layer 2 VideoInput bit");
vm.StopAudio();

// Phase 4: Ecosystem Formats, .pztpkg Bundles, CCLI Auto-Reporting, PCO Sync & BYOK Bible APIs via C# P/Invoke!
var tmpDir = Path.Combine(Path.GetTempPath(), $"prezent_cs_p4_{Guid.NewGuid():N}");
Directory.CreateDirectory(tmpDir);
try
{
    // 1. ChordPro import
    var choPath = Path.Combine(tmpDir, "holy.cho");
    File.WriteAllText(choPath, "{title: Holy Forever}\n{artist: Chris Tomlin}\n{ccli: 7201044}\n{soc}\n[G]Jesus Your name is the [C]highest\n{eoc}\n");
    var fmt = vm.ImportFormatFile(choPath);
    AssertTrue(fmt.Ok == 1 && fmt.GetFormatDetected() == "ChordPro", $"ChordPro import failed: {fmt.GetMessage()}");
    vm.FireSlideLive(fmt.GetFirstItemId(), 0);

    // 2. CCLI Auto-Reporting + CSV export
    vm.RefreshCcliUsage();
    AssertTrue(vm.CcliUsage.Any(c => c.CcliNumber == "7201044" && c.SongTitle == "Holy Forever"),
        "Firing imported song live must auto-record CCLI usage");
    var csvPath = Path.Combine(tmpDir, "ccli.csv");
    AssertTrue(vm.ExportCcliReport(csvPath, "csv") && File.ReadAllText(csvPath).Contains("7201044"),
        "CCLI CSV report export must contain song CCLI number");

    // 3. .pztpkg Bundle export + round-trip import into clean EngineViewModel
    var pkgPath = Path.Combine(tmpDir, "Sunday.pztpkg");
    var exp = vm.ExportPztpkg(pkgPath, includeMedia: false);
    AssertTrue(exp.Ok == 1 && exp.ItemsCount == 3, $"ExportPztpkg failed: {exp.GetMessage()}");
    using (var vm2 = new EngineViewModel(":memory:", enableGpuRenderer: false))
    {
        var imp = vm2.ImportPztpkg(pkgPath, Path.Combine(tmpDir, "media"));
        AssertTrue(imp.Ok == 1 && imp.ItemsCount == 3, $"ImportPztpkg failed: {imp.GetMessage()}");
    }

    // 4. Planning Center OAuth2 PKCE URL + JSON:API Plan sync
    var pcoUrl = vm.BuildPcoOAuthUrl("cid_win", "prezent://pco", "chal_123", "state_ok");
    AssertTrue(pcoUrl.Contains("code_challenge_method=S256"), $"Unexpected PCO OAuth URL: {pcoUrl}");
    var pcoJson = """{"data":[{"type":"Item","id":"1","attributes":{"title":"Gratitude","item_type":"song"},"relationships":{"song":{"data":{"type":"Song","id":"s1"}},"arrangement":{"data":{"type":"Arrangement","id":"a1"}}}}],"included":[{"type":"Song","id":"s1","attributes":{"title":"Gratitude","author":"Brandon Lake","ccli_number":7158417}},{"type":"Arrangement","id":"a1","attributes":{"lyrics":"So I throw up my hands and praise You again"}}]}""";
    var pcoRes = vm.ImportPcoPlanJson(pcoJson);
    AssertTrue(pcoRes.Ok == 1 && pcoRes.SongsImported == 1, $"PCO plan sync failed: {pcoRes.GetMessage()}");

    // 5. BYOK Bible API URL + Crossway ESV JSON ingestion
    var esvUrl = vm.BuildByokBibleUrl("esv", "", "John 3:16");
    AssertTrue(esvUrl.Contains("api.esv.org/v3/passage/text"), $"Unexpected ESV URL: {esvUrl}");
    var esvJson = """{"canonical":"John 3:16","passages":["[16] For God so loved the world, that he gave his only Son."]}""";
    var esvRes = vm.IngestByokBibleJson("esv", "ESV", esvJson);
    AssertTrue(esvRes.Ok == 1 && esvRes.VersesImported == 1, "BYOK ESV JSON ingestion must cache verse");
    var esvLookup = vm.LookupScripture("ESV", "John 3:16");
    AssertTrue(esvLookup.HasValue && esvLookup.Value.Text.Contains("gave his only Son"), "Cached BYOK ESV verse must resolve");
}
finally
{
    if (Directory.Exists(tmpDir)) Directory.Delete(tmpDir, recursive: true);
}

// FTS5 Scripture keyword search & Drag-and-Drop to Schedule
var hits = vm.SearchScriptureKeyword("BSB", "shepherd");
AssertTrue(hits.Count >= 1 && hits[0].Reference == "Psalms 23:1", "FTS5 Scripture search must find Psalm 23:1");
var scrId = vm.AddScriptureToSchedule("BSB", "jn 3:16-17", insertIndex: 1);
AssertTrue(!string.IsNullOrEmpty(scrId) && vm.ScheduleItems.Count >= 5, "Scripture schedule insert must succeed");

// Phase 5: Edge Blending/Warping, Program Recording/RTMP, Live Captions, RTL/i18n & C ABI Plugin SDK via C# P/Invoke!
var warp = vm.GetScreenWarp("screen_main");
warp.BlendLeft = 0.15f;
warp.BlendRight = 0.15f;
warp.LedCropW = 0.5f;
AssertTrue(vm.SetScreenWarp(warp), "Persisting screen warp/edge-blend must succeed");
var warpRead = vm.GetScreenWarp("screen_main");
AssertTrue(MathF.Abs(warpRead.BlendLeft - 0.15f) < 0.001f && MathF.Abs(warpRead.LedCropW - 0.5f) < 0.001f,
    "Screen warp/LED crop must round-trip cleanly");

AssertTrue(vm.StartProgramRecording("/tmp/prezent_cs_prog.mp4", 8000, useHevc: false), "Starting program recording must succeed");
AssertTrue(vm.SetRtmpStream(true, "rtmp://live.example.org/app/stream"), "Enabling RTMP stream must succeed");
AssertTrue(vm.SetLiveCaptionsEnabled(true), "Enabling live captions must succeed");
AssertTrue(vm.PushLiveCaption("Grace and peace to you today.", isFinal: true), "Pushing live caption must succeed");

AssertTrue(vm.SetLocale("es"), "Setting locale to Spanish must succeed");
AssertTrue(vm.TranslateUiKey("go_live") == "En Vivo", $"Unexpected ES translation: {vm.TranslateUiKey("go_live")}");
AssertTrue(vm.SetLocale("he"), "Setting locale to Hebrew must succeed");
var prodStatus = vm.GetProductionStatus();
AssertTrue(prodStatus.IsRecording == 1 && prodStatus.IsStreamingRtmp == 1 && prodStatus.LiveCaptionsEnabled == 1 && prodStatus.LocaleIsRtl == 1,
    "Production status flags must match active recording, RTMP, captions, and Hebrew RTL");
AssertTrue(prodStatus.GetActiveCaptionText().Contains("Grace and peace"), "Active caption text must propagate");
vm.StopProgramRecording();

// SongSelect Drop-In: Smart Clipboard Parser, LRCLIB/Hymnary Online Search & Offline Public-Domain Hymnal via C# P/Invoke!
var ssPaste = "Goodness of God\n\nVerse 1\nI love You Lord\nOh Your mercy never fails me\n\nChorus\nAll my life You have been faithful\n\nCCLI Song # 7117726\nJenn Johnson\n© 2018 Bethel Music Publishing\n";
var ssPrev = vm.InspectSmartPaste(ssPaste);
AssertTrue(ssPrev.Detected == 1 && ssPrev.GetFormatKind() == "SongSelect" && ssPrev.GetCcliNumber() == "7117726",
    $"SongSelect smart clipboard detection failed: {ssPrev.GetFormatKind()} {ssPrev.GetCcliNumber()}");
var ssImp = vm.ImportSmartPaste(ssPaste, addToSchedule: true);
AssertTrue(ssImp.Ok == 1 && ssImp.SlidesImported == 2, "SongSelect smart paste import must succeed");

var lrcUrl = vm.BuildOnlineSongSearchUrl("lrclib", "Living Hope");
AssertTrue(lrcUrl.Contains("lrclib.net/api/search?q=Living+Hope"), $"Unexpected LRCLIB URL: {lrcUrl}");
var lrcHits = vm.ParseOnlineSongSearchJson("lrclib", """[{"id":1,"trackName":"Living Hope","artistName":"Phil Wickham","plainLyrics":"How great the chasm\n\nHallelujah praise the One"}]""");
AssertTrue(lrcHits.Count == 1 && lrcHits[0].GetTitle() == "Living Hope", "LRCLIB JSON parsing must succeed");
var lrcId = vm.ImportOnlineSongHit(lrcHits[0], addToSchedule: true);
AssertTrue(!string.IsNullOrEmpty(lrcId), "Importing LRCLIB hit must succeed");

var pdAdded = vm.SeedPublicDomainHymnal();
AssertTrue(pdAdded == 25, $"Expected 25 offline public-domain hymns seeded, got {pdAdded}");
AssertTrue(vm.SeedPublicDomainHymnal() == 0, "Re-seeding public-domain hymnal must be idempotent");

// First-Class Bible Translations (BSB, ESV, NIV, NLT, NASB, WEB, KJV) & Smart Scripture Paste via C# P/Invoke!
AssertTrue(vm.BibleTranslations.Count >= 7, "Canonical Bible registry must include BSB, ESV, NIV, NLT, NASB, WEB, KJV");
AssertTrue(vm.BibleTranslations.Any(b => b.Abbreviation == "ESV" && b.Provider == "esv"), "ESV must be registered");
AssertTrue(vm.BibleTranslations.Any(b => b.Abbreviation == "NIV" && b.DefaultApiBibleId == "78a9f6124f344018-01"), "NIV must be pre-wired with API.Bible ID");
AssertTrue(vm.BibleTranslations.Any(b => b.Abbreviation == "NLT" && b.Provider == "nlt"), "NLT must be registered with Tyndale provider");
AssertTrue(vm.BibleTranslations.Any(b => b.Abbreviation == "NASB" && b.DefaultApiBibleId == "a761ca71e0b3ddcf-01"), "NASB must be pre-wired with API.Bible ID");

var nltUrl = vm.BuildByokBibleUrl("nlt", "", "John 3:16-17");
AssertTrue(nltUrl.Contains("api.nlt.to/api/passages?ref=John.3.16-17&version=NLT&key=TEST"), $"Unexpected NLT URL: {nltUrl}");
var nivUrl = vm.BuildByokBibleUrl("api_bible", "NIV", "John 3:16");
AssertTrue(nivUrl.Contains("rest.api.bible/v1/bibles/78a9f6124f344018-01/passages/JHN.3.16"), $"Unexpected NIV URL: {nivUrl}");

var nltHtml = """<section><verse_export orig="jhn_3_16" bk="John" ch="3" vn="16"><p><span class="vn">16</span>For this is how God loved the world: He gave<span class="tn">footnote</span> his one and only Son.</p></verse_export></section>""";
var nltImp = vm.IngestByokBibleJson("nlt", "NLT", nltHtml);
AssertTrue(nltImp.Ok == 1 && nltImp.VersesImported == 1, $"NLT HTML ingestion failed: {nltImp.GetMessage()}");
var nltLookup = vm.LookupScripture("NLT", "John 3:16");
AssertTrue(nltLookup.HasValue && nltLookup.Value.Text.Contains("one and only Son") && !nltLookup.Value.Text.Contains("footnote"),
    "Cached NLT verse must resolve without footnote text");

var nasbPaste = vm.IngestScripturePaste("NASB", "John 3:16", "16 For God so loved the world, that He gave His only Son.");
AssertTrue(nasbPaste.Ok == 1 && nasbPaste.VersesImported == 1, $"NASB smart paste failed: {nasbPaste.GetMessage()}");
var nasbScheduleId = vm.AddScriptureToSchedule("NASB", "John 3:16");
AssertTrue(!string.IsNullOrEmpty(nasbScheduleId), "Adding pasted NASB passage to schedule must succeed");
AssertTrue(vm.BibleTranslations.First(b => b.Abbreviation == "NLT").CachedVerseCount == 1, "NLT cached verse count must update live");
AssertTrue(vm.BibleTranslations.First(b => b.Abbreviation == "NASB").CachedVerseCount == 1, "NASB cached verse count must update live");

// Web URL Lyric Importer & Interactive Lyric Editor via C# P/Invoke (ABI v9)!
AssertTrue(vm.ValidatePublicUrl("hymnary.org/text/be_thou_my_vision") == "https://hymnary.org/text/be_thou_my_vision", "Public URL normalizer must prepend https://");
AssertTrue(vm.ValidatePublicUrl("file:///etc/passwd") is null, "Non-HTTP schemes must be rejected");
AssertTrue(vm.ValidatePublicUrl("http://127.0.0.1/internal") is null, "Loopback URLs must be rejected");

var sampleWebHtml = """
    <html><head><title>Elevation Worship - Praise | Genius Lyrics</title></head>
    <body>
      <div data-lyrics-container="true">
        [Verse 1]<br/>
        G   D   Em   C<br/>
        let everything that has breath,<br/>
        [G]praise the [C]Lord!<br/>
        [Chorus]<br/>
        I&#39;ll praise in the valley, praise on the mountain99Embed
      </div>
    </body></html>
    """;
var draft = vm.ExtractLyricsFromWebHtml("https://genius.com/Elevation-worship-praise-lyrics", sampleWebHtml);
AssertTrue(draft.Ok && draft.Title == "Praise" && draft.Author == "Elevation Worship",
    $"Web lyric extraction failed: {draft.Message} ({draft.Title} / {draft.Author})");
AssertTrue(draft.Lyrics.Contains("I'll praise in the valley") && !draft.Lyrics.Contains("99Embed"),
    "Extracted lyrics must decode entities and strip Embed suffix");

var cleaned = vm.FormatLyrics(draft.Lyrics, PrezentLyricFormatFlags.CleanAll, maxLinesPerSlide: 2);
AssertTrue(cleaned.Contains("Let everything that has breath\nPraise the Lord!") && !cleaned.Contains("[G]") && !cleaned.Contains("Em"),
    $"Lyric improvement formatter failed: {cleaned}");

var savedSongId = vm.SaveEditedSong(draft.Title, draft.Author, "© 2023 Elevation Worship", "7213077", draft.SourceHost, cleaned, maxLinesPerSlide: 2, addToSchedule: true);
AssertTrue(!string.IsNullOrEmpty(savedSongId), "Saving edited song to library & schedule must succeed");

var captchaDraft = vm.ExtractLyricsFromWebHtml("https://protected.example.org/song", "<html><title>Just a moment...</title><body><div class=\"cf-turnstile\">Verify you are human</div></body></html>");
AssertTrue(!captchaDraft.Ok && captchaDraft.BlockedByCaptcha, "CAPTCHA page must be flagged honestly without bypass");

// Live GPU Acceleration Engine P/Invoke Verification (Apple Metal on macOS / Direct3D 11 NVIDIA/AMD/Intel on Windows)
using (var gpuVm = new EngineViewModel(":memory:", enableGpuRenderer: true))
{
    if (gpuVm.ActiveGpu is not null)
    {
        AssertTrue(gpuVm.GpuAdapters.Count >= 1, "At least one GPU adapter must be enumerated when GPU renderer initializes");
        var g = gpuVm.ActiveGpu;
        AssertTrue(!string.IsNullOrEmpty(g.Name) && !string.IsNullOrEmpty(g.Vendor) && !string.IsNullOrEmpty(g.Backend),
            $"GPU info fields must be populated: {g.Vendor} / {g.Name} / {g.Backend}");
        Console.WriteLine($"[C# GPU] {g.Vendor} — {g.Name} | {g.Backend} | {g.GpuFamily} | HW={g.IsHardwareAccelerated} | NV12={g.SupportsNv12ZeroCopy} | HAP={g.SupportsBcHapTextures}");
        gpuVm.FireSlideLive("item_amazing_grace", 0);
        gpuVm.PresentGpuFrame();
    }
    else
    {
        var requireGpu = Environment.GetEnvironmentVariable("PREZENT_REQUIRE_GPU") == "1";
        AssertTrue(!requireGpu, "PREZENT_REQUIRE_GPU=1 set, but no GPU device was available to EngineViewModel.");
        Console.WriteLine("[C# GPU] Headless environment (no Metal/DXGI device exposed to runner); verified graceful fallback.");
    }
}

// Drag-and-Drop Reorder, Exact-Slot Insertion, Duplicate-Item Safety & File Drop Routing Tests
AssertTrue(EngineViewModel.ComputeReorderTargetIndex(0, 0, 4) is null, "Drop before self must be no-op");
AssertTrue(EngineViewModel.ComputeReorderTargetIndex(0, 1, 4) is null, "Drop right after self must be no-op");
AssertTrue(EngineViewModel.ComputeReorderTargetIndex(0, 2, 4) == 1, "Move 0 -> slot 2 must land at index 1");
AssertTrue(EngineViewModel.ComputeReorderTargetIndex(0, 4, 4) == 3, "Move 0 -> end slot must land at index 3");
AssertTrue(EngineViewModel.ComputeReorderTargetIndex(3, 0, 4) == 0, "Move 3 -> top slot must land at index 0");
AssertTrue(EngineViewModel.ComputeReorderTargetIndex(3, 3, 4) is null, "Drop before last self must be no-op");
AssertTrue(EngineViewModel.ComputeReorderTargetIndex(3, 4, 4) is null, "Drop after last self must be no-op");
AssertTrue(EngineViewModel.ComputeReorderTargetIndex(-1, 0, 4) is null && EngineViewModel.ComputeReorderTargetIndex(0, 0, 1) is null,
    "Out-of-bounds or single-item reorder must return null");

using (var dndVm = new EngineViewModel(":memory:"))
{
    AssertTrue(dndVm.ScheduleItems.Count == 3, $"Fresh seeded schedule must have 3 items, got {dndVm.ScheduleItems.Count}");
    // Verify unique SortOrder per row
    AssertTrue(dndVm.ScheduleItems[0].SortOrder == 0 && dndVm.ScheduleItems[2].SortOrder == 2, "ScheduleItemDto SortOrder must be contiguous 0..N-1");

    var id0 = dndVm.ScheduleItems[0].ItemId;
    var id1 = dndVm.ScheduleItems[1].ItemId;
    var id2 = dndVm.ScheduleItems[2].ItemId;

    // Immediate drag reorder 2 -> 0 via payload parser (slot 0)
    AssertTrue(dndVm.HandleScheduleDropText($"prezent-schedule:2|{id2}", insertIndex: 0), "Drag payload 2 -> slot 0 must succeed");
    AssertTrue(dndVm.ScheduleItems[0].ItemId == id2 && dndVm.ScheduleItems[1].ItemId == id0 && dndVm.ScheduleItems[2].ItemId == id1,
        "Order after 2 -> 0 must be [id2, id0, id1]");

    // Drag Scripture mid-list at index 1
    AssertTrue(dndVm.HandleScheduleDropText("prezent-scripture:BSB|jn 3:16", insertIndex: 1), "Mid-list scripture drop at index 1 must succeed");
    AssertTrue(dndVm.ScheduleItems.Count == 4 && dndVm.ScheduleItems[1].Title.Contains("John 3:16"),
        $"Scripture must insert at exact slot 1, got '{dndVm.ScheduleItems[1].Title}'");

    // Duplicate item inserted at index 0 (reprise song) must have distinct SortOrder identity and reorder cleanly
    AssertTrue(dndVm.HandleScheduleDropText($"prezent-item:{id0}", insertIndex: 0), "Duplicate item drop at index 0 must succeed");
    AssertTrue(dndVm.ScheduleItems.Count == 5 && dndVm.ScheduleItems[0].ItemId == id0 && dndVm.ScheduleItems[0] != dndVm.ScheduleItems[3],
        "Duplicate schedule entries must remain distinct via SortOrder");
    AssertTrue(dndVm.ReorderScheduleItem(0, 4), "Reordering duplicate song from 0 -> 4 must succeed");
    AssertTrue(dndVm.ScheduleItems[4].ItemId == id0 && dndVm.ScheduleItems[0].ItemId == id2,
        "Duplicate reorder 0 -> 4 must place item at end cleanly");

    // Dropped Explorer file routing: media, audio, and song file at exact slot 0
    AssertTrue(dndVm.HandleDroppedFile("/tmp/motion_loop.mp4") == "media", "Dropped MP4 must route to live media background");
    AssertTrue(dndVm.ActiveMediaPath == "/tmp/motion_loop.mp4", "ActiveMediaPath must update from dropped MP4");
    AssertTrue(dndVm.HandleDroppedFile("/tmp/worship_pad.mp3") == "audio", "Dropped MP3 must route to audio bin");

    var tempCho = Path.Combine(Path.GetTempPath(), $"prezent_dnd_{Guid.NewGuid():N}.cho");
    try
    {
        File.WriteAllText(tempCho, "{title: Dragged Song}\n{artist: Booth Test}\n[C]Sing to the [G]Lord\n");
        AssertTrue(dndVm.HandleDroppedFile(tempCho, insertScheduleAt: 0) == "item", "Dropped .cho song must import and insert at slot 0");
        AssertTrue(dndVm.ScheduleItems[0].Title == "Dragged Song", $"Expected 'Dragged Song' at slot 0, got '{dndVm.ScheduleItems[0].Title}'");
    }
    finally
    {
        try { File.Delete(tempCho); } catch { }
    }

    // Mid-list removal must compact SortOrder 0..N-1 cleanly
    int countBeforeRemove = dndVm.ScheduleItems.Count;
    AssertTrue(dndVm.RemoveScheduleItem(1), "Mid-list remove must succeed");
    AssertTrue(dndVm.ScheduleItems.Count == countBeforeRemove - 1, "Count must decrement by 1 after remove");
    for (int i = 0; i < dndVm.ScheduleItems.Count; i++)
    {
        AssertTrue(dndVm.ScheduleItems[i].SortOrder == i, $"SortOrder must stay contiguous after remove at {i}");
    }
}

// Appearance Mode Tests (Booth Dark, Light Mode, Low Light Crowd Dimming + Bounds Safety)
using (var themeVm = new EngineViewModel(":memory:"))
{
    AssertTrue(themeVm.AppearanceMode == PrezentAppearanceMode.Dark, "Default appearance must be Booth Dark");
    AssertTrue(Math.Abs(themeVm.LowLightDimLevel - 0.45) < 0.001, "Default crowd dim level must be 45%");
    AssertTrue(themeVm.LowLightWarmFilter, "Warm sanctuary filter must default to enabled");

    themeVm.SetAppearanceMode(PrezentAppearanceMode.Light);
    AssertTrue(themeVm.AppearanceMode == PrezentAppearanceMode.Light, "Switching to Light Mode must succeed");

    // Toggle Low Light from Light Mode must enter Low Light and toggle back to Light Mode!
    themeVm.ToggleLowLightMode();
    AssertTrue(themeVm.AppearanceMode == PrezentAppearanceMode.LowLight, "ToggleLowLightMode must enter Low Light");
    themeVm.ToggleLowLightMode();
    AssertTrue(themeVm.AppearanceMode == PrezentAppearanceMode.Light, "Exiting Low Light must restore previous Light Mode");

    // Adjusting dimmer from Light Mode auto-activates Low Light and clamps safely within [0.15..0.78]
    themeVm.AdjustLowLightDim(0.95);
    AssertTrue(themeVm.AppearanceMode == PrezentAppearanceMode.LowLight && Math.Abs(themeVm.LowLightDimLevel - 0.78) < 0.001,
        $"Dimmer must clamp at max 0.78 so console never becomes unusable, got {themeVm.LowLightDimLevel}");
    themeVm.AdjustLowLightDim(-1.50);
    AssertTrue(Math.Abs(themeVm.LowLightDimLevel - 0.15) < 0.001,
        $"Dimmer must clamp at min 0.15, got {themeVm.LowLightDimLevel}");
}

// ABI v10: ProPresenter MIDI Engine, Blackmagic Design DeckLink Key+Fill & ATEM Switcher P/Invoke Tests
using (var proVm = new EngineViewModel(":memory:"))
{
    // ProPresenter MIDI Standard Map + Velocity Trigger Slide + MIDI Learn + Outbound Cue + Monitor Log
    var mappings = proVm.ListMidiMappings();
    AssertTrue(mappings.Count >= 24, $"Expected >=24 ProPresenter MIDI mappings, got {mappings.Count}");

    proVm.FireSlideLive("item_amazing_grace", 0);
    AssertTrue(proVm.ProcessIncomingMidi(0x90, 15, 3), "MIDI Note 15 Vel 3 must trigger Slide #3 (index 2)");
    AssertTrue(proVm.LiveSlideIndex == 2, $"Expected LiveSlideIndex == 2 after MIDI Note 15 Vel 3, got {proVm.LiveSlideIndex}");

    proVm.ArmMidiLearn("toggle_blackout");
    AssertTrue(proVm.GetArmedMidiLearn() == "toggle_blackout", "MIDI Learn must report armed action");
    AssertTrue(proVm.ProcessIncomingMidi(0xB0, 64, 127), "Incoming CC 64 must bind MIDI Learn");
    AssertTrue(string.IsNullOrEmpty(proVm.GetArmedMidiLearn()), "MIDI Learn must auto-disarm after capture");

    AssertTrue(proVm.SendMidiMessage(0, 1, 60, 127), "Outbound MIDI cue must succeed");
    var midiLog = proVm.ListMidiLog();
    AssertTrue(midiLog.Count >= 3 && midiLog[^1].IsOutbound == 1 && midiLog[^1].Data1 == 60, "MIDI monitor log must capture outbound cue");

    // Blackmagic DeckLink SDI Config, Pixel-Accurate Key+Fill Alpha Split & ATEM Switcher Commands
    var dl = proVm.GetDeckLinkConfig();
    dl.Enabled = 1;
    dl.KeyingMode = 1; // External Key + Fill for ATEM
    dl.PremultipliedAlpha = 1;
    dl.SetVideoMode("1080p60");
    AssertTrue(proVm.SetDeckLinkConfig(dl), "Setting Blackmagic DeckLink SDI config must succeed");

    var testPx = new byte[] { 200, 100, 50, 128, 255, 255, 255, 0 };
    AssertTrue(EngineViewModel.SplitDeckLinkAlphaKeyFill(testPx, 2, 1, premultipliedAlpha: true, out var fillPx, out var keyPx),
        "Blackmagic Key+Fill alpha splitter must succeed");
    AssertTrue(fillPx[0] == 100 && keyPx[0] == 128 && fillPx[4] == 0 && keyPx[4] == 0,
        $"Unexpected Key+Fill pixels: fill={fillPx[0]},{fillPx[4]} key={keyPx[0]},{keyPx[4]}");
    AssertTrue(proVm.SubmitDeckLinkRgbaFrame(testPx, 2, 1), "Submitting DeckLink RGBA frame must succeed");
    AssertTrue(proVm.GetDeckLinkConfig().FramesSubmitted == 1, "DeckLink submitted frame count must increment");

    var atem = proVm.GetAtemConfig();
    atem.Enabled = 1;
    atem.SetIpAddress("192.168.10.240");
    AssertTrue(proVm.SetAtemConfig(atem), "Configuring ATEM switcher must succeed");
    AssertTrue(proVm.SendAtemCommand("dsk1", 1) && proVm.GetAtemConfig().Dsk1OnAir == 1, "ATEM DSK 1 command must update state");
}

// Fast-Launch Deferred Startup Path Verification (Windows Sub-1s Critical Path)
using (var fastVm = new EngineViewModel(":memory:", enableGpuRenderer: false, deferSecondaryRefresh: true))
{
    AssertTrue(fastVm.ScheduleItems.Count == 3 && fastVm.SelectedSlides.Count >= 1,
        "Deferred startup critical path must immediately populate Schedule & SelectedSlides");
    AssertTrue(fastVm.LibraryItems.Count == 0 && fastVm.BibleTranslations.Count == 0,
        "Deferred startup must skip Library/Bible scans before first frame");
    fastVm.CompleteDeferredRefresh();
    AssertTrue(fastVm.LibraryItems.Count >= 3 && fastVm.BibleTranslations.Count >= 7,
        "CompleteDeferredRefresh must hydrate Library and Bible translations cleanly");
}

// Large-Media Helpers, Extended Formats (.hap/.mxf/.heic/.dng) & Lock-Free Async ZIP64 Bundle Export/Import
using (var bigVm = new EngineViewModel(":memory:", enableGpuRenderer: false))
{
    AssertTrue(bigVm.HandleDroppedFile("/tmp/sample_8k.hap") == "media", ".hap files must route to live media layer");
    AssertTrue(bigVm.HandleDroppedFile("/tmp/camera_raw.dng") == "media", "RAW .dng images must route to live media layer");
    AssertTrue(bigVm.HandleDroppedFile("/tmp/broadcast_master.mxf") == "media", ".mxf videos must route to live media layer");

    var bundlePath = Path.Combine(Path.GetTempPath(), $"prezent_async_zip64_{Guid.NewGuid():N}.pztpkg");
    var expRes = await bigVm.ExportPztpkgAsync(bundlePath, includeMedia: false);
    AssertTrue(expRes.Ok != 0 && File.Exists(bundlePath), "Async ZIP64 .pztpkg export must succeed");
    AssertTrue(!string.IsNullOrEmpty(EngineViewModel.FormatMediaFileSize(bundlePath)), "FormatMediaFileSize must format file bytes");
    var impRes = await bigVm.ImportPztpkgAsync(bundlePath, Path.Combine(Path.GetTempPath(), "prezent_async_media"));
    AssertTrue(impRes.Ok != 0 && impRes.ItemsCount >= 1, "Async ZIP64 .pztpkg import must succeed");
    try { File.Delete(bundlePath); } catch { }
}

// Keep-Awake / Sleep Prevention Option (Default ON, Toggleable OFF/ON, Released on Dispose)
using (var powerVm = new EngineViewModel(":memory:", enableGpuRenderer: false))
{
    AssertTrue(powerVm.PreventSleepWhileOpen, "PreventSleepWhileOpen must default to ON");
    AssertTrue(powerVm.IsSleepAssertionActive, "Sleep assertion must be active by default");
    powerVm.SetPreventSleepWhileOpen(false);
    AssertTrue(!powerVm.PreventSleepWhileOpen && !powerVm.IsSleepAssertionActive,
        "Toggling PreventSleepWhileOpen OFF must release sleep assertion");
    powerVm.PreventSleepWhileOpen = true;
    AssertTrue(powerVm.PreventSleepWhileOpen && powerVm.IsSleepAssertionActive,
        "Toggling PreventSleepWhileOpen back ON must re-acquire sleep assertion");

    // Fuzzy Scripture Search & Autocomplete via C# P/Invoke
    var johnSuggs = powerVm.SuggestScripture("BSB", "john");
    AssertTrue(johnSuggs.Any(s => s.Kind == PrezentScriptureSuggestionKind.Book && s.DisplayRef == "John" && s.Completion == "John "),
        "SuggestScripture('john') must autocomplete book John");
    AssertTrue(johnSuggs.Any(s => s.Kind == PrezentScriptureSuggestionKind.Verse && s.DisplayRef == "John 3:16"),
        "SuggestScripture('john') must surface John 3:16 immediately");
    var fuzzyWordSuggs = powerVm.SuggestScripture("BSB", "god so lovd wrld");
    AssertTrue(fuzzyWordSuggs.Count > 0 && fuzzyWordSuggs[0].DisplayRef == "John 3:16",
        "Fuzzy typo query 'god so lovd wrld' must resolve to John 3:16");
    var bookPlusWordSuggs = powerVm.SuggestScripture("BSB", "psalm shepherd");
    AssertTrue(bookPlusWordSuggs.Count > 0 && bookPlusWordSuggs[0].DisplayRef == "Psalms 23:1",
        "Mixed book+word query 'psalm shepherd' must resolve to Psalms 23:1");
}

Console.WriteLine("All Prezent v1.4 (ABI v10 + Visual PPTX + High-Hz Video + ProPresenter MIDI + Blackmagic DeckLink/ATEM + Large Media) C# tests passed!");
