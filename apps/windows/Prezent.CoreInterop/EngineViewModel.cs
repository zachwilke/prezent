using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;

namespace Prezent.CoreInterop;

public enum PrezentAppearanceMode
{
    Dark = 0,
    Light = 1,
    LowLight = 2
}

public sealed record ScheduleItemDto(string ItemId, string Title, string Kind, int SortOrder = 0);
public sealed record LibraryItemDto(string ItemId, string LibraryName, string Kind, string Title, string Author, string CcliNumber, string SourceOrigin);
public sealed record SlideDto(
    string ItemId,
    int Index,
    string GroupLabel,
    string GroupColorHex,
    string Text,
    int MasterIndex = -1,
    string Notes = "",
    string MediaPath = "",
    string SecondaryText = "",
    string ChordsText = "",
    PrezentTransitionKind TransitionKind = PrezentTransitionKind.Dissolve,
    bool HasTransitionOverride = false,
    uint TransitionDurationMs = 220)
{
    public int ResolvedMasterIndex => MasterIndex >= 0 ? MasterIndex : Index;
}

public sealed class ThemeConfigDto
{
    public string Id { get; set; } = "";
    public string Name { get; set; } = "Untitled Theme";
    public PrezentThemeLayoutStyle LayoutStyle { get; set; } = PrezentThemeLayoutStyle.Fullscreen;
    public PrezentTextAlign TextAlign { get; set; } = PrezentTextAlign.Center;
    public PrezentVerticalAlign VerticalAlign { get; set; } = PrezentVerticalAlign.Middle;
    public int FontWeight { get; set; } = 700;
    public float FontSizeRatio { get; set; } = 0.062f;
    public float LineSpacingRatio { get; set; } = 1.28f;
    public float BoxX { get; set; } = 0.09f;
    public float BoxY { get; set; } = 0.12f;
    public float BoxW { get; set; } = 0.82f;
    public float BoxH { get; set; } = 0.76f;
    public float OutlineWidth { get; set; } = 0.0f;
    public float ShadowOffsetX { get; set; } = 3.0f;
    public float ShadowOffsetY { get; set; } = 4.0f;
    public bool TransparentBg { get; set; } = false;
    public bool DrawShadow { get; set; } = true;
    public bool Uppercase { get; set; } = false;
    public string FontFamily { get; set; } = "System Sans";
    public string TextColor { get; set; } = "#F8FAFC";
    public string OutlineColor { get; set; } = "#000000";
    public string ShadowColor { get; set; } = "#000000B8";
    public string ScrimColor { get; set; } = "#00000000";
    public string BackgroundColor { get; set; } = "#0B0D12";
    public string BackgroundMediaPath { get; set; } = "";
    public float SecondaryFontSizeRatio { get; set; } = 0.044f;
    public string SecondaryTextColor { get; set; } = "#67E8F9";

    public bool IsSystemTheme =>
        Id is "theme_fullscreen" or "theme_lower_third" or "theme_scripture";

    public ThemeConfigDto Clone() => (ThemeConfigDto)MemberwiseClone();
}

public sealed record CopyrightConfigDto(
    PrezentCopyrightDisplayMode Mode,
    float FontSizeRatio,
    bool ShowTitle,
    bool ShowAuthor,
    bool ShowCopyright,
    bool ShowCcli,
    string CcliLicenseNumber);

public sealed record SongArrangementDto(
    string Id,
    string ItemId,
    string Name,
    IReadOnlyList<string> Groups,
    bool IsDefault,
    int EffectiveSlideCount);

public sealed record MasterSectionGroupDto(string Label, string ColorHex, int SlideCount);
public sealed record ScriptureHitDto(string BibleAbbrev, string Reference, string Text);

public sealed record ScriptureSuggestionDto(
    PrezentScriptureSuggestionKind Kind,
    int BookNum,
    int Chapter,
    int VerseStart,
    int VerseEnd,
    int ChapterCount,
    int Score,
    bool CachedInActive,
    string BibleAbbrev,
    string Completion,
    string DisplayRef,
    string MatchHint,
    string Snippet)
{
    public override string ToString()
    {
        if (Kind == PrezentScriptureSuggestionKind.Book)
        {
            return string.IsNullOrEmpty(MatchHint) ? DisplayRef : $"{DisplayRef}  ({MatchHint})";
        }
        var preview = Snippet.Length > 72 ? Snippet[..72] + "…" : Snippet;
        return $"{DisplayRef} [{BibleAbbrev}] — {preview}";
    }
}
public sealed record BibleTranslationDto(
    string Abbreviation,
    string Name,
    string Provider,
    string DefaultApiBibleId,
    string CopyrightNotice,
    bool IsPublicDomain,
    bool RequiresApiKey,
    int CachedVerseCount)
{
    public string DisplayLabel => CachedVerseCount > 0
        ? $"{Abbreviation} ({CachedVerseCount})"
        : Provider switch
        {
            "esv" => $"{Abbreviation} · ESV API",
            "nlt" => $"{Abbreviation} · Tyndale",
            "api_bible" => $"{Abbreviation} · API.Bible",
            _ => IsPublicDomain ? $"{Abbreviation} (PD)" : Abbreviation
        };
}
public sealed record MacroDto(string Id, string Name, string ColorHex, int ActionCount);
/// <summary>A camera or microphone the automatic A/V sync measurement can use.</summary>
public sealed record CaptureDeviceDto(string UniqueId, string Name, bool IsVideo);
public sealed record AudioBusDto(string Id, string Name, int ChannelStart, int ChannelCount, float GainDb, bool Muted);
public sealed record AudioTrackDto(string Id, string Title, string FilePath, string BusId, bool LoopEnabled, bool IsPlaying);
public sealed record CcliUsageDto(string SongTitle, string Author, string CcliNumber, string ServiceDate, int DisplayCount);
public sealed record WebLyricsDraftDto(
    bool Ok,
    bool BlockedByCaptcha,
    string Title,
    string Author,
    string CcliNumber,
    string Copyright,
    string SourceHost,
    string ExtractionMethod,
    string Message,
    string Lyrics);
public sealed record GpuAdapterDto(
    int AdapterIndex,
    uint VendorId,
    ulong DedicatedVramMb,
    ulong SharedMemoryMb,
    bool IsHardwareAccelerated,
    bool IsUnifiedMemory,
    bool IsHighPerformance,
    bool SupportsHwVideoDecode,
    bool SupportsHwVideoEncode,
    bool SupportsBcHapTextures,
    bool SupportsNv12ZeroCopy,
    bool IsActive,
    string Name,
    string Vendor,
    string Backend,
    string GpuFamily);

/// <summary>The library at <see cref="DbPath"/> could not be opened (corrupt, read-only, newer than the app, or in use by another running copy).</summary>
public sealed class EngineCreateException(string dbPath, string reason, PrezentCreateError code)
    : InvalidOperationException($"Could not open the Prezent library at '{dbPath}': {reason}")
{
    public string DbPath { get; } = dbPath;
    public string Reason { get; } = reason;
    /// <summary>What kind of failure it was: decides which ways forward are safe to offer.</summary>
    public PrezentCreateError Code { get; } = code;
}

/// <summary>A loaded plugin as the core reports it. A plugin whose handler failed is disabled but stays listed.</summary>
public sealed record PluginDto(string Id, string Name, string Version, string Author, uint EventsReceived, uint Failures, bool Disabled)
{
    public string StatusText => Disabled
        ? $"disabled after an error ({Failures} failure{(Failures == 1 ? "" : "s")})"
        : $"running ({EventsReceived} event{(EventsReceived == 1 ? "" : "s")} received)";
}

/// <summary>An attached display. <see cref="Index"/> is what OpenAudienceOutput takes; it changes when displays are plugged in or out.</summary>
public sealed record DisplayDto(int Index, uint DisplayId, string Name, int Width, int Height, bool IsPrimary)
{
    public string Label => $"{Name} — {Width}x{Height}{(IsPrimary ? " (primary)" : "")}";
}

/// <summary>A configured Prezent logical screen (Main Sanctuary, Livestream, Lobby, Stage) from prezent_list_screens.</summary>
public sealed record ScreenSummaryDto(string Id, string Name, string Role, int DisplayIndex, uint Width, uint Height);

/// <summary>
/// The display an operator chose for the audience output, remembered by name and resolution because a
/// display's index changes when cables move. IsPrimary: it was the operator's own display when chosen.
/// </summary>
public sealed record AudienceDisplayChoice(string Name, int Width, int Height, bool IsPrimary)
{
    /// <summary>
    /// The chosen display among those attached now, or null when it is not there. A display that is now the
    /// primary one only matches when the primary is what was chosen: the output must never end up covering
    /// the operator's own screen by itself.
    /// </summary>
    public DisplayDto? FindIn(IReadOnlyList<DisplayDto> displays)
    {
        foreach (var d in displays)
        {
            if (d.Name == Name && d.Width == Width && d.Height == Height && (!d.IsPrimary || IsPrimary)) return d;
        }
        return null;
    }
}

public sealed record BackupSummaryDto(
    bool Ok,
    bool IncludesMedia,
    int ItemsCount,
    int SchedulesCount,
    int ScreensCount,
    int ThemesCount,
    int MacrosCount,
    int MediaFilesCount,
    ulong TotalBytes,
    string CreatedAt,
    string Message)
{
    public string FormattedSize => EngineViewModel.FormatByteSize(TotalBytes);
}

public sealed record BackupRestoreOutcome(BackupSummaryDto Summary, string UiPreferencesJson);

public sealed record ScheduleFileResultDto(
    bool Ok,
    bool ReplacedExisting,
    int ItemsCount,
    int SlidesCount,
    int MediaFilesCount,
    string ScheduleName,
    string Message);

// Phase B (ABI v14): True Multi-Output Screens (Physical HDMI + Stage HDMI + NDI Alpha) & Foreground Media Transport
public sealed record ActiveScreenOutputDto(
    string ScreenId,
    string Role,
    int DisplayIndex,
    uint DisplayId,
    int Width,
    int Height,
    bool IsOpen,
    bool DisplayConnected,
    bool IsOnPrimary,
    string DisplayName);

public sealed record LogicalOutputDefinitionDto(
    string Id,
    string Name,
    string Role,
    string Subtitle);

public sealed record MediaTransportDto(
    bool HasMedia,
    bool IsVideo,
    bool IsPlaying,
    bool IsForeground,
    bool IsLooping,
    bool IsMuted,
    PrezentMediaEndAction EndAction,
    double PositionSec,
    double DurationSec,
    double TrimInSec,
    double TrimOutSec,
    float Volume,
    string MediaPath)
{
    public static readonly MediaTransportDto Empty = new(
        HasMedia: false,
        IsVideo: false,
        IsPlaying: false,
        IsForeground: false,
        IsLooping: true,
        IsMuted: true,
        EndAction: PrezentMediaEndAction.Hold,
        PositionSec: 0.0,
        DurationSec: 0.0,
        TrimInSec: 0.0,
        TrimOutSec: 0.0,
        Volume: 1.0f,
        MediaPath: "");
}

public sealed record WorshipPadDto(
    bool Active,
    string KeyName,
    float Volume,
    int CrossfadeMs,
    string BusId)
{
    public static readonly IReadOnlyList<string> AllKeys =
        ["C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"];

    public static readonly WorshipPadDto Inactive = new(false, "G", 0.55f, 2000, "bus_foh");
}

public sealed record PcoPkceDto(string Verifier, string Challenge, string State);
public sealed record PcoServiceTypeDto(string Id, string Name);
public sealed record PcoPlanSummaryDto(string Id, string ServiceTypeId, string Title, string Dates, string SortDate);

public sealed record ServiceIntervalDto(
    string Id,
    string Name,
    int Weekday,
    int Hour24,
    int Minute,
    bool Enabled,
    string ActionKind,
    string TargetId)
{
    public string FormattedTime => $"{Hour24:D2}:{Minute:D2}";
    public string WeekdayLabel => Weekday switch
    {
        0 => "Sunday",
        1 => "Monday",
        2 => "Tuesday",
        3 => "Wednesday",
        4 => "Thursday",
        5 => "Friday",
        6 => "Saturday",
        _ => "Every Day"
    };
}

public sealed record WatchFolderDto(
    string Id,
    string FolderPath,
    string Label,
    string DefaultTag,
    bool Enabled,
    int ItemCount);

public sealed record MediaAssetDto(
    string Id,
    string FilePath,
    string FolderId,
    string Title,
    string MediaKind,
    string Tag,
    long FileSizeBytes,
    long MtimeSec);

public sealed class StageWidgetRectDto
{
    public string WidgetId { get; set; } = "";
    public bool Visible { get; set; } = true;
    public float X { get; set; }
    public float Y { get; set; }
    public float W { get; set; } = 0.4f;
    public float H { get; set; } = 0.2f;
    public float FontScale { get; set; } = 1.0f;
    public string ColorHex { get; set; } = "#F8FAFC";

    public string DisplayTitle => WidgetId switch
    {
        "current_slide" => "Current Slide",
        "next_slide" => "Next Slide",
        "clock" => "Wall Clock",
        "timer" => "Countdown Timer",
        "notes" => "Speaker / Band Notes",
        "stage_message" => "Stage Alert Banner",
        "progress_bar" => "Slide Progress Bar",
        _ => WidgetId
    };

    public StageWidgetRectDto Clone() => (StageWidgetRectDto)MemberwiseClone();
}

public sealed class StageLayoutConfigDto
{
    public string Id { get; set; } = "stage_default";
    public string Name { get; set; } = "Default Stage Layout";
    public bool IsActive { get; set; } = true;
    public List<StageWidgetRectDto> Widgets { get; set; } = [];

    public StageLayoutConfigDto Clone() => new()
    {
        Id = Id,
        Name = Name,
        IsActive = IsActive,
        Widgets = Widgets.Select(w => w.Clone()).ToList()
    };
}

public sealed record SyncConfigDto(
    PrezentSyncRole Role,
    bool MirrorLiveCues,
    bool SyncLibraryDeltas,
    string LeaderUrl,
    string AccessToken,
    string LastStatus)
{
    public static readonly SyncConfigDto Default = new(PrezentSyncRole.Off, true, true, "", "", "Idle");
}

public sealed record SyncDeltaResultDto(
    bool Ok,
    int ItemsMerged,
    int ScheduleItemsSynced,
    string Message);

public sealed record PreflightCheckDto(
    string Id,
    string Category,
    string Title,
    string Detail,
    PrezentPreflightStatus Status,
    string ActionHint);

public sealed class EngineViewModel : INotifyPropertyChanged, IDisposable
{
    /// <summary>The C ABI this assembly's struct layouts and signatures were written against.</summary>
    public const uint ExpectedAbiVersion = 16;

    public static readonly IReadOnlyList<LogicalOutputDefinitionDto> LogicalOutputDefinitions =
    [
        new("screen_main", "Main Sanctuary", "audience", "Full Lyrics & Media"),
        new("screen_stage", "Native Stage Display", "stage", "HDMI Confidence Monitor"),
        new("screen_livestream", "Livestream Lower-Third", "livestream", "Transparent / Keyed"),
        new("screen_lobby", "Lobby Announcements", "lobby", "Announcements & Signage")
    ];

    // What the renderer on this machine really implements (prezent_render_get_capabilities). Anything
    // it lacks is refused here, visibly, instead of setting core state that nothing acts on. Until a
    // renderer has been asked, nothing is refused: an engine without one only keeps the state.
    private PrezentRenderCaps _renderCaps = (PrezentRenderCaps)uint.MaxValue;
    public bool IsAudioPlaybackSupported => (_renderCaps & PrezentRenderCaps.AudioPlayback) != 0;
    public bool IsProgramRecordingSupported => (_renderCaps & PrezentRenderCaps.ProgramRecording) != 0;
    public bool IsRtmpStreamSupported => (_renderCaps & PrezentRenderCaps.RtmpStream) != 0;
    public bool IsLiveCameraSupported => (_renderCaps & PrezentRenderCaps.LiveCamera) != 0;
    public const string AudioUnsupportedNotice = "Audio track playback is unavailable because the OS audio / Media Foundation engine could not initialize.";
    public const string RecordingUnsupportedNotice = "Program recording is unavailable because the OS video encoder (Media Foundation / AVAssetWriter) could not initialize.";
    public const string RtmpUnsupportedNotice = "RTMP streaming is not supported yet.";
    public const string CameraUnsupportedNotice = "The live camera cannot be used on this computer: Windows video support (Media Foundation) is missing or could not start.";

    private const int MaxWebLyricsBodyBytes = 2 * 1024 * 1024;
    private const int MaxHttpRedirects = 5;
    private static readonly HttpClient SharedHttp = new(new HttpClientHandler { AllowAutoRedirect = false })
    {
        Timeout = TimeSpan.FromSeconds(15)
    };
    private nint _core;
    private nint _renderer;
    private bool _disposed;

    public event PropertyChangedEventHandler? PropertyChanged;

    public ObservableCollection<ScheduleItemDto> ScheduleItems { get; } = new();
    public ObservableCollection<LibraryItemDto> LibraryItems { get; } = new();
    public ObservableCollection<SlideDto> SelectedSlides { get; } = new();
    public ObservableCollection<SlideDto> LiveSlides { get; } = new();
    public ObservableCollection<MacroDto> Macros { get; } = new();
    public ObservableCollection<AudioBusDto> AudioBuses { get; } = new();
    public ObservableCollection<AudioTrackDto> AudioTracks { get; } = new();
    public ObservableCollection<CcliUsageDto> CcliUsage { get; } = new();
    public ObservableCollection<BibleTranslationDto> BibleTranslations { get; } = new();
    public ObservableCollection<GpuAdapterDto> GpuAdapters { get; } = new();

    private GpuAdapterDto? _activeGpu;
    public GpuAdapterDto? ActiveGpu
    {
        get => _activeGpu;
        private set { if (_activeGpu != value) { _activeGpu = value; OnPropertyChanged(); } }
    }

    private string _selectedBibleTranslation = "BSB";
    public string SelectedBibleTranslation
    {
        get => _selectedBibleTranslation;
        set { if (_selectedBibleTranslation != value) { _selectedBibleTranslation = value; OnPropertyChanged(); } }
    }

    private string _currentScheduleFilePath = "";
    public string CurrentScheduleFilePath
    {
        get => _currentScheduleFilePath;
        set { if (_currentScheduleFilePath != value) { _currentScheduleFilePath = value; OnPropertyChanged(); } }
    }

    private string _currentScheduleDisplayName = "Current Service";
    public string CurrentScheduleDisplayName
    {
        get => _currentScheduleDisplayName;
        set { if (_currentScheduleDisplayName != value) { _currentScheduleDisplayName = value; OnPropertyChanged(); } }
    }

    private string _lastBackupSummary = "";
    public string LastBackupSummary
    {
        get => _lastBackupSummary;
        private set { if (_lastBackupSummary != value) { _lastBackupSummary = value; OnPropertyChanged(); } }
    }

    private string _lastBackupPath = "";
    public string LastBackupPath
    {
        get => _lastBackupPath;
        private set { if (_lastBackupPath != value) { _lastBackupPath = value; OnPropertyChanged(); } }
    }

    private PrezentWorkspaceMode _workspaceMode = PrezentWorkspaceMode.Studio;
    private PrezentAppearanceMode _appearanceMode = PrezentAppearanceMode.Dark;
    private PrezentAppearanceMode _previousNonLowLightMode = PrezentAppearanceMode.Dark;
    private double _lowLightDimLevel = 0.45;
    private bool _lowLightWarmFilter = true;
    public PrezentWorkspaceMode WorkspaceMode
    {
        get => _workspaceMode;
        private set { if (_workspaceMode != value) { _workspaceMode = value; OnPropertyChanged(); } }
    }

    public PrezentAppearanceMode AppearanceMode
    {
        get => _appearanceMode;
        private set { if (_appearanceMode != value) { _appearanceMode = value; OnPropertyChanged(); } }
    }

    public double LowLightDimLevel
    {
        get => _lowLightDimLevel;
        set
        {
            double clamped = Math.Clamp(value, 0.15, 0.78);
            if (Math.Abs(_lowLightDimLevel - clamped) > 0.0001)
            {
                _lowLightDimLevel = clamped;
                OnPropertyChanged();
            }
        }
    }

    public bool LowLightWarmFilter
    {
        get => _lowLightWarmFilter;
        set
        {
            if (_lowLightWarmFilter != value)
            {
                _lowLightWarmFilter = value;
                OnPropertyChanged();
            }
        }
    }

    public void SetAppearanceMode(PrezentAppearanceMode mode)
    {
        if (mode != PrezentAppearanceMode.LowLight)
        {
            _previousNonLowLightMode = mode;
        }
        else if (_appearanceMode != PrezentAppearanceMode.LowLight)
        {
            _previousNonLowLightMode = _appearanceMode;
        }
        AppearanceMode = mode;
    }

    public void ToggleLowLightMode()
    {
        if (_appearanceMode == PrezentAppearanceMode.LowLight)
        {
            SetAppearanceMode(_previousNonLowLightMode);
        }
        else
        {
            SetAppearanceMode(PrezentAppearanceMode.LowLight);
        }
    }

    public void AdjustLowLightDim(double delta)
    {
        if (_appearanceMode != PrezentAppearanceMode.LowLight)
        {
            SetAppearanceMode(PrezentAppearanceMode.LowLight);
        }
        LowLightDimLevel = _lowLightDimLevel + delta;
    }

    private string _selectedItemId = string.Empty;
    public string SelectedItemId
    {
        get => _selectedItemId;
        private set { if (_selectedItemId != value) { _selectedItemId = value; OnPropertyChanged(); } }
    }

    private string _liveItemId = string.Empty;
    public string LiveItemId
    {
        get => _liveItemId;
        private set { if (_liveItemId != value) { _liveItemId = value; OnPropertyChanged(); } }
    }

    private int _liveSlideIndex = -1;
    public int LiveSlideIndex
    {
        get => _liveSlideIndex;
        private set { if (_liveSlideIndex != value) { _liveSlideIndex = value; OnPropertyChanged(); } }
    }

    private string _liveSlideText = string.Empty;
    public string LiveSlideText
    {
        get => _liveSlideText;
        private set { if (_liveSlideText != value) { _liveSlideText = value; OnPropertyChanged(); } }
    }

    private string _liveReference = string.Empty;
    public string LiveReference
    {
        get => _liveReference;
        private set { if (_liveReference != value) { _liveReference = value; OnPropertyChanged(); } }
    }

    private string _activeMediaPath = string.Empty;
    public string ActiveMediaPath
    {
        get => _activeMediaPath;
        private set { if (_activeMediaPath != value) { _activeMediaPath = value; OnPropertyChanged(); } }
    }

    private string _previewSlideText = string.Empty;
    public string PreviewSlideText
    {
        get => _previewSlideText;
        private set { if (_previewSlideText != value) { _previewSlideText = value; OnPropertyChanged(); } }
    }

    // Native Windows Display & System Sleep Prevention (ON by default — toggleable in Onboarding & Settings)
    private const uint EsContinuous = 0x80000000;
    private const uint EsSystemRequired = 0x00000001;
    private const uint EsDisplayRequired = 0x00000002;

    [DllImport("kernel32.dll")]
    private static extern uint SetThreadExecutionState(uint esFlags);

    private bool _preventSleepWhileOpen = true;
    public bool PreventSleepWhileOpen
    {
        get => _preventSleepWhileOpen;
        set => SetPreventSleepWhileOpen(value);
    }

    private bool _isSleepAssertionActive;
    public bool IsSleepAssertionActive
    {
        get => _isSleepAssertionActive;
        private set { if (_isSleepAssertionActive != value) { _isSleepAssertionActive = value; OnPropertyChanged(); } }
    }

    public void SetPreventSleepWhileOpen(bool enabled)
    {
        bool changed = (_preventSleepWhileOpen != enabled);
        _preventSleepWhileOpen = enabled;
        ApplySleepPrevention();
        if (changed) OnPropertyChanged(nameof(PreventSleepWhileOpen));
    }

