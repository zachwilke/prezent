using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;

[assembly: DisableRuntimeMarshalling]

namespace Prezent.CoreInterop;

public enum PrezentStatus
{
    Ok = 0,
    InvalidArg = 1,
    DbError = 2,
    NotFound = 3,
    ParseError = 4,
    IoError = 5,
    InternalError = 6
}

/// <summary>Why the last EngineCreate on this thread returned null (PrezentCreateError in prezent_c.h).</summary>
public enum PrezentCreateError
{
    Ok = 0,
    AlreadyOpen = 1,    // another running copy has this library open
    ReadOnly = 2,       // the file or its folder cannot be written
    NewerSchema = 3,    // written by a newer Prezent
    Corrupt = 4,        // not a usable database
    Io = 5,
    Internal = 6
}

/// <summary>What the renderer on this machine really implements (PREZENT_RENDER_CAP_* in prezent_render_c.h).</summary>
[Flags]
public enum PrezentRenderCaps : uint
{
    None = 0,
    AudioPlayback = 0x1,
    ProgramRecording = 0x2,
    LiveCamera = 0x4,
    RtmpStream = 0x8
}

public enum PrezentWorkspaceMode
{
    Studio = 0,
    Classic = 1
}

[Flags]
public enum PrezentLayerFlags : uint
{
    None = 0,
    ScreenColor = 1 << 0,
    VideoInput = 1 << 1,
    Media = 1 << 2,
    Slide = 1 << 3,
    Announcements = 1 << 4,
    Props = 1 << 5,
    Messages = 1 << 6,
    Mask = 1 << 7,
    All = 0xFF
}

public enum PrezentThemeLayoutStyle
{
    Fullscreen = 0,
    LowerThird = 1,
    Scripture = 2
}

public enum PrezentTimerKind
{
    Countdown = 0,
    Elapsed = 1
}

public enum PrezentTimerState
{
    Stopped = 0,
    Running = 1,
    Paused = 2
}

/// <summary>Industry-standard projector alignment &amp; calibration test patterns (PrezentTestPattern in prezent_render_c.h).</summary>
public enum PrezentTestPattern
{
    None = 0,
    AlignmentGrid = 1,
    SmpteBars = 2,
    EdgeBlend = 3,
    FocusLedMap = 4,
    GrayscaleRgb = 5,
    SafeAreas = 6,
    CustomImage = 7,
    AvSync = 8
}

/// <summary>Live A/V sync test telemetry (PrezentAvSyncStatus in prezent_render_c.h).</summary>
[StructLayout(LayoutKind.Sequential)]
public struct PrezentAvSyncStatus
{
    public byte Active;
    public byte FlashActive;
    public int DelayMs;
    public double PhaseMs;
    public double AudioLatencyMs;
    public ulong BeatCount;
}

