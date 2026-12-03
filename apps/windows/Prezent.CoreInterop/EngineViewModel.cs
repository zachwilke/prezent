using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;

namespace Prezent.CoreInterop;

public enum PrezentAppearanceMode
{
    Dark = 0,
    Light = 1,
    LowLight = 2
}

public sealed record ScheduleItemDto(string ItemId, string Title, string Kind, int SortOrder = 0);
public sealed record LibraryItemDto(string ItemId, string LibraryName, string Kind, string Title, string Author, string CcliNumber, string SourceOrigin);
public sealed record SlideDto(string ItemId, int Index, string GroupLabel, string GroupColorHex, string Text);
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

public sealed class EngineViewModel : INotifyPropertyChanged, IDisposable
{
    /// <summary>The C ABI this assembly's struct layouts and signatures were written against.</summary>
    public const uint ExpectedAbiVersion = 12;

    // What the renderer on this machine really implements (prezent_render_get_capabilities). Anything
    // it lacks is refused here, visibly, instead of setting core state that nothing acts on. Until a
    // renderer has been asked, nothing is refused: an engine without one only keeps the state.
    private PrezentRenderCaps _renderCaps = (PrezentRenderCaps)uint.MaxValue;
    public bool IsAudioPlaybackSupported => (_renderCaps & PrezentRenderCaps.AudioPlayback) != 0;
    public bool IsProgramRecordingSupported => (_renderCaps & PrezentRenderCaps.ProgramRecording) != 0;
    public bool IsRtmpStreamSupported => (_renderCaps & PrezentRenderCaps.RtmpStream) != 0;
    public bool IsLiveCameraSupported => (_renderCaps & PrezentRenderCaps.LiveCamera) != 0;
    // The Windows renderer reports refused requests in these same words, so the operator sees one notice, not two.
    public const string AudioUnsupportedNotice = "Audio track playback is not supported on Windows yet.";
    public const string RecordingUnsupportedNotice = "Program recording is not supported on Windows yet.";
    public const string RtmpUnsupportedNotice = "RTMP streaming is not supported on Windows yet.";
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

        PrezentNative.SeedDemoData(_core);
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
        var buf = new PrezentLibraryItemSummary[250];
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

    private void RefreshAll()
    {
        WorkspaceMode = PrezentNative.GetWorkspaceMode(_core);
        RefreshSchedule();
        SearchLibrary("");
        RefreshBibleTranslations();
        RefreshPhase3();
        SyncSnapshot();
        if (string.IsNullOrEmpty(SelectedItemId) && ScheduleItems.Count > 0)
        {
            SelectScheduleItem(ScheduleItems[0].ItemId);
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
                        Marshal.PtrToStringUTF8((nint)textPtr) ?? ""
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
            if (newLiveItemId != prevLiveItemId || (LiveSlides.Count == 0 && !string.IsNullOrEmpty(newLiveItemId)))
            {
                ReloadSlides(LiveItemId, LiveSlides);
            }
        }
    }

    private void OnPropertyChanged([CallerMemberName] string? name = null) =>
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));

    public void Dispose()
    {
        if (_disposed) return;
        _disposed = true;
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
