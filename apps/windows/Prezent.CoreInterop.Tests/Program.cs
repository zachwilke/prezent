using Prezent.CoreInterop;
using System.Runtime.InteropServices;

static void AssertTrue(bool condition, string message)
{
    if (!condition)
    {
        Console.Error.WriteLine($"[FAIL] {message}");
        Environment.Exit(1);
    }
}

AssertTrue(PrezentNative.AbiVersion() == EngineViewModel.ExpectedAbiVersion && EngineViewModel.ExpectedAbiVersion == 16, "ABI version must equal 16");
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
AssertTrue(!string.IsNullOrEmpty(trackId), "Adding an audio track must succeed");
// This view model has no renderer, so nothing is refused: what a renderer cannot do is only known once
// one exists (see the capability checks in the GPU block below).
AssertTrue(vm.IsAudioPlaybackSupported && vm.IsProgramRecordingSupported && vm.IsRtmpStreamSupported && vm.IsLiveCameraSupported,
    "Without a renderer no capability may be reported missing");
AssertTrue(vm.PlayAudioTrack(trackId!), "Playing an audio track must succeed");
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

AssertTrue(vm.StartProgramRecording(Path.Combine(Path.GetTempPath(), "prezent_cs_prog.mp4"), 8000, useHevc: false), "Program recording must start");
AssertTrue(vm.SetRtmpStream(true, "rtmp://live.example.org/app/stream"), "RTMP streaming must start");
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
vm.SetRtmpStream(false, "");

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
AssertTrue(pdAdded >= 270, $"Expected the full offline public-domain hymnal (270+ hymns), got {pdAdded}");
AssertTrue(vm.SeedPublicDomainHymnal() == 0, "Re-seeding public-domain hymnal must be idempotent");

// A library opened for the first time: empty schedule, the hymnal, onboarding; a second open changes nothing.
{
    var newLibDir = Path.Combine(Path.GetTempPath(), $"prezent_cs_newlib_{Guid.NewGuid():N}");
    Directory.CreateDirectory(newLibDir);
    var newLibPath = Path.Combine(newLibDir, "prezent.sqlite3");
    using (var fresh = new EngineViewModel(newLibPath, enableGpuRenderer: false))
    {
        AssertTrue(fresh.IsNewLibrary, "A library created by this launch must report IsNewLibrary");
        AssertTrue(fresh.ScheduleItems.Count == 0, $"A new library's schedule must be empty, got {fresh.ScheduleItems.Count}");
        AssertTrue(fresh.LibraryItems.Count >= 270, $"A new library must list the public-domain hymnal, got {fresh.LibraryItems.Count}");
        AssertTrue(fresh.QueryLibraryItems("wretch", 8).Any(i => i.Title == "Amazing Grace"), "Amazing Grace must be searchable by its lyrics");
    }
    using (var reopened = new EngineViewModel(newLibPath, enableGpuRenderer: false))
    {
        AssertTrue(!reopened.IsNewLibrary, "Reopening a library must not report IsNewLibrary");
        AssertTrue(reopened.ScheduleItems.Count == 0, "Reopening must not add a sample service");
    }
    Directory.Delete(newLibDir, recursive: true);
}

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
        // Output health comes from the renderer: nothing was opened, so it must say so (and not warn about a display).
        gpuVm.RefreshStatus();
        AssertTrue(!gpuVm.IsAudienceOutputOpen, "No audience output was opened, so the renderer must report it closed");
        AssertTrue(!gpuVm.StatusWarning.Contains("audience"), $"A closed output must not raise a display warning: {gpuVm.StatusWarning}");

        // The display list behind the Windows display picker (the wrapper; the raw binding is checked below).
        var displays = gpuVm.ListDisplays();
        for (int i = 0; i < displays.Count; ++i)
        {
            AssertTrue(displays[i].Index == i, "A display's Index must be its position: that is what OpenAudienceOutput takes");
            Console.WriteLine($"[C# GPU] display {i}: {displays[i].Label} (id {displays[i].DisplayId})");
        }
        AssertTrue(displays.Count == 0 || displays[0].Label.EndsWith($"{displays[0].Width}x{displays[0].Height} (primary)"),
            "The picker label must read 'name — WxH (primary)' for the first display");
        AssertTrue(gpuVm.AudienceOutputDisplayId == 0, "A closed output is on no display");

        // Capability bits come from the renderer, and whatever it lacks must be refused with a notice
        // instead of setting state that nothing acts on. Both Metal (macOS) and D3D11 + WASAPI + MF (Windows)
        // implement audio playback and hardware MP4 program recording; RTMP remains unimplemented.
        Console.WriteLine($"[C# GPU] capabilities: audio={gpuVm.IsAudioPlaybackSupported} recording={gpuVm.IsProgramRecordingSupported} rtmp={gpuVm.IsRtmpStreamSupported} camera={gpuVm.IsLiveCameraSupported}");
        AssertTrue(!gpuVm.IsRtmpStreamSupported, "No renderer implements RTMP streaming yet");
        AssertTrue(gpuVm.IsAudioPlaybackSupported && gpuVm.IsProgramRecordingSupported,
            "Audio playback and program recording must be supported on both Metal and D3D11/WASAPI/MF");
        AssertTrue(!gpuVm.SetRtmpStream(true, "rtmp://live.example.org/app/stream") && gpuVm.Notice == EngineViewModel.RtmpUnsupportedNotice,
            $"RTMP must be refused with a notice, got '{gpuVm.Notice}'");
        AssertTrue(gpuVm.GetProductionStatus().IsStreamingRtmp == 0, "A refused stream must not be marked as running");
        var gpuTrack = gpuVm.AddAudioTrack("Capability Probe", Path.Combine(Path.GetTempPath(), "prezent_cs_missing.wav"), "bus_stream", loopEnabled: false);
        if (!gpuVm.IsAudioPlaybackSupported)
        {
            AssertTrue(!gpuVm.PlayAudioTrack(gpuTrack!) && gpuVm.Notice == EngineViewModel.AudioUnsupportedNotice, "Audio playback must be refused with a notice");
            AssertTrue(gpuVm.GetBroadcastStatus().GetActiveAudioTrackPath().Length == 0, "A refused audio track must not be marked as playing");
        }
        if (!gpuVm.IsProgramRecordingSupported)
        {
            AssertTrue(!gpuVm.StartProgramRecording(Path.Combine(Path.GetTempPath(), "prezent_cs_refused.mp4")) && gpuVm.Notice == EngineViewModel.RecordingUnsupportedNotice,
                "Program recording must be refused with a notice");
            AssertTrue(gpuVm.GetProductionStatus().IsRecording == 0, "A refused recording must not be marked as running");
        }
        AssertTrue(gpuVm.GetRecordingPath().Length == 0, "Nothing was recorded, so there is no recording file");
        // Renderer notices are polled with the status. A media file that does not exist must not break
        // the poll, whatever the renderer has to say about it.
        gpuVm.SetActiveMediaBackground(Path.Combine(Path.GetTempPath(), $"prezent_cs_missing_{Guid.NewGuid():N}.png"));
        for (int i = 0; i < 20; ++i) { gpuVm.PresentGpuFrame(); gpuVm.RefreshStatus(); Thread.Sleep(10); }
        Console.WriteLine($"[C# GPU] last notice: '{gpuVm.Notice}'");

        // Projector Alignment & Broadcast Calibration Test Patterns (GPU + Lossless PNG Export)
        AssertTrue(gpuVm.GetActiveTestPattern("screen_main") == PrezentTestPattern.None,
            "Test pattern must default to None");
        AssertTrue(gpuVm.SetTestPattern(PrezentTestPattern.AlignmentGrid, "screen_main"),
            "Setting per-screen Alignment Grid must succeed");
        AssertTrue(gpuVm.GetActiveTestPattern("screen_main") == PrezentTestPattern.AlignmentGrid,
            "screen_main must report AlignmentGrid");
        AssertTrue(gpuVm.GetActiveTestPattern("screen_stage") == PrezentTestPattern.None,
            "Other screens must remain None when setting per-screen pattern");
        AssertTrue(gpuVm.HasAnyActiveTestPattern, "HasAnyActiveTestPattern must be true");
        gpuVm.PresentGpuFrame();

        AssertTrue(gpuVm.SetTestPattern(PrezentTestPattern.EdgeBlend, screenId: null),
            "Setting global EdgeBlend pattern must succeed");
        AssertTrue(gpuVm.GetActiveTestPattern("screen_main") == PrezentTestPattern.EdgeBlend &&
                   gpuVm.GetActiveTestPattern("screen_stage") == PrezentTestPattern.EdgeBlend,
            "Global pattern must apply across all screens");
        AssertTrue(gpuVm.SetTestPattern(PrezentTestPattern.None, "screen_stage"),
            "Per-screen Off override under global pattern must succeed");
        AssertTrue(gpuVm.GetActiveTestPattern("screen_stage") == PrezentTestPattern.None &&
                   gpuVm.GetActiveTestPattern("screen_main") == PrezentTestPattern.EdgeBlend,
            "Turning off one screen under global pattern must preserve global on other screens");
        gpuVm.ClearAllTestPatterns();
        AssertTrue(!gpuVm.HasAnyActiveTestPattern && gpuVm.GetActiveTestPattern("screen_main") == PrezentTestPattern.None,
            "ClearAllTestPatterns must clear global and per-screen patterns");

        var pngOut = Path.Combine(Path.GetTempPath(), $"prezent_cs_pattern_{Guid.NewGuid():N}.png");
        try
        {
            AssertTrue(EngineViewModel.ExportTestPatternPng(PrezentTestPattern.SmpteBars, 640, 360, "SANCTUARY", pngOut),
                "ExportTestPatternPng must succeed");
            var pngBytes = File.ReadAllBytes(pngOut);
            AssertTrue(pngBytes.Length > 640 * 360 * 4 &&
                       pngBytes[0] == 0x89 && pngBytes[1] == 0x50 && pngBytes[2] == 0x4E && pngBytes[3] == 0x47,
                "Exported test pattern must be a valid lossless PNG");
        }
        finally
        {
            if (File.Exists(pngOut)) File.Delete(pngOut);
        }
        Console.WriteLine("[C# GPU] Projector calibration patterns & PNG export verified.");
    }
    else
    {
        var requireGpu = Environment.GetEnvironmentVariable("PREZENT_REQUIRE_GPU") == "1";
        AssertTrue(!requireGpu, "PREZENT_REQUIRE_GPU=1 set, but no GPU device was available to EngineViewModel.");
        Console.WriteLine("[C# GPU] Headless environment (no Metal/DXGI device exposed to runner); verified graceful fallback.");
    }
}

