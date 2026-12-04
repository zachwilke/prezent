using System.Globalization;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Text.Json.Nodes;
using Microsoft.UI.Dispatching;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Prezent.CoreInterop;

namespace Prezent.App;

// Anonymous usage statistics (see Prezent.CoreInterop/Telemetry.cs for exactly what is sent). Sends only from a
// Release build, only after the choice was shown (onboarding or the one-time notice) and only while sharing is on.
public sealed partial class MainWindow
{
    private static readonly HttpClient s_telemetryHttp = new() { Timeout = TimeSpan.FromSeconds(15) };
    private string _telemetryPath = "";
    private TelemetryState _telemetry = new();
    private DispatcherQueueTimer? _telemetryTimer;
    private bool _telemetryLaunchSent;
    private bool _telemetryNoticeOpen;

#if DEBUG
    private const bool TelemetryCanSend = false;   // development builds never send
#else
    private const bool TelemetryCanSend = true;
#endif

    private void InitializeTelemetry(string appDataDir)
    {
        _telemetryPath = Path.Combine(appDataDir, "telemetry.json");
        _telemetry = TelemetryState.Load(_telemetryPath);
        // First look 20 s after launch (first frame and library ready), then every 5 minutes.
        _telemetryTimer = DispatcherQueue.CreateTimer();
        _telemetryTimer.IsRepeating = false;
        _telemetryTimer.Interval = TimeSpan.FromSeconds(20);
        _telemetryTimer.Tick += (_, _) =>
        {
            if (_closed) return;
            RunGuarded("telemetry", TelemetryTickAsync);
            _telemetryTimer.Interval = TimeSpan.FromMinutes(5);
            _telemetryTimer.Start();
        };
        _telemetryTimer.Start();
    }

    private void StopTelemetry() => _telemetryTimer?.Stop();

    private void SetTelemetry(TelemetryState state)
    {
        _telemetry = state;
        _telemetry.Save(_telemetryPath);
    }

    private async Task TelemetryTickAsync()
    {
        if (!_telemetry.NoticeShown)
        {
            await OfferTelemetryNoticeAsync();
            return;
        }
        if (!_telemetry.IsActive) return;
        SetTelemetry(_telemetry.EnsureInstallId());
        if (!_telemetryLaunchSent)
        {
            _telemetryLaunchSent = true;
            await SendTelemetryAsync(TelemetryPayload.AppStarted(_telemetry.InstallId!, CurrentTelemetryDevice(),
                _vm.WorkspaceMode == PrezentWorkspaceMode.Classic ? "classic" : "studio", DateTimeOffset.Now));
        }
        var today = TelemetryPayload.DayString(DateTimeOffset.Now);
        if (_telemetry.UsageDay is { } day && day != today)
        {
            var summary = DailyUsageEvent(day);
            // The day is closed either way: a summary that fails to send is dropped, not retried forever.
            SetTelemetry(_telemetry.ForDay(today));
            await SendTelemetryAsync(summary);
        }
        SampleTelemetryUsage(today);
    }

    /// <summary>Installs that finished onboarding before usage statistics existed see the choice once, never mid-show.</summary>
    private async Task OfferTelemetryNoticeAsync()
    {
        if (_telemetryNoticeOpen || !File.Exists(_onboardingMarkerPath) || IsShowInProgress()) return;
        _telemetryNoticeOpen = true;
        try
        {
            var dlg = new ContentDialog
            {
                Title = "Help Improve Prezent",
                Content = new TextBlock
                {
                    Text = "Prezent now shares anonymous usage statistics: your computer's hardware and Windows version, and once a day " +
                           "which features were used. Never your songs, slides, file names or anything that identifies you or your church.\n\n" +
                           "You can see exactly what is sent, or turn it off, in Settings › General.",
                    TextWrapping = TextWrapping.Wrap,
                    MaxWidth = 460
                },
                PrimaryButtonText = "OK",
                SecondaryButtonText = "Turn Off",
                DefaultButton = ContentDialogButton.Primary
            };
            var result = await ShowDialogAsync(dlg);
            if (result is null) return;   // another dialog was up: ask on a later tick
            var state = _telemetry with { NoticeShown = true };
            SetTelemetry(result == ContentDialogResult.Secondary ? state.WithEnabled(false) : state);
        }
        finally
        {
            _telemetryNoticeOpen = false;
        }
    }

    private void SampleTelemetryUsage(string today)
    {
        var state = _telemetry.ForDay(today);
        var features = new HashSet<string>(state.UsageFeatures ?? []);
        var broadcast = _vm.GetBroadcastStatus();
        var prod = _vm.GetProductionStatus();
        void Note(string feature, bool on) { if (on) features.Add(feature); }
        Note(TelemetryFeatures.AudienceOutput, _vm.IsAudienceOutputOpen);
        Note(TelemetryFeatures.StageOutput, _vm.ActiveScreenOutputs.Any(o => o.IsOpen && o.Role == "stage"));
        Note(TelemetryFeatures.LanServer, _stageServerPort != 0);
        Note(TelemetryFeatures.Ndi, broadcast.NdiSenderActive != 0);
        Note(TelemetryFeatures.Recording, prod.IsRecording != 0);
        Note(TelemetryFeatures.Streaming, prod.IsStreamingRtmp != 0);
        Note(TelemetryFeatures.LiveCaptions, prod.LiveCaptionsEnabled != 0);
        Note(TelemetryFeatures.LiveVideoInput, broadcast.LiveVideoInputEnabled != 0);
        var librarySize = state.UsageLibrarySize;
        if (librarySize is null)
        {
            const int cap = 1000;   // once a day: only the count, bucketed
            var count = _vm.QueryLibraryItems("", cap).Count;
            librarySize = TelemetryPayload.LibrarySizeBucket(count, truncated: count >= cap);
        }
        SetTelemetry(state with
        {
            UsageFeatures = features.Order().ToArray(),
            UsageMaxScreens = Math.Max(state.UsageMaxScreens, _vm.ActiveScreenOutputs.Count(o => o.IsOpen)),
            UsageLibrarySize = librarySize
        });
    }

