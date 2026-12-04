using Microsoft.UI;
using Microsoft.UI.Dispatching;
using Microsoft.UI.Input;
using Microsoft.UI.Text;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Shapes;
using Prezent.CoreInterop;
using System.Diagnostics;

namespace Prezent.App.Screens;

public enum OutputGeometryMode
{
    Position = 0,
    EdgeBlend = 1,
    LedCrop = 2
}

/// <summary>
/// Full interactive visual Screen Positioning Studio for Windows (WinUI 3), matching macOS 1:1:
/// 1) Proportional Physical Display Arrangement &amp; Audience Output Routing (drag monitors, magnetic snap, Identify HUD, live routing)
/// 2) Interactive 16:9 Output Geometry Stage (4-Corner Keystone, 4-Edge Cosine-Gamma Blend, LED Wall Crop)
/// </summary>
public sealed class ScreenPositioningStudioControl : StackPanel
{
    private readonly DisplayArrangementStagePanel _arrangementStage;
    private readonly OutputGeometryStagePanel _geometryStage;

    public ScreenPositioningStudioControl(
        EngineViewModel vm,
        DispatcherQueue dispatcher,
        ScreenIdentifyOverlayManager identifyManager,
        Func<AudienceDisplayChoice?> getAudienceChoice,
        Action<AudienceDisplayChoice?> setAudienceChoice,
        Action toggleAudienceOutput,
        Action<string> showNotice,
        nint ownerHwnd = 0)
    {
        Spacing = 14;

        _arrangementStage = new DisplayArrangementStagePanel(
            vm,
            dispatcher,
            identifyManager,
            getAudienceChoice,
            setAudienceChoice,
            toggleAudienceOutput,
            showNotice);

        _geometryStage = new OutputGeometryStagePanel(vm, showNotice, ownerHwnd);

        Children.Add(_arrangementStage);
        Children.Add(_geometryStage);
    }

    /// <summary>Called on MainWindow's periodic status poll so display plug/unplug and live status update automatically.</summary>
    public void RefreshExternalState()
    {
        _arrangementStage.RefreshDisplays(forceRedraw: false);
        _geometryStage.SyncExternalStatus();
    }
}

// MARK: - 1. Theme Brush Helpers

internal static class StudioBrushes
{
    public static Brush Res(string key, global::Windows.UI.Color fallback) =>
        Application.Current.Resources.TryGetValue(key, out var obj) && obj is Brush b
            ? b
            : new SolidColorBrush(fallback);

    public static global::Windows.UI.Color ColorOf(string key, global::Windows.UI.Color fallback) =>
        Application.Current.Resources.TryGetValue(key, out var obj) && obj is SolidColorBrush scb
            ? scb.Color
            : fallback;

    public static Brush Canvas => Res("BoothCanvasBrush", ColorHelper.FromArgb(255, 11, 13, 18));
    public static Brush Panel => Res("BoothPanelBrush", ColorHelper.FromArgb(255, 18, 22, 32));
    public static Brush Elevated => Res("BoothElevatedBrush", ColorHelper.FromArgb(255, 26, 32, 46));
    public static Brush Border => Res("BoothBorderBrush", ColorHelper.FromArgb(255, 37, 44, 61));
    public static Brush TextPrimary => Res("BoothTextPrimaryBrush", ColorHelper.FromArgb(255, 244, 246, 250));
    public static Brush TextSecondary => Res("BoothTextSecondaryBrush", ColorHelper.FromArgb(255, 148, 163, 184));
    public static Brush AccentCyan => Res("PrismCyanBrush", ColorHelper.FromArgb(255, 34, 211, 238));
    public static Brush AccentCoral => Res("PrismCoralBrush", ColorHelper.FromArgb(255, 251, 146, 60));
    public static Brush TallyLive => Res("TallyLiveBrush", ColorHelper.FromArgb(255, 239, 68, 68));
    public static Brush TallyPreview => Res("TallyPreviewBrush", ColorHelper.FromArgb(255, 16, 185, 129));
    public static Brush Amber => Res("ScriptureAmberBrush", ColorHelper.FromArgb(255, 245, 158, 11));

    public static global::Windows.UI.Color AccentCyanColor => ColorOf("PrismCyanBrush", ColorHelper.FromArgb(255, 34, 211, 238));
    public static global::Windows.UI.Color AccentCoralColor => ColorOf("PrismCoralBrush", ColorHelper.FromArgb(255, 251, 146, 60));
    public static global::Windows.UI.Color TallyPreviewColor => ColorOf("TallyPreviewBrush", ColorHelper.FromArgb(255, 16, 185, 129));
    public static global::Windows.UI.Color BorderColor => ColorOf("BoothBorderBrush", ColorHelper.FromArgb(255, 37, 44, 61));
    public static global::Windows.UI.Color PanelColor => ColorOf("BoothPanelBrush", ColorHelper.FromArgb(255, 18, 22, 32));
    public static global::Windows.UI.Color ElevatedColor => ColorOf("BoothElevatedBrush", ColorHelper.FromArgb(255, 26, 32, 46));

    public static bool IsShiftDown() =>
        (InputKeyboardSource.GetKeyStateForCurrentThread(global::Windows.System.VirtualKey.Shift)
         & global::Windows.UI.Core.CoreVirtualKeyStates.Down) != 0;

    public static bool IsAltDown() =>
        (InputKeyboardSource.GetKeyStateForCurrentThread(global::Windows.System.VirtualKey.Menu)
         & global::Windows.UI.Core.CoreVirtualKeyStates.Down) != 0;

    public static void DrawDotMatrix(Canvas target, double width, double height)
    {
        var borderCol = BorderColor;
        var dotBrush = new SolidColorBrush(ColorHelper.FromArgb(110, borderCol.R, borderCol.G, borderCol.B));
        const double step = 20.0;
        for (double y = 10; y < height; y += step)
        {
            for (double x = 10; x < width; x += step)
            {
                var dot = new Ellipse { Width = 1.8, Height = 1.8, Fill = dotBrush, IsHitTestVisible = false };
                Microsoft.UI.Xaml.Controls.Canvas.SetLeft(dot, x - 0.9);
                Microsoft.UI.Xaml.Controls.Canvas.SetTop(dot, y - 0.9);
                target.Children.Add(dot);
            }
        }
    }
}

// MARK: - 2. Physical Display Arrangement & Audience Routing Stage

internal sealed class DisplayArrangementStagePanel : UserControl
{
    private readonly EngineViewModel _vm;
    private readonly DispatcherQueue _dispatcher;
    private readonly ScreenIdentifyOverlayManager _identifyManager;
    private readonly Func<AudienceDisplayChoice?> _getAudienceChoice;
    private readonly Action<AudienceDisplayChoice?> _setAudienceChoice;
    private readonly Action _toggleAudienceOutput;
    private readonly Action<string> _showNotice;

    private readonly TextBlock _countPillText;
    private readonly Button _autoToggleBtn;
    private readonly TextBlock _autoToggleLabel;
    private readonly Button _identifyBtn;
    private readonly TextBlock _identifyLabel;
    private readonly Button _audienceLiveBtn;
    private readonly Ellipse _audienceLiveDot;
    private readonly TextBlock _audienceLiveLabel;

    private readonly Canvas _backdropCanvas;
    private readonly Canvas _guidesCanvas;
    private readonly Canvas _tilesCanvas;
    private readonly Border _dragHudPill;
    private readonly TextBlock _dragHudText;

    private readonly Border _primaryConfirmBar;
    private readonly Border _pendingApplyBar;
    private readonly TextBlock _footerHintText;
    private readonly StackPanel _multiOutputRowsHost;
    private readonly ComboBox _ndiSourceCombo;
    private bool _syncingMultiOutput;

    private List<PhysicalDisplayInfo> _displays = new();
    private readonly Dictionary<uint, Point2D> _draftOrigins = new();
    private readonly Dictionary<uint, FrameworkElement> _tileElements = new();
    private AudienceDisplayChoice? _pendingPrimaryChoice;

    private uint? _draggingDisplayId;
    private uint _pressedDisplayId;
    private bool _pointerMovedBeyondTap;
    private global::Windows.Foundation.Point _pressStagePoint;
    private Point2D _dragStartOrigin;
    private DisplayStageTransform? _frozenDragTransform;
    private DisplayStageTransform _currentTransform;
    private readonly List<DisplaySnapGuide> _activeGuides = new();

    private string _lastSignature = "";

    public DisplayArrangementStagePanel(
        EngineViewModel vm,
        DispatcherQueue dispatcher,
        ScreenIdentifyOverlayManager identifyManager,
        Func<AudienceDisplayChoice?> getAudienceChoice,
        Action<AudienceDisplayChoice?> setAudienceChoice,
        Action toggleAudienceOutput,
        Action<string> showNotice)
    {
        _vm = vm;
        _dispatcher = dispatcher;
        _identifyManager = identifyManager;
        _getAudienceChoice = getAudienceChoice;
        _setAudienceChoice = setAudienceChoice;
        _toggleAudienceOutput = toggleAudienceOutput;
        _showNotice = showNotice;

        // Header
        _countPillText = new TextBlock
        {
            Text = "1 connected",
            FontSize = 10.5,
            FontFamily = new FontFamily("Consolas"),
            Foreground = StudioBrushes.TextSecondary
        };
        var countPill = new Border
        {
            Background = StudioBrushes.Canvas,
            CornerRadius = new CornerRadius(99),
            Padding = new Thickness(7, 2, 7, 2),
            Child = _countPillText
        };

        _autoToggleLabel = new TextBlock { Text = "Auto External", FontSize = 11, FontWeight = FontWeights.SemiBold };
        _autoToggleBtn = new Button
        {
            Content = _autoToggleLabel,
            Padding = new Thickness(9, 4, 9, 4),
            CornerRadius = new CornerRadius(6)
        };
        _autoToggleBtn.Click += (_, _) => OnToggleAutoExternal();

        _identifyLabel = new TextBlock { Text = "Identify", FontSize = 11, FontWeight = FontWeights.SemiBold };
        var identifyContent = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 5 };
        identifyContent.Children.Add(new FontIcon { Glyph = "\uE7F4", FontSize = 11 });
        identifyContent.Children.Add(_identifyLabel);
        _identifyBtn = new Button
        {
            Content = identifyContent,
            Padding = new Thickness(9, 4, 9, 4),
            CornerRadius = new CornerRadius(6)
        };
        ToolTipService.SetToolTip(_identifyBtn, "Flash display numbers and roles on every connected monitor");
        _identifyBtn.Click += (_, _) => OnIdentifyClicked();

