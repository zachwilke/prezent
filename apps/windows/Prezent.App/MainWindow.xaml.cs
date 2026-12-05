using Microsoft.UI;
using Microsoft.UI.Dispatching;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Controls.Primitives;
using Microsoft.UI.Xaml.Media;
using Prezent.App.Controls;
using Prezent.App.Dialogs;
using Prezent.App.Screens;
using Prezent.App.Shells;
using Prezent.CoreInterop;
using Prezent.Windows.Brand;
using System.ComponentModel;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Text.Json;

namespace Prezent.App;

public sealed partial class MainWindow : Window
{
    private sealed record AppearancePrefs(string Mode, double DimLevel, bool WarmFilter, bool? PreventSleepWhileOpen = null, AudienceDisplayChoice? AudienceDisplay = null);
    private sealed record BackupPreferencesPayload(
        string Platform,
        string Mode,
        double DimLevel,
        bool WarmFilter,
        bool PreventSleepWhileOpen,
        AudienceDisplayChoice? AudienceDisplay,
        bool ShowHouseOfWorship,
        bool AdvanceScheduleAfterGoLive,
        string CcliLicenseNumber,
        string RtmpUrl);

    private readonly EngineViewModel _vm;
    private ProStudioShell? _studioShell;
    private ClassicScheduleShell? _classicShell;
    private readonly string _onboardingMarkerPath;
    private readonly string _appearancePrefsPath;
    private bool _syncingAppearanceControls;
    private ushort _stageServerPort;   // 0 = the LAN stage / remote server is not running
    private bool _dialogOpen;
    private bool _longTaskRunning;
    private bool _allowClose;
    private bool _closed;   // set first thing in Closed: nothing queued or timed may touch the view model after it
    private readonly List<string> _noticeLines = new();   // what NoticeBar shows, newest first
    private readonly DispatcherQueueTimer _watchTimer;
    private readonly DispatcherQueueTimer _frameTimer;
    private bool _frameArmed;   // a frame tick is pending; tracked here rather than read back from the one-shot timer
    private bool _showHouseOfWorship = true;
    private bool _advanceScheduleAfterGoLive;
    private bool _backupIncludeMedia;
    private string _ccliLicenseNumber = "";
    private string _rtmpUrl = "rtmp://a.rtmp.youtube.com/live2";
    private AudienceDisplayChoice? _audienceDisplay;   // null = Automatic (the first external display)
    private Action? _refreshDisplayPicker;             // set while Settings is showing the screen positioning studio
    private Action? _refreshPhoneRemoteFlyout;         // updates the top-bar QR remote flyout
    private Action? _refreshPhoneRemoteSettings;       // set while Settings > Audio & Network is open
    private Window? _settingsWindow;                   // the open Settings window (its own top-level window)
    private Pivot? _settingsPivot;
    private FirewallDiagnosis _firewallDiagnosis = FirewallDiagnosis.Unchecked;
    private bool _checkingFirewall;
    private bool _fixingFirewall;
    private readonly ScreenIdentifyOverlayManager _identifyManager = new();
    private readonly WindowsLiveCaptionsBridge _liveCaptionsBridge = new();
    private bool _lanSyncPollInFlight;
    private int _watchTicks;

    // The library is opened by App (which also handles a library that will not open); `vm` is ready to use.
    public MainWindow(EngineViewModel vm, string appDataDir)
    {
        _vm = vm;
        _onboardingMarkerPath = Path.Combine(appDataDir, "onboarding.done");
        _appearancePrefsPath = Path.Combine(appDataDir, "appearance.json");

        // Controls with values set in XAML can raise their change events while the page is still being
        // built; the appearance handlers must ignore those.
        _syncingAppearanceControls = true;
        InitializeComponent();
        _syncingAppearanceControls = false;

        // VirtualKey has no name for the comma key (VK_OEM_COMMA = 0xBC), so Ctrl+, cannot be declared in XAML.
        SettingsMenuItem.KeyboardAccelerators.Add(new Microsoft.UI.Xaml.Input.KeyboardAccelerator
        {
            Modifiers = global::Windows.System.VirtualKeyModifiers.Control,
            Key = (global::Windows.System.VirtualKey)0xBC
        });

        LoadAppearancePreferences();
        InitializeUpdates(appDataDir);
        InitializeTelemetry(appDataDir);
        ApplyWorkspaceMode(_vm.WorkspaceMode);
        ApplyAppearanceVisuals();
        UpdateGpuBadge();
        PhoneRemoteFlyoutHost.Children.Add(BuildPhoneRemoteQrPanel(compact: true, out _refreshPhoneRemoteFlyout));
        UpdatePhoneRemoteToolbarBadge();

        _vm.PropertyChanged += OnViewModelPropertyChanged;
        _vm.RefreshStatus();
        ShowStatusWarning();

        // Render loop, mirroring the macOS app. Both timers tick on this (UI) thread, which owns the renderer.
        //  - watch timer, ~30 Hz, always on: presents when the core's state changed by itself (MIDI, web
        //    remote, macros, timers, an alert expiring) and keeps the bound state current.
        //  - frame timer, display rate, on only while something animates (video, camera, a crossfade, a
        //    still image loading, the GPU recovering). A static slide costs no GPU time.
        // Both are one-shot and re-armed at the end of their tick: a present that takes long (a display
        // that is slow to take a frame) delays the next tick, but ticks can never queue up behind it or
        // nest, and input is handled between them.
        _watchTimer = DispatcherQueue.CreateTimer();
        _watchTimer.IsRepeating = false;
        _watchTimer.Interval = TimeSpan.FromMilliseconds(33);
        _watchTimer.Tick += (_, _) => OnWatchTick();
        _frameTimer = DispatcherQueue.CreateTimer();
        _frameTimer.IsRepeating = false;
        _frameTimer.Tick += (_, _) => OnFrameTick();

        AppWindow.Closing += (_, args) =>
        {
            if (_allowClose || _closed) return;
            if (_vm.IsAudienceOutputOpen || _vm.IsBusy || _longTaskRunning)
            {
                args.Cancel = true;
                RunGuarded("confirm close", ConfirmQuitWhileLiveAsync);
            }
        };

        Closed += (_, _) =>
        {
            _closed = true;
            _settingsWindow?.Close();   // Settings is a separate window: it goes with the main window
            _identifyManager.DismissAll();
            _liveCaptionsBridge.Dispose();
            _watchTimer.Stop();
            _frameTimer.Stop();
            StopUpdates();
            StopTelemetry();
            _vm.PropertyChanged -= OnViewModelPropertyChanged;
            _vm.Dispose();
        };

        RootGrid.Loaded += (_, _) =>
        {
            DispatcherQueue.TryEnqueue(() =>
            {
                if (_closed) return;   // closed before the queue got here: the view model is disposed
                try
                {
                    _vm.InitializeGpuRenderer();
                    _vm.CompleteDeferredRefresh();
                    UpdateGpuBadge();
                }
                catch (Exception ex)
                {
                    CrashLog.Write("deferred startup", ex);
                }
                _watchTimer.Start();
            });
            if (!File.Exists(_onboardingMarkerPath) || _vm.IsNewLibrary)
            {
                RunGuarded("onboarding", ShowOnboardingDialogAsync);
            }
        };
    }

    // Where every `async void` handler's work ends up: an exception that escapes one would otherwise
    // reach, at best, the app-wide handler.
    private static async void RunGuarded(string what, Func<Task> work)
    {
        try
        {
            await work();
        }
        catch (Exception ex)
        {
            CrashLog.Write(what, ex);
        }
    }

    private void OnWatchTick()
    {
        if (_closed) return;
        try
        {
            _vm.WatchCoreState();
            UpdateUndoRedoAndLockUi();
            // The display picker in Settings follows displays being plugged in and out, at the status poll's rate.
            if (++_watchTicks % 10 == 0) _refreshDisplayPicker?.Invoke();
            if (_watchTicks % 2 == 0 && !_lanSyncPollInFlight && _vm.SyncConfig.Role == PrezentSyncRole.Follower && _vm.SyncConfig.MirrorLiveCues)
            {
                _lanSyncPollInFlight = true;
                RunGuarded("lan sync poll", async () =>
                {
                    try { await _vm.PollLeaderStateOnceAsync(); }
                    finally { _lanSyncPollInFlight = false; }
                });
            }
            if (!_frameArmed && _vm.NeedsContinuousGpuPresent)
            {
                _frameArmed = true;
                _frameTimer.Interval = TimeSpan.FromMilliseconds(1);
                _frameTimer.Start();
            }
        }
        catch (Exception ex)
        {
            CrashLog.Write("watch timer", ex);   // one bad tick must not stop the loop
        }
        if (!_closed) _watchTimer.Start();
    }

    private void OnFrameTick()
    {
        _frameArmed = false;
        if (_closed) return;
        var started = System.Diagnostics.Stopwatch.GetTimestamp();
        var animating = false;
        var hz = 60.0;
        try
        {
            animating = _vm.NeedsContinuousGpuPresent;
            if (animating)
            {
                _vm.PresentGpuFrame();
                hz = Math.Clamp(_vm.GetPlaybackTelemetry().TargetRefreshHz, 24.0, 240.0);
            }
        }
        catch (Exception ex)
        {
            CrashLog.Write("frame timer", ex);
        }
        // Not re-armed when nothing animates: the watch tick starts the loop again when something does.
        if (!animating || _closed) return;
        // The time the frame took comes off the wait, so a fast present keeps the display's rate; never
        // zero, so the rest of the UI always gets a turn.
        var left = 1.0 / hz - System.Diagnostics.Stopwatch.GetElapsedTime(started).TotalSeconds;
        _frameTimer.Interval = TimeSpan.FromSeconds(Math.Max(left, 0.001));
        _frameArmed = true;
        _frameTimer.Start();
    }

    private void OnViewModelPropertyChanged(object? sender, PropertyChangedEventArgs e)
    {
        switch (e.PropertyName)
        {
            case nameof(EngineViewModel.StatusWarning):
                ShowStatusWarning();
                break;
            case nameof(EngineViewModel.Notice):
                ShowNotice(_vm.Notice);
                break;
            case nameof(EngineViewModel.IsAudienceOutputOpen):
                AudienceOutputLabel.Text = _vm.IsAudienceOutputOpen ? "Stop" : "Output";
                break;
            case nameof(EngineViewModel.IsBusy):
                BusyBar.Visibility = _vm.IsBusy ? Visibility.Visible : Visibility.Collapsed;
                break;
        }
    }

    // Stays up for as long as the problem lasts (library not saving, projector unplugged, GPU reset).
    private void ShowStatusWarning()
    {
        StatusWarningBar.Message = _vm.StatusWarning;
        StatusWarningBar.IsOpen = _vm.StatusWarning.Length != 0;
    }

    // One-off messages the operator can dismiss. While the bar is still open a new message goes on top
    // of the ones not dismissed yet (the last few, each shown once), so a second problem cannot hide
    // the first before it was read.
    private void ShowNotice(string message)
    {
        if (string.IsNullOrEmpty(message)) return;
        if (!NoticeBar.IsOpen) _noticeLines.Clear();
        _noticeLines.Remove(message);
        _noticeLines.Insert(0, message);
        if (_noticeLines.Count > 4) _noticeLines.RemoveAt(_noticeLines.Count - 1);
        NoticeBar.Message = string.Join("\n", _noticeLines);
        NoticeBar.IsOpen = true;
    }

    // Every dialog goes through here. A window can show one ContentDialog at a time and a second
    // ShowAsync throws, which a menu shortcut pressed while Settings is open would otherwise trigger.
    // Returns null when the dialog was not shown.
    private async Task<ContentDialogResult?> ShowDialogAsync(ContentDialog dialog)
    {
        if (_dialogOpen || Content?.XamlRoot is null) return null;
        _dialogOpen = true;
        try
        {
            dialog.XamlRoot = Content.XamlRoot;
            return await dialog.ShowAsync();
        }
        catch (Exception ex)
        {
            CrashLog.Write("dialog", ex);
            return null;
        }
        finally
        {
            _dialogOpen = false;
        }
    }

    // First IPv4 address of an adapter that has a gateway (i.e. the LAN, not a virtual switch).
    private static string LocalNetworkAddress()
    {
        try
        {
            foreach (var nic in NetworkInterface.GetAllNetworkInterfaces())
            {
                if (nic.OperationalStatus != OperationalStatus.Up) continue;
                var props = nic.GetIPProperties();
                if (props.GatewayAddresses.Count == 0) continue;
                foreach (var addr in props.UnicastAddresses)
                {
                    if (addr.Address.AddressFamily == AddressFamily.InterNetwork) return addr.Address.ToString();
                }
            }
        }
        catch
        {
            // Fall through to the machine name.
        }
        return Environment.MachineName;
    }

    private void ApplyWorkspaceMode(PrezentWorkspaceMode mode)
    {
        _vm.SetWorkspaceMode(mode);
        if (mode == PrezentWorkspaceMode.Classic)
        {
            if (_classicShell is null)
            {
                _classicShell = new ClassicScheduleShell(_vm)
                {
                    AdvanceScheduleAfterGoLive = _advanceScheduleAfterGoLive,
                    SaveScheduleRequested = () => RunGuarded("save schedule", SaveCurrentScheduleOrPromptAsync),
                    SaveScheduleAsRequested = () => RunGuarded("save schedule as", SaveScheduleAsAsync),
                    ExportScheduleBundleRequested = () => RunGuarded("export schedule bundle", ExportScheduleBundleAsync),
                    OpenScheduleRequested = () => RunGuarded("open schedule", OpenScheduleFileAsync),
                    ImportScheduleRequested = () => RunGuarded("import schedule", ImportScheduleFileAsync),
                    ClearScheduleRequested = ClearActiveSchedule,
                    QuickEditSlideRequested = sl => RunGuarded("quick edit slide", () => ShowQuickEditSlideAsync(sl)),
                    EditArrangementRequested = (itemId, existing) => RunGuarded("edit arrangement", () => ShowArrangementEditorAsync(itemId, existing)),
                    PickForegroundVideoRequested = () => RunGuarded("foreground video", () => PickAndPlayMediaAsync(isForeground: true))
                };
            }
            else
            {
                _classicShell.AdvanceScheduleAfterGoLive = _advanceScheduleAfterGoLive;
            }
            WorkspaceShellHost.Content = _classicShell;
        }
        else
        {
            _studioShell ??= new ProStudioShell(_vm)
            {
                SaveScheduleRequested = () => RunGuarded("save schedule", SaveCurrentScheduleOrPromptAsync),
                SaveScheduleAsRequested = () => RunGuarded("save schedule as", SaveScheduleAsAsync),
                ExportScheduleBundleRequested = () => RunGuarded("export schedule bundle", ExportScheduleBundleAsync),
                OpenScheduleRequested = () => RunGuarded("open schedule", OpenScheduleFileAsync),
                ImportScheduleRequested = () => RunGuarded("import schedule", ImportScheduleFileAsync),
                ClearScheduleRequested = ClearActiveSchedule,
                OpenThemeDesignerRequested = () => RunGuarded("theme designer", ShowThemeDesignerAsync),
                QuickEditSlideRequested = sl => RunGuarded("quick edit slide", () => ShowQuickEditSlideAsync(sl)),
                EditArrangementRequested = (itemId, existing) => RunGuarded("edit arrangement", () => ShowArrangementEditorAsync(itemId, existing)),
                PickBackgroundMediaRequested = () => RunGuarded("background media", () => PickAndPlayMediaAsync(isForeground: false)),
                PickForegroundVideoRequested = () => RunGuarded("foreground video", () => PickAndPlayMediaAsync(isForeground: true))
            };
            WorkspaceShellHost.Content = _studioShell;
        }
    }

    private void UpdateGpuBadge()
    {
        var gpu = _vm.ActiveGpu;
        GpuStatusButton.Content = gpu is not null
            ? $"{gpu.Vendor} • {gpu.Name}"
            : "D3D11";
    }

    // MARK: - Console Appearance (Booth Dark / Light Mode / Low Light Crowd Dimming)
    private void LoadAppearancePreferences()
    {
        try
        {
            if (!File.Exists(_appearancePrefsPath)) return;
            var prefs = JsonSerializer.Deserialize<AppearancePrefs>(File.ReadAllText(_appearancePrefsPath));
            if (prefs is null) return;
            _audienceDisplay = prefs.AudienceDisplay is { Name.Length: > 0 } chosen ? chosen : null;
            _vm.LowLightDimLevel = prefs.DimLevel;
            _vm.LowLightWarmFilter = prefs.WarmFilter;
            if (prefs.PreventSleepWhileOpen.HasValue)
            {
                _vm.SetPreventSleepWhileOpen(prefs.PreventSleepWhileOpen.Value);
            }
            var mode = prefs.Mode switch
            {
                "light" => PrezentAppearanceMode.Light,
                "low_light" => PrezentAppearanceMode.LowLight,
                _ => PrezentAppearanceMode.Dark
            };
            _vm.SetAppearanceMode(mode);
        }
        catch { }
    }

    private void SaveAppearancePreferences()
    {
        try
        {
            var modeStr = _vm.AppearanceMode switch
            {
                PrezentAppearanceMode.Light => "light",
                PrezentAppearanceMode.LowLight => "low_light",
                _ => "dark"
            };
            var json = JsonSerializer.Serialize(new AppearancePrefs(modeStr, _vm.LowLightDimLevel, _vm.LowLightWarmFilter, _vm.PreventSleepWhileOpen, _audienceDisplay));
            File.WriteAllText(_appearancePrefsPath, json);
        }
        catch { }
    }

    private static void SetBrushColor(string key, BrandColor c)
    {
        if (Application.Current.Resources.TryGetValue(key, out var obj) && obj is SolidColorBrush brush)
        {
            brush.Color = ColorHelper.FromArgb(c.A, c.R, c.G, c.B);
        }
    }

    private void ApplyAppearanceVisuals()
    {
        var mode = _vm.AppearanceMode;
        RootGrid.RequestedTheme = mode == PrezentAppearanceMode.Light ? ElementTheme.Light : ElementTheme.Dark;
        if (_settingsWindow?.Content is FrameworkElement settingsContent) settingsContent.RequestedTheme = RootGrid.RequestedTheme;

        if (mode == PrezentAppearanceMode.Light)
        {
            SetBrushColor("BoothCanvasBrush", BrandTokens.DaylightPrep.SurfaceCanvas);
            SetBrushColor("BoothPanelBrush", BrandTokens.DaylightPrep.SurfacePanel);
            SetBrushColor("BoothElevatedBrush", BrandTokens.DaylightPrep.SurfaceElevated);
            SetBrushColor("BoothBorderBrush", BrandTokens.DaylightPrep.BorderSubtle);
            SetBrushColor("BoothTextPrimaryBrush", BrandTokens.DaylightPrep.TextPrimary);
            SetBrushColor("BoothTextSecondaryBrush", BrandTokens.DaylightPrep.TextSecondary);
            SetBrushColor("PrismCyanBrush", new BrandColor(8, 145, 178, 255, "#0891B2"));
            SetBrushColor("PrismCoralBrush", BrandTokens.BrandAccents.PrismCoralDeep);
            AppearanceGlyph.Glyph = "\uE706"; // Sun
        }
        else if (mode == PrezentAppearanceMode.LowLight)
        {
            SetBrushColor("BoothCanvasBrush", BrandTokens.LowLightCrowd.SurfaceCanvas);
            SetBrushColor("BoothPanelBrush", BrandTokens.LowLightCrowd.SurfacePanel);
            SetBrushColor("BoothElevatedBrush", BrandTokens.LowLightCrowd.SurfaceElevated);
            SetBrushColor("BoothBorderBrush", BrandTokens.LowLightCrowd.BorderSubtle);
            SetBrushColor("BoothTextPrimaryBrush", BrandTokens.LowLightCrowd.TextPrimary);
            SetBrushColor("BoothTextSecondaryBrush", BrandTokens.LowLightCrowd.TextSecondary);
            SetBrushColor("PrismCyanBrush", new BrandColor(186, 139, 88, 255, "#BA8B58"));
            SetBrushColor("PrismCoralBrush", new BrandColor(170, 98, 61, 255, "#AA623D"));
            AppearanceGlyph.Glyph = "\uED1A"; // Low Light / Stealth Eye
        }
        else
        {
            SetBrushColor("BoothCanvasBrush", BrandTokens.BoothDark.SurfaceCanvas);
            SetBrushColor("BoothPanelBrush", BrandTokens.BoothDark.SurfacePanel);
            SetBrushColor("BoothElevatedBrush", BrandTokens.BoothDark.SurfaceElevated);
            SetBrushColor("BoothBorderBrush", BrandTokens.BoothDark.BorderSubtle);
            SetBrushColor("BoothTextPrimaryBrush", BrandTokens.BoothDark.TextPrimary);
            SetBrushColor("BoothTextSecondaryBrush", BrandTokens.BoothDark.TextSecondary);
            SetBrushColor("PrismCyanBrush", BrandTokens.BrandAccents.PrismCyan);
            SetBrushColor("PrismCoralBrush", BrandTokens.BrandAccents.PrismCoral);
            AppearanceGlyph.Glyph = "\uE708"; // Moon
        }

        // Apply non-interactive crowd dimming overlay to operator console ONLY (never affects Direct3D 11 Live outputs)
        LowLightScrim.Visibility = mode == PrezentAppearanceMode.LowLight ? Visibility.Visible : Visibility.Collapsed;
        LowLightDimLayer.Opacity = _vm.LowLightDimLevel;
        LowLightWarmTint.Visibility = _vm.LowLightWarmFilter ? Visibility.Visible : Visibility.Collapsed;

        _syncingAppearanceControls = true;
        CrowdDimmerSlider.Value = Math.Round(_vm.LowLightDimLevel * 100);
        CrowdWarmFilterToggle.IsOn = _vm.LowLightWarmFilter;
        _syncingAppearanceControls = false;

        SaveAppearancePreferences();
    }