// Renderer capability / notice / recording-path bindings, called directly (argument checks and the serial contract).
unsafe
{
    var rawCore = PrezentNative.EngineCreate(":memory:");
    AssertTrue(rawCore != 0 && PrezentNative.GetLastCreateErrorCode() == PrezentCreateError.Ok, "A successful create must leave create error code OK");
    var rawRenderer = PrezentNative.RenderCreate(rawCore);
    var noticeBuf = stackalloc byte[512];
    noticeBuf[0] = (byte)'x';
    AssertTrue(PrezentNative.RenderGetLastNotice(0, noticeBuf, 512) == 0 && noticeBuf[0] == 0, "A null renderer has no notice and must clear the buffer");
    AssertTrue(PrezentNative.RenderGetCapabilities(0) == PrezentRenderCaps.None, "A null renderer has no capabilities");
    AssertTrue(PrezentNative.RenderGetRecordingPath(0, noticeBuf, 512) == PrezentStatus.InvalidArg, "A null renderer must be refused");
    if (rawRenderer != 0)
    {
        AssertTrue(PrezentNative.RenderGetRecordingPath(rawRenderer, null, 0) == PrezentStatus.InvalidArg, "A null path buffer must be refused");
        // Read until the renderer has nothing new, then the serial must hold still: it only moves with a new notice.
        uint serial = 0;
        for (int i = 0; i < 32; ++i)
        {
            var next = PrezentNative.RenderGetLastNotice(rawRenderer, noticeBuf, 512);
            if (next == serial) break;
            serial = next;
        }
        AssertTrue(PrezentNative.RenderGetLastNotice(rawRenderer, noticeBuf, 512) == serial, "The notice serial must not move without a new notice");
        AssertTrue(PrezentNative.RenderGetLastNotice(rawRenderer, null, 0) == serial, "Asking for the serial alone must work");
        // A 1-byte buffer can only hold the terminator; it must get exactly that.
        noticeBuf[0] = (byte)'x';
        PrezentNative.RenderGetLastNotice(rawRenderer, noticeBuf, 1);
        AssertTrue(noticeBuf[0] == 0, "A 1-byte notice buffer must be terminated, not overrun");

        // Display list (prezent_render_list_displays). No audience output is opened: the list alone is read.
        var displayBuf = stackalloc PrezentRenderDisplayInfo[16];
        AssertTrue(PrezentNative.RenderListDisplays(0, displayBuf, 16) == 0, "A null renderer has no displays");
        AssertTrue(PrezentNative.RenderListDisplays(rawRenderer, null, 16) == 0 && PrezentNative.RenderListDisplays(rawRenderer, displayBuf, 0) == 0,
            "A missing or empty display buffer must get nothing");
        int displayCount = PrezentNative.RenderListDisplays(rawRenderer, displayBuf, 16);
        AssertTrue(PrezentNative.RenderGetOutputStatus(rawRenderer, out var listStatus) == PrezentStatus.Ok && listStatus.IsOpen == 0,
            "Listing displays must not open an audience output");
        AssertTrue(displayCount == Math.Min(listStatus.DisplayCount, 16), $"The display list ({displayCount}) must match the output status' display count ({listStatus.DisplayCount})");
        if (displayCount == 0)
        {
            // A runner without any display (the same allowance as for a missing GPU device).
            AssertTrue(Environment.GetEnvironmentVariable("PREZENT_REQUIRE_GPU") != "1", "PREZENT_REQUIRE_GPU=1 set, but no display is attached.");
            Console.WriteLine("[C# displays] no display attached; list checks skipped.");
        }
        else
        {
            AssertTrue(displayBuf[0].IsPrimary != 0, "Display index 0 must be the primary display");
            var seenIds = new HashSet<uint>();
            for (int i = 0; i < displayCount; ++i)
            {
                var d = displayBuf[i];
                AssertTrue(d.GetName().Length != 0, $"Display {i} must have a name");
                AssertTrue(d.DisplayId != 0 && seenIds.Add(d.DisplayId), $"Display {i} must have its own non-zero id");
                AssertTrue(d.Width > 0 && d.Height > 0, $"Display {i} must have a size, got {d.Width}x{d.Height}");
                AssertTrue(i == 0 || d.IsPrimary == 0, "Only display 0 may be the primary display");
            }
            // The order is part of the contract (an index must mean the same display from one call to the next).
            var again = stackalloc PrezentRenderDisplayInfo[16];
            AssertTrue(PrezentNative.RenderListDisplays(rawRenderer, again, 16) == displayCount, "The display count must hold between two calls");
            for (int i = 0; i < displayCount; ++i)
                AssertTrue(again[i].DisplayId == displayBuf[i].DisplayId, $"Display {i} must keep its place between two calls");
            // A buffer for one display gets exactly the first one.
            var one = stackalloc PrezentRenderDisplayInfo[2];
            one[1].DisplayId = 0xDEADBEEF;
            AssertTrue(PrezentNative.RenderListDisplays(rawRenderer, one, 1) == 1 && one[0].DisplayId == displayBuf[0].DisplayId && one[1].DisplayId == 0xDEADBEEF,
                "A 1-entry buffer must get the primary display and nothing past it");
            Console.WriteLine($"[C# displays] {displayCount} display(s); primary: {displayBuf[0].GetName()} {displayBuf[0].Width}x{displayBuf[0].Height}");
        }

        // A/V sync test status, read with the test OFF (turning it on would beep through this machine's speakers).
        AssertTrue(PrezentNative.RenderGetAvSyncStatus(0, out _) == PrezentStatus.InvalidArg, "A null renderer must be refused");
        AssertTrue(PrezentNative.RenderGetAvSyncStatus(rawRenderer, out var avSync) == PrezentStatus.Ok,
            "prezent_render_get_av_sync_status must succeed on a fresh renderer");
        AssertTrue(avSync.Active == 0 && avSync.FlashActive == 0 && avSync.BeatCount == 0,
            "A fresh renderer has no A/V sync test running");
        AssertTrue(avSync.DelayMs == PrezentNative.GetAudioOutputDelayMs(rawCore),
            $"The A/V sync status must report the core's audio delay, got {avSync.DelayMs}");

        // Picture delay and automatic A/V measurement bindings. No capture device is ever opened: devices are
        // only counted, and the measurement is only started with made-up ids while the A/V sync test is off.
        AssertTrue(PrezentNative.RenderGetEffectiveVideoDelayMs(0, "screen_main") == 0, "A null renderer applies no picture delay");
        AssertTrue(PrezentNative.RenderGetEffectiveVideoDelayMs(rawRenderer, "screen_main") == 0,
            "No screen output is open, so no picture delay applies");
        int captureTotal = PrezentNative.RenderListCaptureDevices(null, 0);
        AssertTrue(captureTotal >= 0, $"Counting capture devices must not fail, got {captureTotal}");
        AssertTrue(PrezentNative.RenderGetAvSyncMeasurement(0, out _) == PrezentStatus.InvalidArg, "A null renderer must be refused");
        AssertTrue(PrezentNative.RenderGetAvSyncMeasurement(rawRenderer, out var measure) == PrezentStatus.Ok &&
                   measure.MeasureState == PrezentAvSyncMeasureState.Idle && measure.BeatsWanted == 0 && measure.GetMessage().Length == 0,
            "A fresh renderer has no measurement");
        AssertTrue(PrezentNative.RenderStartAvSyncMeasurement(rawRenderer, "screen_main", "prezent-test-no-such-camera", "prezent-test-no-such-mic", 3) != PrezentStatus.Ok,
            "A measurement must not start without the A/V sync test showing (or with unknown devices)");
        AssertTrue(PrezentNative.RenderCancelAvSyncMeasurement(rawRenderer) == PrezentStatus.Ok, "Cancelling with nothing running must succeed");
        PrezentNative.RenderCancelAvSyncMeasurement(0);   // must not crash ("safe to call at any time")
        AssertTrue(PrezentNative.RenderGetAvSyncMeasurement(rawRenderer, out measure) == PrezentStatus.Ok &&
                   measure.MeasureState == PrezentAvSyncMeasureState.Idle,
            "A refused start leaves the measurement idle");
        Console.WriteLine($"[C# A/V measurement] {captureTotal} capture device(s) listed; bindings OK");
        PrezentNative.RenderDestroy(rawRenderer);
    }
    PrezentNative.EngineDestroy(rawCore);

    // The A/V sync reference frame exports like the other built-in patterns.
    var avSyncPng = Path.Combine(Path.GetTempPath(), $"prezent_cs_avsync_{Guid.NewGuid():N}.png");
    try
    {
        AssertTrue(EngineViewModel.ExportTestPatternPng(PrezentTestPattern.AvSync, 640, 360, "SANCTUARY", avSyncPng),
            "Exporting the A/V sync pattern (8) must succeed");
        AssertTrue(new FileInfo(avSyncPng).Length > 0, "The exported A/V sync PNG must not be empty");
    }
    finally
    {
        if (File.Exists(avSyncPng)) File.Delete(avSyncPng);
    }
}

// Stream (NDI) audio delay and per-screen picture delay: set, clamp, persist (temp database only).
unsafe
{
    AssertTrue(Marshal.SizeOf<PrezentCaptureDeviceInfo>() == 392 && sizeof(PrezentCaptureDeviceInfo) == 392,
        $"PrezentCaptureDeviceInfo must be 392 bytes, got {Marshal.SizeOf<PrezentCaptureDeviceInfo>()}");
    AssertTrue(Marshal.SizeOf<PrezentAvSyncMeasurement>() == 336 && sizeof(PrezentAvSyncMeasurement) == 336,
        $"PrezentAvSyncMeasurement must be 336 bytes, got {Marshal.SizeOf<PrezentAvSyncMeasurement>()}");
    AssertTrue(Marshal.OffsetOf<PrezentAvSyncMeasurement>(nameof(PrezentAvSyncMeasurement.AudioMinusVideoMs)) == 16 &&
               Marshal.OffsetOf<PrezentAvSyncMeasurement>(nameof(PrezentAvSyncMeasurement.MeasuredAudioDelayMs)) == 56 &&
               Marshal.OffsetOf<PrezentAvSyncMeasurement>(nameof(PrezentAvSyncMeasurement.OutOfRange)) == 72 &&
               Marshal.OffsetOf<PrezentAvSyncMeasurement>(nameof(PrezentAvSyncMeasurement.Message)) == 80,
        "PrezentAvSyncMeasurement field offsets must match prezent_render_c.h");
    AssertTrue(Marshal.OffsetOf<PrezentCaptureDeviceInfo>(nameof(PrezentCaptureDeviceInfo.IsVideo)) == 384,
        "PrezentCaptureDeviceInfo.IsVideo must sit at byte 384");

    var delayDb = Path.Combine(Path.GetTempPath(), $"prezent_cs_delays_{Guid.NewGuid():N}.sqlite3");
    try
    {
        var c1 = PrezentNative.EngineCreate(delayDb);
        AssertTrue(c1 != 0, "A temp database engine must open");
        AssertTrue(PrezentNative.GetStreamAudioDelayMs(c1) == 0, "The stream audio delay defaults to 0");
        AssertTrue(PrezentNative.SetStreamAudioDelayMs(c1, 120) == PrezentStatus.Ok && PrezentNative.GetStreamAudioDelayMs(c1) == 120,
            "The stream audio delay must round-trip");
        AssertTrue(PrezentNative.SetStreamAudioDelayMs(c1, 9999) == PrezentStatus.Ok && PrezentNative.GetStreamAudioDelayMs(c1) == 500,
            "The stream audio delay clamps to 500 ms");
        AssertTrue(PrezentNative.SetStreamAudioDelayMs(c1, -20) == PrezentStatus.Ok && PrezentNative.GetStreamAudioDelayMs(c1) == 0,
            "The stream audio delay clamps to 0 ms");
        AssertTrue(PrezentNative.SetStreamAudioDelayMs(c1, 80) == PrezentStatus.Ok, "Setting the stream delay must succeed");
        AssertTrue(PrezentNative.GetAudioOutputDelayMs(c1) == 0, "The stream delay must not move the room delay");
        AssertTrue(PrezentNative.SetStreamAudioDelayMs(0, 10) == PrezentStatus.InvalidArg && PrezentNative.GetStreamAudioDelayMs(0) == 0,
            "A null engine must be refused");

        AssertTrue(PrezentNative.GetScreenVideoDelayMs(c1, "screen_main") == 0, "A screen's picture delay defaults to 0");
        AssertTrue(PrezentNative.SetScreenVideoDelayMs(c1, "screen_main", 250) == PrezentStatus.Ok &&
                   PrezentNative.GetScreenVideoDelayMs(c1, "screen_main") == 250, "The picture delay must round-trip");
        AssertTrue(PrezentNative.GetScreenVideoDelayMs(c1, "screen_lobby") == 0, "The picture delay is per screen");
        AssertTrue(PrezentNative.SetScreenVideoDelayMs(c1, "screen_main", 1000) == PrezentStatus.Ok &&
                   PrezentNative.GetScreenVideoDelayMs(c1, "screen_main") == 500, "The picture delay clamps to 500 ms");
        AssertTrue(PrezentNative.SetScreenVideoDelayMs(c1, "screen_main", -1) == PrezentStatus.Ok &&
                   PrezentNative.GetScreenVideoDelayMs(c1, "screen_main") == 0, "The picture delay clamps to 0 ms");
        AssertTrue(PrezentNative.SetScreenVideoDelayMs(c1, "screen_lobby", 40) == PrezentStatus.Ok, "Setting the lobby delay must succeed");
        AssertTrue(PrezentNative.SetScreenVideoDelayMs(0, "screen_main", 10) == PrezentStatus.InvalidArg &&
                   PrezentNative.GetScreenVideoDelayMs(0, "screen_main") == 0, "A null engine must be refused");
        PrezentNative.EngineDestroy(c1);

        var c2 = PrezentNative.EngineCreate(delayDb);
        AssertTrue(c2 != 0, "The temp database must reopen");
        AssertTrue(PrezentNative.GetStreamAudioDelayMs(c2) == 80, $"The stream delay must persist, got {PrezentNative.GetStreamAudioDelayMs(c2)}");
        AssertTrue(PrezentNative.GetScreenVideoDelayMs(c2, "screen_lobby") == 40, "The lobby picture delay must persist");
        AssertTrue(PrezentNative.GetScreenVideoDelayMs(c2, "screen_main") == 0, "A picture delay set back to 0 must stay 0");
        PrezentNative.EngineDestroy(c2);
    }
    finally
    {
        foreach (var f in new[] { delayDb, delayDb + "-wal", delayDb + "-shm", delayDb + "-journal" })
            if (File.Exists(f)) File.Delete(f);
    }

    // The view model's wrappers (this one has no GPU renderer).
    AssertTrue(vm.SetStreamAudioDelayMs(9999) && vm.StreamAudioDelayMs == 500, "The view model clamps the stream delay");
    AssertTrue(vm.SetStreamAudioDelayMs(35) && vm.StreamAudioDelayMs == 35, "The view model sets the stream delay");
    AssertTrue(vm.SetScreenVideoDelayMs("screen_main", 100) && vm.GetScreenVideoDelayMs("screen_main") == 100, "The view model sets a picture delay");
    AssertTrue(vm.SetScreenVideoDelayMs("screen_main", 0) && vm.GetScreenVideoDelayMs("screen_main") == 0, "The view model clears a picture delay");
    AssertTrue(vm.GetEffectiveVideoDelayMs("screen_main") == 0 && vm.GetAvSyncMeasurement() is null,
        "Without a renderer nothing is delayed or measured");
    AssertTrue(vm.StartAvSyncMeasurement("screen_main", "cam", "mic") == PrezentStatus.InvalidArg, "Without a renderer a measurement cannot start");
    AssertTrue(!vm.ApplyAvSyncMeasurement("screen_main", default), "Only a finished measurement can be applied");
    vm.SetStreamAudioDelayMs(0);
    Console.WriteLine("[C# delays] stream audio delay, per-screen picture delay and struct layouts OK");
}

