using System.Runtime.InteropServices.WindowsRuntime;
using Microsoft.UI.Text;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using Prezent.CoreInterop;

namespace Prezent.App.Dialogs;

public static class ThemeDesignerDialog
{
    public static ContentDialog Create(EngineViewModel vm, Action<string> showNotice)
    {
        vm.RefreshThemesAndFonts();

        var draft = vm.ThemeConfigs.FirstOrDefault(t => t.Id == vm.SelectedItemThemeId)?.Clone()
                    ?? vm.ThemeConfigs.FirstOrDefault()?.Clone()
                    ?? new ThemeConfigDto();

        bool suppressSync = false;
        const uint PreviewW = 640;
        const uint PreviewH = 360;
        var previewBmp = new WriteableBitmap((int)PreviewW, (int)PreviewH);
        var previewImage = new Image
        {
            Source = previewBmp,
            Stretch = Stretch.Uniform,
            Height = 250
        };

        var statusLabel = new TextBlock
        {
            FontSize = 11,
            Foreground = new SolidColorBrush(Microsoft.UI.ColorHelper.FromArgb(255, 34, 211, 238)),
            VerticalAlignment = VerticalAlignment.Center
        };

        var sampleBox = new TextBox
        {
            Header = "Preview Lyrics",
            AcceptsReturn = true,
            TextWrapping = TextWrapping.Wrap,
            Height = 62,
            Text = "Amazing grace, how sweet the sound\nThat saved a wretch like me"
        };

        var copyrightPreviewCheck = new CheckBox
        {
            Content = "Preview CCLI / Copyright Footer",
            IsChecked = true
        };

        void RefreshPreview()
        {
            var cc = vm.GetCopyrightConfig();
            var lic = string.IsNullOrWhiteSpace(cc.CcliLicenseNumber) ? "1234567" : cc.CcliLicenseNumber;
            var copyText = copyrightPreviewCheck.IsChecked == true
                ? $"\"Amazing Grace\" — John Newton\nPublic Domain  •  CCLI Song #22025  •  CCLI License #{lic}"
                : "";
            var rgba = vm.RenderThemePreviewRgba(draft, sampleBox.Text, copyText, PreviewW, PreviewH);
            if (rgba is null || rgba.Length != (int)(PreviewW * PreviewH * 4)) return;

            // WinUI WriteableBitmap expects BGRA8 premultiplied byte order; swap R and B safely.
            var bgra = new byte[rgba.Length];
            for (int i = 0; i < rgba.Length; i += 4)
            {
                bgra[i + 0] = rgba[i + 2];
                bgra[i + 1] = rgba[i + 1];
                bgra[i + 2] = rgba[i + 0];
                bgra[i + 3] = rgba[i + 3];
            }
            using var stream = previewBmp.PixelBuffer.AsStream();
            stream.Position = 0;
            stream.Write(bgra, 0, bgra.Length);
            previewBmp.Invalidate();
        }

        // Left Rail: Saved Themes List
        var themesList = new ListView
        {
            SelectionMode = ListViewSelectionMode.Single,
            Height = 250,
            DisplayMemberPath = nameof(ThemeConfigDto.Name),
            ItemsSource = vm.ThemeConfigs
        };

        // Right Inspector Controls
        var nameBox = new TextBox { Header = "Theme Name", PlaceholderText = "e.g. Sanctuary Bold" };

        var layoutBox = new ComboBox { Header = "Layout Style", HorizontalAlignment = HorizontalAlignment.Stretch };
        layoutBox.Items.Add("Full-Screen");
        layoutBox.Items.Add("Lower-Third");
        layoutBox.Items.Add("Scripture");

        var transparentToggle = new ToggleSwitch { Header = "Transparent Background (Alpha / NDI)", OnContent = "Transparent", OffContent = "Opaque" };

        var fontBox = new ComboBox { Header = "Font Family", HorizontalAlignment = HorizontalAlignment.Stretch, ItemsSource = vm.AvailableFonts };

        var weightBox = new ComboBox { Header = "Font Weight", HorizontalAlignment = HorizontalAlignment.Stretch };
        weightBox.Items.Add("Regular (400)");
        weightBox.Items.Add("SemiBold (600)");
        weightBox.Items.Add("Bold (700)");

        var alignBox = new ComboBox { Header = "Horizontal Align", HorizontalAlignment = HorizontalAlignment.Stretch };
        alignBox.Items.Add("Left");
        alignBox.Items.Add("Center");
        alignBox.Items.Add("Right");

        var valignBox = new ComboBox { Header = "Vertical Align", HorizontalAlignment = HorizontalAlignment.Stretch };
        valignBox.Items.Add("Top");
        valignBox.Items.Add("Middle");
        valignBox.Items.Add("Bottom");

        var sizeSlider = new Slider { Header = "Font Size (% height)", Minimum = 2.5, Maximum = 14.0, StepFrequency = 0.2 };
        var spacingSlider = new Slider { Header = "Line Spacing", Minimum = 0.95, Maximum = 2.1, StepFrequency = 0.05 };
        var uppercaseToggle = new ToggleSwitch { Header = "ALL CAPS Lyrics", OnContent = "Uppercase", OffContent = "Normal" };

        var textColorBox = new TextBox { Header = "Text Color (#RRGGBB)", PlaceholderText = "#F8FAFC" };
        var outlineSlider = new Slider { Header = "Stroke Outline Width (px)", Minimum = 0.0, Maximum = 10.0, StepFrequency = 0.5 };
        var outlineColorBox = new TextBox { Header = "Outline Color (#RRGGBB)", PlaceholderText = "#000000" };
        var secondarySizeSlider = new Slider { Header = "Bilingual Secondary Size (% height)", Minimum = 2.0, Maximum = 10.0, StepFrequency = 0.2 };
        var secondaryColorBox = new TextBox { Header = "Bilingual Secondary Color (#RRGGBB)", PlaceholderText = "#67E8F9" };

        var shadowToggle = new ToggleSwitch { Header = "Drop Shadow", OnContent = "On", OffContent = "Off" };
        var shadowXSlider = new Slider { Header = "Shadow Offset X", Minimum = -12, Maximum = 12, StepFrequency = 1 };
        var shadowYSlider = new Slider { Header = "Shadow Offset Y", Minimum = -12, Maximum = 12, StepFrequency = 1 };
        var scrimColorBox = new TextBox { Header = "Scrim Bar Color (#RRGGBBAA)", PlaceholderText = "#00000000" };
        var bgColorBox = new TextBox { Header = "Slide Backdrop Color (#RRGGBB)", PlaceholderText = "#0B0D12" };

        var boxXSlider = new Slider { Header = "Text Box Left (%)", Minimum = 0, Maximum = 60, StepFrequency = 1 };
        var boxYSlider = new Slider { Header = "Text Box Top (%)", Minimum = 0, Maximum = 80, StepFrequency = 1 };
        var boxWSlider = new Slider { Header = "Text Box Width (%)", Minimum = 20, Maximum = 100, StepFrequency = 1 };
        var boxHSlider = new Slider { Header = "Text Box Height (%)", Minimum = 12, Maximum = 100, StepFrequency = 1 };

        var deleteBtn = new Button { Content = "Delete" };

        void LoadDraftIntoControls()
        {
            suppressSync = true;
            try
            {
                nameBox.Text = draft.Name;
                layoutBox.SelectedIndex = Math.Clamp((int)draft.LayoutStyle, 0, 2);
                transparentToggle.IsOn = draft.TransparentBg;
                fontBox.SelectedItem = vm.AvailableFonts.Contains(draft.FontFamily) ? draft.FontFamily : vm.AvailableFonts.FirstOrDefault();
                weightBox.SelectedIndex = draft.FontWeight <= 450 ? 0 : (draft.FontWeight <= 650 ? 1 : 2);
                alignBox.SelectedIndex = Math.Clamp((int)draft.TextAlign, 0, 2);
                valignBox.SelectedIndex = Math.Clamp((int)draft.VerticalAlign, 0, 2);
                sizeSlider.Value = Math.Clamp(draft.FontSizeRatio * 100.0, 2.5, 14.0);
                spacingSlider.Value = Math.Clamp(draft.LineSpacingRatio, 0.95, 2.1);
                uppercaseToggle.IsOn = draft.Uppercase;
                textColorBox.Text = draft.TextColor;
                outlineSlider.Value = Math.Clamp(draft.OutlineWidth, 0.0, 10.0);
                outlineColorBox.Text = draft.OutlineColor;
                secondarySizeSlider.Value = Math.Clamp(draft.SecondaryFontSizeRatio * 100.0, 2.0, 10.0);
                secondaryColorBox.Text = string.IsNullOrWhiteSpace(draft.SecondaryTextColor) ? "#67E8F9" : draft.SecondaryTextColor;
                shadowToggle.IsOn = draft.DrawShadow;
                shadowXSlider.Value = Math.Clamp(draft.ShadowOffsetX, -12, 12);
                shadowYSlider.Value = Math.Clamp(draft.ShadowOffsetY, -12, 12);
                scrimColorBox.Text = draft.ScrimColor;
                bgColorBox.Text = draft.BackgroundColor;
                boxXSlider.Value = Math.Clamp(Math.Round(draft.BoxX * 100.0), 0, 60);
                boxYSlider.Value = Math.Clamp(Math.Round(draft.BoxY * 100.0), 0, 80);
                boxWSlider.Value = Math.Clamp(Math.Round(draft.BoxW * 100.0), 20, 100);
                boxHSlider.Value = Math.Clamp(Math.Round(draft.BoxH * 100.0), 12, 100);
                deleteBtn.IsEnabled = !string.IsNullOrEmpty(draft.Id) && !draft.IsSystemTheme;
            }
            finally
            {
                suppressSync = false;
            }
            RefreshPreview();
        }

        void SyncControlsToDraft()
        {
            if (suppressSync) return;
            draft.Name = nameBox.Text;
            draft.LayoutStyle = (PrezentThemeLayoutStyle)Math.Clamp(layoutBox.SelectedIndex, 0, 2);
            draft.TransparentBg = transparentToggle.IsOn;
            draft.FontFamily = (fontBox.SelectedItem as string) ?? "System Sans";
            draft.FontWeight = weightBox.SelectedIndex switch { 0 => 400, 1 => 600, _ => 700 };
            draft.TextAlign = (PrezentTextAlign)Math.Clamp(alignBox.SelectedIndex, 0, 2);
            draft.VerticalAlign = (PrezentVerticalAlign)Math.Clamp(valignBox.SelectedIndex, 0, 2);
            draft.FontSizeRatio = (float)(sizeSlider.Value / 100.0);
            draft.LineSpacingRatio = (float)spacingSlider.Value;
            draft.Uppercase = uppercaseToggle.IsOn;
            draft.TextColor = textColorBox.Text.Trim();
            draft.OutlineWidth = (float)outlineSlider.Value;
            draft.OutlineColor = outlineColorBox.Text.Trim();
            draft.SecondaryFontSizeRatio = (float)(secondarySizeSlider.Value / 100.0);
            draft.SecondaryTextColor = string.IsNullOrWhiteSpace(secondaryColorBox.Text) ? "#67E8F9" : secondaryColorBox.Text.Trim();
            draft.DrawShadow = shadowToggle.IsOn;
            draft.ShadowOffsetX = (float)shadowXSlider.Value;
            draft.ShadowOffsetY = (float)shadowYSlider.Value;
            draft.ScrimColor = scrimColorBox.Text.Trim();
            draft.BackgroundColor = bgColorBox.Text.Trim();
            draft.BoxX = (float)(boxXSlider.Value / 100.0);
            draft.BoxY = (float)(boxYSlider.Value / 100.0);
            draft.BoxW = Math.Clamp((float)(boxWSlider.Value / 100.0), 0.15f, 1.0f - draft.BoxX);
            draft.BoxH = Math.Clamp((float)(boxHSlider.Value / 100.0), 0.10f, 1.0f - draft.BoxY);
            RefreshPreview();
        }

        themesList.SelectionChanged += (_, _) =>
        {
            if (themesList.SelectedItem is ThemeConfigDto chosen)
            {
                draft = chosen.Clone();
                statusLabel.Text = "";
                LoadDraftIntoControls();
            }
        };

        nameBox.TextChanged += (_, _) => SyncControlsToDraft();
        layoutBox.SelectionChanged += (_, _) => SyncControlsToDraft();
        transparentToggle.Toggled += (_, _) => SyncControlsToDraft();
        fontBox.SelectionChanged += (_, _) => SyncControlsToDraft();
        weightBox.SelectionChanged += (_, _) => SyncControlsToDraft();
        alignBox.SelectionChanged += (_, _) => SyncControlsToDraft();
        valignBox.SelectionChanged += (_, _) => SyncControlsToDraft();
        sizeSlider.ValueChanged += (_, _) => SyncControlsToDraft();
        spacingSlider.ValueChanged += (_, _) => SyncControlsToDraft();
        uppercaseToggle.Toggled += (_, _) => SyncControlsToDraft();
        textColorBox.TextChanged += (_, _) => SyncControlsToDraft();
        outlineSlider.ValueChanged += (_, _) => SyncControlsToDraft();
        outlineColorBox.TextChanged += (_, _) => SyncControlsToDraft();
        secondarySizeSlider.ValueChanged += (_, _) => SyncControlsToDraft();
        secondaryColorBox.TextChanged += (_, _) => SyncControlsToDraft();
        shadowToggle.Toggled += (_, _) => SyncControlsToDraft();
        shadowXSlider.ValueChanged += (_, _) => SyncControlsToDraft();
        shadowYSlider.ValueChanged += (_, _) => SyncControlsToDraft();
        scrimColorBox.TextChanged += (_, _) => SyncControlsToDraft();
        bgColorBox.TextChanged += (_, _) => SyncControlsToDraft();
        boxXSlider.ValueChanged += (_, _) => SyncControlsToDraft();
        boxYSlider.ValueChanged += (_, _) => SyncControlsToDraft();
        boxWSlider.ValueChanged += (_, _) => SyncControlsToDraft();
        boxHSlider.ValueChanged += (_, _) => SyncControlsToDraft();
        sampleBox.TextChanged += (_, _) => RefreshPreview();
        copyrightPreviewCheck.Checked += (_, _) => RefreshPreview();
        copyrightPreviewCheck.Unchecked += (_, _) => RefreshPreview();

        string? SaveDraft()
        {
            if (string.IsNullOrWhiteSpace(draft.Name)) draft.Name = "Untitled Theme";
            var id = vm.SaveThemeConfig(draft);
            if (!string.IsNullOrEmpty(id))
            {
                draft.Id = id;
                deleteBtn.IsEnabled = !draft.IsSystemTheme;
                statusLabel.Text = $"Saved “{draft.Name}”";
                showNotice($"Saved theme “{draft.Name}”");
            }
            return id;
        }

        var newBtn = new Button { Content = "+ New" };
        newBtn.Click += (_, _) =>
        {
            draft = new ThemeConfigDto { Name = $"Custom Theme {vm.ThemeConfigs.Count + 1}" };
            statusLabel.Text = "New unsaved theme";
            LoadDraftIntoControls();
        };

        var dupBtn = new Button { Content = "Duplicate" };
        dupBtn.Click += (_, _) =>
        {
            draft = draft.Clone();
            draft.Id = "";
            draft.Name = $"{draft.Name} Copy";
            statusLabel.Text = "Duplicated — click Save Theme";
            LoadDraftIntoControls();
        };

        deleteBtn.Click += (_, _) =>
        {
            if (!string.IsNullOrEmpty(draft.Id) && !draft.IsSystemTheme && vm.DeleteThemeConfig(draft.Id))
            {
                draft = vm.ThemeConfigs.FirstOrDefault()?.Clone() ?? new ThemeConfigDto();
                statusLabel.Text = "Deleted theme";
                LoadDraftIntoControls();
            }
        };

        var presetBoldBtn = new Button { Content = "Modern Bold", HorizontalAlignment = HorizontalAlignment.Stretch };
        presetBoldBtn.Click += (_, _) =>
        {
            draft.LayoutStyle = PrezentThemeLayoutStyle.Fullscreen;
            draft.FontWeight = 700; draft.FontSizeRatio = 0.068f; draft.Uppercase = true;
            draft.TextAlign = PrezentTextAlign.Center; draft.VerticalAlign = PrezentVerticalAlign.Middle;
            draft.BoxX = 0.08f; draft.BoxY = 0.14f; draft.BoxW = 0.84f; draft.BoxH = 0.72f;
            draft.TextColor = "#F8FAFC"; draft.OutlineWidth = 0f; draft.ScrimColor = "#00000000"; draft.TransparentBg = false;
            LoadDraftIntoControls();
        };

        var presetOutlineBtn = new Button { Content = "High-Contrast Outline", HorizontalAlignment = HorizontalAlignment.Stretch };
        presetOutlineBtn.Click += (_, _) =>
        {
            draft.LayoutStyle = PrezentThemeLayoutStyle.Fullscreen;
            draft.FontWeight = 700; draft.FontSizeRatio = 0.066f; draft.Uppercase = false;
            draft.TextColor = "#FFFFFF"; draft.OutlineColor = "#000000"; draft.OutlineWidth = 3.5f;
            draft.DrawShadow = true; draft.ScrimColor = "#00000000"; draft.TransparentBg = false;
            LoadDraftIntoControls();
        };

        var presetLowerThirdBtn = new Button { Content = "Broadcast Lower-Third", HorizontalAlignment = HorizontalAlignment.Stretch };
        presetLowerThirdBtn.Click += (_, _) =>
        {
            draft.LayoutStyle = PrezentThemeLayoutStyle.LowerThird;
            draft.FontWeight = 700; draft.FontSizeRatio = 0.042f; draft.Uppercase = false;
            draft.BoxX = 0.06f; draft.BoxY = 0.76f; draft.BoxW = 0.88f; draft.BoxH = 0.20f;
            draft.TextColor = "#F8FAFC"; draft.ScrimColor = "#0B0D12DC"; draft.TransparentBg = true;
            LoadDraftIntoControls();
        };

        var leftRail = new StackPanel { Spacing = 8, Width = 195 };
        leftRail.Children.Add(new TextBlock { Text = "SAVED THEMES", FontSize = 11, FontWeight = FontWeights.SemiBold, Opacity = 0.7 });
        leftRail.Children.Add(themesList);
        var crudRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 4 };
        crudRow.Children.Add(newBtn);
        crudRow.Children.Add(dupBtn);
        crudRow.Children.Add(deleteBtn);
        leftRail.Children.Add(crudRow);
        leftRail.Children.Add(new TextBlock { Text = "QUICK PRESETS", FontSize = 10, FontWeight = FontWeights.SemiBold, Opacity = 0.7, Margin = new Thickness(0, 6, 0, 0) });
        leftRail.Children.Add(presetBoldBtn);
        leftRail.Children.Add(presetOutlineBtn);
        leftRail.Children.Add(presetLowerThirdBtn);

