using Microsoft.UI;
using Microsoft.UI.Dispatching;
using Microsoft.UI.Text;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Prezent.CoreInterop;
using System.Runtime.InteropServices;
using WinRT.Interop;

namespace Prezent.App.Screens;

public sealed record PhysicalDisplayInfo(
    uint Id,
    int RendererIndex,
    string DeviceName,
    string FriendlyName,
    Rect2D Bounds,
    int RefreshRateHz,
    bool IsPrimary)
{
    public int Width => (int)Math.Round(Bounds.Width);
    public int Height => (int)Math.Round(Bounds.Height);
    public string ResolutionLabel => $"{Width}×{Height}";
    public string SpecsLabel => RefreshRateHz > 0 ? $"{ResolutionLabel} · {RefreshRateHz}Hz" : ResolutionLabel;
}

public static class WindowsDisplayTopology
{
    private const uint MonitorInfoPrimary = 0x00000001;
    private const int EnumCurrentSettings = -1;
    private const uint DmPosition = 0x00000020;
    private const uint CdsUpdateRegistry = 0x00000001;
    private const uint CdsNoReset = 0x10000000;
    private const int DispChangeSuccessful = 0;

    [StructLayout(LayoutKind.Sequential)]
    private struct RECT
    {
        public int Left;
        public int Top;
        public int Right;
        public int Bottom;
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct MONITORINFOEXW
    {
        public uint cbSize;
        public RECT rcMonitor;
        public RECT rcWork;
        public uint dwFlags;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)]
        public string szDevice;
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct DEVMODEW
    {
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)]
        public string dmDeviceName;
        public ushort dmSpecVersion;
        public ushort dmDriverVersion;
        public ushort dmSize;
        public ushort dmDriverExtra;
        public uint dmFields;
        public int dmPositionX;
        public int dmPositionY;
        public uint dmDisplayOrientation;
        public uint dmDisplayFixedOutput;
        public short dmColor;
        public short dmDuplex;
        public short dmYResolution;
        public short dmTTOption;
        public short dmCollate;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)]
        public string dmFormName;
        public ushort dmLogPixels;
        public uint dmBitsPerPel;
        public uint dmPelsWidth;
        public uint dmPelsHeight;
        public uint dmDisplayFlags;
        public uint dmDisplayFrequency;
        public uint dmICMMethod;
        public uint dmICMIntent;
        public uint dmMediaType;
        public uint dmDitherType;
        public uint dmReserved1;
        public uint dmReserved2;
        public uint dmPanningWidth;
        public uint dmPanningHeight;
    }

    private delegate bool MonitorEnumProc(nint hMonitor, nint hdcMonitor, ref RECT lprcMonitor, nint dwData);

    [DllImport("user32.dll")]
    private static extern bool EnumDisplayMonitors(nint hdc, nint lprcClip, MonitorEnumProc lpfnEnum, nint dwData);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern bool GetMonitorInfoW(nint hMonitor, ref MONITORINFOEXW lpmi);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern bool EnumDisplaySettingsW(string? lpszDeviceName, int iModeNum, ref DEVMODEW lpDevMode);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern int ChangeDisplaySettingsExW(string? lpszDeviceName, ref DEVMODEW lpDevMode, nint hwnd, uint dwflags, nint lParam);

    [DllImport("user32.dll", CharSet = CharSet.Unicode, EntryPoint = "ChangeDisplaySettingsExW")]
    private static extern int ChangeDisplaySettingsExReset(string? lpszDeviceName, nint lpDevMode, nint hwnd, uint dwflags, nint lParam);

    private static uint ParseDisplayNumber(string deviceName)
    {
        uint n = 0;
        foreach (char c in deviceName)
        {
            n = (c >= '0' && c <= '9') ? n * 10 + (uint)(c - '0') : 0;
        }
        return n;
    }

    /// <summary>
    /// Enumerates physical Windows monitors with exact virtual desktop coordinates and refresh rates,
    /// correlated with the D3D11 renderer's <see cref="DisplayDto"/> list (friendly names and renderer indices).
    /// </summary>
    public static List<PhysicalDisplayInfo> EnumerateDisplays(IReadOnlyList<DisplayDto> engineDisplays)
    {
        var raw = new List<(uint DisplayId, string DeviceName, Rect2D Bounds, int Hz, bool IsPrimary)>();

        if (OperatingSystem.IsWindows())
        {
            try
            {
                EnumDisplayMonitors(0, 0, (nint hMon, nint _, ref RECT _, nint _) =>
                {
                    var mi = new MONITORINFOEXW { cbSize = (uint)Marshal.SizeOf<MONITORINFOEXW>() };
                    if (GetMonitorInfoW(hMon, ref mi))
                    {
                        var dev = mi.szDevice ?? string.Empty;
                        uint id = ParseDisplayNumber(dev);
                        bool primary = (mi.dwFlags & MonitorInfoPrimary) != 0;
                        var rect = new Rect2D(
                            mi.rcMonitor.Left,
                            mi.rcMonitor.Top,
                            Math.Max(1, mi.rcMonitor.Right - mi.rcMonitor.Left),
                            Math.Max(1, mi.rcMonitor.Bottom - mi.rcMonitor.Top));

                        int hz = 0;
                        var dm = new DEVMODEW { dmSize = (ushort)Marshal.SizeOf<DEVMODEW>() };
                        if (!string.IsNullOrEmpty(dev) && EnumDisplaySettingsW(dev, EnumCurrentSettings, ref dm))
                        {
                            hz = (int)dm.dmDisplayFrequency;
                        }
                        raw.Add((id, dev, rect, hz, primary));
                    }
                    return true;
                }, 0);
            }
            catch
            {
                raw.Clear();
            }
        }

        // Order identically to engine/windows/d3d11_renderer.cpp: primary first, then display number.
        raw.Sort((a, b) =>
        {
            if (a.IsPrimary != b.IsPrimary) return a.IsPrimary ? -1 : 1;
            int cmp = a.DisplayId.CompareTo(b.DisplayId);
            return cmp != 0 ? cmp : string.CompareOrdinal(a.DeviceName, b.DeviceName);
        });

        var result = new List<PhysicalDisplayInfo>();
        if (raw.Count > 0)
        {
            for (int i = 0; i < raw.Count; ++i)
            {
                var r = raw[i];
                var match = engineDisplays.FirstOrDefault(d => d.DisplayId == r.DisplayId && r.DisplayId != 0)
                    ?? (i < engineDisplays.Count ? engineDisplays[i] : null);
                uint stableId = r.DisplayId != 0 ? r.DisplayId : (match?.DisplayId ?? (uint)(i + 1));
                int rendererIdx = match?.Index ?? i;
                string friendly = !string.IsNullOrWhiteSpace(match?.Name)
                    ? match.Name
                    : (r.IsPrimary ? "Primary Display" : $"Display {i + 1}");

                result.Add(new PhysicalDisplayInfo(
                    stableId,
                    rendererIdx,
                    r.DeviceName,
                    friendly,
                    r.Bounds,
                    r.Hz,
                    r.IsPrimary));
            }
            return result;
        }

        // Fallback if Win32 monitor enumeration was unavailable: arrange engine displays cleanly left-to-right.
        double nextX = 0;
        for (int i = 0; i < engineDisplays.Count; ++i)
        {
            var d = engineDisplays[i];
            var rect = new Rect2D(nextX, 0, Math.Max(640, d.Width), Math.Max(480, d.Height));
            result.Add(new PhysicalDisplayInfo(
                d.DisplayId != 0 ? d.DisplayId : (uint)(i + 1),
                d.Index,
                $"\\\\.\\DISPLAY{i + 1}",
                d.Name,
                rect,
                0,
                d.IsPrimary));
            nextX += rect.Width;
        }
        return result;
    }

    /// <summary>
    /// Applies updated virtual-desktop monitor origins to Windows using <c>ChangeDisplaySettingsExW</c>.
    /// </summary>
    public static (bool Ok, string Message) ApplyArrangement(
        IReadOnlyDictionary<uint, Point2D> originsById,
        IReadOnlyList<PhysicalDisplayInfo> displays)
    {
        if (!OperatingSystem.IsWindows())
            return (false, "Display arrangement is only available on Windows.");

        int changed = 0;
        foreach (var d in displays)
        {
            if (d.IsPrimary || string.IsNullOrWhiteSpace(d.DeviceName)) continue;
            if (!originsById.TryGetValue(d.Id, out var target)) continue;

            int tx = (int)Math.Round(target.X);
            int ty = (int)Math.Round(target.Y);
            if (Math.Abs(tx - d.Bounds.Left) < 1 && Math.Abs(ty - d.Bounds.Top) < 1) continue;

            var dm = new DEVMODEW { dmSize = (ushort)Marshal.SizeOf<DEVMODEW>() };
            if (!EnumDisplaySettingsW(d.DeviceName, EnumCurrentSettings, ref dm))
                return (false, $"Could not read Windows display settings for {d.FriendlyName}.");

            dm.dmFields = DmPosition;
            dm.dmPositionX = tx;
            dm.dmPositionY = ty;

            int rc = ChangeDisplaySettingsExW(d.DeviceName, ref dm, 0, CdsUpdateRegistry | CdsNoReset, 0);
            if (rc != DispChangeSuccessful)
                return (false, $"Windows rejected the new coordinates for {d.FriendlyName} (code {rc}).");
            changed++;
        }

        if (changed == 0) return (true, "Display arrangement unchanged.");

        int applyRc = ChangeDisplaySettingsExReset(null, 0, 0, 0, 0);
        if (applyRc != DispChangeSuccessful)
            return (false, $"Windows could not apply the new display arrangement (code {applyRc}).");

        return (true, "Updated Windows display arrangement.");
    }
}

