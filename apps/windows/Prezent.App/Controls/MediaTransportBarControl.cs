using Microsoft.UI;
using Microsoft.UI.Text;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Controls.Primitives;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media;
using Prezent.CoreInterop;

namespace Prezent.App.Controls;

/// <summary>
/// Sleek Operate-mode video playback transport bar (Windows WinUI 3), matching macOS MediaTransportBarView 1:1.
/// Automatically appears beneath the Live Monitor whenever a video (Foreground clip or Background loop) is active.
/// </summary>
public sealed class MediaTransportBarControl : UserControl
{
    private readonly EngineViewModel _vm;

    private readonly Border _modePill;
    private readonly TextBlock _modePillText;
    private readonly TextBlock _fileNameText;
    private readonly TextBlock _timecodeText;
    private readonly Slider _scrubSlider;
    private readonly Button _playPauseBtn;
    private readonly FontIcon _playPauseIcon;
    private readonly ToggleButton _loopBtn;
    private readonly Button _muteBtn;
    private readonly FontIcon _muteIcon;
    private readonly Slider _volumeSlider;
    private readonly TextBlock _trimBadge;
    private readonly MenuFlyoutItem _endClearItem;
    private readonly MenuFlyoutItem _endHoldItem;
    private readonly MenuFlyoutItem _endNextItem;

    private bool _syncingControls;
    private bool _isScrubbing;

