using Microsoft.UI;
using Microsoft.UI.Text;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Prezent.CoreInterop;

namespace Prezent.App.Dialogs;

/// <summary>
/// Tier 3.4: Custom Stage Display Layout Editor — customize normalized widget rects (Current Slide,
/// Next Slide, Clock, Timer, Notes, Stage Message, Progress Bar). Saves directly to SQLite v5 and
/// updates BOTH the Native HDMI Stage Display and the LAN `/stage` web page live!
/// </summary>
public static class StageLayoutEditorDialog
{
    public static ContentDialog Create(EngineViewModel vm, Action<string> showNotice)
    {
        vm.RefreshStageLayout();
        var draft = vm.StageLayout.Clone();
        int selectedIdx = 0;
        bool suppress = false;

        var nameBox = new TextBox { Header = "Stage Layout Name", Text = draft.Name, Width = 280 };
        var previewCanvas = new Canvas
        {
            Width = 480,
            Height = 270,
            Background = new SolidColorBrush(ColorHelper.FromArgb(255, 7, 10, 15))
        };

        var widgetList = new ListView { Height = 195, SelectionMode = ListViewSelectionMode.Single };
        var visibleToggle = new ToggleSwitch { Header = "Visible", OnContent = "Shown", OffContent = "Hidden" };
        var xSlider = new Slider { Header = "Left X (%)", Minimum = 0, Maximum = 90, StepFrequency = 1 };
        var ySlider = new Slider { Header = "Top Y (%)", Minimum = 0, Maximum = 95, StepFrequency = 1 };
        var wSlider = new Slider { Header = "Width (%)", Minimum = 8, Maximum = 100, StepFrequency = 1 };
        var hSlider = new Slider { Header = "Height (%)", Minimum = 2, Maximum = 100, StepFrequency = 1 };
        var scaleSlider = new Slider { Header = "Font Scale", Minimum = 0.6, Maximum = 2.0, StepFrequency = 0.1 };
        var colorBox = new TextBox { Header = "Color (#RRGGBB)", Width = 140 };

        static global::Windows.UI.Color ParseHex(string hex)
        {
            var s = (hex ?? "#F8FAFC").Trim().TrimStart('#');
            if (s.Length >= 6 &&
                byte.TryParse(s[0..2], System.Globalization.NumberStyles.HexNumber, null, out byte r) &&
                byte.TryParse(s[2..4], System.Globalization.NumberStyles.HexNumber, null, out byte g) &&
                byte.TryParse(s[4..6], System.Globalization.NumberStyles.HexNumber, null, out byte b))
            {
                return ColorHelper.FromArgb(255, r, g, b);
            }
            return ColorHelper.FromArgb(255, 248, 250, 252);
        }

        void RedrawPreview()
        {
            previewCanvas.Children.Clear();
            for (int i = 0; i < draft.Widgets.Count; ++i)
            {
                var w = draft.Widgets[i];
                if (!w.Visible) continue;
                var col = ParseHex(w.ColorHex);
                bool isSel = i == selectedIdx;
                var box = new Border
                {
                    Width = Math.Max(28, w.W * previewCanvas.Width),
                    Height = Math.Max(10, w.H * previewCanvas.Height),
                    Background = new SolidColorBrush(ColorHelper.FromArgb((byte)(isSel ? 65 : 32), col.R, col.G, col.B)),
                    BorderBrush = new SolidColorBrush(isSel ? ColorHelper.FromArgb(255, 34, 211, 238) : col),
                    BorderThickness = new Thickness(isSel ? 2 : 1),
                    CornerRadius = new CornerRadius(4),
                    Padding = new Thickness(4, 2, 4, 2),
                    Child = new TextBlock
                    {
                        Text = w.DisplayTitle.ToUpperInvariant(),
                        FontSize = 9,
                        FontWeight = FontWeights.Bold,
                        Foreground = new SolidColorBrush(col)
                    }
                };
                Canvas.SetLeft(box, w.X * previewCanvas.Width);
                Canvas.SetTop(box, w.Y * previewCanvas.Height);
                previewCanvas.Children.Add(box);
            }
        }

        void RefreshWidgetList()
        {
            suppress = true;
            try
            {
                widgetList.Items.Clear();
                foreach (var w in draft.Widgets)
                {
                    widgetList.Items.Add($"{(w.Visible ? "●" : "○")}  {w.DisplayTitle}");
                }
                if (selectedIdx >= 0 && selectedIdx < draft.Widgets.Count)
                    widgetList.SelectedIndex = selectedIdx;
            }
            finally { suppress = false; }
        }

        void LoadSelectedIntoInspector()
        {
            if (selectedIdx < 0 || selectedIdx >= draft.Widgets.Count) return;
            suppress = true;
            try
            {
                var w = draft.Widgets[selectedIdx];
                visibleToggle.IsOn = w.Visible;
                xSlider.Value = Math.Clamp(Math.Round(w.X * 100.0), 0, 90);
                ySlider.Value = Math.Clamp(Math.Round(w.Y * 100.0), 0, 95);
                wSlider.Value = Math.Clamp(Math.Round(w.W * 100.0), 8, 100);
                hSlider.Value = Math.Clamp(Math.Round(w.H * 100.0), 2, 100);
                scaleSlider.Value = Math.Clamp(w.FontScale, 0.6, 2.0);
                colorBox.Text = w.ColorHex;
            }
            finally { suppress = false; }
            RedrawPreview();
        }

        void SyncInspectorToSelected()
        {
            if (suppress || selectedIdx < 0 || selectedIdx >= draft.Widgets.Count) return;
            var w = draft.Widgets[selectedIdx];
            w.Visible = visibleToggle.IsOn;
            w.X = (float)(xSlider.Value / 100.0);
            w.Y = (float)(ySlider.Value / 100.0);
            w.W = Math.Clamp((float)(wSlider.Value / 100.0), 0.05f, 1.0f - w.X);
            w.H = Math.Clamp((float)(hSlider.Value / 100.0), 0.015f, 1.0f - w.Y);
            w.FontScale = (float)scaleSlider.Value;
            w.ColorHex = colorBox.Text.Trim();
            RefreshWidgetList();
            RedrawPreview();
        }

        widgetList.SelectionChanged += (_, _) =>
        {
            if (suppress) return;
            if (widgetList.SelectedIndex >= 0 && widgetList.SelectedIndex < draft.Widgets.Count)
            {
                selectedIdx = widgetList.SelectedIndex;
                LoadSelectedIntoInspector();
            }
        };
        visibleToggle.Toggled += (_, _) => SyncInspectorToSelected();
        xSlider.ValueChanged += (_, _) => SyncInspectorToSelected();
        ySlider.ValueChanged += (_, _) => SyncInspectorToSelected();
        wSlider.ValueChanged += (_, _) => SyncInspectorToSelected();
        hSlider.ValueChanged += (_, _) => SyncInspectorToSelected();
        scaleSlider.ValueChanged += (_, _) => SyncInspectorToSelected();
        colorBox.TextChanged += (_, _) => SyncInspectorToSelected();

        var leftPane = new StackPanel { Spacing = 8 };
        leftPane.Children.Add(nameBox);
        leftPane.Children.Add(new Border
        {
            BorderBrush = new SolidColorBrush(ColorHelper.FromArgb(255, 51, 65, 85)),
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(8),
            Child = previewCanvas
        });
        leftPane.Children.Add(new TextBlock
        {
            Text = "Saved changes drive BOTH your Native HDMI Stage Display and LAN /stage web views live.",
            FontSize = 11,
            Opacity = 0.8,
            TextWrapping = TextWrapping.Wrap,
            Width = 480
        });

        var rightPane = new StackPanel { Spacing = 6, Width = 250 };
        rightPane.Children.Add(new TextBlock { Text = "STAGE WIDGETS", FontSize = 10.5, FontWeight = FontWeights.SemiBold, Opacity = 0.7 });
        rightPane.Children.Add(widgetList);
        rightPane.Children.Add(visibleToggle);
        rightPane.Children.Add(xSlider);
        rightPane.Children.Add(ySlider);
        rightPane.Children.Add(wSlider);
        rightPane.Children.Add(hSlider);
        rightPane.Children.Add(scaleSlider);
        rightPane.Children.Add(colorBox);

        var root = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 16 };
        root.Children.Add(leftPane);
        root.Children.Add(new ScrollViewer { Height = 420, Content = rightPane });

        RefreshWidgetList();
        LoadSelectedIntoInspector();

        var dlg = new ContentDialog
        {
            Title = "Custom Stage Display Layout Editor",
            PrimaryButtonText = "Save & Apply Live",
            SecondaryButtonText = "Reset Default",
            CloseButtonText = "Cancel",
            DefaultButton = ContentDialogButton.Primary,
            Content = root
        };
        dlg.Resources["ContentDialogMaxWidth"] = 820.0;

        dlg.PrimaryButtonClick += (_, _) =>
        {
            draft.Name = string.IsNullOrWhiteSpace(nameBox.Text) ? "Custom Stage Layout" : nameBox.Text.Trim();
            if (vm.SaveStageLayout(draft))
            {
                showNotice("Saved Stage Display layout (HDMI + /stage updated)");
            }
        };
        dlg.SecondaryButtonClick += (_, args) =>
        {
            args.Cancel = true;
            vm.ResetStageLayoutToDefault();
            draft = vm.StageLayout.Clone();
            nameBox.Text = draft.Name;
            selectedIdx = 0;
            RefreshWidgetList();
            LoadSelectedIntoInspector();
            showNotice("Reset Stage Display layout to default");
        };

        return dlg;
    }
}