    private void OnSetAppearanceDark(object sender, RoutedEventArgs e) { _vm.SetAppearanceMode(PrezentAppearanceMode.Dark); ApplyAppearanceVisuals(); }
    private void OnSetAppearanceLight(object sender, RoutedEventArgs e) { _vm.SetAppearanceMode(PrezentAppearanceMode.Light); ApplyAppearanceVisuals(); }
    private void OnSetAppearanceLowLight(object sender, RoutedEventArgs e) { _vm.SetAppearanceMode(PrezentAppearanceMode.LowLight); ApplyAppearanceVisuals(); }
    private void OnToggleLowLightMode(object sender, RoutedEventArgs e) { _vm.ToggleLowLightMode(); ApplyAppearanceVisuals(); }
    private void OnCrowdDimmerDarker(object sender, RoutedEventArgs e) { _vm.AdjustLowLightDim(0.10); ApplyAppearanceVisuals(); }
    private void OnCrowdDimmerBrighter(object sender, RoutedEventArgs e) { _vm.AdjustLowLightDim(-0.10); ApplyAppearanceVisuals(); }

    private void OnCrowdDimmerSliderChanged(object sender, RangeBaseValueChangedEventArgs e)
    {
        if (_syncingAppearanceControls) return;
        _vm.LowLightDimLevel = e.NewValue / 100.0;
        if (_vm.AppearanceMode != PrezentAppearanceMode.LowLight)
        {
            _vm.SetAppearanceMode(PrezentAppearanceMode.LowLight);
        }
        ApplyAppearanceVisuals();
    }

    private void OnCrowdWarmFilterToggled(object sender, RoutedEventArgs e)
    {
        if (_syncingAppearanceControls) return;
        _vm.LowLightWarmFilter = CrowdWarmFilterToggle.IsOn;
        ApplyAppearanceVisuals();
    }

    // MARK: - ProPresenter & EasyWorship MenuBar Actions
    private void OnNextSlide(object sender, RoutedEventArgs e) => _vm.NextSlide();
    private void OnPreviousSlide(object sender, RoutedEventArgs e) => _vm.PreviousSlide();
    private void OnGoLive(object sender, RoutedEventArgs e)
    {
        var stagedId = _vm.SelectedItemId;
        _vm.GoLiveFromPreview();
        if (_advanceScheduleAfterGoLive)
        {
            for (int i = 0; i < _vm.ScheduleItems.Count - 1; i++)
            {
                if (_vm.ScheduleItems[i].ItemId == stagedId)
                {
                    _vm.SelectScheduleItem(_vm.ScheduleItems[i + 1].ItemId);
                    break;
                }
            }
        }
    }

    private void OnOpenOnboarding(object sender, RoutedEventArgs e) => RunGuarded("onboarding", ShowOnboardingDialogAsync);

    private async Task ShowOnboardingDialogAsync()
    {
        var modeBox = new RadioButtons
        {
            Header = "Choose the booth layout your team already knows (you can switch anytime in Settings → General):",
            SelectedIndex = _vm.WorkspaceMode == PrezentWorkspaceMode.Classic ? 1 : 0
        };
        modeBox.Items.Add("Studio (ProPresenter-Familiar) — Libraries, Playlists, 1-Click Live Slides & F1–F7 Clear Groups");
        modeBox.Items.Add("Classic (EasyWorship-Familiar) — Schedule, Preview + Go Live, Alerts & V#/C# Instant Jump");

        var keepAwakeToggle = new ToggleSwitch
        {
            Header = "Keep computer and displays awake while Prezent is open",
            OnContent = "On — prevents system sleep, screen dimming & screensavers",
            OffContent = "Off — Windows power plan controls sleep normally",
            IsOn = _vm.PreventSleepWhileOpen
        };

        var telemetryToggle = BuildTelemetryOnboardingToggle();

        var onboardingPanel = new StackPanel { Spacing = 14 };
        onboardingPanel.Children.Add(modeBox);
        onboardingPanel.Children.Add(keepAwakeToggle);
        onboardingPanel.Children.Add(telemetryToggle);

        var dlg = new ContentDialog
        {
            Title = "Welcome to Prezent",
            Content = onboardingPanel,
            PrimaryButtonText = "Get Started",
            DefaultButton = ContentDialogButton.Primary
        };
        if (await ShowDialogAsync(dlg) is null) return;
        ApplyWorkspaceMode(modeBox.SelectedIndex == 1 ? PrezentWorkspaceMode.Classic : PrezentWorkspaceMode.Studio);
        _vm.SetPreventSleepWhileOpen(keepAwakeToggle.IsOn);
        SaveAppearancePreferences();
        ApplyTelemetryOnboardingChoice(telemetryToggle.IsOn);
        try { File.WriteAllText(_onboardingMarkerPath, DateTime.UtcNow.ToString("O")); } catch { }
    }

    private void OnOpenAlerts(object sender, RoutedEventArgs e) => RunGuarded("alerts", ShowAlertsDialogAsync);

    private async Task ShowAlertsDialogAsync()
    {
        var pivot = new Pivot { Width = 520, Height = 250 };

        var codeBox = new TextBox { Header = "Nursery Tag / Code #", Text = "104", Width = 220 };
        var showNurseryBtn = new Button { Content = "Show Nursery Alert (45s)" };
        showNurseryBtn.Click += (_, _) => _vm.FireMessage($"Nursery Alert: #{codeBox.Text}", 45);
        var nurseryPanel = new StackPanel { Spacing = 10, Padding = new Thickness(0, 10, 0, 0) };
        nurseryPanel.Children.Add(codeBox);
        nurseryPanel.Children.Add(showNurseryBtn);
        pivot.Items.Add(new PivotItem { Header = "Nursery", Content = nurseryPanel });

        var msgBox = new TextBox { Header = "Live Message Banner", Text = "Coffee & Fellowship in the Lobby", Width = 460 };
        var showMsgBtn = new Button { Content = "Show Live Message (30s)" };
        showMsgBtn.Click += (_, _) => _vm.FireMessage(msgBox.Text, 30);
        var msgPanel = new StackPanel { Spacing = 10, Padding = new Thickness(0, 10, 0, 0) };
        msgPanel.Children.Add(msgBox);
        msgPanel.Children.Add(showMsgBtn);
        pivot.Items.Add(new PivotItem { Header = "Message", Content = msgPanel });

        var stageBox = new TextBox { Header = "Foldback / Stage Private Message", Text = "5 minutes remaining", Width = 460 };
        var sendStageBtn = new Button { Content = "Send to Foldback" };
        sendStageBtn.Click += (_, _) => _vm.SetStageMessage(stageBox.Text);
        var stagePanel = new StackPanel { Spacing = 10, Padding = new Thickness(0, 10, 0, 0) };
        stagePanel.Children.Add(stageBox);
        stagePanel.Children.Add(sendStageBtn);
        pivot.Items.Add(new PivotItem { Header = "Foldback", Content = stagePanel });

        var dlg = new ContentDialog
        {
            Title = "Alerts (Nursery · Message · Foldback)",
            Content = pivot,
            SecondaryButtonText = "Clear Live Alert",
            CloseButtonText = "Close"
        };
        if (await ShowDialogAsync(dlg) == ContentDialogResult.Secondary)
        {
            _vm.ClearLayers(PrezentLayerFlags.Messages);
        }
    }
    private void OnClearAll(object sender, RoutedEventArgs e)
    {
        _vm.ClearLayers(PrezentLayerFlags.All);
        _vm.StopAudio();
    }
    private void OnClearSlide(object sender, RoutedEventArgs e) => _vm.ClearLayers(PrezentLayerFlags.Slide);
    private void OnClearMedia(object sender, RoutedEventArgs e) => _vm.ClearLayers(PrezentLayerFlags.Media | PrezentLayerFlags.VideoInput);
    private void OnClearProps(object sender, RoutedEventArgs e) => _vm.ClearLayers(PrezentLayerFlags.Props);
    private void OnClearAudio(object sender, RoutedEventArgs e) => _vm.StopAudio();
    private void OnClearMessage(object sender, RoutedEventArgs e) => _vm.ClearLayers(PrezentLayerFlags.Messages);
    private void OnClearAnnouncements(object sender, RoutedEventArgs e) => _vm.ClearLayers(PrezentLayerFlags.Announcements);
    private void OnClearToLogo(object sender, RoutedEventArgs e)
    {
        _vm.ClearLayers(PrezentLayerFlags.All);
        _vm.SetLogo(true);
    }

    private void OnToggleStageServer(object sender, RoutedEventArgs e)
    {
        if (_stageServerPort != 0)
        {
            _vm.StopStageServer();
            _stageServerPort = 0;
            _firewallDiagnosis = FirewallDiagnosis.Unchecked;
        }
        else
        {
            _stageServerPort = _vm.StartStageServer(50050);
            if (_stageServerPort == 0)
            {
                ShowNotice("The LAN stage & remote server could not start. Another program may be using port 50050.");
            }
            else
            {
                RunGuarded("firewall inspect", RefreshFirewallStatusAsync);
            }
        }
        UpdateFirewallWarningBar();
        UpdatePhoneRemoteToolbarBadge();
        _refreshPhoneRemoteFlyout?.Invoke();
        _refreshPhoneRemoteSettings?.Invoke();
    }

    private async Task RefreshFirewallStatusAsync()
    {
        if (_stageServerPort == 0 || _closed)
        {
            _firewallDiagnosis = FirewallDiagnosis.Unchecked;
            UpdateFirewallWarningBar();
            UpdatePhoneRemoteToolbarBadge();
            _refreshPhoneRemoteFlyout?.Invoke();
            _refreshPhoneRemoteSettings?.Invoke();
            return;
        }
        if (_checkingFirewall) return;
        _checkingFirewall = true;
        _refreshPhoneRemoteFlyout?.Invoke();
        _refreshPhoneRemoteSettings?.Invoke();
        try
        {
            var host = LocalNetworkAddress();
            var port = _stageServerPort;
            var diag = await WindowsFirewallService.InspectAsync(host, port);
            if (_closed || _stageServerPort != port) return;
            _firewallDiagnosis = diag;
        }
        catch (Exception ex)
        {
            CrashLog.Write("firewall inspect", ex);
        }
        finally
        {
            _checkingFirewall = false;
            if (!_closed)
            {
                UpdateFirewallWarningBar();
                UpdatePhoneRemoteToolbarBadge();
                _refreshPhoneRemoteFlyout?.Invoke();
                _refreshPhoneRemoteSettings?.Invoke();
            }
        }
    }

    private async Task FixFirewallForPhoneRemoteAsync()
    {
        if (_stageServerPort == 0 || _fixingFirewall || _closed) return;
        _fixingFirewall = true;
        UpdateFirewallWarningBar();
        _refreshPhoneRemoteFlyout?.Invoke();
        _refreshPhoneRemoteSettings?.Invoke();
        try
        {
            var result = await WindowsFirewallService.ApplyFixWithUacAsync(_firewallDiagnosis);
            if (_closed) return;
            switch (result.Outcome)
            {
                case FirewallFixOutcomeKind.Applied:
                    ShowNotice("Updated Windows Defender Firewall to allow Prezent Phone Remote.");
                    break;
                case FirewallFixOutcomeKind.Cancelled:
                    ShowNotice("Windows Firewall update cancelled.");
                    break;
                default:
                    ShowNotice($"Could not update Windows Firewall automatically: {result.Message}");
                    break;
            }
        }
        catch (Exception ex)
        {
            CrashLog.Write("firewall fix", ex);
            ShowNotice($"Could not update Windows Firewall automatically: {ex.Message}");
        }
        finally
        {
            _fixingFirewall = false;
            if (!_closed)
            {
                await RefreshFirewallStatusAsync();
            }
        }
    }

    private void UpdateFirewallWarningBar()
    {
        bool show = _stageServerPort != 0 && _firewallDiagnosis.IsBlocking;
        if (!show)
        {
            FirewallWarningBar.IsOpen = false;
            FirewallWarningBar.ActionButton = null;
            return;
        }
        FirewallWarningBar.Title = "Windows Firewall Blocking Phone Remote";
        FirewallWarningBar.Message = _firewallDiagnosis.Summary;
        var fixBtn = new Button
        {
            Content = _fixingFirewall
                ? "Updating Firewall…"
                : (_firewallDiagnosis.CanAutoFix ? _firewallDiagnosis.FixButtonTitle : "Open Windows Firewall…"),
            IsEnabled = !_fixingFirewall
        };
        fixBtn.Click += (_, _) =>
        {
            if (_firewallDiagnosis.CanAutoFix)
                RunGuarded("firewall fix", FixFirewallForPhoneRemoteAsync);
            else
                WindowsFirewallService.OpenWindowsFirewallSettings();
        };
        FirewallWarningBar.ActionButton = fixBtn;
        FirewallWarningBar.IsOpen = true;
    }

    private void OnOpenPhoneRemoteSettings(object sender, RoutedEventArgs e) => RunGuarded("settings", () => ShowSettingsDialogAsync(2));

    private void UpdatePhoneRemoteToolbarBadge()
    {
        bool running = _stageServerPort != 0;
        bool blocked = running && _firewallDiagnosis.IsBlocking;
        PhoneRemoteLabel.Visibility = running ? Visibility.Visible : Visibility.Collapsed;
        PhoneRemoteLabel.Text = blocked ? "Blocked" : "Remote";
        PhoneRemoteGlyph.Foreground = blocked
            ? new SolidColorBrush(ColorHelper.FromArgb(255, 245, 158, 11))
            : (running ? new SolidColorBrush(ColorHelper.FromArgb(255, 16, 185, 129)) : null);
        ToolTipService.SetToolTip(
            PhoneRemoteButton,
            blocked
                ? "Phone Remote is running but blocked by Windows Firewall — Click to allow"
                : (running
                    ? $"Phone Remote Active (Port {_stageServerPort}) — Click to show QR code"
                    : "Phone Remote (Off by Default) — Scan QR code from your phone over Wi-Fi"));
    }

    private UIElement BuildPhoneRemoteQrPanel(bool compact, out Action refresh)
    {
        var cyanBr = Application.Current.Resources.TryGetValue("PrismCyanBrush", out var cy) && cy is Brush cyanBrush ? cyanBrush : null;
        var elevatedBr = Application.Current.Resources.TryGetValue("BoothElevatedBrush", out var eb) && eb is Brush elevBrush ? elevBrush : null;
        var borderBr = Application.Current.Resources.TryGetValue("BoothBorderBrush", out var bb) && bb is Brush borderBrush ? borderBrush : null;

        int qrTargetMode = 0; // 0 = Remote, 1 = Stage, 2 = Musician Chords, 3 = Live Captions

        var statusDot = new Border { Width = 8, Height = 8, CornerRadius = new CornerRadius(4), VerticalAlignment = VerticalAlignment.Center };
        var statusLabel = new TextBlock { FontSize = 11.5, FontFamily = new Microsoft.UI.Xaml.Media.FontFamily("Consolas"), Opacity = 0.85, VerticalAlignment = VerticalAlignment.Center };
        var statusRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6 };
        statusRow.Children.Add(statusDot);
        statusRow.Children.Add(statusLabel);

        var titleStack = new StackPanel { Spacing = 2 };
        titleStack.Children.Add(new TextBlock { Text = "Phone Remote (Local Wi-Fi)", FontSize = 13.5, FontWeight = Microsoft.UI.Text.FontWeights.SemiBold });
        titleStack.Children.Add(statusRow);

        var toggleBtn = new Button { VerticalAlignment = VerticalAlignment.Center };
        var headerGrid = new Grid { ColumnSpacing = 10 };
        headerGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        headerGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        Grid.SetColumn(titleStack, 0);
        Grid.SetColumn(toggleBtn, 1);
        headerGrid.Children.Add(titleStack);
        headerGrid.Children.Add(toggleBtn);

        var offDesc = new TextBlock
        {
            Text = "Turn on to host a touch remote website directly from this PC over your local Wi-Fi network. Scan the QR code with any iPhone, Android phone, or tablet to control slides, schedule items, blackout, looks, timers, and alerts. Protected by a unique 128-bit access code.",
            FontSize = 12,
            Opacity = 0.82,
            TextWrapping = TextWrapping.Wrap
        };