    private JsonObject DailyUsageEvent(string day) => TelemetryPayload.DailyUsage(
        _telemetry.InstallId ?? "(created when sharing starts)", AppUpdateFeed.DisplayVersion(CurrentAppVersion), day,
        _telemetry.UsageFeatures ?? [], _telemetry.UsageMaxScreens, _telemetry.UsageLibrarySize ?? "unknown", DateTimeOffset.Now);

    private async Task SendTelemetryAsync(JsonObject evt)
    {
        if (!TelemetryCanSend || !_telemetry.IsActive) return;
        try
        {
            using var content = new StringContent(TelemetryPayload.BatchBody(evt).ToJsonString(), System.Text.Encoding.UTF8, "application/json");
            using var _ = await s_telemetryHttp.PostAsync(TelemetryPayload.Endpoint, content);
        }
        catch (Exception ex) when (ex is HttpRequestException or TaskCanceledException) { }   // offline: skip
    }

    private TelemetryDevice CurrentTelemetryDevice()
    {
        string cpuModel = "unknown";
        try
        {
            using var key = Microsoft.Win32.Registry.LocalMachine.OpenSubKey(@"HARDWARE\DESCRIPTION\System\CentralProcessor\0");
            if (key?.GetValue("ProcessorNameString") is string name && name.Trim().Length > 0) cpuModel = name.Trim();
        }
        catch (Exception ex) when (ex is System.Security.SecurityException or UnauthorizedAccessException or IOException) { }
        return new TelemetryDevice(
            OsVersion: Environment.OSVersion.Version.ToString(),
            CpuArch: RuntimeInformation.OSArchitecture.ToString().ToLowerInvariant(),
            CpuModel: cpuModel,
            CpuCores: Environment.ProcessorCount,
            RamGb: (int)Math.Round(GC.GetGCMemoryInfo().TotalAvailableMemoryBytes / 1073741824.0),
            GpuModel: _vm.ActiveGpu?.Name ?? "unknown",
            Displays: _vm.ListDisplays().Select(d => $"{d.Width}x{d.Height}").ToList(),   // sizes only, never names
            AppVersion: AppUpdateFeed.DisplayVersion(CurrentAppVersion),
            Language: CultureInfo.CurrentUICulture.TwoLetterISOLanguageName);
    }

    /// <summary>What this computer sends: the launch event and today's summary, as JSON.</summary>
    private string TelemetryPreview()
    {
        var id = _telemetry.InstallId ?? "(created when sharing starts)";
        var events = new JsonArray(
            TelemetryPayload.AppStarted(id, CurrentTelemetryDevice(),
                _vm.WorkspaceMode == PrezentWorkspaceMode.Classic ? "classic" : "studio", DateTimeOffset.Now),
            DailyUsageEvent(TelemetryPayload.DayString(DateTimeOffset.Now)));
        return events.ToJsonString(new JsonSerializerOptions { WriteIndented = true });
    }

    /// <summary>Onboarding's usage-statistics switch.</summary>
    private ToggleSwitch BuildTelemetryOnboardingToggle() => new()
    {
        Header = "Share anonymous usage statistics (your computer's hardware and Windows version, and which features get used; " +
                 "never your songs, slides, file names or anything that identifies you or your church)",
        OnContent = "On — helps improve Prezent",
        OffContent = "Off",
        IsOn = _telemetry.Enabled
    };

    private void ApplyTelemetryOnboardingChoice(bool share) =>
        SetTelemetry((_telemetry with { NoticeShown = true }).WithEnabled(share));

    /// <summary>Settings > General > Anonymous Usage Statistics.</summary>
    private StackPanel BuildTelemetrySettingsPanel()
    {
        var panel = new StackPanel { Spacing = 6 };
        panel.Children.Add(new TextBlock { Text = "Anonymous Usage Statistics", FontWeight = Microsoft.UI.Text.FontWeights.SemiBold });
        var toggle = new ToggleSwitch { Header = "Share anonymous usage statistics to help improve Prezent", IsOn = _telemetry.Enabled };
        toggle.Toggled += (_, _) => SetTelemetry((_telemetry with { NoticeShown = true }).WithEnabled(toggle.IsOn));
        panel.Children.Add(toggle);
        panel.Children.Add(new TextBlock
        {
            Text = "Your computer's hardware and Windows version, Prezent's version and language, and once a day which features were used " +
                   "and a rough library size. Never library content, titles, file names, device or computer names, network details or " +
                   "anything that identifies you or your church. Turning this off also deletes the random ID used.",
            TextWrapping = TextWrapping.Wrap,
            FontSize = 12
        });
        var payload = new TextBox
        {
            IsReadOnly = true,
            AcceptsReturn = true,
            TextWrapping = TextWrapping.NoWrap,
            FontFamily = new FontFamily("Consolas"),
            FontSize = 11,
            Height = 220
        };
        ScrollViewer.SetVerticalScrollBarVisibility(payload, ScrollBarVisibility.Auto);
        ScrollViewer.SetHorizontalScrollBarVisibility(payload, ScrollBarVisibility.Auto);
        var expander = new Expander { Header = "Show what's sent", Content = payload, HorizontalAlignment = HorizontalAlignment.Stretch };
        expander.Expanding += (_, _) => payload.Text = TelemetryPreview();
        panel.Children.Add(expander);
        return panel;
    }
}
