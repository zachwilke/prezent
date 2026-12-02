using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Prezent.CoreInterop;
using Windows.ApplicationModel.DataTransfer;

namespace Prezent.App.Shells;

public sealed partial class ClassicScheduleShell : UserControl
{
    private readonly EngineViewModel _vm;
    private bool _blackout;
    private bool _logo;
    public bool AdvanceScheduleAfterGoLive { get; set; }

    public ClassicScheduleShell(EngineViewModel vm)
    {
        InitializeComponent();
        _vm = vm;
        ScheduleView.ItemsSource = _vm.ScheduleItems;
        PreviewSlidesList.ItemsSource = _vm.SelectedSlides;
        LiveSlidesList.ItemsSource = _vm.LiveSlides;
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
            ScriptureHint.Text = $"[{abbrev}] Drag this Scripture card directly onto the Schedule pane above, or fetch via BYOK API (ESV/NLT/NIV/NASB).";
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
        PreviewMonitorText.Text = string.IsNullOrEmpty(_vm.PreviewSlideText) ? "Select an item in Schedule to preview" : _vm.PreviewSlideText;
        LiveMonitorText.Text = string.IsNullOrEmpty(_vm.LiveSlideText) ? "(Live Output Clear)" : _vm.LiveSlideText;
    }

    private void OnScheduleSelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (ScheduleView.SelectedItem is ScheduleItemDto item)
        {
            _vm.SelectScheduleItem(item.ItemId);
        }
    }

    private void OnPreviewSlideClicked(object sender, ItemClickEventArgs e)
    {
        if (e.ClickedItem is SlideDto slide)
        {
            _vm.HandleSlideClick(slide.ItemId, slide.Index);
        }
    }

    private void OnLiveSlideClicked(object sender, ItemClickEventArgs e)
    {
        if (e.ClickedItem is SlideDto slide)
        {
            _vm.FireSlideLive(slide.ItemId, slide.Index);
        }
    }

    private void OnGoLive(object sender, RoutedEventArgs e)
    {
        var stagedId = _vm.SelectedItemId;
        _vm.GoLiveFromPreview();
        if (AdvanceScheduleAfterGoLive)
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
    private void OnAddScripture(object sender, RoutedEventArgs e) => _vm.AddScriptureToSchedule(ActiveBibleAbbrev, ScriptureBox.Text);

    private void OnScriptureDragStarting(UIElement sender, DragStartingEventArgs args)
    {
        args.Data.SetText($"prezent-scripture:{ActiveBibleAbbrev}|{ScriptureBox.Text}");
        args.Data.RequestedOperation = DataPackageOperation.Copy;
    }

    private void OnScheduleDragOver(object sender, DragEventArgs e) => e.AcceptedOperation = DataPackageOperation.Copy;

    private async void OnScheduleDrop(object sender, DragEventArgs e)
    {
        if (!e.DataView.Contains(StandardDataFormats.Text)) return;
        var payload = await e.DataView.GetTextAsync();
        if (payload.StartsWith("prezent-scripture:"))
        {
            var parts = payload["prezent-scripture:".Length..].Split('|', 2);
            if (parts.Length == 2) _vm.AddScriptureToSchedule(parts[0], parts[1]);
        }
    }

    private void OnClearSlide(object sender, RoutedEventArgs e) => _vm.ClearLayers(PrezentLayerFlags.Slide);
    private void OnToggleBlackout(object sender, RoutedEventArgs e) { _blackout = !_blackout; _vm.SetBlackout(_blackout); }
    private void OnToggleLogo(object sender, RoutedEventArgs e) { _logo = !_logo; _vm.SetLogo(_logo); }
}