    private void ApplySleepPrevention()
    {
        if (OperatingSystem.IsWindows())
        {
            uint flags = _preventSleepWhileOpen
                ? (EsContinuous | EsSystemRequired | EsDisplayRequired)
                : EsContinuous;
            uint prev = SetThreadExecutionState(flags);
            IsSleepAssertionActive = _preventSleepWhileOpen && prev != 0;
        }
        else
        {
            IsSleepAssertionActive = _preventSleepWhileOpen;
        }
    }

    // Comes from the renderer's output status (RefreshStatus), never from what a button press hoped for.
    private bool _isAudienceOutputOpen;
    public bool IsAudienceOutputOpen
    {
        get => _isAudienceOutputOpen;
        private set { if (_isAudienceOutputOpen != value) { _isAudienceOutputOpen = value; OnPropertyChanged(); } }
    }

    /// <summary>The <see cref="DisplayDto.DisplayId"/> of the display the open audience output is on (0 when it is closed).</summary>
    public uint AudienceOutputDisplayId { get; private set; }

    /// <summary>True when the open audience output's physical display is currently connected.</summary>
    public bool AudienceOutputDisplayConnected { get; private set; }

    private bool _isMaskEnabled;
    public bool IsMaskEnabled
    {
        get => _isMaskEnabled;
        private set { if (_isMaskEnabled != value) { _isMaskEnabled = value; OnPropertyChanged(); } }
    }

    // Blackout / logo as the core has them: MIDI, macros and the web remote change them too.
    private bool _isBlackout;
    public bool IsBlackout
    {
        get => _isBlackout;
        private set { if (_isBlackout != value) { _isBlackout = value; OnPropertyChanged(); } }
    }

    private bool _isLogoActive;
    public bool IsLogoActive
    {
        get => _isLogoActive;
        private set { if (_isLogoActive != value) { _isLogoActive = value; OnPropertyChanged(); } }
    }

    // Phase B (ABI v14): Simultaneous Multi-Output & Foreground Media Transport state
    public ObservableCollection<ActiveScreenOutputDto> ActiveScreenOutputs { get; } = new();
    private readonly Dictionary<string, int> _screenDisplayAssignments = new();
    public IReadOnlyDictionary<string, int> ScreenDisplayAssignments => _screenDisplayAssignments;

    private string _ndiSourceScreenId = "screen_livestream";
    public string NdiSourceScreenId
    {
        get => _ndiSourceScreenId;
        private set { if (_ndiSourceScreenId != value) { _ndiSourceScreenId = value; OnPropertyChanged(); } }
    }

    private MediaTransportDto _mediaTransport = MediaTransportDto.Empty;
    public MediaTransportDto MediaTransport
    {
        get => _mediaTransport;
        private set { if (_mediaTransport != value) { _mediaTransport = value; OnPropertyChanged(); } }
    }

    private int _liveAutoAdvanceSeconds;
    public int LiveAutoAdvanceSeconds
    {
        get => _liveAutoAdvanceSeconds;
        private set { if (_liveAutoAdvanceSeconds != value) { _liveAutoAdvanceSeconds = value; OnPropertyChanged(); } }
    }

    /// <summary>Ongoing problems the operator must know about (library not saving, projector unplugged, GPU reset). Empty when all is well.</summary>
    private string _statusWarning = string.Empty;
    public string StatusWarning
    {
        get => _statusWarning;
        private set { if (_statusWarning != value) { _statusWarning = value; OnPropertyChanged(); } }
    }

    /// <summary>The most recent one-off message for the operator (an action that could not be carried out).</summary>
    private string _notice = string.Empty;
    public string Notice
    {
        get => _notice;
        private set { _notice = value; OnPropertyChanged(); }
    }

    private bool _gpuPresentFailing;
    private bool _presenting;
    private ulong _lastPresentedRevision = ulong.MaxValue;
    private int _watchTick;
    private uint _rendererNoticeSerial;

    // Imports and exports that can take minutes run on the thread pool (RunNativeAsync). True while one does.
    private int _backgroundCalls;
    private Task _backgroundWork = Task.CompletedTask;
    private bool _isBusy;
    public bool IsBusy
    {
        get => _isBusy;
        private set { if (_isBusy != value) { _isBusy = value; OnPropertyChanged(); } }
    }

    public uint TransitionDurationMs
    {
        get => _core != 0 ? PrezentNative.GetTransitionDurationMs(_core) : 0;
        set
        {
            if (_core != 0)
            {
                PrezentNative.SetTransitionDurationMs(_core, value);
                OnPropertyChanged();
            }
        }
    }

    public bool HasDeterministicTextEngine => PrezentNative.HasDeterministicTextEngine(_core);

    /// <summary>True when this launch created the library (first run, or the old library was removed).</summary>
    public bool IsNewLibrary { get; }

    public EngineViewModel(string dbPath, bool enableGpuRenderer = false, bool deferSecondaryRefresh = false)
    {
        // A native library from another build has different struct layouts and signatures: carrying on
        // would corrupt memory, so refuse before the first real call.
        var abi = PrezentNative.AbiVersion();
        if (abi != ExpectedAbiVersion)
            throw new InvalidOperationException(
                $"prezent_core is ABI v{abi} but this app was built for ABI v{ExpectedAbiVersion}. " +
                "The app and its native libraries are from different versions; reinstall Prezent.");

        _core = PrezentNative.EngineCreate(dbPath);
        if (_core == 0)
        {
            // Both are thread-local in the core: read here, on the thread that made the failed call.
            var code = PrezentNative.GetLastCreateErrorCode();
            throw new EngineCreateException(dbPath, PrezentNative.GetLastCreateErrorMessage(), code);
        }

        if (dbPath == ":memory:")
        {
            // An in-memory library: the built-in sample service, so there is something to show.
            PrezentNative.SeedDemoData(_core);
        }
        else if (PrezentNative.SeedNewLibrary(_core, out int hymnsAdded) == PrezentStatus.Ok)
        {
            // A library opened for the first time: starter content, an empty schedule and the
            // public-domain hymnal. A no-op on every later launch.
            IsNewLibrary = hymnsAdded > 0;
        }
        ApplySleepPrevention();
        if (enableGpuRenderer)
        {
            InitializeGpuRenderer();
        }
        if (deferSecondaryRefresh)
        {
            RefreshCriticalPath();
        }
        else
        {
            RefreshAll();
        }
    }

    public void InitializeGpuRenderer()
    {
        if (_renderer != 0 || _core == 0) return;
        _renderer = PrezentNative.RenderCreate(_core);
        if (_renderer == 0) Notice = "The graphics engine could not start, so there is no audience output. Check the graphics driver and restart Prezent.";
        // No renderer: nothing can play, record or capture.
        _renderCaps = _renderer != 0 ? PrezentNative.RenderGetCapabilities(_renderer) : PrezentRenderCaps.None;
        RefreshGpuAdapters();
        LoadScreenDisplayAssignments();
        RefreshStatus();
    }

    /// <summary>
    /// Call about 30 times a second on the UI thread. Slides also change from MIDI, the web remote, macros and
    /// timers; this notices (the core's state revision moved), refreshes the bound state and presents a frame.
    /// </summary>
    public void WatchCoreState()
    {
        if (_core == 0) return;
        if (PrezentNative.GetStateRevision(_core) != _lastPresentedRevision)
        {
            SyncSnapshot();
            PresentGpuFrame();
        }
        if (++_watchTick % 10 == 0) RefreshStatus();
    }

    /// <summary>Re-reads persistence and output health from the native side and updates the status properties.</summary>
    public void RefreshStatus()
    {
        if (_core == 0) return;
        var warnings = new List<string>();

        if (PrezentNative.GetPersistenceStatus(_core, out var ps) == PrezentStatus.Ok)
        {
            if (ps.IsInMemory != 0)
                warnings.Add("Temporary session: nothing you change is being saved.");
            else if (ps.IsReadOnly != 0)
                warnings.Add("The library is read-only: changes are not being saved.");
            else if (ps.IsDegraded != 0)
                warnings.Add($"Saving is failing ({ps.FailedWriteCount} change(s) not written): {ps.GetLastError()}");
        }

        if (_renderer != 0 && PrezentNative.RenderGetOutputStatus(_renderer, out var os) == PrezentStatus.Ok)
        {
            IsAudienceOutputOpen = os.IsOpen != 0;
            AudienceOutputDisplayId = os.IsOpen != 0 ? os.DisplayId : 0;
            AudienceOutputDisplayConnected = os.IsOpen != 0 && os.DisplayConnected != 0;
            var display = os.GetDisplayName();
            var named = display.Length != 0 ? $" ({display})" : "";
            if (os.IsOpen != 0 && os.DisplayConnected == 0)
                warnings.Add($"The audience display{named} is disconnected. Output resumes when it is plugged back in.");
            else if (os.IsOpen != 0 && os.IsOnPrimary != 0)
                warnings.Add($"The audience output is showing on this computer's main display{named}.");
        }
        else
        {
            IsAudienceOutputOpen = false;
            AudienceOutputDisplayId = 0;
            AudienceOutputDisplayConnected = false;
        }

        if (_gpuPresentFailing)
            warnings.Add("The graphics device stopped responding. Prezent is restoring the output.");

        // Requests that arrive from a macro, MIDI or the web remote bypass the checks in this class.
        if ((!IsProgramRecordingSupported || !IsRtmpStreamSupported)
            && PrezentNative.GetProductionStatus(_core, out var prod) == PrezentStatus.Ok)
        {
            if (prod.IsRecording != 0 && !IsProgramRecordingSupported)
            {
                PrezentNative.StopProgramRecording(_core);
                Notice = RecordingUnsupportedNotice;
            }
            if (prod.IsStreamingRtmp != 0 && !IsRtmpStreamSupported)
            {
                PrezentNative.SetRtmpStream(_core, false, "", 0);
                Notice = RtmpUnsupportedNotice;
            }
        }
        if (!IsAudioPlaybackSupported && PrezentNative.GetBroadcastStatus(_core, out var bs) == PrezentStatus.Ok
            && bs.GetActiveAudioTrackPath().Length != 0)
        {
            PrezentNative.StopAudio(_core);
            Notice = AudioUnsupportedNotice;
        }

        StatusWarning = string.Join("\n", warnings);
        PollRendererNotices();
        RefreshActiveScreenOutputs();
        RefreshMediaTransportState();
    }

    // Problems the renderer ran into on its own (a video that will not open, the camera lost, the GPU
    // reset): each new one becomes a Notice.
    private unsafe void PollRendererNotices()
    {
        if (_renderer == 0) return;
        var buf = stackalloc byte[512];
        // A burst (device lost, then restored) arrives as several notices; the cap keeps one poll short.
        for (int i = 0; i < 8; ++i)
        {
            var serial = PrezentNative.RenderGetLastNotice(_renderer, buf, 512);
            if (serial == _rendererNoticeSerial) break;
            _rendererNoticeSerial = serial;
            var text = Marshal.PtrToStringUTF8((nint)buf) ?? "";
            if (text.Length != 0) Notice = text;
        }
    }

    /// <summary>The file the current or most recent program recording is really written to ("" if none).</summary>
    public unsafe string GetRecordingPath()
    {
        if (_renderer == 0) return "";
        var buf = stackalloc byte[1024];
        return PrezentNative.RenderGetRecordingPath(_renderer, buf, 1024) == PrezentStatus.Ok
            ? Marshal.PtrToStringUTF8((nint)buf) ?? ""
            : "";
    }

    public bool NeedsContinuousGpuPresent =>
        _renderer != 0 && PrezentNative.RenderNeedsContinuousPresent(_renderer);

    public void CompleteDeferredRefresh()
    {
        SearchLibrary("");
        RefreshBibleTranslations();
        RefreshPhase3();
        RefreshThemesAndFonts();
        LoadScreenDisplayAssignments();
    }

    private void RefreshCriticalPath()
    {
        WorkspaceMode = PrezentNative.GetWorkspaceMode(_core);
        RefreshSchedule();
        SyncSnapshot();
        if (string.IsNullOrEmpty(SelectedItemId) && ScheduleItems.Count > 0)
        {
            SelectScheduleItem(ScheduleItems[0].ItemId);
        }
    }

    public void SetWorkspaceMode(PrezentWorkspaceMode mode)
    {
        if (PrezentNative.SetWorkspaceMode(_core, mode) == PrezentStatus.Ok)
        {
            WorkspaceMode = mode;
        }
    }

    public void SelectScheduleItem(string itemId)
    {
        SelectedItemId = itemId;
        ReloadSlides(itemId, SelectedSlides);
        RefreshArrangementsForSelectedItem();
        if (WorkspaceMode == PrezentWorkspaceMode.Classic && SelectedSlides.Count > 0)
        {
            PrezentNative.SelectPreview(_core, itemId, 0);
            SyncSnapshot();
        }
    }

    public bool AddItemToSchedule(string itemId, int insertIndex = -1)
    {
        if (PrezentNative.AddItemToSchedule(_core, itemId, insertIndex) != PrezentStatus.Ok) return false;
        RefreshSchedule();
        return true;
    }

    public bool ReorderScheduleItem(int fromIndex, int toIndex)
    {
        if (PrezentNative.ReorderScheduleItem(_core, fromIndex, toIndex) != PrezentStatus.Ok) return false;
        RefreshSchedule();
        return true;
    }

    public bool RemoveScheduleItem(int index)
    {
        if (PrezentNative.RemoveScheduleItem(_core, index) != PrezentStatus.Ok) return false;
        RefreshSchedule();
        return true;
    }

    /// <summary>
    /// Computes the exact destination index when moving an item from <paramref name="fromIndex"/>
    /// to a visual insertion gap <paramref name="insertionSlot"/> in [0..count], eliminating
    /// off-by-one jumps and no-op self-drops.
    /// </summary>
    public static int? ComputeReorderTargetIndex(int fromIndex, int insertionSlot, int count)
    {
        if (count <= 1 || fromIndex < 0 || fromIndex >= count) return null;
        int clampedSlot = Math.Clamp(insertionSlot, 0, count);
        if (clampedSlot == fromIndex || clampedSlot == fromIndex + 1) return null;
        return clampedSlot > fromIndex ? clampedSlot - 1 : clampedSlot;
    }

    /// <summary>
    /// Parses and applies an internal Prezent drag payload onto the active schedule at <paramref name="insertIndex"/>.
    /// </summary>
    public bool HandleScheduleDropText(string payload, int insertIndex = -1)
    {
        if (string.IsNullOrWhiteSpace(payload)) return false;

        if (payload.StartsWith("prezent-schedule:", StringComparison.Ordinal))
        {
            var body = payload["prezent-schedule:".Length..];
            var parts = body.Split('|', 2);
            if (parts.Length >= 1 && int.TryParse(parts[0], out int fromIndex))
            {
                int slot = insertIndex < 0 ? ScheduleItems.Count : insertIndex;
                var target = ComputeReorderTargetIndex(fromIndex, slot, ScheduleItems.Count);
                return target.HasValue && ReorderScheduleItem(fromIndex, target.Value);
            }
            return false;
        }

        if (payload.StartsWith("prezent-scripture:", StringComparison.Ordinal))
        {
            var parts = payload["prezent-scripture:".Length..].Split('|', 2);
            if (parts.Length == 2)
            {
                var id = AddScriptureToSchedule(parts[0], parts[1], insertIndex);
                return !string.IsNullOrEmpty(id);
            }
            return false;
        }

        if (payload.StartsWith("prezent-item:", StringComparison.Ordinal))
        {
            var itemId = payload["prezent-item:".Length..].Trim();
            if (!string.IsNullOrEmpty(itemId) && AddItemToSchedule(itemId, insertIndex))
            {
                SelectScheduleItem(itemId);
                return true;
            }
            return false;
        }

        if (payload.StartsWith("prezent-media:", StringComparison.Ordinal))
        {
            var path = payload["prezent-media:".Length..].Trim();
            if (!string.IsNullOrEmpty(path))
            {
                SetActiveMediaBackground(path);
                return true;
            }
            return false;
        }

        return false;
    }

    /// <summary>
    /// Routes a dropped local file from Windows File Explorer to the matching Prezent subsystem
    /// (live Direct3D 11 background, Audio Bin bus, .pztpkg service bundle, offline Bible, or song/presentation import).
    /// Returns the handled category ("media", "audio", "bundle", "bible", "item") or null if unsupported/failed.
    /// </summary>
    public string? HandleDroppedFile(string filePath, bool preferAudioBus = false, int insertScheduleAt = -1)
    {
        if (string.IsNullOrWhiteSpace(filePath)) return null;
        var ext = Path.GetExtension(filePath).ToLowerInvariant();
        var title = Path.GetFileNameWithoutExtension(filePath);
        if (string.IsNullOrWhiteSpace(title)) title = "Imported Track";

        switch (ext)
        {
            case ".mp4" or ".mov" or ".mkv" or ".avi" or ".m4v" or ".webm" or ".mxf" or ".ts" or ".wmv" or ".hap"
                or ".png" or ".jpg" or ".jpeg" or ".webp" or ".bmp" or ".tif" or ".tiff" or ".gif" or ".heic" or ".heif" or ".dng":
                SetActiveMediaBackground(filePath);
                return "media";

            case ".mp3" or ".wav" or ".m4a" or ".aac" or ".flac" or ".ogg" or ".aiff" or ".aif":
                return AddAudioTrack(title, filePath, "bus_foh", loopEnabled: false) is not null ? "audio" : null;

            case ".pztpkg":
            {
                var res = ImportPztpkg(filePath, GetMediaStorageDir());
                return res.Ok != 0 ? "bundle" : null;
            }

            case ".pztsched":
            {
                var res = LoadScheduleFile(filePath, replaceExisting: false);
                return res.Ok ? "schedule" : null;
            }

            case ".pztbackup":
            {
                Notice = $"To restore configuration backup “{Path.GetFileName(filePath)}”, use File → Restore Configuration Backup… or Settings → Backups & Schedules.";
                return null;
            }

            case ".usfm" or ".osis" or ".zefania":
            {
                var res = ImportBible(filePath);
                return res.Ok != 0 ? "bible" : null;
            }

            case ".pro" or ".pro6" or ".pro7" or ".cho" or ".chopro" or ".chordpro"
                or ".usr" or ".txt" or ".xml" or ".sng" or ".pptx" or ".ews" or ".ewsx":
            {
                var res = ImportFormatFile(filePath);
                if (res.Ok != 0)
                {
                    var itemId = res.GetFirstItemId();
                    if (!string.IsNullOrEmpty(itemId))
                    {
                        AddItemToSchedule(itemId, insertScheduleAt);
                        SelectScheduleItem(itemId);
                    }
                    return "item";
                }
                return null;
            }

            default:
                if (preferAudioBus)
                {
                    return AddAudioTrack(title, filePath, "bus_foh", loopEnabled: false) is not null ? "audio" : null;
                }
                return null;
        }
    }

    /// <summary>
    /// HandleDroppedFile for drop handlers. A service bundle or a PowerPoint deck can be gigabytes, so
    /// those are imported on the thread pool, one at a time (IsBusy is set meanwhile and the window
    /// stays responsive); everything else is quick and handled at once.
    /// </summary>
    public async Task<string?> HandleDroppedFileAsync(string filePath, bool preferAudioBus = false, int insertScheduleAt = -1)
    {
        if (_disposed) return null;
        var ext = string.IsNullOrWhiteSpace(filePath) ? "" : Path.GetExtension(filePath).ToLowerInvariant();
        if (ext is not (".pztpkg" or ".pztsched" or ".pptx" or ".usfm" or ".osis" or ".zefania"))
            return HandleDroppedFile(filePath, preferAudioBus, insertScheduleAt);

        var name = Path.GetFileName(filePath);
        if (IsBusy)
        {
            Notice = $"Prezent is still busy with another import or export. Drop {name} again when it has finished.";
            return null;
        }
        if (ext == ".pztsched")
        {
            var res = await LoadScheduleFileAsync(filePath, replaceExisting: false);
            if (!_disposed) Notice = res.Ok ? res.Message : $"{name} could not be imported: {res.Message}";
            return res.Ok ? "schedule" : null;
        }
        if (ext == ".pztpkg")
        {
            var res = await ImportPztpkgAsync(filePath, GetMediaStorageDir());
            if (!_disposed) Notice = res.Ok != 0 ? $"Imported {name}." : $"{name} could not be imported: {res.GetMessage()}";
            return res.Ok != 0 ? "bundle" : null;
        }
        if (ext is ".usfm" or ".osis" or ".zefania")
        {
            var res = await ImportBibleAsync(filePath);
            if (!_disposed) Notice = res.Ok != 0 ? $"Imported Bible {name} ({res.VersesImported} verses)." : $"{name} could not be imported: {res.GetMessage()}";
            return res.Ok != 0 ? "bible" : null;
        }
        var deck = await ImportPowerPointAsync(filePath, addToSchedule: true, insertScheduleAt);
        if (!_disposed && deck.Ok == 0) Notice = $"{name} could not be imported: {deck.GetMessage()}";
        return deck.Ok != 0 ? "item" : null;
    }

    public unsafe string? CreateSong(string title, string author, string lyrics)
    {
        Span<byte> idBuf = stackalloc byte[64];
        fixed (byte* p = idBuf)
        {
            if (PrezentNative.CreateSongFromText(_core, title, author, lyrics, p, (nuint)idBuf.Length) == PrezentStatus.Ok)
            {
                var id = Marshal.PtrToStringUTF8((nint)p) ?? "";
                SearchLibrary("");
                return id;
            }
        }
        return null;
    }

    public unsafe void SearchLibrary(string query = "")
    {
        LibraryItems.Clear();
        var buf = new PrezentLibraryItemSummary[1000];  // as many as the macOS library list (the hymnal alone is ~275)
        fixed (PrezentLibraryItemSummary* ptr = buf)
        {
            int n = PrezentNative.SearchLibraryItems(_core, query, ptr, buf.Length);
            for (int i = 0; i < n; ++i)
            {
                LibraryItems.Add(new LibraryItemDto(
                    buf[i].GetItemId(),
                    buf[i].GetLibraryName(),
                    buf[i].GetKind(),
                    buf[i].GetTitle(),
                    buf[i].GetAuthor(),
                    buf[i].GetCcliNumber(),
                    buf[i].GetSourceOrigin()
                ));
            }
        }
    }

    public unsafe List<ScriptureHitDto> SearchScriptureKeyword(string bibleAbbrev, string keyword, int maxHits = 20)
    {
        var results = new List<ScriptureHitDto>();
        var buf = new PrezentScriptureSearchHit[Math.Max(1, maxHits)];
        fixed (PrezentScriptureSearchHit* ptr = buf)
        {
            int n = PrezentNative.SearchScriptureKeyword(_core, bibleAbbrev, keyword, ptr, buf.Length);
            for (int i = 0; i < n; ++i)
            {
                results.Add(new ScriptureHitDto(buf[i].GetBibleAbbrev(), buf[i].GetReference(), buf[i].GetText()));
            }
        }
        return results;
    }

    public unsafe List<ScriptureSuggestionDto> SuggestScripture(string bibleAbbrev, string query, int maxSuggestions = 14)
    {
        var results = new List<ScriptureSuggestionDto>();
        var buf = new PrezentScriptureSuggestion[Math.Max(1, maxSuggestions)];
        fixed (PrezentScriptureSuggestion* ptr = buf)
        {
            int n = PrezentNative.SuggestScripture(_core, bibleAbbrev, query ?? "", ptr, buf.Length);
            for (int i = 0; i < n; ++i)
            {
                results.Add(new ScriptureSuggestionDto(
                    (PrezentScriptureSuggestionKind)buf[i].Kind,
                    buf[i].BookNum,
                    buf[i].Chapter,
                    buf[i].VerseStart,
                    buf[i].VerseEnd,
                    buf[i].ChapterCount,
                    buf[i].Score,
                    buf[i].CachedInActive != 0,
                    buf[i].GetBibleAbbrev(),
                    buf[i].GetCompletion(),
                    buf[i].GetDisplayRef(),
                    buf[i].GetMatchHint(),
                    buf[i].GetSnippet()
                ));
            }
        }
        return results;
    }

    public PrezentBibleImportResult ImportBible(string path, string? abbrev = null, string? name = null)
    {
        PrezentNative.ImportBibleFile(_core, path, abbrev, name, out var result);
        if (result.Ok != 0) RefreshBibleTranslations();
        return result;
    }