        _audienceLiveDot = new Ellipse { Width = 7, Height = 7 };
        _audienceLiveLabel = new TextBlock { Text = "Audience Off", FontSize = 11, FontWeight = FontWeights.SemiBold };
        var liveContent = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6, VerticalAlignment = VerticalAlignment.Center };
        liveContent.Children.Add(_audienceLiveDot);
        liveContent.Children.Add(_audienceLiveLabel);
        _audienceLiveBtn = new Button
        {
            Content = liveContent,
            Padding = new Thickness(9, 4, 9, 4),
            CornerRadius = new CornerRadius(6)
        };
        ToolTipService.SetToolTip(_audienceLiveBtn, "Toggle Live Audience Output (Ctrl+1)");
        _audienceLiveBtn.Click += (_, _) =>
        {
            _toggleAudienceOutput();
            RefreshDisplays(forceRedraw: true);
        };

        var leftHeader = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8, VerticalAlignment = VerticalAlignment.Center };
        leftHeader.Children.Add(new FontIcon { Glyph = "\uE7F4", FontSize = 13, Foreground = StudioBrushes.AccentCyan });
        leftHeader.Children.Add(new TextBlock
        {
            Text = "Display Arrangement & Output Routing",
            FontSize = 13,
            FontWeight = FontWeights.Bold,
            Foreground = StudioBrushes.TextPrimary
        });
        leftHeader.Children.Add(countPill);

        var rightHeader = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6, VerticalAlignment = VerticalAlignment.Center };
        rightHeader.Children.Add(_autoToggleBtn);
        rightHeader.Children.Add(_identifyBtn);
        rightHeader.Children.Add(_audienceLiveBtn);

        var headerGrid = new Grid();
        headerGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        headerGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        Grid.SetColumn(leftHeader, 0);
        Grid.SetColumn(rightHeader, 1);
        headerGrid.Children.Add(leftHeader);
        headerGrid.Children.Add(rightHeader);

        // Spatial Interactive Stage
        _backdropCanvas = new Canvas { IsHitTestVisible = false };
        _guidesCanvas = new Canvas { IsHitTestVisible = false };
        _tilesCanvas = new Canvas { Background = new SolidColorBrush(Colors.Transparent) };

        _dragHudText = new TextBlock
        {
            FontSize = 11,
            FontFamily = new FontFamily("Consolas"),
            FontWeight = FontWeights.SemiBold,
            Foreground = StudioBrushes.AccentCyan
        };
        _dragHudPill = new Border
        {
            Background = StudioBrushes.Panel,
            BorderBrush = StudioBrushes.AccentCyan,
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(99),
            Padding = new Thickness(10, 4, 10, 4),
            HorizontalAlignment = HorizontalAlignment.Center,
            VerticalAlignment = VerticalAlignment.Top,
            Margin = new Thickness(0, 8, 0, 0),
            Visibility = Visibility.Collapsed,
            IsHitTestVisible = false,
            Child = _dragHudText
        };

        var stageGrid = new Grid
        {
            Height = 212,
            Background = StudioBrushes.Canvas
        };
        stageGrid.Children.Add(_backdropCanvas);
        stageGrid.Children.Add(_guidesCanvas);
        stageGrid.Children.Add(_tilesCanvas);
        stageGrid.Children.Add(_dragHudPill);
        stageGrid.SizeChanged += (_, _) => RedrawStage(rebuildBackdrop: true);

        var stageBorder = new Border
        {
            BorderBrush = StudioBrushes.Border,
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(9),
            Child = stageGrid
        };

        // Primary display safety confirmation bar
        var confirmUseBtn = new Button { Content = "Use this display anyway", Padding = new Thickness(10, 4, 10, 4) };
        var confirmCancelBtn = new Button { Content = "Cancel", Padding = new Thickness(10, 4, 10, 4) };
        var confirmRow = new Grid { ColumnSpacing = 8 };
        confirmRow.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        confirmRow.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        confirmRow.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        var confirmMsg = new TextBlock
        {
            Text = "That is your main console display — Audience Output will cover this window (press Ctrl+1 to close).",
            FontSize = 11.5,
            TextWrapping = TextWrapping.Wrap,
            VerticalAlignment = VerticalAlignment.Center
        };
        Grid.SetColumn(confirmMsg, 0);
        Grid.SetColumn(confirmUseBtn, 1);
        Grid.SetColumn(confirmCancelBtn, 2);
        confirmRow.Children.Add(confirmMsg);
        confirmRow.Children.Add(confirmUseBtn);
        confirmRow.Children.Add(confirmCancelBtn);

        _primaryConfirmBar = new Border
        {
            Visibility = Visibility.Collapsed,
            Background = new SolidColorBrush(ColorHelper.FromArgb(26, 245, 158, 11)),
            BorderBrush = new SolidColorBrush(ColorHelper.FromArgb(110, 245, 158, 11)),
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(7),
            Padding = new Thickness(10, 7, 10, 7),
            Child = confirmRow
        };
        confirmUseBtn.Click += (_, _) =>
        {
            if (_pendingPrimaryChoice is not null)
            {
                var choice = _pendingPrimaryChoice;
                _pendingPrimaryChoice = null;
                _primaryConfirmBar.Visibility = Visibility.Collapsed;
                _setAudienceChoice(choice);
                RefreshDisplays(forceRedraw: true);
            }
        };
        confirmCancelBtn.Click += (_, _) =>
        {
            _pendingPrimaryChoice = null;
            _primaryConfirmBar.Visibility = Visibility.Collapsed;
        };

        // Unsaved physical monitor arrangement bar
        var revertBtn = new Button { Content = "Revert", Padding = new Thickness(10, 4, 10, 4) };
        revertBtn.Click += (_, _) =>
        {
            _draftOrigins.Clear();
            UpdatePendingApplyVisibility();
            RedrawStage(rebuildBackdrop: false);
        };
        var applyBtn = new Button
        {
            Content = "Apply Arrangement",
            Padding = new Thickness(11, 4, 11, 4),
            Background = StudioBrushes.AccentCyan,
            Foreground = new SolidColorBrush(ColorHelper.FromArgb(255, 11, 13, 18)),
            FontWeight = FontWeights.SemiBold
        };
        applyBtn.Click += (_, _) => OnApplyArrangementClicked();

        var applyRow = new Grid { ColumnSpacing = 8 };
        applyRow.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        applyRow.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        applyRow.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        var applyMsg = new TextBlock
        {
            Text = "Display arrangement modified — apply to update Windows monitor positions.",
            FontSize = 11.5,
            VerticalAlignment = VerticalAlignment.Center
        };
        Grid.SetColumn(applyMsg, 0);
        Grid.SetColumn(revertBtn, 1);
        Grid.SetColumn(applyBtn, 2);
        applyRow.Children.Add(applyMsg);
        applyRow.Children.Add(revertBtn);
        applyRow.Children.Add(applyBtn);

        _pendingApplyBar = new Border
        {
            Visibility = Visibility.Collapsed,
            Background = new SolidColorBrush(ColorHelper.FromArgb(26, 245, 158, 11)),
            BorderBrush = new SolidColorBrush(ColorHelper.FromArgb(110, 245, 158, 11)),
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(7),
            Padding = new Thickness(10, 7, 10, 7),
            Child = applyRow
        };

        _footerHintText = new TextBlock
        {
            FontSize = 11,
            Foreground = StudioBrushes.TextSecondary,
            TextWrapping = TextWrapping.Wrap
        };

        // Tier 1.3: Simultaneous Multi-Output Routing Matrix (Physical HDMI + Native Stage HDMI + NDI Alpha)
        var enableAllBtn = new Button
        {
            Content = "Enable All Assigned",
            Padding = new Thickness(9, 4, 9, 4),
            FontSize = 11,
            CornerRadius = new CornerRadius(6),
            Background = StudioBrushes.AccentCyan,
            Foreground = new SolidColorBrush(ColorHelper.FromArgb(255, 11, 13, 18)),
            FontWeight = FontWeights.SemiBold
        };
        enableAllBtn.Click += (_, _) =>
        {
            int n = _vm.OpenAllAssignedScreenOutputs();
            if (n > 0) _showNotice($"Enabled {n} physical screen output{(n == 1 ? "" : "s")}");
            RefreshDisplays(forceRedraw: true);
        };

        var closeAllBtn = new Button
        {
            Content = "Close All",
            Padding = new Thickness(9, 4, 9, 4),
            FontSize = 11,
            CornerRadius = new CornerRadius(6)
        };
        closeAllBtn.Click += (_, _) =>
        {
            _vm.CloseAllScreenOutputs();
            _showNotice("Closed all physical screen outputs");
            RefreshDisplays(forceRedraw: true);
        };

        var matrixHeaderLeft = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 7, VerticalAlignment = VerticalAlignment.Center };
        matrixHeaderLeft.Children.Add(new FontIcon { Glyph = "\uE7F8", FontSize = 12, Foreground = StudioBrushes.AccentCyan });
        matrixHeaderLeft.Children.Add(new TextBlock
        {
            Text = "Simultaneous Multi-Output Routing",
            FontSize = 12,
            FontWeight = FontWeights.Bold,
            Foreground = StudioBrushes.TextPrimary
        });

        var matrixHeaderRight = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6 };
        matrixHeaderRight.Children.Add(enableAllBtn);
        matrixHeaderRight.Children.Add(closeAllBtn);

        var matrixHeader = new Grid();
        matrixHeader.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        matrixHeader.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        Grid.SetColumn(matrixHeaderLeft, 0);
        Grid.SetColumn(matrixHeaderRight, 1);
        matrixHeader.Children.Add(matrixHeaderLeft);
        matrixHeader.Children.Add(matrixHeaderRight);

        _multiOutputRowsHost = new StackPanel { Spacing = 6 };

        _ndiSourceCombo = new ComboBox { Width = 240 };
        _ndiSourceCombo.Items.Add("Livestream Lower-Third (Alpha)");
        _ndiSourceCombo.Items.Add("Main Sanctuary (Full Output)");
        _ndiSourceCombo.Items.Add("Native Stage Display");
        _ndiSourceCombo.Items.Add("Lobby Announcements");
        _ndiSourceCombo.SelectionChanged += (_, _) =>
        {
            if (_syncingMultiOutput) return;
            var screenId = _ndiSourceCombo.SelectedIndex switch
            {
                1 => "screen_main",
                2 => "screen_stage",
                3 => "screen_lobby",
                _ => "screen_livestream"
            };
            if (_vm.SetNdiSourceScreen(screenId))
            {
                var defName = EngineViewModel.LogicalOutputDefinitions.FirstOrDefault(x => x.Id == screenId)?.Name ?? screenId;
                _showNotice($"NDI / DeckLink broadcast source set to {defName}");
            }
        };

        var ndiLeft = new StackPanel { Spacing = 1, VerticalAlignment = VerticalAlignment.Center };
        ndiLeft.Children.Add(new TextBlock
        {
            Text = "Simultaneous Broadcast Feed (NDI / DeckLink)",
            FontSize = 11.5,
            FontWeight = FontWeights.SemiBold,
            Foreground = StudioBrushes.TextPrimary
        });
        ndiLeft.Children.Add(new TextBlock
        {
            Text = "Streams transparently alongside all open physical HDMI / DisplayPort outputs",
            FontSize = 10.5,
            Foreground = StudioBrushes.TextSecondary
        });

        var ndiRow = new Grid { ColumnSpacing = 10 };
        ndiRow.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        ndiRow.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        Grid.SetColumn(ndiLeft, 0);
        Grid.SetColumn(_ndiSourceCombo, 1);
        ndiRow.Children.Add(ndiLeft);
        ndiRow.Children.Add(_ndiSourceCombo);

        var ndiCard = new Border
        {
            Background = StudioBrushes.Canvas,
            BorderBrush = StudioBrushes.Border,
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(7),
            Padding = new Thickness(10, 7, 10, 7),
            Child = ndiRow
        };

        var matrixContainer = new StackPanel { Spacing = 8, Margin = new Thickness(0, 4, 0, 0) };
        matrixContainer.Children.Add(new Border { Height = 1, Background = StudioBrushes.Border, Opacity = 0.7 });
        matrixContainer.Children.Add(matrixHeader);
        matrixContainer.Children.Add(_multiOutputRowsHost);
        matrixContainer.Children.Add(ndiCard);

        var root = new StackPanel { Spacing = 10 };
        root.Children.Add(headerGrid);
        root.Children.Add(stageBorder);
        root.Children.Add(_primaryConfirmBar);
        root.Children.Add(_pendingApplyBar);
        root.Children.Add(_footerHintText);
        root.Children.Add(matrixContainer);
        Content = new Border
        {
            Background = StudioBrushes.Elevated,
            BorderBrush = StudioBrushes.Border,
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(10),
            Padding = new Thickness(14),
            Child = root
        };

        RefreshDisplays(forceRedraw: true);
    }

    private uint EffectiveTargetDisplayId()
    {
        var choice = _getAudienceChoice();
        if (choice is not null)
        {
            foreach (var d in _displays)
            {
                if (d.FriendlyName == choice.Name && d.Width == choice.Width && d.Height == choice.Height && (!d.IsPrimary || choice.IsPrimary))
                    return d.Id;
            }
            return 0;
        }
        var ext = _displays.FirstOrDefault(d => !d.IsPrimary);
        return ext?.Id ?? 0;
    }

    private bool HasPendingArrangementChanges()
    {
        foreach (var d in _displays)
        {
            if (d.IsPrimary) continue;
            if (_draftOrigins.TryGetValue(d.Id, out var draft)
                && (Math.Abs(draft.X - d.Bounds.Left) >= 1.5 || Math.Abs(draft.Y - d.Bounds.Top) >= 1.5))
                return true;
        }
        return false;
    }

    private List<DisplayLayoutRect> BuildLayoutRects()
    {
        var list = new List<DisplayLayoutRect>(_displays.Count);
        foreach (var d in _displays)
        {
            var origin = _draftOrigins.TryGetValue(d.Id, out var o) ? o : d.Bounds.Origin;
            list.Add(new DisplayLayoutRect(d.Id, new Rect2D(origin.X, origin.Y, d.Bounds.Width, d.Bounds.Height), d.IsPrimary));
        }
        return list;
    }

    public void RefreshDisplays(bool forceRedraw)
    {
        if (_draggingDisplayId.HasValue) return;

        var engineDisplays = _vm.ListDisplays();
        var enumerated = WindowsDisplayTopology.EnumerateDisplays(engineDisplays);
        var choice = _getAudienceChoice();

        string sig = string.Join("|", enumerated.Select(d => $"{d.Id}:{d.FriendlyName}:{d.Bounds.Left},{d.Bounds.Top},{d.Width}x{d.Height}@{d.RefreshRateHz}:{d.IsPrimary}"))
            + $"#choice={choice?.Name}:{choice?.Width}x{choice?.Height}:{choice?.IsPrimary}"
            + $"#live={_vm.IsAudienceOutputOpen}:{_vm.AudienceOutputDisplayConnected}:{_vm.AudienceOutputDisplayId}"
            + $"#outs={string.Join(",", _vm.ActiveScreenOutputs.Select(o => $"{o.ScreenId}:{o.DisplayId}:{o.IsOpen}:{o.DisplayConnected}"))}"
            + $"#assign={string.Join(",", _vm.ScreenDisplayAssignments.OrderBy(kv => kv.Key).Select(kv => $"{kv.Key}={kv.Value}"))}"
            + $"#ndi={_vm.NdiSourceScreenId}"
            + $"#id={_identifyManager.IsIdentifying}";

        if (!forceRedraw && sig == _lastSignature) return;
        _lastSignature = sig;

        _displays = enumerated;
        var validIds = new HashSet<uint>(_displays.Select(d => d.Id));
        foreach (var stale in _draftOrigins.Keys.Where(k => !validIds.Contains(k)).ToList())
            _draftOrigins.Remove(stale);

        UpdateHeaderControls();
        UpdateMultiOutputMatrix();
        UpdatePendingApplyVisibility();
        RedrawStage(rebuildBackdrop: false);
    }

    private void UpdateMultiOutputMatrix()
    {
        _syncingMultiOutput = true;
        try
        {
            _ndiSourceCombo.SelectedIndex = _vm.NdiSourceScreenId switch
            {
                "screen_main" => 1,
                "screen_stage" => 2,
                "screen_lobby" => 3,
                _ => 0
            };

            _multiOutputRowsHost.Children.Clear();
            foreach (var def in EngineViewModel.LogicalOutputDefinitions)
            {
                var defId = def.Id;
                var activeOut = _vm.ActiveScreenOutputs.FirstOrDefault(o => o.ScreenId == defId && o.IsOpen);
                bool isLive = activeOut is not null && activeOut.DisplayConnected;
                bool isParked = activeOut is not null && !activeOut.DisplayConnected;
                int assignedIdx = _vm.GetScreenDisplayAssignment(defId);

                var glyph = def.Role switch
                {
                    "stage" => "\uE7F4",
                    "livestream" => "\uE701",
                    "lobby" => "\uE789",
                    _ => "\uE7F8"
                };

                var icon = new FontIcon
                {
                    Glyph = glyph,
                    FontSize = 13,
                    Foreground = isLive ? StudioBrushes.TallyPreview : StudioBrushes.AccentCyan,
                    VerticalAlignment = VerticalAlignment.Center
                };

                var labelStack = new StackPanel { Spacing = 1, VerticalAlignment = VerticalAlignment.Center };
                labelStack.Children.Add(new TextBlock
                {
                    Text = def.Name,
                    FontSize = 11.5,
                    FontWeight = FontWeights.SemiBold,
                    Foreground = StudioBrushes.TextPrimary
                });
                labelStack.Children.Add(new TextBlock
                {
                    Text = isLive && !string.IsNullOrEmpty(activeOut!.DisplayName)
                        ? $"Live on {activeOut.DisplayName} ({activeOut.Width}×{activeOut.Height})"
                        : (isParked ? "Display disconnected — parked" : def.Subtitle),
                    FontSize = 10,
                    Foreground = isLive ? StudioBrushes.TallyPreview : (isParked ? StudioBrushes.Amber : StudioBrushes.TextSecondary),
                    TextTrimming = TextTrimming.CharacterEllipsis
                });

                // Display assignment picker: [-1 Auto External, -2 Unassigned, 0..N-1 Connected Displays]
                var combo = new ComboBox { Width = 215, VerticalAlignment = VerticalAlignment.Center };
                var indexValues = new List<int>();
                combo.Items.Add("Auto External");
                indexValues.Add(-1);
                combo.Items.Add("Unassigned (Off)");
                indexValues.Add(-2);
                for (int i = 0; i < _displays.Count; ++i)
                {
                    var d = _displays[i];
                    combo.Items.Add($"{i + 1}: {d.FriendlyName} ({d.Width}×{d.Height}){(d.IsPrimary ? " · Console" : "")}");
                    indexValues.Add(i);
                }

                int selIdx = indexValues.IndexOf(assignedIdx);
                combo.SelectedIndex = selIdx >= 0 ? selIdx : 0;
                combo.SelectionChanged += (_, _) =>
                {
                    if (_syncingMultiOutput) return;
                    int pos = combo.SelectedIndex;
                    if (pos >= 0 && pos < indexValues.Count)
                    {
                        int chosenDisplayIdx = indexValues[pos];
                        _vm.AssignScreenToDisplay(defId, chosenDisplayIdx, reopenIfLive: true);
                        RefreshDisplays(forceRedraw: true);
                    }
                };

                var toggleDot = new Ellipse
                {
                    Width = 6.5,
                    Height = 6.5,
                    Fill = isLive ? StudioBrushes.TallyPreview : (isParked ? StudioBrushes.Amber : StudioBrushes.TextSecondary)
                };
                var toggleContent = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 5, VerticalAlignment = VerticalAlignment.Center };
                toggleContent.Children.Add(toggleDot);
                toggleContent.Children.Add(new TextBlock
                {
                    Text = isLive ? "Live" : (isParked ? "Parked" : "Off"),
                    FontSize = 11,
                    FontWeight = FontWeights.SemiBold
                });

                var toggleBtn = new Button
                {
                    Content = toggleContent,
                    Width = 74,
                    Padding = new Thickness(8, 4, 8, 4),
                    CornerRadius = new CornerRadius(6),
                    BorderBrush = isLive ? StudioBrushes.TallyPreview : StudioBrushes.Border
                };
                toggleBtn.Click += (_, _) =>
                {
                    _vm.ToggleScreenOutput(defId);
                    RefreshDisplays(forceRedraw: true);
                };

                var row = new Grid { ColumnSpacing = 10 };
                row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
                row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
                row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
                row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
                Grid.SetColumn(icon, 0);
                Grid.SetColumn(labelStack, 1);
                Grid.SetColumn(combo, 2);
                Grid.SetColumn(toggleBtn, 3);
                row.Children.Add(icon);
                row.Children.Add(labelStack);
                row.Children.Add(combo);
                row.Children.Add(toggleBtn);

                _multiOutputRowsHost.Children.Add(new Border
                {
                    Background = StudioBrushes.Canvas,
                    BorderBrush = isLive ? StudioBrushes.TallyPreview : StudioBrushes.Border,
                    BorderThickness = new Thickness(1),
                    CornerRadius = new CornerRadius(7),
                    Padding = new Thickness(10, 6, 10, 6),
                    Child = row
                });
            }
        }
        finally
        {
            _syncingMultiOutput = false;
        }
    }

    private void UpdateHeaderControls()
    {
        _countPillText.Text = $"{_displays.Count} connected";

        bool isAuto = _getAudienceChoice() is null;
        _autoToggleLabel.Text = isAuto ? "Auto External" : "Pinned";
        _autoToggleBtn.BorderBrush = isAuto ? StudioBrushes.AccentCyan : StudioBrushes.Border;

        _identifyLabel.Text = _identifyManager.IsIdentifying ? "Identifying…" : "Identify";

        bool liveOpen = _vm.IsAudienceOutputOpen;
        bool liveHealthy = liveOpen && _vm.AudienceOutputDisplayConnected;
        _audienceLiveDot.Fill = liveHealthy
            ? StudioBrushes.TallyPreview
            : (liveOpen ? StudioBrushes.TallyLive : StudioBrushes.TextSecondary);
        _audienceLiveLabel.Text = liveHealthy ? "Audience Live" : (liveOpen ? "Signal Lost" : "Audience Off");
        _audienceLiveBtn.BorderBrush = liveHealthy ? StudioBrushes.TallyPreview : StudioBrushes.Border;

        var choice = _getAudienceChoice();
        bool missingChosen = choice is not null && EffectiveTargetDisplayId() == 0;
        if (missingChosen)
        {
            _footerHintText.Text = $"Saved target display ({choice!.Name}) is not connected — using automatic fallback until reconnected.";
            _footerHintText.Foreground = StudioBrushes.Amber;
        }
        else if (_displays.Count > 1)
        {
            _footerHintText.Text = "Click any display to assign Audience Output · Drag external displays to arrange in Windows (hold Alt to disable snap).";
            _footerHintText.Foreground = StudioBrushes.TextSecondary;
        }
        else
        {
            _footerHintText.Text = "Single display connected. Click a display to route output, or connect a projector for automatic dual-screen routing.";
            _footerHintText.Foreground = StudioBrushes.TextSecondary;
        }
    }

    private void UpdatePendingApplyVisibility()
    {
        bool pending = HasPendingArrangementChanges();
        _pendingApplyBar.Visibility = pending ? Visibility.Visible : Visibility.Collapsed;
        _footerHintText.Visibility = pending ? Visibility.Collapsed : Visibility.Visible;
    }

    private void RedrawStage(bool rebuildBackdrop)
    {
        double stageW = _tilesCanvas.ActualWidth;
        double stageH = _tilesCanvas.ActualHeight;
        if (stageW < 40 || stageH < 40) return;

        if (rebuildBackdrop || _backdropCanvas.Children.Count == 0)
        {
            _backdropCanvas.Children.Clear();
            StudioBrushes.DrawDotMatrix(_backdropCanvas, stageW, stageH);
        }

        var rects = BuildLayoutRects();
        var (fitTransform, ghostWorld) = DisplayArrangementMath.FitTransform(
            rects,
            new Size2D(stageW, stageH),
            padding: 22.0,
            includeGhostExternal: true);

        _currentTransform = _frozenDragTransform ?? fitTransform;

        DrawGuidesAndOrigin(stageW, stageH, _currentTransform);

        _tilesCanvas.Children.Clear();
        _tileElements.Clear();

        if (ghostWorld is Rect2D gw)
        {
            var gc = _currentTransform.ToCanvas(gw);
            var ghostTile = BuildGhostTile(gc.Width, gc.Height);
            Canvas.SetLeft(ghostTile, gc.Left);
            Canvas.SetTop(ghostTile, gc.Top);
            _tilesCanvas.Children.Add(ghostTile);
        }

        uint targetId = EffectiveTargetDisplayId();
        for (int i = 0; i < _displays.Count; ++i)
        {
            var d = _displays[i];
            var origin = _draftOrigins.TryGetValue(d.Id, out var o) ? o : d.Bounds.Origin;
            var worldRect = new Rect2D(origin.X, origin.Y, d.Bounds.Width, d.Bounds.Height);
            var cRect = _currentTransform.ToCanvas(worldRect);
            var tile = BuildDisplayTile(d, i + 1, cRect.Width, cRect.Height, targetId);
            Canvas.SetLeft(tile, cRect.Left);
            Canvas.SetTop(tile, cRect.Top);
            Canvas.SetZIndex(tile, _draggingDisplayId == d.Id ? 20 : 2);
            _tileElements[d.Id] = tile;
            _tilesCanvas.Children.Add(tile);
        }
    }

    private void DrawGuidesAndOrigin(double stageW, double stageH, DisplayStageTransform transform)
    {
        _guidesCanvas.Children.Clear();

        var axisBrush = new SolidColorBrush(ColorHelper.FromArgb(75, StudioBrushes.BorderColor.R, StudioBrushes.BorderColor.G, StudioBrushes.BorderColor.B));
        double ox = transform.ToCanvasX(0);
        double oy = transform.ToCanvasY(0);
        _guidesCanvas.Children.Add(new Line
        {
            X1 = ox, Y1 = 0, X2 = ox, Y2 = stageH,
            Stroke = axisBrush, StrokeThickness = 1,
            StrokeDashArray = new DoubleCollection { 3, 5 }
        });
        _guidesCanvas.Children.Add(new Line
        {
            X1 = 0, Y1 = oy, X2 = stageW, Y2 = oy,
            Stroke = axisBrush, StrokeThickness = 1,
            StrokeDashArray = new DoubleCollection { 3, 5 }
        });

        var cyan = StudioBrushes.AccentCyanColor;
        var guideBrush = new SolidColorBrush(ColorHelper.FromArgb(220, cyan.R, cyan.G, cyan.B));
        foreach (var g in _activeGuides)
        {
            var line = new Line
            {
                Stroke = guideBrush,
                StrokeThickness = 1.4,
                StrokeDashArray = new DoubleCollection { 5, 4 }
            };
            if (g.Axis == SnapAxis.Vertical)
            {
                double x = transform.ToCanvasX(g.Coordinate);
                line.X1 = x; line.Y1 = 0; line.X2 = x; line.Y2 = stageH;
            }
            else
            {
                double y = transform.ToCanvasY(g.Coordinate);
                line.X1 = 0; line.Y1 = y; line.X2 = stageW; line.Y2 = y;
            }
            _guidesCanvas.Children.Add(line);
        }
    }

    private FrameworkElement BuildDisplayTile(PhysicalDisplayInfo d, int displayNum, double width, double height, uint targetId)
    {
        double w = Math.Max(78, width);
        double h = Math.Max(54, height);
        bool compact = w < 136 || h < 86;

        var activeOnTile = _vm.ActiveScreenOutputs
            .Where(o => o.IsOpen && o.DisplayConnected && o.DisplayId == d.Id && d.Id != 0)
            .ToList();
        bool isLiveHere = activeOnTile.Count > 0 || (_vm.IsAudienceOutputOpen && _vm.AudienceOutputDisplayConnected && _vm.AudienceOutputDisplayId == d.Id && d.Id != 0);
        bool isTargeted = d.Id != 0 && d.Id == targetId;
        bool isDragging = _draggingDisplayId == d.Id;

        global::Windows.UI.Color roleColor;
        string roleText;
        if (activeOnTile.Count > 0)
        {
            var primary = activeOnTile[0];
            if (primary.Role == "stage" || primary.ScreenId == "screen_stage")
            {
                roleColor = ColorHelper.FromArgb(255, 245, 158, 11);
                roleText = activeOnTile.Count > 1 ? $"STAGE +{activeOnTile.Count - 1}" : "STAGE HDMI";
            }
            else if (primary.ScreenId == "screen_livestream")
            {
                roleColor = StudioBrushes.AccentCyanColor;
                roleText = "STREAM LIVE";
            }
            else if (primary.ScreenId == "screen_lobby")
            {
                roleColor = ColorHelper.FromArgb(255, 168, 85, 247);
                roleText = "LOBBY LIVE";
            }
            else
            {
                roleColor = StudioBrushes.TallyPreviewColor;
                roleText = activeOnTile.Count > 1 ? $"SANCTUARY +{activeOnTile.Count - 1}" : "SANCTUARY LIVE";
            }
        }
        else if (isLiveHere)
        {
            roleColor = StudioBrushes.TallyPreviewColor;
            roleText = "LIVE";
        }
        else if (isTargeted)
        {
            roleColor = StudioBrushes.AccentCyanColor;
            roleText = _getAudienceChoice() is null ? "AUTO TARGET" : "TARGET";
        }
        else if (d.IsPrimary)
        {
            roleColor = ColorHelper.FromArgb(255, 99, 102, 241);
            roleText = "CONSOLE";
        }
        else
        {
            roleColor = ColorHelper.FromArgb(255, 148, 163, 184);
            roleText = "EXTERNAL";
        }

        var roleBrush = new SolidColorBrush(roleColor);
        var borderBrush = (isLiveHere || isTargeted || isDragging)
            ? roleBrush
            : StudioBrushes.Border;

        var screenCard = new Grid
        {
            Width = w,
            Height = h
        };
        screenCard.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        screenCard.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });

        // Primary taskbar strip indicator at top for console orientation
        if (d.IsPrimary)
        {
            var topStrip = new Border
            {
                Height = 4,
                Background = new SolidColorBrush(ColorHelper.FromArgb(60, 148, 163, 184))
            };
            Grid.SetRow(topStrip, 0);
            screenCard.Children.Add(topStrip);
        }

        var numBadge = new Border
        {
            Width = compact ? 18 : 22,
            Height = compact ? 18 : 22,
            CornerRadius = new CornerRadius(5),
            Background = (isLiveHere || isTargeted) ? roleBrush : StudioBrushes.Canvas,
            Child = new TextBlock
            {
                Text = displayNum.ToString(),
                FontSize = compact ? 10.5 : 12,
                FontWeight = FontWeights.Bold,
                Foreground = (isLiveHere || isTargeted)
                    ? new SolidColorBrush(ColorHelper.FromArgb(255, 11, 13, 18))
                    : StudioBrushes.TextPrimary,
                HorizontalAlignment = HorizontalAlignment.Center,
                VerticalAlignment = VerticalAlignment.Center
            }
        };

        var rolePill = new Border
        {
            CornerRadius = new CornerRadius(99),
            Padding = new Thickness(5, 2, 5, 2),
            Background = new SolidColorBrush(ColorHelper.FromArgb(38, roleColor.R, roleColor.G, roleColor.B)),
            Child = new TextBlock
            {
                Text = roleText,
                FontSize = 8.5,
                FontWeight = FontWeights.Bold,
                FontFamily = new FontFamily("Consolas"),
                Foreground = roleBrush
            }
        };

        var topRow = new Grid();
        topRow.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        topRow.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        topRow.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        Grid.SetColumn(numBadge, 0);
        Grid.SetColumn(rolePill, 2);
        topRow.Children.Add(numBadge);
        topRow.Children.Add(rolePill);

        var nameText = new TextBlock
        {
            Text = d.FriendlyName,
            FontSize = compact ? 10 : 11.5,
            FontWeight = FontWeights.SemiBold,
            Foreground = StudioBrushes.TextPrimary,
            TextTrimming = TextTrimming.CharacterEllipsis,
            HorizontalAlignment = HorizontalAlignment.Center
        };

        var specsText = new TextBlock
        {
            Text = d.SpecsLabel,
            FontSize = compact ? 9 : 10,
            FontFamily = new FontFamily("Consolas"),
            Foreground = StudioBrushes.TextSecondary,
            HorizontalAlignment = HorizontalAlignment.Center
        };

        var inner = new Grid { Padding = new Thickness(compact ? 7 : 10, compact ? 5 : 7, compact ? 7 : 10, compact ? 5 : 7) };
        inner.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        inner.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });
        inner.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        inner.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        inner.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });
        Grid.SetRow(topRow, 0);
        Grid.SetRow(nameText, 2);
        Grid.SetRow(specsText, 3);
        inner.Children.Add(topRow);
        inner.Children.Add(nameText);
        inner.Children.Add(specsText);
        Grid.SetRow(inner, 1);
        screenCard.Children.Add(inner);

        var bgBrush = new LinearGradientBrush
        {
            StartPoint = new global::Windows.Foundation.Point(0, 0),
            EndPoint = new global::Windows.Foundation.Point(1, 1)
        };
        bgBrush.GradientStops.Add(new GradientStop { Color = StudioBrushes.PanelColor, Offset = 0.0 });
        bgBrush.GradientStops.Add(new GradientStop
        {
            Color = (isLiveHere || isTargeted)
                ? ColorHelper.FromArgb(255,
                    (byte)Math.Min(255, StudioBrushes.ElevatedColor.R + roleColor.R / 10),
                    (byte)Math.Min(255, StudioBrushes.ElevatedColor.G + roleColor.G / 10),
                    (byte)Math.Min(255, StudioBrushes.ElevatedColor.B + roleColor.B / 10))
                : StudioBrushes.ElevatedColor,
            Offset = 1.0
        });

        var bezel = new Border
        {
            Width = w,
            Height = h,
            CornerRadius = new CornerRadius(8),
            Background = bgBrush,
            BorderBrush = borderBrush,
            BorderThickness = new Thickness((isLiveHere || isTargeted || isDragging) ? 2 : 1),
            Child = screenCard
        };

        // Subtle monitor pedestal foot
        var standStem = new Border
        {
            Width = Math.Clamp(w * 0.16, 12, 26),
            Height = 4,
            CornerRadius = new CornerRadius(1.5),
            Background = StudioBrushes.Border,
            HorizontalAlignment = HorizontalAlignment.Center
        };
        var standBase = new Border
        {
            Width = Math.Clamp(w * 0.30, 22, 44),
            Height = 2.5,
            CornerRadius = new CornerRadius(2),
            Background = StudioBrushes.Border,
            Opacity = 0.7,
            HorizontalAlignment = HorizontalAlignment.Center
        };

        var wrapper = new StackPanel { Spacing = 0 };
        wrapper.Children.Add(bezel);
        wrapper.Children.Add(standStem);
        wrapper.Children.Add(standBase);

        ToolTipService.SetToolTip(wrapper, d.IsPrimary
            ? $"{d.FriendlyName} (Main Console) — Click to target Audience Output"
            : $"{d.FriendlyName} — Click to route Audience Output · Drag to reposition physical display");

        AttachDisplayPointerHandlers(wrapper, d);
        return wrapper;
    }

    private FrameworkElement BuildGhostTile(double width, double height)
    {
        double w = Math.Max(120, width);
        double h = Math.Max(76, height);

        var rect = new Rectangle
        {
            Width = w,
            Height = h,
            RadiusX = 8,
            RadiusY = 8,
            Fill = new SolidColorBrush(ColorHelper.FromArgb(90, StudioBrushes.PanelColor.R, StudioBrushes.PanelColor.G, StudioBrushes.PanelColor.B)),
            Stroke = StudioBrushes.Border,
            StrokeThickness = 1.4,
            StrokeDashArray = new DoubleCollection { 6, 4 }
        };

        var content = new StackPanel
        {
            Spacing = 5,
            HorizontalAlignment = HorizontalAlignment.Center,
            VerticalAlignment = VerticalAlignment.Center
        };
        content.Children.Add(new FontIcon { Glyph = "\uE7F4", FontSize = 18, Foreground = StudioBrushes.AccentCyan, Opacity = 0.8 });
        content.Children.Add(new TextBlock
        {
            Text = "External Display / Projector",
            FontSize = 11,
            FontWeight = FontWeights.SemiBold,
            Foreground = StudioBrushes.TextSecondary,
            HorizontalAlignment = HorizontalAlignment.Center
        });
        content.Children.Add(new TextBlock
        {
            Text = "Connect HDMI, DisplayPort, or Miracast",
            FontSize = 9.5,
            Foreground = StudioBrushes.TextSecondary,
            Opacity = 0.75,
            HorizontalAlignment = HorizontalAlignment.Center
        });

        var host = new Grid { Width = w, Height = h };
        host.Children.Add(rect);
        host.Children.Add(content);
        host.Tapped += (_, _) => RefreshDisplays(forceRedraw: true);
        ToolTipService.SetToolTip(host, "Connect a second monitor or projector and it will appear here automatically. Click to refresh.");
        return host;
    }

    private void AttachDisplayPointerHandlers(FrameworkElement tile, PhysicalDisplayInfo display)
    {
        tile.PointerPressed += (sender, e) =>
        {
            if (sender is not UIElement el) return;
            el.CapturePointer(e.Pointer);
            _pressedDisplayId = display.Id;
            _pointerMovedBeyondTap = false;
            _pressStagePoint = e.GetCurrentPoint(_tilesCanvas).Position;
            _dragStartOrigin = _draftOrigins.TryGetValue(display.Id, out var existing) ? existing : display.Bounds.Origin;
            e.Handled = true;
        };

        tile.PointerMoved += (_, e) =>
        {
            if (_pressedDisplayId != display.Id) return;
            var curr = e.GetCurrentPoint(_tilesCanvas).Position;
            double dx = curr.X - _pressStagePoint.X;
            double dy = curr.Y - _pressStagePoint.Y;

            if (!_pointerMovedBeyondTap && double.Hypot(dx, dy) < 4.5) return;
            _pointerMovedBeyondTap = true;

            if (display.IsPrimary || _displays.Count <= 1) return;

            if (_draggingDisplayId != display.Id)
            {
                _draggingDisplayId = display.Id;
                _frozenDragTransform = _currentTransform;
                Canvas.SetZIndex(tile, 20);
            }

            var activeTransform = _frozenDragTransform ?? _currentTransform;
            var worldDelta = activeTransform.WorldDelta(new Size2D(dx, dy));
            var proposed = new Point2D(_dragStartOrigin.X + worldDelta.Width, _dragStartOrigin.Y + worldDelta.Height);
            var allRects = BuildLayoutRects();

            Point2D finalOrigin;
            _activeGuides.Clear();
            if (StudioBrushes.IsAltDown())
            {
                finalOrigin = new Point2D(Math.Round(proposed.X), Math.Round(proposed.Y));
            }
            else
            {
                var snapped = DisplayArrangementMath.SnapDisplayOrigin(display.Id, proposed, allRects);
                finalOrigin = snapped.Origin;
                _activeGuides.AddRange(snapped.Guides);
            }

            _draftOrigins[display.Id] = finalOrigin;

            // Smooth in-place transform update (zero tree rebuild during drag!)
            var movedCanvas = activeTransform.ToCanvas(new Rect2D(finalOrigin.X, finalOrigin.Y, display.Bounds.Width, display.Bounds.Height));
            Canvas.SetLeft(tile, movedCanvas.Left);
            Canvas.SetTop(tile, movedCanvas.Top);
            DrawGuidesAndOrigin(_tilesCanvas.ActualWidth, _tilesCanvas.ActualHeight, activeTransform);

            int xi = (int)Math.Round(finalOrigin.X);
            int yi = (int)Math.Round(finalOrigin.Y);
            _dragHudText.Text = $"{display.FriendlyName}   X {(xi >= 0 ? "+" : "")}{xi}  Y {(yi >= 0 ? "+" : "")}{yi} px";
            _dragHudPill.Visibility = Visibility.Visible;
            e.Handled = true;
        };

        void FinishPointer(object sender, PointerRoutedEventArgs e)
        {
            if (sender is UIElement el) el.ReleasePointerCapture(e.Pointer);
            if (_pressedDisplayId != display.Id) return;
            _pressedDisplayId = 0;

            bool wasDrag = _draggingDisplayId == display.Id;
            if (wasDrag)
            {
                if (_draftOrigins.TryGetValue(display.Id, out var currentOrigin))
                {
                    var resolved = DisplayArrangementMath.ResolveContactOrigin(display.Id, currentOrigin, BuildLayoutRects());
                    _draftOrigins[display.Id] = resolved;
                }
                _draggingDisplayId = null;
                _frozenDragTransform = null;
                _activeGuides.Clear();
                _dragHudPill.Visibility = Visibility.Collapsed;
                UpdatePendingApplyVisibility();
                RedrawStage(rebuildBackdrop: false);
            }
            else if (!_pointerMovedBeyondTap)
            {
                OnDisplayTileClicked(display);
            }
            e.Handled = true;
        }

        tile.PointerReleased += FinishPointer;
        tile.PointerCanceled += FinishPointer;
    }

    private void OnDisplayTileClicked(PhysicalDisplayInfo display)
    {
        var choice = new AudienceDisplayChoice(display.FriendlyName, display.Width, display.Height, display.IsPrimary);
        if (display.IsPrimary)
        {
            var current = _getAudienceChoice();
            if (current == choice) return;
            _pendingPrimaryChoice = choice;
            _primaryConfirmBar.Visibility = Visibility.Visible;
            return;
        }

        _pendingPrimaryChoice = null;
        _primaryConfirmBar.Visibility = Visibility.Collapsed;
        _setAudienceChoice(choice);
        RefreshDisplays(forceRedraw: true);
    }

    private void OnToggleAutoExternal()
    {
        _pendingPrimaryChoice = null;
        _primaryConfirmBar.Visibility = Visibility.Collapsed;
        if (_getAudienceChoice() is null)
        {
            var ext = _displays.FirstOrDefault(d => !d.IsPrimary);
            if (ext is not null)
            {
                _setAudienceChoice(new AudienceDisplayChoice(ext.FriendlyName, ext.Width, ext.Height, ext.IsPrimary));
            }
            else if (_displays.Count > 0)
            {
                OnDisplayTileClicked(_displays[0]);
                return;
            }
        }
        else
        {
            _setAudienceChoice(null);
        }
        RefreshDisplays(forceRedraw: true);
    }

    private void OnIdentifyClicked()
    {
        _identifyManager.ShowIdentifyOverlays(
            _dispatcher,
            _displays,
            _vm.IsAudienceOutputOpen && _vm.AudienceOutputDisplayConnected,
            _vm.AudienceOutputDisplayId,
            EffectiveTargetDisplayId(),
            onStateChanged: () => UpdateHeaderControls());
    }

    private void OnApplyArrangementClicked()
    {
        var (ok, message) = WindowsDisplayTopology.ApplyArrangement(_draftOrigins, _displays);
        if (ok)
        {
            _draftOrigins.Clear();
            RefreshDisplays(forceRedraw: true);
        }
        if (!string.IsNullOrWhiteSpace(message)) _showNotice(message);
    }
}