// The remembered audience display is found again by name and resolution, wherever the engine lists it now.
{
    var laptopDisplay = new DisplayDto(0, 1, "Built-in", 1920, 1200, true);
    var stageDisplay = new DisplayDto(1, 2, "DELL U2720Q", 3840, 2160, false);
    var projectorDisplay = new DisplayDto(2, 3, "EPSON PJ", 1920, 1080, false);
    var chosenDisplay = new AudienceDisplayChoice("EPSON PJ", 1920, 1080, IsPrimary: false);
    AssertTrue(chosenDisplay.FindIn(new[] { laptopDisplay, stageDisplay, projectorDisplay })?.Index == 2, "The chosen display must be found by name and resolution");
    AssertTrue(chosenDisplay.FindIn(new[] { laptopDisplay, projectorDisplay with { Index = 1, DisplayId = 2 } })?.Index == 1, "It must be found at its new index after a cable moved");
    AssertTrue(chosenDisplay.FindIn(new[] { laptopDisplay, stageDisplay }) is null, "A display that is not attached must not match another one");
    AssertTrue(chosenDisplay.FindIn(new[] { laptopDisplay, projectorDisplay with { Width = 1280, Height = 720 } }) is null, "The same name at another resolution is not the remembered display");
    // The projector as the only display is the operator's screen now: never matched unless the primary was chosen.
    var onlyProjector = new[] { projectorDisplay with { Index = 0, IsPrimary = true } };
    AssertTrue(chosenDisplay.FindIn(onlyProjector) is null, "An external display that became the primary one must not be matched");
    AssertTrue((chosenDisplay with { IsPrimary = true }).FindIn(onlyProjector)?.Index == 0, "The primary display is matched when it is what the operator chose");
    AssertTrue((chosenDisplay with { IsPrimary = true }).FindIn(new[] { laptopDisplay, stageDisplay, projectorDisplay })?.Index == 2, "A display chosen as primary still matches when it is external now");
}