/// <summary>
/// Shows non-activating, click-through translucent HUD badges centered on every physical monitor for ~2.4 seconds.
/// </summary>
public sealed class ScreenIdentifyOverlayManager
{
    private const int GwlExStyle = -20;
    private const nint WsExTransparent = 0x00000020;
    private const nint WsExToolWindow = 0x00000080;
    private const nint WsExNoActivate = 0x08000000;
    private const int SwShowNoActivate = 4;

    [DllImport("user32.dll", EntryPoint = "GetWindowLongPtrW")]
    private static extern nint GetWindowLongPtr64(nint hWnd, int nIndex);

    [DllImport("user32.dll", EntryPoint = "SetWindowLongPtrW")]
    private static extern nint SetWindowLongPtr64(nint hWnd, int nIndex, nint dwNewLong);

    [DllImport("user32.dll")]
    private static extern bool ShowWindow(nint hWnd, int nCmdShow);

    private readonly List<Window> _windows = new();
    private DispatcherQueueTimer? _dismissTimer;

    public bool IsIdentifying => _windows.Count > 0;

    public void ShowIdentifyOverlays(
        DispatcherQueue dispatcher,
        IReadOnlyList<PhysicalDisplayInfo> displays,
        bool isAudienceLive,
        uint liveDisplayId,
        uint targetDisplayId,
        Action? onStateChanged = null)
    {
        DismissAll(notify: false);
        if (displays.Count == 0) return;

        for (int i = 0; i < displays.Count; ++i)
        {
            var d = displays[i];
            bool isLiveHere = isAudienceLive && liveDisplayId != 0 && d.Id == liveDisplayId;
            bool isTargeted = targetDisplayId != 0 && d.Id == targetDisplayId;

            string role;
            global::Windows.UI.Color accent;
            if (isLiveHere)
            {
                role = "AUDIENCE LIVE";
                accent = ColorHelper.FromArgb(255, 16, 185, 129);
            }
            else if (isTargeted)
            {
                role = "AUDIENCE TARGET";
                accent = ColorHelper.FromArgb(255, 34, 211, 238);
            }
            else if (d.IsPrimary)
            {
                role = "MAIN CONSOLE";
                accent = ColorHelper.FromArgb(255, 99, 102, 241);
            }
            else
            {
                role = "EXTERNAL DISPLAY";
                accent = ColorHelper.FromArgb(255, 245, 158, 11);
            }

            try
            {
                var win = CreateHudWindow(i + 1, d, role, accent);
                _windows.Add(win);
            }
            catch
            {
                // Best-effort overlay: skip if a monitor disconnects mid-creation.
            }
        }

        if (_windows.Count == 0) return;
        onStateChanged?.Invoke();

        _dismissTimer = dispatcher.CreateTimer();
        _dismissTimer.IsRepeating = false;
        _dismissTimer.Interval = TimeSpan.FromMilliseconds(2400);
        _dismissTimer.Tick += (_, _) =>
        {
            DismissAll(notify: false);
            onStateChanged?.Invoke();
        };
        _dismissTimer.Start();
    }

