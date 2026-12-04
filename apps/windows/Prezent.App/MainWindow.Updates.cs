using Microsoft.UI.Dispatching;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Prezent.CoreInterop;
using Windows.Management.Deployment;

namespace Prezent.App;

// Software updates, managed by Prezent (Windows never updates it on its own; see generate_appinstaller.py).
// Once a day, and never while a show is in progress, Prezent reads Prezent.appinstaller from the latest
// release. A newer version is announced in the notice bar and Settings; the operator installs it, or with
// automatic installs on Prezent stages it right away. A staged update is applied by Windows when Prezent is
// closed, so nothing ever restarts or changes under a running show.
public sealed partial class MainWindow
{
    private static readonly HttpClient s_updateHttp = new() { Timeout = TimeSpan.FromSeconds(30) };
    private string _updatePrefsPath = "";
    private AppUpdatePreferences _updatePrefs = new();
    private AppUpdateOffer? _pendingUpdate;
    private bool _updateStaged;
    private bool _updateBusy;
    private DispatcherQueueTimer? _updateTimer;
    private Action? _refreshUpdateSettings;   // set while Settings > General is open

    /// <summary>Packaged (MSIX) installs can update in place; the portable ZIP can only point to the download.</summary>
    private static bool IsPackaged => s_isPackaged.Value;

    private static readonly Lazy<bool> s_isPackaged = new(() =>
    {
        // APPMODEL_ERROR_NO_PACKAGE (15700) when the process has no package identity; asking only for the
        // length gives ERROR_INSUFFICIENT_BUFFER (122) when it has one.
        uint length = 0;
        return GetCurrentPackageFullName(ref length, null) != 15700;
    });

    [System.Runtime.InteropServices.DllImport("kernel32.dll", CharSet = System.Runtime.InteropServices.CharSet.Unicode)]
    private static extern int GetCurrentPackageFullName(ref uint packageFullNameLength, char[]? packageFullName);

    private static Version CurrentAppVersion
    {
        get
        {
            if (IsPackaged)
            {
                var v = global::Windows.ApplicationModel.Package.Current.Id.Version;
                return new Version(v.Major, v.Minor, v.Build, v.Revision);
            }
            return typeof(MainWindow).Assembly.GetName().Version ?? new Version(0, 0, 0, 0);
        }
    }

    /// <summary>Audience output, recording or streaming: no scheduled check and no install while true.</summary>
    private bool IsShowInProgress()
    {
        if (_vm.IsAudienceOutputOpen) return true;
        var prod = _vm.GetProductionStatus();
        return prod.IsRecording != 0 || prod.IsStreamingRtmp != 0;
    }

    private void InitializeUpdates(string appDataDir)
    {
        _updatePrefsPath = Path.Combine(appDataDir, "updates.json");
        _updatePrefs = AppUpdatePreferences.Load(_updatePrefsPath);
        // First look two minutes after launch (not while the operator is setting up), then hourly; a check
        // only goes out when the last one is a day old.
        _updateTimer = DispatcherQueue.CreateTimer();
        _updateTimer.IsRepeating = false;
        _updateTimer.Interval = TimeSpan.FromMinutes(2);
        _updateTimer.Tick += (_, _) =>
        {
            if (_closed) return;
            RunGuarded("scheduled update check", () => CheckForUpdatesAsync(userInitiated: false));
            _updateTimer.Interval = TimeSpan.FromHours(1);
            _updateTimer.Start();
        };
        _updateTimer.Start();
    }

    private void StopUpdates() => _updateTimer?.Stop();

    private void OnCheckForUpdates(object sender, RoutedEventArgs e) =>
        RunGuarded("check for updates", () => CheckForUpdatesAsync(userInitiated: true));

    private async Task CheckForUpdatesAsync(bool userInitiated)
    {
        if (_updateBusy || _updateStaged)
        {
            if (userInitiated && _updateStaged && _pendingUpdate is { } staged)
                ShowNotice($"Prezent {staged.DisplayVersion} is downloaded and installs when you close Prezent.");
            return;
        }
        if (!userInitiated
            && (!_updatePrefs.AutomaticallyCheck || IsShowInProgress()
                || !AppUpdateFeed.IsCheckDue(_updatePrefs.LastCheck, DateTimeOffset.UtcNow)))
        {
            return;
        }

        _updateBusy = true;
        _refreshUpdateSettings?.Invoke();
        try
        {
            AppUpdateOffer? offer;
            try
            {
                offer = await AppUpdateFeed.FetchAsync(s_updateHttp, CancellationToken.None);
            }
            catch (Exception ex) when (ex is HttpRequestException or TaskCanceledException or InvalidDataException)
            {
                if (userInitiated) ShowNotice($"Could not check for updates: {ex.Message}");
                return;
            }
            if (_closed) return;
            _updatePrefs = _updatePrefs with { LastCheck = DateTimeOffset.UtcNow };
            _updatePrefs.Save(_updatePrefsPath);

            if (offer is null || !AppUpdateFeed.IsNewer(offer.Version, CurrentAppVersion))
            {
                _pendingUpdate = null;
                if (userInitiated) ShowNotice($"Prezent is up to date ({AppUpdateFeed.DisplayVersion(CurrentAppVersion)}).");
                return;
            }

            _pendingUpdate = offer;
            if (!userInitiated && _updatePrefs.AutomaticallyInstall && IsPackaged && !IsShowInProgress())
            {
                await StageUpdateAsync(offer);
                return;
            }
            ShowNotice(IsPackaged
                ? $"Prezent {offer.DisplayVersion} is available. Install it from Settings › General › Software Updates; it applies when you close Prezent."
                : $"Prezent {offer.DisplayVersion} is available. Download it from Settings › General › Software Updates.");
        }
        finally
        {
            _updateBusy = false;
            _refreshUpdateSettings?.Invoke();
        }
    }