    public PrezentMigrationResult ImportProPresenter(string rootDir)
    {
        PrezentNative.ImportProPresenterWorkspace(_core, rootDir, out var res);
        if (res.Ok != 0) SearchLibrary("");
        return res;
    }

    public PrezentMigrationResult ImportEasyWorship(string rootDir)
    {
        PrezentNative.ImportEasyWorshipWorkspace(_core, rootDir, out var res);
        if (res.Ok != 0) SearchLibrary("");
        return res;
    }

    public void HandleSlideClick(string itemId, int slideIndex)
    {
        if (WorkspaceMode == PrezentWorkspaceMode.Studio)
            PrezentNative.FireSlideLive(_core, itemId, slideIndex);
        else
            PrezentNative.SelectPreview(_core, itemId, slideIndex);

        SyncSnapshot();
        PresentGpuFrame();
    }

    public void GoLiveFromPreview()
    {
        PrezentNative.GoLiveFromPreview(_core);
        SyncSnapshot();
        PresentGpuFrame();
    }

    public void SelectPreview(string itemId, int slideIndex)
    {
        PrezentNative.SelectPreview(_core, itemId, slideIndex);
        SyncSnapshot();
    }

    public void FireSlideLive(string itemId, int slideIndex)
    {
        PrezentNative.FireSlideLive(_core, itemId, slideIndex);
        SyncSnapshot();
        PresentGpuFrame();
    }

    public void SetActiveMediaBackground(string path)
    {
        PrezentNative.SetActiveMediaBackground(_core, path);
        SyncSnapshot();
        PresentGpuFrame();
    }

    public void ClearLayers(PrezentLayerFlags mask)
    {
        PrezentNative.ClearLayers(_core, (uint)mask);
        SyncSnapshot();
        PresentGpuFrame();
    }

    public void SetBlackout(bool enabled)
    {
        PrezentNative.SetBlackout(_core, enabled);
        SyncSnapshot();
        PresentGpuFrame();
    }

    public void SetLogo(bool enabled)
    {
        PrezentNative.SetLogo(_core, enabled);
        SyncSnapshot();
        PresentGpuFrame();
    }

    // Phase 2 Show Control helpers
    public PrezentRenderSnapshot GetSnapshotForScreen(string screenId)
    {
        PrezentNative.GetScreenRenderSnapshot(_core, screenId, out var snap);
        return snap;
    }

    public bool SetActiveLook(string lookId)
    {
        if (PrezentNative.SetActiveLook(_core, lookId) != PrezentStatus.Ok) return false;
        SyncSnapshot();
        PresentGpuFrame();
        return true;
    }

    public bool SetPropActive(string propId, bool active)
    {
        if (PrezentNative.SetPropActive(_core, propId, active) != PrezentStatus.Ok) return false;
        SyncSnapshot();
        PresentGpuFrame();
        return true;
    }

    public void FireMessage(string text, int autoClearSeconds = 30)
    {
        PrezentNative.FireMessage(_core, text, autoClearSeconds);
        SyncSnapshot();
        PresentGpuFrame();
    }

    public void SetStageMessage(string text) => PrezentNative.SetStageMessage(_core, text);

    public PrezentStageSnapshot GetStageSnapshot()
    {
        PrezentNative.GetStageSnapshot(_core, out var snap);
        return snap;
    }

    public ushort StartStageServer(ushort port = 50050)
    {
        return PrezentNative.StartStageServer(_core, port, out var bound) == PrezentStatus.Ok ? bound : (ushort)0;
    }

    public void StopStageServer() => PrezentNative.StopStageServer(_core);

    // Phase 3: Slide Navigation, Macros, Audio Routing, Broadcast I/O & OpenAPI REST
    public bool NextSlide()
    {
        if (PrezentNative.NextSlide(_core) != PrezentStatus.Ok) return false;
        SyncSnapshot();
        PresentGpuFrame();
        return true;
    }

    public bool PreviousSlide()
    {
        if (PrezentNative.PreviousSlide(_core) != PrezentStatus.Ok) return false;
        SyncSnapshot();
        PresentGpuFrame();
        return true;
    }

    public bool TriggerMacro(string macroId)
    {
        if (PrezentNative.TriggerMacro(_core, macroId) != PrezentStatus.Ok) return false;
        SyncSnapshot();
        PresentGpuFrame();
        return true;
    }

    public bool AttachMacroToSlide(string itemId, int slideIndex, string macroId) =>
        PrezentNative.AttachMacroToSlide(_core, itemId, slideIndex, macroId) == PrezentStatus.Ok;

    public unsafe string? AddAudioTrack(string title, string filePath, string busId, bool loopEnabled = false)
    {
        Span<byte> idBuf = stackalloc byte[64];
        fixed (byte* p = idBuf)
        {
            if (PrezentNative.AddAudioTrack(_core, title, filePath, busId, loopEnabled, p, (nuint)idBuf.Length) == PrezentStatus.Ok)
            {
                RefreshPhase3();
                return Marshal.PtrToStringUTF8((nint)p) ?? "";
            }
        }
        return null;
    }

    public bool PlayAudioTrack(string trackId)
    {
        if (!IsAudioPlaybackSupported) { Notice = AudioUnsupportedNotice; return false; }
        if (PrezentNative.PlayAudioTrack(_core, trackId) != PrezentStatus.Ok) return false;
        RefreshPhase3();
        PresentGpuFrame();
        return true;
    }

    public void StopAudio()
    {
        PrezentNative.StopAudio(_core);
        RefreshPhase3();
        PresentGpuFrame();
    }

    public PrezentBroadcastStatus GetBroadcastStatus()
    {
        PrezentNative.GetBroadcastStatus(_core, out var st);
        return st;
    }

    public bool SetLiveVideoInputEnabled(bool enabled)
    {
        if (enabled && !IsLiveCameraSupported) { Notice = CameraUnsupportedNotice; return false; }
        if (PrezentNative.SetLiveVideoInputEnabled(_core, enabled) != PrezentStatus.Ok) return false;
        SyncSnapshot();
        PresentGpuFrame();
        return true;
    }

    public unsafe (int StatusCode, string Body) DispatchHttpRequest(string method, string path)
    {
        var buf = new byte[16384];
        fixed (byte* p = buf)
        {
            if (PrezentNative.DispatchHttpRequest(_core, method, path, out int code, p, (nuint)buf.Length) == PrezentStatus.Ok)
            {
                return (code, Marshal.PtrToStringUTF8((nint)p) ?? string.Empty);
            }
        }
        return (500, string.Empty);
    }

    public unsafe void RefreshPhase3()
    {
        Macros.Clear();
        var mBuf = new PrezentMacroSummary[32];
        fixed (PrezentMacroSummary* mp = mBuf)
        {
            int n = PrezentNative.ListMacros(_core, mp, mBuf.Length);
            for (int i = 0; i < n; ++i)
                Macros.Add(new MacroDto(mBuf[i].GetId(), mBuf[i].GetName(), mBuf[i].GetColor(), mBuf[i].ActionCount));
        }

        AudioBuses.Clear();
        var bBuf = new PrezentAudioBusSummary[16];
        fixed (PrezentAudioBusSummary* bp = bBuf)
        {
            int n = PrezentNative.ListAudioBuses(_core, bp, bBuf.Length);
            for (int i = 0; i < n; ++i)
                AudioBuses.Add(new AudioBusDto(bBuf[i].GetId(), bBuf[i].GetName(), bBuf[i].ChannelStart, bBuf[i].ChannelCount, bBuf[i].GainDb, bBuf[i].Muted != 0));
        }

        AudioTracks.Clear();
        var tBuf = new PrezentAudioTrackSummary[64];
        fixed (PrezentAudioTrackSummary* tp = tBuf)
        {
            int n = PrezentNative.ListAudioTracks(_core, tp, tBuf.Length);
            for (int i = 0; i < n; ++i)
                AudioTracks.Add(new AudioTrackDto(tBuf[i].GetId(), tBuf[i].GetTitle(), tBuf[i].GetFilePath(), tBuf[i].GetBusId(), tBuf[i].LoopEnabled != 0, tBuf[i].IsPlaying != 0));
        }
    }

    // Phase 4: Ecosystem Formats, .pztpkg Bundles, CCLI Reporting, PCO Sync & BYOK Bible APIs
    public PrezentFormatImportResult ImportFormatFile(string filePath)
    {
        PrezentNative.ImportFormatFile(_core, filePath, out var res);
        if (res.Ok != 0) SearchLibrary("");
        return res;
    }

    public PrezentBundleResult ExportPztpkg(string destPath, bool includeMedia = true)
    {
        PrezentNative.ExportPztpkg(_core, destPath, includeMedia, out var res);
        return res;
    }

    public PrezentBundleResult ImportPztpkg(string srcPath, string mediaExtractDir)
    {
        PrezentNative.ImportPztpkg(_core, srcPath, mediaExtractDir, out var res);
        if (res.Ok != 0) { RefreshSchedule(); SearchLibrary(""); }
        return res;
    }

    public unsafe void RefreshCcliUsage()
    {
        CcliUsage.Clear();
        var buf = new PrezentCcliEntry[128];
        fixed (PrezentCcliEntry* p = buf)
        {
            int n = PrezentNative.ListCcliUsage(_core, p, buf.Length);
            for (int i = 0; i < n; ++i)
                CcliUsage.Add(new CcliUsageDto(buf[i].GetSongTitle(), buf[i].GetAuthor(), buf[i].GetCcliNumber(), buf[i].GetServiceDate(), buf[i].DisplayCount));
        }
    }

    public bool ExportCcliReport(string destPath, string format = "csv") =>
        PrezentNative.ExportCcliReport(_core, destPath, format) == PrezentStatus.Ok;

    public unsafe string BuildPcoOAuthUrl(string clientId, string redirectUri, string codeChallenge, string state)
    {
        var buf = new byte[1024];
        fixed (byte* p = buf)
        {
            if (PrezentNative.BuildPcoOAuthUrl(clientId, redirectUri, codeChallenge, state, p, (nuint)buf.Length) == PrezentStatus.Ok)
                return Marshal.PtrToStringUTF8((nint)p) ?? "";
        }
        return "";
    }

    public unsafe PrezentPcoSyncResult ImportPcoPlanJson(string json)
    {
        var bytes = System.Text.Encoding.UTF8.GetBytes(json);
        fixed (byte* p = bytes)
        {
            PrezentNative.ImportPcoPlanJson(_core, p, (nuint)bytes.Length, out var res);
            if (res.Ok != 0) { RefreshSchedule(); SearchLibrary(""); }
            return res;
        }
    }

    public unsafe string BuildByokBibleUrl(string provider, string bibleId, string referenceQuery)
    {
        var buf = new byte[1024];
        fixed (byte* p = buf)
        {
            if (PrezentNative.BuildByokBibleUrl(provider, bibleId, referenceQuery, p, (nuint)buf.Length) == PrezentStatus.Ok)
                return Marshal.PtrToStringUTF8((nint)p) ?? "";
        }
        return "";
    }

    public unsafe PrezentBibleImportResult IngestByokBibleJson(string provider, string bibleAbbrev, string json)
    {
        var bytes = System.Text.Encoding.UTF8.GetBytes(json);
        fixed (byte* p = bytes)
        {
            PrezentNative.IngestByokBibleJson(_core, provider, bibleAbbrev, p, (nuint)bytes.Length, out var res);
            if (res.Ok != 0) RefreshBibleTranslations();
            return res;
        }
    }

    public unsafe void RefreshBibleTranslations()
    {
        BibleTranslations.Clear();
        var buf = new PrezentBibleTranslationSummary[64];
        fixed (PrezentBibleTranslationSummary* p = buf)
        {
            int n = PrezentNative.ListBibleTranslations(_core, p, buf.Length);
            for (int i = 0; i < n; ++i)
            {
                BibleTranslations.Add(new BibleTranslationDto(
                    buf[i].GetAbbreviation(),
                    buf[i].GetName(),
                    buf[i].GetProvider(),
                    buf[i].GetDefaultApiBibleId(),
                    buf[i].GetCopyrightNotice(),
                    buf[i].IsPublicDomain != 0,
                    buf[i].RequiresApiKey != 0,
                    buf[i].CachedVerseCount
                ));
            }
        }
    }

    public unsafe PrezentBibleImportResult IngestScripturePaste(string bibleAbbrev, string referenceHint, string rawText)
    {
        var bytes = System.Text.Encoding.UTF8.GetBytes(rawText);
        fixed (byte* p = bytes)
        {
            PrezentNative.IngestScripturePaste(_core, bibleAbbrev, referenceHint, p, (nuint)bytes.Length, out var res);
            if (res.Ok != 0) RefreshBibleTranslations();
            return res;
        }
    }

    // Phase 5: Edge Blend/Warp, Hardware Recording/RTMP, Live Captions, RTL/i18n & C ABI Plugin Host
    public unsafe IReadOnlyList<ScreenSummaryDto> ListScreens()
    {
        var list = new List<ScreenSummaryDto>();
        if (_core == 0) return list;
        var buf = new PrezentScreenSummary[16];
        fixed (PrezentScreenSummary* p = buf)
        {
            int n = Math.Min(PrezentNative.ListScreens(_core, p, buf.Length), buf.Length);
            for (int i = 0; i < n; ++i)
            {
                list.Add(new ScreenSummaryDto(
                    buf[i].GetId(),
                    buf[i].GetName(),
                    buf[i].GetRole(),
                    buf[i].DisplayIndex,
                    buf[i].Width,
                    buf[i].Height));
            }
        }
        return list;
    }

    public bool SetActivePreviewScreen(string screenId)
    {
        if (_core == 0 || string.IsNullOrWhiteSpace(screenId)) return false;
        if (PrezentNative.SetActivePreviewScreen(_core, screenId) != PrezentStatus.Ok) return false;
        SyncSnapshot();
        PresentGpuFrame();
        return true;
    }

    public bool SetMaskEnabled(bool enabled)
    {
        if (_core == 0) return false;
        if (PrezentNative.SetMaskEnabled(_core, enabled) != PrezentStatus.Ok) return false;
        IsMaskEnabled = enabled;
        SyncSnapshot();
        PresentGpuFrame();
        return true;
    }

    public PrezentScreenWarpConfig GetScreenWarp(string screenId)
    {
        PrezentNative.GetScreenWarp(_core, screenId, out var cfg);
        return cfg;
    }

    public bool SetScreenWarp(PrezentScreenWarpConfig cfg)
    {
        if (PrezentNative.SetScreenWarp(_core, in cfg) != PrezentStatus.Ok) return false;
        PresentGpuFrame();
        return true;
    }

    public ScreenWarpModel GetScreenWarpModel(string screenId)
    {
        if (_core == 0) return ScreenWarpModel.Identity;
        return PrezentNative.GetScreenWarp(_core, screenId, out var cfg) == PrezentStatus.Ok
            ? ScreenWarpModel.FromCConfig(cfg)
            : ScreenWarpModel.Identity;
    }

    public bool ApplyScreenWarp(ScreenWarpModel warp, string screenId = "screen_main")
    {
        if (_core == 0) return false;
        var cfg = warp.ToCConfig(screenId);
        if (PrezentNative.SetScreenWarp(_core, in cfg) != PrezentStatus.Ok) return false;
        PresentGpuFrame();
        return true;
    }

    public bool ResetScreenWarp(string screenId = "screen_main")
    {
        if (_core == 0) return false;
        if (PrezentNative.ResetScreenWarp(_core, screenId) != PrezentStatus.Ok) return false;
        PresentGpuFrame();
        return true;
    }

    // ─── Projector Alignment & Calibration Test Patterns ───────────────────

    private PrezentTestPattern _globalTestPattern = PrezentTestPattern.None;
    private readonly Dictionary<string, PrezentTestPattern> _screenTestPatterns = new(StringComparer.Ordinal);
    private string _customTestPatternPath = "";

    public PrezentTestPattern GlobalTestPattern => _globalTestPattern;
    public string CustomTestPatternPath => _customTestPatternPath;
    public bool HasAnyActiveTestPattern =>
        _globalTestPattern != PrezentTestPattern.None ||
        _screenTestPatterns.Values.Any(p => p != PrezentTestPattern.None);

    public PrezentTestPattern GetActiveTestPattern(string? screenId = null)
    {
        var sid = string.IsNullOrWhiteSpace(screenId) ? null : screenId.Trim();
        if (_renderer != 0)
        {
            int raw = PrezentNative.RenderGetTestPattern(_renderer, sid);
            if (raw >= (int)PrezentTestPattern.None && raw <= (int)PrezentTestPattern.AvSync)
            {
                return (PrezentTestPattern)raw;
            }
        }
        if (sid is not null && _screenTestPatterns.TryGetValue(sid, out var specific))
        {
            return specific;
        }
        return _globalTestPattern;
    }

    public bool SetTestPattern(PrezentTestPattern pattern, string? screenId = null, string? customImagePath = null)
    {
        var sid = string.IsNullOrWhiteSpace(screenId) ? null : screenId.Trim();
        var path = pattern == PrezentTestPattern.CustomImage
            ? (string.IsNullOrWhiteSpace(customImagePath) ? _customTestPatternPath : customImagePath.Trim())
            : null;

        if (pattern == PrezentTestPattern.CustomImage)
        {
            if (string.IsNullOrWhiteSpace(path)) return false;
            _customTestPatternPath = path;
        }

        if (_renderer != 0)
        {
            var status = PrezentNative.RenderSetTestPattern(_renderer, sid, (int)pattern, path);
            if (status != PrezentStatus.Ok) return false;
        }

        if (sid is not null)
        {
            if (pattern == PrezentTestPattern.None)
            {
                if (_globalTestPattern != PrezentTestPattern.None)
                    _screenTestPatterns[sid] = PrezentTestPattern.None;
                else
                    _screenTestPatterns.Remove(sid);
            }
            else
            {
                _screenTestPatterns[sid] = pattern;
            }
        }
        else
        {
            _globalTestPattern = pattern;
            _screenTestPatterns.Clear();
        }

        PresentGpuFrame();
        OnPropertyChanged(nameof(GlobalTestPattern));
        OnPropertyChanged(nameof(HasAnyActiveTestPattern));
        OnPropertyChanged(nameof(IsAvSyncTestActive));
        return true;
    }

    public void ClearAllTestPatterns() => SetTestPattern(PrezentTestPattern.None, screenId: null);

    public bool IsAvSyncTestActive =>
        _globalTestPattern == PrezentTestPattern.AvSync ||
        _screenTestPatterns.Values.Any(p => p == PrezentTestPattern.AvSync);

    /// <summary>Reads the live A/V sync test telemetry; null when there is no renderer or the call fails.</summary>
    public PrezentAvSyncStatus? GetAvSyncStatus()
    {
        if (_renderer == 0) return null;
        return PrezentNative.RenderGetAvSyncStatus(_renderer, out var st) == PrezentStatus.Ok ? st : null;
    }

    public static bool ExportTestPatternPng(
        PrezentTestPattern pattern,
        uint width,
        uint height,
        string label,
        string outPngPath)
    {
        var exportPattern = (int)pattern is >= 1 and <= 6 || pattern == PrezentTestPattern.AvSync
            ? pattern
            : PrezentTestPattern.AlignmentGrid;
        if (string.IsNullOrWhiteSpace(outPngPath)) return false;
        return PrezentNative.RenderExportTestPatternPng((int)exportPattern, width, height, label, outPngPath) == PrezentStatus.Ok;
    }

    public bool StartProgramRecording(string outputMp4Path, uint bitrateKbps = 8000, bool useHevc = false)
    {
        if (!IsProgramRecordingSupported) { Notice = RecordingUnsupportedNotice; return false; }
        return PrezentNative.StartProgramRecording(_core, outputMp4Path, bitrateKbps, useHevc) == PrezentStatus.Ok;
    }

    public void StopProgramRecording() => PrezentNative.StopProgramRecording(_core);

    public bool SetRtmpStream(bool enabled, string rtmpUrl, uint bitrateKbps = 6000)
    {
        if (enabled && !IsRtmpStreamSupported) { Notice = RtmpUnsupportedNotice; return false; }
        return PrezentNative.SetRtmpStream(_core, enabled, rtmpUrl, bitrateKbps) == PrezentStatus.Ok;
    }

    public bool SetLiveCaptionsEnabled(bool enabled)
    {
        if (PrezentNative.SetLiveCaptionsEnabled(_core, enabled) != PrezentStatus.Ok) return false;
        SyncSnapshot();
        return true;
    }

    public bool PushLiveCaption(string text, bool isFinal = true)
    {
        if (PrezentNative.PushLiveCaption(_core, text, isFinal) != PrezentStatus.Ok) return false;
        SyncSnapshot();
        return true;
    }

    public bool SetLocale(string localeCode) => PrezentNative.SetLocale(_core, localeCode) == PrezentStatus.Ok;

    public unsafe string TranslateUiKey(string key)
    {
        Span<byte> buf = stackalloc byte[128];
        fixed (byte* p = buf)
        {
            if (PrezentNative.TranslateUiKey(_core, key, p, (nuint)buf.Length) == PrezentStatus.Ok)
                return Marshal.PtrToStringUTF8((nint)p) ?? key;
        }
        return key;
    }

    public bool LoadPlugin(string libraryPath) => PrezentNative.LoadPlugin(_core, libraryPath) == PrezentStatus.Ok;

    public unsafe List<PluginDto> ListPlugins()
    {
        var list = new List<PluginDto>();
        if (_core == 0) return list;
        var buf = new PrezentPluginSummary[32];
        fixed (PrezentPluginSummary* p = buf)
        {
            int n = Math.Min(PrezentNative.ListPlugins(_core, p, buf.Length), buf.Length);
            for (int i = 0; i < n; ++i)
                list.Add(new PluginDto(buf[i].GetId(), buf[i].GetName(), buf[i].GetVersion(), buf[i].GetAuthor(),
                    buf[i].EventsReceived, buf[i].Failures, buf[i].Disabled != 0));
        }
        return list;
    }

    public PrezentProductionStatus GetProductionStatus()
    {
        PrezentNative.GetProductionStatus(_core, out var st);
        return st;
    }

    // SongSelect Drop-In: Smart Paste, Online Lyric Search (LRCLIB / Hymnary) & Offline Public-Domain Hymnal
    public unsafe PrezentSmartPastePreview InspectSmartPaste(string rawText)
    {
        var bytes = System.Text.Encoding.UTF8.GetBytes(rawText);
        fixed (byte* p = bytes)
        {
            PrezentNative.InspectSmartPaste(p, (nuint)bytes.Length, out var preview);
            return preview;
        }
    }

    public unsafe PrezentFormatImportResult ImportSmartPaste(string rawText, bool addToSchedule = true)
    {
        var bytes = System.Text.Encoding.UTF8.GetBytes(rawText);
        fixed (byte* p = bytes)
        {
            PrezentNative.ImportSmartPaste(_core, p, (nuint)bytes.Length, addToSchedule, out var res);
            if (res.Ok != 0)
            {
                SearchLibrary("");
                if (addToSchedule) RefreshSchedule();
            }
            return res;
        }
    }

    public unsafe string BuildOnlineSongSearchUrl(string provider, string query)
    {
        var buf = new byte[1024];
        fixed (byte* p = buf)
        {
            if (PrezentNative.BuildOnlineSongSearchUrl(provider, query, p, (nuint)buf.Length) == PrezentStatus.Ok)
                return Marshal.PtrToStringUTF8((nint)p) ?? "";
        }
        return "";
    }

    public unsafe List<PrezentOnlineSongHit> ParseOnlineSongSearchJson(string provider, string json, int maxHits = 24)
    {
        var list = new List<PrezentOnlineSongHit>();
        var bytes = System.Text.Encoding.UTF8.GetBytes(json);
        var buf = new PrezentOnlineSongHit[Math.Max(1, maxHits)];
        fixed (byte* jp = bytes)
        fixed (PrezentOnlineSongHit* hp = buf)
        {
            int n = PrezentNative.ParseOnlineSongSearchJson(provider, jp, (nuint)bytes.Length, hp, buf.Length);
            for (int i = 0; i < n; ++i) list.Add(buf[i]);
        }
        return list;
    }