/// <summary>A camera or microphone for the automatic A/V sync measurement (PrezentCaptureDeviceInfo, 392 bytes).</summary>
[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentCaptureDeviceInfo
{
    public fixed byte UniqueId[256];
    public fixed byte Name[128];
    public byte IsVideo;
    public fixed byte Reserved[7];

    public string GetUniqueId() { fixed (byte* p = UniqueId) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetName() { fixed (byte* p = Name) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

public enum PrezentAvSyncMeasureState
{
    Idle = 0,
    Running = 1,
    Done = 2,
    Failed = 3
}

/// <summary>Automatic A/V sync measurement progress / result (PrezentAvSyncMeasurement, 336 bytes).</summary>
[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentAvSyncMeasurement
{
    public int State;
    public int BeatsWanted;
    public int BeatsElapsed;
    public int BeatsUsed;
    public double AudioMinusVideoMs;
    public double SpreadMs;
    public double AudioPathMs;
    public double VideoPathMs;
    public double CameraResolutionMs;
    public int MeasuredAudioDelayMs;
    public int MeasuredVideoDelayMs;
    public int SuggestedAudioDelayMs;
    public int SuggestedVideoDelayMs;
    public byte OutOfRange;
    public fixed byte Reserved[7];
    public fixed byte Message[256];

    public readonly PrezentAvSyncMeasureState MeasureState => (PrezentAvSyncMeasureState)State;
    public string GetMessage() { fixed (byte* p = Message) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentScriptureRef
{
    public int BookNum;
    public int Chapter;
    public int VerseStart;
    public int VerseEnd;
    public fixed byte CanonicalName[64];
    public string GetCanonicalName() { fixed (byte* p = CanonicalName) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentScriptureSearchHit
{
    public fixed byte BibleAbbrev[16];
    public int BookNum;
    public int Chapter;
    public int Verse;
    public fixed byte Reference[96];
    public fixed byte Text[512];

    public string GetBibleAbbrev() { fixed (byte* p = BibleAbbrev) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetReference() { fixed (byte* p = Reference) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetText() { fixed (byte* p = Text) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

public enum PrezentScriptureSuggestionKind
{
    Book = 0,
    Reference = 1,
    Verse = 2
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentScriptureSuggestion
{
    public int Kind;
    public int BookNum;
    public int Chapter;
    public int VerseStart;
    public int VerseEnd;
    public int ChapterCount;
    public int Score;
    public int CachedInActive;
    public fixed byte BibleAbbrev[16];
    public fixed byte Completion[96];
    public fixed byte DisplayRef[96];
    public fixed byte MatchHint[64];
    public fixed byte Snippet[384];

    public string GetBibleAbbrev() { fixed (byte* p = BibleAbbrev) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetCompletion() { fixed (byte* p = Completion) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetDisplayRef() { fixed (byte* p = DisplayRef) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetMatchHint() { fixed (byte* p = MatchHint) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetSnippet() { fixed (byte* p = Snippet) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentLibraryItemSummary
{
    public fixed byte ItemId[64];
    public fixed byte LibraryName[64];
    public fixed byte Kind[24];
    public fixed byte Title[256];
    public fixed byte Author[128];
    public fixed byte CcliNumber[32];
    public fixed byte SourceOrigin[32];

    public string GetItemId() { fixed (byte* p = ItemId) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetLibraryName() { fixed (byte* p = LibraryName) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetKind() { fixed (byte* p = Kind) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetTitle() { fixed (byte* p = Title) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetAuthor() { fixed (byte* p = Author) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetCcliNumber() { fixed (byte* p = CcliNumber) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetSourceOrigin() { fixed (byte* p = SourceOrigin) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentScreenSummary
{
    public fixed byte Id[64];
    public fixed byte Name[128];
    public fixed byte Role[32];
    public int DisplayIndex;
    public uint Width;
    public uint Height;

    public string GetId() { fixed (byte* p = Id) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetName() { fixed (byte* p = Name) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetRole() { fixed (byte* p = Role) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentLookSummary
{
    public fixed byte Id[64];
    public fixed byte Name[128];
    public byte IsActive;

    public string GetId() { fixed (byte* p = Id) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetName() { fixed (byte* p = Name) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentTimerSummary
{
    public fixed byte Id[64];
    public fixed byte Name[128];
    public PrezentTimerKind Kind;
    public PrezentTimerState State;
    public int DurationSeconds;
    public int CurrentSeconds;
    public byte IsOverrun;
    public fixed byte FormattedTime[32];

    public string GetId() { fixed (byte* p = Id) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetName() { fixed (byte* p = Name) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetFormattedTime() { fixed (byte* p = FormattedTime) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentPropSummary
{
    public fixed byte Id[64];
    public fixed byte Name[128];
    public fixed byte TextContent[256];
    public fixed byte Position[32];
    public byte IsActive;

    public string GetId() { fixed (byte* p = Id) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetName() { fixed (byte* p = Name) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetTextContent() { fixed (byte* p = TextContent) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentMacroSummary
{
    public fixed byte Id[64];
    public fixed byte Name[128];
    public fixed byte Color[16];
    public int ActionCount;

    public string GetId() { fixed (byte* p = Id) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetName() { fixed (byte* p = Name) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetColor() { fixed (byte* p = Color) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentAudioBusSummary
{
    public fixed byte Id[64];
    public fixed byte Name[128];
    public int ChannelStart;
    public int ChannelCount;
    public float GainDb;
    public byte Muted;

    public string GetId() { fixed (byte* p = Id) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetName() { fixed (byte* p = Name) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentAudioTrackSummary
{
    public fixed byte Id[64];
    public fixed byte PlaylistName[128];
    public fixed byte Title[128];
    public fixed byte FilePath[512];
    public fixed byte BusId[64];
    public int FadeMs;
    public byte LoopEnabled;
    public byte IsPlaying;

    public string GetId() { fixed (byte* p = Id) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetPlaylistName() { fixed (byte* p = PlaylistName) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetTitle() { fixed (byte* p = Title) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetFilePath() { fixed (byte* p = FilePath) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetBusId() { fixed (byte* p = BusId) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentBroadcastStatus
{
    public byte NdiRuntimeAvailable;
    public byte NdiSenderActive;
    public byte DeckLinkRuntimeAvailable;
    public byte LiveVideoInputEnabled;
    public fixed byte NdiSourceName[128];
    public fixed byte ActiveAudioTrackPath[512];
    public fixed byte ActiveAudioBusId[64];
    public int ActiveAudioChannelStart;

    public string GetNdiSourceName() { fixed (byte* p = NdiSourceName) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetActiveAudioTrackPath() { fixed (byte* p = ActiveAudioTrackPath) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetActiveAudioBusId() { fixed (byte* p = ActiveAudioBusId) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentStageSnapshot
{
    public fixed byte LayoutName[128];
    public fixed byte CurrentSlideText[2048];
    public fixed byte CurrentGroupLabel[64];
    public fixed byte NextSlideText[2048];
    public fixed byte NextGroupLabel[64];
    public fixed byte SlideNotes[512];
    public fixed byte StageMessage[512];
    public fixed byte SystemClock[32];
    public fixed byte PrimaryTimerText[32];
    public byte TimerIsOverrun;
    public byte StageServerRunning;
    public ushort StageServerPort;
    // ABI v16: Bilingual Secondary Text, Musician Chords & Slide Progress
    public fixed byte CurrentSecondaryText[2048];
    public fixed byte CurrentChordsText[2048];
    public fixed byte NextChordsText[2048];
    public fixed byte SongKey[16];
    public float SlideProgress0To1;

    public string GetCurrentSlideText() { fixed (byte* p = CurrentSlideText) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetNextSlideText() { fixed (byte* p = NextSlideText) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetStageMessage() { fixed (byte* p = StageMessage) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetPrimaryTimerText() { fixed (byte* p = PrimaryTimerText) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetCurrentSecondaryText() { fixed (byte* p = CurrentSecondaryText) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetCurrentChordsText() { fixed (byte* p = CurrentChordsText) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetNextChordsText() { fixed (byte* p = NextChordsText) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetSongKey() { fixed (byte* p = SongKey) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentMigrationScan
{
    public byte Found;
    public int PresentationsCount;
    public int LibrariesCount;
    public int PlaylistsCount;
    public int ThemesCount;
    public int PropsCount;
    public int StageLayoutsCount;
    public int MediaCount;
    public fixed byte SourceKind[32];
    public fixed byte Summary[512];
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentMigrationResult
{
    public byte Ok;
    public int ItemsImported;
    public int SlidesImported;
    public int ThemesImported;
    public int PropsImported;
    public int StageLayoutsImported;
    public int WarningsCount;
    public fixed byte SourceKind[32];
    public fixed byte Message[512];
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentBibleImportResult
{
    public byte Ok;
    public int VersesImported;
    public fixed byte FormatDetected[32];
    public fixed byte Abbreviation[32];
    public fixed byte Message[256];

    public string GetFormatDetected() { fixed (byte* p = FormatDetected) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetAbbreviation() { fixed (byte* p = Abbreviation) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetMessage() { fixed (byte* p = Message) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentFormatImportResult
{
    public byte Ok;
    public int ItemsImported;
    public int SlidesImported;
    public fixed byte FormatDetected[32];
    public fixed byte FirstItemId[64];
    public fixed byte Message[256];

    public string GetFormatDetected() { fixed (byte* p = FormatDetected) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetFirstItemId() { fixed (byte* p = FirstItemId) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetMessage() { fixed (byte* p = Message) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentBundleResult
{
    public byte Ok;
    public int ItemsCount;
    public int SlidesCount;
    public int MediaFilesCount;
    public fixed byte Message[256];

    public string GetMessage() { fixed (byte* p = Message) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentCcliEntry
{
    public fixed byte SongTitle[256];
    public fixed byte Author[128];
    public fixed byte CcliNumber[32];
    public fixed byte ServiceDate[16];
    public int DisplayCount;

    public string GetSongTitle() { fixed (byte* p = SongTitle) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetAuthor() { fixed (byte* p = Author) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetCcliNumber() { fixed (byte* p = CcliNumber) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetServiceDate() { fixed (byte* p = ServiceDate) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentPcoSyncResult
{
    public byte Ok;
    public int ItemsImported;
    public int SongsImported;
    public fixed byte PlanTitle[128];
    public fixed byte Message[256];

    public string GetPlanTitle() { fixed (byte* p = PlanTitle) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetMessage() { fixed (byte* p = Message) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentScreenWarpConfig
{
    public fixed byte ScreenId[64];
    public float TlX, TlY, TrX, TrY, BrX, BrY, BlX, BlY;
    public float BlendLeft, BlendRight, BlendTop, BlendBottom;
    public float BlendGamma, BlackLevelLift;
    public float LedCropX, LedCropY, LedCropW, LedCropH;

    public string GetScreenId() { fixed (byte* p = ScreenId) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentProductionStatus
{
    public byte IsRecording;
    public byte IsStreamingRtmp;
    public byte LiveCaptionsEnabled;
    public byte LocaleIsRtl;
    public ulong RecordedFrames;
    public uint VideoBitrateKbps;
    public byte UseHevc;
    public int LoadedPluginsCount;
    public fixed byte ActiveLocale[16];
    public fixed byte RecordingPath[512];
    public fixed byte RtmpUrl[256];
    public fixed byte ActiveCaptionText[512];

    public string GetActiveLocale() { fixed (byte* p = ActiveLocale) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetRecordingPath() { fixed (byte* p = RecordingPath) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetActiveCaptionText() { fixed (byte* p = ActiveCaptionText) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentPluginSummary
{
    public fixed byte Id[64];
    public fixed byte Name[128];
    public fixed byte Version[32];
    public fixed byte Author[128];
    public fixed byte Path[512];
    public uint EventsReceived;
    public uint Failures;      // exceptions/faults that escaped the plugin's event handler
    public byte Disabled;      // 1 = stopped receiving events after a failure (stays listed)
    public fixed byte Reserved[3];

    public string GetId() { fixed (byte* p = Id) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetName() { fixed (byte* p = Name) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetVersion() { fixed (byte* p = Version) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetAuthor() { fixed (byte* p = Author) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentOnlineSongHit
{
    public fixed byte Provider[24];
    public fixed byte ExternalId[64];
    public fixed byte Title[256];
    public fixed byte Author[128];
    public fixed byte CcliNumber[32];
    public fixed byte Copyright[256];
    public byte IsPublicDomain;
    public fixed byte PreviewLyrics[4096];

    public string GetProvider() { fixed (byte* p = Provider) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetTitle() { fixed (byte* p = Title) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetAuthor() { fixed (byte* p = Author) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetCcliNumber() { fixed (byte* p = CcliNumber) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetPreviewLyrics() { fixed (byte* p = PreviewLyrics) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentSmartPastePreview
{
    public byte Detected;
    public fixed byte FormatKind[32];
    public fixed byte Title[256];
    public fixed byte Author[128];
    public fixed byte CcliNumber[32];
    public int EstimatedSlides;

    public string GetFormatKind() { fixed (byte* p = FormatKind) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetTitle() { fixed (byte* p = Title) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetAuthor() { fixed (byte* p = Author) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetCcliNumber() { fixed (byte* p = CcliNumber) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentBibleTranslationSummary
{
    public fixed byte Abbreviation[16];
    public fixed byte Name[128];
    public fixed byte Provider[24];
    public fixed byte DefaultApiBibleId[64];
    public fixed byte CopyrightNotice[256];
    public byte IsPublicDomain;
    public byte RequiresApiKey;
    public int CachedVerseCount;

    public string GetAbbreviation() { fixed (byte* p = Abbreviation) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetName() { fixed (byte* p = Name) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetProvider() { fixed (byte* p = Provider) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetDefaultApiBibleId() { fixed (byte* p = DefaultApiBibleId) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetCopyrightNotice() { fixed (byte* p = CopyrightNotice) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[Flags]
public enum PrezentLyricFormatFlags : uint
{
    None              = 0,
    NormalizeSections = 1u << 0,
    StripChords       = 1u << 1,
    StripPunctuation  = 1u << 2,
    TitleCaseLines    = 1u << 3,
    ReflowSlides      = 1u << 4,
    CleanAll          = 0x1Fu
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentExtractedWebLyrics
{
    public byte Ok;
    public byte BlockedByCaptcha;
    public fixed byte Title[256];
    public fixed byte Author[128];
    public fixed byte CcliNumber[32];
    public fixed byte Copyright[256];
    public fixed byte SourceHost[128];
    public fixed byte ExtractionMethod[48];
    public fixed byte Message[256];

    public string GetTitle() { fixed (byte* p = Title) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetAuthor() { fixed (byte* p = Author) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetCcliNumber() { fixed (byte* p = CcliNumber) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetCopyright() { fixed (byte* p = Copyright) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetSourceHost() { fixed (byte* p = SourceHost) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetExtractionMethod() { fixed (byte* p = ExtractionMethod) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetMessage() { fixed (byte* p = Message) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentGpuAdapterInfo
{
    public int AdapterIndex;
    public uint VendorId;
    public uint DeviceId;
    public ulong DedicatedVramMb;
    public ulong SharedMemoryMb;
    public byte IsHardwareAccelerated;
    public byte IsUnifiedMemory;
    public byte IsHighPerformance;
    public byte SupportsHwVideoDecode;
    public byte SupportsHwVideoEncode;
    public byte SupportsBcHapTextures;
    public byte SupportsNv12ZeroCopy;
    public byte IsActive;
    public fixed byte Name[128];
    public fixed byte Vendor[32];
    public fixed byte Backend[32];
    public fixed byte GpuFamily[64];

    public string GetName() { fixed (byte* p = Name) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetVendor() { fixed (byte* p = Vendor) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetBackend() { fixed (byte* p = Backend) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetGpuFamily() { fixed (byte* p = GpuFamily) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentRenderSnapshot
{
    public ulong FrameRevision;
    public ulong MediaRevision;
    public PrezentWorkspaceMode WorkspaceMode;
    private byte _isBlackout;
    private byte _isLogoActive;
    public uint ActiveLayersMask;
    public uint TransitionDurationMs;
    public PrezentThemeLayoutStyle ThemeStyle;
    private byte _transparentBackground;
    private byte _maskEnabled;
    public float BgR;
    public float BgG;
    public float BgB;
    public float BgA;
    public fixed byte ScreenId[64];
    public fixed byte ActiveLookId[64];
    public fixed byte ActiveMediaPath[512];
    public fixed byte LiveItemId[64];
    public int LiveSlideIndex;
    public fixed byte LiveGroupLabel[64];
    public fixed byte LiveSlideText[2048];
    public fixed byte LiveReference[128];
    public fixed byte AnnouncementText[1024];
    public fixed byte ActivePropsText[512];
    public fixed byte ActiveMessageText[512];
    public fixed byte PreviewItemId[64];
    public int PreviewSlideIndex;
    public fixed byte PreviewSlideText[2048];
    // ABI v13: Resolved Visual Theme & Legal Copyright/CCLI Footer Overlay
    public float ThemeFontSizeRatio;
    public float ThemeLineSpacingRatio;
    public float ThemeBoxX;
    public float ThemeBoxY;
    public float ThemeBoxW;
    public float ThemeBoxH;
    public float ThemeOutlineWidth;
    public float ThemeShadowOffsetX;
    public float ThemeShadowOffsetY;
    public int ThemeTextAlign;
    public int ThemeVerticalAlign;
    public int ThemeFontWeight;
    public byte ThemeUppercase;
    public byte ThemeDrawShadow;
    public fixed byte ReservedTheme[2];
    public fixed byte ThemeId[64];
    public fixed byte ThemeFontFamily[64];
    public fixed byte ThemeTextColor[16];
    public fixed byte ThemeOutlineColor[16];
    public fixed byte ThemeShadowColor[16];
    public fixed byte ThemeScrimColor[16];
    public fixed byte ThemeBackgroundColor[16];
    public fixed byte CopyrightOverlayText[512];
    // ABI v14: Foreground Media Mode & Per-Slide Auto-Advance
    public byte MediaIsForeground;
    public byte MediaEndAction;
    public fixed byte ReservedMedia[2];
    public int LiveAutoAdvanceSeconds;
    // ABI v16: Per-Slide Transitions & Bilingual Secondary Language Overlay
    public byte TransitionKind;
    public fixed byte ReservedV16[3];
    public float ThemeSecondaryFontSizeRatio;
    public fixed byte ThemeSecondaryTextColor[16];
    public fixed byte LiveSecondaryText[2048];
    public fixed byte PreviewSecondaryText[2048];

    public bool IsBlackout => _isBlackout != 0;
    public bool IsLogoActive => _isLogoActive != 0;
    public bool TransparentBackground => _transparentBackground != 0;
    public bool MaskEnabled => _maskEnabled != 0;
    public string GetScreenId() { fixed (byte* p = ScreenId) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetActiveLookId() { fixed (byte* p = ActiveLookId) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetActiveMediaPath() { fixed (byte* p = ActiveMediaPath) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetLiveItemId() { fixed (byte* p = LiveItemId) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetLiveSlideText() { fixed (byte* p = LiveSlideText) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetLiveReference() { fixed (byte* p = LiveReference) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetActivePropsText() { fixed (byte* p = ActivePropsText) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetActiveMessageText() { fixed (byte* p = ActiveMessageText) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetPreviewSlideText() { fixed (byte* p = PreviewSlideText) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetThemeId() { fixed (byte* p = ThemeId) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetThemeFontFamily() { fixed (byte* p = ThemeFontFamily) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetThemeTextColor() { fixed (byte* p = ThemeTextColor) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetCopyrightOverlayText() { fixed (byte* p = CopyrightOverlayText) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetThemeSecondaryTextColor() { fixed (byte* p = ThemeSecondaryTextColor) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetLiveSecondaryText() { fixed (byte* p = LiveSecondaryText) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetPreviewSecondaryText() { fixed (byte* p = PreviewSecondaryText) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

public enum PrezentTextAlign : int
{
    Left = 0,
    Center = 1,
    Right = 2
}

public enum PrezentVerticalAlign : int
{
    Top = 0,
    Middle = 1,
    Bottom = 2
}

public enum PrezentCopyrightDisplayMode : int
{
    Off = 0,
    FirstSlide = 1,
    LastSlide = 2,
    FirstAndLast = 3,
    AllSlides = 4
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentThemeConfig
{
    public fixed byte Id[64];
    public fixed byte Name[128];
    public PrezentThemeLayoutStyle LayoutStyle;
    public PrezentTextAlign TextAlign;
    public PrezentVerticalAlign VerticalAlign;
    public int FontWeight;
    public float FontSizeRatio;
    public float LineSpacingRatio;
    public float BoxX;
    public float BoxY;
    public float BoxW;
    public float BoxH;
    public float OutlineWidth;
    public float ShadowOffsetX;
    public float ShadowOffsetY;
    public byte TransparentBg;
    public byte DrawShadow;
    public byte Uppercase;
    public byte Reserved;
    public fixed byte FontFamily[64];
    public fixed byte TextColor[16];
    public fixed byte OutlineColor[16];
    public fixed byte ShadowColor[16];
    public fixed byte ScrimColor[16];
    public fixed byte BackgroundColor[16];
    public fixed byte BackgroundMediaPath[512];
    // ABI v16: Bilingual Secondary Language Styling
    public float SecondaryFontSizeRatio;
    public fixed byte SecondaryTextColor[16];

    public string GetId() { fixed (byte* p = Id) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetName() { fixed (byte* p = Name) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetFontFamily() { fixed (byte* p = FontFamily) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetTextColor() { fixed (byte* p = TextColor) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetOutlineColor() { fixed (byte* p = OutlineColor) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetShadowColor() { fixed (byte* p = ShadowColor) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetScrimColor() { fixed (byte* p = ScrimColor) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetBackgroundColor() { fixed (byte* p = BackgroundColor) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetBackgroundMediaPath() { fixed (byte* p = BackgroundMediaPath) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetSecondaryTextColor() { fixed (byte* p = SecondaryTextColor) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentCopyrightConfig
{
    public PrezentCopyrightDisplayMode Mode;
    public float FontSizeRatio;
    public byte ShowTitle;
    public byte ShowAuthor;
    public byte ShowCopyright;
    public byte ShowCcli;
    public fixed byte CcliLicenseNumber[32];

    public string GetCcliLicenseNumber() { fixed (byte* p = CcliLicenseNumber) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentArrangementInfo
{
    public fixed byte Id[64];
    public fixed byte ItemId[64];
    public fixed byte Name[128];
    public int EffectiveSlideCount;
    public byte IsDefault;
    public fixed byte Reserved[3];
    public fixed byte GroupSequenceCsv[1024];

    public string GetId() { fixed (byte* p = Id) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetItemId() { fixed (byte* p = ItemId) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetName() { fixed (byte* p = Name) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetGroupSequenceCsv() { fixed (byte* p = GroupSequenceCsv) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentEffectiveSlideInfo
{
    public int EffectiveIndex;
    public int MasterSlideIndex;
    public fixed byte GroupLabel[64];
    public fixed byte GroupColor[16];
    public fixed byte Text[2048];
    public fixed byte Notes[512];
    public fixed byte BackgroundMediaPath[512];
    // ABI v16: Bilingual Secondary Text, Musician Chords & Per-Slide Transition
    public fixed byte SecondaryText[2048];
    public fixed byte ChordsText[2048];
    public byte TransitionKind;
    public byte HasTransitionOverride;
    public fixed byte ReservedV16[2];
    public uint TransitionDurationMs;

    public string GetGroupLabel() { fixed (byte* p = GroupLabel) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetGroupColor() { fixed (byte* p = GroupColor) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetText() { fixed (byte* p = Text) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetNotes() { fixed (byte* p = Notes) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetBackgroundMediaPath() { fixed (byte* p = BackgroundMediaPath) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetSecondaryText() { fixed (byte* p = SecondaryText) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetChordsText() { fixed (byte* p = ChordsText) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentVideoPlaybackConfig
{
    public uint TargetRefreshHz;
    public byte HighQuality10Bit;
    public byte VsyncEnabled;
    public byte HwVideoDecode;
    public byte LowLatencyTripleBuffer;
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentPlaybackTelemetry
{
    public double DisplayRefreshHz;
    public double TargetRefreshHz;
    public double MeasuredFps;
    public double VideoFps;
    public uint VideoWidth;
    public uint VideoHeight;
    public ulong TotalFrames;
    public ulong DroppedFrames;
    public byte VsyncLocked;
    public byte Is10BitPipeline;
    public byte HwDecodeActive;
    public fixed byte PixelFormat[32];
    public fixed byte PacerMode[48];

    public string GetPixelFormat() { fixed (byte* p = PixelFormat) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetPacerMode() { fixed (byte* p = PacerMode) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public struct PrezentMidiConfig
{
    public byte Enabled;
    public byte AutoReconnect;
    public byte OsBackendActive;
    public int InputChannel;
    public int NoteOffset;
    public int InputDeviceIndex;
    public int OutputDeviceIndex;
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentMidiDeviceInfo
{
    public int Index;
    public byte IsInput;
    public byte IsVirtual;
    public byte IsConnected;
    public fixed byte Name[128];

    public string GetName() { fixed (byte* p = Name) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentMidiMappingInfo
{
    public int NoteOrCC;
    public byte MessageKind;
    public fixed byte ActionId[64];
    public fixed byte Label[128];

    public string GetActionId() { fixed (byte* p = ActionId) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetLabel() { fixed (byte* p = Label) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentMidiLogItem
{
    public ulong Sequence;
    public byte IsOutbound;
    public byte Channel;
    public byte MessageKind;
    public byte Data1;
    public byte Data2;
    public fixed byte ResolvedAction[96];

    public string GetResolvedAction() { fixed (byte* p = ResolvedAction) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentDeckLinkDeviceInfo
{
    public int DeviceIndex;
    public byte SupportsOutput;
    public byte SupportsInput;
    public byte SupportsExternalKeying;
    public byte SupportsInternalKeying;
    public byte IsActiveOutput;
    public fixed byte ModelName[128];
    public fixed byte DisplayName[128];

    public string GetModelName() { fixed (byte* p = ModelName) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetDisplayName() { fixed (byte* p = DisplayName) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentDeckLinkConfig
{
    public byte Enabled;
    public byte RuntimeAvailable;
    public int OutputDeviceIndex;
    public int InputDeviceIndex;
    public byte PixelFormat;
    public byte KeyingMode;
    public byte KeyLevel;
    public byte PremultipliedAlpha;
    public byte ReferenceSyncEnabled;
    public ulong FramesSubmitted;
    public fixed byte VideoMode[32];
    public fixed byte LibraryPath[256];

    public string GetVideoMode() { fixed (byte* p = VideoMode) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetLibraryPath() { fixed (byte* p = LibraryPath) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public void SetVideoMode(string mode)
    {
        var bytes = Encoding.UTF8.GetBytes(mode ?? "1080p59.94");
        int n = Math.Min(bytes.Length, 31);
        for (int i = 0; i < 32; i++) VideoMode[i] = i < n ? bytes[i] : (byte)0;
    }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentAtemConfig
{
    public byte Enabled;
    public ushort Port;
    public int LastProgramInput;
    public int LastPreviewInput;
    public byte Dsk1OnAir;
    public byte Dsk2OnAir;
    public ulong CommandsSent;
    public fixed byte IpAddress[64];
    public fixed byte LastStatus[128];
    // ABI v15: Live ATEM UDP session state
    public byte Connected;
    public byte ReservedAtem;
    public ushort SessionId;

    public string GetIpAddress() { fixed (byte* p = IpAddress) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetLastStatus() { fixed (byte* p = LastStatus) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public void SetIpAddress(string ip)
    {
        var bytes = Encoding.UTF8.GetBytes(ip ?? "192.168.10.240");
        int n = Math.Min(bytes.Length, 63);
        for (int i = 0; i < 64; i++) IpAddress[i] = i < n ? bytes[i] : (byte)0;
    }
}

// ABI v15 (Phase C / Tier 2): Ambient Worship Pads, Live PCO & Automated Service Intervals
[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentWorshipPadState
{
    public byte Active;
    public fixed byte Reserved[3];
    public float Volume;
    public int CrossfadeMs;
    public fixed byte KeyName[8];
    public fixed byte BusId[64];

    public string GetKeyName() { fixed (byte* p = KeyName) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetBusId() { fixed (byte* p = BusId) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentPcoServiceType
{
    public fixed byte Id[64];
    public fixed byte Name[128];

    public string GetId() { fixed (byte* p = Id) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetName() { fixed (byte* p = Name) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentPcoPlanSummary
{
    public fixed byte Id[64];
    public fixed byte ServiceTypeId[64];
    public fixed byte Title[128];
    public fixed byte Dates[64];
    public fixed byte SortDate[32];

    public string GetId() { fixed (byte* p = Id) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetServiceTypeId() { fixed (byte* p = ServiceTypeId) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetTitle() { fixed (byte* p = Title) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetDates() { fixed (byte* p = Dates) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetSortDate() { fixed (byte* p = SortDate) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentServiceInterval
{
    public fixed byte Id[64];
    public fixed byte Name[128];
    public int Weekday;
    public int Hour24;
    public int Minute;
    public byte Enabled;
    public fixed byte Reserved[3];
    public fixed byte ActionKind[32];
    public fixed byte TargetId[64];

    public string GetId() { fixed (byte* p = Id) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetName() { fixed (byte* p = Name) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetActionKind() { fixed (byte* p = ActionKind) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetTargetId() { fixed (byte* p = TargetId) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }

    public void SetId(string value) { fixed (byte* p = Id) WriteUtf8(p, 64, value); }
    public void SetName(string value) { fixed (byte* p = Name) WriteUtf8(p, 128, value); }
    public void SetActionKind(string value) { fixed (byte* p = ActionKind) WriteUtf8(p, 32, value); }
    public void SetTargetId(string value) { fixed (byte* p = TargetId) WriteUtf8(p, 64, value); }

    private static void WriteUtf8(byte* dst, int cap, string? value)
    {
        var bytes = Encoding.UTF8.GetBytes(value ?? "");
        int n = Math.Min(bytes.Length, cap - 1);
        for (int i = 0; i < cap; i++) dst[i] = i < n ? bytes[i] : (byte)0;
    }
}

// ABI v16 (Phase D / Tier 3 & Tier 4): Bilingual, Watch Folders, Undo/Redo, Stage Layout Editor, Transitions, LAN Sync, Captions, Chords, Booth Lock & Pre-Flight
public enum PrezentTransitionKind : int
{
    Cut = 0,
    Dissolve = 1,
    FadeBlack = 2,
    SlideLeft = 3,
    SlideRight = 4,
    PushUp = 5
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentWatchFolderInfo
{
    public fixed byte Id[64];
    public fixed byte FolderPath[512];
    public fixed byte Label[128];
    public fixed byte DefaultTag[32];
    public byte Enabled;
    public fixed byte Reserved[3];
    public int ItemCount;

    public string GetId() { fixed (byte* p = Id) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetFolderPath() { fixed (byte* p = FolderPath) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetLabel() { fixed (byte* p = Label) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetDefaultTag() { fixed (byte* p = DefaultTag) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentMediaAssetInfo
{
    public fixed byte Id[64];
    public fixed byte FilePath[512];
    public fixed byte FolderId[64];
    public fixed byte Title[128];
    public fixed byte MediaKind[16];
    public fixed byte Tag[32];
    public long FileSizeBytes;
    public long MtimeSec;

    public string GetId() { fixed (byte* p = Id) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetFilePath() { fixed (byte* p = FilePath) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetFolderId() { fixed (byte* p = FolderId) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetTitle() { fixed (byte* p = Title) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetMediaKind() { fixed (byte* p = MediaKind) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetTag() { fixed (byte* p = Tag) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentStageWidgetRect
{
    public fixed byte WidgetId[32];
    public byte Visible;
    public fixed byte Reserved[3];
    public float X;
    public float Y;
    public float W;
    public float H;
    public float FontScale;
    public fixed byte Color[16];

    public string GetWidgetId() { fixed (byte* p = WidgetId) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetColor() { fixed (byte* p = Color) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public void SetWidgetId(string value) { fixed (byte* p = WidgetId) WriteUtf8(p, 32, value); }
    public void SetColor(string value) { fixed (byte* p = Color) WriteUtf8(p, 16, value); }

    private static void WriteUtf8(byte* dst, int cap, string? value)
    {
        var bytes = Encoding.UTF8.GetBytes(value ?? "");
        int n = Math.Min(bytes.Length, cap - 1);
        for (int i = 0; i < cap; i++) dst[i] = i < n ? bytes[i] : (byte)0;
    }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentStageLayoutConfig
{
    public fixed byte Id[64];
    public fixed byte Name[128];
    public byte IsActive;
    public fixed byte Reserved[3];
    public int WidgetCount;
    public PrezentStageWidgetRect W0;
    public PrezentStageWidgetRect W1;
    public PrezentStageWidgetRect W2;
    public PrezentStageWidgetRect W3;
    public PrezentStageWidgetRect W4;
    public PrezentStageWidgetRect W5;
    public PrezentStageWidgetRect W6;
    public PrezentStageWidgetRect W7;

    public string GetId() { fixed (byte* p = Id) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetName() { fixed (byte* p = Name) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public void SetId(string value) { fixed (byte* p = Id) WriteUtf8(p, 64, value); }
    public void SetName(string value) { fixed (byte* p = Name) WriteUtf8(p, 128, value); }

    public PrezentStageWidgetRect GetWidget(int index) => index switch
    {
        0 => W0, 1 => W1, 2 => W2, 3 => W3, 4 => W4, 5 => W5, 6 => W6, _ => W7
    };

    public void SetWidget(int index, PrezentStageWidgetRect value)
    {
        switch (index)
        {
            case 0: W0 = value; break;
            case 1: W1 = value; break;
            case 2: W2 = value; break;
            case 3: W3 = value; break;
            case 4: W4 = value; break;
            case 5: W5 = value; break;
            case 6: W6 = value; break;
            case 7: W7 = value; break;
        }
    }

    private static void WriteUtf8(byte* dst, int cap, string? value)
    {
        var bytes = Encoding.UTF8.GetBytes(value ?? "");
        int n = Math.Min(bytes.Length, cap - 1);
        for (int i = 0; i < cap; i++) dst[i] = i < n ? bytes[i] : (byte)0;
    }
}

public enum PrezentSyncRole : int
{
    Off = 0,
    Leader = 1,
    Follower = 2
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentSyncConfig
{
    public int Role;
    public byte MirrorLiveCues;
    public byte SyncLibraryDeltas;
    public fixed byte Reserved[2];
    public fixed byte LeaderUrl[256];
    public fixed byte AccessToken[128];
    public fixed byte LastStatus[256];

    public string GetLeaderUrl() { fixed (byte* p = LeaderUrl) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetAccessToken() { fixed (byte* p = AccessToken) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetLastStatus() { fixed (byte* p = LastStatus) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }

    public void SetLeaderUrl(string value) { fixed (byte* p = LeaderUrl) WriteUtf8(p, 256, value); }
    public void SetAccessToken(string value) { fixed (byte* p = AccessToken) WriteUtf8(p, 128, value); }
    public void SetLastStatus(string value) { fixed (byte* p = LastStatus) WriteUtf8(p, 256, value); }

    private static void WriteUtf8(byte* dst, int cap, string? value)
    {
        var bytes = Encoding.UTF8.GetBytes(value ?? "");
        int n = Math.Min(bytes.Length, cap - 1);
        for (int i = 0; i < cap; i++) dst[i] = i < n ? bytes[i] : (byte)0;
    }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentSyncDeltaResult
{
    public byte Ok;
    public fixed byte Reserved[3];
    public int ItemsMerged;
    public int ScheduleItemsSynced;
    public fixed byte Message[256];

    public string GetMessage() { fixed (byte* p = Message) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

public enum PrezentPreflightStatus : int
{
    Pass = 0,
    Warn = 1,
    Fail = 2
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentPreflightCheckItem
{
    public fixed byte Id[64];
    public fixed byte Category[32];
    public fixed byte Title[128];
    public fixed byte Detail[256];
    public PrezentPreflightStatus Status;
    public fixed byte ActionHint[64];

    public string GetId() { fixed (byte* p = Id) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetCategory() { fixed (byte* p = Category) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetTitle() { fixed (byte* p = Title) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetDetail() { fixed (byte* p = Detail) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetActionHint() { fixed (byte* p = ActionHint) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

// ABI v11: is the library actually being saved?
[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentPersistenceStatus
{
    public byte IsInMemory;
    public byte IsReadOnly;
    public byte IsDegraded;
    public byte Reserved;
    public int FailedWriteCount;
    public fixed byte DbPath[512];
    public fixed byte LastError[256];

    public string GetDbPath() { fixed (byte* p = DbPath) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetLastError() { fixed (byte* p = LastError) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

// ABI v11: audience (projector) output health
[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentRenderOutputStatus
{
    public byte IsOpen;
    public byte DisplayConnected;
    public byte IsOnPrimary;
    public byte Reserved;
    public int DisplayCount;
    public uint DisplayId;
    public fixed byte DisplayName[128];

    public string GetDisplayName() { fixed (byte* p = DisplayName) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

// A display the audience output can be opened on (prezent_render_list_displays).
[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentRenderDisplayInfo
{
    public uint DisplayId;   // the id PrezentRenderOutputStatus.DisplayId reports for an output on this display
    public int Width;        // pixels
    public int Height;
    public byte IsPrimary;
    public fixed byte Reserved[3];
    public fixed byte Name[128];

    public string GetName() { fixed (byte* p = Name) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

// ABI v12: Fast Full-Configuration Backups (.pztbackup) & Portable Schedule Files (.pztsched)
[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentBackupResult
{
    public byte Ok;
    public byte IncludesMedia;
    public fixed byte Reserved[2];
    public int ItemsCount;
    public int SchedulesCount;
    public int ScreensCount;
    public int ThemesCount;
    public int MacrosCount;
    public int MediaFilesCount;
    public ulong TotalBytes;
    public fixed byte CreatedAt[64];
    public fixed byte Message[256];

    public string GetCreatedAt() { fixed (byte* p = CreatedAt) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetMessage() { fixed (byte* p = Message) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentScheduleFileResult
{
    public byte Ok;
    public byte ReplacedExisting;
    public fixed byte Reserved[2];
    public int ItemsCount;
    public int SlidesCount;
    public int MediaFilesCount;
    public fixed byte ScheduleName[128];
    public fixed byte Message[256];

    public string GetScheduleName() { fixed (byte* p = ScheduleName) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetMessage() { fixed (byte* p = Message) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

// ABI v14: Multi-Output Screen Assignments, Native HDMI Stage Display, Foreground Media & Auto-Advance
public enum PrezentMediaEndAction : int
{
    Clear = 0,
    Hold = 1,
    NextSlide = 2
}

public enum PrezentMediaCommandKind : int
{
    None = 0,
    Play = 1,
    Pause = 2,
    Toggle = 3,
    Restart = 4,
    Seek = 5,
    SetMuted = 6,
    ToggleMute = 7,
    SetVolume = 8,
    SetLoop = 9
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentMediaCommand
{
    public ulong Sequence;
    public PrezentMediaCommandKind Kind;
    public byte Flag;
    public fixed byte Reserved[3];
    public double Value;
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentCoreMediaTelemetry
{
    public byte HasMedia;
    public byte IsVideo;
    public byte IsPlaying;
    public byte IsForeground;
    public byte IsLooping;
    public byte IsMuted;
    public byte EndAction;
    public byte Reserved;
    public double PositionSec;
    public double DurationSec;
    public float Volume;
    public fixed byte MediaPath[512];

    public string GetMediaPath() { fixed (byte* p = MediaPath) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentScreenOutputInfo
{
    public fixed byte ScreenId[64];
    public fixed byte Role[32];
    public int DisplayIndex;
    public uint DisplayId;
    public int Width;
    public int Height;
    public byte IsOpen;
    public byte DisplayConnected;
    public byte IsOnPrimary;
    public byte Reserved;
    public fixed byte DisplayName[128];

    public string GetScreenId() { fixed (byte* p = ScreenId) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetRole() { fixed (byte* p = Role) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetDisplayName() { fixed (byte* p = DisplayName) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct PrezentMediaTransportState
{
    public byte HasMedia;
    public byte IsVideo;
    public byte IsPlaying;
    public byte IsForeground;
    public byte IsLooping;
    public byte IsMuted;
    public byte EndAction;
    public byte Reserved;
    public double PositionSec;
    public double DurationSec;
    public double TrimInSec;
    public double TrimOutSec;
    public float Volume;
    public fixed byte MediaPath[512];

    public string GetMediaPath() { fixed (byte* p = MediaPath) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
}

public static partial class PrezentNative
{
    private const string CoreLib = "prezent_core";
    private const string EngineLib = "prezent_engine";

    [LibraryImport(CoreLib, EntryPoint = "prezent_abi_version")]
    public static partial uint AbiVersion();

    [LibraryImport(CoreLib, EntryPoint = "prezent_version_string")]
    public static partial nint VersionStringPtr();
    public static string VersionString() => Marshal.PtrToStringUTF8(VersionStringPtr()) ?? "unknown";

    [LibraryImport(CoreLib, EntryPoint = "prezent_engine_create", StringMarshalling = StringMarshalling.Utf8)]
    public static partial nint EngineCreate(string dbPath);

    [LibraryImport(CoreLib, EntryPoint = "prezent_engine_destroy")]
    public static partial void EngineDestroy(nint engine);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_workspace_mode")]
    public static partial PrezentWorkspaceMode GetWorkspaceMode(nint engine);

    [LibraryImport(CoreLib, EntryPoint = "prezent_set_workspace_mode")]
    public static partial PrezentStatus SetWorkspaceMode(nint engine, PrezentWorkspaceMode mode);

    [LibraryImport(CoreLib, EntryPoint = "prezent_seed_demo_data")]
    public static partial PrezentStatus SeedDemoData(nint engine);

    [LibraryImport(CoreLib, EntryPoint = "prezent_seed_new_library")]
    public static partial PrezentStatus SeedNewLibrary(nint engine, out int outHymnsAdded);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_schedule_item_count")]
    public static partial int GetScheduleItemCount(nint engine);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_schedule_item_summary")]
    public static unsafe partial PrezentStatus GetScheduleItemSummary(
        nint engine, int index, byte* outItemId, nuint itemIdCap, byte* outTitle, nuint titleCap, byte* outKind, nuint kindCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_add_item_to_schedule", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus AddItemToSchedule(nint engine, string itemId, int insertIndex);

    [LibraryImport(CoreLib, EntryPoint = "prezent_reorder_schedule_item")]
    public static partial PrezentStatus ReorderScheduleItem(nint engine, int fromIndex, int toIndex);

    [LibraryImport(CoreLib, EntryPoint = "prezent_remove_schedule_item")]
    public static partial PrezentStatus RemoveScheduleItem(nint engine, int index);

    [LibraryImport(CoreLib, EntryPoint = "prezent_search_library_items", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial int SearchLibraryItems(nint engine, string query, PrezentLibraryItemSummary* outItems, int maxItems);

    [LibraryImport(CoreLib, EntryPoint = "prezent_create_song_from_text", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial PrezentStatus CreateSongFromText(nint engine, string title, string author, string rawLyrics, byte* outItemId, nuint outIdCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_item_slide_count", StringMarshalling = StringMarshalling.Utf8)]
    public static partial int GetItemSlideCount(nint engine, string itemId);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_item_slide_summary", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial PrezentStatus GetItemSlideSummary(
        nint engine, string itemId, int slideIndex, byte* outGroupLabel, nuint groupLabelCap, byte* outGroupColor, nuint groupColorCap, byte* outText, nuint textCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_select_preview", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus SelectPreview(nint engine, string itemId, int slideIndex);

    [LibraryImport(CoreLib, EntryPoint = "prezent_go_live_from_preview")]
    public static partial PrezentStatus GoLiveFromPreview(nint engine);

    [LibraryImport(CoreLib, EntryPoint = "prezent_fire_slide_live", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus FireSlideLive(nint engine, string itemId, int slideIndex);

    [LibraryImport(CoreLib, EntryPoint = "prezent_set_active_media_background", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus SetActiveMediaBackground(nint engine, string mediaPath);

    [LibraryImport(CoreLib, EntryPoint = "prezent_set_announcement_text", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus SetAnnouncementText(nint engine, string text);

    [LibraryImport(CoreLib, EntryPoint = "prezent_set_mask_enabled")]
    public static partial PrezentStatus SetMaskEnabled(nint engine, [MarshalAs(UnmanagedType.I1)] bool enabled);

    [LibraryImport(CoreLib, EntryPoint = "prezent_clear_layers")]
    public static partial PrezentStatus ClearLayers(nint engine, uint layerMask);

    [LibraryImport(CoreLib, EntryPoint = "prezent_set_blackout")]
    public static partial PrezentStatus SetBlackout(nint engine, [MarshalAs(UnmanagedType.I1)] bool enabled);

    [LibraryImport(CoreLib, EntryPoint = "prezent_set_logo")]
    public static partial PrezentStatus SetLogo(nint engine, [MarshalAs(UnmanagedType.I1)] bool enabled);

    // Phase 2: Looks, Screens, Timers, Props, Messages & Stage
    [LibraryImport(CoreLib, EntryPoint = "prezent_list_screens")]
    public static unsafe partial int ListScreens(nint engine, PrezentScreenSummary* outScreens, int maxScreens);

    [LibraryImport(CoreLib, EntryPoint = "prezent_list_looks")]
    public static unsafe partial int ListLooks(nint engine, PrezentLookSummary* outLooks, int maxLooks);

    [LibraryImport(CoreLib, EntryPoint = "prezent_set_active_look", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus SetActiveLook(nint engine, string lookId);

    [LibraryImport(CoreLib, EntryPoint = "prezent_set_active_preview_screen", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus SetActivePreviewScreen(nint engine, string screenId);

    [LibraryImport(CoreLib, EntryPoint = "prezent_list_timers")]
    public static unsafe partial int ListTimers(nint engine, PrezentTimerSummary* outTimers, int maxTimers);

    [LibraryImport(CoreLib, EntryPoint = "prezent_timer_control", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus TimerControl(nint engine, string timerId, PrezentTimerState state);

    [LibraryImport(CoreLib, EntryPoint = "prezent_list_props")]
    public static unsafe partial int ListProps(nint engine, PrezentPropSummary* outProps, int maxProps);

    [LibraryImport(CoreLib, EntryPoint = "prezent_set_prop_active", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus SetPropActive(nint engine, string propId, [MarshalAs(UnmanagedType.I1)] bool active);

    [LibraryImport(CoreLib, EntryPoint = "prezent_fire_message", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus FireMessage(nint engine, string text, int autoClearSeconds);

    [LibraryImport(CoreLib, EntryPoint = "prezent_clear_message")]
    public static partial PrezentStatus ClearMessage(nint engine);

    [LibraryImport(CoreLib, EntryPoint = "prezent_set_stage_message", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus SetStageMessage(nint engine, string stageMessage);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_stage_snapshot")]
    public static partial PrezentStatus GetStageSnapshot(nint engine, out PrezentStageSnapshot snapshot);

    [LibraryImport(CoreLib, EntryPoint = "prezent_start_stage_server")]
    public static partial PrezentStatus StartStageServer(nint engine, ushort port, out ushort boundPort);

    [LibraryImport(CoreLib, EntryPoint = "prezent_stop_stage_server")]
    public static partial PrezentStatus StopStageServer(nint engine);

    // Phase 3: Slide Navigation, Macros, Slide Actions, Multi-Channel Audio, Broadcast I/O & OpenAPI REST
    [LibraryImport(CoreLib, EntryPoint = "prezent_next_slide")]
    public static partial PrezentStatus NextSlide(nint engine);

    [LibraryImport(CoreLib, EntryPoint = "prezent_previous_slide")]
    public static partial PrezentStatus PreviousSlide(nint engine);

    [LibraryImport(CoreLib, EntryPoint = "prezent_list_macros")]
    public static unsafe partial int ListMacros(nint engine, PrezentMacroSummary* outMacros, int maxMacros);

    [LibraryImport(CoreLib, EntryPoint = "prezent_trigger_macro", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus TriggerMacro(nint engine, string macroId);

    [LibraryImport(CoreLib, EntryPoint = "prezent_attach_macro_to_slide", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus AttachMacroToSlide(nint engine, string itemId, int slideIndex, string macroId);

    [LibraryImport(CoreLib, EntryPoint = "prezent_list_audio_buses")]
    public static unsafe partial int ListAudioBuses(nint engine, PrezentAudioBusSummary* outBuses, int maxBuses);

    [LibraryImport(CoreLib, EntryPoint = "prezent_list_audio_tracks")]
    public static unsafe partial int ListAudioTracks(nint engine, PrezentAudioTrackSummary* outTracks, int maxTracks);

    [LibraryImport(CoreLib, EntryPoint = "prezent_add_audio_track", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial PrezentStatus AddAudioTrack(
        nint engine, string title, string filePath, string busId,
        [MarshalAs(UnmanagedType.I1)] bool loopEnabled, byte* outTrackId, nuint outCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_play_audio_track", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus PlayAudioTrack(nint engine, string trackId);

    [LibraryImport(CoreLib, EntryPoint = "prezent_stop_audio")]
    public static partial PrezentStatus StopAudio(nint engine);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_broadcast_status")]
    public static partial PrezentStatus GetBroadcastStatus(nint engine, out PrezentBroadcastStatus outStatus);

    [LibraryImport(CoreLib, EntryPoint = "prezent_set_ndi_enabled", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus SetNdiEnabled(nint engine, [MarshalAs(UnmanagedType.I1)] bool enabled, string sourceName);

    [LibraryImport(CoreLib, EntryPoint = "prezent_set_live_video_input_enabled")]
    public static partial PrezentStatus SetLiveVideoInputEnabled(nint engine, [MarshalAs(UnmanagedType.I1)] bool enabled);

    [LibraryImport(CoreLib, EntryPoint = "prezent_send_osc_int", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus SendOscInt(string ipv4Host, ushort port, string address, int value);

    [LibraryImport(CoreLib, EntryPoint = "prezent_send_artnet_dmx_channel", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus SendArtNetDmxChannel(string ipv4Host, ushort universe, ushort channel1Based, byte value);

    [LibraryImport(CoreLib, EntryPoint = "prezent_dispatch_http_request", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial PrezentStatus DispatchHttpRequest(
        nint engine, string method, string path, out int outHttpStatus, byte* outBody, nuint bodyCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_render_snapshot")]
    public static partial PrezentStatus GetRenderSnapshot(nint engine, out PrezentRenderSnapshot snapshot);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_screen_render_snapshot", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus GetScreenRenderSnapshot(nint engine, string screenId, out PrezentRenderSnapshot snapshot);

    [LibraryImport(CoreLib, EntryPoint = "prezent_has_deterministic_text_engine")]
    [return: MarshalAs(UnmanagedType.I1)]
    public static partial bool HasDeterministicTextEngine(nint engine);

    [LibraryImport(CoreLib, EntryPoint = "prezent_lookup_scripture_text", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial PrezentStatus LookupScriptureText(nint engine, string bibleAbbrev, string query, byte* outRef, nuint refCap, byte* outText, nuint textCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_search_scripture_keyword", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial int SearchScriptureKeyword(nint engine, string bibleAbbrev, string keywordQuery, PrezentScriptureSearchHit* outHits, int maxHits);

    [LibraryImport(CoreLib, EntryPoint = "prezent_suggest_scripture", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial int SuggestScripture(nint engine, string bibleAbbrev, string query, PrezentScriptureSuggestion* outSuggestions, int maxSuggestions);

    [LibraryImport(CoreLib, EntryPoint = "prezent_add_scripture_to_schedule", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial PrezentStatus AddScriptureToSchedule(nint engine, string bibleAbbrev, string query, int insertIndex, byte* outNewItemId, nuint outIdCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_import_bible_file", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus ImportBibleFile(nint engine, string path, string? abbrevOverride, string? nameOverride, out PrezentBibleImportResult result);

    [LibraryImport(CoreLib, EntryPoint = "prezent_import_propresenter_workspace", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus ImportProPresenterWorkspace(nint engine, string rootDir, out PrezentMigrationResult result);

    [LibraryImport(CoreLib, EntryPoint = "prezent_import_easyworship_workspace", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus ImportEasyWorshipWorkspace(nint engine, string rootDir, out PrezentMigrationResult result);

    [LibraryImport(CoreLib, EntryPoint = "prezent_rtf_to_plain_text")]
    public static unsafe partial PrezentStatus RtfToPlainText(byte* rtfInput, nuint rtfLen, byte* outText, nuint outCap, out nuint outWritten);

    // Phase 4: Ecosystem Formats, .pztpkg Bundles, CCLI Reporting, PCO Sync & BYOK Bible APIs
    [LibraryImport(CoreLib, EntryPoint = "prezent_import_format_file", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus ImportFormatFile(nint engine, string filePath, out PrezentFormatImportResult outResult);

    [LibraryImport(CoreLib, EntryPoint = "prezent_export_pztpkg", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus ExportPztpkg(
        nint engine, string destPath, [MarshalAs(UnmanagedType.I1)] bool includeMedia, out PrezentBundleResult outResult);

    [LibraryImport(CoreLib, EntryPoint = "prezent_import_pztpkg", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus ImportPztpkg(
        nint engine, string srcPath, string mediaExtractDir, out PrezentBundleResult outResult);

    [LibraryImport(CoreLib, EntryPoint = "prezent_list_ccli_usage")]
    public static unsafe partial int ListCcliUsage(nint engine, PrezentCcliEntry* outEntries, int maxEntries);

    [LibraryImport(CoreLib, EntryPoint = "prezent_export_ccli_report", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus ExportCcliReport(nint engine, string destPath, string formatCsvOrJson);

    [LibraryImport(CoreLib, EntryPoint = "prezent_build_pco_oauth_url", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial PrezentStatus BuildPcoOAuthUrl(
        string clientId, string redirectUri, string codeChallenge, string state, byte* outUrl, nuint urlCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_import_pco_plan_json")]
    public static unsafe partial PrezentStatus ImportPcoPlanJson(
        nint engine, byte* pcoJson, nuint pcoJsonLen, out PrezentPcoSyncResult outResult);

    [LibraryImport(CoreLib, EntryPoint = "prezent_build_byok_bible_url", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial PrezentStatus BuildByokBibleUrl(
        string provider, string bibleId, string referenceQuery, byte* outUrl, nuint urlCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_ingest_byok_bible_json", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial PrezentStatus IngestByokBibleJson(
        nint engine, string provider, string bibleAbbrev, byte* responseJson, nuint jsonLen, out PrezentBibleImportResult outResult);

    // Phase 5: Edge Blending/Warping, Program Recording/RTMP, Live Captions, RTL/i18n & Native C ABI Plugin Host
    [LibraryImport(CoreLib, EntryPoint = "prezent_get_screen_warp", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus GetScreenWarp(nint engine, string screenId, out PrezentScreenWarpConfig outConfig);

    [LibraryImport(CoreLib, EntryPoint = "prezent_set_screen_warp")]
    public static partial PrezentStatus SetScreenWarp(nint engine, in PrezentScreenWarpConfig config);

    [LibraryImport(CoreLib, EntryPoint = "prezent_reset_screen_warp", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus ResetScreenWarp(nint engine, string screenId);

    [LibraryImport(CoreLib, EntryPoint = "prezent_start_program_recording", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus StartProgramRecording(
        nint engine, string outputMp4Path, uint bitrateKbps, [MarshalAs(UnmanagedType.I1)] bool useHevc);

    [LibraryImport(CoreLib, EntryPoint = "prezent_stop_program_recording")]
    public static partial PrezentStatus StopProgramRecording(nint engine);

    [LibraryImport(CoreLib, EntryPoint = "prezent_set_rtmp_stream", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus SetRtmpStream(
        nint engine, [MarshalAs(UnmanagedType.I1)] bool enabled, string rtmpUrl, uint bitrateKbps);

    [LibraryImport(CoreLib, EntryPoint = "prezent_set_live_captions_enabled")]
    public static partial PrezentStatus SetLiveCaptionsEnabled(nint engine, [MarshalAs(UnmanagedType.I1)] bool enabled);

    [LibraryImport(CoreLib, EntryPoint = "prezent_push_live_caption", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus PushLiveCaption(
        nint engine, string captionText, [MarshalAs(UnmanagedType.I1)] bool isFinal);

    [LibraryImport(CoreLib, EntryPoint = "prezent_set_locale", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus SetLocale(nint engine, string localeCode);

    [LibraryImport(CoreLib, EntryPoint = "prezent_translate_ui_key", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial PrezentStatus TranslateUiKey(nint engine, string key, byte* outText, nuint outCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_load_plugin", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus LoadPlugin(nint engine, string libraryPath);

    [LibraryImport(CoreLib, EntryPoint = "prezent_list_plugins")]
    public static unsafe partial int ListPlugins(nint engine, PrezentPluginSummary* outPlugins, int maxPlugins);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_production_status")]
    public static partial PrezentStatus GetProductionStatus(nint engine, out PrezentProductionStatus outStatus);

    // SongSelect Drop-In: Smart Clipboard/Paste, Online Lyric Search (LRCLIB / Hymnary) & Offline Public-Domain Hymnal
    [LibraryImport(CoreLib, EntryPoint = "prezent_inspect_smart_paste")]
    public static unsafe partial PrezentStatus InspectSmartPaste(byte* rawText, nuint rawLen, out PrezentSmartPastePreview outPreview);

    [LibraryImport(CoreLib, EntryPoint = "prezent_import_smart_paste")]
    public static unsafe partial PrezentStatus ImportSmartPaste(
        nint engine, byte* rawText, nuint rawLen, [MarshalAs(UnmanagedType.I1)] bool addToSchedule, out PrezentFormatImportResult outResult);

    [LibraryImport(CoreLib, EntryPoint = "prezent_build_online_song_search_url", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial PrezentStatus BuildOnlineSongSearchUrl(string provider, string query, byte* outUrl, nuint urlCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_parse_online_song_search_json", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial int ParseOnlineSongSearchJson(
        string provider, byte* json, nuint jsonLen, PrezentOnlineSongHit* outHits, int maxHits);

    [LibraryImport(CoreLib, EntryPoint = "prezent_import_online_song_hit")]
    public static unsafe partial PrezentStatus ImportOnlineSongHit(
        nint engine, in PrezentOnlineSongHit hit, [MarshalAs(UnmanagedType.I1)] bool addToSchedule, byte* outItemId, nuint outIdCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_seed_public_domain_hymnal")]
    public static partial PrezentStatus SeedPublicDomainHymnal(nint engine, out int outHymnsAdded);

    // First-Class Bible Translation Registry (BSB, ESV, NIV, NLT, NASB, WEB, KJV + Custom Imports) & Smart Scripture Paste
    [LibraryImport(CoreLib, EntryPoint = "prezent_list_bible_translations")]
    public static unsafe partial int ListBibleTranslations(
        nint engine, PrezentBibleTranslationSummary* outBibles, int maxBibles);

    [LibraryImport(CoreLib, EntryPoint = "prezent_ingest_scripture_paste", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial PrezentStatus IngestScripturePaste(
        nint engine, string bibleAbbrev, string referenceHint, byte* rawText, nuint rawLen, out PrezentBibleImportResult outResult);

    // Web URL Lyric Extractor & Interactive Lyric Editor (ABI v9)
    [LibraryImport(CoreLib, EntryPoint = "prezent_validate_public_url", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial PrezentStatus ValidatePublicUrl(string rawUrl, byte* outNormalizedUrl, nuint outCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_extract_lyrics_from_web_html", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial PrezentStatus ExtractLyricsFromWebHtml(
        string sourceUrl, byte* htmlOrText, nuint htmlLen, out PrezentExtractedWebLyrics outResult, byte* outLyrics, nuint lyricsCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_format_lyrics")]
    public static unsafe partial PrezentStatus FormatLyrics(
        byte* rawLyrics, nuint rawLen, uint formatFlags, int maxLinesPerSlide, byte* outFormatted, nuint outCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_save_edited_song", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial PrezentStatus SaveEditedSong(
        nint engine,
        string title,
        string author,
        string copyright,
        string ccliNumber,
        string sourceOrigin,
        string lyricsText,
        int maxLinesPerSlide,
        [MarshalAs(UnmanagedType.I1)] bool addToSchedule,
        byte* outItemId,
        nuint outIdCap);

    // Direct3D 11 (NVIDIA / AMD / Intel) & Metal (Apple Silicon) GPU Acceleration Engine
    [LibraryImport(EngineLib, EntryPoint = "prezent_render_create")]
    public static partial nint RenderCreate(nint core);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_destroy")]
    public static partial void RenderDestroy(nint renderer);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_backend_name")]
    public static partial nint RenderBackendNamePtr(nint renderer);
    public static string RenderBackendName(nint renderer) => Marshal.PtrToStringUTF8(RenderBackendNamePtr(renderer)) ?? "GPU";

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_list_gpu_adapters")]
    public static unsafe partial int RenderListGpuAdapters(nint renderer, PrezentGpuAdapterInfo* outAdapters, int maxAdapters);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_get_active_gpu_info")]
    public static partial PrezentStatus RenderGetActiveGpuInfo(nint renderer, out PrezentGpuAdapterInfo outInfo);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_select_gpu_adapter")]
    public static partial PrezentStatus RenderSelectGpuAdapter(nint renderer, int adapterIndex);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_open_audience_output")]
    public static partial PrezentStatus RenderOpenAudienceOutput(nint renderer, int displayIndex);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_close_audience_output")]
    public static partial PrezentStatus RenderCloseAudienceOutput(nint renderer);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_needs_continuous_present")]
    [return: MarshalAs(UnmanagedType.I1)]
    public static partial bool RenderNeedsContinuousPresent(nint renderer);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_present_frame")]
    public static partial PrezentStatus RenderPresentFrame(nint renderer);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_set_video_config")]
    public static partial PrezentStatus RenderSetVideoConfig(nint renderer, in PrezentVideoPlaybackConfig config);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_get_video_config")]
    public static partial PrezentStatus RenderGetVideoConfig(nint renderer, out PrezentVideoPlaybackConfig outConfig);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_get_playback_telemetry")]
    public static partial PrezentStatus RenderGetPlaybackTelemetry(nint renderer, out PrezentPlaybackTelemetry outTelemetry);

    // ABI v10: Per-slide media/notes, ProPresenter MIDI Engine & Blackmagic DeckLink / ATEM
    [LibraryImport(CoreLib, EntryPoint = "prezent_get_item_slide_media_and_notes", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial PrezentStatus GetItemSlideMediaAndNotes(
        nint engine, string itemId, int slideIndex, byte* outMedia, nuint mediaCap, byte* outNotes, nuint notesCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_midi_list_devices")]
    public static unsafe partial int MidiListDevices(nint engine, PrezentMidiDeviceInfo* outDevices, int maxDevices);

    [LibraryImport(CoreLib, EntryPoint = "prezent_midi_get_config")]
    public static partial PrezentStatus MidiGetConfig(nint engine, out PrezentMidiConfig outConfig);

    [LibraryImport(CoreLib, EntryPoint = "prezent_midi_set_config")]
    public static partial PrezentStatus MidiSetConfig(nint engine, in PrezentMidiConfig config);

    [LibraryImport(CoreLib, EntryPoint = "prezent_midi_list_mappings")]
    public static unsafe partial int MidiListMappings(nint engine, PrezentMidiMappingInfo* outMappings, int maxMappings);

    [LibraryImport(CoreLib, EntryPoint = "prezent_midi_reset_default_map")]
    public static partial PrezentStatus MidiResetDefaultMap(nint engine);

    [LibraryImport(CoreLib, EntryPoint = "prezent_midi_arm_learn", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus MidiArmLearn(nint engine, string actionId);

    [LibraryImport(CoreLib, EntryPoint = "prezent_midi_get_armed_learn")]
    public static unsafe partial PrezentStatus MidiGetArmedLearn(nint engine, byte* outActionId, nuint outCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_midi_process_incoming")]
    public static partial PrezentStatus MidiProcessIncoming(nint engine, byte statusByte, byte data1, byte data2);

    [LibraryImport(CoreLib, EntryPoint = "prezent_midi_send_message")]
    public static partial PrezentStatus MidiSendMessage(nint engine, byte messageKind, byte channel1To16, byte data1, byte data2);

    [LibraryImport(CoreLib, EntryPoint = "prezent_midi_list_log")]
    public static unsafe partial int MidiListLog(nint engine, PrezentMidiLogItem* outItems, int maxItems);

    [LibraryImport(CoreLib, EntryPoint = "prezent_decklink_list_devices")]
    public static unsafe partial int DeckLinkListDevices(nint engine, PrezentDeckLinkDeviceInfo* outDevices, int maxDevices);

    [LibraryImport(CoreLib, EntryPoint = "prezent_decklink_get_config")]
    public static partial PrezentStatus DeckLinkGetConfig(nint engine, out PrezentDeckLinkConfig outConfig);

    [LibraryImport(CoreLib, EntryPoint = "prezent_decklink_set_config")]
    public static partial PrezentStatus DeckLinkSetConfig(nint engine, in PrezentDeckLinkConfig config);

    [LibraryImport(CoreLib, EntryPoint = "prezent_decklink_submit_rgba_frame")]
    public static unsafe partial PrezentStatus DeckLinkSubmitRgbaFrame(nint engine, byte* rgba, uint width, uint height);

    [LibraryImport(CoreLib, EntryPoint = "prezent_decklink_split_alpha_key_fill")]
    public static unsafe partial PrezentStatus DeckLinkSplitAlphaKeyFill(
        byte* rgba, uint width, uint height, [MarshalAs(UnmanagedType.I1)] bool premultipliedAlpha,
        byte* outFillRgba, nuint fillCap, byte* outKeyRgba, nuint keyCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_atem_get_config")]
    public static partial PrezentStatus AtemGetConfig(nint engine, out PrezentAtemConfig outConfig);

    [LibraryImport(CoreLib, EntryPoint = "prezent_atem_set_config")]
    public static partial PrezentStatus AtemSetConfig(nint engine, in PrezentAtemConfig config);

    [LibraryImport(CoreLib, EntryPoint = "prezent_atem_send_command", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus AtemSendCommand(nint engine, string commandKind, int param);

    [LibraryImport(CoreLib, EntryPoint = "prezent_set_transition_duration_ms")]
    public static partial PrezentStatus SetTransitionDurationMs(nint engine, uint durationMs);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_transition_duration_ms")]
    public static partial uint GetTransitionDurationMs(nint engine);

    // ABI v11: state revision, persistence health, startup failure reasons, remote access token, output health
    [LibraryImport(CoreLib, EntryPoint = "prezent_get_state_revision")]
    public static partial ulong GetStateRevision(nint engine);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_persistence_status")]
    public static partial PrezentStatus GetPersistenceStatus(nint engine, out PrezentPersistenceStatus outStatus);

    // Thread-local in the core: call it on the thread that called EngineCreate.
    [LibraryImport(CoreLib, EntryPoint = "prezent_get_last_create_error")]
    public static unsafe partial PrezentStatus GetLastCreateError(byte* outMessage, nuint messageCap);

    // Thread-local like the message: call it right after the failed EngineCreate, on the same thread.
    [LibraryImport(CoreLib, EntryPoint = "prezent_get_last_create_error_code")]
    public static partial PrezentCreateError GetLastCreateErrorCode();

    [LibraryImport(CoreLib, EntryPoint = "prezent_quarantine_database", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial PrezentStatus QuarantineDatabase(string dbPath, byte* outNewPath, nuint newPathCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_media_storage_dir")]
    public static unsafe partial PrezentStatus GetMediaStorageDir(nint engine, byte* outDir, nuint dirCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_remote_access_token")]
    public static unsafe partial PrezentStatus GetRemoteAccessToken(nint engine, byte* outToken, nuint tokenCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_regenerate_remote_access_token")]
    public static unsafe partial PrezentStatus RegenerateRemoteAccessToken(nint engine, byte* outToken, nuint tokenCap);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_get_output_status")]
    public static partial PrezentStatus RenderGetOutputStatus(nint renderer, out PrezentRenderOutputStatus outStatus);

    // Entries come in the order RenderOpenAudienceOutput's displayIndex counts them (0 = the primary display).
    [LibraryImport(EngineLib, EntryPoint = "prezent_render_list_displays")]
    public static unsafe partial int RenderListDisplays(nint renderer, PrezentRenderDisplayInfo* outDisplays, int maxDisplays);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_get_capabilities")]
    public static partial PrezentRenderCaps RenderGetCapabilities(nint renderer);

    // Returns a serial that changes with every new notice (0 = none yet) and copies the latest text.
    [LibraryImport(EngineLib, EntryPoint = "prezent_render_get_last_notice")]
    public static unsafe partial uint RenderGetLastNotice(nint renderer, byte* outMessage, nuint messageCap);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_get_recording_path")]
    public static unsafe partial PrezentStatus RenderGetRecordingPath(nint renderer, byte* outPath, nuint pathCap);

    // ABI v12: Fast Full-Configuration Backups (.pztbackup) & Portable Schedule Files (.pztsched)
    [LibraryImport(CoreLib, EntryPoint = "prezent_create_backup", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus CreateBackup(
        nint engine,
        string destBackupPath,
        string? uiPrefsJson,
        [MarshalAs(UnmanagedType.I1)] bool includeMedia,
        out PrezentBackupResult outResult);

    [LibraryImport(CoreLib, EntryPoint = "prezent_inspect_backup", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus InspectBackup(
        string srcBackupPath,
        out PrezentBackupResult outResult);

    [LibraryImport(CoreLib, EntryPoint = "prezent_restore_backup", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial PrezentStatus RestoreBackup(
        nint engine,
        string srcBackupPath,
        string? mediaExtractDir,
        byte* outUiPrefsJson,
        nuint uiPrefsCap,
        out PrezentBackupResult outResult);

    [LibraryImport(CoreLib, EntryPoint = "prezent_save_schedule_file", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus SaveScheduleFile(
        nint engine,
        string destPath,
        string? scheduleNameOverride,
        [MarshalAs(UnmanagedType.I1)] bool includeMedia,
        out PrezentScheduleFileResult outResult);

    [LibraryImport(CoreLib, EntryPoint = "prezent_load_schedule_file", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus LoadScheduleFile(
        nint engine,
        string srcPath,
        string? mediaExtractDir,
        [MarshalAs(UnmanagedType.I1)] bool replaceExisting,
        out PrezentScheduleFileResult outResult);

    [LibraryImport(CoreLib, EntryPoint = "prezent_clear_schedule")]
    public static partial PrezentStatus ClearSchedule(nint engine);

    // ABI v13: Visual Theme Designer, Legal Copyright/CCLI Overlay, Song Arrangements & Inline Slide Edit
    [LibraryImport(CoreLib, EntryPoint = "prezent_list_theme_configs")]
    public static unsafe partial int ListThemeConfigs(nint engine, PrezentThemeConfig* outThemes, int maxThemes);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_theme_config", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus GetThemeConfig(nint engine, string themeId, out PrezentThemeConfig outTheme);

    [LibraryImport(CoreLib, EntryPoint = "prezent_save_theme_config")]
    public static unsafe partial PrezentStatus SaveThemeConfig(nint engine, in PrezentThemeConfig theme, byte* outThemeId, nuint outIdCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_delete_theme", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus DeleteTheme(nint engine, string themeId);

    [LibraryImport(CoreLib, EntryPoint = "prezent_apply_theme_to_item", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus ApplyThemeToItem(nint engine, string itemId, string themeId);

    [LibraryImport(CoreLib, EntryPoint = "prezent_apply_theme_to_schedule", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus ApplyThemeToSchedule(nint engine, string themeId);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_item_theme_id", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial PrezentStatus GetItemThemeId(nint engine, string itemId, byte* outThemeId, nuint outCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_render_theme_preview_rgba", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial PrezentStatus RenderThemePreviewRgba(
        nint engine,
        in PrezentThemeConfig theme,
        string sampleText,
        string copyrightText,
        uint width,
        uint height,
        byte* outRgba,
        nuint rgbaByteCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_list_available_fonts")]
    public static unsafe partial PrezentStatus ListAvailableFonts(nint engine, byte* outFontsNewlines, nuint outCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_copyright_config")]
    public static partial PrezentStatus GetCopyrightConfig(nint engine, out PrezentCopyrightConfig outConfig);

    [LibraryImport(CoreLib, EntryPoint = "prezent_set_copyright_config")]
    public static partial PrezentStatus SetCopyrightConfig(nint engine, in PrezentCopyrightConfig config);

    [LibraryImport(CoreLib, EntryPoint = "prezent_list_item_arrangements", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial int ListItemArrangements(nint engine, string itemId, PrezentArrangementInfo* outArrangements, int maxArrangements);

    [LibraryImport(CoreLib, EntryPoint = "prezent_save_item_arrangement", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial PrezentStatus SaveItemArrangement(
        nint engine,
        string itemId,
        string arrangementIdOrEmpty,
        string name,
        string groupSequenceCsv,
        [MarshalAs(UnmanagedType.I1)] bool setAsDefault,
        byte* outArrangementId,
        nuint outIdCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_delete_item_arrangement", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus DeleteItemArrangement(nint engine, string arrangementId);

    [LibraryImport(CoreLib, EntryPoint = "prezent_set_active_item_arrangement", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus SetActiveItemArrangement(nint engine, string itemId, string arrangementIdOrEmpty);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_active_item_arrangement", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial PrezentStatus GetActiveItemArrangement(nint engine, string itemId, byte* outArrangementId, nuint outCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_list_effective_slides", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial int ListEffectiveSlides(nint engine, string itemId, PrezentEffectiveSlideInfo* outSlides, int maxSlides);

    [LibraryImport(CoreLib, EntryPoint = "prezent_update_slide_details", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus UpdateSlideDetails(
        nint engine,
        string itemId,
        int masterSlideIndex,
        string plainText,
        string groupLabel,
        string groupColor,
        string notes);

    [LibraryImport(CoreLib, EntryPoint = "prezent_insert_slide", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus InsertSlide(
        nint engine,
        string itemId,
        int insertAtMasterIndex,
        string groupLabel,
        string groupColor,
        string plainText,
        string notes);

    [LibraryImport(CoreLib, EntryPoint = "prezent_delete_slide", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus DeleteSlide(nint engine, string itemId, int masterSlideIndex);

    // ABI v14: Multi-Output Screen Assignments, Native HDMI Stage Display, Foreground Media & Auto-Advance
    [LibraryImport(CoreLib, EntryPoint = "prezent_set_active_media_ex", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus SetActiveMediaEx(
        nint engine,
        string mediaPath,
        [MarshalAs(UnmanagedType.I1)] bool isForeground,
        PrezentMediaEndAction endAction);

    [LibraryImport(CoreLib, EntryPoint = "prezent_set_screen_display_assignment", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus SetScreenDisplayAssignment(nint engine, string screenId, int displayIndex);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_screen_display_assignment", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus GetScreenDisplayAssignment(nint engine, string screenId, out int outDisplayIndex);

    [LibraryImport(CoreLib, EntryPoint = "prezent_render_stage_display_bitmap")]
    public static unsafe partial PrezentStatus RenderStageDisplayBitmap(
        nint engine, uint width, uint height, byte* outRgba, nuint rgbaByteCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_set_slide_auto_advance", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus SetSlideAutoAdvance(nint engine, string itemId, int masterSlideIndex, int seconds);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_slide_auto_advance", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus GetSlideAutoAdvance(nint engine, string itemId, int masterSlideIndex, out int outSeconds);

    [LibraryImport(CoreLib, EntryPoint = "prezent_enqueue_media_command")]
    public static partial PrezentStatus EnqueueMediaCommand(
        nint engine, PrezentMediaCommandKind kind, double value, [MarshalAs(UnmanagedType.I1)] bool flag);

    [LibraryImport(CoreLib, EntryPoint = "prezent_poll_media_command")]
    public static partial PrezentStatus PollMediaCommand(nint engine, out PrezentMediaCommand outCommand);

    [LibraryImport(CoreLib, EntryPoint = "prezent_publish_media_telemetry")]
    public static partial PrezentStatus PublishMediaTelemetry(nint engine, in PrezentCoreMediaTelemetry telemetry);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_media_telemetry")]
    public static partial PrezentStatus GetMediaTelemetry(nint engine, out PrezentCoreMediaTelemetry outTelemetry);

    // Engine ABI v14: Simultaneous Physical & Virtual Multi-Output Screens + Foreground Media Transport
    [LibraryImport(EngineLib, EntryPoint = "prezent_render_open_screen_output", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus RenderOpenScreenOutput(nint renderer, string screenId, int displayIndex, string? role);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_close_screen_output", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus RenderCloseScreenOutput(nint renderer, string screenId);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_close_all_screen_outputs")]
    public static partial PrezentStatus RenderCloseAllScreenOutputs(nint renderer);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_list_active_outputs")]
    public static unsafe partial int RenderListActiveOutputs(nint renderer, PrezentScreenOutputInfo* outOutputs, int maxOutputs);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_set_ndi_screen_id", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus RenderSetNdiScreenId(nint renderer, string screenId);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_get_ndi_screen_id")]
    public static unsafe partial PrezentStatus RenderGetNdiScreenId(nint renderer, byte* outScreenId, nuint cap);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_media_play")]
    public static partial PrezentStatus RenderMediaPlay(nint renderer);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_media_pause")]
    public static partial PrezentStatus RenderMediaPause(nint renderer);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_media_seek")]
    public static partial PrezentStatus RenderMediaSeek(nint renderer, double seconds);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_media_set_volume")]
    public static partial PrezentStatus RenderMediaSetVolume(nint renderer, float volume0To1);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_media_set_muted")]
    public static partial PrezentStatus RenderMediaSetMuted(nint renderer, [MarshalAs(UnmanagedType.I1)] bool muted);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_media_set_loop")]
    public static partial PrezentStatus RenderMediaSetLoop(nint renderer, [MarshalAs(UnmanagedType.I1)] bool loopEnabled);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_media_set_trim")]
    public static partial PrezentStatus RenderMediaSetTrim(nint renderer, double inSec, double outSec);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_media_set_end_action")]
    public static partial PrezentStatus RenderMediaSetEndAction(nint renderer, byte endAction);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_get_media_transport_state")]
    public static partial PrezentStatus RenderGetMediaTransportState(nint renderer, out PrezentMediaTransportState outState);

    // Projector Alignment & Broadcast Calibration Test Pattern Engine
    [LibraryImport(EngineLib, EntryPoint = "prezent_render_set_test_pattern", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus RenderSetTestPattern(
        nint renderer,
        string? screenId,
        int pattern,
        string? customImagePath);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_get_test_pattern", StringMarshalling = StringMarshalling.Utf8)]
    public static partial int RenderGetTestPattern(nint renderer, string? screenId);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_get_av_sync_status")]
    public static partial PrezentStatus RenderGetAvSyncStatus(nint renderer, out PrezentAvSyncStatus outStatus);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_get_effective_video_delay_ms", StringMarshalling = StringMarshalling.Utf8)]
    public static partial int RenderGetEffectiveVideoDelayMs(nint renderer, string screenId);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_list_capture_devices")]
    public static unsafe partial int RenderListCaptureDevices(PrezentCaptureDeviceInfo* outDevices, int capacity);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_start_av_sync_measurement", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus RenderStartAvSyncMeasurement(
        nint renderer,
        string screenId,
        string cameraUniqueId,
        string microphoneUniqueId,
        int beats);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_cancel_av_sync_measurement")]
    public static partial PrezentStatus RenderCancelAvSyncMeasurement(nint renderer);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_get_av_sync_measurement")]
    public static partial PrezentStatus RenderGetAvSyncMeasurement(nint renderer, out PrezentAvSyncMeasurement outMeasurement);

    [LibraryImport(EngineLib, EntryPoint = "prezent_render_export_test_pattern_png", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus RenderExportTestPatternPng(
        int pattern,
        uint width,
        uint height,
        string? label,
        string outPngPath);

    // ABI v15 (Phase C / Tier 2): Live Preview Render, Real ATEM/DeckLink/NDI Audio, Multi-Bus Audio & Worship Pads, Live PCO & Service Intervals
    [LibraryImport(CoreLib, EntryPoint = "prezent_render_screen_preview_rgba", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial PrezentStatus RenderScreenPreviewRgba(
        nint engine,
        string screenId,
        [MarshalAs(UnmanagedType.I1)] bool isPreviewDeck,
        uint width,
        uint height,
        byte* outRgba,
        nuint rgbaByteCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_atem_connect")]
    public static partial PrezentStatus AtemConnect(nint engine);

    [LibraryImport(CoreLib, EntryPoint = "prezent_atem_disconnect")]
    public static partial PrezentStatus AtemDisconnect(nint engine);

    [LibraryImport(CoreLib, EntryPoint = "prezent_ndi_submit_audio_f32")]
    public static unsafe partial PrezentStatus NdiSubmitAudioF32(
        nint engine,
        float* interleavedSamples,
        int sampleRate,
        int channels,
        int framesPerChannel);

    [LibraryImport(CoreLib, EntryPoint = "prezent_update_audio_bus", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus UpdateAudioBus(
        nint engine,
        string busId,
        int channelStart,
        int channelCount,
        float gainDb,
        [MarshalAs(UnmanagedType.I1)] bool muted);

    [LibraryImport(CoreLib, EntryPoint = "prezent_set_audio_output_delay_ms")]
    public static partial PrezentStatus SetAudioOutputDelayMs(nint engine, int delayMs);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_audio_output_delay_ms")]
    public static partial int GetAudioOutputDelayMs(nint engine);

    [LibraryImport(CoreLib, EntryPoint = "prezent_set_stream_audio_delay_ms")]
    public static partial PrezentStatus SetStreamAudioDelayMs(nint engine, int delayMs);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_stream_audio_delay_ms")]
    public static partial int GetStreamAudioDelayMs(nint engine);

    [LibraryImport(CoreLib, EntryPoint = "prezent_set_screen_video_delay_ms", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus SetScreenVideoDelayMs(nint engine, string screenId, int delayMs);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_screen_video_delay_ms", StringMarshalling = StringMarshalling.Utf8)]
    public static partial int GetScreenVideoDelayMs(nint engine, string screenId);

    [LibraryImport(CoreLib, EntryPoint = "prezent_set_audio_ndi_embed")]
    public static partial PrezentStatus SetAudioNdiEmbed(nint engine, [MarshalAs(UnmanagedType.I1)] bool enabled);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_audio_ndi_embed")]
    [return: MarshalAs(UnmanagedType.I1)]
    public static partial bool GetAudioNdiEmbed(nint engine);

    [LibraryImport(CoreLib, EntryPoint = "prezent_start_worship_pad", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus StartWorshipPad(
        nint engine,
        string keyName,
        float volume0To1,
        int crossfadeMs,
        string busId);

    [LibraryImport(CoreLib, EntryPoint = "prezent_stop_worship_pad")]
    public static partial PrezentStatus StopWorshipPad(nint engine, int fadeMs);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_worship_pad_state")]
    public static partial PrezentStatus GetWorshipPadState(nint engine, out PrezentWorshipPadState outState);

    [LibraryImport(CoreLib, EntryPoint = "prezent_render_worship_pad_pcm")]
    public static unsafe partial PrezentStatus RenderWorshipPadPcm(
        nint engine,
        float* outInterleavedStereo,
        int frames,
        int sampleRate);

    [LibraryImport(CoreLib, EntryPoint = "prezent_pco_generate_pkce")]
    public static unsafe partial PrezentStatus PcoGeneratePkce(
        byte* outVerifier,
        nuint verifierCap,
        byte* outChallenge,
        nuint challengeCap,
        byte* outState,
        nuint stateCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_pco_start_oauth_listener", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus PcoStartOAuthListener(
        nint engine,
        string expectedState,
        out ushort outBoundPort);

    [LibraryImport(CoreLib, EntryPoint = "prezent_pco_poll_oauth_code")]
    public static unsafe partial PrezentStatus PcoPollOAuthCode(
        nint engine,
        byte* outCode,
        nuint codeCap,
        out byte outReady);

    [LibraryImport(CoreLib, EntryPoint = "prezent_pco_stop_oauth_listener")]
    public static partial PrezentStatus PcoStopOAuthListener(nint engine);

    [LibraryImport(CoreLib, EntryPoint = "prezent_pco_parse_service_types_json")]
    public static unsafe partial int PcoParseServiceTypesJson(
        byte* json,
        nuint jsonLen,
        PrezentPcoServiceType* outTypes,
        int maxTypes);

    [LibraryImport(CoreLib, EntryPoint = "prezent_pco_parse_plans_json", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial int PcoParsePlansJson(
        string serviceTypeId,
        byte* json,
        nuint jsonLen,
        PrezentPcoPlanSummary* outPlans,
        int maxPlans);

    [LibraryImport(CoreLib, EntryPoint = "prezent_list_service_intervals")]
    public static unsafe partial int ListServiceIntervals(
        nint engine,
        PrezentServiceInterval* outIntervals,
        int maxIntervals);

    [LibraryImport(CoreLib, EntryPoint = "prezent_save_service_interval")]
    public static unsafe partial PrezentStatus SaveServiceInterval(
        nint engine,
        in PrezentServiceInterval interval,
        byte* outId,
        nuint outIdCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_delete_service_interval", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus DeleteServiceInterval(nint engine, string intervalId);

    // ABI v16 (Phase D / Tier 3 & Tier 4): Bilingual, Watch Folders, Undo/Redo, Stage Layout Editor, Transitions, LAN Sync, Captions, Chords, Booth Lock & Pre-Flight
    [LibraryImport(CoreLib, EntryPoint = "prezent_update_slide_bilingual_and_chords", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus UpdateSlideBilingualAndChords(
        nint engine,
        string itemId,
        int masterSlideIndex,
        string secondaryText,
        string chordsText);

    [LibraryImport(CoreLib, EntryPoint = "prezent_transpose_chordpro", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial PrezentStatus TransposeChordPro(
        string chordpro,
        int semitones,
        [MarshalAs(UnmanagedType.I1)] bool nashvilleMode,
        string songKeyOrEmpty,
        byte* outText,
        nuint outCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_list_watch_folders")]
    public static unsafe partial int ListWatchFolders(
        nint engine,
        PrezentWatchFolderInfo* outFolders,
        int maxFolders);

    [LibraryImport(CoreLib, EntryPoint = "prezent_add_watch_folder", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial PrezentStatus AddWatchFolder(
        nint engine,
        string folderPath,
        string label,
        string defaultTag,
        byte* outId,
        nuint outIdCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_remove_watch_folder", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus RemoveWatchFolder(nint engine, string folderId);

    [LibraryImport(CoreLib, EntryPoint = "prezent_scan_watch_folders")]
    public static partial PrezentStatus ScanWatchFolders(nint engine, out int outTotalAssets);

    [LibraryImport(CoreLib, EntryPoint = "prezent_list_media_assets", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial int ListMediaAssets(
        nint engine,
        string tagFilterOrEmpty,
        string queryOrEmpty,
        PrezentMediaAssetInfo* outAssets,
        int maxAssets);

    [LibraryImport(CoreLib, EntryPoint = "prezent_set_media_asset_tag", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus SetMediaAssetTag(nint engine, string assetId, string tag);

    [LibraryImport(CoreLib, EntryPoint = "prezent_can_undo")]
    [return: MarshalAs(UnmanagedType.I1)]
    public static partial bool CanUndo(nint engine);

    [LibraryImport(CoreLib, EntryPoint = "prezent_can_redo")]
    [return: MarshalAs(UnmanagedType.I1)]
    public static partial bool CanRedo(nint engine);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_undo_label")]
    public static unsafe partial PrezentStatus GetUndoLabel(nint engine, byte* outLabel, nuint labelCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_redo_label")]
    public static unsafe partial PrezentStatus GetRedoLabel(nint engine, byte* outLabel, nuint labelCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_undo")]
    public static unsafe partial PrezentStatus Undo(nint engine, byte* outLabel, nuint labelCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_redo")]
    public static unsafe partial PrezentStatus Redo(nint engine, byte* outLabel, nuint labelCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_active_stage_layout")]
    public static partial PrezentStatus GetActiveStageLayout(nint engine, out PrezentStageLayoutConfig outLayout);

    [LibraryImport(CoreLib, EntryPoint = "prezent_save_stage_layout")]
    public static partial PrezentStatus SaveStageLayout(nint engine, in PrezentStageLayoutConfig layout);

    [LibraryImport(CoreLib, EntryPoint = "prezent_reset_stage_layout_default")]
    public static partial PrezentStatus ResetStageLayoutDefault(nint engine);

    [LibraryImport(CoreLib, EntryPoint = "prezent_set_transition_kind")]
    public static partial PrezentStatus SetTransitionKind(nint engine, PrezentTransitionKind kind);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_transition_kind")]
    public static partial PrezentTransitionKind GetTransitionKind(nint engine);

    [LibraryImport(CoreLib, EntryPoint = "prezent_set_slide_transition", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus SetSlideTransition(
        nint engine,
        string itemId,
        int masterSlideIndex,
        [MarshalAs(UnmanagedType.I1)] bool hasOverride,
        PrezentTransitionKind kind,
        uint durationMs);

    [LibraryImport(CoreLib, EntryPoint = "prezent_sync_get_config")]
    public static partial PrezentStatus SyncGetConfig(nint engine, out PrezentSyncConfig outConfig);

    [LibraryImport(CoreLib, EntryPoint = "prezent_sync_set_config")]
    public static partial PrezentStatus SyncSetConfig(nint engine, in PrezentSyncConfig config);

    [LibraryImport(CoreLib, EntryPoint = "prezent_sync_export_leader_state_json")]
    public static unsafe partial PrezentStatus SyncExportLeaderStateJson(nint engine, byte* outJson, nuint outCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_sync_apply_leader_state_json")]
    public static unsafe partial PrezentStatus SyncApplyLeaderStateJson(nint engine, byte* json, nuint jsonLen);

    [LibraryImport(CoreLib, EntryPoint = "prezent_sync_export_delta_json", StringMarshalling = StringMarshalling.Utf8)]
    public static unsafe partial PrezentStatus SyncExportDeltaJson(nint engine, string sinceIsoOrEmpty, byte* outJson, nuint outCap);

    [LibraryImport(CoreLib, EntryPoint = "prezent_sync_import_delta_json")]
    public static unsafe partial PrezentStatus SyncImportDeltaJson(nint engine, byte* json, nuint jsonLen, out PrezentSyncDeltaResult outResult);

    [LibraryImport(CoreLib, EntryPoint = "prezent_set_booth_lock", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus SetBoothLock(
        nint engine,
        [MarshalAs(UnmanagedType.I1)] bool locked,
        string optionalPinOrEmpty);

    [LibraryImport(CoreLib, EntryPoint = "prezent_get_booth_lock_status")]
    public static partial PrezentStatus GetBoothLockStatus(
        nint engine,
        out byte outLocked,
        out byte outHasPin);

    [LibraryImport(CoreLib, EntryPoint = "prezent_unlock_booth", StringMarshalling = StringMarshalling.Utf8)]
    public static partial PrezentStatus UnlockBooth(nint engine, string pinOrEmpty);

    [LibraryImport(CoreLib, EntryPoint = "prezent_run_preflight_check")]
    public static unsafe partial int RunPreflightCheck(
        nint engine,
        PrezentPreflightCheckItem* outChecks,
        int maxChecks);

    // Windows DPAPI (crypt32.dll / kernel32.dll) for per-user encrypted PCO OAuth token storage
    [StructLayout(LayoutKind.Sequential)]
    public struct WinDataBlob
    {
        public int cbData;
        public nint pbData;
    }

    [LibraryImport("crypt32.dll", EntryPoint = "CryptProtectData", StringMarshalling = StringMarshalling.Utf16)]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static unsafe partial bool CryptProtectData(
        WinDataBlob* pDataIn,
        string? szDataDescr,
        nint pOptionalEntropy,
        nint pvReserved,
        nint pPromptStruct,
        int dwFlags,
        WinDataBlob* pDataOut);

    [LibraryImport("crypt32.dll", EntryPoint = "CryptUnprotectData")]
    [return: MarshalAs(UnmanagedType.Bool)]
    public static unsafe partial bool CryptUnprotectData(
        WinDataBlob* pDataIn,
        nint ppszDataDescr,
        nint pOptionalEntropy,
        nint pvReserved,
        nint pPromptStruct,
        int dwFlags,
        WinDataBlob* pDataOut);

    [LibraryImport("kernel32.dll", EntryPoint = "LocalFree")]
    public static partial nint LocalFree(nint hMem);

    public static unsafe string GetLastCreateErrorMessage()
    {
        var buf = stackalloc byte[512];
        return GetLastCreateError(buf, 512) == PrezentStatus.Ok ? Marshal.PtrToStringUTF8((nint)buf) ?? "" : "";
    }

    /// <summary>Moves a library that cannot be opened aside (it is kept, renamed). Returns its new path, or null on failure.</summary>
    public static unsafe string? QuarantineDatabase(string dbPath)
    {
        var buf = stackalloc byte[1024];
        return QuarantineDatabase(dbPath, buf, 1024) == PrezentStatus.Ok ? Marshal.PtrToStringUTF8((nint)buf) ?? "" : null;
    }

    public static unsafe string ConvertRtfToPlainText(string rtf)
    {
        var inputBytes = Encoding.UTF8.GetBytes(rtf);
        var outBuf = new byte[Math.Max(256, inputBytes.Length * 2)];
        fixed (byte* inPtr = inputBytes)
        fixed (byte* outPtr = outBuf)
        {
            if (RtfToPlainText(inPtr, (nuint)inputBytes.Length, outPtr, (nuint)outBuf.Length, out var written) == PrezentStatus.Ok)
            {
                return Encoding.UTF8.GetString(outBuf, 0, (int)written);
            }
        }
        return string.Empty;
    }
}