        var remoteModeBtn = new Button { Content = "Remote", Padding = new Thickness(8, 4, 8, 4), FontSize = 11 };
        var stageModeBtn = new Button { Content = "Stage", Padding = new Thickness(8, 4, 8, 4), FontSize = 11 };
        var chordsModeBtn = new Button { Content = "Chords", Padding = new Thickness(8, 4, 8, 4), FontSize = 11 };
        var captionsModeBtn = new Button { Content = "Captions", Padding = new Thickness(8, 4, 8, 4), FontSize = 11 };
        var modeRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 4 };
        modeRow.Children.Add(remoteModeBtn);
        modeRow.Children.Add(stageModeBtn);
        modeRow.Children.Add(chordsModeBtn);
        modeRow.Children.Add(captionsModeBtn);

        var qrControl = new QrCodeControl(compact ? 184 : 164);
        var instructionsText = new TextBlock { FontSize = 11.5, Opacity = 0.85, TextWrapping = TextWrapping.Wrap };
        var urlBox = new TextBox { IsReadOnly = true, FontFamily = new Microsoft.UI.Xaml.Media.FontFamily("Consolas"), FontSize = 11 };

        var copyBtn = new Button { Content = "Copy Link" };
        var regenBtn = new Button { Content = "New Access Code" };
        var actionRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        actionRow.Children.Add(copyBtn);
        actionRow.Children.Add(regenBtn);

        var securityNote = new TextBlock
        {
            Text = "Local HTTP over Wi-Fi only — rotate the access code anytime to disconnect previously paired phones.",
            FontSize = 10.5,
            Opacity = 0.68,
            TextWrapping = TextWrapping.Wrap
        };

        var detailsStack = new StackPanel { Spacing = 8 };
        detailsStack.Children.Add(instructionsText);
        detailsStack.Children.Add(urlBox);
        detailsStack.Children.Add(actionRow);
        detailsStack.Children.Add(securityNote);

        UIElement activeContent;
        if (compact)
        {
            var col = new StackPanel { Spacing = 10 };
            col.Children.Add(qrControl);
            col.Children.Add(detailsStack);
            activeContent = col;
        }
        else
        {
            var rowGrid = new Grid { ColumnSpacing = 16 };
            rowGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            rowGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            Grid.SetColumn(qrControl, 0);
            Grid.SetColumn(detailsStack, 1);
            rowGrid.Children.Add(qrControl);
            rowGrid.Children.Add(detailsStack);
            activeContent = rowGrid;
        }

        // Inline Firewall Status / Fix Card (visible while Phone Remote is enabled)
        var fwBannerTitle = new TextBlock { FontSize = 12, FontWeight = Microsoft.UI.Text.FontWeights.SemiBold, TextWrapping = TextWrapping.Wrap };
        var fwBannerDetail = new TextBlock { FontSize = 11, Opacity = 0.85, TextWrapping = TextWrapping.Wrap };
        var fwFixBtn = new Button
        {
            Background = new SolidColorBrush(ColorHelper.FromArgb(255, 245, 158, 11)),
            Foreground = new SolidColorBrush(ColorHelper.FromArgb(255, 11, 15, 25))
        };
        var fwSettingsBtn = new Button { Content = "Firewall Settings" };
        var fwRecheckBtn = new Button { Content = "Re-check" };
        var fwActionRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6 };
        fwActionRow.Children.Add(fwFixBtn);
        fwActionRow.Children.Add(fwSettingsBtn);
        fwActionRow.Children.Add(fwRecheckBtn);

        var fwCardStack = new StackPanel { Spacing = 6 };
        fwCardStack.Children.Add(fwBannerTitle);
        fwCardStack.Children.Add(fwBannerDetail);
        fwCardStack.Children.Add(fwActionRow);

        var fwStatusBorder = new Border
        {
            CornerRadius = new CornerRadius(8),
            BorderThickness = new Thickness(1),
            Padding = new Thickness(10, 8, 10, 8),
            Visibility = Visibility.Collapsed,
            Child = fwCardStack
        };

        fwFixBtn.Click += (_, _) => RunGuarded("firewall fix", FixFirewallForPhoneRemoteAsync);
        fwSettingsBtn.Click += (_, _) => WindowsFirewallService.OpenWindowsFirewallSettings();
        fwRecheckBtn.Click += (_, _) => RunGuarded("firewall inspect", RefreshFirewallStatusAsync);

        var activeWrap = new StackPanel { Spacing = 10 };
        activeWrap.Children.Add(modeRow);
        activeWrap.Children.Add(fwStatusBorder);
        activeWrap.Children.Add(activeContent);

        void RefreshLocal()
        {
            bool running = _stageServerPort != 0;
            statusDot.Background = new SolidColorBrush(running
                ? ColorHelper.FromArgb(255, 16, 185, 129)
                : ColorHelper.FromArgb(255, 148, 163, 184));
            statusLabel.Text = running ? $"Active on port {_stageServerPort}" : "Off by default";
            toggleBtn.Content = running ? "Turn Off" : "Enable";
            toggleBtn.Background = running
                ? new SolidColorBrush(ColorHelper.FromArgb(255, 220, 38, 38))
                : cyanBr;
            toggleBtn.Foreground = new SolidColorBrush(running
                ? Colors.White
                : ColorHelper.FromArgb(255, 8, 10, 15));

            offDesc.Visibility = running ? Visibility.Collapsed : Visibility.Visible;
            activeWrap.Visibility = running ? Visibility.Visible : Visibility.Collapsed;

            if (!running)
            {
                qrControl.SetPayload(null);
                fwStatusBorder.Visibility = Visibility.Collapsed;
                return;
            }

            if (_firewallDiagnosis.IsBlocking)
            {
                fwStatusBorder.Visibility = Visibility.Visible;
                fwStatusBorder.Background = new SolidColorBrush(ColorHelper.FromArgb(32, 245, 158, 11));
                fwStatusBorder.BorderBrush = new SolidColorBrush(ColorHelper.FromArgb(140, 245, 158, 11));
                fwBannerTitle.Text = "Windows Firewall Blocking Phone Remote";
                fwBannerTitle.Foreground = new SolidColorBrush(ColorHelper.FromArgb(255, 251, 191, 36));
                fwBannerDetail.Text = _firewallDiagnosis.Detail;
                fwBannerDetail.Visibility = Visibility.Visible;
                fwFixBtn.Content = _fixingFirewall ? "Updating Firewall…" : _firewallDiagnosis.FixButtonTitle;
                fwFixBtn.IsEnabled = !_fixingFirewall;
                fwFixBtn.Visibility = _firewallDiagnosis.CanAutoFix ? Visibility.Visible : Visibility.Collapsed;
                fwSettingsBtn.Visibility = Visibility.Visible;
                fwRecheckBtn.IsEnabled = !_checkingFirewall;
            }
            else if (_firewallDiagnosis.IsAllowed)
            {
                fwStatusBorder.Visibility = Visibility.Visible;
                fwStatusBorder.Background = new SolidColorBrush(ColorHelper.FromArgb(24, 16, 185, 129));
                fwStatusBorder.BorderBrush = new SolidColorBrush(ColorHelper.FromArgb(90, 16, 185, 129));
                fwBannerTitle.Text = _firewallDiagnosis.Summary;
                fwBannerTitle.Foreground = new SolidColorBrush(ColorHelper.FromArgb(255, 52, 211, 153));
                fwBannerDetail.Visibility = Visibility.Collapsed;
                fwFixBtn.Visibility = Visibility.Collapsed;
                fwSettingsBtn.Visibility = Visibility.Collapsed;
                fwRecheckBtn.IsEnabled = !_checkingFirewall;
            }
            else if (_checkingFirewall)
            {
                fwStatusBorder.Visibility = Visibility.Visible;
                fwStatusBorder.Background = elevatedBr;
                fwStatusBorder.BorderBrush = borderBr;
                fwBannerTitle.Text = "Checking Windows Defender Firewall…";
                fwBannerTitle.Foreground = null;
                fwBannerDetail.Visibility = Visibility.Collapsed;
                fwFixBtn.Visibility = Visibility.Collapsed;
                fwSettingsBtn.Visibility = Visibility.Collapsed;
                fwRecheckBtn.IsEnabled = false;
            }
            else
            {
                fwStatusBorder.Visibility = Visibility.Collapsed;
            }

            var host = LocalNetworkAddress();
            var url = qrTargetMode switch
            {
                1 => $"http://{host}:{_stageServerPort}/stage",
                2 => _vm.BuildMusicianChordsUrl(host, _stageServerPort),
                3 => _vm.BuildCaptionsUrl(host, _stageServerPort),
                _ => _vm.BuildRemoteUrl(host, _stageServerPort)
            };
            urlBox.Text = url;
            qrControl.SetPayload(url);
            instructionsText.Text = qrTargetMode switch
            {
                1 => "Scan on a stage tablet to open the live confidence display (current slide, next slide, timer & notes).",
                2 => "Scan on band iPads for live ChordPro charts with per-device transpose (-6..+6) & Nashville numbers.",
                3 => "Scan on congregant phones for WCAG AAA high-contrast live captions & adjustable text size.",
                _ => "Point your phone's camera at this QR code while on the same Wi-Fi network to open the touch remote control."
            };

            var darkFg = new SolidColorBrush(ColorHelper.FromArgb(255, 8, 10, 15));
            remoteModeBtn.Background = qrTargetMode == 0 ? cyanBr : null;
            remoteModeBtn.Foreground = qrTargetMode == 0 ? darkFg : null;
            stageModeBtn.Background = qrTargetMode == 1 ? cyanBr : null;
            stageModeBtn.Foreground = qrTargetMode == 1 ? darkFg : null;
            chordsModeBtn.Background = qrTargetMode == 2 ? cyanBr : null;
            chordsModeBtn.Foreground = qrTargetMode == 2 ? darkFg : null;
            captionsModeBtn.Background = qrTargetMode == 3 ? cyanBr : null;
            captionsModeBtn.Foreground = qrTargetMode == 3 ? darkFg : null;
            regenBtn.Visibility = qrTargetMode == 0 ? Visibility.Visible : Visibility.Collapsed;
        }

        toggleBtn.Click += (_, _) => OnToggleStageServer(this, new RoutedEventArgs());
        remoteModeBtn.Click += (_, _) => { qrTargetMode = 0; RefreshLocal(); };
        stageModeBtn.Click += (_, _) => { qrTargetMode = 1; RefreshLocal(); };
        chordsModeBtn.Click += (_, _) => { qrTargetMode = 2; RefreshLocal(); };
        captionsModeBtn.Click += (_, _) => { qrTargetMode = 3; RefreshLocal(); };
        copyBtn.Click += (_, _) =>
        {
            if (string.IsNullOrEmpty(urlBox.Text)) return;
            try
            {
                var dp = new global::Windows.ApplicationModel.DataTransfer.DataPackage();
                dp.SetText(urlBox.Text);
                global::Windows.ApplicationModel.DataTransfer.Clipboard.SetContent(dp);
                copyBtn.Content = "Copied!";
            }
            catch { }
        };
        regenBtn.Click += (_, _) =>
        {
            _vm.RegenerateRemoteAccessToken();
            _refreshPhoneRemoteFlyout?.Invoke();
            _refreshPhoneRemoteSettings?.Invoke();
            RefreshLocal();
            ShowNotice("Generated a new Phone Remote access code — previously paired phones must scan the updated QR code.");
        };

        RefreshLocal();
        refresh = RefreshLocal;

        var rootStack = new StackPanel { Spacing = 10 };
        rootStack.Children.Add(headerGrid);
        rootStack.Children.Add(offDesc);
        rootStack.Children.Add(activeWrap);

        if (compact) return rootStack;
        return new Border
        {
            Background = elevatedBr,
            BorderBrush = borderBr,
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(10),
            Padding = new Thickness(14),
            Child = rootStack
        };
    }

    private string ExportWindowsUiPreferencesJson()
    {
        var modeStr = _vm.AppearanceMode switch
        {
            PrezentAppearanceMode.Light => "light",
            PrezentAppearanceMode.LowLight => "low_light",
            _ => "dark"
        };
        var payload = new BackupPreferencesPayload(
            Platform: "windows",
            Mode: modeStr,
            DimLevel: _vm.LowLightDimLevel,
            WarmFilter: _vm.LowLightWarmFilter,
            PreventSleepWhileOpen: _vm.PreventSleepWhileOpen,
            AudienceDisplay: _audienceDisplay,
            ShowHouseOfWorship: _showHouseOfWorship,
            AdvanceScheduleAfterGoLive: _advanceScheduleAfterGoLive,
            CcliLicenseNumber: _ccliLicenseNumber,
            RtmpUrl: _rtmpUrl);
        return JsonSerializer.Serialize(payload, new JsonSerializerOptions { WriteIndented = true });
    }

    private void ApplyWindowsUiPreferencesJson(string json)
    {
        if (string.IsNullOrWhiteSpace(json)) return;
        try
        {
            using var doc = JsonDocument.Parse(json);
            var root = doc.RootElement;
            if (root.ValueKind != JsonValueKind.Object) return;

            if ((root.TryGetProperty("Mode", out var modeEl) || root.TryGetProperty("appearanceMode", out modeEl))
                && modeEl.ValueKind == JsonValueKind.String)
            {
                var mode = modeEl.GetString() switch
                {
                    "light" => PrezentAppearanceMode.Light,
                    "low_light" or "lowLight" => PrezentAppearanceMode.LowLight,
                    _ => PrezentAppearanceMode.Dark
                };
                _vm.SetAppearanceMode(mode);
            }
            if ((root.TryGetProperty("DimLevel", out var dimEl) || root.TryGetProperty("lowLightDimLevel", out dimEl))
                && dimEl.TryGetDouble(out var dimVal))
            {
                _vm.LowLightDimLevel = Math.Clamp(dimVal, 0.15, 0.78);
            }
            if ((root.TryGetProperty("WarmFilter", out var warmEl) || root.TryGetProperty("lowLightWarmFilter", out warmEl))
                && (warmEl.ValueKind == JsonValueKind.True || warmEl.ValueKind == JsonValueKind.False))
            {
                _vm.LowLightWarmFilter = warmEl.GetBoolean();
            }
            if ((root.TryGetProperty("PreventSleepWhileOpen", out var sleepEl) || root.TryGetProperty("preventSleepWhileOpen", out sleepEl))
                && (sleepEl.ValueKind == JsonValueKind.True || sleepEl.ValueKind == JsonValueKind.False))
            {
                _vm.SetPreventSleepWhileOpen(sleepEl.GetBoolean());
            }
            if ((root.TryGetProperty("ShowHouseOfWorship", out var howEl) || root.TryGetProperty("showHouseOfWorship", out howEl))
                && (howEl.ValueKind == JsonValueKind.True || howEl.ValueKind == JsonValueKind.False))
            {
                _showHouseOfWorship = howEl.GetBoolean();
            }
            if ((root.TryGetProperty("AdvanceScheduleAfterGoLive", out var advEl) || root.TryGetProperty("advanceScheduleAfterGoLive", out advEl))
                && (advEl.ValueKind == JsonValueKind.True || advEl.ValueKind == JsonValueKind.False))
            {
                _advanceScheduleAfterGoLive = advEl.GetBoolean();
                if (_classicShell is not null) _classicShell.AdvanceScheduleAfterGoLive = _advanceScheduleAfterGoLive;
            }
            if ((root.TryGetProperty("CcliLicenseNumber", out var ccliEl) || root.TryGetProperty("ccliLicenseNumber", out ccliEl))
                && ccliEl.ValueKind == JsonValueKind.String)
            {
                _ccliLicenseNumber = ccliEl.GetString() ?? "";
            }
            if ((root.TryGetProperty("RtmpUrl", out var rtmpEl) || root.TryGetProperty("captureRtmpUrl", out rtmpEl))
                && rtmpEl.ValueKind == JsonValueKind.String)
            {
                var rtmp = rtmpEl.GetString();
                if (!string.IsNullOrWhiteSpace(rtmp)) _rtmpUrl = rtmp;
            }
            if (root.TryGetProperty("AudienceDisplay", out var dispEl) && dispEl.ValueKind == JsonValueKind.Object)
            {
                var chosen = JsonSerializer.Deserialize<AudienceDisplayChoice>(dispEl.GetRawText());
                _audienceDisplay = chosen is { Name.Length: > 0 } ? chosen : null;
            }

            ApplyAppearanceVisuals();
        }
        catch
        {
            // Ignore malformed or cross-platform preference keys cleanly.
        }
    }

    private static string SanitizeFilenameStem(string raw, string fallback)
    {
        var trimmed = (raw ?? "").Trim();
        foreach (var ch in Path.GetInvalidFileNameChars()) trimmed = trimmed.Replace(ch, '-');
        return string.IsNullOrWhiteSpace(trimmed) ? fallback : trimmed;
    }

    private async Task<string?> PickSaveFileAsync(string suggestedFileName, string fileTypeLabel, string extension)
    {
        var picker = new global::Windows.Storage.Pickers.FileSavePicker
        {
            SuggestedStartLocation = global::Windows.Storage.Pickers.PickerLocationId.DocumentsLibrary,
            SuggestedFileName = suggestedFileName
        };
        picker.FileTypeChoices.Add(fileTypeLabel, new List<string> { extension });
        var hwnd = WinRT.Interop.WindowNative.GetWindowHandle(this);
        WinRT.Interop.InitializeWithWindow.Initialize(picker, hwnd);
        var file = await picker.PickSaveFileAsync();
        return file?.Path;
    }

    private async Task<string?> PickOpenFileAsync(params string[] extensions)
    {
        var picker = new global::Windows.Storage.Pickers.FileOpenPicker
        {
            SuggestedStartLocation = global::Windows.Storage.Pickers.PickerLocationId.DocumentsLibrary
        };
        foreach (var ext in extensions) picker.FileTypeFilter.Add(ext);
        var hwnd = WinRT.Interop.WindowNative.GetWindowHandle(this);
        WinRT.Interop.InitializeWithWindow.Initialize(picker, hwnd);
        var file = await picker.PickSingleFileAsync();
        return file?.Path;
    }

    private async Task<string?> PickFolderAsync()
    {
        var picker = new global::Windows.Storage.Pickers.FolderPicker
        {
            SuggestedStartLocation = global::Windows.Storage.Pickers.PickerLocationId.VideosLibrary
        };
        picker.FileTypeFilter.Add("*");
        var hwnd = WinRT.Interop.WindowNative.GetWindowHandle(this);
        WinRT.Interop.InitializeWithWindow.Initialize(picker, hwnd);
        var folder = await picker.PickSingleFolderAsync();
        return folder?.Path;
    }

    private void OnSaveScheduleFile(object sender, RoutedEventArgs e) => RunGuarded("save schedule", SaveCurrentScheduleOrPromptAsync);
    private void OnSaveScheduleFileAs(object sender, RoutedEventArgs e) => RunGuarded("save schedule as", SaveScheduleAsAsync);
    private void OnOpenScheduleFile(object sender, RoutedEventArgs e) => RunGuarded("open schedule", OpenScheduleFileAsync);
    private void OnImportScheduleFile(object sender, RoutedEventArgs e) => RunGuarded("import schedule", ImportScheduleFileAsync);
    private void OnExportBundle(object sender, RoutedEventArgs e) => RunGuarded("export schedule bundle", ExportScheduleBundleAsync);
    private void OnClearSchedule(object sender, RoutedEventArgs e) => ClearActiveSchedule();
    private void OnCreateBackup(object sender, RoutedEventArgs e) => RunGuarded("create backup", () => CreateFullBackupAsync(_backupIncludeMedia));
    private void OnRestoreBackup(object sender, RoutedEventArgs e) => RunGuarded("restore backup", RestoreFullBackupFromMenuAsync);

    private async Task SaveCurrentScheduleOrPromptAsync()
    {
        if (!string.IsNullOrEmpty(_vm.CurrentScheduleFilePath))
        {
            await SaveScheduleToPathAsync(_vm.CurrentScheduleFilePath, includeMedia: false);
        }
        else
        {
            await SaveScheduleAsAsync();
        }
    }

    private async Task SaveScheduleAsAsync()
    {
        if (_longTaskRunning || _vm.IsBusy) return;
        var stem = SanitizeFilenameStem(_vm.CurrentScheduleDisplayName, "SundayService");
        var dest = await PickSaveFileAsync(stem, "Prezent Schedule (.pztsched)", ".pztsched");
        if (string.IsNullOrEmpty(dest)) return;
        await SaveScheduleToPathAsync(dest, includeMedia: false);
    }

    private async Task ExportScheduleBundleAsync()
    {
        if (_longTaskRunning || _vm.IsBusy) return;
        var stem = SanitizeFilenameStem(_vm.CurrentScheduleDisplayName, "SundayService");
        var dest = await PickSaveFileAsync(stem, "Prezent Portable Service Bundle (.pztpkg)", ".pztpkg");
        if (string.IsNullOrEmpty(dest)) return;
        await SaveScheduleToPathAsync(dest, includeMedia: true);
    }

    private async Task SaveScheduleToPathAsync(string destPath, bool includeMedia)
    {
        if (_longTaskRunning || _vm.IsBusy) return;
        _longTaskRunning = true;
        try
        {
            var res = await _vm.SaveScheduleFileAsync(destPath, scheduleNameOverride: null, includeMedia: includeMedia);
            ShowNotice(res.Ok
                ? res.Message
                : $"Could not save schedule “{Path.GetFileName(destPath)}”: {res.Message}");
        }
        catch (Exception ex)
        {
            CrashLog.Write("save schedule", ex);
            ShowNotice($"Could not save schedule: {ex.Message}");
        }
        finally
        {
            _longTaskRunning = false;
        }
    }

    private Task OpenScheduleFileAsync() => LoadScheduleWithPickerAsync(replaceExisting: true);
    private Task ImportScheduleFileAsync() => LoadScheduleWithPickerAsync(replaceExisting: false);

    private async Task LoadScheduleWithPickerAsync(bool replaceExisting)
    {
        if (_longTaskRunning || _vm.IsBusy) return;
        var src = await PickOpenFileAsync(".pztsched", ".pztpkg");
        if (string.IsNullOrEmpty(src)) return;
        _longTaskRunning = true;
        try
        {
            var res = await _vm.LoadScheduleFileAsync(src, replaceExisting: replaceExisting);
            ShowNotice(res.Ok
                ? res.Message
                : $"Could not load schedule “{Path.GetFileName(src)}”: {res.Message}");
        }
        catch (Exception ex)
        {
            CrashLog.Write("load schedule", ex);
            ShowNotice($"Could not load schedule: {ex.Message}");
        }
        finally
        {
            _longTaskRunning = false;
        }
    }

    private void ClearActiveSchedule()
    {
        if (_vm.ClearSchedule())
        {
            ShowNotice("Cleared active schedule.");
        }
    }

    private async Task<BackupSummaryDto?> CreateFullBackupAsync(bool includeMedia)
    {
        if (_longTaskRunning || _vm.IsBusy) return null;
        var suggested = $"Prezent_Backup_{DateTime.Now:yyyy-MM-dd}";
        var dest = await PickSaveFileAsync(suggested, "Prezent Full Configuration Backup (.pztbackup)", ".pztbackup");
        if (string.IsNullOrEmpty(dest)) return null;

        _longTaskRunning = true;
        try
        {
            var prefsJson = ExportWindowsUiPreferencesJson();
            var res = await _vm.CreateBackupAsync(dest, prefsJson, includeMedia);
            ShowNotice(res.Ok
                ? $"Full configuration backup saved to {Path.GetFileName(dest)} ({res.ItemsCount} items · {res.ScreensCount} screens · {res.FormattedSize})."
                : $"Full configuration backup failed: {res.Message}");
            return res;
        }
        catch (Exception ex)
        {
            CrashLog.Write("create backup", ex);
            ShowNotice($"Full configuration backup failed: {ex.Message}");
            return null;
        }
        finally
        {
            _longTaskRunning = false;
        }
    }

    private async Task RestoreFullBackupFromMenuAsync()
    {
        if (_longTaskRunning || _vm.IsBusy) return;
        var src = await PickOpenFileAsync(".pztbackup");
        if (string.IsNullOrEmpty(src)) return;

        var info = _vm.InspectBackup(src);
        if (!info.Ok)
        {
            ShowNotice($"Invalid backup file: {info.Message}");
            return;
        }

        var fileName = Path.GetFileName(src);
        var dateStr = string.IsNullOrWhiteSpace(info.CreatedAt)
            ? "Unknown date"
            : info.CreatedAt.Replace("T", " ").Replace("Z", " UTC");
        var mediaNote = info.MediaFilesCount > 0 ? $" · {info.MediaFilesCount} media file(s)" : "";
        var dlg = new ContentDialog
        {
            Title = $"Restore full configuration from “{fileName}”?",
            Content = $"Created: {dateStr}\n" +
                      $"Contents: {info.ItemsCount} library items · {info.SchedulesCount} schedule(s) · {info.ScreensCount} screen(s) · {info.ThemesCount} theme(s) · {info.MacrosCount} macro(s){mediaNote} ({info.FormattedSize})\n\n" +
                      "Restoring replaces your current Prezent library, screen geometry, looks, schedules, and settings immediately.",
            PrimaryButtonText = "Restore Backup",
            CloseButtonText = "Cancel",
            DefaultButton = ContentDialogButton.Close
        };

        if (await ShowDialogAsync(dlg) == ContentDialogResult.Primary)
        {
            await ExecuteRestoreBackupAsync(src);
        }
    }

    private async Task<bool> ExecuteRestoreBackupAsync(string srcPath)
    {
        if (_longTaskRunning || _vm.IsBusy) return false;
        _longTaskRunning = true;
        try
        {
            var sw = System.Diagnostics.Stopwatch.StartNew();
            var outcome = await _vm.RestoreBackupAsync(srcPath);
            var ms = Math.Max(1L, sw.ElapsedMilliseconds);
            if (outcome.Summary.Ok)
            {
                if (!string.IsNullOrWhiteSpace(outcome.UiPreferencesJson))
                {
                    ApplyWindowsUiPreferencesJson(outcome.UiPreferencesJson);
                }
                ApplyWorkspaceMode(_vm.WorkspaceMode);
                UpdateGpuBadge();
                ShowNotice($"Restored backup “{Path.GetFileName(srcPath)}” in {ms} ms ({outcome.Summary.ItemsCount} items, {outcome.Summary.ScreensCount} screens).");
                return true;
            }
            ShowNotice($"Could not restore backup “{Path.GetFileName(srcPath)}”: {outcome.Summary.Message}");
            return false;
        }
        catch (Exception ex)
        {
            CrashLog.Write("restore backup", ex);
            ShowNotice($"Could not restore backup: {ex.Message}");
            return false;
        }
        finally
        {
            _longTaskRunning = false;
        }
    }

    private async Task ConfirmQuitWhileLiveAsync()
    {
        var reasons = new List<string>();
        if (_vm.IsAudienceOutputOpen) reasons.Add("the audience output is live");
        if (_vm.IsBusy || _longTaskRunning) reasons.Add("an import or export is still running");
        var summary = reasons.Count > 0 ? string.Join(" and ", reasons) : "a live output is active";
        var dlg = new ContentDialog
        {
            Title = "Quit Prezent while live?",
            Content = $"Quitting now will interrupt your show because {summary}. Are you sure you want to close Prezent?",
            PrimaryButtonText = "Quit Anyway",
            CloseButtonText = "Keep Running",
            DefaultButton = ContentDialogButton.Close
        };
        if (await ShowDialogAsync(dlg) == ContentDialogResult.Primary)
        {
            _allowClose = true;
            Close();
        }
    }

    private async void OnExportCcli(object sender, RoutedEventArgs e)
    {
        if (_longTaskRunning || _vm.IsBusy) return;
        _longTaskRunning = true;
        try
        {
            var dest = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory), "Prezent_CCLI_Report.csv");
            var ok = await _vm.ExportCcliReportAsync(dest, "csv");
            ShowNotice(ok
                ? $"CCLI usage report exported to {dest}"
                : $"Could not export CCLI usage report to {dest}.");
        }
        catch (Exception ex)
        {
            CrashLog.Write("export ccli", ex);
            ShowNotice($"Could not export CCLI usage report: {ex.Message}");
        }
        finally
        {
            _longTaskRunning = false;
        }
    }

    private void OnOpenSettings(object sender, RoutedEventArgs e) => RunGuarded("settings", () => ShowSettingsDialogAsync(0));
    private void OnOpenSettingsScreens(object sender, RoutedEventArgs e) => RunGuarded("settings", () => ShowSettingsDialogAsync(1));
    private void OnOpenThemeDesigner(object sender, RoutedEventArgs e) => RunGuarded("theme designer", ShowThemeDesignerAsync);
    private void OnOpenQuickSearch(object sender, RoutedEventArgs e) => RunGuarded("quick search", ShowQuickSearchAsync);
    private void OnOpenSongSelect(object sender, RoutedEventArgs e) => RunGuarded("songselect", ShowSongSelectAsync);

    private void OnQuickEditCurrentSlide(object sender, RoutedEventArgs e)
    {
        SlideDto? target = null;
        if (_vm.LiveItemId == _vm.SelectedItemId && _vm.LiveSlideIndex >= 0 && _vm.LiveSlideIndex < _vm.SelectedSlides.Count)
            target = _vm.SelectedSlides[_vm.LiveSlideIndex];
        else if (_vm.SelectedSlides.Count > 0)
            target = _vm.SelectedSlides[0];
        if (target is not null)
        {
            RunGuarded("quick edit slide", () => ShowQuickEditSlideAsync(target));
        }
    }

    private async Task ShowThemeDesignerAsync()
    {
        var dlg = ThemeDesignerDialog.Create(_vm, ShowNotice);
        await ShowDialogAsync(dlg);
    }

    private async Task ShowQuickSearchAsync()
    {
        var dlg = QuickSearchDialog.Create(_vm, ShowNotice);
        await ShowDialogAsync(dlg);
    }

    private async Task ShowSongSelectAsync()
    {
        var dlg = SongSelectDialog.Create(_vm, ShowNotice);
        await ShowDialogAsync(dlg);
    }

    private async Task ShowQuickEditSlideAsync(SlideDto slide)
    {
        var dlg = QuickSlideEditDialog.CreateSlideEditor(_vm, slide, ShowNotice);
        await ShowDialogAsync(dlg);
    }

    private async Task ShowArrangementEditorAsync(string itemId, SongArrangementDto? existing)
    {
        var dlg = QuickSlideEditDialog.CreateArrangementEditor(_vm, itemId, existing, ShowNotice);
        await ShowDialogAsync(dlg);
    }

    private async Task ShowSettingsDialogAsync(int initialPivotIndex)
    {
        if (_vm.IsBoothLocked) return;   // Settings is locked in Volunteer Booth Mode
        // Already open: bring it forward on the requested page instead of building a second one.
        if (_settingsWindow is not null)
        {
            if (_settingsPivot is not null && initialPivotIndex >= 0 && initialPivotIndex < _settingsPivot.Items.Count)
                _settingsPivot.SelectedIndex = initialPivotIndex;
            _settingsWindow.Activate();
            return;
        }
        double hostW = RootGrid.ActualWidth > 200 ? RootGrid.ActualWidth : 1200;
        double hostH = RootGrid.ActualHeight > 200 ? RootGrid.ActualHeight : 800;
        double pivotW = Math.Clamp(hostW - 120, 680, 900);
        double pivotH = Math.Clamp(hostH - 180, 480, 680);
        var pivot = new Pivot { SelectedIndex = initialPivotIndex, Width = pivotW, Height = pivotH };

        // 1. General (includes Operator Interface Mode switcher removed from top bar!)
        var modeCombo = new ComboBox { Header = "Operator Interface Mode", Width = 340 };
        modeCombo.Items.Add("Studio (ProPresenter-Familiar)");
        modeCombo.Items.Add("Classic (EasyWorship-Familiar)");
        modeCombo.SelectedIndex = _vm.WorkspaceMode == PrezentWorkspaceMode.Classic ? 1 : 0;
        modeCombo.SelectionChanged += (_, _) =>
        {
            ApplyWorkspaceMode(modeCombo.SelectedIndex == 1 ? PrezentWorkspaceMode.Classic : PrezentWorkspaceMode.Studio);
        };

        var advGoLiveToggle = new ToggleSwitch { Header = "Advance Schedule after Go Live is pressed (EasyWorship Classic)", IsOn = _advanceScheduleAfterGoLive };
        advGoLiveToggle.Toggled += (_, _) =>
        {
            _advanceScheduleAfterGoLive = advGoLiveToggle.IsOn;
            if (_classicShell is not null) _classicShell.AdvanceScheduleAfterGoLive = _advanceScheduleAfterGoLive;
        };

        var howToggle = new ToggleSwitch { Header = "Show House of Worship Integrations (Bibles, SongSelect, PCO, Copyright)", IsOn = _showHouseOfWorship };
        howToggle.Toggled += (_, _) => _showHouseOfWorship = howToggle.IsOn;

        var localeBox = new ComboBox { Header = "Preferred Language", Width = 220 };
        string[] locales = { "en", "es", "pt", "fr", "de", "ko", "ar", "he" };
        foreach (var l in locales) localeBox.Items.Add(l.ToUpperInvariant());
        localeBox.SelectedIndex = 0;
        localeBox.SelectionChanged += (_, _) =>
        {
            if (localeBox.SelectedIndex >= 0) _vm.SetLocale(locales[localeBox.SelectedIndex]);
        };

        var cc = _vm.GetCopyrightConfig();
        if (!string.IsNullOrEmpty(cc.CcliLicenseNumber)) _ccliLicenseNumber = cc.CcliLicenseNumber;
        bool suppressCopyrightSync = false;

        var copyrightEnableToggle = new ToggleSwitch
        {
            Header = "Render Legal Copyright & CCLI Footer on Song Slides",
            OnContent = "Active on live output",
            OffContent = "Hidden",
            IsOn = cc.Mode != PrezentCopyrightDisplayMode.Off
        };

        var copyrightModeCombo = new ComboBox { Header = "Show Copyright Overlay On", Width = 220 };
        copyrightModeCombo.Items.Add("First Slide Only");
        copyrightModeCombo.Items.Add("Last Slide Only");
        copyrightModeCombo.Items.Add("First & Last Slides");
        copyrightModeCombo.Items.Add("All Slides");
        copyrightModeCombo.SelectedIndex = cc.Mode switch
        {
            PrezentCopyrightDisplayMode.LastSlide => 1,
            PrezentCopyrightDisplayMode.FirstAndLast => 2,
            PrezentCopyrightDisplayMode.AllSlides => 3,
            _ => 0
        };
        copyrightModeCombo.IsEnabled = copyrightEnableToggle.IsOn;

        var ccliBox = new TextBox { Header = "Organization CCLI License #", Text = _ccliLicenseNumber, PlaceholderText = "e.g. 1234567", Width = 220 };
        var showTitleChk = new CheckBox { Content = "Song Title", IsChecked = cc.ShowTitle };
        var showAuthorChk = new CheckBox { Content = "Author", IsChecked = cc.ShowAuthor };
        var showCopyrightChk = new CheckBox { Content = "Copyright", IsChecked = cc.ShowCopyright };
        var showCcliChk = new CheckBox { Content = "CCLI Numbers", IsChecked = cc.ShowCcli };

        void PushCopyrightConfig()
        {
            if (suppressCopyrightSync) return;
            _ccliLicenseNumber = ccliBox.Text.Trim();
            copyrightModeCombo.IsEnabled = copyrightEnableToggle.IsOn;
            var mode = !copyrightEnableToggle.IsOn
                ? PrezentCopyrightDisplayMode.Off
                : copyrightModeCombo.SelectedIndex switch
                {
                    1 => PrezentCopyrightDisplayMode.LastSlide,
                    2 => PrezentCopyrightDisplayMode.FirstAndLast,
                    3 => PrezentCopyrightDisplayMode.AllSlides,
                    _ => PrezentCopyrightDisplayMode.FirstSlide
                };
            _vm.SetCopyrightConfig(new CopyrightConfigDto(
                mode,
                cc.FontSizeRatio,
                showTitleChk.IsChecked == true,
                showAuthorChk.IsChecked == true,
                showCopyrightChk.IsChecked == true,
                showCcliChk.IsChecked == true,
                _ccliLicenseNumber));
        }

        copyrightEnableToggle.Toggled += (_, _) => PushCopyrightConfig();
        copyrightModeCombo.SelectionChanged += (_, _) => PushCopyrightConfig();
        ccliBox.TextChanged += (_, _) => PushCopyrightConfig();
        showTitleChk.Checked += (_, _) => PushCopyrightConfig();
        showTitleChk.Unchecked += (_, _) => PushCopyrightConfig();
        showAuthorChk.Checked += (_, _) => PushCopyrightConfig();
        showAuthorChk.Unchecked += (_, _) => PushCopyrightConfig();
        showCopyrightChk.Checked += (_, _) => PushCopyrightConfig();
        showCopyrightChk.Unchecked += (_, _) => PushCopyrightConfig();
        showCcliChk.Checked += (_, _) => PushCopyrightConfig();
        showCcliChk.Unchecked += (_, _) => PushCopyrightConfig();
        _ = suppressCopyrightSync;

        var copyrightFlagsRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 10 };
        copyrightFlagsRow.Children.Add(showTitleChk);
        copyrightFlagsRow.Children.Add(showAuthorChk);
        copyrightFlagsRow.Children.Add(showCopyrightChk);
        copyrightFlagsRow.Children.Add(showCcliChk);

        bool launchThemeDesignerAfterSettings = false;
        bool launchStageLayoutAfterSettings = false;
        bool launchWatchFoldersAfterSettings = false;
        Window? settingsWindowRef = null;
        var openThemeDesignerBtn = new Button { Content = "Open Visual Theme & Slide Designer…" };
        openThemeDesignerBtn.Click += (_, _) =>
        {
            launchThemeDesignerAfterSettings = true;
            settingsWindowRef?.Close();
        };
        var openStageLayoutBtn = new Button { Content = "Open Custom Stage Display Layout Editor…" };
        openStageLayoutBtn.Click += (_, _) =>
        {
            launchStageLayoutAfterSettings = true;
            settingsWindowRef?.Close();
        };
        var openWatchFoldersBtn = new Button { Content = "Open Watch Folders & Smart Media Library…" };
        openWatchFoldersBtn.Click += (_, _) =>
        {
            launchWatchFoldersAfterSettings = true;
            settingsWindowRef?.Close();
        };

        var transitionKindCombo = new ComboBox { Header = "Global Slide Transition Effect", Width = 280 };
        foreach (var lbl in new[] { "Cut (Instant)", "Dissolve", "Fade Through Black", "Slide Left", "Slide Right", "Push Up" })
            transitionKindCombo.Items.Add(lbl);
        transitionKindCombo.SelectedIndex = Math.Clamp((int)_vm.TransitionKind, 0, 5);
        transitionKindCombo.SelectionChanged += (_, _) =>
        {
            if (transitionKindCombo.SelectedIndex >= 0)
                _vm.SetTransitionKind((PrezentTransitionKind)transitionKindCombo.SelectedIndex);
        };

        var appearanceCombo = new ComboBox { Header = "Console Appearance (Booth Dark / Light / Low Light Crowd)", Width = 360 };
        appearanceCombo.Items.Add("Booth Dark (Default)");
        appearanceCombo.Items.Add("Light Mode (Daylight)");
        appearanceCombo.Items.Add("Low Light Mode (Crowd Stealth Dimming)");
        appearanceCombo.SelectedIndex = (int)_vm.AppearanceMode;
        appearanceCombo.SelectionChanged += (_, _) =>
        {
            if (appearanceCombo.SelectedIndex >= 0)
            {
                _vm.SetAppearanceMode((PrezentAppearanceMode)appearanceCombo.SelectedIndex);
                ApplyAppearanceVisuals();
            }
        };

        var dimSlider = new Slider
        {
            Header = "Low Light Crowd Dimmer (% — Console Only, Never Dims Live Output)",
            Minimum = 15,
            Maximum = 78,
            Value = Math.Round(_vm.LowLightDimLevel * 100),
            Width = 360
        };
        dimSlider.ValueChanged += (_, args) =>
        {
            _vm.LowLightDimLevel = args.NewValue / 100.0;
            if (_vm.AppearanceMode != PrezentAppearanceMode.LowLight)
            {
                _vm.SetAppearanceMode(PrezentAppearanceMode.LowLight);
                appearanceCombo.SelectedIndex = (int)PrezentAppearanceMode.LowLight;
            }
            ApplyAppearanceVisuals();
        };

        var warmToggle = new ToggleSwitch { Header = "Warm Sanctuary Filter (Cut Blue Glow in Crowd)", IsOn = _vm.LowLightWarmFilter };
        warmToggle.Toggled += (_, _) =>
        {
            _vm.LowLightWarmFilter = warmToggle.IsOn;
            ApplyAppearanceVisuals();
        };

        var keepAwakeSettingsToggle = new ToggleSwitch
        {
            Header = "Keep computer and displays awake while Prezent is open",
            OnContent = "Active — prevents display & system sleep",
            OffContent = "Off — Windows power settings active",
            IsOn = _vm.PreventSleepWhileOpen
        };
        keepAwakeSettingsToggle.Toggled += (_, _) =>
        {
            _vm.SetPreventSleepWhileOpen(keepAwakeSettingsToggle.IsOn);
            SaveAppearancePreferences();
        };

        var generalPanel = new StackPanel { Spacing = 10, Padding = new Thickness(0, 10, 0, 0) };
        generalPanel.Children.Add(keepAwakeSettingsToggle);
        generalPanel.Children.Add(BuildUpdateSettingsPanel());
        generalPanel.Children.Add(BuildTelemetrySettingsPanel());
        generalPanel.Children.Add(appearanceCombo);
        generalPanel.Children.Add(dimSlider);
        generalPanel.Children.Add(warmToggle);
        generalPanel.Children.Add(modeCombo);
        generalPanel.Children.Add(advGoLiveToggle);
        generalPanel.Children.Add(howToggle);
        generalPanel.Children.Add(localeBox);
        generalPanel.Children.Add(transitionKindCombo);
        generalPanel.Children.Add(openThemeDesignerBtn);
        generalPanel.Children.Add(openStageLayoutBtn);
        generalPanel.Children.Add(openWatchFoldersBtn);
        generalPanel.Children.Add(copyrightEnableToggle);
        generalPanel.Children.Add(copyrightModeCombo);
        generalPanel.Children.Add(ccliBox);
        generalPanel.Children.Add(copyrightFlagsRow);
        // Loaded plugins. One that failed is disabled by the core but stays listed, with the reason.
        var plugins = _vm.ListPlugins();
        if (plugins.Count != 0)
        {
            generalPanel.Children.Add(new TextBlock { Text = "Plugins", FontWeight = Microsoft.UI.Text.FontWeights.SemiBold });
            foreach (var plugin in plugins)
            {
                generalPanel.Children.Add(new TextBlock
                {
                    Text = $"{plugin.Name} {plugin.Version} — {plugin.StatusText}",
                    TextWrapping = TextWrapping.Wrap,
                    FontSize = 12
                });
            }
        }
        pivot.Items.Add(new PivotItem { Header = "General", Content = new ScrollViewer { Content = generalPanel } });

        // 2. Screens & Interactive Positioning Studio
        var screenStudio = new ScreenPositioningStudioControl(
            _vm,
            DispatcherQueue,
            _identifyManager,
            getAudienceChoice: () => _audienceDisplay,
            setAudienceChoice: choice =>
            {
                _audienceDisplay = choice;
                SaveAppearancePreferences();
                MoveOpenAudienceOutput();
            },
            toggleAudienceOutput: () => _vm.ToggleAudienceOutput(_vm.IsAudienceOutputOpen ? -1 : ResolveAudienceDisplayIndex(_vm.ListDisplays())),
            showNotice: ShowNotice,
            ownerHwnd: WinRT.Interop.WindowNative.GetWindowHandle(this));

        var videoInToggle = new ToggleSwitch { Header = "Enable Live Camera / Video Input (Layer 2)", IsOn = _vm.GetBroadcastStatus().LiveVideoInputEnabled != 0 };
        videoInToggle.Toggled += (_, _) => _vm.SetLiveVideoInputEnabled(videoInToggle.IsOn);
        // Off stays possible (a request from the web remote may have turned it on); on is not offered.
        if (!_vm.IsLiveCameraSupported && !videoInToggle.IsOn) videoInToggle.IsEnabled = false;

        var inputsCardStack = new StackPanel { Spacing = 8 };
        inputsCardStack.Children.Add(videoInToggle);
        if (!_vm.IsLiveCameraSupported)
        {
            inputsCardStack.Children.Add(new TextBlock { Text = EngineViewModel.CameraUnsupportedNotice, TextWrapping = TextWrapping.Wrap, FontSize = 12 });
        }
        var inputsCard = new Border
        {
            Background = Application.Current.Resources.TryGetValue("BoothElevatedBrush", out var eb) && eb is Brush elevatedBrush ? elevatedBrush : null,
            BorderBrush = Application.Current.Resources.TryGetValue("BoothBorderBrush", out var bb) && bb is Brush borderBrush ? borderBrush : null,
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(10),
            Padding = new Thickness(14),
            Child = inputsCardStack
        };

        var screensPanel = new StackPanel { Spacing = 14, Padding = new Thickness(0, 10, 12, 10) };
        screensPanel.Children.Add(screenStudio);
        screensPanel.Children.Add(inputsCard);
        pivot.Items.Add(new PivotItem { Header = "Screens & Inputs", Content = new ScrollViewer { Content = screensPanel } });

        // 3. Audio, Worship Pads & Network (Multi-Bus Routing, A/V Sync Delay, NDI Audio, 12-Key Pads, Wi-Fi Phone Remote)
        var phoneRemoteSettingsCard = BuildPhoneRemoteQrPanel(compact: false, out var refreshNetQr);
        var audioElevatedBr = Application.Current.Resources.TryGetValue("BoothElevatedBrush", out var aEb) && aEb is Brush audioElevBrush ? audioElevBrush : null;
        var audioBorderBr = Application.Current.Resources.TryGetValue("BoothBorderBrush", out var aBb) && aBb is Brush audioBorderBrush ? audioBorderBrush : null;
        var audioCyanBr = Application.Current.Resources.TryGetValue("PrismCyanBrush", out var aCy) && aCy is Brush audioCyanBrush ? audioCyanBrush : null;

        Border MakeAudioCard(UIElement child) => new()
        {
            Background = audioElevatedBr,
            BorderBrush = audioBorderBr,
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(10),
            Padding = new Thickness(14),
            Child = child
        };

        var busListStack = new StackPanel { Spacing = 8 };
        busListStack.Children.Add(new TextBlock
        {
            Text = "MULTI-BUS AUDIO ROUTING (WASAPI + MEDIA FOUNDATION)",
            FontSize = 11.5,
            FontWeight = Microsoft.UI.Text.FontWeights.Bold,
            Opacity = 0.85
        });
        busListStack.Children.Add(new TextBlock
        {
            Text = _vm.IsAudioPlaybackSupported
                ? "Route audio playlists & worship pads to dedicated stereo pairs (FOH, Livestream, Stage) with per-bus gain and mute."
                : EngineViewModel.AudioUnsupportedNotice,
            FontSize = 12,
            TextWrapping = TextWrapping.Wrap,
            Opacity = 0.85
        });

        foreach (var busSnapshot in _vm.AudioBuses.ToList())
        {
            var busId = busSnapshot.Id;
            int curChanStart = busSnapshot.ChannelStart;
            int curChanCount = Math.Max(1, busSnapshot.ChannelCount);
            float curGainDb = busSnapshot.GainDb;
            bool curMuted = busSnapshot.Muted;

            var row = new Grid { ColumnSpacing = 10 };
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(140) });
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(110) });
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });

            var nameCol = new StackPanel { VerticalAlignment = VerticalAlignment.Center };
            nameCol.Children.Add(new TextBlock { Text = busSnapshot.Name, FontSize = 12.5, FontWeight = Microsoft.UI.Text.FontWeights.SemiBold });
            nameCol.Children.Add(new TextBlock { Text = busId, FontSize = 10.5, Opacity = 0.65 });
            Grid.SetColumn(nameCol, 0);

            var chBox = new NumberBox
            {
                Header = "Ch Start",
                Minimum = 1,
                Maximum = 15,
                Value = curChanStart,
                SpinButtonPlacementMode = NumberBoxSpinButtonPlacementMode.Compact
            };
            Grid.SetColumn(chBox, 1);

            var gainSlider = new Slider
            {
                Header = $"Gain ({curGainDb:0.0} dB)",
                Minimum = -24,
                Maximum = 12,
                StepFrequency = 0.5,
                Value = curGainDb
            };
            Grid.SetColumn(gainSlider, 2);

            var muteToggle = new ToggleSwitch
            {
                Header = "Mute",
                IsOn = curMuted,
                OnContent = "Muted",
                OffContent = "Active",
                VerticalAlignment = VerticalAlignment.Bottom
            };
            Grid.SetColumn(muteToggle, 3);

            void SaveBus()
            {
                curChanStart = Math.Clamp((int)Math.Round(double.IsNaN(chBox.Value) ? curChanStart : chBox.Value), 1, 15);
                curGainDb = (float)gainSlider.Value;
                curMuted = muteToggle.IsOn;
                gainSlider.Header = $"Gain ({curGainDb:0.0} dB)";
                _vm.UpdateAudioBus(busId, curChanStart, curChanCount, curGainDb, curMuted);
            }
            chBox.ValueChanged += (_, _) => SaveBus();
            gainSlider.ValueChanged += (_, _) => SaveBus();
            muteToggle.Toggled += (_, _) => SaveBus();

            row.Children.Add(nameCol);
            row.Children.Add(chBox);
            row.Children.Add(gainSlider);
            row.Children.Add(muteToggle);
            busListStack.Children.Add(row);
        }

        var delayBox = new NumberBox
        {
            Header = "A/V Lip-Sync Output Delay (0–500 ms)",
            Minimum = 0,
            Maximum = 500,
            Value = _vm.AudioOutputDelayMs,
            Width = 240,
            SpinButtonPlacementMode = NumberBoxSpinButtonPlacementMode.Inline
        };
        delayBox.ValueChanged += (_, _) =>
        {
            if (!double.IsNaN(delayBox.Value))
                _vm.SetAudioOutputDelayMs((int)Math.Round(delayBox.Value));
        };

        var ndiAudioToggle = new ToggleSwitch
        {
            Header = "Embed Audio into Active NDI Broadcast Stream",
            IsOn = _vm.AudioNdiEmbed,
            OnContent = "Embedded",
            OffContent = "Video Only"
        };
        ndiAudioToggle.Toggled += (_, _) => _vm.SetAudioNdiEmbed(ndiAudioToggle.IsOn);

        var streamDelayBox = new NumberBox
        {
            Header = "Stream (NDI) Audio Delay (0–500 ms)",
            Minimum = 0,
            Maximum = 500,
            Value = _vm.StreamAudioDelayMs,
            Width = 240,
            SpinButtonPlacementMode = NumberBoxSpinButtonPlacementMode.Inline
        };
        ToolTipService.SetToolTip(streamDelayBox,
            "Delays only the audio embedded in the NDI feed. The room delay above waits for the projector, which the stream's picture does not have.");
        streamDelayBox.ValueChanged += (_, _) =>
        {
            if (!double.IsNaN(streamDelayBox.Value))
                _vm.SetStreamAudioDelayMs((int)Math.Round(streamDelayBox.Value));
        };

        var syncRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 16 };
        syncRow.Children.Add(delayBox);
        syncRow.Children.Add(streamDelayBox);
        syncRow.Children.Add(ndiAudioToggle);
        busListStack.Children.Add(syncRow);

        // 12-Key Ambient Worship Pads Card
        var padStatusText = new TextBlock { FontSize = 12, FontWeight = Microsoft.UI.Text.FontWeights.SemiBold };
        var padBusCombo = new ComboBox { Header = "Pad Output Bus", Width = 200 };
        var padBusIds = new List<string>();
        foreach (var b in _vm.AudioBuses)
        {
            padBusIds.Add(b.Id);
            padBusCombo.Items.Add($"{b.Name} (Ch {b.ChannelStart}–{b.ChannelStart + b.ChannelCount - 1})");
        }
        if (padBusIds.Count == 0)
        {
            padBusIds.Add("bus_foh");
            padBusCombo.Items.Add("FOH Main (Ch 1–2)");
        }
        padBusCombo.SelectedIndex = Math.Max(0, padBusIds.IndexOf(_vm.WorshipPad.BusId));

        var padVolSlider = new Slider
        {
            Header = $"Pad Volume ({Math.Round(_vm.WorshipPad.Volume * 100)}%)",
            Minimum = 0,
            Maximum = 100,
            Value = Math.Round(_vm.WorshipPad.Volume * 100),
            Width = 220
        };
        var padStopBtn = new Button { Content = "Fade Out / Stop Pad", VerticalAlignment = VerticalAlignment.Bottom };
        var padKeyButtons = new List<(string Key, Button Btn)>();

        void RefreshPadUi()
        {
            var p = _vm.WorshipPad;
            padStatusText.Text = p.Active
                ? $"LIVE PAD: Key of {p.KeyName} • {Math.Round(p.Volume * 100)}% • Bus {p.BusId}"
                : "Worship Pad idle — tap any key below for a warm, crossfading ambient pad.";
            foreach (var (k, b) in padKeyButtons)
            {
                bool active = p.Active && string.Equals(p.KeyName, k, StringComparison.OrdinalIgnoreCase);
                b.Background = active ? audioCyanBr : null;
                b.Foreground = active ? new SolidColorBrush(ColorHelper.FromArgb(255, 8, 10, 15)) : null;
            }
        }

        var padGrid = new Grid { ColumnSpacing = 6, RowSpacing = 6 };
        for (int c = 0; c < 6; c++) padGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        for (int r = 0; r < 2; r++) padGrid.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });

        for (int i = 0; i < WorshipPadDto.AllKeys.Count; i++)
        {
            var keyName = WorshipPadDto.AllKeys[i];
            var btn = new Button
            {
                Content = keyName,
                HorizontalAlignment = HorizontalAlignment.Stretch,
                FontWeight = Microsoft.UI.Text.FontWeights.SemiBold
            };
            btn.Click += (_, _) =>
            {
                var targetBus = padBusCombo.SelectedIndex >= 0 && padBusCombo.SelectedIndex < padBusIds.Count
                    ? padBusIds[padBusCombo.SelectedIndex]
                    : "bus_foh";
                _vm.StartWorshipPad(keyName, (float)(padVolSlider.Value / 100.0), 2000, targetBus);
                RefreshPadUi();
            };
            Grid.SetRow(btn, i / 6);
            Grid.SetColumn(btn, i % 6);
            padGrid.Children.Add(btn);
            padKeyButtons.Add((keyName, btn));
        }

        padVolSlider.ValueChanged += (_, _) =>
        {
            padVolSlider.Header = $"Pad Volume ({Math.Round(padVolSlider.Value)}%)";
            _vm.SetWorshipPadVolume((float)(padVolSlider.Value / 100.0));
            RefreshPadUi();
        };
        padStopBtn.Click += (_, _) =>
        {
            _vm.StopWorshipPad(1500);
            RefreshPadUi();
        };
        RefreshPadUi();

        var padControlsRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 12 };
        padControlsRow.Children.Add(padBusCombo);
        padControlsRow.Children.Add(padVolSlider);
        padControlsRow.Children.Add(padStopBtn);

        var padCardStack = new StackPanel { Spacing = 8 };
        padCardStack.Children.Add(new TextBlock { Text = "AMBIENT WORSHIP PADS (12 KEYS • EQUAL-POWER CROSSFADE)", FontSize = 11.5, FontWeight = Microsoft.UI.Text.FontWeights.Bold, Opacity = 0.85 });
        padCardStack.Children.Add(padStatusText);
        padCardStack.Children.Add(padGrid);
        padCardStack.Children.Add(padControlsRow);

        // Network Link (Zero-Config LAN Multi-Machine Sync) Card
        _vm.RefreshSyncConfig();
        var syncRoleCombo = new ComboBox { Header = "LAN Multi-Machine Sync Role", Width = 320 };
        syncRoleCombo.Items.Add("Off (Standalone)");
        syncRoleCombo.Items.Add("Leader (Broadcast Cues & Library)");
        syncRoleCombo.Items.Add("Follower (Mirror Leader)");
        syncRoleCombo.SelectedIndex = Math.Clamp((int)_vm.SyncConfig.Role, 0, 2);

        var syncLeaderUrlBox = new TextBox
        {
            Header = "Leader URL (Follower Mode)",
            Text = _vm.SyncConfig.LeaderUrl,
            PlaceholderText = "http://192.168.1.25:48720",
            Width = 340
        };
        var syncTokenBox = new PasswordBox
        {
            Header = "Leader 128-bit Access Token",
            Password = _vm.SyncConfig.AccessToken,
            Width = 340
        };
        var syncCuesToggle = new ToggleSwitch { Header = "Follow Leader Live Cues (slide, blackout, timers)", IsOn = _vm.SyncConfig.MirrorLiveCues };
        var syncDeltasToggle = new ToggleSwitch { Header = "Sync SQLite Library & Schedule Deltas", IsOn = _vm.SyncConfig.SyncLibraryDeltas };
        var syncStatusLabel = new TextBlock { Text = _vm.SyncConfig.LastStatus, FontSize = 11, FontFamily = new Microsoft.UI.Xaml.Media.FontFamily("Consolas"), Opacity = 0.85, TextWrapping = TextWrapping.Wrap };
        var syncSaveBtn = new Button { Content = "Save Network Link", Background = audioCyanBr, Foreground = new SolidColorBrush(ColorHelper.FromArgb(255, 8, 10, 15)) };
        var syncPullBtn = new Button { Content = "Sync Library & Schedule Now" };

        void UpdateSyncFieldVisibility()
        {
            bool isFollower = syncRoleCombo.SelectedIndex == 2;
            syncLeaderUrlBox.Visibility = isFollower ? Visibility.Visible : Visibility.Collapsed;
            syncTokenBox.Visibility = isFollower ? Visibility.Visible : Visibility.Collapsed;
            syncCuesToggle.Visibility = isFollower ? Visibility.Visible : Visibility.Collapsed;
            syncDeltasToggle.Visibility = isFollower ? Visibility.Visible : Visibility.Collapsed;
            syncPullBtn.Visibility = isFollower ? Visibility.Visible : Visibility.Collapsed;
        }
        UpdateSyncFieldVisibility();
        syncRoleCombo.SelectionChanged += (_, _) => UpdateSyncFieldVisibility();

        syncSaveBtn.Click += (_, _) =>
        {
            var role = (PrezentSyncRole)Math.Clamp(syncRoleCombo.SelectedIndex, 0, 2);
            _vm.SaveSyncConfig(new SyncConfigDto(role, syncCuesToggle.IsOn, syncDeltasToggle.IsOn, syncLeaderUrlBox.Text.Trim(), syncTokenBox.Password.Trim(), "Configured"));
            syncStatusLabel.Text = _vm.SyncConfig.LastStatus;
            if (role == PrezentSyncRole.Leader && _stageServerPort == 0)
            {
                OnToggleStageServer(this, new RoutedEventArgs());
            }
            ShowNotice($"Network Link role saved: {role}");
        };
        syncPullBtn.Click += async (_, _) =>
        {
            syncPullBtn.IsEnabled = false;
            try
            {
                var res = await _vm.SyncLibraryDeltaFromLeaderNowAsync();
                syncStatusLabel.Text = res.Message;
                ShowNotice(res.Message);
            }
            finally { syncPullBtn.IsEnabled = true; }
        };

        var syncBtnRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        syncBtnRow.Children.Add(syncSaveBtn);
        syncBtnRow.Children.Add(syncPullBtn);

        var syncCardStack = new StackPanel { Spacing = 8 };
        syncCardStack.Children.Add(new TextBlock { Text = "NETWORK LINK (ZERO-CONFIG LAN MULTI-MACHINE SYNC)", FontSize = 11.5, FontWeight = Microsoft.UI.Text.FontWeights.Bold, Opacity = 0.85 });
        syncCardStack.Children.Add(syncRoleCombo);
        syncCardStack.Children.Add(syncLeaderUrlBox);
        syncCardStack.Children.Add(syncTokenBox);
        syncCardStack.Children.Add(syncCuesToggle);
        syncCardStack.Children.Add(syncDeltasToggle);
        syncCardStack.Children.Add(syncBtnRow);
        syncCardStack.Children.Add(syncStatusLabel);

        var netPanel = new StackPanel { Spacing = 12, Padding = new Thickness(0, 10, 12, 10) };
        netPanel.Children.Add(phoneRemoteSettingsCard);
        netPanel.Children.Add(MakeAudioCard(syncCardStack));
        netPanel.Children.Add(MakeAudioCard(busListStack));
        netPanel.Children.Add(MakeAudioCard(padCardStack));
        netPanel.Children.Add(new TextBlock { Text = "Endpoints: /remote • /stage • /stage?mode=chords • /captions • /v1/sync/* • /v1/*", FontSize = 11, Opacity = 0.78 });
        pivot.Items.Add(new PivotItem { Header = "Audio & Network", Content = new ScrollViewer { Content = netPanel } });

        // 4. MIDI & Blackmagic Design (ProPresenter-Compatible MIDI + Hardware DeckLink SDI Key&Fill + Live ATEM UDP)
        var midiCfg = _vm.GetMidiConfig();
        var midiEnableToggle = new ToggleSwitch { Header = "Enable MIDI Engine (WinMM / loopMIDI / rtpMIDI)", IsOn = midiCfg.Enabled != 0 };
        var midiChanBox = new ComboBox { Header = "MIDI Input Channel (0 = Omni / All)", Width = 220 };
        midiChanBox.Items.Add("Omni (All Channels 1–16)");
        for (int ch = 1; ch <= 16; ch++) midiChanBox.Items.Add($"Channel {ch}");
        midiChanBox.SelectedIndex = Math.Clamp(midiCfg.InputChannel, 0, 16);

        var midiOffsetBox = new ComboBox { Header = "MIDI Note Offset", Width = 220 };
        midiOffsetBox.Items.Add("0 (ProPresenter Standard C-2)");
        midiOffsetBox.Items.Add("+12 (Ableton C-1)");
        midiOffsetBox.Items.Add("-12 (Octave Down)");
        midiOffsetBox.SelectedIndex = midiCfg.NoteOffset == 12 ? 1 : (midiCfg.NoteOffset == -12 ? 2 : 0);

        void ApplyMidi()
        {
            var c = _vm.GetMidiConfig();
            c.Enabled = (byte)(midiEnableToggle.IsOn ? 1 : 0);
            c.InputChannel = Math.Max(0, midiChanBox.SelectedIndex);
            c.NoteOffset = midiOffsetBox.SelectedIndex switch { 1 => 12, 2 => -12, _ => 0 };
            _vm.SetMidiConfig(c);
        }
        midiEnableToggle.Toggled += (_, _) => ApplyMidi();
        midiChanBox.SelectionChanged += (_, _) => ApplyMidi();
        midiOffsetBox.SelectionChanged += (_, _) => ApplyMidi();

        var midiTestBtn = new Button { Content = "Send Outbound Test Cue (Ch 1 · Note 60)" };
        midiTestBtn.Click += (_, _) => _vm.SendMidiMessage(0, 1, 60, 127);

        var dlDevices = _vm.ListDeckLinkDevices();
        var dlCfg = _vm.GetDeckLinkConfig();
        var dlStatusText = new TextBlock
        {
            Text = dlCfg.RuntimeAvailable != 0
                ? $"Blackmagic Desktop Video detected ({dlDevices.Count} SDI device(s)). Frames submitted: {dlCfg.FramesSubmitted}."
                : "Blackmagic Desktop Video driver not detected on this PC. Install Desktop Video to enable hardware SDI Key+Fill.",
            FontSize = 11.5,
            TextWrapping = TextWrapping.Wrap,
            Opacity = 0.85
        };
        var dlToggle = new ToggleSwitch
        {
            Header = "Enable Blackmagic DeckLink / UltraStudio SDI Output",
            IsOn = dlCfg.Enabled != 0
        };
        var dlDeviceBox = new ComboBox { Header = "DeckLink SDI Output Device", Width = 320 };
        if (dlDevices.Count == 0)
        {
            dlDeviceBox.Items.Add("No DeckLink / UltraStudio hardware detected");
            dlDeviceBox.SelectedIndex = 0;
        }
        else
        {
            foreach (var d in dlDevices)
                dlDeviceBox.Items.Add($"[{d.DeviceIndex}] {d.GetDisplayName()} ({(d.SupportsExternalKeying != 0 ? "Ext Key+Fill" : "SDI")})");
            dlDeviceBox.SelectedIndex = Math.Clamp(dlCfg.OutputDeviceIndex, 0, dlDevices.Count - 1);
        }

        var dlModeBox = new ComboBox { Header = "SDI Video Mode", Width = 220 };
        string[] sdiModes = { "1080p23.98", "1080p29.97", "1080p30", "1080p59.94", "1080p60", "1080i59.94", "2160p30", "2160p59.94", "2160p60" };
        foreach (var sm in sdiModes) dlModeBox.Items.Add(sm);
        dlModeBox.SelectedIndex = Math.Max(0, Array.IndexOf(sdiModes, dlCfg.GetVideoMode()));

        var dlKeyBox = new ComboBox { Header = "Alpha Keying Mode", Width = 340 };
        dlKeyBox.Items.Add("Standard Single-Link SDI Program");
        dlKeyBox.Items.Add("External Key + Fill (Dual-Link SDI for ATEM)");
        dlKeyBox.Items.Add("Internal Hardware Keyer (DSK over SDI In)");
        dlKeyBox.SelectedIndex = Math.Clamp((int)dlCfg.KeyingMode, 0, 2);

        void ApplyDeckLink()
        {
            var c = _vm.GetDeckLinkConfig();
            c.Enabled = (byte)(dlToggle.IsOn ? 1 : 0);
            if (dlDevices.Count > 0 && dlDeviceBox.SelectedIndex >= 0 && dlDeviceBox.SelectedIndex < dlDevices.Count)
                c.OutputDeviceIndex = dlDevices[dlDeviceBox.SelectedIndex].DeviceIndex;
            if (dlModeBox.SelectedIndex >= 0 && dlModeBox.SelectedIndex < sdiModes.Length)
                c.SetVideoMode(sdiModes[dlModeBox.SelectedIndex]);
            c.KeyingMode = (byte)Math.Clamp(dlKeyBox.SelectedIndex, 0, 2);
            _vm.SetDeckLinkConfig(c);
            var updated = _vm.GetDeckLinkConfig();
            dlStatusText.Text = updated.RuntimeAvailable != 0
                ? $"Blackmagic Desktop Video ready ({dlDevices.Count} device(s)). Output {(updated.Enabled != 0 ? "ENABLED" : "off")} • Mode {updated.GetVideoMode()}."
                : "Blackmagic Desktop Video driver not installed (configuration saved for when hardware is attached).";
        }
        dlToggle.Toggled += (_, _) => ApplyDeckLink();
        dlDeviceBox.SelectionChanged += (_, _) => ApplyDeckLink();
        dlModeBox.SelectionChanged += (_, _) => ApplyDeckLink();
        dlKeyBox.SelectionChanged += (_, _) => ApplyDeckLink();

        // Live Blackmagic ATEM Switcher (3-way UDP Session Handshake + Reliable Commands)
        var atemCfg = _vm.GetAtemConfig();
        var atemIpBox = new TextBox { Header = "Blackmagic ATEM Switcher IP (UDP 9910)", Text = atemCfg.GetIpAddress(), Width = 240 };
        var atemStatusText = new TextBlock { FontSize = 11.5, TextWrapping = TextWrapping.Wrap };
        var atemConnectBtn = new Button { Content = "Connect ATEM" };
        var atemDisconnectBtn = new Button { Content = "Disconnect" };
        var atemCutBtn = new Button { Content = "Cut" };
        var atemAutoBtn = new Button { Content = "Auto" };
        var atemDskBtn = new Button { Content = "Toggle DSK 1" };

        void RefreshAtemUi()
        {
            var c = _vm.GetAtemConfig();
            atemStatusText.Text = c.Connected != 0
                ? $"CONNECTED (Session 0x{c.SessionId:X4}) • PGM Cam {c.LastProgramInput} • PVW Cam {c.LastPreviewInput} • DSK1 {(c.Dsk1OnAir != 0 ? "ON AIR" : "Off")} • {c.GetLastStatus()}"
                : $"Disconnected • {c.GetLastStatus()}";
            atemDskBtn.Content = c.Dsk1OnAir != 0 ? "DSK 1: ON AIR" : "Toggle DSK 1";
        }
        RefreshAtemUi();

        void SaveAtemIp()
        {
            var c = _vm.GetAtemConfig();
            c.Enabled = 1;
            c.SetIpAddress(atemIpBox.Text?.Trim() ?? "192.168.10.240");
            _vm.SetAtemConfig(c);
        }
        atemIpBox.LostFocus += (_, _) => SaveAtemIp();
        atemConnectBtn.Click += (_, _) =>
        {
            SaveAtemIp();
            _vm.ConnectAtem();
            RefreshAtemUi();
        };
        atemDisconnectBtn.Click += (_, _) =>
        {
            _vm.DisconnectAtem();
            RefreshAtemUi();
        };
        atemCutBtn.Click += (_, _) => { _vm.SendAtemCommand("cut", 0); RefreshAtemUi(); };
        atemAutoBtn.Click += (_, _) => { _vm.SendAtemCommand("auto", 0); RefreshAtemUi(); };
        atemDskBtn.Click += (_, _) =>
        {
            var c = _vm.GetAtemConfig();
            _vm.SendAtemCommand("dsk1", c.Dsk1OnAir != 0 ? 0 : 1);
            RefreshAtemUi();
        };

        var atemConnRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        atemConnRow.Children.Add(atemConnectBtn);
        atemConnRow.Children.Add(atemDisconnectBtn);
        atemConnRow.Children.Add(atemCutBtn);
        atemConnRow.Children.Add(atemAutoBtn);
        atemConnRow.Children.Add(atemDskBtn);

        var atemCamRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6 };
        for (int cam = 1; cam <= 4; cam++)
        {
            int camNum = cam;
            var camBtn = new Button { Content = $"PGM Cam {camNum}" };
            camBtn.Click += (_, _) => { _vm.SendAtemCommand("program", camNum); RefreshAtemUi(); };
            atemCamRow.Children.Add(camBtn);
        }

        var devicesPanel = new StackPanel { Spacing = 10, Padding = new Thickness(0, 10, 12, 10) };
        devicesPanel.Children.Add(midiEnableToggle);
        devicesPanel.Children.Add(midiChanBox);
        devicesPanel.Children.Add(midiOffsetBox);
        devicesPanel.Children.Add(midiTestBtn);
        devicesPanel.Children.Add(dlStatusText);
        devicesPanel.Children.Add(dlToggle);
        devicesPanel.Children.Add(dlDeviceBox);
        devicesPanel.Children.Add(dlModeBox);
        devicesPanel.Children.Add(dlKeyBox);
        devicesPanel.Children.Add(atemIpBox);
        devicesPanel.Children.Add(atemStatusText);
        devicesPanel.Children.Add(atemConnRow);
        devicesPanel.Children.Add(atemCamRow);
        pivot.Items.Add(new PivotItem { Header = "MIDI & Blackmagic", Content = new ScrollViewer { Content = devicesPanel } });

        // 5. GPU & High-Refresh Video Engine
        _vm.RefreshGpuAdapters();
        var gpuCombo = new ComboBox { Header = "Active Direct3D 11 GPU Adapter (NVIDIA / AMD / Intel)", Width = 460 };
        foreach (var adp in _vm.GpuAdapters)
        {
            var mem = adp.IsUnifiedMemory ? $"{adp.SharedMemoryMb} MB Shared" : $"{adp.DedicatedVramMb} MB VRAM";
            gpuCombo.Items.Add($"[{(adp.IsHardwareAccelerated ? "HW" : "SW")}] {adp.Vendor} — {adp.Name} ({mem})");
        }
        if (_vm.ActiveGpu is not null && _vm.ActiveGpu.AdapterIndex >= 0 && _vm.ActiveGpu.AdapterIndex < gpuCombo.Items.Count)
            gpuCombo.SelectedIndex = _vm.ActiveGpu.AdapterIndex;
        gpuCombo.SelectionChanged += (_, _) =>
        {
            if (gpuCombo.SelectedIndex >= 0)
            {
                _vm.SelectGpuAdapter(gpuCombo.SelectedIndex);
                UpdateGpuBadge();
            }
        };

        var vcfg = _vm.GetVideoConfig();
        var vtel = _vm.GetPlaybackTelemetry();
        var hzCombo = new ComboBox { Header = $"Target Refresh Rate (Detected Display: {Math.Round(vtel.DisplayRefreshHz)} Hz)", Width = 340 };
        uint[] hzOpts = { 0, 60, 120, 144, 240 };
        hzCombo.Items.Add("Auto (Match Display 60 / 120 / 144 / 240 Hz)");
        hzCombo.Items.Add("60 Hz (Broadcast Standard)");
        hzCombo.Items.Add("120 Hz (High-FPS / LED Wall)");
        hzCombo.Items.Add("144 Hz (High-Refresh Monitor)");
        hzCombo.Items.Add("240 Hz (Ultra-Low-Latency VRR)");
        hzCombo.SelectedIndex = Math.Max(0, Array.IndexOf(hzOpts, vcfg.TargetRefreshHz));

        var hdr10Toggle = new ToggleSwitch { Header = "10-Bit HDR Video Pipeline (P010 / HEVC Main10)", IsOn = vcfg.HighQuality10Bit != 0 };
        var vsyncToggle = new ToggleSwitch { Header = "Tear-Free VSync Lock (DXGI Flip-Discard)", IsOn = vcfg.VsyncEnabled != 0 };
        void ApplyVideoCfg()
        {
            var c = _vm.GetVideoConfig();
            c.TargetRefreshHz = hzCombo.SelectedIndex >= 0 ? hzOpts[hzCombo.SelectedIndex] : 0u;
            c.HighQuality10Bit = (byte)(hdr10Toggle.IsOn ? 1 : 0);
            c.VsyncEnabled = (byte)(vsyncToggle.IsOn ? 1 : 0);
            _vm.SetVideoConfig(c);
        }
        hzCombo.SelectionChanged += (_, _) => ApplyVideoCfg();
        hdr10Toggle.Toggled += (_, _) => ApplyVideoCfg();
        vsyncToggle.Toggled += (_, _) => ApplyVideoCfg();

        var advPanel = new StackPanel { Spacing = 10, Padding = new Thickness(0, 10, 0, 0) };
        advPanel.Children.Add(gpuCombo);
        advPanel.Children.Add(hzCombo);
        advPanel.Children.Add(hdr10Toggle);
        advPanel.Children.Add(vsyncToggle);
        advPanel.Children.Add(new TextBlock { Text = $"Live Pipeline: {vtel.GetPixelFormat()} • {vtel.GetPacerMode()} • Dropped: {vtel.DroppedFrames}", FontSize = 11 });
        advPanel.Children.Add(new TextBlock { Text = $"Prezent v1.6 • Core ABI v{EngineViewModel.ExpectedAbiVersion} • Direct3D 11.1 + WASAPI/MF + CoreMIDI/WinMM + Blackmagic DeckLink/ATEM + LAN Sync", FontSize = 11 });
        pivot.Items.Add(new PivotItem { Header = "GPU & Video", Content = new ScrollViewer { Content = advPanel } });

        // 6. Backups & Schedules (.pztbackup full config snapshots + .pztsched / .pztpkg schedule files)
        var cardElevatedBg = Application.Current.Resources.TryGetValue("BoothElevatedBrush", out var bkEb) && bkEb is Brush bkElevBrush ? bkElevBrush : null;
        var cardBorderBr = Application.Current.Resources.TryGetValue("BoothBorderBrush", out var bkBb) && bkBb is Brush bkBorderBrush ? bkBorderBrush : null;
        var cardCanvasBg = Application.Current.Resources.TryGetValue("BoothCanvasBrush", out var bkCb) && bkCb is Brush bkCanvasBrush ? bkCanvasBrush : null;
        var cyanBr = Application.Current.Resources.TryGetValue("PrismCyanBrush", out var bkCy) && bkCy is Brush bkCyanBrush ? bkCyanBrush : null;

        Border MakeSettingsCard(UIElement child) => new()
        {
            Background = cardElevatedBg,
            BorderBrush = cardBorderBr,
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(10),
            Padding = new Thickness(14),
            Child = child
        };

        var inventorySummaryText = new TextBlock { FontSize = 12, FontFamily = new Microsoft.UI.Xaml.Media.FontFamily("Consolas"), TextWrapping = TextWrapping.Wrap };
        var lastBackupStatusText = new TextBlock { FontSize = 11.5, TextWrapping = TextWrapping.Wrap, Visibility = Visibility.Collapsed };
        var schedStatusTitleText = new TextBlock { FontSize = 13, FontWeight = Microsoft.UI.Text.FontWeights.SemiBold };
        var schedStatusMetaText = new TextBlock { FontSize = 11.5, FontFamily = new Microsoft.UI.Xaml.Media.FontFamily("Consolas"), Opacity = 0.8, TextWrapping = TextWrapping.Wrap };

        void RefreshBackupAndScheduleTabUi()
        {
            var screensCount = _vm.ListScreens().Count;
            inventorySummaryText.Text =
                $"Library: {_vm.LibraryItems.Count} items   •   Schedule: {_vm.ScheduleItems.Count} items   •   Screens: {screensCount}   •   Macros: {_vm.Macros.Count}   •   CCLI: {_vm.CcliUsage.Count}";

            if (!string.IsNullOrEmpty(_vm.LastBackupSummary))
            {
                lastBackupStatusText.Text = $"Last backup: {_vm.LastBackupSummary}";
                lastBackupStatusText.Visibility = Visibility.Visible;
            }
            else
            {
                lastBackupStatusText.Visibility = Visibility.Collapsed;
            }

            schedStatusTitleText.Text = _vm.CurrentScheduleDisplayName;
            schedStatusMetaText.Text = string.IsNullOrEmpty(_vm.CurrentScheduleFilePath)
                ? $"{_vm.ScheduleItems.Count} item(s) in active schedule · unsaved"
                : $"{_vm.ScheduleItems.Count} item(s) · {Path.GetFileName(_vm.CurrentScheduleFilePath)}";
        }

        // Inline restore confirmation panel (avoids nested ContentDialog while Settings is open)
        string? pendingRestorePath = null;
        var restoreConfirmTitle = new TextBlock { FontSize = 13, FontWeight = Microsoft.UI.Text.FontWeights.SemiBold, TextWrapping = TextWrapping.Wrap };
        var restoreConfirmDetails = new TextBlock { FontSize = 11.5, TextWrapping = TextWrapping.Wrap, Opacity = 0.85 };
        var confirmRestoreBtn = new Button
        {
            Content = "Confirm & Restore Live",
            Background = new SolidColorBrush(ColorHelper.FromArgb(255, 245, 158, 11)),
            Foreground = new SolidColorBrush(ColorHelper.FromArgb(255, 11, 15, 25))
        };
        var cancelRestoreBtn = new Button { Content = "Cancel" };
        var restoreConfirmActions = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        restoreConfirmActions.Children.Add(confirmRestoreBtn);
        restoreConfirmActions.Children.Add(cancelRestoreBtn);

        var restoreConfirmStack = new StackPanel { Spacing = 8 };
        restoreConfirmStack.Children.Add(restoreConfirmTitle);
        restoreConfirmStack.Children.Add(restoreConfirmDetails);
        restoreConfirmStack.Children.Add(restoreConfirmActions);

        var restoreConfirmPanel = new Border
        {
            Background = cardCanvasBg,
            BorderBrush = new SolidColorBrush(ColorHelper.FromArgb(180, 245, 158, 11)),
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(8),
            Padding = new Thickness(12),
            Visibility = Visibility.Collapsed,
            Child = restoreConfirmStack
        };

        var includeMediaToggle = new ToggleSwitch
        {
            Header = "Include referenced slide media files",
            OnContent = "Embeds background images & videos (larger archive, portable across PCs)",
            OffContent = "Instant configuration-only snapshot (typically under 1 MB)",
            IsOn = _backupIncludeMedia
        };
        includeMediaToggle.Toggled += (_, _) => _backupIncludeMedia = includeMediaToggle.IsOn;

        var backupFeedbackText = new TextBlock { FontSize = 11.5, TextWrapping = TextWrapping.Wrap, Visibility = Visibility.Collapsed };

        var backupNowBtn = new Button
        {
            Content = "Back Up Full Configuration…",
            Background = cyanBr,
            Foreground = new SolidColorBrush(ColorHelper.FromArgb(255, 8, 10, 15))
        };
        var restorePickBtn = new Button { Content = "Restore Backup…" };

        backupNowBtn.Click += async (_, _) =>
        {
            backupNowBtn.IsEnabled = false;
            restorePickBtn.IsEnabled = false;
            try
            {
                var res = await CreateFullBackupAsync(_backupIncludeMedia);
                if (res is not null)
                {
                    backupFeedbackText.Text = res.Ok
                        ? $"Saved backup ({res.ItemsCount} items · {res.ScreensCount} screens · {res.FormattedSize})."
                        : $"Backup failed: {res.Message}";
                    backupFeedbackText.Visibility = Visibility.Visible;
                }
                RefreshBackupAndScheduleTabUi();
            }
            catch (Exception ex)
            {
                CrashLog.Write("settings backup", ex);
                backupFeedbackText.Text = $"Backup failed: {ex.Message}";
                backupFeedbackText.Visibility = Visibility.Visible;
            }
            finally
            {
                backupNowBtn.IsEnabled = true;
                restorePickBtn.IsEnabled = true;
            }
        };

        restorePickBtn.Click += async (_, _) =>
        {
            try
            {
                var src = await PickOpenFileAsync(".pztbackup");
                if (string.IsNullOrEmpty(src)) return;
                var info = _vm.InspectBackup(src);
                if (!info.Ok)
                {
                    pendingRestorePath = null;
                    restoreConfirmPanel.Visibility = Visibility.Collapsed;
                    backupFeedbackText.Text = $"Invalid backup file: {info.Message}";
                    backupFeedbackText.Visibility = Visibility.Visible;
                    return;
                }
                pendingRestorePath = src;
                var dateStr = string.IsNullOrWhiteSpace(info.CreatedAt)
                    ? "Unknown date"
                    : info.CreatedAt.Replace("T", " ").Replace("Z", " UTC");
                var mediaNote = info.MediaFilesCount > 0 ? $" · {info.MediaFilesCount} media file(s)" : "";
                restoreConfirmTitle.Text = $"Restore full configuration from “{Path.GetFileName(src)}”?";
                restoreConfirmDetails.Text =
                    $"Created: {dateStr}\n" +
                    $"Contents: {info.ItemsCount} library items · {info.SchedulesCount} schedule(s) · {info.ScreensCount} screen(s) · {info.ThemesCount} theme(s) · {info.MacrosCount} macro(s){mediaNote} ({info.FormattedSize})\n" +
                    "Restoring replaces your current Prezent library, screen geometry, looks, schedules, and settings live without restarting.";
                restoreConfirmPanel.Visibility = Visibility.Visible;
                backupFeedbackText.Visibility = Visibility.Collapsed;
            }
            catch (Exception ex)
            {
                CrashLog.Write("pick restore backup", ex);
                backupFeedbackText.Text = $"Could not open backup: {ex.Message}";
                backupFeedbackText.Visibility = Visibility.Visible;
            }
        };

        cancelRestoreBtn.Click += (_, _) =>
        {
            pendingRestorePath = null;
            restoreConfirmPanel.Visibility = Visibility.Collapsed;
        };

        confirmRestoreBtn.Click += async (_, _) =>
        {
            if (string.IsNullOrEmpty(pendingRestorePath)) return;
            var target = pendingRestorePath;
            confirmRestoreBtn.IsEnabled = false;
            cancelRestoreBtn.IsEnabled = false;
            backupNowBtn.IsEnabled = false;
            restorePickBtn.IsEnabled = false;
            try
            {
                var ok = await ExecuteRestoreBackupAsync(target);
                pendingRestorePath = null;
                restoreConfirmPanel.Visibility = Visibility.Collapsed;
                backupFeedbackText.Text = ok
                    ? $"Restored “{Path.GetFileName(target)}” live."
                    : $"Restore of “{Path.GetFileName(target)}” failed — see notice bar for details.";
                backupFeedbackText.Visibility = Visibility.Visible;
                screenStudio.RefreshExternalState();
                RefreshBackupAndScheduleTabUi();
            }
            catch (Exception ex)
            {
                CrashLog.Write("confirm restore backup", ex);
                backupFeedbackText.Text = $"Restore failed: {ex.Message}";
                backupFeedbackText.Visibility = Visibility.Visible;
            }
            finally
            {
                confirmRestoreBtn.IsEnabled = true;
                cancelRestoreBtn.IsEnabled = true;
                backupNowBtn.IsEnabled = true;
                restorePickBtn.IsEnabled = true;
            }
        };

        var backupBtnRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        backupBtnRow.Children.Add(backupNowBtn);
        backupBtnRow.Children.Add(restorePickBtn);

        var backupCardStack = new StackPanel { Spacing = 10 };
        backupCardStack.Children.Add(new TextBlock { Text = "FULL CONFIGURATION BACKUP (.pztbackup)", FontSize = 11.5, FontWeight = Microsoft.UI.Text.FontWeights.Bold, Opacity = 0.8 });
        backupCardStack.Children.Add(new TextBlock
        {
            Text = "Snapshot your entire Prezent configuration into a single portable archive — songs, presentations, schedules, screens & warp geometry, looks, themes, macros, timers, props, stage layouts, CCLI history, and app preferences — in milliseconds, and restore live without restarting.",
            FontSize = 12,
            TextWrapping = TextWrapping.Wrap,
            Opacity = 0.85
        });
        backupCardStack.Children.Add(new Border
        {
            Background = cardCanvasBg,
            CornerRadius = new CornerRadius(6),
            Padding = new Thickness(10, 7, 10, 7),
            Child = inventorySummaryText
        });
        backupCardStack.Children.Add(includeMediaToggle);
        backupCardStack.Children.Add(backupBtnRow);
        backupCardStack.Children.Add(restoreConfirmPanel);
        backupCardStack.Children.Add(lastBackupStatusText);
        backupCardStack.Children.Add(backupFeedbackText);

        // Schedule files card
        var saveSchedBtn = new Button
        {
            Content = "Save Schedule",
            Background = cyanBr,
            Foreground = new SolidColorBrush(ColorHelper.FromArgb(255, 8, 10, 15))
        };
        var saveSchedAsBtn = new Button { Content = "Save As…" };
        var exportBundleBtn = new Button { Content = "Export Bundle (.pztpkg)…" };
        var openSchedBtn = new Button { Content = "Open Schedule (Replace)…" };
        var importSchedBtn = new Button { Content = "Import (Append)…" };
        var clearSchedBtn = new Button { Content = "Clear Schedule" };

        saveSchedBtn.Click += async (_, _) => { await SaveCurrentScheduleOrPromptAsync(); RefreshBackupAndScheduleTabUi(); };
        saveSchedAsBtn.Click += async (_, _) => { await SaveScheduleAsAsync(); RefreshBackupAndScheduleTabUi(); };
        exportBundleBtn.Click += async (_, _) => { await ExportScheduleBundleAsync(); RefreshBackupAndScheduleTabUi(); };
        openSchedBtn.Click += async (_, _) => { await OpenScheduleFileAsync(); RefreshBackupAndScheduleTabUi(); };
        importSchedBtn.Click += async (_, _) => { await ImportScheduleFileAsync(); RefreshBackupAndScheduleTabUi(); };
        clearSchedBtn.Click += (_, _) => { ClearActiveSchedule(); RefreshBackupAndScheduleTabUi(); };

        var schedRow1 = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        schedRow1.Children.Add(saveSchedBtn);
        schedRow1.Children.Add(saveSchedAsBtn);
        schedRow1.Children.Add(exportBundleBtn);

        var schedRow2 = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        schedRow2.Children.Add(openSchedBtn);
        schedRow2.Children.Add(importSchedBtn);
        schedRow2.Children.Add(clearSchedBtn);

        var schedSummaryBox = new StackPanel { Spacing = 2 };
        schedSummaryBox.Children.Add(schedStatusTitleText);
        schedSummaryBox.Children.Add(schedStatusMetaText);

        var scheduleCardStack = new StackPanel { Spacing = 10 };
        scheduleCardStack.Children.Add(new TextBlock { Text = "SCHEDULES & SERVICE FILES (.pztsched · .pztpkg)", FontSize = 11.5, FontWeight = Microsoft.UI.Text.FontWeights.Bold, Opacity = 0.8 });
        scheduleCardStack.Children.Add(new Border
        {
            Background = cardCanvasBg,
            CornerRadius = new CornerRadius(6),
            Padding = new Thickness(10, 8, 10, 8),
            Child = schedSummaryBox
        });
        scheduleCardStack.Children.Add(new TextBlock
        {
            Text = "Save lightweight .pztsched files for quick week-to-week reuse and sharing, or export a self-contained .pztpkg bundle with embedded media.",
            FontSize = 12,
            TextWrapping = TextWrapping.Wrap,
            Opacity = 0.85
        });
        scheduleCardStack.Children.Add(schedRow1);
        scheduleCardStack.Children.Add(schedRow2);

        RefreshBackupAndScheduleTabUi();

        var backupsPanel = new StackPanel { Spacing = 14, Padding = new Thickness(0, 10, 12, 10) };
        backupsPanel.Children.Add(MakeSettingsCard(backupCardStack));
        backupsPanel.Children.Add(MakeSettingsCard(scheduleCardStack));
        pivot.Items.Add(new PivotItem { Header = "Backups & Schedules", Content = new ScrollViewer { Content = backupsPanel } });

        // 7. Planning Center Online (Services v2 OAuth2 PKCE) & Automated Service Intervals
        var pcoOAuthCts = new CancellationTokenSource();
        var pcoClientIdBox = new TextBox
        {
            Header = "Planning Center OAuth Application Client ID",
            PlaceholderText = "Paste your Planning Center Developer App Client ID…",
            Width = 420
        };
        var pcoStatusText = new TextBlock
        {
            Text = _vm.PcoStatusMessage,
            FontSize = 12,
            TextWrapping = TextWrapping.Wrap,
            Opacity = 0.88
        };
        var pcoSignInBtn = new Button
        {
            Content = "Sign In with Planning Center",
            Background = cyanBr,
            Foreground = new SolidColorBrush(ColorHelper.FromArgb(255, 8, 10, 15))
        };
        var pcoRefreshBtn = new Button { Content = "Refresh Plans" };
        var pcoDisconnectBtn = new Button { Content = "Disconnect" };

        var pcoServiceTypeCombo = new ComboBox { Header = "Service Type", Width = 320 };
        var pcoPlanList = new ListView { Height = 150, SelectionMode = ListViewSelectionMode.Single };
        var pcoImportPlanBtn = new Button { Content = "Import Selected Plan into Schedule", IsEnabled = false };

        void RefreshPcoLists()
        {
            pcoStatusText.Text = _vm.PcoStatusMessage;
            pcoDisconnectBtn.IsEnabled = _vm.IsPcoConnected;
            pcoRefreshBtn.IsEnabled = _vm.IsPcoConnected;

            var prevStIdx = pcoServiceTypeCombo.SelectedIndex;
            pcoServiceTypeCombo.Items.Clear();
            foreach (var st in _vm.PcoServiceTypes) pcoServiceTypeCombo.Items.Add(st.Name);
            if (_vm.PcoServiceTypes.Count > 0)
                pcoServiceTypeCombo.SelectedIndex = Math.Clamp(prevStIdx < 0 ? 0 : prevStIdx, 0, _vm.PcoServiceTypes.Count - 1);

            pcoPlanList.Items.Clear();
            foreach (var pl in _vm.PcoUpcomingPlans)
                pcoPlanList.Items.Add($"{pl.Dates} — {(string.IsNullOrWhiteSpace(pl.Title) ? "Untitled Plan" : pl.Title)}");
            pcoImportPlanBtn.IsEnabled = false;
        }

        pcoPlanList.SelectionChanged += (_, _) =>
            pcoImportPlanBtn.IsEnabled = pcoPlanList.SelectedIndex >= 0 && pcoPlanList.SelectedIndex < _vm.PcoUpcomingPlans.Count;

        pcoServiceTypeCombo.SelectionChanged += async (_, _) =>
        {
            int idx = pcoServiceTypeCombo.SelectedIndex;
            if (idx >= 0 && idx < _vm.PcoServiceTypes.Count)
            {
                await _vm.FetchPcoPlansAsync(_vm.PcoServiceTypes[idx].Id);
                RefreshPcoLists();
            }
        };

        pcoSignInBtn.Click += async (_, _) =>
        {
            var clientId = pcoClientIdBox.Text?.Trim() ?? "";
            if (string.IsNullOrEmpty(clientId))
            {
                pcoStatusText.Text = "Enter your Planning Center OAuth Client ID first (Redirect URI: http://127.0.0.1:<port>/pco/callback).";
                return;
            }
            var pkce = _vm.GeneratePcoPkce();
            if (pkce is null || !_vm.StartPcoOAuthListener(pkce.State, out ushort port) || port == 0)
            {
                pcoStatusText.Text = "Could not start local OAuth callback listener.";
                return;
            }
            var redirectUri = $"http://127.0.0.1:{port}/pco/callback";
            var authUrl = _vm.BuildPcoOAuthUrl(clientId, redirectUri, pkce.Challenge, pkce.State);
            pcoStatusText.Text = $"Waiting for Planning Center sign-in on {redirectUri}…";
            pcoSignInBtn.IsEnabled = false;
            try
            {
                System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo(authUrl) { UseShellExecute = true });
                var deadline = DateTime.UtcNow.AddMinutes(3);
                string? authCode = null;
                while (DateTime.UtcNow < deadline && !pcoOAuthCts.IsCancellationRequested)
                {
                    if (_vm.PollPcoOAuthCode(out var code))
                    {
                        authCode = code;
                        break;
                    }
                    await Task.Delay(250, pcoOAuthCts.Token);
                }
                _vm.StopPcoOAuthListener();
                if (!string.IsNullOrEmpty(authCode))
                {
                    await _vm.ExchangePcoAuthorizationCodeAsync(clientId, authCode, pkce.Verifier, redirectUri);
                    RefreshPcoLists();
                }
                else if (!pcoOAuthCts.IsCancellationRequested)
                {
                    pcoStatusText.Text = "Planning Center sign-in timed out. Try again.";
                }
            }
            catch (OperationCanceledException)
            {
                _vm.StopPcoOAuthListener();
            }
            catch (Exception ex)
            {
                _vm.StopPcoOAuthListener();
                pcoStatusText.Text = $"Planning Center sign-in failed: {ex.Message}";
            }
            finally
            {
                pcoSignInBtn.IsEnabled = true;
            }
        };

        pcoRefreshBtn.Click += async (_, _) =>
        {
            await _vm.FetchPcoServiceTypesAsync();
            RefreshPcoLists();
        };

        pcoDisconnectBtn.Click += (_, _) =>
        {
            _vm.DisconnectPco();
            RefreshPcoLists();
        };

        pcoImportPlanBtn.Click += async (_, _) =>
        {
            int idx = pcoPlanList.SelectedIndex;
            if (idx < 0 || idx >= _vm.PcoUpcomingPlans.Count) return;
            var plan = _vm.PcoUpcomingPlans[idx];
            pcoImportPlanBtn.IsEnabled = false;
            try
            {
                var res = await _vm.ImportPcoPlanAsync(plan.ServiceTypeId, plan.Id);
                pcoStatusText.Text = _vm.PcoStatusMessage;
                if (res.Ok != 0) ShowNotice(_vm.PcoStatusMessage);
            }
            finally
            {
                pcoImportPlanBtn.IsEnabled = pcoPlanList.SelectedIndex >= 0;
            }
        };

        RefreshPcoLists();

        var pcoBtnRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        pcoBtnRow.Children.Add(pcoSignInBtn);
        pcoBtnRow.Children.Add(pcoRefreshBtn);
        pcoBtnRow.Children.Add(pcoDisconnectBtn);

        var pcoCardStack = new StackPanel { Spacing = 10 };
        pcoCardStack.Children.Add(new TextBlock { Text = "PLANNING CENTER ONLINE (SERVICES v2 • OAUTH2 PKCE + DPAPI)", FontSize = 11.5, FontWeight = Microsoft.UI.Text.FontWeights.Bold, Opacity = 0.85 });
        pcoCardStack.Children.Add(pcoClientIdBox);
        pcoCardStack.Children.Add(pcoBtnRow);
        pcoCardStack.Children.Add(pcoStatusText);
        pcoCardStack.Children.Add(pcoServiceTypeCombo);
        pcoCardStack.Children.Add(pcoPlanList);
        pcoCardStack.Children.Add(pcoImportPlanBtn);

        // Automated Wall-Clock Service Intervals Card
        var intervalsRowsHost = new StackPanel { Spacing = 6 };
        var intNameBox = new TextBox { Header = "Interval Name", PlaceholderText = "e.g. Sunday Countdown", Width = 190 };
        var intDayCombo = new ComboBox { Header = "Day", Width = 120 };
        intDayCombo.Items.Add("Every Day");
        intDayCombo.Items.Add("Sunday");
        intDayCombo.Items.Add("Monday");
        intDayCombo.Items.Add("Tuesday");
        intDayCombo.Items.Add("Wednesday");
        intDayCombo.Items.Add("Thursday");
        intDayCombo.Items.Add("Friday");
        intDayCombo.Items.Add("Saturday");
        intDayCombo.SelectedIndex = 1;

        var intHourBox = new NumberBox { Header = "Hour (0–23)", Minimum = 0, Maximum = 23, Value = 9, Width = 96, SpinButtonPlacementMode = NumberBoxSpinButtonPlacementMode.Compact };
        var intMinBox = new NumberBox { Header = "Min", Minimum = 0, Maximum = 59, Value = 55, Width = 86, SpinButtonPlacementMode = NumberBoxSpinButtonPlacementMode.Compact };
        var intActionCombo = new ComboBox { Header = "Action", Width = 145 };
        string[] intervalActions = { "timer_start", "timer_reset", "macro", "worship_pad" };
        intActionCombo.Items.Add("Start Timer");
        intActionCombo.Items.Add("Reset Timer");
        intActionCombo.Items.Add("Trigger Macro");
        intActionCombo.Items.Add("Start Worship Pad");
        intActionCombo.SelectedIndex = 0;

        var intTargetBox = new TextBox { Header = "Target ID / Key", Text = "timer_countdown", Width = 145 };
        var intAddBtn = new Button { Content = "Add Interval", VerticalAlignment = VerticalAlignment.Bottom };

        void RefreshIntervalsUi()
        {
            _vm.RefreshServiceIntervals();
            intervalsRowsHost.Children.Clear();
            if (_vm.ServiceIntervals.Count == 0)
            {
                intervalsRowsHost.Children.Add(new TextBlock
                {
                    Text = "No automated service intervals configured yet. Add one below to trigger countdowns, macros, or worship pads automatically at service time.",
                    FontSize = 12,
                    TextWrapping = TextWrapping.Wrap,
                    Opacity = 0.75
                });
                return;
            }
            foreach (var iv in _vm.ServiceIntervals.ToList())
            {
                var ivId = iv.Id;
                var row = new Grid { ColumnSpacing = 8 };
                row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
                row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });

                var info = new TextBlock
                {
                    Text = $"{iv.WeekdayLabel} {iv.FormattedTime}  •  {iv.Name}  ({iv.ActionKind} → {iv.TargetId})",
                    FontSize = 12.5,
                    VerticalAlignment = VerticalAlignment.Center,
                    TextWrapping = TextWrapping.Wrap
                };
                Grid.SetColumn(info, 0);

                var delBtn = new Button { Content = "Remove", Padding = new Thickness(8, 3, 8, 3) };
                delBtn.Click += (_, _) =>
                {
                    _vm.DeleteServiceInterval(ivId);
                    RefreshIntervalsUi();
                };
                Grid.SetColumn(delBtn, 1);

                row.Children.Add(info);
                row.Children.Add(delBtn);
                intervalsRowsHost.Children.Add(row);
            }
        }

        intAddBtn.Click += (_, _) =>
        {
            var name = string.IsNullOrWhiteSpace(intNameBox.Text) ? "Service Trigger" : intNameBox.Text.Trim();
            int weekday = intDayCombo.SelectedIndex <= 0 ? -1 : intDayCombo.SelectedIndex - 1;
            int hr = Math.Clamp((int)Math.Round(double.IsNaN(intHourBox.Value) ? 9 : intHourBox.Value), 0, 23);
            int mn = Math.Clamp((int)Math.Round(double.IsNaN(intMinBox.Value) ? 0 : intMinBox.Value), 0, 59);
            var action = intActionCombo.SelectedIndex >= 0 && intActionCombo.SelectedIndex < intervalActions.Length
                ? intervalActions[intActionCombo.SelectedIndex]
                : "timer_start";
            var target = string.IsNullOrWhiteSpace(intTargetBox.Text) ? "timer_countdown" : intTargetBox.Text.Trim();
            _vm.SaveServiceInterval(new ServiceIntervalDto("", name, weekday, hr, mn, true, action, target));
            intNameBox.Text = "";
            RefreshIntervalsUi();
        };

        RefreshIntervalsUi();

        var intFormRow1 = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        intFormRow1.Children.Add(intNameBox);
        intFormRow1.Children.Add(intDayCombo);
        intFormRow1.Children.Add(intHourBox);
        intFormRow1.Children.Add(intMinBox);

        var intFormRow2 = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        intFormRow2.Children.Add(intActionCombo);
        intFormRow2.Children.Add(intTargetBox);
        intFormRow2.Children.Add(intAddBtn);

        var intervalsCardStack = new StackPanel { Spacing = 10 };
        intervalsCardStack.Children.Add(new TextBlock { Text = "AUTOMATED SERVICE INTERVALS (WALL-CLOCK SCHEDULER)", FontSize = 11.5, FontWeight = Microsoft.UI.Text.FontWeights.Bold, Opacity = 0.85 });
        intervalsCardStack.Children.Add(intervalsRowsHost);
        intervalsCardStack.Children.Add(intFormRow1);
        intervalsCardStack.Children.Add(intFormRow2);

        var pcoIntervalsPanel = new StackPanel { Spacing = 14, Padding = new Thickness(0, 10, 12, 10) };
        pcoIntervalsPanel.Children.Add(MakeSettingsCard(pcoCardStack));
        pcoIntervalsPanel.Children.Add(MakeSettingsCard(intervalsCardStack));
        pivot.Items.Add(new PivotItem { Header = "PCO & Intervals", Content = new ScrollViewer { Content = pcoIntervalsPanel } });

        // Settings is its own top-level window, so it has the standard Windows caption buttons (minimize,
        // maximize, close) rather than an in-app close button, and the main window stays usable beside it.
        pivot.Width = double.NaN;
        pivot.Height = double.NaN;
        var settingsRoot = new Grid
        {
            Padding = new Thickness(16, 8, 16, 16),
            RequestedTheme = RootGrid.RequestedTheme,
        };
        if (Application.Current.Resources.TryGetValue("BoothCanvasBrush", out var canvasObj) && canvasObj is Brush canvas)
            settingsRoot.Background = canvas;
        settingsRoot.Children.Add(pivot);
        var win = new Window { Title = "Prezent Settings", Content = settingsRoot };
        double scale = RootGrid.XamlRoot?.RasterizationScale ?? 1.0;   // AppWindow sizes are physical pixels
        win.AppWindow.Resize(new global::Windows.Graphics.SizeInt32(
            (int)Math.Round((pivotW + 64) * scale), (int)Math.Round((pivotH + 140) * scale)));
        var settingsClosed = new TaskCompletionSource();
        win.Closed += (_, _) => settingsClosed.TrySetResult();

        _refreshDisplayPicker = screenStudio.RefreshExternalState;
        _refreshPhoneRemoteSettings = refreshNetQr;
        settingsWindowRef = win;
        _settingsWindow = win;
        _settingsPivot = pivot;
        try
        {
            win.Activate();
            await settingsClosed.Task;
        }
        finally
        {
            _settingsWindow = null;
            _settingsPivot = null;
            pcoOAuthCts.Cancel();
            pcoOAuthCts.Dispose();
            if (!_closed) _vm.StopPcoOAuthListener();   // the main window closing disposes the view model
            _refreshDisplayPicker = null;
            _refreshPhoneRemoteSettings = null;
        }
        if (_closed) return;
        if (launchThemeDesignerAfterSettings)
        {
            await ShowThemeDesignerAsync();
        }
        else if (launchStageLayoutAfterSettings)
        {
            await ShowStageLayoutEditorAsync();
        }
        else if (launchWatchFoldersAfterSettings)
        {
            await ShowWatchFoldersDialogAsync();
        }
    }

    // MARK: - Audience output display
    // The engine's index for the chosen display right now, or -1 (Automatic) when none was chosen or it
    // is not attached. The fallback is said out loud: the output goes where the operator did not choose.
    private int ResolveAudienceDisplayIndex(IReadOnlyList<DisplayDto> displays)
    {
        if (_audienceDisplay is null) return -1;
        var match = _audienceDisplay.FindIn(displays);
        if (match is not null) return match.Index;
        ShowNotice($"The display chosen for the audience output ({_audienceDisplay.Name}) is not connected. The first external display is used instead.");
        return -1;
    }

    // After the choice changed: an open output moves to the chosen display. It is left alone when it is
    // already there, because re-opening recreates the window and the audience would see a flash.
    private void MoveOpenAudienceOutput()
    {
        _vm.RefreshStatus();
        if (!_vm.IsAudienceOutputOpen) return;
        var displays = _vm.ListDisplays();
        var target = _audienceDisplay?.FindIn(displays) ?? displays.FirstOrDefault(d => !d.IsPrimary);   // nothing chosen: what Automatic picks
        if (target is not null && target.DisplayId == _vm.AudienceOutputDisplayId) return;
        _vm.OpenAudienceOutput(ResolveAudienceDisplayIndex(displays));
    }

    private void OnOpenCaptureSettings(object sender, RoutedEventArgs e) => RunGuarded("capture settings", ShowCaptureSettingsDialogAsync);

    private async Task ShowCaptureSettingsDialogAsync()
    {
        var prod = _vm.GetProductionStatus();
        var rtmpBox = new TextBox { Header = "RTMP / RTMPS Server URL", Text = _rtmpUrl, Width = 440 };
        rtmpBox.TextChanged += (_, _) => _rtmpUrl = rtmpBox.Text;

        var recBtn = new Button { Content = prod.IsRecording != 0 ? "Stop Local MP4 Recording" : "Start Hardware MP4 Recording (Desktop)" };
        recBtn.Click += (_, _) =>
        {
            if (_vm.GetProductionStatus().IsRecording != 0)
            {
                _vm.StopProgramRecording();
                recBtn.Content = "Start Hardware MP4 Recording (Desktop)";
            }
            else
            {
                var outPath = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory), "Prezent_Program.mp4");
                // The label follows what really happened, not what was asked for.
                if (_vm.StartProgramRecording(outPath, 8000, useHevc: false)) recBtn.Content = "Stop Local MP4 Recording";
            }
        };

        var streamBtn = new Button { Content = prod.IsStreamingRtmp != 0 ? "Stop RTMP Live Stream" : "Start RTMP Live Stream" };
        streamBtn.Click += (_, _) =>
        {
            var running = _vm.GetProductionStatus().IsStreamingRtmp != 0;
            if (_vm.SetRtmpStream(!running, _rtmpUrl, 6000)) streamBtn.Content = !running ? "Stop RTMP Live Stream" : "Start RTMP Live Stream";
        };

        // What the renderer cannot do is said and its controls are off, rather than a "recording" or
        // "streaming" state shown that writes or sends nothing.
        var stack = new StackPanel { Spacing = 10 };
        if (!_vm.IsProgramRecordingSupported)
        {
            stack.Children.Add(new TextBlock { Text = EngineViewModel.RecordingUnsupportedNotice, TextWrapping = TextWrapping.Wrap });
            recBtn.IsEnabled = false;
        }
        if (!_vm.IsRtmpStreamSupported)
        {
            stack.Children.Add(new TextBlock { Text = EngineViewModel.RtmpUnsupportedNotice, TextWrapping = TextWrapping.Wrap });
            rtmpBox.IsEnabled = false;
            streamBtn.IsEnabled = false;
        }
        stack.Children.Add(rtmpBox);
        stack.Children.Add(recBtn);
        stack.Children.Add(streamBtn);

        var dlg = new ContentDialog
        {
            Title = "Capture Settings (Disk & RTMP)",
            Content = stack,
            CloseButtonText = "Close"
        };
        await ShowDialogAsync(dlg);
    }

    private void OnOpenKeyMappings(object sender, RoutedEventArgs e) => RunGuarded("key mappings", ShowKeyMappingsDialogAsync);

    private async Task ShowKeyMappingsDialogAsync()
    {
        var txt = new TextBlock
        {
            Text = "F1 — Clear All   |   F2 — Clear Slide   |   F3 — Clear Media\n" +
                   "F4 — Clear Props |   F5 — Clear Audio   |   F6 — Clear Message\n" +
                   "F7 — Clear Announcements\n\n" +
                   "Ctrl+1 — Toggle Audience Output   |   Ctrl+2 — Toggle Stage Server\n" +
                   "Ctrl+Alt+1 — Configure Screens    |   Ctrl+R — Reflow / Lyric Editor\n" +
                   "Page Down — Go Live (Classic)     |   Ctrl+Shift+N — Alerts Window\n" +
                   "Ctrl+Shift+L — Toggle Low Light   |   Ctrl+, — Open Settings\n" +
                   "Ctrl+N — New Song                 |   Ctrl+O — Open Schedule\n" +
                   "Ctrl+S — Save Schedule            |   Ctrl+Shift+S — Save Schedule As",
            FontFamily = new Microsoft.UI.Xaml.Media.FontFamily("Consolas"),
            FontSize = 12
        };
        var dlg = new ContentDialog
        {
            Title = "ProPresenter & EasyWorship Key Mappings",
            Content = txt,
            CloseButtonText = "Close"
        };
        await ShowDialogAsync(dlg);
    }

    private void OnOpenGpuSelector(object sender, RoutedEventArgs e) => RunGuarded("settings", () => ShowSettingsDialogAsync(4));

    // A large deck takes a while to unpack and convert: the import runs on a background thread.
    private async void OnImportPowerPoint(object sender, RoutedEventArgs e)
    {
        if (_longTaskRunning || _vm.IsBusy) return;
        _longTaskRunning = true;
        try
        {
            // global:: because inside this namespace "Windows" means Prezent.Windows.
            var picker = new global::Windows.Storage.Pickers.FileOpenPicker();
            picker.FileTypeFilter.Add(".pptx");
            var hwnd = WinRT.Interop.WindowNative.GetWindowHandle(this);
            WinRT.Interop.InitializeWithWindow.Initialize(picker, hwnd);
            var file = await picker.PickSingleFileAsync();
            if (file is null) return;
            var res = await _vm.ImportPowerPointAsync(file.Path, addToSchedule: true);
            if (res.Ok == 0) ShowNotice($"The PowerPoint file could not be imported: {res.GetMessage()}");
        }
        catch (Exception ex)
        {
            CrashLog.Write("import powerpoint", ex);
            ShowNotice($"The PowerPoint file could not be imported: {ex.Message}");
        }
        finally
        {
            _longTaskRunning = false;
        }
    }

    // The button label follows IsAudienceOutputOpen (OnViewModelPropertyChanged), which the renderer reports.
    // Opening goes to the display chosen in Settings, looked up now: display indices change when cables move.
    private void OnToggleAudienceOutput(object sender, RoutedEventArgs e) =>
        _vm.ToggleAudienceOutput(_vm.IsAudienceOutputOpen ? -1 : ResolveAudienceDisplayIndex(_vm.ListDisplays()));

    private void OnToggleStageDisplayOutput(object sender, RoutedEventArgs e)
    {
        _vm.ToggleScreenOutput("screen_stage");
        _refreshDisplayPicker?.Invoke();
    }

    private void OnEnableAllAssignedScreens(object sender, RoutedEventArgs e)
    {
        int n = _vm.OpenAllAssignedScreenOutputs();
        if (n > 0) ShowNotice($"Enabled {n} physical screen output{(n == 1 ? "" : "s")}");
        _refreshDisplayPicker?.Invoke();
    }

    private void OnPlayForegroundVideo(object sender, RoutedEventArgs e) =>
        RunGuarded("foreground video", () => PickAndPlayMediaAsync(isForeground: true));

    private void OnPlayBackgroundMedia(object sender, RoutedEventArgs e) =>
        RunGuarded("background media", () => PickAndPlayMediaAsync(isForeground: false));

    private async Task PickAndPlayMediaAsync(bool isForeground)
    {
        var path = isForeground
            ? await PickOpenFileAsync(".mp4", ".mov", ".mkv", ".webm", ".avi", ".wmv", ".m4v")
            : await PickOpenFileAsync(".mp4", ".mov", ".mkv", ".webm", ".avi", ".wmv", ".m4v", ".png", ".jpg", ".jpeg", ".bmp", ".webp");
        if (string.IsNullOrEmpty(path)) return;
        var endAction = isForeground ? PrezentMediaEndAction.Clear : PrezentMediaEndAction.Hold;
        if (_vm.SetActiveMedia(path, isForeground, endAction))
        {
            ShowNotice(isForeground
                ? $"Playing foreground video “{Path.GetFileName(path)}”"
                : $"Set background media “{Path.GetFileName(path)}”");
        }
    }

    private void OnOpenUrlLyricEditor(object sender, RoutedEventArgs e) => RunGuarded("lyric editor", ShowUrlLyricEditorDialogAsync);

    private async Task ShowUrlLyricEditorDialogAsync()
    {
        var urlBox = new TextBox { PlaceholderText = "Paste public song lyrics URL (https://...)", Width = 440 };
        var grabBtn = new Button { Content = "Grab Lyrics" };
        var statusText = new TextBlock { Text = "Paste a public URL containing lyrics or edit directly below.", TextWrapping = TextWrapping.Wrap, FontSize = 12 };
        var titleBox = new TextBox { PlaceholderText = "Song Title", Width = 240 };
        var authorBox = new TextBox { PlaceholderText = "Author / Artist", Width = 180 };
        var ccliBox = new TextBox { PlaceholderText = "CCLI #", Width = 95 };
        var linesBox = new ComboBox { Width = 100 };
        linesBox.Items.Add("2 / slide");
        linesBox.Items.Add("4 / slide");
        linesBox.Items.Add("6 / slide");
        linesBox.SelectedIndex = 1;

        var lyricsBox = new TextBox
        {
            AcceptsReturn = true,
            TextWrapping = TextWrapping.Wrap,
            Height = 280,
            PlaceholderText = "Verse 1\nAmazing grace how sweet the sound..."
        };

        string sourceOrigin = "web_editor";
        string copyrightText = "";
        int GetMaxLines() => linesBox.SelectedIndex switch { 0 => 2, 2 => 6, _ => 4 };

        grabBtn.Click += async (_, _) =>
        {
            grabBtn.IsEnabled = false;
            statusText.Text = "Fetching lyrics…";
            try
            {
                var draft = await _vm.FetchLyricsFromUrlAsync(urlBox.Text);
                statusText.Text = draft.Message;
                if (draft.Ok)
                {
                    titleBox.Text = draft.Title;
                    authorBox.Text = draft.Author;
                    ccliBox.Text = draft.CcliNumber;
                    copyrightText = draft.Copyright;
                    sourceOrigin = string.IsNullOrEmpty(draft.SourceHost) ? "web_url" : draft.SourceHost;
                    lyricsBox.Text = draft.Lyrics;
                }
            }
            catch (Exception ex)
            {
                // async void: nothing else would catch it, and the button would stay disabled.
                CrashLog.Write("grab lyrics", ex);
                statusText.Text = "The lyrics could not be fetched.";
            }
            finally
            {
                grabBtn.IsEnabled = true;
            }
        };

        var cleanAllBtn = new Button { Content = "Auto-Clean All" };
        cleanAllBtn.Click += (_, _) => lyricsBox.Text = _vm.FormatLyrics(lyricsBox.Text, PrezentLyricFormatFlags.CleanAll, GetMaxLines());

        var stripChordsBtn = new Button { Content = "Strip Chords" };
        stripChordsBtn.Click += (_, _) => lyricsBox.Text = _vm.FormatLyrics(lyricsBox.Text, PrezentLyricFormatFlags.StripChords, GetMaxLines());

        var cleanPunctBtn = new Button { Content = "Clean Punctuation" };
        cleanPunctBtn.Click += (_, _) => lyricsBox.Text = _vm.FormatLyrics(lyricsBox.Text, PrezentLyricFormatFlags.StripPunctuation, GetMaxLines());

        var reflowBtn = new Button { Content = "Reflow Slides" };
        reflowBtn.Click += (_, _) => lyricsBox.Text = _vm.FormatLyrics(lyricsBox.Text, PrezentLyricFormatFlags.ReflowSlides, GetMaxLines());

        var urlRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        urlRow.Children.Add(urlBox);
        urlRow.Children.Add(grabBtn);

        var metaRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        metaRow.Children.Add(titleBox);
        metaRow.Children.Add(authorBox);
        metaRow.Children.Add(ccliBox);
        metaRow.Children.Add(linesBox);

        var toolsRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6 };
        toolsRow.Children.Add(cleanAllBtn);
        toolsRow.Children.Add(stripChordsBtn);
        toolsRow.Children.Add(cleanPunctBtn);
        toolsRow.Children.Add(reflowBtn);

        var panel = new StackPanel { Spacing = 8, Width = 640 };
        panel.Children.Add(urlRow);
        panel.Children.Add(statusText);
        panel.Children.Add(metaRow);
        panel.Children.Add(toolsRow);
        panel.Children.Add(lyricsBox);

        var dialog = new ContentDialog
        {
            Title = "Reflow / URL Lyric Editor",
            Content = panel,
            PrimaryButtonText = "Save & Add to Schedule",
            SecondaryButtonText = "Save to Library",
            CloseButtonText = "Cancel",
            DefaultButton = ContentDialogButton.Primary
        };

        var result = await ShowDialogAsync(dialog);
        if (result == ContentDialogResult.Primary || result == ContentDialogResult.Secondary)
        {
            _vm.SaveEditedSong(
                titleBox.Text,
                authorBox.Text,
                copyrightText,
                ccliBox.Text,
                sourceOrigin,
                lyricsBox.Text,
                GetMaxLines(),
                addToSchedule: result == ContentDialogResult.Primary);
        }
    }

    // ---- Phase D (ABI v16) Command Handlers: Undo/Redo, Pre-Flight Check, Watch Folders, Stage Layout, Live Captions & Volunteer Booth Lock ----

    private void UpdateUndoRedoAndLockUi()
    {
        bool locked = _vm.IsBoothLocked;
        UndoMenuItem.IsEnabled = !locked && _vm.CanUndo;
        UndoMenuItem.Text = string.IsNullOrEmpty(_vm.UndoLabel) ? "Undo" : $"Undo {_vm.UndoLabel}";
        RedoMenuItem.IsEnabled = !locked && _vm.CanRedo;
        RedoMenuItem.Text = string.IsNullOrEmpty(_vm.RedoLabel) ? "Redo" : $"Redo {_vm.RedoLabel}";

        ClearScheduleMenuItem.IsEnabled = !locked;
        CreateBackupMenuItem.IsEnabled = !locked;
        RestoreBackupMenuItem.IsEnabled = !locked;
        ThemeDesignerMenuItem.IsEnabled = !locked;
        StageLayoutMenuItem.IsEnabled = !locked;
        SettingsMenuItem.IsEnabled = !locked;
        ThemesToolbarButton.IsEnabled = !locked;
        ReflowToolbarButton.IsEnabled = !locked;
        SettingsToolbarButton.IsEnabled = !locked;
        if (locked) _settingsWindow?.Close();   // Settings is its own window, so it can be open when the booth locks

        BoothLockLabel.Visibility = locked ? Visibility.Visible : Visibility.Collapsed;
        BoothLockGlyph.Glyph = locked ? "\uE72E" : "\uE785";
        BoothLockMenuItem.Text = locked ? "Unlock Volunteer Booth Mode…" : "Enable Volunteer Booth Lock…";
    }

    private void OnUndo(object sender, RoutedEventArgs e)
    {
        if (_vm.IsBoothLocked) return;
        var lbl = _vm.PerformUndo();
        if (lbl is not null) ShowNotice(string.IsNullOrEmpty(lbl) ? "Undid last edit" : $"Undo: {lbl}");
        UpdateUndoRedoAndLockUi();
    }

    private void OnRedo(object sender, RoutedEventArgs e)
    {
        if (_vm.IsBoothLocked) return;
        var lbl = _vm.PerformRedo();
        if (lbl is not null) ShowNotice(string.IsNullOrEmpty(lbl) ? "Redid edit" : $"Redo: {lbl}");
        UpdateUndoRedoAndLockUi();
    }

    private void OnOpenPreflightCheck(object sender, RoutedEventArgs e) =>
        RunGuarded("preflight check", ShowPreflightCheckAsync);

    private async Task ShowPreflightCheckAsync()
    {
        string? pendingHint = null;
        var dlg = PreflightCheckDialog.CreatePreflightDialog(
            _vm,
            _vm.ListDisplays(),
            hint => pendingHint = hint);
        await ShowDialogAsync(dlg);
        if (!string.IsNullOrEmpty(pendingHint))
        {
            switch (pendingHint)
            {
                case "open_screens":
                    await ShowSettingsDialogAsync(1);
                    break;
                case "open_settings_general":
                    await ShowSettingsDialogAsync(0);
                    break;
                case "open_network":
                    await ShowSettingsDialogAsync(2);
                    break;
            }
        }
    }

    private void OnOpenWatchFolders(object sender, RoutedEventArgs e) =>
        RunGuarded("watch folders", ShowWatchFoldersDialogAsync);

    private async Task ShowWatchFoldersDialogAsync()
    {
        var dlg = MediaWatchFoldersDialog.Create(_vm, PickFolderAsync, ShowNotice);
        await ShowDialogAsync(dlg);
    }

    private void OnOpenStageLayoutEditor(object sender, RoutedEventArgs e)
    {
        if (_vm.IsBoothLocked) return;
        RunGuarded("stage layout editor", ShowStageLayoutEditorAsync);
    }

    private async Task ShowStageLayoutEditorAsync()
    {
        var dlg = StageLayoutEditorDialog.Create(_vm, ShowNotice);
        await ShowDialogAsync(dlg);
    }

    private void OnOpenLiveCaptions(object sender, RoutedEventArgs e) =>
        RunGuarded("live captions", ShowLiveCaptionsDialogAsync);

    private async Task ShowLiveCaptionsDialogAsync()
    {
        var dlg = WindowsLiveCaptionsBridge.CreateDialog(
            _vm,
            _liveCaptionsBridge,
            LocalNetworkAddress(),
            _stageServerPort,
            _stageServerPort != 0,
            () => OnToggleStageServer(this, new RoutedEventArgs()),
            ShowNotice);
        await ShowDialogAsync(dlg);
    }

    private void OnOpenBoothLock(object sender, RoutedEventArgs e) =>
        RunGuarded("booth lock", ShowBoothLockDialogAsync);

    private async Task ShowBoothLockDialogAsync()
    {
        var dlg = PreflightCheckDialog.CreateBoothLockDialog(_vm, ShowNotice, UpdateUndoRedoAndLockUi);
        await ShowDialogAsync(dlg);
        UpdateUndoRedoAndLockUi();
    }
}