    public unsafe string? ImportOnlineSongHit(PrezentOnlineSongHit hit, bool addToSchedule = true)
    {
        Span<byte> idBuf = stackalloc byte[64];
        fixed (byte* p = idBuf)
        {
            if (PrezentNative.ImportOnlineSongHit(_core, in hit, addToSchedule, p, (nuint)idBuf.Length) == PrezentStatus.Ok)
            {
                var id = Marshal.PtrToStringUTF8((nint)p) ?? "";
                SearchLibrary("");
                if (addToSchedule) RefreshSchedule();
                return id;
            }
        }
        return null;
    }

    public async Task<List<PrezentOnlineSongHit>> SearchOnlineSongsAsync(string provider, string query, CancellationToken ct = default)
    {
        if (string.IsNullOrWhiteSpace(query)) return [];
        var url = BuildOnlineSongSearchUrl(provider, query.Trim());
        if (string.IsNullOrWhiteSpace(url)) return [];
        using var req = new HttpRequestMessage(HttpMethod.Get, url);
        req.Headers.UserAgent.ParseAdd("Prezent/1.5");
        req.Headers.Accept.ParseAdd("application/json");
        using var resp = await SharedHttp.SendAsync(req, ct);
        if (!resp.IsSuccessStatusCode) return [];
        var json = await resp.Content.ReadAsStringAsync(ct);
        return ParseOnlineSongSearchJson(provider, json, 24);
    }

    public unsafe List<LibraryItemDto> QueryLibraryItems(string query, int maxItems = 64)
    {
        var results = new List<LibraryItemDto>();
        if (_core == 0) return results;
        var buf = new PrezentLibraryItemSummary[Math.Clamp(maxItems, 1, 1000)];
        fixed (PrezentLibraryItemSummary* ptr = buf)
        {
            int n = PrezentNative.SearchLibraryItems(_core, query ?? "", ptr, buf.Length);
            for (int i = 0; i < n; ++i)
            {
                results.Add(new LibraryItemDto(
                    buf[i].GetItemId(),
                    buf[i].GetLibraryName(),
                    buf[i].GetKind(),
                    buf[i].GetTitle(),
                    buf[i].GetAuthor(),
                    buf[i].GetCcliNumber(),
                    buf[i].GetSourceOrigin()));
            }
        }
        return results;
    }

    public int SeedPublicDomainHymnal()
    {
        if (PrezentNative.SeedPublicDomainHymnal(_core, out int added) == PrezentStatus.Ok)
        {
            if (added > 0) SearchLibrary("");
            return added;
        }
        return 0;
    }

    // Web URL Lyric Extractor & Interactive Lyric Editor (ABI v9)
    public unsafe string? ValidatePublicUrl(string rawUrl)
    {
        var buf = new byte[2048];
        fixed (byte* p = buf)
        {
            if (PrezentNative.ValidatePublicUrl(rawUrl, p, (nuint)buf.Length) == PrezentStatus.Ok)
                return Marshal.PtrToStringUTF8((nint)p);
        }
        return null;
    }

    public unsafe WebLyricsDraftDto ExtractLyricsFromWebHtml(string sourceUrl, string htmlOrText)
    {
        var bytes = System.Text.Encoding.UTF8.GetBytes(htmlOrText);
        var lyricsBuf = new byte[32768];
        fixed (byte* p = bytes)
        fixed (byte* lp = lyricsBuf)
        {
            PrezentNative.ExtractLyricsFromWebHtml(sourceUrl, p, (nuint)bytes.Length, out var res, lp, (nuint)lyricsBuf.Length);
            return new WebLyricsDraftDto(
                res.Ok != 0,
                res.BlockedByCaptcha != 0,
                res.GetTitle(),
                res.GetAuthor(),
                res.GetCcliNumber(),
                res.GetCopyright(),
                res.GetSourceHost(),
                res.GetExtractionMethod(),
                res.GetMessage(),
                Marshal.PtrToStringUTF8((nint)lp) ?? ""
            );
        }
    }

    public async Task<WebLyricsDraftDto> FetchLyricsFromUrlAsync(string rawUrl, CancellationToken ct = default)
    {
        var currentUrl = ValidatePublicUrl(rawUrl);
        if (string.IsNullOrEmpty(currentUrl))
        {
            return new WebLyricsDraftDto(false, false, "", "", "", "", "", "",
                "Invalid or non-public URL. Enter a public http:// or https:// webpage.", "");
        }

        try
        {
            for (int hop = 0; hop <= MaxHttpRedirects; ++hop)
            {
                using var req = new HttpRequestMessage(HttpMethod.Get, currentUrl);
                req.Headers.TryAddWithoutValidation("Accept", "text/html,application/xhtml+xml,text/plain;q=0.9,*/*;q=0.8");
                req.Headers.TryAddWithoutValidation("User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64) Prezent/1.3");
                using var resp = await SharedHttp.SendAsync(req, HttpCompletionOption.ResponseHeadersRead, ct);
                var code = (int)resp.StatusCode;
                if (code is 301 or 302 or 303 or 307 or 308 && resp.Headers.Location is not null)
                {
                    if (hop == MaxHttpRedirects)
                    {
                        return new WebLyricsDraftDto(false, false, "", "", "", "", "", "",
                            "Too many HTTP redirects while fetching URL.", "");
                    }
                    var nextUri = resp.Headers.Location.IsAbsoluteUri
                        ? resp.Headers.Location
                        : new Uri(new Uri(currentUrl), resp.Headers.Location);
                    var validatedNext = ValidatePublicUrl(nextUri.ToString());
                    if (string.IsNullOrEmpty(validatedNext))
                    {
                        return new WebLyricsDraftDto(false, false, "", "", "", "", "", "",
                            "Blocked redirect to a non-public or unsupported address.", "");
                    }
                    currentUrl = validatedNext;
                    continue;
                }
                if (!resp.IsSuccessStatusCode)
                {
                    return new WebLyricsDraftDto(false, code == 403 || code == 429, "", "", "", "", "", "",
                        $"Website returned HTTP {code}. Open it in your browser, copy the lyrics, and paste them into the editor.", "");
                }
                if (resp.Content.Headers.ContentLength is long cl && cl > MaxWebLyricsBodyBytes)
                {
                    return new WebLyricsDraftDto(false, false, "", "", "", "", "", "",
                        "Page response exceeded the 2 MB download safety limit.", "");
                }

                await using var stream = await resp.Content.ReadAsStreamAsync(ct);
                using var ms = new MemoryStream();
                var buffer = new byte[16384];
                int read;
                while ((read = await stream.ReadAsync(buffer.AsMemory(0, buffer.Length), ct)) > 0)
                {
                    if (ms.Length + read > MaxWebLyricsBodyBytes)
                    {
                        return new WebLyricsDraftDto(false, false, "", "", "", "", "", "",
                            "Page response exceeded the 2 MB download safety limit.", "");
                    }
                    ms.Write(buffer, 0, read);
                }
                var body = System.Text.Encoding.UTF8.GetString(ms.ToArray());
                return ExtractLyricsFromWebHtml(currentUrl, body);
            }
            return new WebLyricsDraftDto(false, false, "", "", "", "", "", "",
                "Too many HTTP redirects while fetching URL.", "");
        }
        catch (Exception ex)
        {
            return new WebLyricsDraftDto(false, false, "", "", "", "", "", "",
                $"Could not fetch URL: {ex.Message}", "");
        }
    }

    public unsafe string FormatLyrics(string rawLyrics, PrezentLyricFormatFlags flags, int maxLinesPerSlide = 4)
    {
        var bytes = System.Text.Encoding.UTF8.GetBytes(rawLyrics);
        var outBuf = new byte[Math.Max(16384, bytes.Length * 2 + 256)];
        fixed (byte* inPtr = bytes)
        fixed (byte* outPtr = outBuf)
        {
            if (PrezentNative.FormatLyrics(inPtr, (nuint)bytes.Length, (uint)flags, maxLinesPerSlide, outPtr, (nuint)outBuf.Length) == PrezentStatus.Ok)
                return Marshal.PtrToStringUTF8((nint)outPtr) ?? rawLyrics;
        }
        return rawLyrics;
    }

    public unsafe string? SaveEditedSong(
        string title,
        string author,
        string copyright,
        string ccliNumber,
        string sourceOrigin,
        string lyricsText,
        int maxLinesPerSlide = 4,
        bool addToSchedule = true)
    {
        Span<byte> idBuf = stackalloc byte[64];
        fixed (byte* p = idBuf)
        {
            if (PrezentNative.SaveEditedSong(
                    _core, title, author, copyright, ccliNumber, sourceOrigin,
                    lyricsText, maxLinesPerSlide, addToSchedule, p, (nuint)idBuf.Length) == PrezentStatus.Ok)
            {
                var newId = Marshal.PtrToStringUTF8((nint)p) ?? "";
                SearchLibrary("");
                if (addToSchedule) RefreshSchedule();
                if (!string.IsNullOrEmpty(newId)) SelectScheduleItem(newId);
                return newId;
            }
        }
        return null;
    }

    /// <summary>The attached displays, in the order <see cref="OpenAudienceOutput"/> counts them (the primary display first).</summary>
    public unsafe IReadOnlyList<DisplayDto> ListDisplays()
    {
        var list = new List<DisplayDto>();
        if (_renderer == 0) return list;
        var buf = new PrezentRenderDisplayInfo[16];
        fixed (PrezentRenderDisplayInfo* p = buf)
        {
            int n = PrezentNative.RenderListDisplays(_renderer, p, buf.Length);
            for (int i = 0; i < n; ++i)
                list.Add(new DisplayDto(i, buf[i].DisplayId, buf[i].GetName(), buf[i].Width, buf[i].Height, buf[i].IsPrimary != 0));
        }
        return list;
    }

    /// <summary>
    /// Opens the audience output on a display from <see cref="ListDisplays"/>, or moves it there when it is
    /// already open. -1 lets the engine pick the projector: the first display that is not the operator's.
    /// </summary>
    public bool OpenAudienceOutput(int displayIndex)
    {
        if (_renderer == 0) return false;
        var status = PrezentNative.RenderOpenAudienceOutput(_renderer, displayIndex);
        if (status == PrezentStatus.NotFound)
            Notice = "No second display was found. Connect the projector or screen, then open the audience output again.";
        else if (status != PrezentStatus.Ok)
            Notice = $"The audience output could not be opened ({status}).";
        RefreshStatus();
        return status == PrezentStatus.Ok;
    }

    /// <summary>Closes the audience output, or opens it on <paramref name="displayIndex"/> (see <see cref="OpenAudienceOutput"/>).</summary>
    public void ToggleAudienceOutput(int displayIndex = -1)
    {
        if (_renderer == 0) return;
        if (IsAudienceOutputOpen)
        {
            PrezentNative.RenderCloseAudienceOutput(_renderer);
            RefreshStatus();
        }
        else
        {
            OpenAudienceOutput(displayIndex);
        }
    }

    /// <summary>Folder beside the library where media extracted from imported bundles is kept (a temp folder for a temporary session).</summary>
    public unsafe string GetMediaStorageDir()
    {
        var buf = stackalloc byte[1024];
        var dir = PrezentNative.GetMediaStorageDir(_core, buf, 1024) == PrezentStatus.Ok
            ? Marshal.PtrToStringUTF8((nint)buf) ?? ""
            : "";
        if (dir.Length == 0) dir = Path.Combine(Path.GetTempPath(), "PrezentMedia");
        Directory.CreateDirectory(dir);
        return dir;
    }

    /// <summary>The secret the web remote must present. The remote page is http://&lt;this-pc&gt;:&lt;port&gt;/remote?token=&lt;token&gt;.</summary>
    public unsafe string GetRemoteAccessToken()
    {
        var buf = stackalloc byte[256];
        return PrezentNative.GetRemoteAccessToken(_core, buf, 256) == PrezentStatus.Ok ? Marshal.PtrToStringUTF8((nint)buf) ?? "" : "";
    }

    /// <summary>Replaces the token: every phone or tablet already connected has to open the new link.</summary>
    public unsafe string RegenerateRemoteAccessToken()
    {
        var buf = stackalloc byte[256];
        return PrezentNative.RegenerateRemoteAccessToken(_core, buf, 256) == PrezentStatus.Ok ? Marshal.PtrToStringUTF8((nint)buf) ?? "" : "";
    }

    public string BuildRemoteUrl(string host, ushort port) =>
        $"http://{host}:{port}/remote?token={Uri.EscapeDataString(GetRemoteAccessToken())}";

    public string BuildMusicianChordsUrl(string host, ushort port) =>
        $"http://{host}:{port}/stage?mode=chords";

    public string BuildCaptionsUrl(string host, ushort port) =>
        $"http://{host}:{port}/captions";

    public unsafe void RefreshGpuAdapters()
    {
        GpuAdapters.Clear();
        ActiveGpu = null;
        if (_renderer == 0) return;

        if (PrezentNative.RenderGetActiveGpuInfo(_renderer, out var active) == PrezentStatus.Ok)
        {
            ActiveGpu = MapGpuInfo(active);
        }
        var buf = new PrezentGpuAdapterInfo[16];
        fixed (PrezentGpuAdapterInfo* p = buf)
        {
            int n = PrezentNative.RenderListGpuAdapters(_renderer, p, buf.Length);
            for (int i = 0; i < n; ++i) GpuAdapters.Add(MapGpuInfo(buf[i]));
        }
    }

    public bool SelectGpuAdapter(int adapterIndex)
    {
        if (_renderer == 0) return false;
        if (PrezentNative.RenderSelectGpuAdapter(_renderer, adapterIndex) == PrezentStatus.Ok)
        {
            RefreshGpuAdapters();
            PresentGpuFrame();
            return true;
        }
        return false;
    }

    private static GpuAdapterDto MapGpuInfo(PrezentGpuAdapterInfo g) => new(
        g.AdapterIndex,
        g.VendorId,
        g.DedicatedVramMb,
        g.SharedMemoryMb,
        g.IsHardwareAccelerated != 0,
        g.IsUnifiedMemory != 0,
        g.IsHighPerformance != 0,
        g.SupportsHwVideoDecode != 0,
        g.SupportsHwVideoEncode != 0,
        g.SupportsBcHapTextures != 0,
        g.SupportsNv12ZeroCopy != 0,
        g.IsActive != 0,
        g.GetName(),
        g.GetVendor(),
        g.GetBackend(),
        g.GetGpuFamily()
    );

    public unsafe (string Reference, string Text)? LookupScripture(string bibleAbbrev, string query)
    {
        Span<byte> refBuf = stackalloc byte[128];
        Span<byte> textBuf = stackalloc byte[2048];
        fixed (byte* rPtr = refBuf)
        fixed (byte* tPtr = textBuf)
        {
            if (PrezentNative.LookupScriptureText(_core, bibleAbbrev, query, rPtr, (nuint)refBuf.Length, tPtr, (nuint)textBuf.Length) == PrezentStatus.Ok)
            {
                return (
                    Marshal.PtrToStringUTF8((nint)rPtr) ?? string.Empty,
                    Marshal.PtrToStringUTF8((nint)tPtr) ?? string.Empty
                );
            }
        }
        return null;
    }

    public unsafe string? AddScriptureToSchedule(string bibleAbbrev, string query, int insertIndex = -1)
    {
        Span<byte> idBuf = stackalloc byte[64];
        fixed (byte* idPtr = idBuf)
        {
            if (PrezentNative.AddScriptureToSchedule(_core, bibleAbbrev, query, insertIndex, idPtr, (nuint)idBuf.Length) == PrezentStatus.Ok)
            {
                var newId = Marshal.PtrToStringUTF8((nint)idPtr) ?? string.Empty;
                RefreshSchedule();
                SelectScheduleItem(newId);
                return newId;
            }
        }
        return null;
    }

    public void PresentGpuFrame()
    {
        // _presenting: a handler reacting to the status change below must not start a second frame inside this one.
        if (_core == 0 || _presenting) return;
        _presenting = true;
        try
        {
            // Recorded before presenting: a change that lands while the frame is drawn is caught by the next watch tick.
            _lastPresentedRevision = PrezentNative.GetStateRevision(_core);
            if (_renderer == 0) return;
            var failing = PrezentNative.RenderPresentFrame(_renderer) != PrezentStatus.Ok;
            if (failing != _gpuPresentFailing)
            {
                _gpuPresentFailing = failing;
                RefreshStatus();
            }
        }
        finally
        {
            _presenting = false;
        }
    }

    // ABI v10: PowerPoint Slide Media/Notes, High-Refresh Video Engine, ProPresenter MIDI & Blackmagic DeckLink / ATEM
    public unsafe (string MediaPath, string Notes) GetItemSlideMediaAndNotes(string itemId, int slideIndex)
    {
        Span<byte> mediaBuf = stackalloc byte[512];
        Span<byte> notesBuf = stackalloc byte[512];
        fixed (byte* mp = mediaBuf)
        fixed (byte* np = notesBuf)
        {
            if (PrezentNative.GetItemSlideMediaAndNotes(_core, itemId, slideIndex, mp, (nuint)mediaBuf.Length, np, (nuint)notesBuf.Length) == PrezentStatus.Ok)
            {
                return (Marshal.PtrToStringUTF8((nint)mp) ?? "", Marshal.PtrToStringUTF8((nint)np) ?? "");
            }
        }
        return ("", "");
    }

    public PrezentFormatImportResult ImportPowerPoint(string pptxPath, bool addToSchedule = true)
    {
        var res = ImportFormatFile(pptxPath);
        if (res.Ok != 0 && addToSchedule)
        {
            var id = res.GetFirstItemId();
            if (!string.IsNullOrEmpty(id))
            {
                AddItemToSchedule(id, -1);
                SelectScheduleItem(id);
            }
        }
        return res;
    }

    // Background helpers for multi-GB .pptx and ZIP64 .pztpkg archives. Only the native call runs on the thread
    // pool (the core is internally locked). Everything that touches the bound ObservableCollections runs after
    // the await, back on the caller's thread: the UI framework fails if a collection changes from a pool thread.
    // Dispose waits for `_backgroundWork`, so the engine is never destroyed under a call that is still inside it.
    private async Task<T> RunNativeAsync<T>(Func<nint, T> call)
    {
        var core = _core;
        ++_backgroundCalls;
        IsBusy = true;
        var task = Task.Run(() => call(core));
        _backgroundWork = Task.WhenAll(_backgroundWork, task);
        try
        {
            return await task;
        }
        finally
        {
            if (--_backgroundCalls == 0) IsBusy = false;
        }
    }

    public async Task<PrezentFormatImportResult> ImportPowerPointAsync(string pptxPath, bool addToSchedule = true, int insertScheduleAt = -1)
    {
        var res = await RunNativeAsync(core =>
        {
            PrezentNative.ImportFormatFile(core, pptxPath, out var r);
            return r;
        });
        if (_disposed) return res;
        if (res.Ok != 0)
        {
            SearchLibrary("");
            var id = res.GetFirstItemId();
            if (addToSchedule && !string.IsNullOrEmpty(id))
            {
                AddItemToSchedule(id, insertScheduleAt);
                SelectScheduleItem(id);
            }
        }
        return res;
    }

    public Task<PrezentBundleResult> ExportPztpkgAsync(string destPath, bool includeMedia = true) =>
        RunNativeAsync(core =>
        {
            PrezentNative.ExportPztpkg(core, destPath, includeMedia, out var r);
            return r;
        });

    public async Task<PrezentBundleResult> ImportPztpkgAsync(string srcPath, string mediaExtractDir)
    {
        var res = await RunNativeAsync(core =>
        {
            PrezentNative.ImportPztpkg(core, srcPath, mediaExtractDir, out var r);
            return r;
        });
        if (!_disposed && res.Ok != 0) { RefreshSchedule(); SearchLibrary(""); }
        return res;
    }

    public async Task<PrezentBibleImportResult> ImportBibleAsync(string path, string? abbrev = null, string? name = null)
    {
        var res = await RunNativeAsync(core =>
        {
            PrezentNative.ImportBibleFile(core, path, abbrev ?? "", name ?? "", out var r);
            return r;
        });
        if (!_disposed && res.Ok != 0) RefreshBibleTranslations();
        return res;
    }

    public Task<bool> ExportCcliReportAsync(string destPath, string format = "csv") =>
        RunNativeAsync(core => PrezentNative.ExportCcliReport(core, destPath, format) == PrezentStatus.Ok);

    // ABI v12: Fast Full-Configuration Backups (.pztbackup) & Portable Schedule Files (.pztsched / .pztpkg)
    private static BackupSummaryDto MapBackupResult(PrezentBackupResult r) => new(
        r.Ok != 0,
        r.IncludesMedia != 0,
        r.ItemsCount,
        r.SchedulesCount,
        r.ScreensCount,
        r.ThemesCount,
        r.MacrosCount,
        r.MediaFilesCount,
        r.TotalBytes,
        r.GetCreatedAt(),
        r.GetMessage());

    private static ScheduleFileResultDto MapScheduleFileResult(PrezentScheduleFileResult r) => new(
        r.Ok != 0,
        r.ReplacedExisting != 0,
        r.ItemsCount,
        r.SlidesCount,
        r.MediaFilesCount,
        r.GetScheduleName(),
        r.GetMessage());

    public static string FormatByteSize(ulong bytes)
    {
        string[] units = ["B", "KB", "MB", "GB", "TB"];
        double v = bytes;
        int idx = 0;
        while (v >= 1024.0 && idx < units.Length - 1) { v /= 1024.0; idx++; }
        return idx == 0 ? $"{bytes} B" : $"{v:0.##} {units[idx]}";
    }

    public BackupSummaryDto InspectBackup(string srcBackupPath)
    {
        PrezentNative.InspectBackup(srcBackupPath, out var r);
        return MapBackupResult(r);
    }

    public BackupSummaryDto CreateBackup(string destBackupPath, string? uiPrefsJson = null, bool includeMedia = false)
    {
        PrezentNative.CreateBackup(_core, destBackupPath, uiPrefsJson, includeMedia, out var r);
        var summary = MapBackupResult(r);
        if (summary.Ok)
        {
            LastBackupPath = destBackupPath;
            LastBackupSummary = $"{Path.GetFileName(destBackupPath)} ({summary.ItemsCount} items · {summary.ScreensCount} screens · {summary.FormattedSize})";
        }
        return summary;
    }

    public async Task<BackupSummaryDto> CreateBackupAsync(string destBackupPath, string? uiPrefsJson = null, bool includeMedia = false)
    {
        var sw = System.Diagnostics.Stopwatch.StartNew();
        var raw = await RunNativeAsync(core =>
        {
            PrezentNative.CreateBackup(core, destBackupPath, uiPrefsJson, includeMedia, out var r);
            return r;
        });
        var summary = MapBackupResult(raw);
        if (!_disposed && summary.Ok)
        {
            LastBackupPath = destBackupPath;
            var ms = Math.Max(1L, sw.ElapsedMilliseconds);
            LastBackupSummary = $"{Path.GetFileName(destBackupPath)} ({summary.ItemsCount} items · {summary.ScreensCount} screens · {summary.FormattedSize} · {ms} ms)";
        }
        return summary;
    }

    public unsafe BackupRestoreOutcome RestoreBackup(string srcBackupPath, string? mediaExtractDir = null)
    {
        var extractDir = string.IsNullOrWhiteSpace(mediaExtractDir) ? GetMediaStorageDir() : mediaExtractDir;
        var prefsBuf = new byte[256 * 1024];
        PrezentBackupResult raw;
        string prefsJson;
        fixed (byte* p = prefsBuf)
        {
            PrezentNative.RestoreBackup(_core, srcBackupPath, extractDir, p, (nuint)prefsBuf.Length, out raw);
            prefsJson = Marshal.PtrToStringUTF8((nint)p) ?? "";
        }
        var summary = MapBackupResult(raw);
        if (summary.Ok)
        {
            ApplyPostRestoreReload();
        }
        return new BackupRestoreOutcome(summary, prefsJson);
    }

