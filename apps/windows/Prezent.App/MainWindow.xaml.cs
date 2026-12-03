using Microsoft.UI;
using Microsoft.UI.Dispatching;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Controls.Primitives;
using Microsoft.UI.Xaml.Media;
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
    private string _ccliLicenseNumber = "";
    private string _rtmpUrl = "rtmp://a.rtmp.youtube.com/live2";
    private AudienceDisplayChoice? _audienceDisplay;   // null = Automatic (the first external display)
    private Action? _refreshDisplayPicker;             // set while Settings is showing the display picker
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
        ApplyWorkspaceMode(_vm.WorkspaceMode);
        ApplyAppearanceVisuals();
        UpdateGpuBadge();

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
            _watchTimer.Stop();
            _frameTimer.Stop();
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
            if (!File.Exists(_onboardingMarkerPath))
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
            // The display picker in Settings follows displays being plugged in and out, at the status poll's rate.
            if (++_watchTicks % 10 == 0) _refreshDisplayPicker?.Invoke();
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
            _classicShell ??= new ClassicScheduleShell(_vm) { AdvanceScheduleAfterGoLive = _advanceScheduleAfterGoLive };
            WorkspaceShellHost.Content = _classicShell;
        }
        else
        {
            _studioShell ??= new ProStudioShell(_vm);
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

        var onboardingPanel = new StackPanel { Spacing = 14 };
        onboardingPanel.Children.Add(modeBox);
        onboardingPanel.Children.Add(keepAwakeToggle);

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
        }
        else
        {
            _stageServerPort = _vm.StartStageServer(50050);
            if (_stageServerPort == 0)
            {
                ShowNotice("The LAN stage & remote server could not start. Another program may be using port 50050.");
            }
        }
    }

    // A bundle with media can be gigabytes: the archive is written on a background thread.
    private async void OnExportBundle(object sender, RoutedEventArgs e)
    {
        if (_longTaskRunning || _vm.IsBusy) return;
        _longTaskRunning = true;
        try
        {
            var dest = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory), "SundayService.pztpkg");
            var res = await _vm.ExportPztpkgAsync(dest, includeMedia: true);
            ShowNotice(res.Ok != 0
                ? $"Service bundle exported to {dest}"
                : $"The service bundle could not be exported: {res.GetMessage()}");
        }
        catch (Exception ex)
        {
            CrashLog.Write("export bundle", ex);
            ShowNotice($"The service bundle could not be exported: {ex.Message}");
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

    private async Task ShowSettingsDialogAsync(int initialPivotIndex)
    {
        var pivot = new Pivot { SelectedIndex = initialPivotIndex, Width = 640, Height = 400 };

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

        var ccliBox = new TextBox { Header = "Organization CCLI License #", Text = _ccliLicenseNumber, PlaceholderText = "e.g. 1234567", Width = 220 };
        ccliBox.TextChanged += (_, _) => _ccliLicenseNumber = ccliBox.Text;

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
        generalPanel.Children.Add(appearanceCombo);
        generalPanel.Children.Add(dimSlider);
        generalPanel.Children.Add(warmToggle);
        generalPanel.Children.Add(modeCombo);
        generalPanel.Children.Add(advGoLiveToggle);
        generalPanel.Children.Add(howToggle);
        generalPanel.Children.Add(localeBox);
        generalPanel.Children.Add(ccliBox);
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

        // 2. Screens & Edge Blend
        var warp = _vm.GetScreenWarp("screen_main");
        var leftBlend = new Slider { Header = "Left Edge Blend (%)", Minimum = 0, Maximum = 35, Value = warp.BlendLeft * 100 };
        var rightBlend = new Slider { Header = "Right Edge Blend (%)", Minimum = 0, Maximum = 35, Value = warp.BlendRight * 100 };
        void ApplyBlend()
        {
            var cfg = _vm.GetScreenWarp("screen_main");
            cfg.BlendLeft = (float)(leftBlend.Value / 100.0);
            cfg.BlendRight = (float)(rightBlend.Value / 100.0);
            _vm.SetScreenWarp(cfg);
        }
        leftBlend.ValueChanged += (_, _) => ApplyBlend();
        rightBlend.ValueChanged += (_, _) => ApplyBlend();

        var videoInToggle = new ToggleSwitch { Header = "Enable Live Camera / Video Input (Layer 2)", IsOn = _vm.GetBroadcastStatus().LiveVideoInputEnabled != 0 };
        videoInToggle.Toggled += (_, _) => _vm.SetLiveVideoInputEnabled(videoInToggle.IsOn);
        // Off stays possible (a request from the web remote may have turned it on); on is not offered.
        if (!_vm.IsLiveCameraSupported && !videoInToggle.IsOn) videoInToggle.IsEnabled = false;

        var (displayPicker, refreshDisplayPicker) = BuildAudienceDisplayPicker();
        var screensPanel = new StackPanel { Spacing = 10, Padding = new Thickness(0, 10, 0, 0) };
        screensPanel.Children.Add(displayPicker);
        screensPanel.Children.Add(leftBlend);
        screensPanel.Children.Add(rightBlend);
        screensPanel.Children.Add(videoInToggle);
        if (!_vm.IsLiveCameraSupported)
        {
            screensPanel.Children.Add(new TextBlock { Text = EngineViewModel.CameraUnsupportedNotice, TextWrapping = TextWrapping.Wrap, FontSize = 12 });
        }
        pivot.Items.Add(new PivotItem { Header = "Screens & Inputs", Content = new ScrollViewer { Content = screensPanel } });

        // 3. Audio & Network
        var stageBtn = new Button { Content = _stageServerPort != 0 ? "Stop LAN Stage & Remote Server" : "Start LAN Stage & Remote Server (:50050)" };
        // The web remote only answers requests that carry the access token, so the link is shown whole.
        var remoteLinkBox = new TextBox { Header = "Web remote link (open on a phone or tablet on this network)", IsReadOnly = true, Width = 560 };
        var newLinkBtn = new Button { Content = "Replace the remote link (devices using the old one are locked out)" };
        void ShowRemoteLink() => remoteLinkBox.Text = _stageServerPort != 0
            ? _vm.BuildRemoteUrl(LocalNetworkAddress(), _stageServerPort)
            : "Start the server to get the link";
        ShowRemoteLink();
        stageBtn.Click += (_, _) =>
        {
            OnToggleStageServer(this, new RoutedEventArgs());
            stageBtn.Content = _stageServerPort != 0 ? "Stop LAN Stage & Remote Server" : "Start LAN Stage & Remote Server (:50050)";
            ShowRemoteLink();
        };
        newLinkBtn.Click += (_, _) =>
        {
            _vm.RegenerateRemoteAccessToken();
            ShowRemoteLink();
        };
        var netPanel = new StackPanel { Spacing = 10, Padding = new Thickness(0, 10, 0, 0) };
        netPanel.Children.Add(new TextBlock
        {
            Text = _vm.IsAudioPlaybackSupported
                ? "Internal Audio Engine: 16-Channel Multi-Bus Routing (FOH / Stream / Stage)"
                : EngineViewModel.AudioUnsupportedNotice,
            FontSize = 12
        });
        netPanel.Children.Add(stageBtn);
        netPanel.Children.Add(remoteLinkBox);
        netPanel.Children.Add(newLinkBtn);
        netPanel.Children.Add(new TextBlock { Text = "Endpoints: /stage (Confidence) • /remote (Web Control) • /v1/* (Companion / Stream Deck)", FontSize = 11 });
        pivot.Items.Add(new PivotItem { Header = "Audio & Network", Content = netPanel });

        // 4. MIDI & Blackmagic Design (ProPresenter-Compatible MIDI + DeckLink SDI Key&Fill + ATEM)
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

        var dlCfg = _vm.GetDeckLinkConfig();
        var bmNotice = new TextBlock
        {
            Text = "Blackmagic DeckLink hardware SDI output and ATEM switcher session handshake are not yet implemented. Use MIDI or NDI for live broadcast integration.",
            FontSize = 11,
            TextWrapping = TextWrapping.Wrap
        };
        var dlToggle = new ToggleSwitch
        {
            Header = $"Blackmagic DeckLink / UltraStudio SDI Output ({(dlCfg.RuntimeAvailable != 0 ? "Driver Detected — Output Not Yet Implemented" : "Not Yet Implemented")})",
            IsOn = false,
            IsEnabled = false
        };
        var dlModeBox = new ComboBox { Header = "SDI Video Mode", Width = 220, IsEnabled = false };
        string[] sdiModes = { "1080p23.98", "1080p29.97", "1080p30", "1080p59.94", "1080p60", "1080i59.94", "2160p30", "2160p59.94", "2160p60" };
        foreach (var sm in sdiModes) dlModeBox.Items.Add(sm);
        dlModeBox.SelectedIndex = Math.Max(0, Array.IndexOf(sdiModes, dlCfg.GetVideoMode()));

        var dlKeyBox = new ComboBox { Header = "Alpha Keying Mode", Width = 340, IsEnabled = false };
        dlKeyBox.Items.Add("Standard Single-Link SDI Program");
        dlKeyBox.Items.Add("External Key + Fill (Dual-Link SDI for ATEM)");
        dlKeyBox.Items.Add("Internal Hardware Keyer (DSK over SDI In)");
        dlKeyBox.SelectedIndex = Math.Clamp((int)dlCfg.KeyingMode, 0, 2);

        var atemCfg = _vm.GetAtemConfig();
        var atemIpBox = new TextBox { Header = "Blackmagic ATEM Switcher IP (Not Yet Implemented)", Text = atemCfg.GetIpAddress(), Width = 260, IsEnabled = false };
        var atemCutBtn = new Button { Content = "ATEM Cut", IsEnabled = false };
        var atemDskBtn = new Button { Content = "Toggle ATEM DSK 1", IsEnabled = false };
        var atemBtns = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        atemBtns.Children.Add(atemCutBtn);
        atemBtns.Children.Add(atemDskBtn);

        var devicesPanel = new StackPanel { Spacing = 10, Padding = new Thickness(0, 10, 0, 0) };
        devicesPanel.Children.Add(midiEnableToggle);
        devicesPanel.Children.Add(midiChanBox);
        devicesPanel.Children.Add(midiOffsetBox);
        devicesPanel.Children.Add(midiTestBtn);
        devicesPanel.Children.Add(bmNotice);
        devicesPanel.Children.Add(dlToggle);
        devicesPanel.Children.Add(dlModeBox);
        devicesPanel.Children.Add(dlKeyBox);
        devicesPanel.Children.Add(atemIpBox);
        devicesPanel.Children.Add(atemBtns);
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
        advPanel.Children.Add(new TextBlock { Text = $"Prezent v1.4 • Core ABI v{EngineViewModel.ExpectedAbiVersion} • Direct3D 11.1 + CoreMIDI/WinMM + Blackmagic DeckLink/ATEM", FontSize = 11 });
        pivot.Items.Add(new PivotItem { Header = "GPU & Video", Content = new ScrollViewer { Content = advPanel } });

        var dlg = new ContentDialog
        {
            Title = "Prezent Settings",
            Content = pivot,
            CloseButtonText = "Done"
        };
        // Another dialog is up, so this one will not be shown: the hook belongs to the Settings already open.
        if (_dialogOpen) return;
        _refreshDisplayPicker = refreshDisplayPicker;
        try
        {
            await ShowDialogAsync(dlg);
        }
        finally
        {
            _refreshDisplayPicker = null;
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

    // The display picker for Settings: Automatic, every attached display, and the remembered display
    // when it is not attached. Refresh re-reads the displays; it is called on the status poll.
    private (StackPanel Panel, Action Refresh) BuildAudienceDisplayPicker()
    {
        var combo = new ComboBox { Header = "Audience Output Display", Width = 460 };
        var confirmPanel = new StackPanel { Spacing = 6, Visibility = Visibility.Collapsed };
        var confirmBtn = new Button { Content = "Use this display anyway" };
        var cancelBtn = new Button { Content = "Cancel" };
        var confirmBtns = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        confirmBtns.Children.Add(confirmBtn);
        confirmBtns.Children.Add(cancelBtn);
        confirmPanel.Children.Add(new TextBlock
        {
            Text = "That is the display you are working on: the audience output will cover this window. Ctrl+1 closes the output again.",
            TextWrapping = TextWrapping.Wrap,
            FontSize = 12
        });
        confirmPanel.Children.Add(confirmBtns);

        var choices = new List<AudienceDisplayChoice?>();   // what each item stands for; null = Automatic
        IReadOnlyList<DisplayDto>? shownDisplays = null;
        AudienceDisplayChoice? shownChoice = null;
        var shownSelection = -1;                            // the item that stands for the choice in force
        AudienceDisplayChoice? pendingPrimary = null;       // picked, waiting for the confirmation

        void Refresh()
        {
            // Never rebuilt under the operator's hand: not while the list is open or a confirmation is pending.
            if (combo.IsDropDownOpen || pendingPrimary is not null) return;
            var displays = _vm.ListDisplays();
            if (shownDisplays is not null && shownDisplays.SequenceEqual(displays) && shownChoice == _audienceDisplay) return;
            shownDisplays = displays;
            shownChoice = _audienceDisplay;
            choices.Clear();
            combo.Items.Clear();
            combo.Items.Add("Automatic (first external display)");
            choices.Add(null);
            foreach (var d in displays)
            {
                combo.Items.Add(d.Label);
                choices.Add(new AudienceDisplayChoice(d.Name, d.Width, d.Height, d.IsPrimary));
            }
            var match = _audienceDisplay?.FindIn(displays);
            shownSelection = match is not null ? match.Index + 1 : 0;
            if (_audienceDisplay is not null && match is null)
            {
                // Still listed, so the picker shows what is remembered rather than what is used meanwhile.
                combo.Items.Add($"{_audienceDisplay.Name} — {_audienceDisplay.Width}x{_audienceDisplay.Height} (not connected: Automatic is used)");
                choices.Add(_audienceDisplay);
                shownSelection = choices.Count - 1;
            }
            combo.SelectedIndex = shownSelection;   // set last: the handler below ignores this item
        }

        // The list itself is not rebuilt here (this runs inside the combo's own selection handling):
        // the next Refresh does it, because the choice it was built for has changed.
        void Apply(AudienceDisplayChoice? choice)
        {
            _audienceDisplay = choice;
            shownSelection = combo.SelectedIndex;
            SaveAppearancePreferences();
            MoveOpenAudienceOutput();
        }

        combo.SelectionChanged += (_, _) =>
        {
            var selected = combo.SelectedIndex;
            if (selected < 0 || selected >= choices.Count) return;
            pendingPrimary = null;
            confirmPanel.Visibility = Visibility.Collapsed;
            if (selected == shownSelection) return;   // set by Refresh, or the operator went back to the choice in force
            var choice = choices[selected];
            if (choice is { IsPrimary: true })
            {
                // Not applied until confirmed: it would put the output over the operator's own screen.
                pendingPrimary = choice;
                confirmPanel.Visibility = Visibility.Visible;
                return;
            }
            Apply(choice);
        };
        confirmBtn.Click += (_, _) =>
        {
            var choice = pendingPrimary;
            if (choice is null) return;
            pendingPrimary = null;
            confirmPanel.Visibility = Visibility.Collapsed;
            Apply(choice);
        };
        cancelBtn.Click += (_, _) =>
        {
            pendingPrimary = null;
            confirmPanel.Visibility = Visibility.Collapsed;
            combo.SelectedIndex = shownSelection;
        };

        Refresh();
        var panel = new StackPanel { Spacing = 6 };
        panel.Children.Add(combo);
        panel.Children.Add(confirmPanel);
        return (panel, Refresh);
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
                   "Ctrl+N — New Song",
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
}
