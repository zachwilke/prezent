using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Prezent.App.Shells;
using Prezent.CoreInterop;

namespace Prezent.App;

public sealed partial class MainWindow : Window
{
    private readonly EngineViewModel _vm;
    private readonly ProStudioShell _studioShell;
    private readonly ClassicScheduleShell _classicShell;

    public MainWindow()
    {
        InitializeComponent();

        var appData = Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
            "Prezent");
        Directory.CreateDirectory(appData);
        var dbPath = Path.Combine(appData, "prezent.sqlite3");

        _vm = new EngineViewModel(dbPath, enableGpuRenderer: true);
        _studioShell = new ProStudioShell(_vm);
        _classicShell = new ClassicScheduleShell(_vm);

        WorkspaceShellHost.Content = _vm.WorkspaceMode == PrezentWorkspaceMode.Classic
            ? _classicShell
            : _studioShell;

        UpdateGpuBadge();
        Closed += (_, _) => _vm.Dispose();
    }

    private void UpdateGpuBadge()
    {
        var gpu = _vm.ActiveGpu;
        GpuStatusButton.Content = gpu is not null
            ? $"GPU: {gpu.Vendor} • {gpu.Name} ({gpu.Backend})"
            : "GPU: Direct3D 11";
    }

    private async void OnOpenGpuSelector(object sender, RoutedEventArgs e)
    {
        _vm.RefreshGpuAdapters();
        var combo = new ComboBox { Width = 440 };
        foreach (var adp in _vm.GpuAdapters)
        {
            var mem = adp.IsUnifiedMemory ? $"{adp.SharedMemoryMb} MB Shared" : $"{adp.DedicatedVramMb} MB VRAM";
            var tag = adp.IsHardwareAccelerated ? "HW" : "SW";
            combo.Items.Add($"[{tag}] {adp.Vendor} — {adp.Name} ({mem})");
        }
        if (_vm.ActiveGpu is not null && _vm.ActiveGpu.AdapterIndex >= 0 && _vm.ActiveGpu.AdapterIndex < combo.Items.Count)
        {
            combo.SelectedIndex = _vm.ActiveGpu.AdapterIndex;
        }

        var g = _vm.ActiveGpu;
        var details = new TextBlock
        {
            Text = g is not null
                ? $"Family: {g.GpuFamily}\nHardware Decode/Encode (DXVA/NVDEC/VCN/QSV): {(g.SupportsHwVideoDecode ? "Enabled" : "Unavailable")}\nZero-Copy NV12 Shader: {(g.SupportsNv12ZeroCopy ? "Enabled" : "Unavailable")}  •  HAP BC1/BC3 GPU Textures: {(g.SupportsBcHapTextures ? "Enabled" : "Unavailable")}"
                : "No GPU adapter detected.",
            TextWrapping = TextWrapping.Wrap,
            FontSize = 12
        };

        var stack = new StackPanel { Spacing = 10 };
        stack.Children.Add(details);
        stack.Children.Add(new TextBlock { Text = "Select Active Graphics Adapter (NVIDIA / AMD / Intel):", FontWeight = Microsoft.UI.Text.FontWeights.SemiBold, FontSize = 12 });
        stack.Children.Add(combo);

        var dlg = new ContentDialog
        {
            XamlRoot = Content.XamlRoot,
            Title = "GPU Hardware Acceleration",
            Content = stack,
            PrimaryButtonText = "Apply GPU",
            CloseButtonText = "Close",
            DefaultButton = ContentDialogButton.Primary
        };
        if (await dlg.ShowAsync() == ContentDialogResult.Primary && combo.SelectedIndex >= 0)
        {
            _vm.SelectGpuAdapter(combo.SelectedIndex);
            UpdateGpuBadge();
        }
    }

    private void OnStudioModeChecked(object sender, RoutedEventArgs e)
    {
        if (_vm is null) return;
        _vm.SetWorkspaceMode(PrezentWorkspaceMode.Studio);
        WorkspaceShellHost.Content = _studioShell;
    }

    private void OnClassicModeChecked(object sender, RoutedEventArgs e)
    {
        if (_vm is null) return;
        _vm.SetWorkspaceMode(PrezentWorkspaceMode.Classic);
        WorkspaceShellHost.Content = _classicShell;
    }

    private void OnToggleAudienceOutput(object sender, RoutedEventArgs e)
    {
        _vm.ToggleAudienceOutput();
        AudienceOutputButton.Content = _vm.IsAudienceOutputOpen
            ? "Close Audience Output"
            : "Audience Fullscreen (D3D11)";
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
            Title = "URL Lyric Importer & Lyric Editor",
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
