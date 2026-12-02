using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Prezent.CoreInterop;
using Windows.ApplicationModel.DataTransfer;

namespace Prezent.App.Shells;

public sealed partial class ProStudioShell : UserControl
{
    private readonly EngineViewModel _vm;
    private bool _blackout;
    private bool _logo;

    public ProStudioShell(EngineViewModel vm)
    {
        InitializeComponent();
        _vm = vm;
        PlaylistView.ItemsSource = _vm.ScheduleItems;
        SlideGrid.ItemsSource = _vm.SelectedSlides;
        BibleTranslationBox.ItemsSource = _vm.BibleTranslations;
        BibleTranslationBox.SelectedValue = _vm.SelectedBibleTranslation;
        _vm.PropertyChanged += (_, _) => UpdateMonitors();
        UpdateMonitors();
        UpdateScriptureHint();
    }

    private string ActiveBibleAbbrev =>
        (BibleTranslationBox.SelectedValue as string) ?? _vm.SelectedBibleTranslation;

    private void UpdateScriptureHint()
    {
        var abbrev = ActiveBibleAbbrev;
        var lookup = _vm.LookupScripture(abbrev, ScriptureBox.Text);
        if (lookup.HasValue)
        {
            ScriptureHint.Text = $"{lookup.Value.Reference} ({abbrev}) — {lookup.Value.Text}";
        }
        else
        {
            ScriptureHint.Text = $"[{abbrev}] Drag this Scripture card onto the Playlist above, fetch via BYOK API (ESV/NLT/NIV/NASB), or paste/import offline.";
        }
    }

    private void OnBibleTranslationChanged(object sender, SelectionChangedEventArgs e)
    {
        if (BibleTranslationBox.SelectedValue is string abbrev)
        {
            _vm.SelectedBibleTranslation = abbrev;
            UpdateScriptureHint();
        }
    }

    private void OnScriptureQueryChanged(object sender, TextChangedEventArgs e) => UpdateScriptureHint();

    private void UpdateMonitors()
    {
        LiveMonitorText.Text = string.IsNullOrEmpty(_vm.LiveSlideText) ? "(Live Output Clear)" : _vm.LiveSlideText;
    }

    private void OnPlaylistSelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (PlaylistView.SelectedItem is ScheduleItemDto item)
        {
            _vm.SelectScheduleItem(item.ItemId);
        }
    }

    private void OnSlideClicked(object sender, ItemClickEventArgs e)
    {
        if (e.ClickedItem is SlideDto slide)
        {
            _vm.FireSlideLive(slide.ItemId, slide.Index);
        }
    }

    private void OnAddScripture(object sender, RoutedEventArgs e) =>
        _vm.AddScriptureToSchedule(ActiveBibleAbbrev, ScriptureBox.Text);

    private void OnScriptureDragStarting(UIElement sender, DragStartingEventArgs args)
    {
        args.Data.SetText($"prezent-scripture:{ActiveBibleAbbrev}|{ScriptureBox.Text}");
        args.Data.RequestedOperation = DataPackageOperation.Copy;
    }

    private void OnScheduleDragOver(object sender, DragEventArgs e)
    {
        e.AcceptedOperation = DataPackageOperation.Copy;
    }

    private async void OnScheduleDrop(object sender, DragEventArgs e)
    {
        if (!e.DataView.Contains(StandardDataFormats.Text)) return;
        var payload = await e.DataView.GetTextAsync();
        if (payload.StartsWith("prezent-scripture:"))
        {
            var parts = payload["prezent-scripture:".Length..].Split('|', 2);
            if (parts.Length == 2)
            {
                _vm.AddScriptureToSchedule(parts[0], parts[1]);
            }
        }
    }

    private void OnPrevSlide(object sender, RoutedEventArgs e) => _vm.PreviousSlide();
    private void OnNextSlide(object sender, RoutedEventArgs e) => _vm.NextSlide();
    private void OnMacroWorship(object sender, RoutedEventArgs e) => _vm.TriggerMacro("macro_worship_mode");
    private void OnMacroSermon(object sender, RoutedEventArgs e) => _vm.TriggerMacro("macro_sermon_mode");
    private void OnMacroPreService(object sender, RoutedEventArgs e) => _vm.TriggerMacro("macro_preservice");
    private void OnClearAll(object sender, RoutedEventArgs e) => _vm.ClearLayers(PrezentLayerFlags.All);
    private void OnToggleBlackout(object sender, RoutedEventArgs e) { _blackout = !_blackout; _vm.SetBlackout(_blackout); }
    private void OnToggleLogo(object sender, RoutedEventArgs e) { _logo = !_logo; _vm.SetLogo(_logo); }
}