        var centerBoxBtn = new Button { Content = "Center Box" };
        centerBoxBtn.Click += (_, _) =>
        {
            draft.BoxX = Math.Max(0f, (1f - draft.BoxW) * 0.5f);
            draft.BoxY = Math.Max(0f, (1f - draft.BoxH) * 0.5f);
            LoadDraftIntoControls();
        };

        var applySongBtn = new Button { Content = "Apply to Song", IsEnabled = !string.IsNullOrEmpty(vm.SelectedItemId) };
        applySongBtn.Click += (_, _) =>
        {
            var id = SaveDraft();
            if (!string.IsNullOrEmpty(id) && !string.IsNullOrEmpty(vm.SelectedItemId))
            {
                vm.ApplyThemeToItem(vm.SelectedItemId, id);
                statusLabel.Text = "Applied to current song";
                showNotice($"Applied theme “{draft.Name}” to current song");
            }
        };

        var applyScheduleBtn = new Button { Content = "Apply to Schedule" };
        applyScheduleBtn.Click += (_, _) =>
        {
            var id = SaveDraft();
            if (!string.IsNullOrEmpty(id))
            {
                vm.ApplyThemeToSchedule(id);
                statusLabel.Text = "Applied to whole schedule";
                showNotice($"Applied theme “{draft.Name}” to entire schedule");
            }
        };

