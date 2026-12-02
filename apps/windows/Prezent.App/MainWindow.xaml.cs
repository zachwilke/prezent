using Microsoft.UI;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Controls.Primitives;
using Microsoft.UI.Xaml.Media;
using Prezent.App.Shells;
using Prezent.CoreInterop;
using Prezent.Windows.Brand;
using System.Text.Json;

namespace Prezent.App;

public sealed partial class MainWindow : Window
{
    private sealed record AppearancePrefs(string Mode, double DimLevel, bool WarmFilter);

    private readonly EngineViewModel _vm;
    private readonly ProStudioShell _studioShell;
    private readonly ClassicScheduleShell _classicShell;
    private readonly string _onboardingMarkerPath;
    private readonly string _appearancePrefsPath;
    private bool _syncingAppearanceControls;
    private bool _stageServerRunning;
    private bool _showHouseOfWorship = true;
    private bool _advanceScheduleAfterGoLive;
    private string _ccliLicenseNumber = "";
    private string _rtmpUrl = "rtmp://a.rtmp.youtube.com/live2";

    public MainWindow()
    {
        InitializeComponent();

        var appData = Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
            "Prezent");
        Directory.CreateDirectory(appData);
        var dbPath = Path.Combine(appData, "prezent.sqlite3");
        _onboardingMarkerPath = Path.Combine(appData, "onboarding.done");
        _appearancePrefsPath = Path.Combine(appData, "appearance.json");

        _vm = new EngineViewModel(dbPath, enableGpuRenderer: true);
        _studioShell = new ProStudioShell(_vm);
        _classicShell = new ClassicScheduleShell(_vm);

        LoadAppearancePreferences();
        ApplyWorkspaceMode(_vm.WorkspaceMode);
        ApplyAppearanceVisuals();
        UpdateGpuBadge();
        Closed += (_, _) => _vm.Dispose();