// MARK: - 3. Interactive 16:9 Output Geometry, Keystone, Edge Blend & LED Crop Stage

internal sealed class OutputGeometryStagePanel : UserControl
{
    private readonly EngineViewModel _vm;
    private readonly Action<string>? _showNotice;
    private readonly nint _ownerHwnd;

    private OutputGeometryMode _mode = OutputGeometryMode.Position;
    private string _selectedScreenId = "screen_main";
    private ScreenWarpModel _warp = ScreenWarpModel.Identity;
    private bool _showMesh = true;
    private long _lastGpuCommitTimestamp;
    private bool _syncingControls;
    private bool _testPatternAllScreens;

    // Header & screen picker
    private readonly Button[] _modeButtons = new Button[3];
    private readonly Ellipse[] _modeDots = new Ellipse[3];
    private readonly Button _resetBtn;
    private readonly StackPanel _screenPickerRow;

    // Projector Alignment & Calibration Test Pattern Bar
    private readonly Border _calibrationCard;
    private readonly FontIcon _calibrationIcon;
    private readonly Button _scopeThisBtn;
    private readonly Button _scopeAllBtn;
    private readonly Button _clearPatternBtn;
    private readonly Dictionary<PrezentTestPattern, Button> _patternButtons = new();
    private readonly Button _stageLivePatternPill;
    private readonly TextBlock _stageLivePatternText;

    // A/V sync test live panel (visible only while the test runs)
    private const string AvSyncCaution = "Plays a 1 kHz beep through the main audio output once per second.";
    private readonly Border _avSyncPanel;
    private readonly Slider _avSyncDelaySlider;
    private readonly NumberBox _avSyncDelayBox;
    private readonly TextBlock _avSyncLatencyText;

    // Delays of the selected screen's picture and of the stream (NDI) audio (always visible)
    private readonly NumberBox _pictureDelayBox;
    private readonly TextBlock _pictureDelayAppliedText;
    private readonly NumberBox _streamDelayBox;

    // Automatic A/V measurement (camera + microphone at an audience seat), inside the A/V sync panel
    private const string MeasureHint =
        "Place a phone or webcam at an audience seat, pointed at this screen so it fills most of the picture; use its microphone.";
    private readonly ComboBox _cameraCombo;
    private readonly ComboBox _micCombo;
    private readonly Button _measureBtn;
    private readonly Button _cancelMeasureBtn;
    private readonly Button _applyMeasureBtn;
    private readonly ProgressBar _measureProgress;
    private readonly TextBlock _measureStatusText;
    private List<CaptureDeviceDto> _cameras = [];
    private List<CaptureDeviceDto> _mics = [];
    private bool _devicesLoaded;
    private string? _measureScreenId;
    private PrezentAvSyncMeasurement? _measureResult;

    // Interactive 16:9 optical canvas
    private readonly Grid _stageHost;
    private readonly Canvas _backdropCanvas;
    private readonly Canvas _contentCanvas;
    private readonly Canvas _guidesCanvas;
    private readonly Border _dragHudPill;
    private readonly TextBlock _dragHudText;
    private readonly Button _meshToggleBtn;

    // Bottom precision controls host (swaps per mode)
    private readonly StackPanel _bottomStrip;
    private readonly StackPanel _positionControls;
    private readonly StackPanel _blendControls;
    private readonly StackPanel _cropControls;

    // Position mode bottom controls
    private readonly List<(GeometryPreset Preset, Button Btn)> _geomPresetBtns = new();
    private readonly Slider _scaleSlider;
    private readonly TextBlock _scaleReadout;
    private readonly Dictionary<WarpCorner, TextBlock> _cornerReadouts = new();

    // Blend mode bottom controls
    private readonly Dictionary<WarpEdge, TextBlock> _blendReadouts = new();
    private readonly Slider _gammaSlider;
    private readonly TextBlock _gammaReadout;
    private readonly Slider _blackLiftSlider;
    private readonly TextBlock _blackLiftReadout;
    private readonly ToggleSwitch _cinemaMaskToggle;

    // LED Crop mode bottom controls
    private readonly List<(LedCropPreset Preset, Button Btn)> _cropPresetBtns = new();
    private readonly TextBlock _cropPixelReadout;

    // Active drag state
    private ScreenWarpModel? _dragStartWarp;
    private global::Windows.Foundation.Point _dragStartCanvasPoint;
    private readonly List<CanvasSnapGuide> _activeGuides = new();

    // Persistent lightweight visuals inside _contentCanvas (updated in-place during drag for 120fps smoothness)
    private Rect2D _frameRect;
    private Polygon? _warpPolygon;
    private readonly List<Line> _meshLines = new();
    private Border? _quadLabelHost;
    private TextBlock? _quadHeadlineText;
    private readonly Dictionary<WarpCorner, Grid> _cornerHandles = new();
    private readonly Dictionary<WarpEdge, Border> _edgeHandles = new();

    // Edge blend visuals
    private Rectangle? _blendLeftGrad;
    private Rectangle? _blendRightGrad;
    private Rectangle? _blendTopGrad;
    private Rectangle? _blendBottomGrad;
    private readonly Dictionary<WarpEdge, (Grid Handle, TextBlock Label)> _blendHandles = new();

    // LED crop visuals
    private Rectangle? _cropTopScrim;
    private Rectangle? _cropBottomScrim;
    private Rectangle? _cropLeftScrim;
    private Rectangle? _cropRightScrim;
    private Rectangle? _cropOutline;
    private Rectangle? _cropInteriorHit;
    private readonly List<Line> _cropGridLines = new();
    private Border? _cropSizeBadge;
    private TextBlock? _cropSizeText;
    private readonly Dictionary<WarpCorner, Ellipse> _cropCornerHandles = new();
    private readonly Dictionary<WarpEdge, Border> _cropEdgeHandles = new();