// Plugin list: failures / disabled were added to PrezentPluginSummary; a wrong mirror reads garbage here.
using (var pluginVm = new EngineViewModel(":memory:", enableGpuRenderer: false))
{
    AssertTrue(pluginVm.ListPlugins().Count == 0, "No plugin is loaded in a fresh engine");
    AssertTrue(new PluginDto("id", "Name", "1.0", "A", 3, 2, true).StatusText == "disabled after an error (2 failures)", "Disabled plugin wording");
    AssertTrue(new PluginDto("id", "Name", "1.0", "A", 3, 1, true).StatusText == "disabled after an error (1 failure)", "Disabled plugin wording (singular)");
    // The deliberately faulty plugin built with the core tests throws when a slide's text is "throw".
    var faultyPlugin = Environment.GetEnvironmentVariable("PREZENT_TEST_FAULTY_PLUGIN");
    if (!string.IsNullOrEmpty(faultyPlugin) && File.Exists(faultyPlugin))
    {
        AssertTrue(pluginVm.LoadPlugin(faultyPlugin), $"Loading the test plugin must succeed: {faultyPlugin}");
        var loaded = pluginVm.ListPlugins().Single(p => p.Id == "org.prezent.test.faulty");
        AssertTrue(loaded.Name == "Faulty Test Plugin" && loaded.Version == "0.0.1" && loaded.Author == "tests" && !loaded.Disabled && loaded.Failures == 0,
            $"A healthy plugin must be listed as running: {loaded}");
        var okSong = pluginVm.CreateSong("Plugin Probe", "Tests", "fine");
        var badSong = pluginVm.CreateSong("Plugin Fault", "Tests", "throw");
        AssertTrue(!string.IsNullOrEmpty(okSong) && !string.IsNullOrEmpty(badSong), "Creating the probe songs must succeed");
        pluginVm.FireSlideLive(okSong!, 0);
        var afterOk = pluginVm.ListPlugins().Single(p => p.Id == "org.prezent.test.faulty");
        AssertTrue(afterOk.EventsReceived >= 1 && !afterOk.Disabled && afterOk.Failures == 0, $"A handled event must be counted: {afterOk}");
        pluginVm.FireSlideLive(badSong!, 0);
        var afterFault = pluginVm.ListPlugins().Single(p => p.Id == "org.prezent.test.faulty");
        AssertTrue(afterFault.Disabled && afterFault.Failures == 1 && afterFault.EventsReceived == afterOk.EventsReceived + 1,
            $"A plugin that threw must be listed as disabled with one failure: {afterFault}");
        AssertTrue(afterFault.StatusText == "disabled after an error (1 failure)", $"Unexpected status text: {afterFault.StatusText}");
        Console.WriteLine($"[C# plugins] {afterFault.Name} {afterFault.Version}: {afterFault.StatusText}");
    }
    else
    {
        Console.WriteLine("[C# plugins] PREZENT_TEST_FAULTY_PLUGIN not set; skipped the disabled-plugin round trip.");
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
    // A buffer shorter than width*height*4 must be refused before the native side reads past its end,
    // including dimensions whose product overflows 32 bits (65536 * 65536 * 4 wraps to 0).
    AssertTrue(!proVm.SubmitDeckLinkRgbaFrame(testPx, 4, 4), "A too-short DeckLink frame buffer must be refused");
    AssertTrue(!proVm.SubmitDeckLinkRgbaFrame(testPx, 65536, 65536), "Overflowing DeckLink frame dimensions must be refused");
    AssertTrue(!EngineViewModel.SplitDeckLinkAlphaKeyFill(testPx, 65536, 65536, premultipliedAlpha: true, out var badFill, out var badKey)
        && badFill.Length == 0 && badKey.Length == 0, "Overflowing Key+Fill dimensions must be refused");
    AssertTrue(proVm.GetDeckLinkConfig().FramesSubmitted == 1, "Refused frames must not reach the DeckLink engine");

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
    AssertTrue(!bigVm.IsBusy, "IsBusy must clear when the background call has finished");

    // A dropped bundle is imported in the background: busy while it runs, a notice when it is done,
    // and a second drop meanwhile is refused instead of piling up.
    var busySeen = false;
    bigVm.PropertyChanged += (_, e) => { if (e.PropertyName == nameof(EngineViewModel.IsBusy) && bigVm.IsBusy) busySeen = true; };
    var dropTask = bigVm.HandleDroppedFileAsync(bundlePath);
    var secondDrop = bigVm.IsBusy ? await bigVm.HandleDroppedFileAsync(bundlePath) : null;
    AssertTrue(await dropTask == "bundle" && busySeen && !bigVm.IsBusy, "A dropped .pztpkg must import in the background and report busy meanwhile");
    AssertTrue(secondDrop is null, "A bundle dropped while another import runs must be refused");
    AssertTrue(bigVm.Notice.StartsWith("Imported "), $"A finished drop import must leave a notice, got '{bigVm.Notice}'");
    AssertTrue(await bigVm.HandleDroppedFileAsync(Path.Combine(Path.GetTempPath(), $"prezent_missing_{Guid.NewGuid():N}.pztpkg")) is null
        && bigVm.Notice.Contains("could not be imported"), $"A bundle that cannot be read must say so, got '{bigVm.Notice}'");
    AssertTrue(await bigVm.HandleDroppedFileAsync("/tmp/motion_loop.mp4") == "media", "Other dropped files keep their immediate routing");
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

// ABI v11: state-revision watcher, persistence health, remote access token, startup failure + quarantine
using (var v11 = new EngineViewModel(":memory:", enableGpuRenderer: false))
{
    v11.FireSlideLive("item_amazing_grace", 0);
    v11.WatchCoreState();
    AssertTrue(v11.LiveSlideIndex == 0, "Live slide must be 0 after firing it");

    // A change made behind the view model's back, the way the web remote, MIDI and macros make them.
    var (nextCode, _) = v11.DispatchHttpRequest("POST", "/v1/slide/next");
    AssertTrue(nextCode == 200, $"REST next-slide must succeed, got HTTP {nextCode}");
    AssertTrue(v11.LiveSlideIndex == 0, "Bound state is stale until the watcher runs");
    v11.WatchCoreState();
    AssertTrue(v11.LiveSlideIndex == 1, $"WatchCoreState must pick up the external slide change, got {v11.LiveSlideIndex}");

    v11.SetBlackout(true);
    AssertTrue(v11.IsBlackout, "IsBlackout must mirror the core snapshot");
    v11.SetBlackout(false);
    AssertTrue(!v11.IsBlackout, "IsBlackout must clear with the core snapshot");

    v11.RefreshStatus();
    AssertTrue(v11.StatusWarning.Contains("Temporary session"), $"An in-memory library must warn that nothing is saved: '{v11.StatusWarning}'");

    var token = v11.GetRemoteAccessToken();
    AssertTrue(token.Length >= 16, $"Remote access token must be present, got '{token}'");
    AssertTrue(v11.BuildRemoteUrl("192.168.1.20", 50050) == $"http://192.168.1.20:50050/remote?token={token}", "Remote URL must carry the token");
    var newToken = v11.RegenerateRemoteAccessToken();
    AssertTrue(newToken.Length >= 16 && newToken != token && v11.GetRemoteAccessToken() == newToken, "Regenerating must replace the remote access token");

    AssertTrue(Directory.Exists(v11.GetMediaStorageDir()), "Media storage folder must exist");
}

var brokenDir = Path.Combine(Path.GetTempPath(), $"prezent_cs_v11_{Guid.NewGuid():N}");
Directory.CreateDirectory(brokenDir);
try
{
    var brokenDb = Path.Combine(brokenDir, "prezent.sqlite3");
    File.WriteAllText(brokenDb, string.Concat(Enumerable.Repeat("this is not a sqlite database. ", 400)));

    EngineCreateException? createError = null;
    try { using var bad = new EngineViewModel(brokenDb, enableGpuRenderer: false); }
    catch (EngineCreateException ex) { createError = ex; }
    AssertTrue(createError is not null, "A corrupt library must not open (and must not be silently replaced)");
    AssertTrue(createError!.Reason.Length > 0 && createError.DbPath == brokenDb, "The reason the library did not open must be reported");
    AssertTrue(createError.Code == PrezentCreateError.Corrupt, $"A file that is not a database must be classified as corrupt, got {createError.Code}");
    Console.WriteLine($"[C# v11] corrupt library refused ({createError.Code}): {createError.Reason}");

    var movedTo = PrezentNative.QuarantineDatabase(brokenDb);
    AssertTrue(!string.IsNullOrEmpty(movedTo) && File.Exists(movedTo) && !File.Exists(brokenDb),
        $"Quarantine must move the damaged library aside and keep it, got '{movedTo}'");

    using (var fresh = new EngineViewModel(brokenDb, enableGpuRenderer: false))
    {
        fresh.RefreshStatus();
        AssertTrue(fresh.StatusWarning.Length == 0, $"A fresh on-disk library must have nothing to warn about: '{fresh.StatusWarning}'");
        var mediaDir = fresh.GetMediaStorageDir();
        AssertTrue(Path.GetFullPath(mediaDir).StartsWith(Path.GetFullPath(brokenDir), StringComparison.OrdinalIgnoreCase),
            $"Bundle media must be stored beside the library, got '{mediaDir}'");

        // A second copy on the same library: refused, and classified so the app offers Quit / a
        // temporary session and never "set aside" (the library is fine, it is just in use).
        EngineCreateException? inUse = null;
        try { using var second = new EngineViewModel(brokenDb, enableGpuRenderer: false); }
        catch (EngineCreateException ex) { inUse = ex; }
        AssertTrue(inUse is not null && inUse.Code == PrezentCreateError.AlreadyOpen,
            $"A library that is already open must be refused as AlreadyOpen, got {inUse?.Code.ToString() ?? "no error"}");
        AssertTrue(File.Exists(brokenDb), "A refused second open must leave the library in place");
    }
}
finally
{
    try { Directory.Delete(brokenDir, recursive: true); } catch { }
}

// Interactive Screen Positioning Studio: ScreenWarpModel, magnetic snapping, LED crop & DisplayArrangementMath
{
    AssertTrue(ScreenWarpModel.Identity.IsIdentity, "ScreenWarpModel.Identity must be identity");

    var custom = new ScreenWarpModel(
        0.05, 0.02, 0.96, 0.04, 0.94, 0.98, 0.03, 0.95,
        0.15, 0.20, 0.05, 0.10, 2.4, 0.04,
        0.25, 0.10, 0.50, 0.75);
    AssertTrue(custom.IsKeystoneModified && custom.IsBlendModified && custom.IsCropModified && !custom.IsIdentity,
        "Modified ScreenWarpModel must flag keystone, blend, and crop");

    // Live SQLite/core round-trip via EngineViewModel.ApplyScreenWarp + GetScreenWarpModel + ResetScreenWarp + ListScreens + SetMaskEnabled
    var screens = vm.ListScreens();
    AssertTrue(screens.Count >= 1 && screens.Any(s => s.Id == "screen_main"), "ListScreens must include screen_main");
    AssertTrue(vm.ApplyScreenWarp(custom, "screen_main"), "ApplyScreenWarp must persist all 18 fields");
    var readBack = vm.GetScreenWarpModel("screen_main");
    AssertTrue(Math.Abs(readBack.TlX - 0.05) < 0.001 && Math.Abs(readBack.BlendGamma - 2.4) < 0.001 && Math.Abs(readBack.LedCropW - 0.50) < 0.001,
        "GetScreenWarpModel must round-trip keystone, gamma, and LED crop");
    AssertTrue(vm.ResetScreenWarp("screen_main") && vm.GetScreenWarpModel("screen_main").IsIdentity,
        "ResetScreenWarp must restore identity");
    AssertTrue(vm.SetMaskEnabled(true) && vm.IsMaskEnabled, "SetMaskEnabled(true) must update IsMaskEnabled");
    AssertTrue(vm.SetMaskEnabled(false) && !vm.IsMaskEnabled, "SetMaskEnabled(false) must clear IsMaskEnabled");

    // Bilinear evaluation & cosine-gamma ramp
    var trap = ScreenWarpModel.Identity with { TlX = 0.10, TlY = 0.05, TrX = 0.90, TrY = 0.05 };
    var center = trap.BilinearPoint(0.5, 0.5);
    AssertTrue(Math.Abs(center.X - 0.5) < 0.0001 && Math.Abs(center.Y - 0.525) < 0.0001, "Bilinear midpoint must match shader math");
    AssertTrue(Math.Abs(ScreenWarpModel.EdgeBlendAlpha(0.0, 0.2, 2.2)) < 0.0001, "Edge blend at edge must be 0");
    AssertTrue(Math.Abs(ScreenWarpModel.EdgeBlendAlpha(0.2, 0.2, 2.2) - 1.0) < 0.0001, "Edge blend past width must be 1");
    AssertTrue(ScreenWarpModel.EdgeBlendAlpha(0.15, 0.2, 2.2) > ScreenWarpModel.EdgeBlendAlpha(0.05, 0.2, 2.2),
        "Cosine-gamma edge blend ramp must be strictly monotonic");

    // Corner magnetic snap, quad pan snap, scale, and LED crop clamping
    var (snappedCorner, cornerGuides) = ScreenGeometryMath.MoveCorner(WarpCorner.TopLeft, ScreenWarpModel.Identity, new Point2D(0.008, 0.007), snapEnabled: true);
    AssertTrue(Math.Abs(snappedCorner.TlX) < 0.0001 && Math.Abs(snappedCorner.TlY) < 0.0001 && cornerGuides.Count == 2,
        "Corner near origin must snap magnetically to (0,0) with 2 guides");

    var centered80 = GeometryPreset.Centered80.Apply(ScreenWarpModel.Identity);
    var offsetQuad = centered80 with { TlX = centered80.TlX + 0.06, TrX = centered80.TrX + 0.06, BrX = centered80.BrX + 0.06, BlX = centered80.BlX + 0.06 };
    var (pannedQuad, _) = ScreenGeometryMath.PanQuad(offsetQuad, new Size2D(-0.055, 0.004), snapEnabled: true);
    AssertTrue(Math.Abs(pannedQuad.Centroid.X - 0.5) < 0.0001 && Math.Abs(pannedQuad.Centroid.Y - 0.5) < 0.0001,
        "Panning quad near center must snap centroid to (0.5, 0.5)");

    var scaled = ScreenGeometryMath.Scaled(ScreenWarpModel.Identity, 0.80);
    AssertTrue(Math.Abs(scaled.AverageScale - 0.80) < 0.002, "Uniform scale must preserve target ratio");

    var leftHalf = LedCropPreset.LeftHalf.Apply(ScreenWarpModel.Identity);
    var (slidCrop, _) = ScreenGeometryMath.AdjustLedCrop(leftHalf, new Size2D(0.495, 0.2), snapEnabled: true);
    AssertTrue(Math.Abs(slidCrop.LedCropX - 0.5) < 0.0001 && Math.Abs(slidCrop.LedCropW - 0.5) < 0.0001,
        "LED crop pan must snap and clamp cleanly inside [0, 1]");

    // Display arrangement fit, snap, and non-overlapping flush contact resolution
    var primary = new DisplayLayoutRect(1, new Rect2D(0, 0, 1920, 1080), true);
    var (_, ghost) = DisplayArrangementMath.FitTransform([primary], new Size2D(640, 212));
    AssertTrue(ghost is Rect2D gr && gr.Left > primary.Frame.Right, "Single-display fit must reserve a ghost projector slot to the right");

    var ext = new DisplayLayoutRect(2, new Rect2D(1920, 0, 2560, 1440), false);
    var (snapOrigin, dispGuides) = DisplayArrangementMath.SnapDisplayOrigin(2, new Point2D(1955, 22), [primary, ext]);
    AssertTrue(Math.Abs(snapOrigin.X - 1920) < 0.5 && Math.Abs(snapOrigin.Y) < 0.5 && dispGuides.Count == 2,
        "External display drag near flush-right/top must snap magnetically");

    var resolved = DisplayArrangementMath.ResolveContactOrigin(2, new Point2D(1100, 80), [primary, ext]);
    var resolvedRect = new Rect2D(resolved.X, resolved.Y, ext.Frame.Width, ext.Frame.Height).InsetBy(1, 1);
    AssertTrue(!resolvedRect.Intersects(primary.Frame) && Math.Abs(resolved.X - primary.Frame.Right) < 0.5,
        "Overlapping display release must resolve to clean flush non-overlapping contact");

    Console.WriteLine("[C# screens] Interactive screen positioning math, warp round-trip & display arrangement tests passed");
}

// ABI v12: Fast Full-Configuration Backups (.pztbackup) & Portable Schedule Files (.pztsched / .pztpkg)
{
    var bkDir = Path.Combine(Path.GetTempPath(), $"prezent_cs_v12_{Guid.NewGuid():N}");
    Directory.CreateDirectory(bkDir);
    try
    {
        var dbPath = Path.Combine(bkDir, "live.sqlite3");
        var backupPath = Path.Combine(bkDir, "FullConfig.pztbackup");
        var schedPath = Path.Combine(bkDir, "EasterMorning.pztsched");
        var pkgPath = Path.Combine(bkDir, "EasterMorning.pztpkg");
        var bogusBackupPath = Path.Combine(bkDir, "corrupt.pztbackup");

        using var liveVm = new EngineViewModel(dbPath, enableGpuRenderer: false);
        var customSongId = liveVm.CreateSong("Crown Him With Many Crowns", "Matthew Bridges", "Crown Him with many crowns\nThe Lamb upon His throne\n\nAwake my soul and sing\nOf Him who died for thee");
        AssertTrue(!string.IsNullOrEmpty(customSongId), "Creating song for backup test must succeed");
        liveVm.AddItemToSchedule(customSongId!, -1);
        int savedScheduleCount = liveVm.ScheduleItems.Count;

        var customWarp = ScreenWarpModel.Identity with { TlX = 0.08, BlendLeft = 0.14, LedCropW = 0.65 };
        AssertTrue(liveVm.ApplyScreenWarp(customWarp, "screen_main"), "Applying warp before backup must succeed");

        var prefsPayload = """{"Mode":"low_light","DimLevel":0.52,"WarmFilter":true,"CcliLicense":"7654321"}""";
        var bk = liveVm.CreateBackup(backupPath, prefsPayload, includeMedia: false);
        AssertTrue(bk.Ok && bk.ItemsCount >= 4 && bk.ScreensCount >= 1 && bk.TotalBytes > 0,
            $"CreateBackup must succeed, got: {bk.Message}");
        AssertTrue(File.Exists(backupPath), "Backup file must be created on disk");

        // Inspect without mutating live state
        var inspected = liveVm.InspectBackup(backupPath);
        AssertTrue(inspected.Ok && inspected.ItemsCount == bk.ItemsCount && inspected.ScreensCount == bk.ScreensCount && !string.IsNullOrEmpty(inspected.CreatedAt),
            $"InspectBackup must report matching counts & timestamp, got: {inspected.Message}");

        // Save schedule (.pztsched) and export bundle (.pztpkg)
        var savedSched = liveVm.SaveScheduleFile(schedPath, "Easter Morning", includeMedia: false);
        AssertTrue(savedSched.Ok && savedSched.ItemsCount == savedScheduleCount && savedSched.ScheduleName == "Easter Morning",
            $"SaveScheduleFile (.pztsched) must succeed, got: {savedSched.Message}");
        AssertTrue(liveVm.CurrentScheduleFilePath == schedPath && liveVm.CurrentScheduleDisplayName == "Easter Morning",
            "SaveScheduleFile must update active schedule path & display name");

        var savedPkg = liveVm.SaveScheduleFile(pkgPath, "Easter Morning", includeMedia: false);
        AssertTrue(savedPkg.Ok && savedPkg.ItemsCount == savedScheduleCount,
            $"SaveScheduleFile (.pztpkg) must succeed, got: {savedPkg.Message}");

        // Corrupt backup must fail cleanly and leave live DB completely untouched
        File.WriteAllText(bogusBackupPath, "not a valid zip archive");
        var badRestore = liveVm.RestoreBackup(bogusBackupPath);
        AssertTrue(!badRestore.Summary.Ok, "Restoring a corrupt .pztbackup must fail");
        AssertTrue(liveVm.ScheduleItems.Count == savedScheduleCount, "Failed restore must leave live schedule intact");

        // Mutate live state heavily: clear schedule, reset warp
        AssertTrue(liveVm.ClearSchedule() && liveVm.ScheduleItems.Count == 0, "ClearSchedule must empty active schedule");
        AssertTrue(liveVm.ResetScreenWarp("screen_main") && liveVm.GetScreenWarpModel("screen_main").IsIdentity,
            "Resetting warp before restore test must succeed");

        // Open (replace) .pztsched -> restores all items + deduplicates against library
        var opened = liveVm.LoadScheduleFile(schedPath, replaceExisting: true);
        AssertTrue(opened.Ok && opened.ReplacedExisting && liveVm.ScheduleItems.Count == savedScheduleCount,
            $"LoadScheduleFile (replace) must restore {savedScheduleCount} items, got {liveVm.ScheduleItems.Count}: {opened.Message}");

        // Import (append) .pztsched -> doubles schedule count
        var appended = liveVm.LoadScheduleFile(schedPath, replaceExisting: false);
        AssertTrue(appended.Ok && !appended.ReplacedExisting && liveVm.ScheduleItems.Count == savedScheduleCount * 2,
            $"LoadScheduleFile (append) must append items, got {liveVm.ScheduleItems.Count}");

        // Dropped .pztsched file appends cleanly
        var dropCat = liveVm.HandleDroppedFile(schedPath);
        AssertTrue(dropCat == "schedule" && liveVm.ScheduleItems.Count == savedScheduleCount * 3,
            "HandleDroppedFile(.pztsched) must import-append into active schedule");

        // Live atomic restore of full configuration backup -> restores exact schedule, custom warp, and UI prefs JSON!
        var restored = liveVm.RestoreBackup(backupPath);
        AssertTrue(restored.Summary.Ok && restored.UiPreferencesJson.Contains("7654321"),
            $"RestoreBackup must succeed and return embedded UI preferences JSON, got: {restored.Summary.Message}");
        AssertTrue(liveVm.ScheduleItems.Count == savedScheduleCount,
            $"RestoreBackup must restore original schedule count ({savedScheduleCount}), got {liveVm.ScheduleItems.Count}");
        var restoredWarp = liveVm.GetScreenWarpModel("screen_main");
        AssertTrue(Math.Abs(restoredWarp.TlX - 0.08) < 0.001 && Math.Abs(restoredWarp.BlendLeft - 0.14) < 0.001 && Math.Abs(restoredWarp.LedCropW - 0.65) < 0.001,
            "RestoreBackup must atomically restore persisted screen geometry/warp live");

        // Open .pztsched into a brand-new empty DB -> must auto-import all missing songs & slides cleanly
        using var freshVm = new EngineViewModel(Path.Combine(bkDir, "fresh.sqlite3"), enableGpuRenderer: false);
        var freshOpen = freshVm.LoadScheduleFile(schedPath, replaceExisting: true);
        AssertTrue(freshOpen.Ok && freshVm.ScheduleItems.Count == savedScheduleCount && freshVm.ScheduleItems.Any(s => s.Title == "Crown Him With Many Crowns"),
            $"Opening .pztsched on a fresh DB must recreate missing songs & slides, got: {freshOpen.Message}");
        var freshPkg = freshVm.LoadScheduleFile(pkgPath, replaceExisting: true);
        AssertTrue(freshPkg.Ok && freshVm.ScheduleItems.Count == savedScheduleCount,
            $"Opening .pztpkg via LoadScheduleFile must succeed, got: {freshPkg.Message}");

        Console.WriteLine("[C# v12] Full configuration backup (.pztbackup) & portable schedule (.pztsched/.pztpkg) tests passed");
    }
    finally
    {
        try { Directory.Delete(bkDir, recursive: true); } catch { }
    }
}

// Wi-Fi Phone Remote: ISO/IEC 18004 QR Code Encoder + Expanded Phone Control HTTP Routes
{
    var sampleUrl = "http://192.168.1.42:50050/remote?token=0123456789abcdef0123456789abcdef";
    var qr = QrCodeEncoder.Encode(sampleUrl);
    AssertTrue(qr.Version == 5 && qr.Size == 37, $"Expected QR Version 5 (37x37) for 72-byte remote URL, got V{qr.Version} ({qr.Size})");
    // Top-left 7x7 finder border & 3x3 dark center
    AssertTrue(qr[0, 0] && qr[6, 0] && qr[0, 6] && qr[6, 6] && qr[3, 3] && !qr[1, 1] && !qr[7, 0],
        "Top-left QR finder pattern must match ISO/IEC 18004");
    // Fixed dark module at (8, size - 8)
    AssertTrue(qr[8, qr.Size - 8], "QR fixed dark module at (8, size-8) must be set");
    // Horizontal run-length decomposition must reconstruct the exact matrix
    var runs = qr.GetHorizontalRuns();
    AssertTrue(runs.Count > 50, "QR horizontal runs should be non-empty");
    var rebuilt = new bool[qr.Size, qr.Size];
    foreach (var (rx, ry, len) in runs)
    {
        for (int dx = 0; dx < len; dx++) rebuilt[rx + dx, ry] = true;
    }
    for (int y = 0; y < qr.Size; y++)
        for (int x = 0; x < qr.Size; x++)
            AssertTrue(rebuilt[x, y] == qr[x, y], $"Run reconstruction mismatch at ({x},{y})");

    // Version 7+ (version information blocks) encoding test
    var longUrl = "http://church-booth-workstation.local:50050/remote?token=0123456789abcdef0123456789abcdef&extra=0123456789abcdef0123456789abcdef0123456789abcdef";
    var qrLong = QrCodeEncoder.Encode(longUrl);
    AssertTrue(qrLong.Version >= 7 && qrLong.Size == 17 + 4 * qrLong.Version,
        $"Long URL should encode cleanly into Version 7+, got V{qrLong.Version}");

    // Expanded Phone Remote HTTP routes via DispatchHttpRequest
    var (stCode, stBody) = vm.DispatchHttpRequest("GET", "/v1/state");
    AssertTrue(stCode == 200 && stBody.Contains("\"schedule\"") && stBody.Contains("\"deck_slides\""),
        $"GET /v1/state must return unified remote state: {stCode}");
    var (fireCode, _) = vm.DispatchHttpRequest("POST", "/v1/item/item_amazing_grace/slide/1/live");
    vm.WatchCoreState();
    AssertTrue(fireCode == 200 && vm.LiveItemId == "item_amazing_grace" && vm.LiveSlideIndex == 1,
        "POST /v1/item/{id}/slide/{idx}/live must fire slide live");
    var (boCode, _) = vm.DispatchHttpRequest("POST", "/v1/blackout/toggle");
    vm.WatchCoreState();
    AssertTrue(boCode == 200 && vm.IsBlackout, "POST /v1/blackout/toggle must enable blackout");
    vm.DispatchHttpRequest("POST", "/v1/blackout/off");
    vm.WatchCoreState();
    AssertTrue(!vm.IsBlackout, "POST /v1/blackout/off must clear blackout");

    Console.WriteLine($"[C# remote] QR Code encoder (V{qr.Version} {qr.Size}x{qr.Size}, {runs.Count} vector runs) & Phone Remote HTTP API tests passed");
}

// Windows Defender Firewall detection & official netsh allow-rule builder tests
{
    const string exe = @"C:\Program Files\Prezent\Prezent.App.exe";
    const string profileOn = """
        Private Profile Settings:
        ----------------------------------------------------------------------
        State                                 ON
        Firewall Policy                       BlockInbound,AllowOutbound
        """;
    const string profileBlockAll = """
        Private Profile Settings:
        ----------------------------------------------------------------------
        State                                 ON
        Firewall Policy                       BlockInboundAlways,AllowOutbound
        """;
    const string profileOff = """
        Private Profile Settings:
        ----------------------------------------------------------------------
        State                                 OFF
        Firewall Policy                       BlockInbound,AllowOutbound
        """;

    // 1. Firewall OFF -> allowed
    var dOff = WindowsFirewallParser.Evaluate(profileOff, "", exe, "192.168.1.42", 50050, lanProbeBlocked: false);
    AssertTrue(dOff.Kind == FirewallStatusKind.AllowedFirewallOff && !dOff.IsBlocking && dOff.IsAllowed,
        "Firewall OFF should be diagnosed as AllowedFirewallOff");

    // 2. Firewall ON with BlockInboundAlways -> BlockedAllIncoming with policy reset + allow rule fix
    var dBlockAll = WindowsFirewallParser.Evaluate(profileBlockAll, "", exe, "192.168.1.42", 50050, lanProbeBlocked: false);
    AssertTrue(dBlockAll.Kind == FirewallStatusKind.BlockedAllIncoming && dBlockAll.IsBlocking && dBlockAll.CanAutoFix,
        "BlockInboundAlways must be diagnosed as BlockedAllIncoming");
    var blockAllCmds = WindowsFirewallParser.BuildElevatedFixCommands(dBlockAll);
    AssertTrue(blockAllCmds.Any(c => c.Contains("firewallpolicy blockinbound,allowoutbound")) &&
               blockAllCmds.Any(c => c.Contains("action=allow") && c.Contains("localport=50050")),
        "Fix for BlockInboundAlways must restore blockinbound policy and add scoped TCP allow rule");

    // 3. Explicit hidden Windows Block rule targeting Prezent.App.exe -> BlockedAppRule & deleted in fix
    const string rulesWithBlock = """
        Rule Name:                            Prezent.App.exe
        ----------------------------------------------------------------------
        Enabled:                              Yes
        Direction:                            In
        Profiles:                             Private,Public
        Program:                              C:\Program Files\Prezent\Prezent.App.exe
        Protocol:                             Any
        LocalPort:                            Any
        Action:                               Block
        """;
    var dBlockedApp = WindowsFirewallParser.Evaluate(profileOn, rulesWithBlock, exe, "192.168.1.42", 50050, lanProbeBlocked: false);
    AssertTrue(dBlockedApp.Kind == FirewallStatusKind.BlockedAppRule && dBlockedApp.IsBlocking && dBlockedApp.BlockingRuleNames.Contains("Prezent.App.exe"),
        "Explicit inbound Block rule for Prezent.App.exe must be detected");
    var appFixCmds = WindowsFirewallParser.BuildElevatedFixCommands(dBlockedApp);
    AssertTrue(appFixCmds.Any(c => c.Contains("delete rule name=\"Prezent.App.exe\"")) &&
               appFixCmds.Any(c => c.Contains("add rule name=\"Prezent Phone Remote\"") && c.Contains("localport=50050")),
        "Fix for explicit block rule must delete the block rule and add scoped allow rule");

    // 4. Firewall ON + no matching allow rule -> BlockedNoAllowRule
    var dMissing = WindowsFirewallParser.Evaluate(profileOn, "", exe, "192.168.1.42", 50050, lanProbeBlocked: false);
    AssertTrue(dMissing.Kind == FirewallStatusKind.BlockedNoAllowRule && dMissing.IsBlocking && dMissing.CanAutoFix,
        "Missing allow rule when Firewall is ON must be diagnosed as BlockedNoAllowRule");

    // 5. Firewall ON + matching enabled Allow rule -> AllowedByRule
    const string rulesWithAllow = """
        Rule Name:                            Prezent Phone Remote
        ----------------------------------------------------------------------
        Enabled:                              Yes
        Direction:                            In
        Profiles:                             Private,Domain,Public
        Program:                              C:\Program Files\Prezent\Prezent.App.exe
        Protocol:                             TCP
        LocalPort:                            50050
        Action:                               Allow
        """;
    var dAllowed = WindowsFirewallParser.Evaluate(profileOn, rulesWithAllow, exe, "192.168.1.42", 50050, lanProbeBlocked: false);
    AssertTrue(dAllowed.Kind == FirewallStatusKind.AllowedByRule && dAllowed.IsAllowed && !dAllowed.IsBlocking,
        "Matching active inbound TCP allow rule must be diagnosed as AllowedByRule");

    // 6. Disabled allow rule does NOT count as allowed
    var rulesDisabledAllow = rulesWithAllow.Replace("Enabled:                              Yes", "Enabled:                              No");
    var dDisabled = WindowsFirewallParser.Evaluate(profileOn, rulesDisabledAllow, exe, "192.168.1.42", 50050, lanProbeBlocked: false);
    AssertTrue(dDisabled.Kind == FirewallStatusKind.BlockedNoAllowRule && dDisabled.IsBlocking,
        "Disabled allow rule must still be treated as BlockedNoAllowRule");

    // 7. Port range parsing
    AssertTrue(WindowsFirewallParser.PortMatchesSpec("80,443,50000-50100", 50050) && !WindowsFirewallParser.PortMatchesSpec("80,443", 50050),
        "PortMatchesSpec must support exact ports, lists, and ranges");

    Console.WriteLine("[C# firewall] Windows Defender Firewall rule parser & official netsh fix builder tests passed");
}

// Phase A (ABI v13): Visual Theme Designer, Legal Copyright Overlay, Song Arrangements & Quick Inline Slide Edit
{
    AssertTrue(vm.ThemeConfigs.Count >= 3, "At least 3 built-in themes must load");
    AssertTrue(vm.AvailableFonts.Contains("System Sans"), "System Sans must be available");

    var customTheme = new ThemeConfigDto
    {
        Name = "C# Gold Outline",
        LayoutStyle = PrezentThemeLayoutStyle.Fullscreen,
        TextAlign = PrezentTextAlign.Left,
        VerticalAlign = PrezentVerticalAlign.Top,
        FontWeight = 700,
        FontSizeRatio = 0.068f,
        LineSpacingRatio = 1.30f,
        BoxX = 0.08f,
        BoxY = 0.14f,
        BoxW = 0.80f,
        BoxH = 0.70f,
        OutlineWidth = 3.0f,
        ShadowOffsetX = 3.0f,
        ShadowOffsetY = 4.0f,
        DrawShadow = true,
        Uppercase = true,
        FontFamily = "System Sans",
        TextColor = "#FACC15",
        OutlineColor = "#000000",
        ScrimColor = "#0B0D1288",
        BackgroundColor = "#101828"
    };
    var savedThemeId = vm.SaveThemeConfig(customTheme);
    AssertTrue(!string.IsNullOrEmpty(savedThemeId), "Saving custom theme via ABI v13 must succeed");
    AssertTrue(vm.ApplyThemeToItem("item_amazing_grace", savedThemeId!), "Applying custom theme to song must succeed");
    vm.FireSlideLive("item_amazing_grace", 0);

    var styledSnap = vm.GetSnapshotForScreen("screen_main");
    AssertTrue(styledSnap.GetThemeId() == savedThemeId && styledSnap.GetThemeTextColor() == "#FACC15" && styledSnap.ThemeUppercase == 1,
        $"Snapshot must carry resolved custom theme fields, got id={styledSnap.GetThemeId()} color={styledSnap.GetThemeTextColor()}");

    var previewRgba = vm.RenderThemePreviewRgba(customTheme, "Amazing grace", "\"Amazing Grace\" — John Newton", 320, 180);
    AssertTrue(previewRgba is not null && previewRgba.Length == 320 * 180 * 4, "Theme preview RGBA buffer must match 320x180x4");

    // Legal Copyright Overlay Config
    AssertTrue(vm.SetCopyrightConfig(new CopyrightConfigDto(
        PrezentCopyrightDisplayMode.FirstSlide, 0.022f, true, true, true, true, "9876543")),
        "Setting copyright overlay config must succeed");
    var ccRead = vm.GetCopyrightConfig();
    AssertTrue(ccRead.Mode == PrezentCopyrightDisplayMode.FirstSlide && ccRead.CcliLicenseNumber == "9876543",
        "Reading copyright overlay config must round-trip");
    var cSnap0 = vm.GetSnapshotForScreen("screen_main");
    AssertTrue(cSnap0.GetCopyrightOverlayText().Contains("CCLI License #9876543") && cSnap0.GetCopyrightOverlayText().Contains("22025"),
        $"Slide 0 must carry CCLI copyright overlay, got: {cSnap0.GetCopyrightOverlayText()}");
    vm.FireSlideLive("item_amazing_grace", 1);
    AssertTrue(string.IsNullOrEmpty(vm.GetSnapshotForScreen("screen_main").GetCopyrightOverlayText()),
        "Slide 1 must not show copyright overlay under FirstSlide mode");

    // Non-Destructive Song Arrangements & Live Shared-Chorus Edit
    var arrSongId = vm.CreateSong("Arrangement Probe", "Prezent Band",
        "Verse 1\nFirst verse line\n\nChorus\nOriginal chorus line\n\nVerse 2\nSecond verse line\n");
    AssertTrue(!string.IsNullOrEmpty(arrSongId), "Creating arrangement test song must succeed");
    vm.AddItemToSchedule(arrSongId!);
    vm.SelectScheduleItem(arrSongId!);
    var savedArrId = vm.SaveItemArrangement(arrSongId!, "", "Sunday Flow", ["Verse 1", "Chorus", "Verse 2", "Chorus"], setAsDefault: true);
    AssertTrue(!string.IsNullOrEmpty(savedArrId), "Saving song arrangement must succeed");
    AssertTrue(vm.SelectedSlides.Count == 4 && vm.SelectedSlides[3].ResolvedMasterIndex == 1,
        $"Arranged song must have 4 effective slides with slide 3 pointing to master 1, got count={vm.SelectedSlides.Count}");

    vm.FireSlideLive(arrSongId!, 3);
    AssertTrue(vm.UpdateSlideDetails(arrSongId!, 1, "Updated Chorus Live", "Chorus", "#10B981", "Band swells"),
        "Updating master Chorus slide details must succeed");
    AssertTrue(vm.LiveSlideText == "Updated Chorus Live" && vm.SelectedSlides[1].Text == "Updated Chorus Live" && vm.SelectedSlides[3].Text == "Updated Chorus Live",
        "Live output and all repeated Chorus occurrences must update simultaneously");

    AssertTrue(vm.InsertSlide(arrSongId!, 2, "Bridge", "#F59E0B", "New bridge lyrics", "Build drums"), "InsertSlide must succeed");
    AssertTrue(vm.DeleteSlide(arrSongId!, 2), "DeleteSlide must succeed");
    AssertTrue(vm.SetActiveItemArrangement(arrSongId!, ""), "Switching back to Master order must succeed");
    AssertTrue(vm.SelectedSlides.Count == 3, "Master order must restore 3 slides");
    AssertTrue(vm.DeleteItemArrangement(savedArrId!), "Deleting arrangement must succeed");
    AssertTrue(vm.DeleteThemeConfig(savedThemeId!), "Deleting custom theme must succeed");

    Console.WriteLine("[C# Phase A] Visual Theme Designer, Legal Copyright Overlay, Song Arrangements & Inline Slide Edit tests passed");
}

// Phase B (ABI v14): Multi-Output Screen Assignments, Native HDMI Stage Display, Foreground Media Transport & Per-Slide Auto-Advance
{
    AssertTrue(EngineViewModel.LogicalOutputDefinitions.Count == 4, "4 simultaneous logical output definitions must exist");

    // 1. Persisted physical monitor assignments for DB screens AND virtual Native Stage Display
    AssertTrue(vm.AssignScreenToDisplay("screen_main", 1, reopenIfLive: false), "Assigning screen_main display must succeed");
    AssertTrue(vm.AssignScreenToDisplay("screen_stage", 2, reopenIfLive: false), "Assigning screen_stage display must succeed");
    vm.LoadScreenDisplayAssignments();
    AssertTrue(vm.GetScreenDisplayAssignment("screen_main") == 1 && vm.GetScreenDisplayAssignment("screen_stage") == 2,
        "Screen display assignments must round-trip cleanly");

    // 2. Native HDMI Stage Display deterministic rasterizer
    vm.FireSlideLive("item_amazing_grace", 0);
    var stageRgba = vm.RenderStageDisplayBitmap(320, 180);
    AssertTrue(stageRgba is not null && stageRgba.Length == 320 * 180 * 4 && stageRgba.Any(b => b != 0),
        "Native HDMI Stage Display RGBA bitmap must render non-empty pixels");

    // 3. Foreground media mode + End Action in snapshot
    AssertTrue(vm.SetActiveMedia("/tmp/sermon_intro.mp4", isForeground: true, endAction: PrezentMediaEndAction.NextSlide),
        "Setting foreground video media must succeed");
    var fgSnap = vm.GetSnapshotForScreen("screen_main");
    AssertTrue(fgSnap.MediaIsForeground == 1 && fgSnap.MediaEndAction == (byte)PrezentMediaEndAction.NextSlide,
        $"Snapshot must reflect foreground mode and NextSlide end action, got fg={fgSnap.MediaIsForeground} end={fgSnap.MediaEndAction}");

    // 4. Per-slide Go-to-Next Auto-Advance timer
    AssertTrue(vm.SetSlideAutoAdvance("item_amazing_grace", 0, 15), "Setting slide auto-advance must succeed");
    AssertTrue(vm.GetSlideAutoAdvance("item_amazing_grace", 0) == 15, "Reading slide auto-advance must return 15");
    vm.FireSlideLive("item_amazing_grace", 0);
    AssertTrue(vm.LiveAutoAdvanceSeconds == 15, $"LiveAutoAdvanceSeconds must be 15, got {vm.LiveAutoAdvanceSeconds}");
    AssertTrue(vm.SetSlideAutoAdvance("item_amazing_grace", 0, 0), "Clearing slide auto-advance must succeed");

    // 5. LAN/Wi-Fi Remote Media REST endpoints + /v1/state media block
    var (seekStatus, seekBody) = vm.DispatchHttpRequest("POST", "/v1/media/seek?seconds=22.5");
    AssertTrue(seekStatus == 200 && seekBody.Contains("\"ok\":true"), $"Remote media seek failed: {seekStatus} {seekBody}");
    var (stateStatus, stateBody) = vm.DispatchHttpRequest("GET", "/v1/state");
    AssertTrue(stateStatus == 200 && stateBody.Contains("\"media\":"), "GET /v1/state must include media telemetry block");

    // 6. GPU renderer multi-output NDI routing & media transport controls
    using (var gpuB = new EngineViewModel(":memory:", enableGpuRenderer: true))
    {
        if (gpuB.ActiveGpu is not null)
        {
            AssertTrue(gpuB.SetNdiSourceScreen("screen_stage") && gpuB.NdiSourceScreenId == "screen_stage",
                "Setting NDI broadcast feed to screen_stage must succeed");
            gpuB.MediaSetVolume(0.75f);
            gpuB.MediaSetMuted(false);
            gpuB.MediaSetLoop(false);
            gpuB.MediaSetTrim(3.0, 20.0);
            gpuB.MediaSetEndAction(PrezentMediaEndAction.NextSlide);
            var tr = gpuB.MediaTransport;
            AssertTrue(MathF.Abs(tr.Volume - 0.75f) < 0.01f && !tr.IsMuted && !tr.IsLooping
                && Math.Abs(tr.TrimInSec - 3.0) < 0.01 && Math.Abs(tr.TrimOutSec - 20.0) < 0.01
                && tr.EndAction == PrezentMediaEndAction.NextSlide,
                $"Media transport state round-trip mismatch: vol={tr.Volume} muted={tr.IsMuted} loop={tr.IsLooping} trim={tr.TrimInSec}-{tr.TrimOutSec} end={tr.EndAction}");
        }
    }

    Console.WriteLine("[C# Phase B] Multi-Output Screen Routing, Native HDMI Stage Display, Foreground Media Transport & Auto-Advance tests passed");
}

// Phase C (ABI v15): Live Screen Preview RGBA, Real ATEM Session State, Multi-Bus Audio & Worship Pads, Live PCO OAuth2 PKCE & Service Intervals
{
    // 1. Deterministic Live & Preview screen RGBA rendering
    vm.FireSlideLive("item_amazing_grace", 0);
    vm.SelectPreview("item_amazing_grace", 1);
    var liveRgba = vm.RenderScreenPreviewRgba("screen_main", isPreviewDeck: false, 320, 180);
    var prevRgba = vm.RenderScreenPreviewRgba("screen_main", isPreviewDeck: true, 320, 180);
    AssertTrue(liveRgba is not null && liveRgba.Length == 320 * 180 * 4 && liveRgba.Any(b => b != 0),
        "Live screen preview RGBA bitmap must render non-empty pixels");
    AssertTrue(prevRgba is not null && prevRgba.Length == 320 * 180 * 4 && prevRgba.Any(b => b != 0),
        "Preview deck RGBA bitmap must render non-empty pixels");
    AssertTrue(!liveRgba!.SequenceEqual(prevRgba!),
        "Live and Preview bitmaps for distinct slides must differ");

    // 2. Multi-bus audio routing, 0..500 ms A/V delay & NDI audio embed
    AssertTrue(vm.AudioBuses.Count > 0, "Audio buses must be populated");
    var firstBusId = vm.AudioBuses[0].Id;
    AssertTrue(vm.UpdateAudioBus(firstBusId, channelStart: 3, channelCount: 2, gainDb: -3.5f, muted: true),
        "Updating audio bus configuration must succeed");
    var updatedBus = vm.AudioBuses.First(b => b.Id == firstBusId);
    AssertTrue(updatedBus.ChannelStart == 3 && updatedBus.ChannelCount == 2 && MathF.Abs(updatedBus.GainDb - (-3.5f)) < 0.01f && updatedBus.Muted,
        "Updated audio bus must round-trip cleanly");

    AssertTrue(vm.SetAudioOutputDelayMs(140) && vm.AudioOutputDelayMs == 140, "A/V audio output delay must persist");
    AssertTrue(vm.SetAudioNdiEmbed(true) && vm.AudioNdiEmbed, "NDI audio embedding toggle must persist");

    // 3. Ambient Worship Pad synthesizer & REST API endpoints
    AssertTrue(WorshipPadDto.AllKeys.Count == 12, "All 12 musical keys must be available for Worship Pads");
    AssertTrue(vm.StartWorshipPad("Eb", volume: 0.70f, crossfadeMs: 120, busId: firstBusId), "Starting Worship Pad must succeed");
    AssertTrue(vm.WorshipPad.Active && vm.WorshipPad.KeyName == "Eb" && MathF.Abs(vm.WorshipPad.Volume - 0.70f) < 0.01f,
        "Worship Pad state must reflect active key and volume");
    var pcm = vm.RenderWorshipPadPcm(4096, 48000);
    AssertTrue(pcm is not null && pcm.Length == 4096 * 2 && pcm.Max(MathF.Abs) > 0.05f,
        "Worship Pad PCM synthesizer must produce audible stereo signal");

    var (padStartCode, padStartBody) = vm.DispatchHttpRequest("POST", "/v1/pad/start?key=G&volume=0.6");
    AssertTrue(padStartCode == 200 && padStartBody.Contains("\"ok\":true"), $"REST /v1/pad/start failed: {padStartCode} {padStartBody}");
    var (padStateCode, padStateBody) = vm.DispatchHttpRequest("GET", "/v1/state");
    AssertTrue(padStateCode == 200 && padStateBody.Contains("\"pad\":"), "GET /v1/state must include pad block");
    var (padStopCode, padStopBody) = vm.DispatchHttpRequest("POST", "/v1/pad/stop");
    AssertTrue(padStopCode == 200 && padStopBody.Contains("\"ok\":true"), $"REST /v1/pad/stop failed: {padStopCode} {padStopBody}");
    vm.RefreshWorshipPadState();
    AssertTrue(!vm.WorshipPad.Active, "Stopping Worship Pad via REST must deactivate pad");

    // 4. PCO PKCE generator, loopback OAuth listener, JSON:API parsers & CCLI deduplication
    var pkce = vm.GeneratePcoPkce();
    AssertTrue(pkce is not null && pkce.Verifier.Length >= 43 && pkce.Challenge.Length == 43 && !string.IsNullOrEmpty(pkce.State),
        "PCO RFC 7636 PKCE generator must produce valid verifier, S256 challenge, and state");
    AssertTrue(vm.StartPcoOAuthListener(pkce!.State, out ushort boundPort) && boundPort > 0,
        "PCO loopback OAuth listener must bind an ephemeral port");
    AssertTrue(!vm.PollPcoOAuthCode(out _), "PCO OAuth poll must return false before callback arrives");
    vm.StopPcoOAuthListener();

    var serviceTypes = vm.ParsePcoServiceTypesJson(
        """{"data":[{"id":"st_1","type":"ServiceType","attributes":{"name":"Sunday Morning"}},{"id":"st_2","type":"ServiceType","attributes":{"name":"Youth Night"}}]}""");
    AssertTrue(serviceTypes.Count == 2 && serviceTypes[0].Name == "Sunday Morning",
        "PCO service types JSON:API parser must return 2 service types");

    var plans = vm.ParsePcoPlansJson("st_1",
        """{"data":[{"id":"pl_1","type":"Plan","attributes":{"title":"Palm Sunday","dates":"March 29","sort_date":"2026-03-29T09:00:00Z"}}]}""");
    AssertTrue(plans.Count == 1 && plans[0].Title == "Palm Sunday" && plans[0].ServiceTypeId == "st_1",
        "PCO plans JSON:API parser must return 1 plan");

    // Re-importing the same CCLI # song from PCO must deduplicate rather than duplicate library entries
    var pcoDedupJson = """{"data":[{"type":"Item","id":"9","attributes":{"title":"Gratitude","item_type":"song"},"relationships":{"song":{"data":{"type":"Song","id":"s1"}},"arrangement":{"data":{"type":"Arrangement","id":"a1"}}}}],"included":[{"type":"Song","id":"s1","attributes":{"title":"Gratitude","author":"Brandon Lake","ccli_number":7158417}},{"type":"Arrangement","id":"a1","attributes":{"lyrics":"So I throw up my hands and praise You again"}}]}""";
    vm.SearchLibrary("Gratitude");
    int countBefore = vm.LibraryItems.Count(i => i.CcliNumber == "7158417");
    var dedupRes = vm.ImportPcoPlanJson(pcoDedupJson);
    vm.SearchLibrary("Gratitude");
    int countAfter = vm.LibraryItems.Count(i => i.CcliNumber == "7158417");
    AssertTrue(dedupRes.Ok == 1 && countBefore == 1 && countAfter == 1,
        $"PCO CCLI deduplication failed: before={countBefore} after={countAfter}");

    // 5. Automated Service Intervals CRUD
    var savedIntervalId = vm.SaveServiceInterval(new ServiceIntervalDto(
        "", "Sunday Pre-Service Countdown", 0, 9, 45, true, "timer_start", "timer_countdown"));
    AssertTrue(!string.IsNullOrEmpty(savedIntervalId) && vm.ServiceIntervals.Count == 1,
        "Saving automated service interval must succeed");
    AssertTrue(vm.ServiceIntervals[0].FormattedTime == "09:45" && vm.ServiceIntervals[0].WeekdayLabel == "Sunday",
        "Service interval formatting must match 09:45 / Sunday");
    AssertTrue(vm.DeleteServiceInterval(savedIntervalId!) && vm.ServiceIntervals.Count == 0,
        "Deleting service interval must succeed");

    // 6. ATEM ABI v15 connection state & disconnect safety
    var atemCfg = vm.GetAtemConfig();
    AssertTrue(atemCfg.Connected == 0, "ATEM must not claim connected before handshake");
    AssertTrue(vm.DisconnectAtem(), "Disconnecting ATEM must succeed safely even when disconnected");

    Console.WriteLine("[C# Phase C] Live Preview RGBA, Multi-Bus Audio & Worship Pads, Live PCO OAuth2 PKCE, CCLI Dedup & Service Intervals tests passed");
}

// Phase D (ABI v16): Bilingual, Watch Folders, Undo/Redo, Stage Layout Editor, Transitions, LAN Sync, Captions, Chords, Booth Lock & Pre-Flight
{
    // 1. Bilingual + ChordPro + Transposer + Nashville Number System
    AssertTrue(vm.UpdateSlideBilingualAndChords(
        "item_amazing_grace", 0,
        "Sublime gracia del Señor",
        "[G]Amazing [C]grace, how [D]sweet the [G]sound"),
        "Updating slide bilingual & chords must succeed");
    vm.SelectScheduleItem("item_amazing_grace");
    AssertTrue(vm.SelectedSlides.Count > 0 && vm.SelectedSlides[0].SecondaryText == "Sublime gracia del Señor" && vm.SelectedSlides[0].ChordsText.Contains("[G]Amazing"),
        "Reloaded slides must preserve secondary text and ChordPro chords");
    vm.FireSlideLive("item_amazing_grace", 0);
    AssertTrue(vm.LiveSecondaryText == "Sublime gracia del Señor", $"LiveSecondaryText mismatch: {vm.LiveSecondaryText}");
    AssertTrue(vm.TransposeChordPro("[G]Amazing [C]grace", +2) == "[A]Amazing [D]grace", "Transposing G->A must work");
    AssertTrue(vm.TransposeChordPro("[G]Amazing [C]grace [D]sweet", 0, nashvilleMode: true, songKey: "G") == "[1]Amazing [4]grace [5]sweet",
        "Nashville Number System conversion must work");

    // 2. Undo / Redo Command Stack
    AssertTrue(vm.CanUndo, "Undo stack must be non-empty after slide edit");
    var undone = vm.PerformUndo();
    AssertTrue(undone is not null && vm.CanRedo, "PerformUndo must succeed and populate redo stack");
    var redone = vm.PerformRedo();
    AssertTrue(redone is not null, "PerformRedo must succeed");

    // 3. Watch Folders & Smart Media Library
    var wfDir = Path.Combine(Path.GetTempPath(), $"prezent_cs_watch_{Guid.NewGuid():N}");
    Directory.CreateDirectory(wfDir);
    try
    {
        File.WriteAllBytes(Path.Combine(wfDir, "loop_bg.png"), [0x89, 0x50, 0x4E, 0x47]);
        var wfId = vm.AddWatchFolder(wfDir, "Sanctuary Media", "Motion");
        AssertTrue(!string.IsNullOrEmpty(wfId), "Adding watch folder must succeed");
        AssertTrue(vm.MediaAssets.Count == 1 && vm.MediaAssets[0].Tag == "Motion",
            $"Watch folder scan must index 1 Motion asset, got {vm.MediaAssets.Count}");
        AssertTrue(vm.SetMediaAssetTag(vm.MediaAssets[0].Id, "Stills"), "Retagging media asset must succeed");
        vm.RefreshMediaAssets("Stills");
        AssertTrue(vm.MediaAssets.Count == 1 && vm.MediaAssets[0].Tag == "Stills", "Tag filter must return retitled asset");
        AssertTrue(vm.RemoveWatchFolder(wfId!), "Removing watch folder must succeed");
    }
    finally
    {
        try { Directory.Delete(wfDir, recursive: true); } catch { }
    }

    // 4. Custom Stage Layout Editor + HDMI Stage Bitmap
    vm.RefreshStageLayout();
    AssertTrue(vm.StageLayout.Widgets.Count >= 5, "Stage layout must have default widgets");
    var editedLayout = vm.StageLayout.Clone();
    editedLayout.Name = "Worship Band Custom";
    editedLayout.Widgets[0].FontScale = 1.25f;
    AssertTrue(vm.SaveStageLayout(editedLayout), "Saving custom stage layout must succeed");
    AssertTrue(vm.StageLayout.Name == "Worship Band Custom" && MathF.Abs(vm.StageLayout.Widgets[0].FontScale - 1.25f) < 0.01f,
        "Saved custom stage layout must round-trip cleanly");
    var stageBmp = vm.RenderStageDisplayBitmap(320, 180);
    AssertTrue(stageBmp is not null && stageBmp.Any(b => b != 0), "Custom stage layout HDMI bitmap must render");
    AssertTrue(vm.ResetStageLayoutToDefault(), "Resetting stage layout to default must succeed");

    // 5. Global & Per-Slide Transitions
    AssertTrue(vm.SetTransitionKind(PrezentTransitionKind.PushUp) && vm.TransitionKind == PrezentTransitionKind.PushUp,
        "Global transition kind must persist");
    AssertTrue(vm.SetSlideTransition("item_amazing_grace", 0, true, PrezentTransitionKind.SlideLeft, 380),
        "Per-slide transition override must persist");
    var snapTr = vm.GetSnapshotForScreen("screen_main");
    AssertTrue(snapTr.TransitionKind == (byte)PrezentTransitionKind.SlideLeft && snapTr.TransitionDurationMs == 380,
        $"Snapshot must reflect per-slide transition override, got kind={snapTr.TransitionKind} dur={snapTr.TransitionDurationMs}");

    // 6. Zero-Config LAN Multi-Machine Sync (Leader -> Follower delta + live state)
    AssertTrue(vm.SaveSyncConfig(new SyncConfigDto(PrezentSyncRole.Leader, true, true, "", "", "Broadcasting")),
        "Saving Leader sync config must succeed");
    var stateJson = vm.ExportLeaderSyncStateJson();
    var deltaJson = vm.ExportSyncDeltaJson("");
    AssertTrue(stateJson.Contains("\"live_item_id\"") && deltaJson.Contains("\"items\""),
        "Leader sync exports must produce valid JSON");
    using (var follower = new EngineViewModel(":memory:", enableGpuRenderer: false))
    {
        var mergeRes = follower.ImportSyncDeltaJson(deltaJson);
        AssertTrue(mergeRes.Ok && mergeRes.ItemsMerged >= 1, $"Follower delta merge failed: {mergeRes.Message}");
        AssertTrue(follower.ApplyLeaderSyncStateJson(stateJson), "Follower live cue mirroring must succeed");
    }

    // 7. Live Captions /captions & Musician Chords URL builders + /api/captions/state
    AssertTrue(vm.BuildCaptionsUrl("192.168.1.10", 48720) == "http://192.168.1.10:48720/captions", "Captions URL builder mismatch");
    AssertTrue(vm.BuildMusicianChordsUrl("192.168.1.10", 48720) == "http://192.168.1.10:48720/stage?mode=chords", "Chords URL builder mismatch");
    vm.SetLiveCaptionsEnabled(true);
    vm.PushLiveCaption("Welcome to Sunday Worship", isFinal: true);
    var (capHttp, capJson) = vm.DispatchHttpRequest("GET", "/api/captions/state");
    AssertTrue(capHttp == 200 && capJson.Contains("Welcome to Sunday Worship"), $"GET /api/captions/state failed: {capHttp} {capJson}");

    // 8. Volunteer Booth Lock (SHA-256 salted PIN)
    AssertTrue(vm.LockBooth("7391") && vm.IsBoothLocked && vm.BoothLockHasPin, "Locking booth with PIN must succeed");
    AssertTrue(!vm.UnlockBooth("1111") && vm.IsBoothLocked, "Wrong PIN must not unlock booth");
    AssertTrue(vm.UnlockBooth("7391") && !vm.IsBoothLocked, "Correct PIN must unlock booth");

    // 9. Sunday Pre-Flight Check
    var checks = vm.RunPreflightCheck();
    AssertTrue(checks.Count >= 5, $"Pre-flight check must return at least 5 items, got {checks.Count}");

    Console.WriteLine("[C# Phase D] Bilingual, Watch Folders, Undo/Redo, Stage Layout, Transitions, LAN Sync, Captions, Chords, Booth Lock & Pre-Flight tests passed");
}

// In-app updates (Windows): the feed is the .appinstaller generate_appinstaller.py writes.
{
    const string feed = """
        <?xml version='1.0' encoding='utf-8'?>
        <AppInstaller xmlns="http://schemas.microsoft.com/appx/appinstaller/2018" Uri="https://github.com/zachwilke/prezent/releases/latest/download/Prezent.appinstaller" Version="1.7.0.0">
          <MainPackage Name="Prezent.App" Publisher="CN=Test" Version="1.7.0.0" ProcessorArchitecture="x64" Uri="https://github.com/zachwilke/prezent/releases/download/v1.7.0/Prezent-1.7.0-win-x64.msix" />
        </AppInstaller>
        """;
    var offer = AppUpdateFeed.ParseAppInstaller(feed);
    AssertTrue(offer is not null && offer.Version == new Version(1, 7, 0, 0) && offer.DisplayVersion == "1.7.0"
               && offer.PackageUri.AbsoluteUri.EndsWith("Prezent-1.7.0-win-x64.msix"), "Update feed must parse version and package URL");
    AssertTrue(AppUpdateFeed.ParseAppInstaller("not xml") is null, "A broken feed must not offer an update");
    AssertTrue(AppUpdateFeed.ParseAppInstaller(feed.Replace("https://github.com/zachwilke/prezent/releases/download", "http://example.com")) is null,
               "A package that is not on HTTPS must not be offered");
    AssertTrue(AppUpdateFeed.IsNewer(new Version(1, 7, 0, 0), new Version(1, 6, 0)), "1.7.0.0 is newer than 1.6.0");
    AssertTrue(!AppUpdateFeed.IsNewer(new Version(1, 6, 0, 0), new Version(1, 6, 0)), "1.6.0.0 equals 1.6.0");
    AssertTrue(!AppUpdateFeed.IsNewer(new Version(1, 5, 9, 0), new Version(1, 6, 0, 0)), "An older feed must not offer a downgrade");
    var now = DateTimeOffset.UtcNow;
    AssertTrue(AppUpdateFeed.IsCheckDue(null, now) && AppUpdateFeed.IsCheckDue(now.AddHours(-25), now)
               && !AppUpdateFeed.IsCheckDue(now.AddHours(-2), now) && AppUpdateFeed.IsCheckDue(now.AddDays(3), now),
               "Checks are due daily (and after the clock went back)");

    var prefsPath = Path.Combine(Path.GetTempPath(), $"prezent-updates-{Guid.NewGuid():N}.json");
    try
    {
        var defaults = AppUpdatePreferences.Load(prefsPath);
        AssertTrue(defaults.AutomaticallyCheck && !defaults.AutomaticallyInstall && defaults.LastCheck is null,
                   "Default: check and notify, never install on its own");
        (defaults with { AutomaticallyInstall = true, LastCheck = now }).Save(prefsPath);
        var loaded = AppUpdatePreferences.Load(prefsPath);
        AssertTrue(loaded.AutomaticallyInstall && loaded.LastCheck == now, "Update preferences must round-trip");
        File.WriteAllText(prefsPath, "{ broken");
        AssertTrue(AppUpdatePreferences.Load(prefsPath) == new AppUpdatePreferences(), "Unreadable preferences fall back to the defaults");
    }
    finally
    {
        File.Delete(prefsPath);
    }
    Console.WriteLine("[C# Updates] Windows update feed, version comparison & preferences tests passed");
}

// Anonymous usage statistics: exactly the documented fields (docs/TELEMETRY.md), nothing else.
{
    var common = new HashSet<string> { "distinct_id", "$process_person_profile", "$geoip_disable", "$lib", "$lib_version", "platform", "app_version" };
    var device = new TelemetryDevice("10.0.22631.0", "x64", "Intel(R) Core(TM) i7", 8, 16, "NVIDIA GeForce RTX 3060", ["1920x1080", "3840x2160"], "1.7.0", "en");
    var started = TelemetryPayload.AppStarted("id", device, "studio", DateTimeOffset.Now);
    var sp = started["properties"]!.AsObject();
    var expectedStarted = new HashSet<string>(common) { "$os", "$os_version", "cpu_arch", "cpu_model", "cpu_cores", "ram_gb", "gpu_model", "display_count", "displays", "app_language", "workspace_mode" };
    AssertTrue(sp.Select(kv => kv.Key).ToHashSet().SetEquals(expectedStarted), $"app_started fields changed: {string.Join(",", sp.Select(kv => kv.Key))}");
    AssertTrue(sp["$process_person_profile"]!.GetValue<bool>() == false && sp["$geoip_disable"]!.GetValue<bool>(), "Events must be anonymous and skip GeoIP");

    var daily = TelemetryPayload.DailyUsage("id", "1.7.0", "2026-12-04", [TelemetryFeatures.Ndi], 2, "50-199", DateTimeOffset.Now);
    var dp = daily["properties"]!.AsObject();
    var expectedDaily = new HashSet<string>(common) { "day", "max_open_screens", "library_size" };
    foreach (var f in TelemetryFeatures.All) expectedDaily.Add($"used_{f}");
    AssertTrue(dp.Select(kv => kv.Key).ToHashSet().SetEquals(expectedDaily), "daily_usage fields changed");
    AssertTrue(dp["used_ndi_output"]!.GetValue<bool>() && !dp["used_recording"]!.GetValue<bool>(), "Features are reported as yes/no");
    AssertTrue(TelemetryPayload.LibrarySizeBucket(0, false) == "0" && TelemetryPayload.LibrarySizeBucket(49, false) == "1-49"
               && TelemetryPayload.LibrarySizeBucket(999, false) == "500-999" && TelemetryPayload.LibrarySizeBucket(5, true) == "1000+",
               "Library size is only a bucket");
    AssertTrue(TelemetryPayload.BatchBody(started)["api_key"]!.GetValue<string>().StartsWith("phc_"), "Batch body carries the public project key");

    var state = new TelemetryState();
    AssertTrue(state.Enabled && !state.NoticeShown && !state.IsActive, "On by default, but nothing is sent before the choice was shown");
    state = (state with { NoticeShown = true }).EnsureInstallId().ForDay("2026-12-04") with { UsageFeatures = ["ndi_output"], UsageMaxScreens = 2 };
    AssertTrue(state.IsActive && state.InstallId is not null, "Active once shown");
    var off = state.WithEnabled(false);
    AssertTrue(!off.IsActive && off.InstallId is null && off.UsageFeatures is null && off.NoticeShown, "Turning sharing off forgets the ID and the tally");
    var nextDay = state.ForDay("2026-12-05");
    AssertTrue(nextDay.InstallId == state.InstallId && nextDay.UsageFeatures!.Length == 0 && nextDay.UsageMaxScreens == 0, "A new day keeps the ID and resets the tally");

    var telemetryPath = Path.Combine(Path.GetTempPath(), $"prezent-telemetry-{Guid.NewGuid():N}.json");
    try
    {
        state.Save(telemetryPath);
        AssertTrue(TelemetryState.Load(telemetryPath).InstallId == state.InstallId, "Telemetry state must round-trip");
    }
    finally
    {
        File.Delete(telemetryPath);
    }
    Console.WriteLine("[C# Telemetry] Anonymous usage statistics payload & consent tests passed");
}

Console.WriteLine("All Prezent v1.6 (ABI v16 + Phase D + Phase C + Phase B + Phase A) C# tests passed!");