    public void DismissAll(bool notify = false)
    {
        _dismissTimer?.Stop();
        _dismissTimer = null;
        foreach (var w in _windows)
        {
            try { w.Close(); } catch { }
        }
        _windows.Clear();
    }

    private static Window CreateHudWindow(int displayNumber, PhysicalDisplayInfo display, string role, global::Windows.UI.Color accent)
    {
        var accentBrush = new SolidColorBrush(accent);
        var accentBg = new SolidColorBrush(ColorHelper.FromArgb(42, accent.R, accent.G, accent.B));
        var accentBorder = new SolidColorBrush(ColorHelper.FromArgb(185, accent.R, accent.G, accent.B));

        var numBadge = new Border
        {
            Width = 94,
            Height = 108,
            CornerRadius = new CornerRadius(14),
            Background = accentBg,
            BorderBrush = accentBorder,
            BorderThickness = new Thickness(1.5),
            Child = new TextBlock
            {
                Text = displayNumber.ToString(),
                FontSize = 52,
                FontWeight = FontWeights.Bold,
                Foreground = new SolidColorBrush(Colors.White),
                HorizontalAlignment = HorizontalAlignment.Center,
                VerticalAlignment = VerticalAlignment.Center
            }
        };

        var rolePill = new Border
        {
            HorizontalAlignment = HorizontalAlignment.Left,
            CornerRadius = new CornerRadius(99),
            Padding = new Thickness(8, 3, 8, 3),
            Background = accentBg,
            Child = new TextBlock
            {
                Text = role,
                FontSize = 10.5,
                FontWeight = FontWeights.Bold,
                FontFamily = new FontFamily("Consolas"),
                Foreground = accentBrush
            }
        };

        var nameText = new TextBlock
        {
            Text = display.FriendlyName,
            FontSize = 18,
            FontWeight = FontWeights.Bold,
            Foreground = new SolidColorBrush(Colors.White),
            TextWrapping = TextWrapping.Wrap,
            MaxLines = 2
        };

        var specsText = new TextBlock
        {
            Text = display.SpecsLabel,
            FontSize = 13,
            FontFamily = new FontFamily("Consolas"),
            Foreground = new SolidColorBrush(ColorHelper.FromArgb(195, 255, 255, 255))
        };

        var metaStack = new StackPanel
        {
            Spacing = 7,
            VerticalAlignment = VerticalAlignment.Center
        };
        metaStack.Children.Add(rolePill);
        metaStack.Children.Add(nameText);
        metaStack.Children.Add(specsText);

        var row = new Grid { ColumnSpacing = 18 };
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        Grid.SetColumn(numBadge, 0);
        Grid.SetColumn(metaStack, 1);
        row.Children.Add(numBadge);
        row.Children.Add(metaStack);

        var card = new Border
        {
            Background = new SolidColorBrush(ColorHelper.FromArgb(242, 14, 17, 25)),
            BorderBrush = accentBorder,
            BorderThickness = new Thickness(2),
            CornerRadius = new CornerRadius(14),
            Padding = new Thickness(22, 18, 22, 18),
            Child = row
        };

        var win = new Window { Content = card };
        var hwnd = WindowNative.GetWindowHandle(win);
        var appWindow = win.AppWindow;
        appWindow.IsShownInSwitchers = false;

        if (appWindow.Presenter is OverlappedPresenter presenter)
        {
            presenter.IsAlwaysOnTop = true;
            presenter.IsResizable = false;
            presenter.IsMinimizable = false;
            presenter.IsMaximizable = false;
            presenter.SetBorderAndTitleBar(false, false);
        }

        const int hudW = 368;
        const int hudH = 184;
        int x = (int)Math.Round(display.Bounds.MidX - hudW * 0.5);
        int y = (int)Math.Round(display.Bounds.MidY - hudH * 0.5);
        appWindow.MoveAndResize(new global::Windows.Graphics.RectInt32(x, y, hudW, hudH));

        if (OperatingSystem.IsWindows())
        {
            nint ex = GetWindowLongPtr64(hwnd, GwlExStyle);
            SetWindowLongPtr64(hwnd, GwlExStyle, ex | WsExNoActivate | WsExTransparent | WsExToolWindow);
            ShowWindow(hwnd, SwShowNoActivate);
        }
        else
        {
            win.Activate();
        }

        return win;
    }
}
