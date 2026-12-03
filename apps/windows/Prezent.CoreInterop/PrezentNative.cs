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

    public string GetCurrentSlideText() { fixed (byte* p = CurrentSlideText) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetNextSlideText() { fixed (byte* p = NextSlideText) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetStageMessage() { fixed (byte* p = StageMessage) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetPrimaryTimerText() { fixed (byte* p = PrimaryTimerText) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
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

    public string GetIpAddress() { fixed (byte* p = IpAddress) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public string GetLastStatus() { fixed (byte* p = LastStatus) return Marshal.PtrToStringUTF8((nint)p) ?? ""; }
    public void SetIpAddress(string ip)
    {
        var bytes = Encoding.UTF8.GetBytes(ip ?? "192.168.10.240");
        int n = Math.Min(bytes.Length, 63);
        for (int i = 0; i < 64; i++) IpAddress[i] = i < n ? bytes[i] : (byte)0;
    }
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