    public MediaTransportBarControl(EngineViewModel vm)
    {
        _vm = vm;
        Visibility = Visibility.Collapsed;

        // Top row: FG/BG pill + filename + tabular timecode
        _modePillText = new TextBlock
        {
            Text = "BG",
            FontSize = 9.5,
            FontWeight = FontWeights.Bold,
            FontFamily = new FontFamily("Consolas"),
            Foreground = new SolidColorBrush(ColorHelper.FromArgb(255, 11, 13, 18))
        };
        _modePill = new Border
        {
            CornerRadius = new CornerRadius(4),
            Padding = new Thickness(5, 1.5, 5, 1.5),
            VerticalAlignment = VerticalAlignment.Center,
            Background = ResBrush("PrismCyanBrush", ColorHelper.FromArgb(255, 34, 211, 238)),
            Child = _modePillText
        };

        _fileNameText = new TextBlock
        {
            Text = "",
            FontSize = 11.5,
            FontWeight = FontWeights.SemiBold,
            TextTrimming = TextTrimming.CharacterEllipsis,
            VerticalAlignment = VerticalAlignment.Center,
            Foreground = ResBrush("BoothTextPrimaryBrush", ColorHelper.FromArgb(255, 244, 246, 250))
        };

        _timecodeText = new TextBlock
        {
            Text = "00:00 / 00:00",
            FontSize = 10.5,
            FontFamily = new FontFamily("Consolas"),
            Foreground = ResBrush("BoothTextSecondaryBrush", ColorHelper.FromArgb(255, 148, 163, 184)),
            VerticalAlignment = VerticalAlignment.Center
        };

        var topRow = new Grid { ColumnSpacing = 6 };
        topRow.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        topRow.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        topRow.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        Grid.SetColumn(_modePill, 0);
        Grid.SetColumn(_fileNameText, 1);
        Grid.SetColumn(_timecodeText, 2);
        topRow.Children.Add(_modePill);
        topRow.Children.Add(_fileNameText);
        topRow.Children.Add(_timecodeText);

        // Scrub slider (drag-safe against 3 Hz telemetry refresh)
        _scrubSlider = new Slider
        {
            Minimum = 0,
            Maximum = 1,
            StepFrequency = 0.05,
            IsThumbToolTipEnabled = false,
            Margin = new Thickness(0, -4, 0, -4)
        };
        _scrubSlider.AddHandler(UIElement.PointerPressedEvent, new PointerEventHandler((_, _) => _isScrubbing = true), true);
        _scrubSlider.AddHandler(UIElement.PointerReleasedEvent, new PointerEventHandler((_, _) => CommitScrub()), true);
        _scrubSlider.AddHandler(UIElement.PointerCaptureLostEvent, new PointerEventHandler((_, _) => CommitScrub()), true);
        _scrubSlider.ValueChanged += (_, e) =>
        {
            if (_syncingControls) return;
            if (_isScrubbing)
            {
                var dur = Math.Max(0.0, _vm.MediaTransport.DurationSec);
                _timecodeText.Text = $"{FormatTime(e.NewValue)} / {FormatTime(dur)}";
            }
            else
            {
                _vm.MediaSeek(e.NewValue);
            }
        };

        // Transport controls row
        _playPauseIcon = new FontIcon { Glyph = "\uE768", FontSize = 11 };
        _playPauseBtn = new Button
        {
            Content = _playPauseIcon,
            Padding = new Thickness(8, 4, 8, 4),
            CornerRadius = new CornerRadius(5)
        };
        ToolTipService.SetToolTip(_playPauseBtn, "Play / Pause Video");
        _playPauseBtn.Click += (_, _) => _vm.MediaTogglePlayPause();

        var restartBtn = new Button
        {
            Content = new FontIcon { Glyph = "\uE892", FontSize = 11 },
            Padding = new Thickness(6, 4, 6, 4),
            CornerRadius = new CornerRadius(5)
        };
        ToolTipService.SetToolTip(restartBtn, "Restart from Trim In");
        restartBtn.Click += (_, _) => _vm.MediaRestart();

        var back10Btn = new Button
        {
            Content = "-10s",
            FontSize = 10.5,
            Padding = new Thickness(6, 3, 6, 3),
            CornerRadius = new CornerRadius(5)
        };
        ToolTipService.SetToolTip(back10Btn, "Skip Back 10 Seconds");
        back10Btn.Click += (_, _) => _vm.MediaStep(-10.0);

        var fwd10Btn = new Button
        {
            Content = "+10s",
            FontSize = 10.5,
            Padding = new Thickness(6, 3, 6, 3),
            CornerRadius = new CornerRadius(5)
        };
        ToolTipService.SetToolTip(fwd10Btn, "Skip Forward 10 Seconds");
        fwd10Btn.Click += (_, _) => _vm.MediaStep(10.0);

        _loopBtn = new ToggleButton
        {
            Content = new FontIcon { Glyph = "\uE8EE", FontSize = 11 },
            Padding = new Thickness(6, 4, 6, 4),
            CornerRadius = new CornerRadius(5)
        };
        ToolTipService.SetToolTip(_loopBtn, "Toggle Loop Playback");
        _loopBtn.Click += (_, _) =>
        {
            if (!_syncingControls) _vm.MediaSetLoop(_loopBtn.IsChecked == true);
        };

        _muteIcon = new FontIcon { Glyph = "\uE74F", FontSize = 11 };
        _muteBtn = new Button
        {
            Content = _muteIcon,
            Padding = new Thickness(6, 4, 6, 4),
            CornerRadius = new CornerRadius(5)
        };
        ToolTipService.SetToolTip(_muteBtn, "Mute / Unmute Video Audio");
        _muteBtn.Click += (_, _) => _vm.MediaSetMuted(!_vm.MediaTransport.IsMuted);

        _volumeSlider = new Slider
        {
            Minimum = 0,
            Maximum = 100,
            Width = 62,
            VerticalAlignment = VerticalAlignment.Center,
            IsThumbToolTipEnabled = false
        };
        ToolTipService.SetToolTip(_volumeSlider, "Video Audio Volume");
        _volumeSlider.ValueChanged += (_, e) =>
        {
            if (_syncingControls) return;
            _vm.MediaSetVolume((float)(e.NewValue / 100.0));
            if (_vm.MediaTransport.IsMuted && e.NewValue > 0)
            {
                _vm.MediaSetMuted(false);
            }
        };

        // End Action & Trim Flyout
        _endClearItem = new MenuFlyoutItem { Text = "End Action: Clear Media Layer" };
        _endClearItem.Click += (_, _) => _vm.MediaSetEndAction(PrezentMediaEndAction.Clear);
        _endHoldItem = new MenuFlyoutItem { Text = "End Action: Hold Last Frame" };
        _endHoldItem.Click += (_, _) => _vm.MediaSetEndAction(PrezentMediaEndAction.Hold);
        _endNextItem = new MenuFlyoutItem { Text = "End Action: Advance to Next Slide" };
        _endNextItem.Click += (_, _) => _vm.MediaSetEndAction(PrezentMediaEndAction.NextSlide);

        var setInItem = new MenuFlyoutItem { Text = "Set Trim In Here" };
        setInItem.Click += (_, _) =>
        {
            var tr = _vm.MediaTransport;
            _vm.MediaSetTrim(tr.PositionSec, tr.TrimOutSec);
        };
        var setOutItem = new MenuFlyoutItem { Text = "Set Trim Out Here" };
        setOutItem.Click += (_, _) =>
        {
            var tr = _vm.MediaTransport;
            _vm.MediaSetTrim(tr.TrimInSec, tr.PositionSec);
        };
        var clearTrimItem = new MenuFlyoutItem { Text = "Reset Trim Points" };
        clearTrimItem.Click += (_, _) => _vm.MediaSetTrim(0.0, 0.0);

        var optionsFlyout = new MenuFlyout();
        optionsFlyout.Items.Add(_endClearItem);
        optionsFlyout.Items.Add(_endHoldItem);
        optionsFlyout.Items.Add(_endNextItem);
        optionsFlyout.Items.Add(new MenuFlyoutSeparator());
        optionsFlyout.Items.Add(setInItem);
        optionsFlyout.Items.Add(setOutItem);
        optionsFlyout.Items.Add(clearTrimItem);

        var moreBtn = new Button
        {
            Content = new FontIcon { Glyph = "\uE712", FontSize = 11 },
            Padding = new Thickness(6, 4, 6, 4),
            CornerRadius = new CornerRadius(5),
            Flyout = optionsFlyout
        };
        ToolTipService.SetToolTip(moreBtn, "End Action & Trim In/Out");

        var leftControls = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 4, VerticalAlignment = VerticalAlignment.Center };
        leftControls.Children.Add(_playPauseBtn);
        leftControls.Children.Add(restartBtn);
        leftControls.Children.Add(back10Btn);
        leftControls.Children.Add(fwd10Btn);
        leftControls.Children.Add(_loopBtn);