    public async Task<BackupRestoreOutcome> RestoreBackupAsync(string srcBackupPath, string? mediaExtractDir = null)
    {
        var extractDir = string.IsNullOrWhiteSpace(mediaExtractDir) ? GetMediaStorageDir() : mediaExtractDir;
        var (raw, prefsJson) = await RunNativeAsync(core =>
        {
            var prefsBuf = new byte[256 * 1024];
            unsafe
            {
                fixed (byte* p = prefsBuf)
                {
                    PrezentNative.RestoreBackup(core, srcBackupPath, extractDir, p, (nuint)prefsBuf.Length, out var r);
                    return (r, Marshal.PtrToStringUTF8((nint)p) ?? "");
                }
            }
        });
        var summary = MapBackupResult(raw);
        if (!_disposed && summary.Ok)
        {
            ApplyPostRestoreReload();
        }
        return new BackupRestoreOutcome(summary, prefsJson);
    }

    private void ApplyPostRestoreReload()
    {
        CurrentScheduleFilePath = "";
        CurrentScheduleDisplayName = "Current Service";
        SelectedItemId = "";
        SelectedSlides.Clear();
        RefreshAll();
        RefreshCcliUsage();
        RefreshStatus();
        PresentGpuFrame();
    }

    public ScheduleFileResultDto SaveScheduleFile(string destPath, string? scheduleNameOverride = null, bool includeMedia = false)
    {
        var nameToUse = string.IsNullOrWhiteSpace(scheduleNameOverride)
            ? Path.GetFileNameWithoutExtension(destPath)
            : scheduleNameOverride;
        PrezentNative.SaveScheduleFile(_core, destPath, nameToUse, includeMedia, out var raw);
        var res = MapScheduleFileResult(raw);
        if (res.Ok && !destPath.EndsWith(".pztpkg", StringComparison.OrdinalIgnoreCase))
        {
            CurrentScheduleFilePath = destPath;
            if (!string.IsNullOrWhiteSpace(res.ScheduleName)) CurrentScheduleDisplayName = res.ScheduleName;
        }
        return res;
    }

    public async Task<ScheduleFileResultDto> SaveScheduleFileAsync(string destPath, string? scheduleNameOverride = null, bool includeMedia = false)
    {
        var nameToUse = string.IsNullOrWhiteSpace(scheduleNameOverride)
            ? Path.GetFileNameWithoutExtension(destPath)
            : scheduleNameOverride;
        var raw = await RunNativeAsync(core =>
        {
            PrezentNative.SaveScheduleFile(core, destPath, nameToUse, includeMedia, out var r);
            return r;
        });
        var res = MapScheduleFileResult(raw);
        if (!_disposed && res.Ok && !destPath.EndsWith(".pztpkg", StringComparison.OrdinalIgnoreCase))
        {
            CurrentScheduleFilePath = destPath;
            if (!string.IsNullOrWhiteSpace(res.ScheduleName)) CurrentScheduleDisplayName = res.ScheduleName;
        }
        return res;
    }

    public ScheduleFileResultDto LoadScheduleFile(string srcPath, bool replaceExisting, string? mediaExtractDir = null)
    {
        var extractDir = string.IsNullOrWhiteSpace(mediaExtractDir) ? GetMediaStorageDir() : mediaExtractDir;
        PrezentNative.LoadScheduleFile(_core, srcPath, extractDir, replaceExisting, out var raw);
        var res = MapScheduleFileResult(raw);
        if (res.Ok) ApplyPostScheduleLoad(srcPath, replaceExisting, res);
        return res;
    }

    public async Task<ScheduleFileResultDto> LoadScheduleFileAsync(string srcPath, bool replaceExisting, string? mediaExtractDir = null)
    {
        var extractDir = string.IsNullOrWhiteSpace(mediaExtractDir) ? GetMediaStorageDir() : mediaExtractDir;
        var raw = await RunNativeAsync(core =>
        {
            PrezentNative.LoadScheduleFile(core, srcPath, extractDir, replaceExisting, out var r);
            return r;
        });
        var res = MapScheduleFileResult(raw);
        if (!_disposed && res.Ok) ApplyPostScheduleLoad(srcPath, replaceExisting, res);
        return res;
    }

    private void ApplyPostScheduleLoad(string srcPath, bool replaceExisting, ScheduleFileResultDto res)
    {
        if (replaceExisting && srcPath.EndsWith(".pztsched", StringComparison.OrdinalIgnoreCase))
        {
            CurrentScheduleFilePath = srcPath;
            if (!string.IsNullOrWhiteSpace(res.ScheduleName)) CurrentScheduleDisplayName = res.ScheduleName;
        }
        SearchLibrary("");
        RefreshSchedule();
        if (ScheduleItems.Count > 0)
        {
            SelectScheduleItem(ScheduleItems[0].ItemId);
        }
        else
        {
            SelectedItemId = "";
            SelectedSlides.Clear();
        }
    }

    public bool ClearSchedule()
    {
        if (PrezentNative.ClearSchedule(_core) != PrezentStatus.Ok) return false;
        CurrentScheduleFilePath = "";
        RefreshSchedule();
        SelectedItemId = "";
        SelectedSlides.Clear();
        return true;
    }

    public static string FormatMediaFileSize(string filePath)
    {
        if (string.IsNullOrWhiteSpace(filePath) || !File.Exists(filePath)) return "";
        long bytes = new FileInfo(filePath).Length;
        string[] units = ["B", "KB", "MB", "GB", "TB"];
        double v = bytes;
        int idx = 0;
        while (v >= 1024.0 && idx < units.Length - 1) { v /= 1024.0; idx++; }
        return idx == 0 ? $"{bytes} B" : $"{v:0.##} {units[idx]}";
    }

    public PrezentVideoPlaybackConfig GetVideoConfig()
    {
        if (_renderer != 0 && PrezentNative.RenderGetVideoConfig(_renderer, out var cfg) == PrezentStatus.Ok) return cfg;
        return new PrezentVideoPlaybackConfig { TargetRefreshHz = 0, HighQuality10Bit = 1, VsyncEnabled = 1, HwVideoDecode = 1, LowLatencyTripleBuffer = 1 };
    }

    public bool SetVideoConfig(PrezentVideoPlaybackConfig cfg) =>
        _renderer != 0 && PrezentNative.RenderSetVideoConfig(_renderer, in cfg) == PrezentStatus.Ok;

    public PrezentPlaybackTelemetry GetPlaybackTelemetry()
    {
        if (_renderer != 0 && PrezentNative.RenderGetPlaybackTelemetry(_renderer, out var t) == PrezentStatus.Ok) return t;
        return default;
    }

    public unsafe List<PrezentMidiDeviceInfo> ListMidiDevices()
    {
        var outList = new List<PrezentMidiDeviceInfo>();
        var buf = new PrezentMidiDeviceInfo[64];
        fixed (PrezentMidiDeviceInfo* p = buf)
        {
            int n = PrezentNative.MidiListDevices(_core, p, buf.Length);
            for (int i = 0; i < n; ++i) outList.Add(buf[i]);
        }
        return outList;
    }

    public PrezentMidiConfig GetMidiConfig()
    {
        PrezentNative.MidiGetConfig(_core, out var cfg);
        return cfg;
    }

    public bool SetMidiConfig(PrezentMidiConfig cfg) =>
        PrezentNative.MidiSetConfig(_core, in cfg) == PrezentStatus.Ok;

    public unsafe List<PrezentMidiMappingInfo> ListMidiMappings()
    {
        var outList = new List<PrezentMidiMappingInfo>();
        var buf = new PrezentMidiMappingInfo[64];
        fixed (PrezentMidiMappingInfo* p = buf)
        {
            int n = PrezentNative.MidiListMappings(_core, p, buf.Length);
            for (int i = 0; i < n; ++i) outList.Add(buf[i]);
        }
        return outList;
    }

    public void ResetMidiDefaults() => PrezentNative.MidiResetDefaultMap(_core);
    public void ArmMidiLearn(string actionId) => PrezentNative.MidiArmLearn(_core, actionId);

    public unsafe string GetArmedMidiLearn()
    {
        Span<byte> buf = stackalloc byte[64];
        fixed (byte* p = buf)
        {
            if (PrezentNative.MidiGetArmedLearn(_core, p, (nuint)buf.Length) == PrezentStatus.Ok)
                return Marshal.PtrToStringUTF8((nint)p) ?? "";
        }
        return "";
    }

    public bool ProcessIncomingMidi(byte statusByte, byte data1, byte data2)
    {
        bool ok = PrezentNative.MidiProcessIncoming(_core, statusByte, data1, data2) == PrezentStatus.Ok;
        SyncSnapshot();
        PresentGpuFrame();
        return ok;
    }

    public bool SendMidiMessage(byte messageKind, byte channel1To16, byte data1, byte data2) =>
        PrezentNative.MidiSendMessage(_core, messageKind, channel1To16, data1, data2) == PrezentStatus.Ok;

    public unsafe List<PrezentMidiLogItem> ListMidiLog()
    {
        var outList = new List<PrezentMidiLogItem>();
        var buf = new PrezentMidiLogItem[64];
        fixed (PrezentMidiLogItem* p = buf)
        {
            int n = PrezentNative.MidiListLog(_core, p, buf.Length);
            for (int i = 0; i < n; ++i) outList.Add(buf[i]);
        }
        return outList;
    }

    public unsafe List<PrezentDeckLinkDeviceInfo> ListDeckLinkDevices()
    {
        var outList = new List<PrezentDeckLinkDeviceInfo>();
        var buf = new PrezentDeckLinkDeviceInfo[16];
        fixed (PrezentDeckLinkDeviceInfo* p = buf)
        {
            int n = PrezentNative.DeckLinkListDevices(_core, p, buf.Length);
            for (int i = 0; i < n; ++i) outList.Add(buf[i]);
        }
        return outList;
    }

    public PrezentDeckLinkConfig GetDeckLinkConfig()
    {
        PrezentNative.DeckLinkGetConfig(_core, out var cfg);
        return cfg;
    }

    public bool SetDeckLinkConfig(PrezentDeckLinkConfig cfg) =>
        PrezentNative.DeckLinkSetConfig(_core, in cfg) == PrezentStatus.Ok;

    // The native side reads width * height * 4 bytes: a short buffer would be read past its end.
    private static bool IsRgbaBufferLargeEnough(byte[]? rgba, uint width, uint height) =>
        rgba is not null && width > 0 && height > 0 && (ulong)width * height * 4 <= (ulong)rgba.Length;

    public unsafe bool SubmitDeckLinkRgbaFrame(byte[] rgba, uint width, uint height)
    {
        if (!IsRgbaBufferLargeEnough(rgba, width, height)) return false;
        fixed (byte* p = rgba)
        {
            return PrezentNative.DeckLinkSubmitRgbaFrame(_core, p, width, height) == PrezentStatus.Ok;
        }
    }

    public static unsafe bool SplitDeckLinkAlphaKeyFill(
        byte[] rgba, uint width, uint height, bool premultipliedAlpha,
        out byte[] fillRgba, out byte[] keyRgba)
    {
        if (!IsRgbaBufferLargeEnough(rgba, width, height))
        {
            fillRgba = [];
            keyRgba = [];
            return false;
        }
        // Cannot overflow: the check above bounds it by rgba.Length, which is an int.
        int len = (int)((ulong)width * height * 4);
        fillRgba = new byte[len];
        keyRgba = new byte[len];
        fixed (byte* src = rgba)
        fixed (byte* dstFill = fillRgba)
        fixed (byte* dstKey = keyRgba)
        {
            return PrezentNative.DeckLinkSplitAlphaKeyFill(src, width, height, premultipliedAlpha, dstFill, (nuint)len, dstKey, (nuint)len) == PrezentStatus.Ok;
        }
    }

    public PrezentAtemConfig GetAtemConfig()
    {
        PrezentNative.AtemGetConfig(_core, out var cfg);
        return cfg;
    }

    public bool SetAtemConfig(PrezentAtemConfig cfg) =>
        PrezentNative.AtemSetConfig(_core, in cfg) == PrezentStatus.Ok;

    public bool SendAtemCommand(string commandKind, int param = 0) =>
        PrezentNative.AtemSendCommand(_core, commandKind, param) == PrezentStatus.Ok;

    public bool ConnectAtem() =>
        _core != 0 && PrezentNative.AtemConnect(_core) == PrezentStatus.Ok;

    public bool DisconnectAtem() =>
        _core != 0 && PrezentNative.AtemDisconnect(_core) == PrezentStatus.Ok;

    // ABI v13: Visual Theme Designer, Legal Copyright Overlay, Song Arrangements & Quick Inline Slide Edit
    public ObservableCollection<ThemeConfigDto> ThemeConfigs { get; } = [];
    public ObservableCollection<string> AvailableFonts { get; } = [];
    public ObservableCollection<SongArrangementDto> SelectedItemArrangements { get; } = [];
    public ObservableCollection<MasterSectionGroupDto> SelectedItemMasterGroups { get; } = [];

    private string _activeArrangementId = "";
    public string ActiveArrangementId
    {
        get => _activeArrangementId;
        private set { if (_activeArrangementId != value) { _activeArrangementId = value; OnPropertyChanged(); } }
    }

    private string _selectedItemThemeId = "";
    public string SelectedItemThemeId
    {
        get => _selectedItemThemeId;
        private set { if (_selectedItemThemeId != value) { _selectedItemThemeId = value; OnPropertyChanged(); } }
    }