    /// <summary>
    /// Downloads the update and hands it to Windows, which applies it when Prezent is closed (no forced shutdown).
    /// The portable build opens the download page instead.
    /// </summary>
    private async Task StageUpdateAsync(AppUpdateOffer offer)
    {
        if (!IsPackaged)
        {
            await global::Windows.System.Launcher.LaunchUriAsync(AppUpdateFeed.ReleasesPageUri);
            return;
        }
        var wasBusy = _updateBusy;
        _updateBusy = true;
        _refreshUpdateSettings?.Invoke();
        try
        {
            var packageManager = new PackageManager();
            var result = await packageManager.AddPackageByAppInstallerFileAsync(
                AppUpdateFeed.FeedUri, AddPackageByAppInstallerOptions.None, packageManager.GetDefaultPackageVolume());
            if (_closed) return;
            if (result.ExtendedErrorCode is { } error)
            {
                ShowNotice($"Prezent {offer.DisplayVersion} could not be installed: {result.ErrorText} (0x{error.HResult:X8}).");
                return;
            }
            _updateStaged = true;
            ShowNotice($"Prezent {offer.DisplayVersion} is downloaded and installs when you close Prezent.");
        }
        finally
        {
            _updateBusy = wasBusy;
            _refreshUpdateSettings?.Invoke();
        }
    }

    /// <summary>Settings > General > Software Updates.</summary>
    private StackPanel BuildUpdateSettingsPanel()
    {
        var panel = new StackPanel { Spacing = 6 };
        panel.Children.Add(new TextBlock { Text = "Software Updates", FontWeight = Microsoft.UI.Text.FontWeights.SemiBold });

        var autoCheck = new ToggleSwitch
        {
            Header = "Check for updates automatically (once a day, never during a show)",
            IsOn = _updatePrefs.AutomaticallyCheck
        };
        var autoInstall = new ToggleSwitch
        {
            Header = IsPackaged
                ? "Download updates automatically and install them when Prezent closes"
                : "Automatic installs need the installed (MSIX) version of Prezent",
            IsOn = _updatePrefs.AutomaticallyInstall && IsPackaged,
            IsEnabled = IsPackaged && _updatePrefs.AutomaticallyCheck
        };
        var status = new TextBlock { TextWrapping = TextWrapping.Wrap, FontSize = 12 };
        var action = new Button();

        void Refresh()
        {
            autoInstall.IsEnabled = IsPackaged && _updatePrefs.AutomaticallyCheck;
            var current = AppUpdateFeed.DisplayVersion(CurrentAppVersion);
            if (_pendingUpdate is { } offer)
            {
                status.Text = _updateStaged
                    ? $"Prezent {offer.DisplayVersion} is downloaded and installs when you close Prezent (you have {current})."
                    : $"Prezent {offer.DisplayVersion} is available (you have {current}).";
                action.Content = IsPackaged ? "Install Update" : "Download…";
                action.IsEnabled = !_updateBusy && !_updateStaged;
            }
            else
            {
                status.Text = _updatePrefs.LastCheck is { } last
                    ? $"Prezent {current} · last checked {last.ToLocalTime():g}"
                    : $"Prezent {current}";
                action.Content = _updateBusy ? "Checking…" : "Check Now";
                action.IsEnabled = !_updateBusy;
            }
        }

        autoCheck.Toggled += (_, _) =>
        {
            _updatePrefs = _updatePrefs with { AutomaticallyCheck = autoCheck.IsOn };
            _updatePrefs.Save(_updatePrefsPath);
            Refresh();
        };
        autoInstall.Toggled += (_, _) =>
        {
            _updatePrefs = _updatePrefs with { AutomaticallyInstall = autoInstall.IsOn };
            _updatePrefs.Save(_updatePrefsPath);
        };
        action.Click += (_, _) =>
        {
            if (_pendingUpdate is { } offer)
                RunGuarded("install update", () => StageUpdateAsync(offer));
            else
                RunGuarded("check for updates", () => CheckForUpdatesAsync(userInitiated: true));
        };

        Refresh();
        _refreshUpdateSettings = Refresh;
        panel.Unloaded += (_, _) => { if (_refreshUpdateSettings == Refresh) _refreshUpdateSettings = null; };

        panel.Children.Add(autoCheck);
        panel.Children.Add(autoInstall);
        var row = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 10 };
        row.Children.Add(action);
        row.Children.Add(status);
        status.VerticalAlignment = VerticalAlignment.Center;
        panel.Children.Add(row);
        return panel;
    }
}