    public OutputGeometryStagePanel(EngineViewModel vm, Action<string>? showNotice = null, nint ownerHwnd = 0)
    {
        _vm = vm;
        _showNotice = showNotice;
        _ownerHwnd = ownerHwnd;

        // Mode segmented bar
        var modeSegmentPanel = new StackPanel
        {
            Orientation = Orientation.Horizontal,
            Spacing = 2
        };
        (OutputGeometryMode Mode, string Label)[] modes =
        [
            (OutputGeometryMode.Position, "Position & Keystone"),
            (OutputGeometryMode.EdgeBlend, "Edge Blend"),
            (OutputGeometryMode.LedCrop, "LED Crop")
        ];
        for (int i = 0; i < modes.Length; ++i)
        {
            var m = modes[i].Mode;
            var dot = new Ellipse
            {
                Width = 5,
                Height = 5,
                Fill = StudioBrushes.AccentCyan,
                Visibility = Visibility.Collapsed
            };
            var lbl = new TextBlock { Text = modes[i].Label, FontSize = 11, FontWeight = FontWeights.SemiBold };
            var content = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 5, VerticalAlignment = VerticalAlignment.Center };
            content.Children.Add(lbl);
            content.Children.Add(dot);

            var btn = new Button
            {
                Content = content,
                Padding = new Thickness(9, 4, 9, 4),
                CornerRadius = new CornerRadius(6),
                BorderThickness = new Thickness(0)
            };
            btn.Click += (_, _) => SwitchMode(m);
            _modeButtons[i] = btn;
            _modeDots[i] = dot;
            modeSegmentPanel.Children.Add(btn);
        }

        var modeSegmentHost = new Border
        {
            Background = StudioBrushes.Canvas,
            BorderBrush = StudioBrushes.Border,
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(7),
            Padding = new Thickness(2),
            Child = modeSegmentPanel
        };

        _resetBtn = new Button
        {
            Content = "Reset",
            Padding = new Thickness(9, 4, 9, 4),
            CornerRadius = new CornerRadius(6),
            FontSize = 11
        };
        ToolTipService.SetToolTip(_resetBtn, "Reset active mode (Hold Shift + click to reset geometry, edge blend & LED crop)");
        _resetBtn.Click += (_, _) => OnResetClicked();