        if (!File.Exists(_onboardingMarkerPath) && Content is FrameworkElement root)
        {
            root.Loaded += async (_, _) => await ShowOnboardingDialogAsync();
        }
    }

    private void ApplyWorkspaceMode(PrezentWorkspaceMode mode)
    {
        _vm.SetWorkspaceMode(mode);
        WorkspaceShellHost.Content = mode == PrezentWorkspaceMode.Classic
            ? _classicShell
            : _studioShell;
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
            _vm.LowLightDimLevel = prefs.DimLevel;
            _vm.LowLightWarmFilter = prefs.WarmFilter;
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
            var json = JsonSerializer.Serialize(new AppearancePrefs(modeStr, _vm.LowLightDimLevel, _vm.LowLightWarmFilter));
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

    private async void OnOpenOnboarding(object sender, RoutedEventArgs e) => await ShowOnboardingDialogAsync();

    private async Task ShowOnboardingDialogAsync()
    {
        var modeBox = new RadioButtons
        {
            Header = "Choose the booth layout your team already knows (you can switch anytime in Settings → General):",
            SelectedIndex = _vm.WorkspaceMode == PrezentWorkspaceMode.Classic ? 1 : 0
        };
        modeBox.Items.Add("Studio (ProPresenter-Familiar) — Libraries, Playlists, 1-Click Live Slides & F1–F7 Clear Groups");
        modeBox.Items.Add("Classic (EasyWorship-Familiar) — Schedule, Preview + Go Live, Alerts & V#/C# Instant Jump");

        var dlg = new ContentDialog
        {
            XamlRoot = Content.XamlRoot,
            Title = "Welcome to Prezent",
            Content = modeBox,
            PrimaryButtonText = "Get Started",
            DefaultButton = ContentDialogButton.Primary
        };
        await dlg.ShowAsync();
        ApplyWorkspaceMode(modeBox.SelectedIndex == 1 ? PrezentWorkspaceMode.Classic : PrezentWorkspaceMode.Studio);
        try { File.WriteAllText(_onboardingMarkerPath, DateTime.UtcNow.ToString("O")); } catch { }
    }

    private async void OnOpenAlerts(object sender, RoutedEventArgs e)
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
            XamlRoot = Content.XamlRoot,
            Title = "Alerts (Nursery · Message · Foldback)",
            Content = pivot,
            SecondaryButtonText = "Clear Live Alert",
            CloseButtonText = "Close"
        };
        if (await dlg.ShowAsync() == ContentDialogResult.Secondary)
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
        if (_stageServerRunning)
        {
            _vm.StopStageServer();
            _stageServerRunning = false;
        }
        else
        {
            _vm.StartStageServer(50050);
            _stageServerRunning = true;
        }
    }

    private void OnExportBundle(object sender, RoutedEventArgs e)
    {
        var dest = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory), "SundayService.pztpkg");
        _vm.ExportPztpkg(dest, includeMedia: true);
    }

    private void OnExportCcli(object sender, RoutedEventArgs e)
    {
        var dest = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory), "Prezent_CCLI_Report.csv");
        _vm.ExportCcliReport(dest, "csv");
    }

    private async void OnOpenSettings(object sender, RoutedEventArgs e) => await ShowSettingsDialogAsync(0);
    private async void OnOpenSettingsScreens(object sender, RoutedEventArgs e) => await ShowSettingsDialogAsync(1);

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
            _classicShell.AdvanceScheduleAfterGoLive = _advanceScheduleAfterGoLive;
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

        var generalPanel = new StackPanel { Spacing = 10, Padding = new Thickness(0, 10, 0, 0) };
        generalPanel.Children.Add(appearanceCombo);
        generalPanel.Children.Add(dimSlider);
        generalPanel.Children.Add(warmToggle);
        generalPanel.Children.Add(modeCombo);
        generalPanel.Children.Add(advGoLiveToggle);
        generalPanel.Children.Add(howToggle);
        generalPanel.Children.Add(localeBox);
        generalPanel.Children.Add(ccliBox);
        pivot.Items.Add(new PivotItem { Header = "General", Content = new ScrollViewer { Content = generalPanel } });

        // 2. Screens & Edge Blend
        var warp = _vm.GetScreenWarp("screen_main");
        var leftBlend = new Slider { Header = "Left Edge Blend (%)", Minimum = 0, Maximum = 35, Value = warp.EdgeBlendLeft * 100 };
        var rightBlend = new Slider { Header = "Right Edge Blend (%)", Minimum = 0, Maximum = 35, Value = warp.EdgeBlendRight * 100 };
        void ApplyBlend()
        {
            var cfg = _vm.GetScreenWarp("screen_main");
            cfg.EdgeBlendLeft = (float)(leftBlend.Value / 100.0);
            cfg.EdgeBlendRight = (float)(rightBlend.Value / 100.0);
            _vm.SetScreenWarp(cfg);
        }
        leftBlend.ValueChanged += (_, _) => ApplyBlend();
        rightBlend.ValueChanged += (_, _) => ApplyBlend();

        var videoInToggle = new ToggleSwitch { Header = "Enable Live Camera / Video Input (Layer 2)", IsOn = _vm.GetBroadcastStatus().LiveVideoInputEnabled != 0 };
        videoInToggle.Toggled += (_, _) => _vm.SetLiveVideoInputEnabled(videoInToggle.IsOn);

        var screensPanel = new StackPanel { Spacing = 10, Padding = new Thickness(0, 10, 0, 0) };
        screensPanel.Children.Add(leftBlend);
        screensPanel.Children.Add(rightBlend);
        screensPanel.Children.Add(videoInToggle);
        pivot.Items.Add(new PivotItem { Header = "Screens & Inputs", Content = screensPanel });

        // 3. Audio & Network
        var stageBtn = new Button { Content = _stageServerRunning ? "Stop LAN Stage & Remote Server" : "Start LAN Stage & Remote Server (:50050)" };
        stageBtn.Click += (_, _) =>
        {
            OnToggleStageServer(this, new RoutedEventArgs());
            stageBtn.Content = _stageServerRunning ? "Stop LAN Stage & Remote Server" : "Start LAN Stage & Remote Server (:50050)";
        };
        var netPanel = new StackPanel { Spacing = 10, Padding = new Thickness(0, 10, 0, 0) };
        netPanel.Children.Add(new TextBlock { Text = "Internal Audio Engine: 16-Channel Multi-Bus Routing (FOH / Stream / Stage)", FontSize = 12 });
        netPanel.Children.Add(stageBtn);
        netPanel.Children.Add(new TextBlock { Text = "Endpoints: /stage (Confidence) • /remote (Web Control) • /v1/* (Companion / Stream Deck)", FontSize = 11 });
        pivot.Items.Add(new PivotItem { Header = "Audio & Network", Content = netPanel });

        // 4. GPU & Advanced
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

        var advPanel = new StackPanel { Spacing = 10, Padding = new Thickness(0, 10, 0, 0) };
        advPanel.Children.Add(gpuCombo);
        advPanel.Children.Add(new TextBlock { Text = "Prezent v1.3 • Core ABI v9 • Direct3D 11.1 HLSL Hardware Acceleration", FontSize = 11 });
        pivot.Items.Add(new PivotItem { Header = "GPU & Advanced", Content = advPanel });

        var dlg = new ContentDialog
        {
            XamlRoot = Content.XamlRoot,
            Title = "Prezent Settings",
            Content = pivot,
            CloseButtonText = "Done"
        };
        await dlg.ShowAsync();
    }

    private async void OnOpenCaptureSettings(object sender, RoutedEventArgs e)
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
                _vm.StartProgramRecording(outPath, 8000, useHevc: false);
                recBtn.Content = "Stop Local MP4 Recording";
            }
        };

        var streamBtn = new Button { Content = prod.IsStreamingRtmp != 0 ? "Stop RTMP Live Stream" : "Start RTMP Live Stream" };
        streamBtn.Click += (_, _) =>
        {
            var running = _vm.GetProductionStatus().IsStreamingRtmp != 0;
            _vm.SetRtmpStream(!running, _rtmpUrl, 6000);
            streamBtn.Content = !running ? "Stop RTMP Live Stream" : "Start RTMP Live Stream";
        };

        var stack = new StackPanel { Spacing = 10 };
        stack.Children.Add(rtmpBox);
        stack.Children.Add(recBtn);
        stack.Children.Add(streamBtn);

        var dlg = new ContentDialog
        {
            XamlRoot = Content.XamlRoot,
            Title = "Capture Settings (Disk & RTMP)",
            Content = stack,
            CloseButtonText = "Close"
        };
        await dlg.ShowAsync();
    }

    private async void OnOpenKeyMappings(object sender, RoutedEventArgs e)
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
            XamlRoot = Content.XamlRoot,
            Title = "ProPresenter & EasyWorship Key Mappings",
            Content = txt,
            CloseButtonText = "Close"
        };
        await dlg.ShowAsync();
    }

    private async void OnOpenGpuSelector(object sender, RoutedEventArgs e) => await ShowSettingsDialogAsync(3);

    private void OnToggleAudienceOutput(object sender, RoutedEventArgs e)
    {
        _vm.ToggleAudienceOutput();
        AudienceOutputLabel.Text = _vm.IsAudienceOutputOpen ? "Stop" : "Output";
    }

    private async void OnOpenUrlLyricEditor(object sender, RoutedEventArgs e)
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
            grabBtn.IsEnabled = true;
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
            XamlRoot = Content.XamlRoot,
            Title = "Reflow / URL Lyric Editor",
            Content = panel,
            PrimaryButtonText = "Save & Add to Schedule",
            SecondaryButtonText = "Save to Library",
            CloseButtonText = "Cancel",
            DefaultButton = ContentDialogButton.Primary
        };

        var result = await dialog.ShowAsync();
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