    public unsafe void RefreshThemesAndFonts()
    {
        ThemeConfigs.Clear();
        var buf = new PrezentThemeConfig[64];
        fixed (PrezentThemeConfig* p = buf)
        {
            int n = PrezentNative.ListThemeConfigs(_core, p, buf.Length);
            for (int i = 0; i < n; ++i)
            {
                ThemeConfigs.Add(ToThemeDto(buf[i]));
            }
        }

        AvailableFonts.Clear();
        var fbuf = new byte[4096];
        fixed (byte* fp = fbuf)
        {
            if (PrezentNative.ListAvailableFonts(_core, fp, (nuint)fbuf.Length) == PrezentStatus.Ok)
            {
                var raw = Marshal.PtrToStringUTF8((nint)fp) ?? "";
                foreach (var line in raw.Split('\n', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
                {
                    AvailableFonts.Add(line);
                }
            }
        }
        if (AvailableFonts.Count == 0) AvailableFonts.Add("System Sans");
    }

    public unsafe string? SaveThemeConfig(ThemeConfigDto theme)
    {
        var c = ToNativeTheme(theme);
        Span<byte> outId = stackalloc byte[64];
        fixed (byte* p = outId)
        {
            if (PrezentNative.SaveThemeConfig(_core, in c, p, (nuint)outId.Length) == PrezentStatus.Ok)
            {
                var id = Marshal.PtrToStringUTF8((nint)p) ?? "";
                RefreshThemesAndFonts();
                SyncSnapshot();
                PresentGpuFrame();
                return id;
            }
        }
        return null;
    }

    public bool DeleteThemeConfig(string themeId)
    {
        if (PrezentNative.DeleteTheme(_core, themeId) != PrezentStatus.Ok) return false;
        if (SelectedItemThemeId == themeId) SelectedItemThemeId = "";
        RefreshThemesAndFonts();
        SyncSnapshot();
        PresentGpuFrame();
        return true;
    }

    public bool ApplyThemeToItem(string itemId, string themeId)
    {
        if (PrezentNative.ApplyThemeToItem(_core, itemId, themeId) != PrezentStatus.Ok) return false;
        if (SelectedItemId == itemId) SelectedItemThemeId = themeId;
        SyncSnapshot();
        PresentGpuFrame();
        return true;
    }

    public bool ApplyThemeToSchedule(string themeId)
    {
        if (PrezentNative.ApplyThemeToSchedule(_core, themeId) != PrezentStatus.Ok) return false;
        SelectedItemThemeId = themeId;
        SyncSnapshot();
        PresentGpuFrame();
        return true;
    }

    public unsafe string GetItemThemeId(string itemId)
    {
        if (string.IsNullOrEmpty(itemId)) return "";
        Span<byte> buf = stackalloc byte[64];
        fixed (byte* p = buf)
        {
            return PrezentNative.GetItemThemeId(_core, itemId, p, (nuint)buf.Length) == PrezentStatus.Ok
                ? Marshal.PtrToStringUTF8((nint)p) ?? ""
                : "";
        }
    }

    public unsafe byte[]? RenderThemePreviewRgba(ThemeConfigDto theme, string sampleText, string copyrightText, uint width = 640, uint height = 360)
    {
        if (width == 0 || height == 0 || width > 4096 || height > 4096) return null;
        var c = ToNativeTheme(theme);
        int len = checked((int)(width * height * 4));
        var rgba = new byte[len];
        fixed (byte* p = rgba)
        {
            if (PrezentNative.RenderThemePreviewRgba(_core, in c, sampleText ?? "", copyrightText ?? "", width, height, p, (nuint)len) == PrezentStatus.Ok)
            {
                return rgba;
            }
        }
        return null;
    }

    public CopyrightConfigDto GetCopyrightConfig()
    {
        if (PrezentNative.GetCopyrightConfig(_core, out var c) == PrezentStatus.Ok)
        {
            return new CopyrightConfigDto(
                c.Mode,
                c.FontSizeRatio,
                c.ShowTitle != 0,
                c.ShowAuthor != 0,
                c.ShowCopyright != 0,
                c.ShowCcli != 0,
                c.GetCcliLicenseNumber());
        }
        return new CopyrightConfigDto(PrezentCopyrightDisplayMode.FirstSlide, 0.022f, true, true, true, true, "");
    }

    public unsafe bool SetCopyrightConfig(CopyrightConfigDto cfg)
    {
        var c = new PrezentCopyrightConfig
        {
            Mode = cfg.Mode,
            FontSizeRatio = cfg.FontSizeRatio > 0.005f ? cfg.FontSizeRatio : 0.022f,
            ShowTitle = cfg.ShowTitle ? (byte)1 : (byte)0,
            ShowAuthor = cfg.ShowAuthor ? (byte)1 : (byte)0,
            ShowCopyright = cfg.ShowCopyright ? (byte)1 : (byte)0,
            ShowCcli = cfg.ShowCcli ? (byte)1 : (byte)0
        };
        WriteUtf8(cfg.CcliLicenseNumber ?? "", c.CcliLicenseNumber, 32);
        if (PrezentNative.SetCopyrightConfig(_core, in c) != PrezentStatus.Ok) return false;
        SyncSnapshot();
        PresentGpuFrame();
        return true;
    }

    public unsafe void RefreshArrangementsForSelectedItem()
    {
        SelectedItemArrangements.Clear();
        SelectedItemMasterGroups.Clear();
        ActiveArrangementId = "";
        SelectedItemThemeId = "";
        if (string.IsNullOrEmpty(SelectedItemId)) return;

        SelectedItemThemeId = GetItemThemeId(SelectedItemId);

        // Build distinct master section groups
        int masterCount = PrezentNative.GetItemSlideCount(_core, SelectedItemId);
        var seen = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
        var groups = new List<MasterSectionGroupDto>();
        Span<byte> labelBuf = stackalloc byte[64];
        Span<byte> colorBuf = stackalloc byte[16];
        Span<byte> textBuf = stackalloc byte[128];
        fixed (byte* lp = labelBuf)
        fixed (byte* cp = colorBuf)
        fixed (byte* tp = textBuf)
        {
            for (int i = 0; i < masterCount; ++i)
            {
                if (PrezentNative.GetItemSlideSummary(_core, SelectedItemId, i, lp, 64, cp, 16, tp, 128) == PrezentStatus.Ok)
                {
                    var lbl = (Marshal.PtrToStringUTF8((nint)lp) ?? "").Trim();
                    var col = Marshal.PtrToStringUTF8((nint)cp) ?? "#4F46E5";
                    if (string.IsNullOrEmpty(lbl)) continue;
                    if (seen.TryGetValue(lbl, out int idx))
                    {
                        var cur = groups[idx];
                        groups[idx] = cur with { SlideCount = cur.SlideCount + 1 };
                    }
                    else
                    {
                        seen[lbl] = groups.Count;
                        groups.Add(new MasterSectionGroupDto(lbl, col, 1));
                    }
                }
            }
        }
        foreach (var g in groups) SelectedItemMasterGroups.Add(g);

        var arrBuf = new PrezentArrangementInfo[32];
        fixed (PrezentArrangementInfo* ap = arrBuf)
        {
            int n = PrezentNative.ListItemArrangements(_core, SelectedItemId, ap, arrBuf.Length);
            for (int i = 0; i < n; ++i)
            {
                var csv = arrBuf[i].GetGroupSequenceCsv();
                var seq = csv.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
                SelectedItemArrangements.Add(new SongArrangementDto(
                    arrBuf[i].GetId(),
                    arrBuf[i].GetItemId(),
                    arrBuf[i].GetName(),
                    seq,
                    arrBuf[i].IsDefault != 0,
                    arrBuf[i].EffectiveSlideCount));
            }
        }

        Span<byte> activeBuf = stackalloc byte[64];
        fixed (byte* p = activeBuf)
        {
            if (PrezentNative.GetActiveItemArrangement(_core, SelectedItemId, p, (nuint)activeBuf.Length) == PrezentStatus.Ok)
            {
                ActiveArrangementId = Marshal.PtrToStringUTF8((nint)p) ?? "";
            }
        }
    }

    public unsafe string? SaveItemArrangement(string itemId, string arrangementId, string name, IEnumerable<string> groups, bool setAsDefault = true)
    {
        var csv = string.Join(",", groups.Select(g => g.Trim()).Where(g => !string.IsNullOrEmpty(g)));
        Span<byte> outId = stackalloc byte[64];
        fixed (byte* p = outId)
        {
            if (PrezentNative.SaveItemArrangement(_core, itemId, arrangementId ?? "", name, csv, setAsDefault, p, (nuint)outId.Length) == PrezentStatus.Ok)
            {
                var id = Marshal.PtrToStringUTF8((nint)p) ?? "";
                if (SelectedItemId == itemId)
                {
                    ReloadSlides(itemId, SelectedSlides);
                    RefreshArrangementsForSelectedItem();
                }
                if (LiveItemId == itemId) ReloadSlides(itemId, LiveSlides);
                SyncSnapshot();
                PresentGpuFrame();
                return id;
            }
        }
        return null;
    }

    public bool DeleteItemArrangement(string arrangementId)
    {
        if (PrezentNative.DeleteItemArrangement(_core, arrangementId) != PrezentStatus.Ok) return false;
        if (!string.IsNullOrEmpty(SelectedItemId))
        {
            ReloadSlides(SelectedItemId, SelectedSlides);
            RefreshArrangementsForSelectedItem();
        }
        if (!string.IsNullOrEmpty(LiveItemId)) ReloadSlides(LiveItemId, LiveSlides);
        SyncSnapshot();
        PresentGpuFrame();
        return true;
    }

    public bool SetActiveItemArrangement(string itemId, string arrangementId)
    {
        if (PrezentNative.SetActiveItemArrangement(_core, itemId, arrangementId ?? "") != PrezentStatus.Ok) return false;
        if (SelectedItemId == itemId)
        {
            ActiveArrangementId = arrangementId ?? "";
            ReloadSlides(itemId, SelectedSlides);
            RefreshArrangementsForSelectedItem();
        }
        if (LiveItemId == itemId) ReloadSlides(itemId, LiveSlides);
        SyncSnapshot();
        PresentGpuFrame();
        return true;
    }

    public bool UpdateSlideDetails(string itemId, int masterSlideIndex, string plainText, string groupLabel, string groupColor, string notes)
    {
        if (PrezentNative.UpdateSlideDetails(_core, itemId, masterSlideIndex, plainText, groupLabel ?? "", groupColor ?? "", notes ?? "") != PrezentStatus.Ok)
            return false;
        if (SelectedItemId == itemId)
        {
            ReloadSlides(itemId, SelectedSlides);
            RefreshArrangementsForSelectedItem();
        }
        if (LiveItemId == itemId) ReloadSlides(itemId, LiveSlides);
        SyncSnapshot();
        PresentGpuFrame();
        return true;
    }

    public bool InsertSlide(string itemId, int insertAtMasterIndex, string groupLabel, string groupColor, string plainText, string notes = "")
    {
        if (PrezentNative.InsertSlide(_core, itemId, insertAtMasterIndex, groupLabel ?? "", groupColor ?? "#4F46E5", plainText ?? "", notes ?? "") != PrezentStatus.Ok)
            return false;
        if (SelectedItemId == itemId)
        {
            ReloadSlides(itemId, SelectedSlides);
            RefreshArrangementsForSelectedItem();
        }
        if (LiveItemId == itemId) ReloadSlides(itemId, LiveSlides);
        SyncSnapshot();
        PresentGpuFrame();
        return true;
    }

    public bool DeleteSlide(string itemId, int masterSlideIndex)
    {
        if (PrezentNative.DeleteSlide(_core, itemId, masterSlideIndex) != PrezentStatus.Ok) return false;
        if (SelectedItemId == itemId)
        {
            ReloadSlides(itemId, SelectedSlides);
            RefreshArrangementsForSelectedItem();
        }
        if (LiveItemId == itemId) ReloadSlides(itemId, LiveSlides);
        SyncSnapshot();
        PresentGpuFrame();
        return true;
    }

    private static ThemeConfigDto ToThemeDto(PrezentThemeConfig c) => new()
    {
        Id = c.GetId(),
        Name = c.GetName(),
        LayoutStyle = c.LayoutStyle,
        TextAlign = c.TextAlign,
        VerticalAlign = c.VerticalAlign,
        FontWeight = c.FontWeight,
        FontSizeRatio = c.FontSizeRatio,
        LineSpacingRatio = c.LineSpacingRatio,
        BoxX = c.BoxX,
        BoxY = c.BoxY,
        BoxW = c.BoxW,
        BoxH = c.BoxH,
        OutlineWidth = c.OutlineWidth,
        ShadowOffsetX = c.ShadowOffsetX,
        ShadowOffsetY = c.ShadowOffsetY,
        TransparentBg = c.TransparentBg != 0,
        DrawShadow = c.DrawShadow != 0,
        Uppercase = c.Uppercase != 0,
        FontFamily = c.GetFontFamily(),
        TextColor = c.GetTextColor(),
        OutlineColor = c.GetOutlineColor(),
        ShadowColor = c.GetShadowColor(),
        ScrimColor = c.GetScrimColor(),
        BackgroundColor = c.GetBackgroundColor(),
        BackgroundMediaPath = c.GetBackgroundMediaPath(),
        SecondaryFontSizeRatio = c.SecondaryFontSizeRatio > 0.005f ? c.SecondaryFontSizeRatio : 0.044f,
        SecondaryTextColor = string.IsNullOrWhiteSpace(c.GetSecondaryTextColor()) ? "#67E8F9" : c.GetSecondaryTextColor()
    };

    private static unsafe PrezentThemeConfig ToNativeTheme(ThemeConfigDto d)
    {
        var c = new PrezentThemeConfig
        {
            LayoutStyle = d.LayoutStyle,
            TextAlign = d.TextAlign,
            VerticalAlign = d.VerticalAlign,
            FontWeight = d.FontWeight,
            FontSizeRatio = d.FontSizeRatio,
            LineSpacingRatio = d.LineSpacingRatio,
            BoxX = d.BoxX,
            BoxY = d.BoxY,
            BoxW = d.BoxW,
            BoxH = d.BoxH,
            OutlineWidth = d.OutlineWidth,
            ShadowOffsetX = d.ShadowOffsetX,
            ShadowOffsetY = d.ShadowOffsetY,
            TransparentBg = d.TransparentBg ? (byte)1 : (byte)0,
            DrawShadow = d.DrawShadow ? (byte)1 : (byte)0,
            Uppercase = d.Uppercase ? (byte)1 : (byte)0,
            SecondaryFontSizeRatio = d.SecondaryFontSizeRatio > 0.005f ? d.SecondaryFontSizeRatio : 0.044f
        };
        WriteUtf8(d.Id ?? "", c.Id, 64);
        WriteUtf8(d.Name ?? "", c.Name, 128);
        WriteUtf8(d.FontFamily ?? "System Sans", c.FontFamily, 64);
        WriteUtf8(d.TextColor ?? "#F8FAFC", c.TextColor, 16);
        WriteUtf8(d.OutlineColor ?? "#000000", c.OutlineColor, 16);
        WriteUtf8(d.ShadowColor ?? "#000000B8", c.ShadowColor, 16);
        WriteUtf8(d.ScrimColor ?? "#00000000", c.ScrimColor, 16);
        WriteUtf8(d.BackgroundColor ?? "#0B0D12", c.BackgroundColor, 16);
        WriteUtf8(d.BackgroundMediaPath ?? "", c.BackgroundMediaPath, 512);
        WriteUtf8(string.IsNullOrWhiteSpace(d.SecondaryTextColor) ? "#67E8F9" : d.SecondaryTextColor, c.SecondaryTextColor, 16);
        return c;
    }

    private static unsafe void WriteUtf8(string value, byte* dst, int cap)
    {
        for (int i = 0; i < cap; ++i) dst[i] = 0;
        if (string.IsNullOrEmpty(value) || cap <= 1) return;
        var bytes = System.Text.Encoding.UTF8.GetBytes(value);
        int n = Math.Min(bytes.Length, cap - 1);
        for (int i = 0; i < n; ++i) dst[i] = bytes[i];
    }

    // ---- Phase B (ABI v14): Simultaneous Multi-Output Screens, Native Stage Display, Foreground Media & Auto-Advance ----

    public unsafe void LoadScreenDisplayAssignments()
    {
        if (_core == 0) return;
        foreach (var def in LogicalOutputDefinitions)
        {
            if (PrezentNative.GetScreenDisplayAssignment(_core, def.Id, out int idx) == PrezentStatus.Ok)
            {
                _screenDisplayAssignments[def.Id] = idx;
            }
            else
            {
                _screenDisplayAssignments[def.Id] = -1;
            }
        }
        OnPropertyChanged(nameof(ScreenDisplayAssignments));

        if (_renderer != 0)
        {
            Span<byte> buf = stackalloc byte[64];
            fixed (byte* p = buf)
            {
                if (PrezentNative.RenderGetNdiScreenId(_renderer, p, (nuint)buf.Length) == PrezentStatus.Ok)
                {
                    var s = Marshal.PtrToStringUTF8((nint)p) ?? "";
                    if (!string.IsNullOrEmpty(s)) NdiSourceScreenId = s;
                }
            }
        }
        RefreshActiveScreenOutputs();
        RefreshMediaTransportState();
    }

    public int GetScreenDisplayAssignment(string screenId)
    {
        if (_screenDisplayAssignments.TryGetValue(screenId, out int cached)) return cached;
        if (_core != 0 && PrezentNative.GetScreenDisplayAssignment(_core, screenId, out int idx) == PrezentStatus.Ok)
        {
            _screenDisplayAssignments[screenId] = idx;
            return idx;
        }
        return -1;
    }

    public bool AssignScreenToDisplay(string screenId, int displayIndex, bool reopenIfLive = true)
    {
        if (_core == 0 || string.IsNullOrEmpty(screenId)) return false;
        if (PrezentNative.SetScreenDisplayAssignment(_core, screenId, displayIndex) != PrezentStatus.Ok)
            return false;
        _screenDisplayAssignments[screenId] = displayIndex;
        OnPropertyChanged(nameof(ScreenDisplayAssignments));

        if (reopenIfLive && ActiveScreenOutputs.Any(o => o.ScreenId == screenId && o.IsOpen))
        {
            if (displayIndex < -1) CloseScreenOutput(screenId);
            else OpenScreenOutput(screenId, displayIndex);
        }
        return true;
    }

    public unsafe void RefreshActiveScreenOutputs()
    {
        if (_renderer == 0)
        {
            if (ActiveScreenOutputs.Count > 0) ActiveScreenOutputs.Clear();
            return;
        }
        var buf = new PrezentScreenOutputInfo[16];
        var next = new List<ActiveScreenOutputDto>();
        fixed (PrezentScreenOutputInfo* p = buf)
        {
            int n = Math.Min(PrezentNative.RenderListActiveOutputs(_renderer, p, buf.Length), buf.Length);
            for (int i = 0; i < n; ++i)
            {
                next.Add(new ActiveScreenOutputDto(
                    buf[i].GetScreenId(),
                    buf[i].GetRole(),
                    buf[i].DisplayIndex,
                    buf[i].DisplayId,
                    buf[i].Width,
                    buf[i].Height,
                    buf[i].IsOpen != 0,
                    buf[i].DisplayConnected != 0,
                    buf[i].IsOnPrimary != 0,
                    buf[i].GetDisplayName()));
            }
        }
        bool same = next.Count == ActiveScreenOutputs.Count;
        if (same)
        {
            for (int i = 0; i < next.Count; ++i)
            {
                if (next[i] != ActiveScreenOutputs[i]) { same = false; break; }
            }
        }
        if (!same)
        {
            ActiveScreenOutputs.Clear();
            foreach (var item in next) ActiveScreenOutputs.Add(item);
        }
    }

    public bool OpenScreenOutput(string screenId, int? displayIndex = null, string? role = null)
    {
        if (_renderer == 0 || string.IsNullOrEmpty(screenId))
        {
            Notice = "The graphics engine has not started yet.";
            return false;
        }
        int targetIdx = displayIndex ?? GetScreenDisplayAssignment(screenId);
        var resolvedRole = role ?? LogicalOutputDefinitions.FirstOrDefault(d => d.Id == screenId)?.Role ?? "audience";
        var rc = PrezentNative.RenderOpenScreenOutput(_renderer, screenId, targetIdx, resolvedRole);
        if (rc == PrezentStatus.Ok)
        {
            PresentGpuFrame();
            RefreshStatus();
            return true;
        }
        if (rc == PrezentStatus.NotFound)
        {
            Notice = $"Could not open {screenId}: connect an external display or pick a monitor in Screens.";
        }
        else
        {
            Notice = $"Could not open {screenId} output ({rc}).";
        }
        RefreshStatus();
        return false;
    }

    public void CloseScreenOutput(string screenId)
    {
        if (_renderer == 0 || string.IsNullOrEmpty(screenId)) return;
        PrezentNative.RenderCloseScreenOutput(_renderer, screenId);
        RefreshStatus();
    }

    public void ToggleScreenOutput(string screenId)
    {
        if (ActiveScreenOutputs.Any(o => o.ScreenId == screenId && o.IsOpen))
            CloseScreenOutput(screenId);
        else
            OpenScreenOutput(screenId);
    }

    public void CloseAllScreenOutputs()
    {
        if (_renderer == 0) return;
        PrezentNative.RenderCloseAllScreenOutputs(_renderer);
        RefreshStatus();
    }

    public int OpenAllAssignedScreenOutputs()
    {
        if (_renderer == 0) return 0;
        var displays = ListDisplays();
        int opened = 0;
        foreach (var def in LogicalOutputDefinitions)
        {
            int assigned = GetScreenDisplayAssignment(def.Id);
            if (assigned > 0 && assigned < displays.Count)
            {
                if (OpenScreenOutput(def.Id, assigned, def.Role)) opened++;
            }
            else if (def.Id == "screen_main" && assigned == -1 && displays.Count > 1)
            {
                if (OpenScreenOutput(def.Id, -1, def.Role)) opened++;
            }
        }
        if (opened == 0 && displays.Count <= 1)
        {
            Notice = "Connect one or more external HDMI/DisplayPort displays to enable multi-screen outputs.";
        }
        return opened;
    }

    public bool SetNdiSourceScreen(string screenId)
    {
        if (string.IsNullOrEmpty(screenId)) return false;
        NdiSourceScreenId = screenId;
        if (_renderer != 0)
        {
            var ok = PrezentNative.RenderSetNdiScreenId(_renderer, screenId) == PrezentStatus.Ok;
            if (ok) PresentGpuFrame();
            return ok;
        }
        return true;
    }

    public bool SetActiveMedia(string path, bool isForeground, PrezentMediaEndAction endAction = PrezentMediaEndAction.Hold)
    {
        if (_core == 0) return false;
        if (PrezentNative.SetActiveMediaEx(_core, path ?? "", isForeground, endAction) != PrezentStatus.Ok)
            return false;
        SyncSnapshot();
        PresentGpuFrame();
        RefreshMediaTransportState();
        return true;
    }

    public void RefreshMediaTransportState()
    {
        if (_renderer == 0) return;
        if (PrezentNative.RenderGetMediaTransportState(_renderer, out var st) == PrezentStatus.Ok)
        {
            MediaTransport = new MediaTransportDto(
                st.HasMedia != 0,
                st.IsVideo != 0,
                st.IsPlaying != 0,
                st.IsForeground != 0,
                st.IsLooping != 0,
                st.IsMuted != 0,
                (PrezentMediaEndAction)Math.Clamp((int)st.EndAction, 0, 2),
                st.PositionSec,
                st.DurationSec,
                st.TrimInSec,
                st.TrimOutSec,
                st.Volume,
                st.GetMediaPath());
        }
    }

    public void MediaPlay()
    {
        if (_renderer == 0) return;
        PrezentNative.RenderMediaPlay(_renderer);
        PresentGpuFrame();
        RefreshMediaTransportState();
    }

    public void MediaPause()
    {
        if (_renderer == 0) return;
        PrezentNative.RenderMediaPause(_renderer);
        RefreshMediaTransportState();
    }

    public void MediaTogglePlayPause()
    {
        if (MediaTransport.IsPlaying) MediaPause();
        else MediaPlay();
    }

    public void MediaRestart()
    {
        MediaSeek(MediaTransport.TrimInSec);
        MediaPlay();
    }

    public void MediaSeek(double seconds)
    {
        if (_renderer == 0) return;
        PrezentNative.RenderMediaSeek(_renderer, Math.Max(0.0, seconds));
        PresentGpuFrame();
        RefreshMediaTransportState();
    }

    public void MediaStep(double deltaSeconds) =>
        MediaSeek(Math.Max(0.0, MediaTransport.PositionSec + deltaSeconds));

    public void MediaSetVolume(float volume0To1)
    {
        if (_renderer == 0) return;
        PrezentNative.RenderMediaSetVolume(_renderer, Math.Clamp(volume0To1, 0f, 1f));
        RefreshMediaTransportState();
    }

    public void MediaSetMuted(bool muted)
    {
        if (_renderer == 0) return;
        PrezentNative.RenderMediaSetMuted(_renderer, muted);
        RefreshMediaTransportState();
    }

    public void MediaSetLoop(bool loopEnabled)
    {
        if (_renderer == 0) return;
        PrezentNative.RenderMediaSetLoop(_renderer, loopEnabled);
        RefreshMediaTransportState();
    }

    public void MediaSetTrim(double inSec, double outSec)
    {
        if (_renderer == 0) return;
        PrezentNative.RenderMediaSetTrim(_renderer, inSec, outSec);
        RefreshMediaTransportState();
    }

    public void MediaSetEndAction(PrezentMediaEndAction endAction)
    {
        if (_renderer == 0) return;
        PrezentNative.RenderMediaSetEndAction(_renderer, (byte)Math.Clamp((int)endAction, 0, 2));
        RefreshMediaTransportState();
    }

    public bool SetSlideAutoAdvance(string itemId, int masterSlideIndex, int seconds)
    {
        if (_core == 0 || string.IsNullOrEmpty(itemId)) return false;
        if (PrezentNative.SetSlideAutoAdvance(_core, itemId, masterSlideIndex, Math.Clamp(seconds, 0, 3600)) != PrezentStatus.Ok)
            return false;
        SyncSnapshot();
        return true;
    }

    public int GetSlideAutoAdvance(string itemId, int masterSlideIndex)
    {
        if (_core == 0 || string.IsNullOrEmpty(itemId)) return 0;
        return PrezentNative.GetSlideAutoAdvance(_core, itemId, masterSlideIndex, out int sec) == PrezentStatus.Ok
            ? sec
            : 0;
    }

    public unsafe byte[]? RenderStageDisplayBitmap(uint width, uint height)
    {
        if (_core == 0 || width == 0 || height == 0) return null;
        var rgba = new byte[checked((int)(width * height * 4))];
        fixed (byte* p = rgba)
        {
            if (PrezentNative.RenderStageDisplayBitmap(_core, width, height, p, (nuint)rgba.Length) == PrezentStatus.Ok)
                return rgba;
        }
        return null;
    }

    // ---- ABI v15 (Phase C / Tier 2): Live Screen Preview RGBA, Multi-Bus Audio & Worship Pads, Live PCO OAuth2 & Service Intervals ----

    public ObservableCollection<ServiceIntervalDto> ServiceIntervals { get; } = [];
    public ObservableCollection<PcoServiceTypeDto> PcoServiceTypes { get; } = [];
    public ObservableCollection<PcoPlanSummaryDto> PcoUpcomingPlans { get; } = [];

    private WorshipPadDto _worshipPad = WorshipPadDto.Inactive;
    public WorshipPadDto WorshipPad
    {
        get => _worshipPad;
        private set { if (_worshipPad != value) { _worshipPad = value; OnPropertyChanged(); } }
    }

    private int _audioOutputDelayMs;
    public int AudioOutputDelayMs
    {
        get => _audioOutputDelayMs;
        private set { if (_audioOutputDelayMs != value) { _audioOutputDelayMs = value; OnPropertyChanged(); } }
    }

    private int _streamAudioDelayMs;
    /// <summary>Delay (0..500 ms) of the audio embedded in the NDI program feed; separate from the room delay.</summary>
    public int StreamAudioDelayMs
    {
        get => _streamAudioDelayMs;
        private set { if (_streamAudioDelayMs != value) { _streamAudioDelayMs = value; OnPropertyChanged(); } }
    }

    private bool _audioNdiEmbed;
    public bool AudioNdiEmbed
    {
        get => _audioNdiEmbed;
        private set { if (_audioNdiEmbed != value) { _audioNdiEmbed = value; OnPropertyChanged(); } }
    }

    private bool _isPcoConnected;
    public bool IsPcoConnected
    {
        get => _isPcoConnected;
        private set { if (_isPcoConnected != value) { _isPcoConnected = value; OnPropertyChanged(); } }
    }

    private string _pcoStatusMessage = "Not connected";
    public string PcoStatusMessage
    {
        get => _pcoStatusMessage;
        private set { if (_pcoStatusMessage != value) { _pcoStatusMessage = value; OnPropertyChanged(); } }
    }

    private string? _cachedPcoAccessToken;
    private string? _cachedPcoRefreshToken;

    public unsafe byte[]? RenderScreenPreviewRgba(string screenId, bool isPreviewDeck, uint width, uint height)
    {
        if (_core == 0 || width == 0 || height == 0) return null;
        var rgba = new byte[checked((int)(width * height * 4))];
        fixed (byte* p = rgba)
        {
            if (PrezentNative.RenderScreenPreviewRgba(_core, screenId ?? "screen_main", isPreviewDeck, width, height, p, (nuint)rgba.Length) == PrezentStatus.Ok)
                return rgba;
        }
        return null;
    }

    public bool UpdateAudioBus(string busId, int channelStart, int channelCount, float gainDb, bool muted)
    {
        if (_core == 0 || string.IsNullOrWhiteSpace(busId)) return false;
        if (PrezentNative.UpdateAudioBus(_core, busId, channelStart, channelCount, gainDb, muted) != PrezentStatus.Ok)
            return false;
        RefreshPhase3();
        return true;
    }

    public bool SetAudioOutputDelayMs(int delayMs)
    {
        if (_core == 0) return false;
        int clamped = Math.Clamp(delayMs, 0, 500);
        if (PrezentNative.SetAudioOutputDelayMs(_core, clamped) != PrezentStatus.Ok) return false;
        AudioOutputDelayMs = PrezentNative.GetAudioOutputDelayMs(_core);
        return true;
    }

    public bool SetStreamAudioDelayMs(int delayMs)
    {
        if (_core == 0) return false;
        int clamped = Math.Clamp(delayMs, 0, 500);
        if (PrezentNative.SetStreamAudioDelayMs(_core, clamped) != PrezentStatus.Ok) return false;
        StreamAudioDelayMs = PrezentNative.GetStreamAudioDelayMs(_core);
        return true;
    }

    // ---- Per-screen picture delay ----

    /// <summary>The picture delay setting (0..500 ms) of one screen.</summary>
    public int GetScreenVideoDelayMs(string screenId) =>
        _core == 0 || string.IsNullOrWhiteSpace(screenId) ? 0 : PrezentNative.GetScreenVideoDelayMs(_core, screenId);

    public bool SetScreenVideoDelayMs(string screenId, int delayMs)
    {
        if (_core == 0 || string.IsNullOrWhiteSpace(screenId)) return false;
        if (PrezentNative.SetScreenVideoDelayMs(_core, screenId, Math.Clamp(delayMs, 0, 500)) != PrezentStatus.Ok) return false;
        PresentGpuFrame();   // the renderer sizes its frame ring on the next present
        return true;
    }

    /// <summary>The delay the renderer really applies to that screen: whole display frames, possibly capped by
    /// video memory; 0 when the screen is not open or the delay is off.</summary>
    public int GetEffectiveVideoDelayMs(string screenId) =>
        _renderer == 0 || string.IsNullOrWhiteSpace(screenId) ? 0 : PrezentNative.RenderGetEffectiveVideoDelayMs(_renderer, screenId);

    // ---- Automatic A/V sync measurement ----

    /// <summary>Cameras first, then microphones. Empty when the platform has none (or no Media Foundation).</summary>
    public static unsafe IReadOnlyList<CaptureDeviceDto> ListCaptureDevices()
    {
        int total = PrezentNative.RenderListCaptureDevices(null, 0);
        if (total <= 0) return Array.Empty<CaptureDeviceDto>();
        var buf = new PrezentCaptureDeviceInfo[Math.Min(total, 64)];
        int n;
        fixed (PrezentCaptureDeviceInfo* p = buf)
        {
            n = PrezentNative.RenderListCaptureDevices(p, buf.Length);
        }
        var list = new List<CaptureDeviceDto>(Math.Min(n, buf.Length));
        for (int i = 0; i < Math.Min(n, buf.Length); i++)
        {
            var id = buf[i].GetUniqueId();
            if (id.Length == 0) continue;
            list.Add(new CaptureDeviceDto(id, buf[i].GetName(), buf[i].IsVideo != 0));
        }
        return list;
    }

    /// <summary>Starts a measurement on a screen showing the A/V sync test. NotFound: the test is not showing
    /// there (or is blacked out), or a device is unknown. Io: a device could not be opened (busy, or blocked
    /// by the Windows camera / microphone privacy settings).</summary>
    public PrezentStatus StartAvSyncMeasurement(string screenId, string cameraId, string microphoneId, int beats = 0)
    {
        if (_renderer == 0) return PrezentStatus.InvalidArg;
        if (string.IsNullOrWhiteSpace(screenId) || string.IsNullOrEmpty(cameraId) || string.IsNullOrEmpty(microphoneId))
            return PrezentStatus.InvalidArg;
        var st = PrezentNative.RenderStartAvSyncMeasurement(_renderer, screenId, cameraId, microphoneId, beats);
        if (st == PrezentStatus.Ok) PresentGpuFrame();
        return st;
    }

    public void CancelAvSyncMeasurement()
    {
        if (_renderer != 0) PrezentNative.RenderCancelAvSyncMeasurement(_renderer);
    }

    /// <summary>Progress / result of the measurement; null when there is no renderer or the call fails.</summary>
    public PrezentAvSyncMeasurement? GetAvSyncMeasurement()
    {
        if (_renderer == 0) return null;
        return PrezentNative.RenderGetAvSyncMeasurement(_renderer, out var m) == PrezentStatus.Ok ? m : null;
    }

    /// <summary>Applies a finished measurement: room audio delay and that screen's picture delay.</summary>
    public bool ApplyAvSyncMeasurement(string screenId, PrezentAvSyncMeasurement result)
    {
        if (result.MeasureState != PrezentAvSyncMeasureState.Done) return false;
        var audioOk = SetAudioOutputDelayMs(result.SuggestedAudioDelayMs);
        var videoOk = SetScreenVideoDelayMs(screenId, result.SuggestedVideoDelayMs);
        return audioOk && videoOk;
    }

    public bool SetAudioNdiEmbed(bool enabled)
    {
        if (_core == 0) return false;
        if (PrezentNative.SetAudioNdiEmbed(_core, enabled) != PrezentStatus.Ok) return false;
        AudioNdiEmbed = PrezentNative.GetAudioNdiEmbed(_core);
        return true;
    }

    public void RefreshWorshipPadState()
    {
        if (_core == 0) return;
        if (PrezentNative.GetWorshipPadState(_core, out var st) == PrezentStatus.Ok)
        {
            WorshipPad = new WorshipPadDto(
                st.Active != 0,
                st.GetKeyName(),
                st.Volume,
                st.CrossfadeMs,
                st.GetBusId());
        }
    }

    public bool StartWorshipPad(string keyName, float volume = 0.55f, int crossfadeMs = 2000, string busId = "bus_foh")
    {
        if (_core == 0 || string.IsNullOrWhiteSpace(keyName)) return false;
        if (PrezentNative.StartWorshipPad(_core, keyName, Math.Clamp(volume, 0.0f, 1.0f), Math.Clamp(crossfadeMs, 0, 10000), string.IsNullOrWhiteSpace(busId) ? "bus_foh" : busId) != PrezentStatus.Ok)
            return false;
        RefreshWorshipPadState();
        return true;
    }

    public bool StopWorshipPad(int fadeMs = 1500)
    {
        if (_core == 0) return false;
        if (PrezentNative.StopWorshipPad(_core, Math.Clamp(fadeMs, 0, 10000)) != PrezentStatus.Ok) return false;
        RefreshWorshipPadState();
        return true;
    }

    public bool SetWorshipPadVolume(float volume)
    {
        float clamped = Math.Clamp(volume, 0.0f, 1.0f);
        if (WorshipPad.Active)
            return StartWorshipPad(WorshipPad.KeyName, clamped, 120, WorshipPad.BusId);
        WorshipPad = WorshipPad with { Volume = clamped };
        return true;
    }

    public unsafe float[]? RenderWorshipPadPcm(int frames, int sampleRate = 48000)
    {
        if (_core == 0 || frames <= 0 || sampleRate <= 0) return null;
        var samples = new float[checked(frames * 2)];
        fixed (float* p = samples)
        {
            if (PrezentNative.RenderWorshipPadPcm(_core, p, frames, sampleRate) == PrezentStatus.Ok)
                return samples;
        }
        return null;
    }

    public unsafe PcoPkceDto? GeneratePcoPkce()
    {
        var vBuf = stackalloc byte[128];
        var cBuf = stackalloc byte[128];
        var sBuf = stackalloc byte[128];
        if (PrezentNative.PcoGeneratePkce(vBuf, 128, cBuf, 128, sBuf, 128) != PrezentStatus.Ok)
            return null;
        return new PcoPkceDto(
            Marshal.PtrToStringUTF8((nint)vBuf) ?? "",
            Marshal.PtrToStringUTF8((nint)cBuf) ?? "",
            Marshal.PtrToStringUTF8((nint)sBuf) ?? "");
    }

    public bool StartPcoOAuthListener(string expectedState, out ushort boundPort)
    {
        boundPort = 0;
        if (_core == 0 || string.IsNullOrWhiteSpace(expectedState)) return false;
        return PrezentNative.PcoStartOAuthListener(_core, expectedState, out boundPort) == PrezentStatus.Ok;
    }

    public unsafe bool PollPcoOAuthCode(out string code)
    {
        code = "";
        if (_core == 0) return false;
        var buf = stackalloc byte[512];
        if (PrezentNative.PcoPollOAuthCode(_core, buf, 512, out byte ready) == PrezentStatus.Ok && ready != 0)
        {
            code = Marshal.PtrToStringUTF8((nint)buf) ?? "";
            return !string.IsNullOrEmpty(code);
        }
        return false;
    }

    public void StopPcoOAuthListener()
    {
        if (_core != 0) PrezentNative.PcoStopOAuthListener(_core);
    }

    public unsafe List<PcoServiceTypeDto> ParsePcoServiceTypesJson(string json)
    {
        var list = new List<PcoServiceTypeDto>();
        if (string.IsNullOrWhiteSpace(json)) return list;
        var bytes = Encoding.UTF8.GetBytes(json);
        var buf = new PrezentPcoServiceType[64];
        fixed (byte* jp = bytes)
        fixed (PrezentPcoServiceType* tp = buf)
        {
            int n = PrezentNative.PcoParseServiceTypesJson(jp, (nuint)bytes.Length, tp, buf.Length);
            for (int i = 0; i < n; ++i)
                list.Add(new PcoServiceTypeDto(buf[i].GetId(), buf[i].GetName()));
        }
        return list;
    }

    public unsafe List<PcoPlanSummaryDto> ParsePcoPlansJson(string serviceTypeId, string json)
    {
        var list = new List<PcoPlanSummaryDto>();
        if (string.IsNullOrWhiteSpace(json)) return list;
        var bytes = Encoding.UTF8.GetBytes(json);
        var buf = new PrezentPcoPlanSummary[64];
        fixed (byte* jp = bytes)
        fixed (PrezentPcoPlanSummary* pp = buf)
        {
            int n = PrezentNative.PcoParsePlansJson(serviceTypeId ?? "", jp, (nuint)bytes.Length, pp, buf.Length);
            for (int i = 0; i < n; ++i)
                list.Add(new PcoPlanSummaryDto(buf[i].GetId(), buf[i].GetServiceTypeId(), buf[i].GetTitle(), buf[i].GetDates(), buf[i].GetSortDate()));
        }
        return list;
    }

    private static string GetPcoTokenFilePath()
    {
        var root = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
        if (string.IsNullOrWhiteSpace(root)) root = Path.GetTempPath();
        return Path.Combine(root, "Prezent", "pco_oauth_dpapi.bin");
    }

    private static unsafe byte[]? DpapiProtect(byte[] plain)
    {
        if (!OperatingSystem.IsWindows()) return null;
        fixed (byte* ptr = plain)
        {
            var input = new PrezentNative.WinDataBlob { cbData = plain.Length, pbData = (nint)ptr };
            PrezentNative.WinDataBlob output = default;
            if (!PrezentNative.CryptProtectData(&input, "Prezent PCO OAuth", 0, 0, 0, 0x01 /* CRYPTPROTECT_UI_FORBIDDEN */, &output))
                return null;
            try
            {
                var result = new byte[output.cbData];
                Marshal.Copy(output.pbData, result, 0, output.cbData);
                return result;
            }
            finally
            {
                if (output.pbData != 0) PrezentNative.LocalFree(output.pbData);
            }
        }
    }

    private static unsafe byte[]? DpapiUnprotect(byte[] encrypted)
    {
        if (!OperatingSystem.IsWindows()) return null;
        fixed (byte* ptr = encrypted)
        {
            var input = new PrezentNative.WinDataBlob { cbData = encrypted.Length, pbData = (nint)ptr };
            PrezentNative.WinDataBlob output = default;
            if (!PrezentNative.CryptUnprotectData(&input, 0, 0, 0, 0, 0x01 /* CRYPTPROTECT_UI_FORBIDDEN */, &output))
                return null;
            try
            {
                var result = new byte[output.cbData];
                Marshal.Copy(output.pbData, result, 0, output.cbData);
                return result;
            }
            finally
            {
                if (output.pbData != 0) PrezentNative.LocalFree(output.pbData);
            }
        }
    }

    public void SavePcoTokens(string accessToken, string? refreshToken = null)
    {
        _cachedPcoAccessToken = accessToken;
        _cachedPcoRefreshToken = refreshToken;
        IsPcoConnected = !string.IsNullOrWhiteSpace(accessToken);
        PcoStatusMessage = IsPcoConnected ? "Connected to Planning Center Services" : "Not connected";
        if (OperatingSystem.IsWindows() && !string.IsNullOrWhiteSpace(accessToken))
        {
            try
            {
                var json = JsonSerializer.Serialize(new { access_token = accessToken, refresh_token = refreshToken ?? "" });
                var protectedBytes = DpapiProtect(Encoding.UTF8.GetBytes(json));
                if (protectedBytes is not null)
                {
                    var path = GetPcoTokenFilePath();
                    Directory.CreateDirectory(Path.GetDirectoryName(path)!);
                    File.WriteAllBytes(path, protectedBytes);
                }
            }
            catch { }
        }
    }

    public string? LoadPcoAccessToken()
    {
        if (!string.IsNullOrWhiteSpace(_cachedPcoAccessToken)) return _cachedPcoAccessToken;
        if (!OperatingSystem.IsWindows()) return null;
        try
        {
            var path = GetPcoTokenFilePath();
            if (!File.Exists(path)) return null;
            var plain = DpapiUnprotect(File.ReadAllBytes(path));
            if (plain is null) return null;
            using var doc = JsonDocument.Parse(plain);
            if (doc.RootElement.TryGetProperty("access_token", out var at))
                _cachedPcoAccessToken = at.GetString();
            if (doc.RootElement.TryGetProperty("refresh_token", out var rt))
                _cachedPcoRefreshToken = rt.GetString();
            IsPcoConnected = !string.IsNullOrWhiteSpace(_cachedPcoAccessToken);
            if (IsPcoConnected) PcoStatusMessage = "Connected to Planning Center Services";
            return _cachedPcoAccessToken;
        }
        catch
        {
            return null;
        }
    }

    public void DisconnectPco()
    {
        StopPcoOAuthListener();
        _cachedPcoAccessToken = null;
        _cachedPcoRefreshToken = null;
        IsPcoConnected = false;
        PcoServiceTypes.Clear();
        PcoUpcomingPlans.Clear();
        PcoStatusMessage = "Disconnected from Planning Center";
        if (OperatingSystem.IsWindows())
        {
            try
            {
                var path = GetPcoTokenFilePath();
                if (File.Exists(path)) File.Delete(path);
            }
            catch { }
        }
    }

    public async Task<bool> ExchangePcoAuthorizationCodeAsync(string clientId, string code, string codeVerifier, string redirectUri)
    {
        if (string.IsNullOrWhiteSpace(clientId) || string.IsNullOrWhiteSpace(code))
        {
            PcoStatusMessage = "Missing OAuth client ID or authorization code.";
            return false;
        }
        try
        {
            using var content = new FormUrlEncodedContent(new Dictionary<string, string>
            {
                ["grant_type"] = "authorization_code",
                ["code"] = code,
                ["client_id"] = clientId.Trim(),
                ["code_verifier"] = codeVerifier,
                ["redirect_uri"] = redirectUri
            });
            using var resp = await SharedHttp.PostAsync("https://api.planningcenteronline.com/oauth/token", content);
            var body = await resp.Content.ReadAsStringAsync();
            if (!resp.IsSuccessStatusCode)
            {
                PcoStatusMessage = $"Planning Center OAuth token exchange failed (HTTP {(int)resp.StatusCode}).";
                return false;
            }
            using var doc = JsonDocument.Parse(body);
            if (!doc.RootElement.TryGetProperty("access_token", out var at) || string.IsNullOrWhiteSpace(at.GetString()))
            {
                PcoStatusMessage = "Planning Center OAuth response did not include an access token.";
                return false;
            }
            string? refresh = doc.RootElement.TryGetProperty("refresh_token", out var rt) ? rt.GetString() : null;
            SavePcoTokens(at.GetString()!, refresh);
            await FetchPcoServiceTypesAsync();
            return true;
        }
        catch (Exception ex)
        {
            PcoStatusMessage = $"Planning Center sign-in error: {ex.Message}";
            return false;
        }
    }

    public async Task<bool> FetchPcoServiceTypesAsync()
    {
        var token = LoadPcoAccessToken();
        if (string.IsNullOrWhiteSpace(token))
        {
            PcoStatusMessage = "Sign in to Planning Center first.";
            return false;
        }
        try
        {
            using var req = new HttpRequestMessage(HttpMethod.Get, "https://api.planningcenteronline.com/services/v2/service_types?per_page=50");
            req.Headers.Authorization = new System.Net.Http.Headers.AuthenticationHeaderValue("Bearer", token);
            using var resp = await SharedHttp.SendAsync(req);
            var body = await resp.Content.ReadAsStringAsync();
            if (!resp.IsSuccessStatusCode)
            {
                PcoStatusMessage = $"Could not fetch PCO service types (HTTP {(int)resp.StatusCode}).";
                return false;
            }
            var parsed = ParsePcoServiceTypesJson(body);
            PcoServiceTypes.Clear();
            foreach (var st in parsed) PcoServiceTypes.Add(st);
            PcoStatusMessage = $"Loaded {parsed.Count} service type(s) from Planning Center.";
            if (parsed.Count > 0)
                await FetchPcoPlansAsync(parsed[0].Id);
            return true;
        }
        catch (Exception ex)
        {
            PcoStatusMessage = $"PCO service types error: {ex.Message}";
            return false;
        }
    }

    public async Task<bool> FetchPcoPlansAsync(string serviceTypeId)
    {
        var token = LoadPcoAccessToken();
        if (string.IsNullOrWhiteSpace(token) || string.IsNullOrWhiteSpace(serviceTypeId)) return false;
        try
        {
            using var req = new HttpRequestMessage(HttpMethod.Get,
                $"https://api.planningcenteronline.com/services/v2/service_types/{Uri.EscapeDataString(serviceTypeId)}/plans?filter=future&order=sort_date&per_page=25");
            req.Headers.Authorization = new System.Net.Http.Headers.AuthenticationHeaderValue("Bearer", token);
            using var resp = await SharedHttp.SendAsync(req);
            var body = await resp.Content.ReadAsStringAsync();
            if (!resp.IsSuccessStatusCode)
            {
                PcoStatusMessage = $"Could not fetch PCO plans (HTTP {(int)resp.StatusCode}).";
                return false;
            }
            var parsed = ParsePcoPlansJson(serviceTypeId, body);
            PcoUpcomingPlans.Clear();
            foreach (var p in parsed) PcoUpcomingPlans.Add(p);
            PcoStatusMessage = $"Loaded {parsed.Count} upcoming plan(s).";
            return true;
        }
        catch (Exception ex)
        {
            PcoStatusMessage = $"PCO plans error: {ex.Message}";
            return false;
        }
    }

    public async Task<PrezentPcoSyncResult> ImportPcoPlanAsync(string serviceTypeId, string planId)
    {
        var token = LoadPcoAccessToken();
        if (string.IsNullOrWhiteSpace(token) || string.IsNullOrWhiteSpace(serviceTypeId) || string.IsNullOrWhiteSpace(planId))
        {
            PcoStatusMessage = "Sign in and select a Planning Center plan first.";
            return default;
        }
        try
        {
            using var req = new HttpRequestMessage(HttpMethod.Get,
                $"https://api.planningcenteronline.com/services/v2/service_types/{Uri.EscapeDataString(serviceTypeId)}/plans/{Uri.EscapeDataString(planId)}/items?include=song,arrangement&per_page=100");
            req.Headers.Authorization = new System.Net.Http.Headers.AuthenticationHeaderValue("Bearer", token);
            using var resp = await SharedHttp.SendAsync(req);
            var body = await resp.Content.ReadAsStringAsync();
            if (!resp.IsSuccessStatusCode)
            {
                PcoStatusMessage = $"Failed to download PCO plan items (HTTP {(int)resp.StatusCode}).";
                return default;
            }
            var res = ImportPcoPlanJson(body);
            PcoStatusMessage = res.GetMessage();
            if (res.Ok != 0) Notice = PcoStatusMessage;
            return res;
        }
        catch (Exception ex)
        {
            PcoStatusMessage = $"PCO plan import error: {ex.Message}";
            return default;
        }
    }

    public unsafe void RefreshServiceIntervals()
    {
        ServiceIntervals.Clear();
        if (_core == 0) return;
        var buf = new PrezentServiceInterval[64];
        fixed (PrezentServiceInterval* p = buf)
        {
            int n = PrezentNative.ListServiceIntervals(_core, p, buf.Length);
            for (int i = 0; i < n; ++i)
            {
                ServiceIntervals.Add(new ServiceIntervalDto(
                    buf[i].GetId(),
                    buf[i].GetName(),
                    buf[i].Weekday,
                    buf[i].Hour24,
                    buf[i].Minute,
                    buf[i].Enabled != 0,
                    buf[i].GetActionKind(),
                    buf[i].GetTargetId()));
            }
        }
    }

    public unsafe string? SaveServiceInterval(ServiceIntervalDto interval)
    {
        if (_core == 0) return null;
        var c = new PrezentServiceInterval
        {
            Weekday = interval.Weekday,
            Hour24 = Math.Clamp(interval.Hour24, 0, 23),
            Minute = Math.Clamp(interval.Minute, 0, 59),
            Enabled = interval.Enabled ? (byte)1 : (byte)0
        };
        c.SetId(interval.Id);
        c.SetName(interval.Name);
        c.SetActionKind(interval.ActionKind);
        c.SetTargetId(interval.TargetId);
        var outId = stackalloc byte[64];
        if (PrezentNative.SaveServiceInterval(_core, in c, outId, 64) != PrezentStatus.Ok)
            return null;
        RefreshServiceIntervals();
        return Marshal.PtrToStringUTF8((nint)outId) ?? "";
    }

    public bool DeleteServiceInterval(string intervalId)
    {
        if (_core == 0 || string.IsNullOrWhiteSpace(intervalId)) return false;
        if (PrezentNative.DeleteServiceInterval(_core, intervalId) != PrezentStatus.Ok) return false;
        RefreshServiceIntervals();
        return true;
    }

    private void RefreshPhaseCState()
    {
        if (_core == 0) return;
        AudioOutputDelayMs = PrezentNative.GetAudioOutputDelayMs(_core);
        StreamAudioDelayMs = PrezentNative.GetStreamAudioDelayMs(_core);
        AudioNdiEmbed = PrezentNative.GetAudioNdiEmbed(_core);
        RefreshWorshipPadState();
        RefreshServiceIntervals();
        _ = LoadPcoAccessToken();
    }

    private void RefreshAll()
    {
        WorkspaceMode = PrezentNative.GetWorkspaceMode(_core);
        RefreshSchedule();
        SearchLibrary("");
        RefreshBibleTranslations();
        RefreshPhase3();
        RefreshThemesAndFonts();
        LoadScreenDisplayAssignments();
        RefreshPhaseCState();
        RefreshPhaseDState();
        SyncSnapshot();
        if (string.IsNullOrEmpty(SelectedItemId) && ScheduleItems.Count > 0)
        {
            SelectScheduleItem(ScheduleItems[0].ItemId);
        }
        else if (!string.IsNullOrEmpty(SelectedItemId))
        {
            ReloadSlides(SelectedItemId, SelectedSlides);
            RefreshArrangementsForSelectedItem();
        }
    }

    private unsafe void RefreshSchedule()
    {
        ScheduleItems.Clear();
        int count = PrezentNative.GetScheduleItemCount(_core);
        Span<byte> idBuf = stackalloc byte[64];
        Span<byte> titleBuf = stackalloc byte[256];
        Span<byte> kindBuf = stackalloc byte[32];

        fixed (byte* idPtr = idBuf)
        fixed (byte* titlePtr = titleBuf)
        fixed (byte* kindPtr = kindBuf)
        {
            for (int i = 0; i < count; ++i)
            {
                if (PrezentNative.GetScheduleItemSummary(
                        _core, i,
                        idPtr, (nuint)idBuf.Length,
                        titlePtr, (nuint)titleBuf.Length,
                        kindPtr, (nuint)kindBuf.Length) == PrezentStatus.Ok)
                {
                    ScheduleItems.Add(new ScheduleItemDto(
                        Marshal.PtrToStringUTF8((nint)idPtr) ?? "",
                        Marshal.PtrToStringUTF8((nint)titlePtr) ?? "",
                        Marshal.PtrToStringUTF8((nint)kindPtr) ?? "",
                        i
                    ));
                }
            }
        }
    }

    private unsafe void ReloadSlides(string itemId, ObservableCollection<SlideDto> target)
    {
        target.Clear();
        if (string.IsNullOrEmpty(itemId)) return;

        var effBuf = new PrezentEffectiveSlideInfo[256];
        fixed (PrezentEffectiveSlideInfo* ep = effBuf)
        {
            int effCount = PrezentNative.ListEffectiveSlides(_core, itemId, ep, effBuf.Length);
            if (effCount > 0)
            {
                for (int i = 0; i < effCount; ++i)
                {
                    target.Add(new SlideDto(
                        itemId,
                        effBuf[i].EffectiveIndex,
                        effBuf[i].GetGroupLabel(),
                        effBuf[i].GetGroupColor(),
                        effBuf[i].GetText(),
                        effBuf[i].MasterSlideIndex,
                        effBuf[i].GetNotes(),
                        effBuf[i].GetBackgroundMediaPath(),
                        effBuf[i].GetSecondaryText(),
                        effBuf[i].GetChordsText(),
                        (PrezentTransitionKind)effBuf[i].TransitionKind,
                        effBuf[i].HasTransitionOverride != 0,
                        effBuf[i].TransitionDurationMs));
                }
                return;
            }
        }

        int count = PrezentNative.GetItemSlideCount(_core, itemId);
        Span<byte> labelBuf = stackalloc byte[64];
        Span<byte> colorBuf = stackalloc byte[16];
        Span<byte> textBuf = stackalloc byte[2048];

        fixed (byte* labelPtr = labelBuf)
        fixed (byte* colorPtr = colorBuf)
        fixed (byte* textPtr = textBuf)
        {
            for (int i = 0; i < count; ++i)
            {
                if (PrezentNative.GetItemSlideSummary(
                        _core, itemId, i,
                        labelPtr, (nuint)labelBuf.Length,
                        colorPtr, (nuint)colorBuf.Length,
                        textPtr, (nuint)textBuf.Length) == PrezentStatus.Ok)
                {
                    target.Add(new SlideDto(
                        itemId,
                        i,
                        Marshal.PtrToStringUTF8((nint)labelPtr) ?? "",
                        Marshal.PtrToStringUTF8((nint)colorPtr) ?? "#4F46E5",
                        Marshal.PtrToStringUTF8((nint)textPtr) ?? "",
                        i
                    ));
                }
            }
        }
    }

    private void SyncSnapshot()
    {
        if (PrezentNative.GetRenderSnapshot(_core, out var snap) == PrezentStatus.Ok)
        {
            var prevLiveItemId = LiveItemId;
            var newLiveItemId = snap.GetLiveItemId();
            LiveItemId = newLiveItemId;
            LiveSlideIndex = snap.LiveSlideIndex;
            LiveSlideText = snap.GetLiveSlideText();
            LiveReference = snap.GetLiveReference();
            ActiveMediaPath = snap.GetActiveMediaPath();
            PreviewSlideText = snap.GetPreviewSlideText();
            IsBlackout = snap.IsBlackout;
            IsLogoActive = snap.IsLogoActive;
            IsMaskEnabled = snap.MaskEnabled;
            LiveAutoAdvanceSeconds = snap.LiveAutoAdvanceSeconds;
            LiveSecondaryText = snap.GetLiveSecondaryText();
            if (newLiveItemId != prevLiveItemId || (LiveSlides.Count == 0 && !string.IsNullOrEmpty(newLiveItemId)))
            {
                ReloadSlides(LiveItemId, LiveSlides);
            }
            RefreshUndoRedoState();
        }
    }

    // ---- ABI v16 (Phase D / Tier 3 & Tier 4): Bilingual, Watch Folders, Undo/Redo, Stage Layout Editor, Transitions, LAN Sync, Captions, Chords, Booth Lock & Pre-Flight ----

    public ObservableCollection<WatchFolderDto> WatchFolders { get; } = [];
    public ObservableCollection<MediaAssetDto> MediaAssets { get; } = [];
    public ObservableCollection<PreflightCheckDto> PreflightChecks { get; } = [];

    private readonly List<FileSystemWatcher> _folderWatchers = [];
    private string _lastSyncDeltaIso = "";

    private PrezentTransitionKind _transitionKind = PrezentTransitionKind.Dissolve;
    public PrezentTransitionKind TransitionKind
    {
        get => _transitionKind;
        private set { if (_transitionKind != value) { _transitionKind = value; OnPropertyChanged(); } }
    }

    private string _liveSecondaryText = "";
    public string LiveSecondaryText
    {
        get => _liveSecondaryText;
        private set { if (_liveSecondaryText != value) { _liveSecondaryText = value; OnPropertyChanged(); } }
    }

    private bool _canUndo;
    public bool CanUndo
    {
        get => _canUndo;
        private set { if (_canUndo != value) { _canUndo = value; OnPropertyChanged(); } }
    }

    private bool _canRedo;
    public bool CanRedo
    {
        get => _canRedo;
        private set { if (_canRedo != value) { _canRedo = value; OnPropertyChanged(); } }
    }

    private string _undoLabel = "";
    public string UndoLabel
    {
        get => _undoLabel;
        private set { if (_undoLabel != value) { _undoLabel = value; OnPropertyChanged(); } }
    }

    private string _redoLabel = "";
    public string RedoLabel
    {
        get => _redoLabel;
        private set { if (_redoLabel != value) { _redoLabel = value; OnPropertyChanged(); } }
    }

    private StageLayoutConfigDto _stageLayout = new();
    public StageLayoutConfigDto StageLayout
    {
        get => _stageLayout;
        private set { _stageLayout = value; OnPropertyChanged(); }
    }

    private SyncConfigDto _syncConfig = SyncConfigDto.Default;
    public SyncConfigDto SyncConfig
    {
        get => _syncConfig;
        private set { if (_syncConfig != value) { _syncConfig = value; OnPropertyChanged(); } }
    }

    private bool _isBoothLocked;
    public bool IsBoothLocked
    {
        get => _isBoothLocked;
        private set { if (_isBoothLocked != value) { _isBoothLocked = value; OnPropertyChanged(); } }
    }

    private bool _boothLockHasPin;
    public bool BoothLockHasPin
    {
        get => _boothLockHasPin;
        private set { if (_boothLockHasPin != value) { _boothLockHasPin = value; OnPropertyChanged(); } }
    }

    public void RefreshPhaseDState()
    {
        if (_core == 0) return;
        TransitionKind = PrezentNative.GetTransitionKind(_core);
        RefreshUndoRedoState();
        RefreshStageLayout();
        RefreshWatchFolders(rebuildWatchers: false);
        RefreshMediaAssets();
        RefreshSyncConfig();
        RefreshBoothLockStatus();
    }

    public bool UpdateSlideBilingualAndChords(string itemId, int masterSlideIndex, string secondaryText, string chordsText)
    {
        if (_core == 0 || string.IsNullOrEmpty(itemId)) return false;
        if (PrezentNative.UpdateSlideBilingualAndChords(_core, itemId, masterSlideIndex, secondaryText ?? "", chordsText ?? "") != PrezentStatus.Ok)
            return false;
        if (SelectedItemId == itemId) ReloadSlides(itemId, SelectedSlides);
        if (LiveItemId == itemId) ReloadSlides(itemId, LiveSlides);
        SyncSnapshot();
        PresentGpuFrame();
        return true;
    }

    public unsafe string TransposeChordPro(string chordpro, int semitones, bool nashvilleMode = false, string songKey = "")
    {
        var buf = new byte[4096];
        fixed (byte* p = buf)
        {
            if (PrezentNative.TransposeChordPro(chordpro ?? "", semitones, nashvilleMode, songKey ?? "", p, (nuint)buf.Length) == PrezentStatus.Ok)
                return Marshal.PtrToStringUTF8((nint)p) ?? chordpro ?? "";
        }
        return chordpro ?? "";
    }

    public unsafe void RefreshWatchFolders(bool rebuildWatchers = false)
    {
        if (_core == 0) return;
        WatchFolders.Clear();
        var buf = new PrezentWatchFolderInfo[64];
        fixed (PrezentWatchFolderInfo* fp = buf)
        {
            int n = PrezentNative.ListWatchFolders(_core, fp, buf.Length);
            for (int i = 0; i < n; ++i)
            {
                WatchFolders.Add(new WatchFolderDto(
                    buf[i].GetId(),
                    buf[i].GetFolderPath(),
                    buf[i].GetLabel(),
                    buf[i].GetDefaultTag(),
                    buf[i].Enabled != 0,
                    buf[i].ItemCount));
            }
        }
        if (rebuildWatchers) RebuildFolderWatchers();
    }

    public unsafe string? AddWatchFolder(string folderPath, string label = "", string defaultTag = "Motion")
    {
        if (_core == 0 || string.IsNullOrWhiteSpace(folderPath)) return null;
        Span<byte> outId = stackalloc byte[64];
        fixed (byte* p = outId)
        {
            if (PrezentNative.AddWatchFolder(_core, folderPath, label ?? "", string.IsNullOrWhiteSpace(defaultTag) ? "Motion" : defaultTag, p, (nuint)outId.Length) == PrezentStatus.Ok)
            {
                var id = Marshal.PtrToStringUTF8((nint)p) ?? "";
                ScanWatchFolders();
                RebuildFolderWatchers();
                return id;
            }
        }
        return null;
    }

    public bool RemoveWatchFolder(string folderId)
    {
        if (_core == 0 || string.IsNullOrWhiteSpace(folderId)) return false;
        if (PrezentNative.RemoveWatchFolder(_core, folderId) != PrezentStatus.Ok) return false;
        RefreshWatchFolders(rebuildWatchers: true);
        RefreshMediaAssets();
        return true;
    }

    public int ScanWatchFolders()
    {
        if (_core == 0) return 0;
        if (PrezentNative.ScanWatchFolders(_core, out int total) == PrezentStatus.Ok)
        {
            RefreshWatchFolders();
            RefreshMediaAssets();
            return total;
        }
        return 0;
    }

    public unsafe void RefreshMediaAssets(string tagFilter = "", string query = "")
    {
        if (_core == 0) return;
        MediaAssets.Clear();
        var buf = new PrezentMediaAssetInfo[256];
        fixed (PrezentMediaAssetInfo* ap = buf)
        {
            int n = PrezentNative.ListMediaAssets(_core, tagFilter ?? "", query ?? "", ap, buf.Length);
            for (int i = 0; i < n; ++i)
            {
                MediaAssets.Add(new MediaAssetDto(
                    buf[i].GetId(),
                    buf[i].GetFilePath(),
                    buf[i].GetFolderId(),
                    buf[i].GetTitle(),
                    buf[i].GetMediaKind(),
                    buf[i].GetTag(),
                    buf[i].FileSizeBytes,
                    buf[i].MtimeSec));
            }
        }
    }

    public bool SetMediaAssetTag(string assetId, string tag)
    {
        if (_core == 0 || string.IsNullOrWhiteSpace(assetId)) return false;
        if (PrezentNative.SetMediaAssetTag(_core, assetId, tag ?? "Motion") != PrezentStatus.Ok) return false;
        RefreshMediaAssets();
        return true;
    }

    private void StopFolderWatchers()
    {
        foreach (var w in _folderWatchers)
        {
            try { w.EnableRaisingEvents = false; w.Dispose(); } catch { }
        }
        _folderWatchers.Clear();
    }

    private void RebuildFolderWatchers()
    {
        StopFolderWatchers();
        foreach (var f in WatchFolders)
        {
            if (!f.Enabled || !Directory.Exists(f.FolderPath)) continue;
            try
            {
                var w = new FileSystemWatcher(f.FolderPath)
                {
                    IncludeSubdirectories = true,
                    NotifyFilter = NotifyFilters.FileName | NotifyFilters.LastWrite | NotifyFilters.Size,
                    EnableRaisingEvents = true
                };
                w.Created += (_, _) => { try { PrezentNative.ScanWatchFolders(_core, out _); } catch { } };
                w.Deleted += (_, _) => { try { PrezentNative.ScanWatchFolders(_core, out _); } catch { } };
                w.Renamed += (_, _) => { try { PrezentNative.ScanWatchFolders(_core, out _); } catch { } };
                _folderWatchers.Add(w);
            }
            catch { }
        }
    }

    public unsafe void RefreshUndoRedoState()
    {
        if (_core == 0) return;
        CanUndo = PrezentNative.CanUndo(_core);
        CanRedo = PrezentNative.CanRedo(_core);
        Span<byte> uBuf = stackalloc byte[128];
        Span<byte> rBuf = stackalloc byte[128];
        fixed (byte* up = uBuf)
        fixed (byte* rp = rBuf)
        {
            UndoLabel = CanUndo && PrezentNative.GetUndoLabel(_core, up, (nuint)uBuf.Length) == PrezentStatus.Ok
                ? Marshal.PtrToStringUTF8((nint)up) ?? ""
                : "";
            RedoLabel = CanRedo && PrezentNative.GetRedoLabel(_core, rp, (nuint)rBuf.Length) == PrezentStatus.Ok
                ? Marshal.PtrToStringUTF8((nint)rp) ?? ""
                : "";
        }
    }

    public unsafe string? PerformUndo()
    {
        if (_core == 0 || !CanUndo) return null;
        Span<byte> buf = stackalloc byte[128];
        fixed (byte* p = buf)
        {
            if (PrezentNative.Undo(_core, p, (nuint)buf.Length) == PrezentStatus.Ok)
            {
                var lbl = Marshal.PtrToStringUTF8((nint)p) ?? "";
                RefreshSchedule();
                RefreshThemesAndFonts();
                if (!string.IsNullOrEmpty(SelectedItemId)) ReloadSlides(SelectedItemId, SelectedSlides);
                if (!string.IsNullOrEmpty(LiveItemId)) ReloadSlides(LiveItemId, LiveSlides);
                SyncSnapshot();
                PresentGpuFrame();
                return lbl;
            }
        }
        return null;
    }

    public unsafe string? PerformRedo()
    {
        if (_core == 0 || !CanRedo) return null;
        Span<byte> buf = stackalloc byte[128];
        fixed (byte* p = buf)
        {
            if (PrezentNative.Redo(_core, p, (nuint)buf.Length) == PrezentStatus.Ok)
            {
                var lbl = Marshal.PtrToStringUTF8((nint)p) ?? "";
                RefreshSchedule();
                RefreshThemesAndFonts();
                if (!string.IsNullOrEmpty(SelectedItemId)) ReloadSlides(SelectedItemId, SelectedSlides);
                if (!string.IsNullOrEmpty(LiveItemId)) ReloadSlides(LiveItemId, LiveSlides);
                SyncSnapshot();
                PresentGpuFrame();
                return lbl;
            }
        }
        return null;
    }

    public void RefreshStageLayout()
    {
        if (_core == 0) return;
        if (PrezentNative.GetActiveStageLayout(_core, out var cfg) != PrezentStatus.Ok) return;
        var dto = new StageLayoutConfigDto
        {
            Id = cfg.GetId(),
            Name = cfg.GetName(),
            IsActive = cfg.IsActive != 0
        };
        int count = Math.Clamp(cfg.WidgetCount, 0, 8);
        for (int i = 0; i < count; ++i)
        {
            var w = cfg.GetWidget(i);
            dto.Widgets.Add(new StageWidgetRectDto
            {
                WidgetId = w.GetWidgetId(),
                Visible = w.Visible != 0,
                X = w.X,
                Y = w.Y,
                W = w.W,
                H = w.H,
                FontScale = w.FontScale > 0.1f ? w.FontScale : 1.0f,
                ColorHex = string.IsNullOrWhiteSpace(w.GetColor()) ? "#F8FAFC" : w.GetColor()
            });
        }
        StageLayout = dto;
    }

    public bool SaveStageLayout(StageLayoutConfigDto dto)
    {
        if (_core == 0 || dto is null) return false;
        var cfg = new PrezentStageLayoutConfig
        {
            IsActive = 1,
            WidgetCount = Math.Min(8, dto.Widgets.Count)
        };
        cfg.SetId(string.IsNullOrWhiteSpace(dto.Id) ? "stage_default" : dto.Id);
        cfg.SetName(string.IsNullOrWhiteSpace(dto.Name) ? "Custom Stage Layout" : dto.Name);
        for (int i = 0; i < cfg.WidgetCount; ++i)
        {
            var m = dto.Widgets[i];
            var w = new PrezentStageWidgetRect
            {
                Visible = m.Visible ? (byte)1 : (byte)0,
                X = Math.Clamp(m.X, 0f, 0.95f),
                Y = Math.Clamp(m.Y, 0f, 0.95f),
                W = Math.Clamp(m.W, 0.05f, 1.0f),
                H = Math.Clamp(m.H, 0.01f, 1.0f),
                FontScale = Math.Clamp(m.FontScale, 0.5f, 2.5f)
            };
            w.SetWidgetId(m.WidgetId);
            w.SetColor(string.IsNullOrWhiteSpace(m.ColorHex) ? "#F8FAFC" : m.ColorHex);
            cfg.SetWidget(i, w);
        }
        if (PrezentNative.SaveStageLayout(_core, in cfg) != PrezentStatus.Ok) return false;
        RefreshStageLayout();
        PresentGpuFrame();
        return true;
    }

    public bool ResetStageLayoutToDefault()
    {
        if (_core == 0) return false;
        if (PrezentNative.ResetStageLayoutDefault(_core) != PrezentStatus.Ok) return false;
        RefreshStageLayout();
        PresentGpuFrame();
        return true;
    }

    public bool SetTransitionKind(PrezentTransitionKind kind)
    {
        if (_core == 0) return false;
        if (PrezentNative.SetTransitionKind(_core, kind) != PrezentStatus.Ok) return false;
        TransitionKind = PrezentNative.GetTransitionKind(_core);
        SyncSnapshot();
        PresentGpuFrame();
        return true;
    }

    public bool SetSlideTransition(string itemId, int masterSlideIndex, bool hasOverride, PrezentTransitionKind kind, uint durationMs)
    {
        if (_core == 0 || string.IsNullOrWhiteSpace(itemId)) return false;
        if (PrezentNative.SetSlideTransition(_core, itemId, masterSlideIndex, hasOverride, kind, Math.Min(5000u, durationMs)) != PrezentStatus.Ok)
            return false;
        if (SelectedItemId == itemId) ReloadSlides(itemId, SelectedSlides);
        if (LiveItemId == itemId) ReloadSlides(itemId, LiveSlides);
        SyncSnapshot();
        return true;
    }

    public void RefreshSyncConfig()
    {
        if (_core == 0) return;
        if (PrezentNative.SyncGetConfig(_core, out var cfg) == PrezentStatus.Ok)
        {
            SyncConfig = new SyncConfigDto(
                (PrezentSyncRole)cfg.Role,
                cfg.MirrorLiveCues != 0,
                cfg.SyncLibraryDeltas != 0,
                cfg.GetLeaderUrl(),
                cfg.GetAccessToken(),
                cfg.GetLastStatus());
        }
    }

    public bool SaveSyncConfig(SyncConfigDto dto)
    {
        if (_core == 0) return false;
        var cfg = new PrezentSyncConfig
        {
            Role = (int)dto.Role,
            MirrorLiveCues = dto.MirrorLiveCues ? (byte)1 : (byte)0,
            SyncLibraryDeltas = dto.SyncLibraryDeltas ? (byte)1 : (byte)0
        };
        cfg.SetLeaderUrl(dto.LeaderUrl?.Trim() ?? "");
        cfg.SetAccessToken(dto.AccessToken?.Trim() ?? "");
        cfg.SetLastStatus(dto.LastStatus ?? "Configured");
        if (PrezentNative.SyncSetConfig(_core, in cfg) != PrezentStatus.Ok) return false;
        RefreshSyncConfig();
        return true;
    }

    public unsafe string ExportLeaderSyncStateJson()
    {
        if (_core == 0) return "{}";
        var buf = new byte[16384];
        fixed (byte* p = buf)
        {
            if (PrezentNative.SyncExportLeaderStateJson(_core, p, (nuint)buf.Length) == PrezentStatus.Ok)
                return Marshal.PtrToStringUTF8((nint)p) ?? "{}";
        }
        return "{}";
    }

    public unsafe bool ApplyLeaderSyncStateJson(string json)
    {
        if (_core == 0 || string.IsNullOrWhiteSpace(json)) return false;
        var bytes = Encoding.UTF8.GetBytes(json);
        fixed (byte* p = bytes)
        {
            if (PrezentNative.SyncApplyLeaderStateJson(_core, p, (nuint)bytes.Length) == PrezentStatus.Ok)
            {
                SyncSnapshot();
                PresentGpuFrame();
                return true;
            }
        }
        return false;
    }

    public unsafe string ExportSyncDeltaJson(string sinceIso = "")
    {
        if (_core == 0) return "{}";
        var buf = new byte[2 * 1024 * 1024];
        fixed (byte* p = buf)
        {
            if (PrezentNative.SyncExportDeltaJson(_core, sinceIso ?? "", p, (nuint)buf.Length) == PrezentStatus.Ok)
                return Marshal.PtrToStringUTF8((nint)p) ?? "{}";
        }
        return "{}";
    }

    public unsafe SyncDeltaResultDto ImportSyncDeltaJson(string json)
    {
        if (_core == 0 || string.IsNullOrWhiteSpace(json))
            return new SyncDeltaResultDto(false, 0, 0, "Empty sync payload.");
        var bytes = Encoding.UTF8.GetBytes(json);
        fixed (byte* p = bytes)
        {
            if (PrezentNative.SyncImportDeltaJson(_core, p, (nuint)bytes.Length, out var res) == PrezentStatus.Ok)
            {
                if (res.Ok != 0)
                {
                    SearchLibrary("");
                    RefreshSchedule();
                    SyncSnapshot();
                }
                return new SyncDeltaResultDto(res.Ok != 0, res.ItemsMerged, res.ScheduleItemsSynced, res.GetMessage());
            }
        }
        return new SyncDeltaResultDto(false, 0, 0, "Failed to import sync delta.");
    }

    public async Task<bool> PollLeaderStateOnceAsync()
    {
        var cfg = SyncConfig;
        if (_core == 0 || cfg.Role != PrezentSyncRole.Follower || !cfg.MirrorLiveCues || string.IsNullOrWhiteSpace(cfg.LeaderUrl))
            return false;
        try
        {
            var baseUrl = cfg.LeaderUrl.Trim().TrimEnd('/');
            using var req = new HttpRequestMessage(HttpMethod.Get, $"{baseUrl}/v1/sync/state");
            if (!string.IsNullOrWhiteSpace(cfg.AccessToken))
                req.Headers.Authorization = new System.Net.Http.Headers.AuthenticationHeaderValue("Bearer", cfg.AccessToken.Trim());
            using var resp = await SharedHttp.SendAsync(req);
            if (!resp.IsSuccessStatusCode) return false;
            var json = await resp.Content.ReadAsStringAsync();
            return ApplyLeaderSyncStateJson(json);
        }
        catch
        {
            return false;
        }
    }

    public async Task<SyncDeltaResultDto> SyncLibraryDeltaFromLeaderNowAsync()
    {
        var cfg = SyncConfig;
        if (_core == 0 || cfg.Role != PrezentSyncRole.Follower || string.IsNullOrWhiteSpace(cfg.LeaderUrl))
            return new SyncDeltaResultDto(false, 0, 0, "Configure Follower Leader URL first.");
        try
        {
            var baseUrl = cfg.LeaderUrl.Trim().TrimEnd('/');
            var q = string.IsNullOrEmpty(_lastSyncDeltaIso) ? "" : $"?since={Uri.EscapeDataString(_lastSyncDeltaIso)}";
            using var req = new HttpRequestMessage(HttpMethod.Get, $"{baseUrl}/v1/sync/delta{q}");
            if (!string.IsNullOrWhiteSpace(cfg.AccessToken))
                req.Headers.Authorization = new System.Net.Http.Headers.AuthenticationHeaderValue("Bearer", cfg.AccessToken.Trim());
            using var resp = await SharedHttp.SendAsync(req);
            if (!resp.IsSuccessStatusCode)
                return new SyncDeltaResultDto(false, 0, 0, $"Leader returned HTTP {(int)resp.StatusCode}.");
            var json = await resp.Content.ReadAsStringAsync();
            var outcome = ImportSyncDeltaJson(json);
            if (outcome.Ok) _lastSyncDeltaIso = DateTime.UtcNow.ToString("yyyy-MM-dd HH:mm:ss");
            SyncConfig = SyncConfig with { LastStatus = outcome.Message };
            return outcome;
        }
        catch (Exception ex)
        {
            var msg = $"Sync error: {ex.Message}";
            SyncConfig = SyncConfig with { LastStatus = msg };
            return new SyncDeltaResultDto(false, 0, 0, msg);
        }
    }

    public void RefreshBoothLockStatus()
    {
        if (_core == 0) return;
        if (PrezentNative.GetBoothLockStatus(_core, out byte locked, out byte hasPin) == PrezentStatus.Ok)
        {
            IsBoothLocked = locked != 0;
            BoothLockHasPin = hasPin != 0;
        }
    }

    public bool LockBooth(string optionalPin = "")
    {
        if (_core == 0) return false;
        if (PrezentNative.SetBoothLock(_core, true, optionalPin ?? "") != PrezentStatus.Ok) return false;
        RefreshBoothLockStatus();
        return true;
    }

    public bool UnlockBooth(string pin = "")
    {
        if (_core == 0) return false;
        var rc = PrezentNative.UnlockBooth(_core, pin ?? "");
        RefreshBoothLockStatus();
        return rc == PrezentStatus.Ok;
    }

    public unsafe void ResetAllTimers()
    {
        if (_core == 0) return;
        var buf = new PrezentTimerSummary[32];
        fixed (PrezentTimerSummary* p = buf)
        {
            int n = PrezentNative.ListTimers(_core, p, buf.Length);
            for (int i = 0; i < n; ++i)
            {
                var id = buf[i].GetId();
                if (!string.IsNullOrEmpty(id))
                    PrezentNative.TimerControl(_core, id, PrezentTimerState.Stopped);
            }
        }
        SyncSnapshot();
    }

    public unsafe IReadOnlyList<PreflightCheckDto> RunPreflightCheck(IReadOnlyList<DisplayDto>? attachedDisplays = null)
    {
        PreflightChecks.Clear();
        if (_core != 0)
        {
            var buf = new PrezentPreflightCheckItem[32];
            fixed (PrezentPreflightCheckItem* p = buf)
            {
                int n = PrezentNative.RunPreflightCheck(_core, p, buf.Length);
                for (int i = 0; i < n; ++i)
                {
                    PreflightChecks.Add(new PreflightCheckDto(
                        buf[i].GetId(),
                        buf[i].GetCategory(),
                        buf[i].GetTitle(),
                        buf[i].GetDetail(),
                        buf[i].Status,
                        buf[i].GetActionHint()));
                }
            }
        }
        if (attachedDisplays is not null)
        {
            int extCount = attachedDisplays.Count(d => !d.IsPrimary);
            PreflightChecks.Add(new PreflightCheckDto(
                "os_displays",
                "Displays",
                "External Projector / Stage Displays",
                extCount == 0
                    ? "Only primary display detected. Connect an HDMI/DisplayPort projector or open Configure Screens."
                    : $"{extCount} external display{(extCount == 1 ? "" : "s")} detected and ready.",
                extCount == 0 ? PrezentPreflightStatus.Warn : PrezentPreflightStatus.Pass,
                "open_screens"));
        }
        PreflightChecks.Add(new PreflightCheckDto(
            "os_keep_awake",
            "Power",
            "Display & System Sleep Protection",
            IsSleepAssertionActive
                ? "Active — Windows display dimming and idle sleep are blocked while Prezent is open."
                : "Sleep protection is turned off. Enable it to prevent projector sleep during the sermon.",
            IsSleepAssertionActive ? PrezentPreflightStatus.Pass : PrezentPreflightStatus.Warn,
            "enable_keep_awake"));
        return PreflightChecks;
    }

    private void OnPropertyChanged([CallerMemberName] string? name = null) =>
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));

    public void Dispose()
    {
        if (_disposed) return;
        _disposed = true;
        StopFolderWatchers();
        if (OperatingSystem.IsWindows())
        {
            SetThreadExecutionState(EsContinuous);
        }
        IsSleepAssertionActive = false;
        // An import or export may still be inside the core on a pool thread. Give it a moment; if it is
        // still there, the engine is left alive (the process is ending) rather than freed under the call.
        bool idle;
        try { idle = _backgroundWork.Wait(TimeSpan.FromSeconds(5)); }
        catch (AggregateException) { idle = true; }   // it ended, with an error
        if (_renderer != 0) { PrezentNative.RenderDestroy(_renderer); _renderer = 0; }
        if (_core != 0 && idle) PrezentNative.EngineDestroy(_core);
        _core = 0;
    }
}