        var rightControls = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 4, VerticalAlignment = VerticalAlignment.Center };
        rightControls.Children.Add(_muteBtn);
        rightControls.Children.Add(_volumeSlider);
        rightControls.Children.Add(moreBtn);

        var controlsRow = new Grid { ColumnSpacing = 4 };
        controlsRow.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        controlsRow.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        controlsRow.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        Grid.SetColumn(leftControls, 0);
        Grid.SetColumn(rightControls, 2);
        controlsRow.Children.Add(leftControls);
        controlsRow.Children.Add(rightControls);

        _trimBadge = new TextBlock
        {
            Text = "",
            FontSize = 10,
            FontFamily = new FontFamily("Consolas"),
            Foreground = ResBrush("BoothTextSecondaryBrush", ColorHelper.FromArgb(255, 148, 163, 184)),
            Visibility = Visibility.Collapsed
        };

        var rootStack = new StackPanel { Spacing = 5 };
        rootStack.Children.Add(topRow);
        rootStack.Children.Add(_scrubSlider);
        rootStack.Children.Add(controlsRow);
        rootStack.Children.Add(_trimBadge);

        Content = new Border
        {
            Background = ResBrush("BoothCanvasBrush", ColorHelper.FromArgb(255, 11, 13, 18)),
            BorderBrush = ResBrush("BoothBorderBrush", ColorHelper.FromArgb(255, 37, 44, 61)),
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(7),
            Padding = new Thickness(9, 7, 9, 7),
            Child = rootStack
        };

        _vm.PropertyChanged += (_, args) =>
        {
            if (args.PropertyName is nameof(EngineViewModel.MediaTransport) or nameof(EngineViewModel.ActiveMediaPath))
            {
                RefreshFromViewModel();
            }
        };

        RefreshFromViewModel();
    }

    private void CommitScrub()
    {
        if (!_isScrubbing) return;
        _isScrubbing = false;
        _vm.MediaSeek(_scrubSlider.Value);
    }

    public void RefreshFromViewModel()
    {
        var tr = _vm.MediaTransport;
        bool visible = tr.HasMedia && tr.IsVideo;
        Visibility = visible ? Visibility.Visible : Visibility.Collapsed;
        if (!visible) return;

        _syncingControls = true;
        try
        {
            _modePillText.Text = tr.IsForeground ? "FG" : "BG";
            _modePill.Background = tr.IsForeground
                ? ResBrush("PrismCoralBrush", ColorHelper.FromArgb(255, 251, 146, 60))
                : ResBrush("PrismCyanBrush", ColorHelper.FromArgb(255, 34, 211, 238));

            _fileNameText.Text = string.IsNullOrEmpty(tr.MediaPath) ? "Video Media" : Path.GetFileName(tr.MediaPath);

            double dur = Math.Max(0.0, tr.DurationSec);
            double pos = Math.Clamp(tr.PositionSec, 0.0, Math.Max(dur, tr.PositionSec));
            if (!_isScrubbing)
            {
                _scrubSlider.Maximum = Math.Max(1.0, dur);
                _scrubSlider.Value = Math.Clamp(pos, 0.0, _scrubSlider.Maximum);
                _timecodeText.Text = $"{FormatTime(pos)} / {FormatTime(dur)}";
            }

            _playPauseIcon.Glyph = tr.IsPlaying ? "\uE769" : "\uE768"; // Pause : Play
            _playPauseBtn.Background = tr.IsPlaying
                ? ResBrush("PrismCoralBrush", ColorHelper.FromArgb(255, 251, 146, 60))
                : ResBrush("PrismCyanBrush", ColorHelper.FromArgb(255, 34, 211, 238));
            _playPauseBtn.Foreground = new SolidColorBrush(ColorHelper.FromArgb(255, 11, 13, 18));

            _loopBtn.IsChecked = tr.IsLooping;
            _muteIcon.Glyph = tr.IsMuted ? "\uE74F" : "\uE767"; // Mute : Volume
            _volumeSlider.Value = Math.Round(tr.Volume * 100.0);

            _endClearItem.Text = (tr.EndAction == PrezentMediaEndAction.Clear ? "✓ " : "   ") + "End Action: Clear Media Layer";
            _endHoldItem.Text = (tr.EndAction == PrezentMediaEndAction.Hold ? "✓ " : "   ") + "End Action: Hold Last Frame";
            _endNextItem.Text = (tr.EndAction == PrezentMediaEndAction.NextSlide ? "✓ " : "   ") + "End Action: Advance to Next Slide";

            if (tr.TrimInSec > 0.05 || tr.TrimOutSec > 0.05)
            {
                var outStr = tr.TrimOutSec > 0.05 ? FormatTime(tr.TrimOutSec) : "End";
                var endStr = tr.EndAction switch
                {
                    PrezentMediaEndAction.Clear => "Clear",
                    PrezentMediaEndAction.NextSlide => "Next Slide",
                    _ => "Hold"
                };
                _trimBadge.Text = $"Trim {FormatTime(tr.TrimInSec)} → {outStr} · End: {endStr}";
                _trimBadge.Visibility = Visibility.Visible;
            }
            else if (tr.IsForeground)
            {
                var endStr = tr.EndAction switch
                {
                    PrezentMediaEndAction.Clear => "Clear Layer",
                    PrezentMediaEndAction.NextSlide => "Advance Next Slide",
                    _ => "Hold Last Frame"
                };
                _trimBadge.Text = $"Foreground · On End: {endStr}";
                _trimBadge.Visibility = Visibility.Visible;
            }
            else
            {
                _trimBadge.Visibility = Visibility.Collapsed;
            }
        }
        finally
        {
            _syncingControls = false;
        }
    }

    private static string FormatTime(double seconds)
    {
        if (!double.IsFinite(seconds) || seconds < 0) seconds = 0;
        int total = (int)Math.Floor(seconds);
        int mins = total / 60;
        int secs = total % 60;
        return $"{mins:D2}:{secs:D2}";
    }

    private static Brush ResBrush(string key, global::Windows.UI.Color fallback) =>
        Application.Current.Resources.TryGetValue(key, out var obj) && obj is Brush b
            ? b
            : new SolidColorBrush(fallback);
}