        var titleLeft = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8, VerticalAlignment = VerticalAlignment.Center };
        titleLeft.Children.Add(new FontIcon { Glyph = "\uE740", FontSize = 13, Foreground = StudioBrushes.AccentCyan });
        titleLeft.Children.Add(new TextBlock
        {
            Text = "Output Geometry & Projection",
            FontSize = 13,
            FontWeight = FontWeights.Bold,
            Foreground = StudioBrushes.TextPrimary
        });

        var titleRight = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6, VerticalAlignment = VerticalAlignment.Center };
        titleRight.Children.Add(modeSegmentHost);
        titleRight.Children.Add(_resetBtn);

        var headerGrid = new Grid();
        headerGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        headerGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        Grid.SetColumn(titleLeft, 0);
        Grid.SetColumn(titleRight, 1);
        headerGrid.Children.Add(titleLeft);
        headerGrid.Children.Add(titleRight);

        // Logical screen selector pills
        _screenPickerRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6 };
        RebuildScreenPicker();

        // Projector Alignment & Calibration Test Pattern Utility Bar
        _calibrationIcon = new FontIcon { Glyph = "\uE81D", FontSize = 11.5, Foreground = StudioBrushes.AccentCyan };
        _scopeThisBtn = new Button
        {
            Content = "This Screen",
            FontSize = 10.5,
            Padding = new Thickness(7, 3, 7, 3),
            CornerRadius = new CornerRadius(5),
            BorderThickness = new Thickness(0)
        };
        _scopeAllBtn = new Button
        {
            Content = "All Screens",
            FontSize = 10.5,
            Padding = new Thickness(7, 3, 7, 3),
            CornerRadius = new CornerRadius(5),
            BorderThickness = new Thickness(0)
        };
        _scopeThisBtn.Click += (_, _) => { _testPatternAllScreens = false; UpdateTestPatternVisuals(); };
        _scopeAllBtn.Click += (_, _) => { _testPatternAllScreens = true; UpdateTestPatternVisuals(); };

        var scopeSegment = new Border
        {
            Background = StudioBrushes.Canvas,
            BorderBrush = StudioBrushes.Border,
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(6),
            Padding = new Thickness(2),
            Child = new StackPanel
            {
                Orientation = Orientation.Horizontal,
                Spacing = 2,
                Children = { _scopeThisBtn, _scopeAllBtn }
            }
        };

        var exportFlyout = new MenuFlyout();
        var export1080 = new MenuFlyoutItem { Text = "Export PNG — 1920×1080 (Full HD)" };
        export1080.Click += (_, _) => _ = ExportCalibrationPngAsync(1920, 1080);
        var export4k = new MenuFlyoutItem { Text = "Export PNG — 3840×2160 (4K UHD)" };
        export4k.Click += (_, _) => _ = ExportCalibrationPngAsync(3840, 2160);
        var export720 = new MenuFlyoutItem { Text = "Export PNG — 1280×720 (HD)" };
        export720.Click += (_, _) => _ = ExportCalibrationPngAsync(1280, 720);
        exportFlyout.Items.Add(export1080);
        exportFlyout.Items.Add(export4k);
        exportFlyout.Items.Add(export720);

        var exportBtn = new DropDownButton
        {
            Content = "Export PNG",
            FontSize = 10.5,
            Padding = new Thickness(8, 3, 8, 3),
            CornerRadius = new CornerRadius(6),
            Flyout = exportFlyout
        };
        ToolTipService.SetToolTip(exportBtn, "Export the active calibration test pattern as a lossless 1080p or 4K PNG");

        _clearPatternBtn = new Button
        {
            Content = "Clear Pattern",
            FontSize = 10.5,
            FontWeight = FontWeights.SemiBold,
            Padding = new Thickness(8, 3, 8, 3),
            CornerRadius = new CornerRadius(6),
            Background = new SolidColorBrush(ColorHelper.FromArgb(255, 199, 86, 20)),
            Foreground = new SolidColorBrush(Colors.White),
            BorderThickness = new Thickness(0),
            Visibility = Visibility.Collapsed
        };
        ToolTipService.SetToolTip(_clearPatternBtn, "Immediately turn off all active calibration test patterns across every screen");
        _clearPatternBtn.Click += (_, _) =>
        {
            _vm.ClearAllTestPatterns();
            UpdateTestPatternVisuals();
        };

        var calLeft = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8, VerticalAlignment = VerticalAlignment.Center };
        calLeft.Children.Add(_calibrationIcon);
        calLeft.Children.Add(new TextBlock
        {
            Text = "Projector Calibration",
            FontSize = 11.5,
            FontWeight = FontWeights.Bold,
            Foreground = StudioBrushes.TextPrimary,
            VerticalAlignment = VerticalAlignment.Center
        });
        calLeft.Children.Add(scopeSegment);

        var calRight = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6, VerticalAlignment = VerticalAlignment.Center };
        calRight.Children.Add(exportBtn);
        calRight.Children.Add(_clearPatternBtn);

        var calHeader = new Grid();
        calHeader.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        calHeader.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        Grid.SetColumn(calLeft, 0);
        Grid.SetColumn(calRight, 1);
        calHeader.Children.Add(calLeft);
        calHeader.Children.Add(calRight);

        var patternStrip = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 5 };
        foreach (var item in TestPatternDefinitions)
        {
            var pat = item.Pattern;
            var btn = new Button
            {
                Content = item.ShortLabel,
                FontSize = 10.5,
                Padding = new Thickness(8, 4, 8, 4),
                CornerRadius = new CornerRadius(6),
                BorderThickness = new Thickness(1)
            };
            ToolTipService.SetToolTip(btn, item.Tooltip);
            btn.Click += (_, _) => OnPatternButtonClicked(pat);
            _patternButtons[pat] = btn;
            patternStrip.Children.Add(btn);
        }

        var patternScroller = new ScrollViewer
        {
            HorizontalScrollBarVisibility = ScrollBarVisibility.Auto,
            VerticalScrollBarVisibility = ScrollBarVisibility.Disabled,
            Content = patternStrip
        };

        _avSyncDelaySlider = new Slider
        {
            Minimum = 0,
            Maximum = 500,
            StepFrequency = 1,
            Value = _vm.AudioOutputDelayMs,
            Width = 220,
            VerticalAlignment = VerticalAlignment.Center
        };
        _avSyncDelayBox = new NumberBox
        {
            Minimum = 0,
            Maximum = 500,
            Value = _vm.AudioOutputDelayMs,
            Width = 120,
            SpinButtonPlacementMode = NumberBoxSpinButtonPlacementMode.Inline,
            VerticalAlignment = VerticalAlignment.Center
        };
        _avSyncDelaySlider.ValueChanged += (_, args) =>
        {
            if (_syncingControls) return;
            SetAvSyncDelay(args.NewValue);
        };
        _avSyncDelayBox.ValueChanged += (_, args) =>
        {
            if (_syncingControls || double.IsNaN(args.NewValue)) return;
            SetAvSyncDelay(args.NewValue);
        };
        _avSyncLatencyText = new TextBlock
        {
            Text = "Measured device latency: —",
            FontSize = 11,
            FontFamily = new FontFamily("Consolas"),
            Foreground = StudioBrushes.TextSecondary,
            VerticalAlignment = VerticalAlignment.Center
        };
        var avSyncDelayRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        avSyncDelayRow.Children.Add(new TextBlock
        {
            Text = "Audio delay (ms)",
            FontSize = 11,
            FontWeight = FontWeights.SemiBold,
            Foreground = StudioBrushes.TextPrimary,
            VerticalAlignment = VerticalAlignment.Center
        });
        avSyncDelayRow.Children.Add(_avSyncDelaySlider);
        avSyncDelayRow.Children.Add(_avSyncDelayBox);
        avSyncDelayRow.Children.Add(_avSyncLatencyText);
        var avSyncStack = new StackPanel { Spacing = 5 };
        avSyncStack.Children.Add(avSyncDelayRow);
        avSyncStack.Children.Add(new TextBlock
        {
            Text = "Adjust the delay until the beep lands on the white flash (needle at 0 ms). Needle left of 0 when you hear the beep = audio early: add delay.",
            FontSize = 11,
            TextWrapping = TextWrapping.Wrap,
            Foreground = StudioBrushes.TextSecondary
        });

        // Automatic measurement
        _cameraCombo = new ComboBox { Header = "Camera", Width = 220, FontSize = 11, PlaceholderText = "No camera found" };
        _micCombo = new ComboBox { Header = "Microphone", Width = 220, FontSize = 11, PlaceholderText = "No microphone found" };
        var reloadDevicesBtn = new Button
        {
            Content = new FontIcon { Glyph = "\uE72C", FontSize = 12 },
            Padding = new Thickness(6, 4, 6, 4),
            VerticalAlignment = VerticalAlignment.Bottom
        };
        ToolTipService.SetToolTip(reloadDevicesBtn, "Look for cameras and microphones again");
        reloadDevicesBtn.Click += (_, _) => LoadCaptureDevices();
        _measureBtn = new Button { Content = "Measure", FontSize = 11, VerticalAlignment = VerticalAlignment.Bottom };
        _measureBtn.Click += (_, _) => StartMeasurement();
        _cancelMeasureBtn = new Button { Content = "Cancel", FontSize = 11, VerticalAlignment = VerticalAlignment.Bottom, Visibility = Visibility.Collapsed };
        _cancelMeasureBtn.Click += (_, _) =>
        {
            _vm.CancelAvSyncMeasurement();
            RefreshMeasurement();
        };
        _applyMeasureBtn = new Button { Content = "Apply", FontSize = 11, VerticalAlignment = VerticalAlignment.Bottom, Visibility = Visibility.Collapsed };
        _applyMeasureBtn.Click += (_, _) => ApplyMeasurement();
        var measureRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        measureRow.Children.Add(_cameraCombo);
        measureRow.Children.Add(_micCombo);
        measureRow.Children.Add(reloadDevicesBtn);
        measureRow.Children.Add(_measureBtn);
        measureRow.Children.Add(_cancelMeasureBtn);
        measureRow.Children.Add(_applyMeasureBtn);
        _measureProgress = new ProgressBar { Minimum = 0, Maximum = 1, Value = 0, Width = 460, HorizontalAlignment = HorizontalAlignment.Left, Visibility = Visibility.Collapsed };
        _measureStatusText = new TextBlock
        {
            FontSize = 11,
            TextWrapping = TextWrapping.Wrap,
            Foreground = StudioBrushes.TextPrimary,
            Visibility = Visibility.Collapsed
        };
        avSyncStack.Children.Add(new TextBlock
        {
            Text = "Automatic measurement",
            FontSize = 11,
            FontWeight = FontWeights.SemiBold,
            Foreground = StudioBrushes.TextPrimary,
            Margin = new Thickness(0, 6, 0, 0)
        });
        avSyncStack.Children.Add(new TextBlock
        {
            Text = MeasureHint,
            FontSize = 11,
            TextWrapping = TextWrapping.Wrap,
            Foreground = StudioBrushes.TextSecondary
        });
        avSyncStack.Children.Add(measureRow);
        avSyncStack.Children.Add(_measureProgress);
        avSyncStack.Children.Add(_measureStatusText);
        _avSyncPanel = new Border
        {
            Background = StudioBrushes.Canvas,
            BorderBrush = StudioBrushes.Amber,
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(6),
            Padding = new Thickness(8, 6, 8, 6),
            Child = avSyncStack,
            Visibility = Visibility.Collapsed
        };

        // Picture delay of the selected screen, and the stream audio delay
        _pictureDelayBox = new NumberBox
        {
            Minimum = 0,
            Maximum = 500,
            Value = _vm.GetScreenVideoDelayMs(_selectedScreenId),
            Width = 120,
            SpinButtonPlacementMode = NumberBoxSpinButtonPlacementMode.Inline,
            VerticalAlignment = VerticalAlignment.Center
        };
        ToolTipService.SetToolTip(_pictureDelayBox,
            "Holds this screen's picture back, e.g. to wait for a slow sound system. Applied in whole display frames; the operator preview is never delayed.");
        _pictureDelayBox.ValueChanged += (_, args) =>
        {
            if (_syncingControls || double.IsNaN(args.NewValue)) return;
            _vm.SetScreenVideoDelayMs(_selectedScreenId, (int)Math.Round(args.NewValue));
            RefreshDelayControls();
        };
        _pictureDelayAppliedText = new TextBlock
        {
            FontSize = 11,
            FontFamily = new FontFamily("Consolas"),
            Foreground = StudioBrushes.TextSecondary,
            VerticalAlignment = VerticalAlignment.Center
        };
        _streamDelayBox = new NumberBox
        {
            Minimum = 0,
            Maximum = 500,
            Value = _vm.StreamAudioDelayMs,
            Width = 120,
            SpinButtonPlacementMode = NumberBoxSpinButtonPlacementMode.Inline,
            VerticalAlignment = VerticalAlignment.Center
        };
        ToolTipService.SetToolTip(_streamDelayBox,
            "Delays only the audio embedded in the NDI feed (the room audio delay waits for the projector, which the stream's picture does not have).");
        _streamDelayBox.ValueChanged += (_, args) =>
        {
            if (_syncingControls || double.IsNaN(args.NewValue)) return;
            _vm.SetStreamAudioDelayMs((int)Math.Round(args.NewValue));
        };
        TextBlock DelayLabel(string text) => new()
        {
            Text = text,
            FontSize = 11,
            FontWeight = FontWeights.SemiBold,
            Foreground = StudioBrushes.TextPrimary,
            VerticalAlignment = VerticalAlignment.Center
        };
        var delayRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        delayRow.Children.Add(DelayLabel("Picture delay, this screen (ms)"));
        delayRow.Children.Add(_pictureDelayBox);
        delayRow.Children.Add(_pictureDelayAppliedText);
        delayRow.Children.Add(DelayLabel("Stream audio delay (ms)"));
        delayRow.Children.Add(_streamDelayBox);
        var delayScroller = new ScrollViewer
        {
            HorizontalScrollMode = ScrollMode.Auto,
            HorizontalScrollBarVisibility = ScrollBarVisibility.Auto,
            VerticalScrollMode = ScrollMode.Disabled,
            VerticalScrollBarVisibility = ScrollBarVisibility.Disabled,
            Content = delayRow
        };

        var calStack = new StackPanel { Spacing = 7 };
        calStack.Children.Add(calHeader);
        calStack.Children.Add(patternScroller);
        calStack.Children.Add(delayScroller);
        calStack.Children.Add(_avSyncPanel);

        _calibrationCard = new Border
        {
            Background = StudioBrushes.Panel,
            BorderBrush = StudioBrushes.Border,
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(8),
            Padding = new Thickness(10, 8, 10, 8),
            Child = calStack
        };

        // Top-right live calibration badge on the optical 16:9 stage (1-click kill switch)
        _stageLivePatternText = new TextBlock
        {
            FontSize = 9.5,
            FontWeight = FontWeights.Bold,
            FontFamily = new FontFamily("Consolas"),
            Foreground = new SolidColorBrush(Colors.White)
        };
        _stageLivePatternPill = new Button
        {
            Content = _stageLivePatternText,
            Background = new SolidColorBrush(ColorHelper.FromArgb(236, 184, 86, 15)),
            BorderBrush = StudioBrushes.Amber,
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(99),
            Padding = new Thickness(9, 3, 9, 3),
            HorizontalAlignment = HorizontalAlignment.Right,
            VerticalAlignment = VerticalAlignment.Top,
            Margin = new Thickness(0, 8, 10, 0),
            Visibility = Visibility.Collapsed
        };
        ToolTipService.SetToolTip(_stageLivePatternPill, "Calibration test pattern is live on output — click to turn off");
        _stageLivePatternPill.Click += (_, _) =>
        {
            _vm.ClearAllTestPatterns();
            UpdateTestPatternVisuals();
        };

        // Optical 16:9 Stage
        _backdropCanvas = new Canvas { IsHitTestVisible = false };
        _contentCanvas = new Canvas { Background = new SolidColorBrush(Colors.Transparent) };
        _guidesCanvas = new Canvas { IsHitTestVisible = false };

        _meshToggleBtn = new Button
        {
            Content = new FontIcon { Glyph = "\uE80A", FontSize = 11 },
            Padding = new Thickness(6, 3, 6, 3),
            CornerRadius = new CornerRadius(99),
            Background = StudioBrushes.Panel,
            BorderBrush = StudioBrushes.Border,
            BorderThickness = new Thickness(1)
        };
        ToolTipService.SetToolTip(_meshToggleBtn, "Toggle 4×3 optical calibration mesh");
        _meshToggleBtn.Click += (_, _) =>
        {
            _showMesh = !_showMesh;
            UpdateVisualsInPlace();
        };

        var topLeftOverlay = new StackPanel
        {
            Orientation = Orientation.Horizontal,
            Spacing = 6,
            HorizontalAlignment = HorizontalAlignment.Left,
            VerticalAlignment = VerticalAlignment.Top,
            Margin = new Thickness(10, 8, 0, 0)
        };
        topLeftOverlay.Children.Add(new Border
        {
            Background = StudioBrushes.Panel,
            BorderBrush = StudioBrushes.Border,
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(99),
            Padding = new Thickness(8, 3, 8, 3),
            Child = new TextBlock
            {
                Text = "16:9 OUTPUT",
                FontSize = 9.5,
                FontWeight = FontWeights.Bold,
                FontFamily = new FontFamily("Consolas"),
                Foreground = StudioBrushes.TextSecondary
            }
        });
        topLeftOverlay.Children.Add(_meshToggleBtn);

        _dragHudText = new TextBlock
        {
            FontSize = 11,
            FontFamily = new FontFamily("Consolas"),
            FontWeight = FontWeights.SemiBold,
            Foreground = StudioBrushes.AccentCyan
        };
        _dragHudPill = new Border
        {
            Background = StudioBrushes.Panel,
            BorderBrush = StudioBrushes.AccentCyan,
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(99),
            Padding = new Thickness(10, 4, 10, 4),
            HorizontalAlignment = HorizontalAlignment.Center,
            VerticalAlignment = VerticalAlignment.Top,
            Margin = new Thickness(0, 8, 0, 0),
            Visibility = Visibility.Collapsed,
            IsHitTestVisible = false,
            Child = _dragHudText
        };

        _stageHost = new Grid
        {
            Height = 286,
            Background = StudioBrushes.Canvas
        };
        _stageHost.Children.Add(_backdropCanvas);
        _stageHost.Children.Add(_contentCanvas);
        _stageHost.Children.Add(_guidesCanvas);
        _stageHost.Children.Add(topLeftOverlay);
        _stageHost.Children.Add(_dragHudPill);
        _stageHost.Children.Add(_stageLivePatternPill);
        _stageHost.SizeChanged += (_, _) => RebuildStageForMode(rebuildBackdrop: true);

        var stageBorder = new Border
        {
            BorderBrush = StudioBrushes.Border,
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(9),
            Child = _stageHost
        };

        // Bottom Controls — 1) Position & Keystone
        var geomPresetRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6 };
        foreach (var preset in Enum.GetValues<GeometryPreset>())
        {
            var p = preset;
            var btn = new Button
            {
                Content = p.Label(),
                FontSize = 11,
                Padding = new Thickness(9, 4, 9, 4),
                CornerRadius = new CornerRadius(6)
            };
            btn.Click += (_, _) =>
            {
                _warp = p.Apply(_warp);
                UpdateVisualsInPlace();
                CommitWarpImmediately(_warp);
            };
            _geomPresetBtns.Add((p, btn));
            geomPresetRow.Children.Add(btn);
        }

        var centerBtn = new Button
        {
            Content = "Center",
            FontSize = 11,
            Padding = new Thickness(9, 4, 9, 4),
            CornerRadius = new CornerRadius(6)
        };
        centerBtn.Click += (_, _) =>
        {
            _warp = ScreenGeometryMath.Centered(_warp);
            UpdateVisualsInPlace();
            CommitWarpImmediately(_warp);
        };

        var presetBarGrid = new Grid();
        presetBarGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        presetBarGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        Grid.SetColumn(geomPresetRow, 0);
        Grid.SetColumn(centerBtn, 1);
        presetBarGrid.Children.Add(geomPresetRow);
        presetBarGrid.Children.Add(centerBtn);

        _scaleSlider = new Slider { Minimum = 40, Maximum = 125, Value = 100, Width = 140, VerticalAlignment = VerticalAlignment.Center };
        _scaleReadout = new TextBlock
        {
            Text = "100%",
            FontSize = 11,
            FontFamily = new FontFamily("Consolas"),
            FontWeight = FontWeights.SemiBold,
            Width = 42,
            VerticalAlignment = VerticalAlignment.Center
        };
        _scaleSlider.ValueChanged += (_, args) =>
        {
            if (_syncingControls) return;
            _warp = ScreenGeometryMath.Scaled(_warp, args.NewValue / 100.0);
            UpdateVisualsInPlace();
            CommitWarpThrottled(_warp);
        };
        _scaleSlider.PointerCaptureLost += (_, _) => CommitWarpImmediately(_warp);

        var scaleStack = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8, VerticalAlignment = VerticalAlignment.Center };
        scaleStack.Children.Add(new TextBlock { Text = "Scale", FontSize = 11.5, Foreground = StudioBrushes.TextSecondary, VerticalAlignment = VerticalAlignment.Center });
        scaleStack.Children.Add(_scaleSlider);
        scaleStack.Children.Add(_scaleReadout);

        var cornerReadoutRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6, VerticalAlignment = VerticalAlignment.Center };
        foreach (var corner in new[] { WarpCorner.TopLeft, WarpCorner.TopRight, WarpCorner.BottomLeft, WarpCorner.BottomRight })
        {
            var txt = new TextBlock { FontSize = 10.5, FontFamily = new FontFamily("Consolas"), Foreground = StudioBrushes.TextSecondary };
            _cornerReadouts[corner] = txt;
            cornerReadoutRow.Children.Add(new Border
            {
                Background = StudioBrushes.Canvas,
                CornerRadius = new CornerRadius(5),
                Padding = new Thickness(6, 3, 6, 3),
                Child = txt
            });
        }

        var scaleAndCorners = new Grid();
        scaleAndCorners.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        scaleAndCorners.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        scaleAndCorners.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        Grid.SetColumn(scaleStack, 0);
        Grid.SetColumn(cornerReadoutRow, 2);
        scaleAndCorners.Children.Add(scaleStack);
        scaleAndCorners.Children.Add(cornerReadoutRow);

        _positionControls = new StackPanel { Spacing = 8 };
        _positionControls.Children.Add(presetBarGrid);
        _positionControls.Children.Add(scaleAndCorners);

        // Bottom Controls — 2) Edge Blend
        var blendReadoutRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6, VerticalAlignment = VerticalAlignment.Center };
        foreach (var edge in new[] { WarpEdge.Left, WarpEdge.Right, WarpEdge.Top, WarpEdge.Bottom })
        {
            var txt = new TextBlock { FontSize = 10.5, FontFamily = new FontFamily("Consolas"), FontWeight = FontWeights.SemiBold };
            _blendReadouts[edge] = txt;
            blendReadoutRow.Children.Add(new Border
            {
                Background = StudioBrushes.Canvas,
                CornerRadius = new CornerRadius(5),
                Padding = new Thickness(7, 3, 7, 3),
                Child = txt
            });
        }

        var matchLrBtn = new Button { Content = "Match L/R", FontSize = 11, Padding = new Thickness(9, 4, 9, 4), CornerRadius = new CornerRadius(6) };
        matchLrBtn.Click += (_, _) =>
        {
            double avg = (_warp.BlendLeft + _warp.BlendRight) * 0.5;
            double target = avg > 0.005 ? avg : 0.15;
            _warp = _warp with { BlendLeft = target, BlendRight = target };
            UpdateVisualsInPlace();
            CommitWarpImmediately(_warp);
        };

        _cinemaMaskToggle = new ToggleSwitch
        {
            OnContent = "Cinema Mask On",
            OffContent = "Cinema Mask",
            IsOn = _vm.IsMaskEnabled,
            MinWidth = 0
        };
        _cinemaMaskToggle.Toggled += (_, _) =>
        {
            if (_syncingControls) return;
            _vm.SetMaskEnabled(_cinemaMaskToggle.IsOn);
        };

        var blendTopRow = new Grid { ColumnSpacing = 8 };
        blendTopRow.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        blendTopRow.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        blendTopRow.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        Grid.SetColumn(blendReadoutRow, 0);
        Grid.SetColumn(matchLrBtn, 1);
        Grid.SetColumn(_cinemaMaskToggle, 2);
        blendTopRow.Children.Add(blendReadoutRow);
        blendTopRow.Children.Add(matchLrBtn);
        blendTopRow.Children.Add(_cinemaMaskToggle);

        _gammaSlider = new Slider { Minimum = 50, Maximum = 400, Value = 220, Width = 150 };
        _gammaReadout = new TextBlock { Text = "2.20", FontSize = 11, FontFamily = new FontFamily("Consolas"), Width = 38, VerticalAlignment = VerticalAlignment.Center };
        _gammaSlider.ValueChanged += (_, args) =>
        {
            if (_syncingControls) return;
            _warp = _warp with { BlendGamma = args.NewValue / 100.0 };
            UpdateVisualsInPlace();
            CommitWarpThrottled(_warp);
        };
        _gammaSlider.PointerCaptureLost += (_, _) => CommitWarpImmediately(_warp);

        _blackLiftSlider = new Slider { Minimum = 0, Maximum = 25, Value = 0, Width = 150 };
        _blackLiftReadout = new TextBlock { Text = "0%", FontSize = 11, FontFamily = new FontFamily("Consolas"), Width = 36, VerticalAlignment = VerticalAlignment.Center };
        _blackLiftSlider.ValueChanged += (_, args) =>
        {
            if (_syncingControls) return;
            _warp = _warp with { BlackLevelLift = args.NewValue / 100.0 };
            UpdateVisualsInPlace();
            CommitWarpThrottled(_warp);
        };
        _blackLiftSlider.PointerCaptureLost += (_, _) => CommitWarpImmediately(_warp);

        var blendSlidersRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 18 };
        var gStack = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8, VerticalAlignment = VerticalAlignment.Center };
        gStack.Children.Add(new TextBlock { Text = "Gamma", FontSize = 11.5, Foreground = StudioBrushes.TextSecondary, VerticalAlignment = VerticalAlignment.Center });
        gStack.Children.Add(_gammaSlider);
        gStack.Children.Add(_gammaReadout);
        var bStack = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8, VerticalAlignment = VerticalAlignment.Center };
        bStack.Children.Add(new TextBlock { Text = "Black Lift", FontSize = 11.5, Foreground = StudioBrushes.TextSecondary, VerticalAlignment = VerticalAlignment.Center });
        bStack.Children.Add(_blackLiftSlider);
        bStack.Children.Add(_blackLiftReadout);
        blendSlidersRow.Children.Add(gStack);
        blendSlidersRow.Children.Add(bStack);

        _blendControls = new StackPanel { Spacing = 8, Visibility = Visibility.Collapsed };
        _blendControls.Children.Add(blendTopRow);
        _blendControls.Children.Add(blendSlidersRow);

        // Bottom Controls — 3) LED Wall Crop
        var cropPresetRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6 };
        foreach (var preset in Enum.GetValues<LedCropPreset>())
        {
            var p = preset;
            var btn = new Button
            {
                Content = p.Label(),
                FontSize = 11,
                Padding = new Thickness(9, 4, 9, 4),
                CornerRadius = new CornerRadius(6)
            };
            btn.Click += (_, _) =>
            {
                _warp = p.Apply(_warp);
                UpdateVisualsInPlace();
                CommitWarpImmediately(_warp);
            };
            _cropPresetBtns.Add((p, btn));
            cropPresetRow.Children.Add(btn);
        }

        _cropPixelReadout = new TextBlock
        {
            FontSize = 11,
            FontFamily = new FontFamily("Consolas"),
            Foreground = StudioBrushes.TextSecondary,
            VerticalAlignment = VerticalAlignment.Center
        };

        var cropRowGrid = new Grid();
        cropRowGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        cropRowGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        Grid.SetColumn(cropPresetRow, 0);
        Grid.SetColumn(_cropPixelReadout, 1);
        cropRowGrid.Children.Add(cropPresetRow);
        cropRowGrid.Children.Add(_cropPixelReadout);

        _cropControls = new StackPanel { Spacing = 8, Visibility = Visibility.Collapsed };
        _cropControls.Children.Add(cropRowGrid);

        _bottomStrip = new StackPanel { Spacing = 0 };
        _bottomStrip.Children.Add(_positionControls);
        _bottomStrip.Children.Add(_blendControls);
        _bottomStrip.Children.Add(_cropControls);

        var root = new StackPanel { Spacing = 10 };
        root.Children.Add(headerGrid);
        root.Children.Add(_screenPickerRow);
        root.Children.Add(_calibrationCard);
        root.Children.Add(stageBorder);
        root.Children.Add(_bottomStrip);
        Content = new Border
        {
            Background = StudioBrushes.Elevated,
            BorderBrush = StudioBrushes.Border,
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(10),
            Padding = new Thickness(14),
            Child = root
        };

        LoadWarpForSelectedScreen();
        UpdateModeTabsVisuals();
        UpdateTestPatternVisuals();
    }

    private static readonly (PrezentTestPattern Pattern, string ShortLabel, string Title, string FileSlug, string Tooltip)[] TestPatternDefinitions =
    [
        (PrezentTestPattern.None,          "Off",         "Off (Normal Output)",      "none",                  "Turn off calibration test pattern and resume normal presentation output"),
        (PrezentTestPattern.AlignmentGrid, "Grid",        "Alignment Grid",           "alignment_grid",        "16×9 crosshatch, corner brackets, diagonals & aspect circles for projector alignment & keystone"),
        (PrezentTestPattern.SmpteBars,     "SMPTE",       "SMPTE RP 219 Color Bars",  "smpte_rp219_bars",      "Rec.709 SMPTE RP 219 HD color bars + PLUGE black/white level calibration"),
        (PrezentTestPattern.EdgeBlend,     "Edge Blend",  "Edge Blend & Gamma",       "edge_blend_gamma",      "50% mid-gray uniformity field, L/R overlap percentage rulers & phase-alignment chevrons"),
        (PrezentTestPattern.FocusLedMap,   "Focus / LED", "Focus & LED Pixel Map",    "focus_led_map",         "1px/2px Nyquist optical lens focus gratings & numbered LED cabinet tile map"),
        (PrezentTestPattern.GrayscaleRgb,  "Color",       "Grayscale & RGB Purity",   "grayscale_rgb_match",   "16-step luminance patches, RGBCMY purity swatches & continuous banding ramps"),
        (PrezentTestPattern.SafeAreas,     "Safe Areas",  "Broadcast Safe Areas",     "broadcast_safe_areas",  "93% Action / 90% Title / 80% Sanctuary safe zones, 4:3, 2.39:1 scope & lower-third guide"),
        (PrezentTestPattern.CustomImage,   "Custom…",     "Custom Calibration Image", "custom_pattern",        "Project a custom PNG/JPEG calibration image through this screen's live warp & blend"),
        (PrezentTestPattern.AvSync,        "A/V Sync",    "A/V Sync (Beep + Flash)",  "av_sync",               "Once per second: a white flash on screen and a 1 kHz beep through the main audio output. Adjust the audio delay until they line up.")
    ];

    private PrezentTestPattern ActiveScopePattern =>
        _testPatternAllScreens ? _vm.GlobalTestPattern : _vm.GetActiveTestPattern(_selectedScreenId);

    private void OnPatternButtonClicked(PrezentTestPattern pattern)
    {
        var targetScreen = _testPatternAllScreens ? null : _selectedScreenId;
        if (pattern == PrezentTestPattern.CustomImage)
        {
            _ = PickCustomCalibrationImageAsync(targetScreen);
            return;
        }
        var current = ActiveScopePattern;
        if (pattern != PrezentTestPattern.None && current == pattern)
        {
            _vm.SetTestPattern(PrezentTestPattern.None, targetScreen);
        }
        else if (pattern == PrezentTestPattern.AvSync)
        {
            _ = ConfirmAndStartAvSyncAsync(targetScreen);
            return;
        }
        else
        {
            _vm.SetTestPattern(pattern, targetScreen);
        }
        UpdateTestPatternVisuals();
    }

    // The test beeps through the main (PA) output, so the operator confirms before it starts.
    private async Task ConfirmAndStartAvSyncAsync(string? targetScreen)
    {
        try
        {
            var dialog = new ContentDialog
            {
                Title = "Start the A/V sync test?",
                Content = AvSyncCaution,
                PrimaryButtonText = "Start Test",
                CloseButtonText = "Cancel",
                DefaultButton = ContentDialogButton.Close,
                XamlRoot = XamlRoot
            };
            if (await dialog.ShowAsync() != ContentDialogResult.Primary) return;
            _vm.SetTestPattern(PrezentTestPattern.AvSync, targetScreen);
            UpdateTestPatternVisuals();
        }
        catch (Exception ex)
        {
            _showNotice?.Invoke($"Could not start the A/V sync test: {ex.Message}");
        }
    }

    private void SetAvSyncDelay(double valueMs)
    {
        _vm.SetAudioOutputDelayMs((int)Math.Round(valueMs));
        ShowAvSyncDelay(_vm.AudioOutputDelayMs);
    }

    private void ShowAvSyncDelay(int delayMs)
    {
        _syncingControls = true;
        try
        {
            if (_avSyncDelaySlider.Value != delayMs) _avSyncDelaySlider.Value = delayMs;
            if (_avSyncDelayBox.Value != delayMs) _avSyncDelayBox.Value = delayMs;
        }
        finally
        {
            _syncingControls = false;
        }
    }

    // Runs on MainWindow's existing status poll (via SyncExternalStatus); no timer of its own.
    private void RefreshAvSyncStatus()
    {
        if (!_vm.IsAvSyncTestActive) return;
        if (_vm.GetAvSyncStatus() is not { Active: not 0 } st) return;
        _avSyncLatencyText.Text = $"Measured device latency: {st.AudioLatencyMs:0.0} ms";
        // Don't overwrite a number the operator is typing.
        if (_avSyncDelayBox.FocusState == FocusState.Unfocused) ShowAvSyncDelay(st.DelayMs);
    }

    // ---- Picture / stream delays ----

    private void RefreshDelayControls()
    {
        _syncingControls = true;
        try
        {
            // Don't overwrite a number the operator is typing.
            if (_pictureDelayBox.FocusState == FocusState.Unfocused)
            {
                int setting = _vm.GetScreenVideoDelayMs(_selectedScreenId);
                if (_pictureDelayBox.Value != setting) _pictureDelayBox.Value = setting;
            }
            if (_streamDelayBox.FocusState == FocusState.Unfocused && _streamDelayBox.Value != _vm.StreamAudioDelayMs)
                _streamDelayBox.Value = _vm.StreamAudioDelayMs;
        }
        finally
        {
            _syncingControls = false;
        }
        int wanted = _vm.GetScreenVideoDelayMs(_selectedScreenId);
        int applied = _vm.GetEffectiveVideoDelayMs(_selectedScreenId);
        _pictureDelayAppliedText.Text = wanted == 0
            ? "off"
            : (applied > 0 ? $"applied: {applied} ms" : "applied when the output is open");
    }

    // ---- Automatic A/V measurement ----

    private void LoadCaptureDevices()
    {
        _devicesLoaded = true;
        IReadOnlyList<CaptureDeviceDto> devices;
        try
        {
            devices = EngineViewModel.ListCaptureDevices();
        }
        catch (Exception ex)
        {
            devices = [];
            _showNotice?.Invoke($"Could not list cameras and microphones: {ex.Message}");
        }
        var prevCam = _cameraCombo.SelectedIndex >= 0 && _cameraCombo.SelectedIndex < _cameras.Count ? _cameras[_cameraCombo.SelectedIndex].UniqueId : null;
        var prevMic = _micCombo.SelectedIndex >= 0 && _micCombo.SelectedIndex < _mics.Count ? _mics[_micCombo.SelectedIndex].UniqueId : null;
        _cameras = devices.Where(d => d.IsVideo).ToList();
        _mics = devices.Where(d => !d.IsVideo).ToList();
        _cameraCombo.Items.Clear();
        foreach (var c in _cameras) _cameraCombo.Items.Add(c.Name);
        _micCombo.Items.Clear();
        foreach (var m in _mics) _micCombo.Items.Add(m.Name);
        _cameraCombo.SelectedIndex = _cameras.Count == 0 ? -1 : Math.Max(0, _cameras.FindIndex(c => c.UniqueId == prevCam));
        _micCombo.SelectedIndex = _mics.Count == 0 ? -1 : Math.Max(0, _mics.FindIndex(m => m.UniqueId == prevMic));
    }

    private void StartMeasurement()
    {
        if (_cameraCombo.SelectedIndex < 0 || _cameraCombo.SelectedIndex >= _cameras.Count ||
            _micCombo.SelectedIndex < 0 || _micCombo.SelectedIndex >= _mics.Count)
        {
            _showNotice?.Invoke("Choose a camera and a microphone for the measurement.");
            return;
        }
        var screenId = _selectedScreenId;
        PrezentStatus st;
        try
        {
            // Returns once both devices are open (at most a few seconds).
            st = _vm.StartAvSyncMeasurement(screenId, _cameras[_cameraCombo.SelectedIndex].UniqueId, _mics[_micCombo.SelectedIndex].UniqueId);
        }
        catch (Exception ex)
        {
            _showNotice?.Invoke($"Could not start the measurement: {ex.Message}");
            return;
        }
        switch (st)
        {
            case PrezentStatus.Ok:
                _measureScreenId = screenId;
                _measureResult = null;
                break;
            case PrezentStatus.NotFound:
                _showNotice?.Invoke("Show the A/V sync test on this screen (not blacked out), and check the camera and microphone are still connected.");
                LoadCaptureDevices();
                break;
            case PrezentStatus.IoError:
                _showNotice?.Invoke("The camera or microphone could not be opened. Check it is not in use by another app, and that Windows Settings > Privacy allows desktop apps to use it.");
                break;
            default:
                _showNotice?.Invoke($"The measurement could not start ({st}).");
                break;
        }
        RefreshMeasurement();
    }

    private void ApplyMeasurement()
    {
        if (_measureResult is not { } result || _measureScreenId is null) return;
        if (_vm.ApplyAvSyncMeasurement(_measureScreenId, result))
        {
            ShowAvSyncDelay(_vm.AudioOutputDelayMs);
            RefreshDelayControls();
            _showNotice?.Invoke($"Applied: room audio delay {result.SuggestedAudioDelayMs} ms, picture delay {result.SuggestedVideoDelayMs} ms. Measure again to confirm.");
            _applyMeasureBtn.Visibility = Visibility.Collapsed;
        }
        else
        {
            _showNotice?.Invoke("The measured delays could not be applied.");
        }
    }

    internal static string DescribeMeasurement(in PrezentAvSyncMeasurement m)
    {
        var sb = new System.Text.StringBuilder();
        double d = m.AudioMinusVideoMs;
        int ms = (int)Math.Round(Math.Abs(d));
        sb.Append(ms == 0
            ? "Sound and picture arrive together"
            : $"Sound arrives {ms} ms {(d > 0 ? "after" : "before")} the picture");
        sb.Append($" (spread ±{m.SpreadMs:0} ms");
        if (m.CameraResolutionMs > 4.0) sb.Append($", camera resolution ±{m.CameraResolutionMs:0} ms");
        sb.Append(").");
        var msg = m.GetMessage();
        if (msg.Length > 0) sb.Append(' ').Append(msg);
        sb.Append($"\nSuggested: room audio delay {m.SuggestedAudioDelayMs} ms, picture delay {m.SuggestedVideoDelayMs} ms");
        sb.Append(m.OutOfRange != 0 ? " (capped at 500 ms)." : ".");
        return sb.ToString();
    }

    // Runs on MainWindow's status poll (via SyncExternalStatus).
    private void RefreshMeasurement()
    {
        if (_vm.GetAvSyncMeasurement() is not { } m)
        {
            _measureProgress.Visibility = Visibility.Collapsed;
            _measureStatusText.Visibility = Visibility.Collapsed;
            return;
        }
        var state = m.MeasureState;
        bool running = state == PrezentAvSyncMeasureState.Running;
        _measureBtn.IsEnabled = !running && _cameras.Count > 0 && _mics.Count > 0;
        _cancelMeasureBtn.Visibility = running ? Visibility.Visible : Visibility.Collapsed;
        _cameraCombo.IsEnabled = !running;
        _micCombo.IsEnabled = !running;
        _measureProgress.Visibility = running ? Visibility.Visible : Visibility.Collapsed;
        switch (state)
        {
            case PrezentAvSyncMeasureState.Running:
                _measureProgress.Maximum = Math.Max(1, m.BeatsWanted);
                _measureProgress.Value = Math.Clamp(m.BeatsElapsed, 0, Math.Max(1, m.BeatsWanted));
                _measureStatusText.Text = m.BeatsElapsed == 0
                    ? "Measuring: waiting for the first beat…"
                    : $"Measuring: beat {m.BeatsElapsed} of {m.BeatsWanted}…";
                _measureStatusText.Visibility = Visibility.Visible;
                _applyMeasureBtn.Visibility = Visibility.Collapsed;
                break;
            case PrezentAvSyncMeasureState.Done:
                if (_measureResult is null)
                {
                    _measureResult = m;
                    _applyMeasureBtn.Visibility = Visibility.Visible;
                }
                _measureStatusText.Text = DescribeMeasurement(m);
                _measureStatusText.Visibility = Visibility.Visible;
                break;
            case PrezentAvSyncMeasureState.Failed:
                _measureResult = null;
                _measureStatusText.Text = "Measurement failed: " + m.GetMessage();
                _measureStatusText.Visibility = Visibility.Visible;
                _applyMeasureBtn.Visibility = Visibility.Collapsed;
                break;
            default:
                _measureResult = null;
                _measureStatusText.Visibility = Visibility.Collapsed;
                _applyMeasureBtn.Visibility = Visibility.Collapsed;
                break;
        }
    }

    private async Task PickCustomCalibrationImageAsync(string? targetScreen)
    {
        try
        {
            var picker = new global::Windows.Storage.Pickers.FileOpenPicker
            {
                SuggestedStartLocation = global::Windows.Storage.Pickers.PickerLocationId.PicturesLibrary
            };
            picker.FileTypeFilter.Add(".png");
            picker.FileTypeFilter.Add(".jpg");
            picker.FileTypeFilter.Add(".jpeg");
            picker.FileTypeFilter.Add(".bmp");
            picker.FileTypeFilter.Add(".webp");
            if (_ownerHwnd != 0)
            {
                WinRT.Interop.InitializeWithWindow.Initialize(picker, _ownerHwnd);
            }
            var file = await picker.PickSingleFileAsync();
            if (file is null || string.IsNullOrWhiteSpace(file.Path)) return;
            if (_vm.SetTestPattern(PrezentTestPattern.CustomImage, targetScreen, file.Path))
            {
                _showNotice?.Invoke($"Custom calibration image live: {file.Name}");
            }
            else
            {
                _showNotice?.Invoke($"Could not load calibration image: {file.Name}");
            }
            UpdateTestPatternVisuals();
        }
        catch (Exception ex)
        {
            _showNotice?.Invoke($"Could not open calibration image picker: {ex.Message}");
        }
    }

    private async Task ExportCalibrationPngAsync(uint width, uint height)
    {
        try
        {
            var current = ActiveScopePattern;
            var exportPat = (int)current is >= 1 and <= 6 || current == PrezentTestPattern.AvSync
                ? current
                : PrezentTestPattern.AlignmentGrid;
            var def = TestPatternDefinitions.First(d => d.Pattern == exportPat);
            var screenName = _vm.ListScreens().FirstOrDefault(s => s.Id == _selectedScreenId)?.Name ?? "MAIN SANCTUARY";

            var picker = new global::Windows.Storage.Pickers.FileSavePicker
            {
                SuggestedStartLocation = global::Windows.Storage.Pickers.PickerLocationId.PicturesLibrary,
                SuggestedFileName = $"prezent_{def.FileSlug}_{width}x{height}"
            };
            picker.FileTypeChoices.Add("PNG Image", new List<string> { ".png" });
            if (_ownerHwnd != 0)
            {
                WinRT.Interop.InitializeWithWindow.Initialize(picker, _ownerHwnd);
            }
            var file = await picker.PickSaveFileAsync();
            if (file is null || string.IsNullOrWhiteSpace(file.Path)) return;

            bool ok = EngineViewModel.ExportTestPatternPng(exportPat, width, height, screenName.ToUpperInvariant(), file.Path);
            _showNotice?.Invoke(ok
                ? $"Exported {width}×{height} calibration PNG: {file.Name}"
                : $"Failed to export calibration PNG to {file.Path}");
        }
        catch (Exception ex)
        {
            _showNotice?.Invoke($"Could not export calibration PNG: {ex.Message}");
        }
    }

    private void UpdateTestPatternVisuals()
    {
        var current = ActiveScopePattern;
        var screenLive = _vm.GetActiveTestPattern(_selectedScreenId);
        bool anyLive = _vm.HasAnyActiveTestPattern;
        var darkFg = new SolidColorBrush(ColorHelper.FromArgb(255, 11, 13, 18));

        _scopeThisBtn.Background = !_testPatternAllScreens ? StudioBrushes.Panel : new SolidColorBrush(Colors.Transparent);
        _scopeThisBtn.Foreground = !_testPatternAllScreens ? StudioBrushes.TextPrimary : StudioBrushes.TextSecondary;
        _scopeAllBtn.Background = _testPatternAllScreens ? StudioBrushes.Panel : new SolidColorBrush(Colors.Transparent);
        _scopeAllBtn.Foreground = _testPatternAllScreens ? StudioBrushes.TextPrimary : StudioBrushes.TextSecondary;

        _calibrationIcon.Foreground = anyLive ? StudioBrushes.Amber : StudioBrushes.AccentCyan;
        _calibrationCard.BorderBrush = anyLive ? StudioBrushes.Amber : StudioBrushes.Border;
        _clearPatternBtn.Visibility = anyLive ? Visibility.Visible : Visibility.Collapsed;
        _avSyncPanel.Visibility = _vm.IsAvSyncTestActive ? Visibility.Visible : Visibility.Collapsed;
        RefreshAvSyncStatus();
        RefreshDelayControls();
        if (_vm.IsAvSyncTestActive && !_devicesLoaded) LoadCaptureDevices();
        RefreshMeasurement();

        foreach (var item in TestPatternDefinitions)
        {
            if (!_patternButtons.TryGetValue(item.Pattern, out var btn)) continue;
            bool selected = current == item.Pattern;
            bool liveSelected = selected && item.Pattern != PrezentTestPattern.None;
            btn.Background = liveSelected
                ? StudioBrushes.Amber
                : (selected ? StudioBrushes.Panel : StudioBrushes.Canvas);
            btn.Foreground = liveSelected
                ? darkFg
                : (selected ? StudioBrushes.TextPrimary : StudioBrushes.TextSecondary);
            btn.BorderBrush = liveSelected
                ? StudioBrushes.Amber
                : (selected ? StudioBrushes.AccentCyan : StudioBrushes.Border);
            btn.FontWeight = selected ? FontWeights.SemiBold : FontWeights.Normal;
        }

        if (screenLive != PrezentTestPattern.None)
        {
            var def = TestPatternDefinitions.FirstOrDefault(d => d.Pattern == screenLive);
            _stageLivePatternText.Text = $"● LIVE: {(def.ShortLabel ?? screenLive.ToString()).ToUpperInvariant()}  ✕";
            _stageLivePatternPill.Visibility = Visibility.Visible;
        }
        else
        {
            _stageLivePatternPill.Visibility = Visibility.Collapsed;
        }

        if (_quadHeadlineText is not null)
        {
            _quadHeadlineText.Text = GetPreviewHeadline();
            _quadHeadlineText.Foreground = screenLive != PrezentTestPattern.None
                ? StudioBrushes.Amber
                : new SolidColorBrush(Colors.White);
        }
    }

    public void SyncExternalStatus()
    {
        if (_dragStartWarp.HasValue) return;
        if (_cinemaMaskToggle.IsOn != _vm.IsMaskEnabled)
        {
            _syncingControls = true;
            _cinemaMaskToggle.IsOn = _vm.IsMaskEnabled;
            _syncingControls = false;
        }
        UpdateTestPatternVisuals();
    }

    private string GetPreviewHeadline()
    {
        var livePat = _vm.GetActiveTestPattern(_selectedScreenId);
        if (livePat != PrezentTestPattern.None)
        {
            var def = TestPatternDefinitions.FirstOrDefault(d => d.Pattern == livePat);
            return $"CALIBRATING · {(def.Title ?? livePat.ToString()).ToUpperInvariant()}";
        }
        var live = _vm.LiveSlideText?.Trim();
        if (!string.IsNullOrEmpty(live))
        {
            int nl = live.IndexOf('\n');
            return nl >= 0 ? live[..nl].Trim() : live;
        }
        var prev = _vm.PreviewSlideText?.Trim();
        if (!string.IsNullOrEmpty(prev))
        {
            int nl = prev.IndexOf('\n');
            return nl >= 0 ? prev[..nl].Trim() : prev;
        }
        var screens = _vm.ListScreens();
        return screens.FirstOrDefault(s => s.Id == _selectedScreenId)?.Name ?? "Main Sanctuary";
    }

    private void RebuildScreenPicker()
    {
        _screenPickerRow.Children.Clear();
        var screens = _vm.ListScreens();
        if (screens.Count == 0)
        {
            screens = [new ScreenSummaryDto("screen_main", "Main Sanctuary", "audience", 0, 1920, 1080)];
        }
        if (!screens.Any(s => s.Id == _selectedScreenId))
        {
            _selectedScreenId = screens[0].Id;
        }

        foreach (var screen in screens)
        {
            var s = screen;
            bool selected = s.Id == _selectedScreenId;
            var btn = new Button
            {
                Content = s.Name,
                FontSize = 11,
                FontWeight = selected ? FontWeights.SemiBold : FontWeights.Normal,
                Padding = new Thickness(9, 4, 9, 4),
                CornerRadius = new CornerRadius(6),
                Background = selected ? StudioBrushes.Panel : StudioBrushes.Canvas,
                BorderBrush = selected ? StudioBrushes.AccentCyan : StudioBrushes.Border,
                BorderThickness = new Thickness(1)
            };
            btn.Click += (_, _) =>
            {
                _selectedScreenId = s.Id;
                _vm.SetActivePreviewScreen(s.Id);
                RebuildScreenPicker();
                LoadWarpForSelectedScreen();
                UpdateTestPatternVisuals();
            };
            _screenPickerRow.Children.Add(btn);
        }
    }

    private void SwitchMode(OutputGeometryMode next)
    {
        if (_mode == next) return;
        _mode = next;
        _activeGuides.Clear();
        _dragHudPill.Visibility = Visibility.Collapsed;
        _meshToggleBtn.Visibility = _mode == OutputGeometryMode.Position ? Visibility.Visible : Visibility.Collapsed;

        _positionControls.Visibility = _mode == OutputGeometryMode.Position ? Visibility.Visible : Visibility.Collapsed;
        _blendControls.Visibility = _mode == OutputGeometryMode.EdgeBlend ? Visibility.Visible : Visibility.Collapsed;
        _cropControls.Visibility = _mode == OutputGeometryMode.LedCrop ? Visibility.Visible : Visibility.Collapsed;

        UpdateModeTabsVisuals();
        RebuildStageForMode(rebuildBackdrop: false);
    }

    private void UpdateModeTabsVisuals()
    {
        var darkFg = new SolidColorBrush(ColorHelper.FromArgb(255, 11, 13, 18));
        bool[] modified = [_warp.IsKeystoneModified, _warp.IsBlendModified, _warp.IsCropModified];

        for (int i = 0; i < 3; ++i)
        {
            bool active = (int)_mode == i;
            _modeButtons[i].Background = active ? StudioBrushes.AccentCyan : new SolidColorBrush(Colors.Transparent);
            _modeButtons[i].Foreground = active ? darkFg : StudioBrushes.TextSecondary;
            _modeDots[i].Visibility = modified[i] ? Visibility.Visible : Visibility.Collapsed;
            _modeDots[i].Fill = active ? darkFg : StudioBrushes.AccentCyan;
        }

        bool canReset = modified[(int)_mode] || !_warp.IsIdentity;
        _resetBtn.IsEnabled = canReset;
        _resetBtn.Opacity = canReset ? 1.0 : 0.45;
    }

    private void OnResetClicked()
    {
        if (StudioBrushes.IsShiftDown())
        {
            _warp = ScreenWarpModel.Identity;
            _vm.ResetScreenWarp(_selectedScreenId);
        }
        else
        {
            _warp = _mode switch
            {
                OutputGeometryMode.Position => _warp.ResettingGeometry(),
                OutputGeometryMode.EdgeBlend => _warp.ResettingBlend(),
                OutputGeometryMode.LedCrop => _warp.ResettingCrop(),
                _ => ScreenWarpModel.Identity
            };
            CommitWarpImmediately(_warp);
        }
        UpdateVisualsInPlace();
        UpdateTestPatternVisuals();
    }

    private void LoadWarpForSelectedScreen()
    {
        _warp = _vm.GetScreenWarpModel(_selectedScreenId);
        RebuildStageForMode(rebuildBackdrop: false);
    }

    // MARK: Coordinate Helpers

    private static Rect2D ComputeOutputFrameRect(double stageW, double stageH)
    {
        const double padX = 48.0;
        const double padY = 34.0;
        double availW = Math.Max(140.0, stageW - padX * 2.0);
        double availH = Math.Max(80.0, stageH - padY * 2.0);
        const double aspect = 16.0 / 9.0;
        double w, h;
        if (availW / availH > aspect)
        {
            h = availH;
            w = h * aspect;
        }
        else
        {
            w = availW;
            h = w / aspect;
        }
        return new Rect2D((stageW - w) * 0.5, (stageH - h) * 0.5, w, h);
    }

    private Point2D StagePoint(Point2D norm) => new(
        _frameRect.Left + norm.X * _frameRect.Width,
        _frameRect.Top + norm.Y * _frameRect.Height);

    // MARK: Stage Construction & In-Place Visual Updates

    private void RebuildStageForMode(bool rebuildBackdrop)
    {
        double stageW = _stageHost.ActualWidth;
        double stageH = _stageHost.ActualHeight;
        if (stageW < 80 || stageH < 80) return;

        _frameRect = ComputeOutputFrameRect(stageW, stageH);

        if (rebuildBackdrop || _backdropCanvas.Children.Count == 0)
        {
            _backdropCanvas.Children.Clear();
            StudioBrushes.DrawDotMatrix(_backdropCanvas, stageW, stageH);

            // 100% reference frame outline
            var refFrame = new Rectangle
            {
                Width = _frameRect.Width,
                Height = _frameRect.Height,
                RadiusX = 3,
                RadiusY = 3,
                Stroke = StudioBrushes.Border,
                StrokeThickness = 1.2,
                StrokeDashArray = new DoubleCollection { 4, 4 }
            };
            Canvas.SetLeft(refFrame, _frameRect.Left);
            Canvas.SetTop(refFrame, _frameRect.Top);
            _backdropCanvas.Children.Add(refFrame);

            // 95% TV-safe reference outline
            var safe = _frameRect.InsetBy(_frameRect.Width * 0.025, _frameRect.Height * 0.025);
            var safeRect = new Rectangle
            {
                Width = safe.Width,
                Height = safe.Height,
                Stroke = StudioBrushes.Border,
                Opacity = 0.5,
                StrokeThickness = 0.8,
                StrokeDashArray = new DoubleCollection { 2, 4 }
            };
            Canvas.SetLeft(safeRect, safe.Left);
            Canvas.SetTop(safeRect, safe.Top);
            _backdropCanvas.Children.Add(safeRect);

            // Center crosshair ticks
            _backdropCanvas.Children.Add(new Line { X1 = _frameRect.MidX - 7, Y1 = _frameRect.MidY, X2 = _frameRect.MidX + 7, Y2 = _frameRect.MidY, Stroke = StudioBrushes.Border, StrokeThickness = 1 });
            _backdropCanvas.Children.Add(new Line { X1 = _frameRect.MidX, Y1 = _frameRect.MidY - 7, X2 = _frameRect.MidX, Y2 = _frameRect.MidY + 7, Stroke = StudioBrushes.Border, StrokeThickness = 1 });
        }

        _contentCanvas.Children.Clear();
        _meshLines.Clear();
        _cornerHandles.Clear();
        _edgeHandles.Clear();
        _blendHandles.Clear();
        _cropGridLines.Clear();
        _cropCornerHandles.Clear();
        _cropEdgeHandles.Clear();

        switch (_mode)
        {
            case OutputGeometryMode.Position:
                BuildPositionModeVisuals();
                break;
            case OutputGeometryMode.EdgeBlend:
                BuildEdgeBlendModeVisuals();
                break;
            case OutputGeometryMode.LedCrop:
                BuildLedCropModeVisuals();
                break;
        }

        UpdateVisualsInPlace();
        UpdateTestPatternVisuals();
    }

    private void BuildPositionModeVisuals()
    {
        var quadBg = new LinearGradientBrush
        {
            StartPoint = new global::Windows.Foundation.Point(0, 0),
            EndPoint = new global::Windows.Foundation.Point(1, 1)
        };
        quadBg.GradientStops.Add(new GradientStop { Color = ColorHelper.FromArgb(255, 18, 34, 56), Offset = 0.0 });
        quadBg.GradientStops.Add(new GradientStop { Color = ColorHelper.FromArgb(255, 13, 19, 32), Offset = 0.5 });
        quadBg.GradientStops.Add(new GradientStop { Color = ColorHelper.FromArgb(255, 38, 24, 42), Offset = 1.0 });

        _warpPolygon = new Polygon
        {
            Fill = quadBg,
            Stroke = StudioBrushes.AccentCyan,
            StrokeThickness = 2
        };
        AttachQuadPanHandlers(_warpPolygon);
        _contentCanvas.Children.Add(_warpPolygon);

        // 4x3 optical calibration mesh (3 vertical + 2 horizontal = 5 lines)
        var meshBrush = new SolidColorBrush(ColorHelper.FromArgb(44, 255, 255, 255));
        for (int i = 0; i < 5; ++i)
        {
            var line = new Line { Stroke = meshBrush, StrokeThickness = 0.85, IsHitTestVisible = false };
            _meshLines.Add(line);
            _contentCanvas.Children.Add(line);
        }

        _quadHeadlineText = new TextBlock
        {
            Text = GetPreviewHeadline(),
            FontSize = 13,
            FontWeight = FontWeights.Bold,
            Foreground = new SolidColorBrush(ColorHelper.FromArgb(238, 255, 255, 255)),
            TextAlignment = TextAlignment.Center,
            TextWrapping = TextWrapping.Wrap,
            MaxLines = 2
        };
        var quadSubText = new TextBlock
        {
            Text = "Drag interior to move · Corners to keystone",
            FontSize = 9.5,
            Foreground = new SolidColorBrush(ColorHelper.FromArgb(130, 255, 255, 255)),
            TextAlignment = TextAlignment.Center
        };
        var labelStack = new StackPanel { Spacing = 3, HorizontalAlignment = HorizontalAlignment.Center };
        labelStack.Children.Add(_quadHeadlineText);
        labelStack.Children.Add(quadSubText);
        _quadLabelHost = new Border { Child = labelStack, IsHitTestVisible = false };
        _contentCanvas.Children.Add(_quadLabelHost);

        // 4 edge midpoint handles
        foreach (var edge in Enum.GetValues<WarpEdge>())
        {
            bool horiz = edge is WarpEdge.Top or WarpEdge.Bottom;
            var pill = new Border
            {
                Width = horiz ? 26 : 8,
                Height = horiz ? 8 : 26,
                CornerRadius = new CornerRadius(4),
                Background = StudioBrushes.Panel,
                BorderBrush = StudioBrushes.AccentCyan,
                BorderThickness = new Thickness(1.4)
            };
            AttachEdgeHandleHandlers(pill, edge);
            _edgeHandles[edge] = pill;
            _contentCanvas.Children.Add(pill);
        }

        // 4 corner pin handles
        foreach (var corner in Enum.GetValues<WarpCorner>())
        {
            var halo = new Ellipse
            {
                Width = 24,
                Height = 24,
                Fill = new SolidColorBrush(ColorHelper.FromArgb(40, StudioBrushes.AccentCyanColor.R, StudioBrushes.AccentCyanColor.G, StudioBrushes.AccentCyanColor.B))
            };
            var dot = new Ellipse
            {
                Width = 14,
                Height = 14,
                Fill = StudioBrushes.Panel,
                Stroke = StudioBrushes.AccentCyan,
                StrokeThickness = 2
            };
            var handle = new Grid { Width = 28, Height = 28, Background = new SolidColorBrush(Colors.Transparent) };
            handle.Children.Add(halo);
            handle.Children.Add(dot);
            ToolTipService.SetToolTip(handle, $"{corner.Label()} corner pin — Drag to keystone · Double-click to snap home");
            AttachCornerHandleHandlers(handle, corner);
            _cornerHandles[corner] = handle;
            _contentCanvas.Children.Add(handle);
        }
    }

    private void BuildEdgeBlendModeVisuals()
    {
        var baseBg = new LinearGradientBrush
        {
            StartPoint = new global::Windows.Foundation.Point(0, 0),
            EndPoint = new global::Windows.Foundation.Point(1, 1)
        };
        baseBg.GradientStops.Add(new GradientStop { Color = ColorHelper.FromArgb(255, 28, 49, 77), Offset = 0.0 });
        baseBg.GradientStops.Add(new GradientStop { Color = ColorHelper.FromArgb(255, 20, 31, 54), Offset = 0.5 });
        baseBg.GradientStops.Add(new GradientStop { Color = ColorHelper.FromArgb(255, 48, 31, 50), Offset = 1.0 });

        var previewFrame = new Border
        {
            Width = _frameRect.Width,
            Height = _frameRect.Height,
            CornerRadius = new CornerRadius(4),
            Background = baseBg,
            BorderBrush = StudioBrushes.Border,
            BorderThickness = new Thickness(1),
            IsHitTestVisible = false,
            Child = new StackPanel
            {
                Spacing = 4,
                HorizontalAlignment = HorizontalAlignment.Center,
                VerticalAlignment = VerticalAlignment.Center,
                Children =
                {
                    new TextBlock
                    {
                        Text = GetPreviewHeadline(),
                        FontSize = 13.5,
                        FontWeight = FontWeights.Bold,
                        Foreground = new SolidColorBrush(Colors.White),
                        TextAlignment = TextAlignment.Center,
                        MaxLines = 2
                    },
                    new TextBlock
                    {
                        Text = "Drag any glowing edge handle inward to feather overlap",
                        FontSize = 9.5,
                        Foreground = new SolidColorBrush(ColorHelper.FromArgb(145, 255, 255, 255)),
                        TextAlignment = TextAlignment.Center
                    }
                }
            }
        };
        Canvas.SetLeft(previewFrame, _frameRect.Left);
        Canvas.SetTop(previewFrame, _frameRect.Top);
        _contentCanvas.Children.Add(previewFrame);

        _blendLeftGrad = new Rectangle { Height = _frameRect.Height, IsHitTestVisible = false };
        _blendRightGrad = new Rectangle { Height = _frameRect.Height, IsHitTestVisible = false };
        _blendTopGrad = new Rectangle { Width = _frameRect.Width, IsHitTestVisible = false };
        _blendBottomGrad = new Rectangle { Width = _frameRect.Width, IsHitTestVisible = false };
        _contentCanvas.Children.Add(_blendLeftGrad);
        _contentCanvas.Children.Add(_blendRightGrad);
        _contentCanvas.Children.Add(_blendTopGrad);
        _contentCanvas.Children.Add(_blendBottomGrad);

        foreach (var edge in new[] { WarpEdge.Left, WarpEdge.Right, WarpEdge.Top, WarpEdge.Bottom })
        {
            bool vertical = edge is WarpEdge.Left or WarpEdge.Right;
            var lineRect = new Rectangle
            {
                Width = vertical ? 2 : _frameRect.Width,
                Height = vertical ? _frameRect.Height : 2,
                Fill = StudioBrushes.AccentCoral,
                Opacity = 0.85,
                IsHitTestVisible = false
            };
            var lbl = new TextBlock
            {
                Text = "0%",
                FontSize = 9.5,
                FontWeight = FontWeights.Bold,
                FontFamily = new FontFamily("Consolas"),
                Foreground = new SolidColorBrush(Colors.White)
            };
            var pill = new Border
            {
                Background = StudioBrushes.Panel,
                BorderBrush = StudioBrushes.AccentCoral,
                BorderThickness = new Thickness(1.3),
                CornerRadius = new CornerRadius(99),
                Padding = new Thickness(6, 2, 6, 2),
                HorizontalAlignment = HorizontalAlignment.Center,
                VerticalAlignment = VerticalAlignment.Center,
                Child = lbl
            };
            var handle = new Grid
            {
                Width = vertical ? 40 : Math.Max(40, _frameRect.Width - 28),
                Height = vertical ? Math.Max(40, _frameRect.Height - 28) : 28,
                Background = new SolidColorBrush(Colors.Transparent)
            };
            handle.Children.Add(lineRect);
            handle.Children.Add(pill);
            AttachBlendHandleHandlers(handle, edge);
            _blendHandles[edge] = (handle, lbl);
            _contentCanvas.Children.Add(handle);
        }
    }

    private void BuildLedCropModeVisuals()
    {
        var baseBg = new LinearGradientBrush
        {
            StartPoint = new global::Windows.Foundation.Point(0, 0),
            EndPoint = new global::Windows.Foundation.Point(1, 1)
        };
        baseBg.GradientStops.Add(new GradientStop { Color = ColorHelper.FromArgb(255, 22, 36, 61), Offset = 0.0 });
        baseBg.GradientStops.Add(new GradientStop { Color = ColorHelper.FromArgb(255, 15, 23, 41), Offset = 0.5 });
        baseBg.GradientStops.Add(new GradientStop { Color = ColorHelper.FromArgb(255, 36, 23, 41), Offset = 1.0 });

        var previewFrame = new Border
        {
            Width = _frameRect.Width,
            Height = _frameRect.Height,
            CornerRadius = new CornerRadius(4),
            Background = baseBg,
            IsHitTestVisible = false,
            Child = new TextBlock
            {
                Text = GetPreviewHeadline(),
                FontSize = 13.5,
                FontWeight = FontWeights.Bold,
                Foreground = new SolidColorBrush(ColorHelper.FromArgb(225, 255, 255, 255)),
                HorizontalAlignment = HorizontalAlignment.Center,
                VerticalAlignment = VerticalAlignment.Center,
                TextAlignment = TextAlignment.Center,
                MaxLines = 2
            }
        };
        Canvas.SetLeft(previewFrame, _frameRect.Left);
        Canvas.SetTop(previewFrame, _frameRect.Top);
        _contentCanvas.Children.Add(previewFrame);

        var scrimBrush = new SolidColorBrush(ColorHelper.FromArgb(160, 0, 0, 0));
        _cropTopScrim = new Rectangle { Fill = scrimBrush, IsHitTestVisible = false };
        _cropBottomScrim = new Rectangle { Fill = scrimBrush, IsHitTestVisible = false };
        _cropLeftScrim = new Rectangle { Fill = scrimBrush, IsHitTestVisible = false };
        _cropRightScrim = new Rectangle { Fill = scrimBrush, IsHitTestVisible = false };
        _contentCanvas.Children.Add(_cropTopScrim);
        _contentCanvas.Children.Add(_cropBottomScrim);
        _contentCanvas.Children.Add(_cropLeftScrim);
        _contentCanvas.Children.Add(_cropRightScrim);

        // 3x3 LED cabinet rule-of-thirds lines inside crop
        var gridBrush = new SolidColorBrush(ColorHelper.FromArgb(52, 255, 255, 255));
        for (int i = 0; i < 4; ++i)
        {
            var line = new Line { Stroke = gridBrush, StrokeThickness = 0.8, IsHitTestVisible = false };
            _cropGridLines.Add(line);
            _contentCanvas.Children.Add(line);
        }

        _cropOutline = new Rectangle
        {
            Stroke = StudioBrushes.AccentCyan,
            StrokeThickness = 2,
            IsHitTestVisible = false
        };
        _contentCanvas.Children.Add(_cropOutline);

        _cropInteriorHit = new Rectangle { Fill = new SolidColorBrush(Colors.Transparent) };
        AttachLedCropHandlers(_cropInteriorHit, edge: null, corner: null);
        _contentCanvas.Children.Add(_cropInteriorHit);

        _cropSizeText = new TextBlock
        {
            FontSize = 10.5,
            FontWeight = FontWeights.Bold,
            FontFamily = new FontFamily("Consolas"),
            Foreground = new SolidColorBrush(Colors.White)
        };
        _cropSizeBadge = new Border
        {
            Background = new SolidColorBrush(ColorHelper.FromArgb(170, 0, 0, 0)),
            BorderBrush = StudioBrushes.AccentCyan,
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(99),
            Padding = new Thickness(8, 2, 8, 2),
            IsHitTestVisible = false,
            Child = _cropSizeText
        };
        _contentCanvas.Children.Add(_cropSizeBadge);

        foreach (var edge in Enum.GetValues<WarpEdge>())
        {
            bool horiz = edge is WarpEdge.Top or WarpEdge.Bottom;
            var handle = new Border
            {
                Width = horiz ? 24 : 7,
                Height = horiz ? 7 : 24,
                CornerRadius = new CornerRadius(3),
                Background = StudioBrushes.AccentCyan
            };
            AttachLedCropHandlers(handle, edge: edge, corner: null);
            _cropEdgeHandles[edge] = handle;
            _contentCanvas.Children.Add(handle);
        }

        foreach (var corner in Enum.GetValues<WarpCorner>())
        {
            var handle = new Ellipse
            {
                Width = 14,
                Height = 14,
                Fill = StudioBrushes.Panel,
                Stroke = StudioBrushes.AccentCyan,
                StrokeThickness = 2
            };
            AttachLedCropHandlers(handle, edge: null, corner: corner);
            _cropCornerHandles[corner] = handle;
            _contentCanvas.Children.Add(handle);
        }
    }

    private void UpdateVisualsInPlace()
    {
        UpdateModeTabsVisuals();
        UpdateBottomReadouts();
        DrawSnapGuides();

        if (_frameRect.Width < 10 || _frameRect.Height < 10) return;

        switch (_mode)
        {
            case OutputGeometryMode.Position:
                UpdatePositionVisuals();
                break;
            case OutputGeometryMode.EdgeBlend:
                UpdateEdgeBlendVisuals();
                break;
            case OutputGeometryMode.LedCrop:
                UpdateLedCropVisuals();
                break;
        }
    }

    private void UpdatePositionVisuals()
    {
        if (_warpPolygon is null) return;
        var pTL = StagePoint(_warp.Tl);
        var pTR = StagePoint(_warp.Tr);
        var pBR = StagePoint(_warp.Br);
        var pBL = StagePoint(_warp.Bl);

        _warpPolygon.Points = new PointCollection
        {
            new(pTL.X, pTL.Y),
            new(pTR.X, pTR.Y),
            new(pBR.X, pBR.Y),
            new(pBL.X, pBL.Y)
        };

        // 4x3 bilinear mesh
        int idx = 0;
        for (int i = 1; i <= 3 && idx < _meshLines.Count; ++i, ++idx)
        {
            double u = i / 4.0;
            var a = StagePoint(_warp.BilinearPoint(u, 0));
            var b = StagePoint(_warp.BilinearPoint(u, 1));
            var l = _meshLines[idx];
            l.X1 = a.X; l.Y1 = a.Y; l.X2 = b.X; l.Y2 = b.Y;
            l.Visibility = _showMesh ? Visibility.Visible : Visibility.Collapsed;
        }
        for (int j = 1; j <= 2 && idx < _meshLines.Count; ++j, ++idx)
        {
            double v = j / 3.0;
            var a = StagePoint(_warp.BilinearPoint(0, v));
            var b = StagePoint(_warp.BilinearPoint(1, v));
            var l = _meshLines[idx];
            l.X1 = a.X; l.Y1 = a.Y; l.X2 = b.X; l.Y2 = b.Y;
            l.Visibility = _showMesh ? Visibility.Visible : Visibility.Collapsed;
        }

        if (_quadLabelHost is not null)
        {
            var c = StagePoint(_warp.Centroid);
            double approxW = Math.Clamp(double.Hypot(pTR.X - pTL.X, pTR.Y - pTL.Y) * 0.78, 80, 340);
            _quadLabelHost.Width = approxW;
            Canvas.SetLeft(_quadLabelHost, c.X - approxW * 0.5);
            Canvas.SetTop(_quadLabelHost, c.Y - 22);
        }

        foreach (var kv in _edgeHandles)
        {
            var pt = StagePoint(_warp.EdgeMidpoint(kv.Key));
            Canvas.SetLeft(kv.Value, pt.X - kv.Value.Width * 0.5);
            Canvas.SetTop(kv.Value, pt.Y - kv.Value.Height * 0.5);
        }

        foreach (var kv in _cornerHandles)
        {
            var pt = StagePoint(_warp.CornerPoint(kv.Key));
            Canvas.SetLeft(kv.Value, pt.X - kv.Value.Width * 0.5);
            Canvas.SetTop(kv.Value, pt.Y - kv.Value.Height * 0.5);
        }
    }

    private void UpdateEdgeBlendVisuals()
    {
        if (_blendLeftGrad is null || _blendRightGrad is null || _blendTopGrad is null || _blendBottomGrad is null) return;
        byte lift = (byte)Math.Clamp(Math.Round(_warp.BlackLevelLift * 255.0), 0, 255);

        LinearGradientBrush MakeRamp(global::Windows.Foundation.Point start, global::Windows.Foundation.Point end)
        {
            var brush = new LinearGradientBrush { StartPoint = start, EndPoint = end };
            const int steps = 10;
            for (int i = 0; i <= steps; ++i)
            {
                double t = i / (double)steps;
                double alpha = ScreenWarpModel.EdgeBlendAlpha(t, 1.0, _warp.BlendGamma);
                byte a = (byte)Math.Clamp(Math.Round((1.0 - alpha) * 255.0), 0, 255);
                brush.GradientStops.Add(new GradientStop { Color = ColorHelper.FromArgb(a, lift, lift, lift), Offset = t });
            }
            return brush;
        }

        double lw = _frameRect.Width * _warp.BlendLeft;
        _blendLeftGrad.Width = lw;
        _blendLeftGrad.Fill = MakeRamp(new(0, 0.5), new(1, 0.5));
        Canvas.SetLeft(_blendLeftGrad, _frameRect.Left);
        Canvas.SetTop(_blendLeftGrad, _frameRect.Top);

        double rw = _frameRect.Width * _warp.BlendRight;
        _blendRightGrad.Width = rw;
        _blendRightGrad.Fill = MakeRamp(new(1, 0.5), new(0, 0.5));
        Canvas.SetLeft(_blendRightGrad, _frameRect.Right - rw);
        Canvas.SetTop(_blendRightGrad, _frameRect.Top);

        double th = _frameRect.Height * _warp.BlendTop;
        _blendTopGrad.Height = th;
        _blendTopGrad.Fill = MakeRamp(new(0.5, 0), new(0.5, 1));
        Canvas.SetLeft(_blendTopGrad, _frameRect.Left);
        Canvas.SetTop(_blendTopGrad, _frameRect.Top);

        double bh = _frameRect.Height * _warp.BlendBottom;
        _blendBottomGrad.Height = bh;
        _blendBottomGrad.Fill = MakeRamp(new(0.5, 1), new(0.5, 0));
        Canvas.SetLeft(_blendBottomGrad, _frameRect.Left);
        Canvas.SetTop(_blendBottomGrad, _frameRect.Bottom - bh);

        void PlaceHandle(WarpEdge edge, double cx, double cy, double val)
        {
            if (!_blendHandles.TryGetValue(edge, out var pair)) return;
            Canvas.SetLeft(pair.Handle, cx - pair.Handle.Width * 0.5);
            Canvas.SetTop(pair.Handle, cy - pair.Handle.Height * 0.5);
            pair.Label.Text = $"{(int)Math.Round(val * 100)}%";
        }

        PlaceHandle(WarpEdge.Left, _frameRect.Left + lw, _frameRect.MidY, _warp.BlendLeft);
        PlaceHandle(WarpEdge.Right, _frameRect.Right - rw, _frameRect.MidY, _warp.BlendRight);
        PlaceHandle(WarpEdge.Top, _frameRect.MidX, _frameRect.Top + th, _warp.BlendTop);
        PlaceHandle(WarpEdge.Bottom, _frameRect.MidX, _frameRect.Bottom - bh, _warp.BlendBottom);
    }

    private void UpdateLedCropVisuals()
    {
        if (_cropOutline is null || _cropTopScrim is null || _cropBottomScrim is null
            || _cropLeftScrim is null || _cropRightScrim is null || _cropInteriorHit is null) return;

        var cRect = new Rect2D(
            _frameRect.Left + _frameRect.Width * _warp.LedCropX,
            _frameRect.Top + _frameRect.Height * _warp.LedCropY,
            _frameRect.Width * _warp.LedCropW,
            _frameRect.Height * _warp.LedCropH);

        // 4 outer dimmed scrims
        _cropTopScrim.Width = _frameRect.Width;
        _cropTopScrim.Height = Math.Max(0, cRect.Top - _frameRect.Top);
        Canvas.SetLeft(_cropTopScrim, _frameRect.Left);
        Canvas.SetTop(_cropTopScrim, _frameRect.Top);

        _cropBottomScrim.Width = _frameRect.Width;
        _cropBottomScrim.Height = Math.Max(0, _frameRect.Bottom - cRect.Bottom);
        Canvas.SetLeft(_cropBottomScrim, _frameRect.Left);
        Canvas.SetTop(_cropBottomScrim, cRect.Bottom);

        _cropLeftScrim.Width = Math.Max(0, cRect.Left - _frameRect.Left);
        _cropLeftScrim.Height = Math.Max(0, cRect.Height);
        Canvas.SetLeft(_cropLeftScrim, _frameRect.Left);
        Canvas.SetTop(_cropLeftScrim, cRect.Top);

        _cropRightScrim.Width = Math.Max(0, _frameRect.Right - cRect.Right);
        _cropRightScrim.Height = Math.Max(0, cRect.Height);
        Canvas.SetLeft(_cropRightScrim, cRect.Right);
        Canvas.SetTop(_cropRightScrim, cRect.Top);

        // Active LED slice outline & interior drag box
        _cropOutline.Width = cRect.Width;
        _cropOutline.Height = cRect.Height;
        Canvas.SetLeft(_cropOutline, cRect.Left);
        Canvas.SetTop(_cropOutline, cRect.Top);

        _cropInteriorHit.Width = Math.Max(16, cRect.Width - 16);
        _cropInteriorHit.Height = Math.Max(16, cRect.Height - 16);
        Canvas.SetLeft(_cropInteriorHit, cRect.Left + 8);
        Canvas.SetTop(_cropInteriorHit, cRect.Top + 8);

        if (_cropGridLines.Count == 4)
        {
            for (int i = 0; i < 2; ++i)
            {
                double x = cRect.Left + cRect.Width * (i + 1) / 3.0;
                _cropGridLines[i].X1 = x; _cropGridLines[i].Y1 = cRect.Top;
                _cropGridLines[i].X2 = x; _cropGridLines[i].Y2 = cRect.Bottom;

                double y = cRect.Top + cRect.Height * (i + 1) / 3.0;
                _cropGridLines[i + 2].X1 = cRect.Left; _cropGridLines[i + 2].Y1 = y;
                _cropGridLines[i + 2].X2 = cRect.Right; _cropGridLines[i + 2].Y2 = y;
            }
        }

        if (_cropSizeBadge is not null && _cropSizeText is not null)
        {
            int pxW = (int)Math.Round(_warp.LedCropW * 1920.0);
            int pxH = (int)Math.Round(_warp.LedCropH * 1080.0);
            _cropSizeText.Text = $"{pxW} × {pxH}";
            Canvas.SetLeft(_cropSizeBadge, cRect.MidX - 42);
            Canvas.SetTop(_cropSizeBadge, cRect.MidY - 12);
        }

        void PlaceEdge(WarpEdge e, double x, double y)
        {
            if (!_cropEdgeHandles.TryGetValue(e, out var b)) return;
            Canvas.SetLeft(b, x - b.Width * 0.5);
            Canvas.SetTop(b, y - b.Height * 0.5);
        }
        PlaceEdge(WarpEdge.Top, cRect.MidX, cRect.Top);
        PlaceEdge(WarpEdge.Bottom, cRect.MidX, cRect.Bottom);
        PlaceEdge(WarpEdge.Left, cRect.Left, cRect.MidY);
        PlaceEdge(WarpEdge.Right, cRect.Right, cRect.MidY);

        void PlaceCorner(WarpCorner c, double x, double y)
        {
            if (!_cropCornerHandles.TryGetValue(c, out var el)) return;
            Canvas.SetLeft(el, x - el.Width * 0.5);
            Canvas.SetTop(el, y - el.Height * 0.5);
        }
        PlaceCorner(WarpCorner.TopLeft, cRect.Left, cRect.Top);
        PlaceCorner(WarpCorner.TopRight, cRect.Right, cRect.Top);
        PlaceCorner(WarpCorner.BottomRight, cRect.Right, cRect.Bottom);
        PlaceCorner(WarpCorner.BottomLeft, cRect.Left, cRect.Bottom);
    }

    private void DrawSnapGuides()
    {
        _guidesCanvas.Children.Clear();
        if (_activeGuides.Count == 0 || _frameRect.Width < 10) return;
        double stageW = _stageHost.ActualWidth;
        double stageH = _stageHost.ActualHeight;
        var cyan = StudioBrushes.AccentCyanColor;
        var brush = new SolidColorBrush(ColorHelper.FromArgb(230, cyan.R, cyan.G, cyan.B));

        foreach (var g in _activeGuides)
        {
            var line = new Line
            {
                Stroke = brush,
                StrokeThickness = 1.3,
                StrokeDashArray = new DoubleCollection { 4, 4 }
            };
            if (g.Axis == SnapAxis.Vertical)
            {
                double x = _frameRect.Left + g.Position * _frameRect.Width;
                line.X1 = x; line.Y1 = Math.Max(8, _frameRect.Top - 16);
                line.X2 = x; line.Y2 = Math.Min(stageH - 8, _frameRect.Bottom + 16);
            }
            else
            {
                double y = _frameRect.Top + g.Position * _frameRect.Height;
                line.X1 = Math.Max(8, _frameRect.Left - 16); line.Y1 = y;
                line.X2 = Math.Min(stageW - 8, _frameRect.Right + 16); line.Y2 = y;
            }
            _guidesCanvas.Children.Add(line);
        }
    }

    private void UpdateBottomReadouts()
    {
        _syncingControls = true;
        try
        {
            // Position controls
            double scalePct = Math.Clamp(_warp.AverageScale * 100.0, 40.0, 125.0);
            _scaleSlider.Value = scalePct;
            _scaleReadout.Text = $"{(int)Math.Round(_warp.AverageScale * 100.0)}%";

            foreach (var (corner, txt) in _cornerReadouts)
            {
                var pt = _warp.CornerPoint(corner);
                txt.Text = $"{corner.Label()} {(int)Math.Round(pt.X * 100)},{(int)Math.Round(pt.Y * 100)}";
            }

            var darkFg = new SolidColorBrush(ColorHelper.FromArgb(255, 11, 13, 18));
            foreach (var (preset, btn) in _geomPresetBtns)
            {
                bool match = MatchesGeomPreset(preset);
                btn.Background = match ? StudioBrushes.AccentCyan : StudioBrushes.Canvas;
                btn.Foreground = match ? darkFg : StudioBrushes.TextSecondary;
            }

            // Edge blend controls
            _blendReadouts[WarpEdge.Left].Text = $"L {(int)Math.Round(_warp.BlendLeft * 100)}%";
            _blendReadouts[WarpEdge.Right].Text = $"R {(int)Math.Round(_warp.BlendRight * 100)}%";
            _blendReadouts[WarpEdge.Top].Text = $"T {(int)Math.Round(_warp.BlendTop * 100)}%";
            _blendReadouts[WarpEdge.Bottom].Text = $"B {(int)Math.Round(_warp.BlendBottom * 100)}%";
            _gammaSlider.Value = Math.Clamp(_warp.BlendGamma * 100.0, 50.0, 400.0);
            _gammaReadout.Text = $"{_warp.BlendGamma:0.00}";
            _blackLiftSlider.Value = Math.Clamp(_warp.BlackLevelLift * 100.0, 0.0, 25.0);
            _blackLiftReadout.Text = $"{(int)Math.Round(_warp.BlackLevelLift * 100.0)}%";
            _cinemaMaskToggle.IsOn = _vm.IsMaskEnabled;

            // LED crop controls
            foreach (var (preset, btn) in _cropPresetBtns)
            {
                bool match = MatchesCropPreset(preset);
                btn.Background = match ? StudioBrushes.AccentCyan : StudioBrushes.Canvas;
                btn.Foreground = match ? darkFg : StudioBrushes.TextSecondary;
            }
            int pxX = (int)Math.Round(_warp.LedCropX * 1920.0);
            int pxY = (int)Math.Round(_warp.LedCropY * 1080.0);
            int pxW = (int)Math.Round(_warp.LedCropW * 1920.0);
            int pxH = (int)Math.Round(_warp.LedCropH * 1080.0);
            _cropPixelReadout.Text = $"X {pxX}  Y {pxY}  W {pxW}  H {pxH} px";
        }
        finally
        {
            _syncingControls = false;
        }
    }

    private bool MatchesGeomPreset(GeometryPreset preset)
    {
        var p = preset.Apply(_warp);
        const double eps = 0.004;
        return Math.Abs(_warp.TlX - p.TlX) < eps && Math.Abs(_warp.TlY - p.TlY) < eps
            && Math.Abs(_warp.TrX - p.TrX) < eps && Math.Abs(_warp.TrY - p.TrY) < eps
            && Math.Abs(_warp.BrX - p.BrX) < eps && Math.Abs(_warp.BrY - p.BrY) < eps
            && Math.Abs(_warp.BlX - p.BlX) < eps && Math.Abs(_warp.BlY - p.BlY) < eps;
    }

    private bool MatchesCropPreset(LedCropPreset preset)
    {
        var p = preset.Apply(_warp);
        const double eps = 0.004;
        return Math.Abs(_warp.LedCropX - p.LedCropX) < eps && Math.Abs(_warp.LedCropY - p.LedCropY) < eps
            && Math.Abs(_warp.LedCropW - p.LedCropW) < eps && Math.Abs(_warp.LedCropH - p.LedCropH) < eps;
    }

    // MARK: Pointer Gesture Handlers

    private void BeginDrag(UIElement el, PointerRoutedEventArgs e)
    {
        el.CapturePointer(e.Pointer);
        _dragStartWarp = _warp;
        _dragStartCanvasPoint = e.GetCurrentPoint(_contentCanvas).Position;
        e.Handled = true;
    }

    private void EndDrag(UIElement el, PointerRoutedEventArgs e)
    {
        el.ReleasePointerCapture(e.Pointer);
        if (!_dragStartWarp.HasValue) return;
        _dragStartWarp = null;
        _activeGuides.Clear();
        _dragHudPill.Visibility = Visibility.Collapsed;
        DrawSnapGuides();
        CommitWarpImmediately(_warp);
        e.Handled = true;
    }

    private void ShowDragHud(string text)
    {
        _dragHudText.Text = $"{text}   ·   Shift Fine  ·  Alt Free";
        _dragHudPill.Visibility = Visibility.Visible;
    }

    private void AttachQuadPanHandlers(UIElement el)
    {
        el.PointerPressed += (_, e) => BeginDrag(el, e);
        el.PointerMoved += (_, e) =>
        {
            if (_dragStartWarp is not ScreenWarpModel start) return;
            var pos = e.GetCurrentPoint(_contentCanvas).Position;
            double precision = StudioBrushes.IsShiftDown() ? 0.2 : 1.0;
            bool snapOn = !StudioBrushes.IsAltDown();
            var dNorm = new Size2D(
                (pos.X - _dragStartCanvasPoint.X) * precision / Math.Max(1.0, _frameRect.Width),
                (pos.Y - _dragStartCanvasPoint.Y) * precision / Math.Max(1.0, _frameRect.Height));
            var (next, guides) = ScreenGeometryMath.PanQuad(start, dNorm, snapOn);
            _warp = next;
            _activeGuides.Clear();
            _activeGuides.AddRange(guides);
            int dxPct = (int)Math.Round((_warp.Centroid.X - 0.5) * 100.0);
            int dyPct = (int)Math.Round((_warp.Centroid.Y - 0.5) * 100.0);
            ShowDragHud($"Offset {(dxPct >= 0 ? "+" : "")}{dxPct}%, {(dyPct >= 0 ? "+" : "")}{dyPct}%");
            UpdateVisualsInPlace();
            CommitWarpThrottled(_warp);
            e.Handled = true;
        };
        el.PointerReleased += (_, e) => EndDrag(el, e);
        el.PointerCanceled += (_, e) => EndDrag(el, e);
    }

    private void AttachCornerHandleHandlers(UIElement el, WarpCorner corner)
    {
        el.DoubleTapped += (_, e) =>
        {
            _warp = _warp.WithCorner(corner, corner.HomePoint());
            UpdateVisualsInPlace();
            CommitWarpImmediately(_warp);
            e.Handled = true;
        };
        el.PointerPressed += (_, e) => BeginDrag(el, e);
        el.PointerMoved += (_, e) =>
        {
            if (_dragStartWarp is not ScreenWarpModel start) return;
            var pos = e.GetCurrentPoint(_contentCanvas).Position;
            double precision = StudioBrushes.IsShiftDown() ? 0.2 : 1.0;
            bool snapOn = !StudioBrushes.IsAltDown();
            var startPt = start.CornerPoint(corner);
            var proposed = new Point2D(
                startPt.X + (pos.X - _dragStartCanvasPoint.X) * precision / Math.Max(1.0, _frameRect.Width),
                startPt.Y + (pos.Y - _dragStartCanvasPoint.Y) * precision / Math.Max(1.0, _frameRect.Height));
            var (next, guides) = ScreenGeometryMath.MoveCorner(corner, start, proposed, snapOn);
            _warp = next;
            _activeGuides.Clear();
            _activeGuides.AddRange(guides);
            var curr = _warp.CornerPoint(corner);
            ShowDragHud($"{corner.Label()}  {curr.X * 100:0.0}%, {curr.Y * 100:0.0}%");
            UpdateVisualsInPlace();
            CommitWarpThrottled(_warp);
            e.Handled = true;
        };
        el.PointerReleased += (_, e) => EndDrag(el, e);
        el.PointerCanceled += (_, e) => EndDrag(el, e);
    }

    private void AttachEdgeHandleHandlers(UIElement el, WarpEdge edge)
    {
        el.PointerPressed += (_, e) => BeginDrag(el, e);
        el.PointerMoved += (_, e) =>
        {
            if (_dragStartWarp is not ScreenWarpModel start) return;
            var pos = e.GetCurrentPoint(_contentCanvas).Position;
            double precision = StudioBrushes.IsShiftDown() ? 0.2 : 1.0;
            bool snapOn = !StudioBrushes.IsAltDown();
            var dNorm = new Size2D(
                (pos.X - _dragStartCanvasPoint.X) * precision / Math.Max(1.0, _frameRect.Width),
                (pos.Y - _dragStartCanvasPoint.Y) * precision / Math.Max(1.0, _frameRect.Height));
            var (next, guides) = ScreenGeometryMath.MoveEdge(edge, start, dNorm, snapOn);
            _warp = next;
            _activeGuides.Clear();
            _activeGuides.AddRange(guides);
            var mid = _warp.EdgeMidpoint(edge);
            double pct = (edge is WarpEdge.Top or WarpEdge.Bottom) ? mid.Y * 100.0 : mid.X * 100.0;
            ShowDragHud($"{edge} Edge  {pct:0.0}%");
            UpdateVisualsInPlace();
            CommitWarpThrottled(_warp);
            e.Handled = true;
        };
        el.PointerReleased += (_, e) => EndDrag(el, e);
        el.PointerCanceled += (_, e) => EndDrag(el, e);
    }

    private void AttachBlendHandleHandlers(UIElement el, WarpEdge edge)
    {
        el.PointerPressed += (_, e) => BeginDrag(el, e);
        el.PointerMoved += (_, e) =>
        {
            if (_dragStartWarp is not ScreenWarpModel start) return;
            var pos = e.GetCurrentPoint(_contentCanvas).Position;
            double precision = StudioBrushes.IsShiftDown() ? 0.2 : 1.0;
            bool snapOn = !StudioBrushes.IsAltDown();
            double raw = edge switch
            {
                WarpEdge.Left => start.BlendLeft + (pos.X - _dragStartCanvasPoint.X) * precision / Math.Max(1.0, _frameRect.Width),
                WarpEdge.Right => start.BlendRight - (pos.X - _dragStartCanvasPoint.X) * precision / Math.Max(1.0, _frameRect.Width),
                WarpEdge.Top => start.BlendTop + (pos.Y - _dragStartCanvasPoint.Y) * precision / Math.Max(1.0, _frameRect.Height),
                WarpEdge.Bottom => start.BlendBottom - (pos.Y - _dragStartCanvasPoint.Y) * precision / Math.Max(1.0, _frameRect.Height),
                _ => 0.0
            };
            double snapped = ScreenGeometryMath.SnapBlendWidth(raw, snapOn);
            _warp = edge switch
            {
                WarpEdge.Left => _warp with { BlendLeft = snapped },
                WarpEdge.Right => _warp with { BlendRight = snapped },
                WarpEdge.Top => _warp with { BlendTop = snapped },
                WarpEdge.Bottom => _warp with { BlendBottom = snapped },
                _ => _warp
            };
            ShowDragHud($"{edge} Blend  {snapped * 100:0.0}%");
            UpdateVisualsInPlace();
            CommitWarpThrottled(_warp);
            e.Handled = true;
        };
        el.PointerReleased += (_, e) => EndDrag(el, e);
        el.PointerCanceled += (_, e) => EndDrag(el, e);
    }

    private void AttachLedCropHandlers(UIElement el, WarpEdge? edge, WarpCorner? corner)
    {
        el.PointerPressed += (_, e) => BeginDrag(el, e);
        el.PointerMoved += (_, e) =>
        {
            if (_dragStartWarp is not ScreenWarpModel start) return;
            var pos = e.GetCurrentPoint(_contentCanvas).Position;
            double precision = StudioBrushes.IsShiftDown() ? 0.2 : 1.0;
            bool snapOn = !StudioBrushes.IsAltDown();
            var dNorm = new Size2D(
                (pos.X - _dragStartCanvasPoint.X) * precision / Math.Max(1.0, _frameRect.Width),
                (pos.Y - _dragStartCanvasPoint.Y) * precision / Math.Max(1.0, _frameRect.Height));
            var (next, guides) = ScreenGeometryMath.AdjustLedCrop(start, dNorm, edge: edge, corner: corner, snapEnabled: snapOn);
            _warp = next;
            _activeGuides.Clear();
            _activeGuides.AddRange(guides);
            int pxW = (int)Math.Round(_warp.LedCropW * 1920.0);
            int pxH = (int)Math.Round(_warp.LedCropH * 1080.0);
            int pxX = (int)Math.Round(_warp.LedCropX * 1920.0);
            int pxY = (int)Math.Round(_warp.LedCropY * 1080.0);
            ShowDragHud($"LED {pxW}×{pxH} @ ({pxX}, {pxY})");
            UpdateVisualsInPlace();
            CommitWarpThrottled(_warp);
            e.Handled = true;
        };
        el.PointerReleased += (_, e) => EndDrag(el, e);
        el.PointerCanceled += (_, e) => EndDrag(el, e);
    }

    // MARK: Zero-Lag Coalesced GPU/Core Commit (~40ms during drag + immediate flush on end)

    private void CommitWarpThrottled(ScreenWarpModel candidate)
    {
        long now = Stopwatch.GetTimestamp();
        if (Stopwatch.GetElapsedTime(_lastGpuCommitTimestamp, now).TotalMilliseconds >= 40.0)
        {
            _lastGpuCommitTimestamp = now;
            _vm.ApplyScreenWarp(candidate, _selectedScreenId);
        }
    }

    private void CommitWarpImmediately(ScreenWarpModel candidate)
    {
        _lastGpuCommitTimestamp = Stopwatch.GetTimestamp();
        _vm.ApplyScreenWarp(candidate, _selectedScreenId);
    }
}