        var saveBtn = new Button { Content = "Save Theme" };
        saveBtn.Click += (_, _) => SaveDraft();

        var actionRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        actionRow.Children.Add(applySongBtn);
        actionRow.Children.Add(applyScheduleBtn);
        actionRow.Children.Add(saveBtn);
        actionRow.Children.Add(centerBoxBtn);

        var centerPane = new StackPanel { Spacing = 8 };
        centerPane.Children.Add(new Border
        {
            CornerRadius = new CornerRadius(8),
            BorderThickness = new Thickness(1),
            BorderBrush = new SolidColorBrush(Microsoft.UI.ColorHelper.FromArgb(255, 51, 65, 85)),
            Child = previewImage
        });
        centerPane.Children.Add(copyrightPreviewCheck);
        centerPane.Children.Add(sampleBox);
        centerPane.Children.Add(actionRow);
        centerPane.Children.Add(statusLabel);

        var inspectorStack = new StackPanel { Spacing = 8, Width = 285, Padding = new Thickness(0, 0, 12, 0) };
        inspectorStack.Children.Add(nameBox);
        inspectorStack.Children.Add(layoutBox);
        inspectorStack.Children.Add(transparentToggle);
        inspectorStack.Children.Add(fontBox);
        inspectorStack.Children.Add(weightBox);
        inspectorStack.Children.Add(sizeSlider);
        inspectorStack.Children.Add(spacingSlider);
        inspectorStack.Children.Add(alignBox);
        inspectorStack.Children.Add(valignBox);
        inspectorStack.Children.Add(uppercaseToggle);
        inspectorStack.Children.Add(textColorBox);
        inspectorStack.Children.Add(outlineSlider);
        inspectorStack.Children.Add(outlineColorBox);
        inspectorStack.Children.Add(secondarySizeSlider);
        inspectorStack.Children.Add(secondaryColorBox);
        inspectorStack.Children.Add(shadowToggle);
        inspectorStack.Children.Add(shadowXSlider);
        inspectorStack.Children.Add(shadowYSlider);
        inspectorStack.Children.Add(scrimColorBox);
        inspectorStack.Children.Add(bgColorBox);
        inspectorStack.Children.Add(boxXSlider);
        inspectorStack.Children.Add(boxYSlider);
        inspectorStack.Children.Add(boxWSlider);
        inspectorStack.Children.Add(boxHSlider);

        var rootGrid = new Grid { ColumnSpacing = 14, Width = 980, Height = 560 };
        rootGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(200) });
        rootGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        rootGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(300) });

        Grid.SetColumn(leftRail, 0);
        Grid.SetColumn(centerPane, 1);
        var inspectorScroll = new ScrollViewer { Content = inspectorStack };
        Grid.SetColumn(inspectorScroll, 2);

        rootGrid.Children.Add(leftRail);
        rootGrid.Children.Add(centerPane);
        rootGrid.Children.Add(inspectorScroll);

        LoadDraftIntoControls();

        var dlg = new ContentDialog
        {
            Title = "Visual Theme & Slide Designer (HarfBuzz + FreeType Live Preview)",
            CloseButtonText = "Done",
            Content = rootGrid
        };
        dlg.Resources["ContentDialogMaxWidth"] = 1080.0;
        dlg.Resources["ContentDialogMaxHeight"] = 760.0;
        return dlg;
    }
}
