using Microsoft.UI;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using Prezent.App.Controls;
using Prezent.CoreInterop;
using Windows.ApplicationModel.DataTransfer;
using Windows.Storage;

namespace Prezent.App.Shells;

public sealed partial class ClassicScheduleShell : UserControl
{
    private const uint MonitorPreviewW = 480;
    private const uint MonitorPreviewH = 270;
    private readonly EngineViewModel _vm;
    private readonly MediaTransportBarControl _mediaTransportBar;
    private readonly WriteableBitmap _previewMonitorBitmap = new((int)MonitorPreviewW, (int)MonitorPreviewH);
    private readonly WriteableBitmap _liveMonitorBitmap = new((int)MonitorPreviewW, (int)MonitorPreviewH);
    private string _lastPreviewRenderKey = "";
    private string _lastLiveRenderKey = "";
    private int _draggedScheduleIndex = -1;
    private readonly SolidColorBrush _dropHighlightBrush = new(ColorHelper.FromArgb(255, 34, 211, 238));
    public bool AdvanceScheduleAfterGoLive { get; set; }

    public Action? SaveScheduleRequested { get; set; }
    public Action? SaveScheduleAsRequested { get; set; }
    public Action? ExportScheduleBundleRequested { get; set; }
    public Action? OpenScheduleRequested { get; set; }
    public Action? ImportScheduleRequested { get; set; }
    public Action? ClearScheduleRequested { get; set; }
    public Action<SlideDto>? QuickEditSlideRequested { get; set; }
    public Action<string, SongArrangementDto?>? EditArrangementRequested { get; set; }
    public Action? PickForegroundVideoRequested { get; set; }

    public ClassicScheduleShell(EngineViewModel vm)
    {
        _vm = vm;   // before InitializeComponent: handlers wired in XAML can fire while it runs
        InitializeComponent();
        _mediaTransportBar = new MediaTransportBarControl(_vm);
        MediaTransportHost.Content = _mediaTransportBar;
        PreviewMonitorImage.Source = _previewMonitorBitmap;
        LiveMonitorImage.Source = _liveMonitorBitmap;
        ScheduleView.ItemsSource = _vm.ScheduleItems;
        PreviewSlidesList.ItemsSource = _vm.SelectedSlides;
        LiveSlidesList.ItemsSource = _vm.LiveSlides;
        BibleTranslationBox.ItemsSource = _vm.BibleTranslations;
        BibleTranslationBox.SelectedValue = _vm.SelectedBibleTranslation;
        _vm.PropertyChanged += (_, _) => UpdateMonitors();
        UpdateMonitors();
        UpdateScriptureHint();

        // Wire interactive splitters so every Classic section is cleanly resizable
        PanelSplitterHelper.AttachColumnSplitter(ScheduleSplitter, ScheduleCol, 160, 460, 240, inverted: false, referenceFrame: ClassicRootGrid);
        PanelSplitterHelper.AttachColumnSplitter(DeckSplitter, PreviewCol, 240, 900, 420, inverted: false, referenceFrame: ClassicRootGrid);
        PanelSplitterHelper.AttachRowSplitter(PreviewMonitorSplitter, PreviewMonitorRow, 96, 380, 170, inverted: false, referenceFrame: ClassicRootGrid);
        PanelSplitterHelper.AttachRowSplitter(LiveMonitorSplitter, LiveMonitorRow, 96, 380, 170, inverted: false, referenceFrame: ClassicRootGrid);
        PanelSplitterHelper.AttachRowSplitter(BottomSplitter, BottomResourceRow, 128, 620, 240, inverted: true, referenceFrame: ClassicRootGrid);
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

    private void OnScriptureQueryChanged(AutoSuggestBox sender, AutoSuggestBoxTextChangedEventArgs args)
    {
        if (args.Reason == AutoSuggestionBoxTextChangeReason.UserInput)
        {
            sender.ItemsSource = _vm.SuggestScripture(ActiveBibleAbbrev, sender.Text, 12);
        }
        UpdateScriptureHint();
    }

    private void OnScriptureSuggestionChosen(AutoSuggestBox sender, AutoSuggestBoxSuggestionChosenEventArgs args)
    {
        if (args.SelectedItem is ScriptureSuggestionDto suggestion)
        {
            sender.Text = suggestion.Completion;
            if (suggestion.Kind == PrezentScriptureSuggestionKind.Book)
            {
                sender.ItemsSource = _vm.SuggestScripture(ActiveBibleAbbrev, sender.Text, 12);
            }
            UpdateScriptureHint();
        }
    }

    private void OnScriptureQuerySubmitted(AutoSuggestBox sender, AutoSuggestBoxQuerySubmittedEventArgs args)
    {
        if (args.ChosenSuggestion is ScriptureSuggestionDto chosen)
        {
            sender.Text = chosen.Completion;
            if (chosen.Kind == PrezentScriptureSuggestionKind.Book)
            {
                sender.ItemsSource = _vm.SuggestScripture(ActiveBibleAbbrev, sender.Text, 12);
                UpdateScriptureHint();
                return;
            }
            _vm.AddScriptureToSchedule(chosen.BibleAbbrev, chosen.DisplayRef);
            UpdateScriptureHint();
            return;
        }
        _vm.AddScriptureToSchedule(ActiveBibleAbbrev, sender.Text);
    }

    private void UpdateMonitors()
    {
        var prevKey = $"{_vm.SelectedItemId}|{_vm.PreviewSlideText}|{_vm.SelectedItemThemeId}";
        bool prevRendered = false;
        if (!string.IsNullOrEmpty(_vm.PreviewSlideText))
        {
            if (prevKey != _lastPreviewRenderKey)
            {
                var rgba = _vm.RenderScreenPreviewRgba("screen_main", isPreviewDeck: true, MonitorPreviewW, MonitorPreviewH);
                if (RgbaBitmapHelper.UploadRgba(_previewMonitorBitmap, rgba, (int)MonitorPreviewW, (int)MonitorPreviewH))
                {
                    _lastPreviewRenderKey = prevKey;
                    prevRendered = true;
                }
            }
            else if (!string.IsNullOrEmpty(_lastPreviewRenderKey))
            {
                prevRendered = true;
            }
        }
        else
        {
            _lastPreviewRenderKey = "";
        }

        PreviewMonitorImage.Visibility = prevRendered ? Visibility.Visible : Visibility.Collapsed;
        PreviewMonitorText.Visibility = prevRendered ? Visibility.Collapsed : Visibility.Visible;
        if (!prevRendered)
            PreviewMonitorText.Text = string.IsNullOrEmpty(_vm.PreviewSlideText) ? "Select an item in Schedule to preview" : _vm.PreviewSlideText;

        var liveKey = $"{_vm.LiveItemId}|{_vm.LiveSlideIndex}|{_vm.LiveSlideText}|{_vm.IsBlackout}|{_vm.IsLogoActive}|{_vm.ActiveMediaPath}|{_vm.SelectedItemThemeId}";
        bool liveRendered = false;
        if (!_vm.IsBlackout && !_vm.IsLogoActive)
        {
            if (liveKey != _lastLiveRenderKey)
            {
                var rgba = _vm.RenderScreenPreviewRgba("screen_main", isPreviewDeck: false, MonitorPreviewW, MonitorPreviewH);
                if (RgbaBitmapHelper.UploadRgba(_liveMonitorBitmap, rgba, (int)MonitorPreviewW, (int)MonitorPreviewH))
                {
                    _lastLiveRenderKey = liveKey;
                    liveRendered = true;
                }
            }
            else if (!string.IsNullOrEmpty(_lastLiveRenderKey))
            {
                liveRendered = true;
            }
        }
        else
        {
            _lastLiveRenderKey = "";
        }

        if (liveRendered)
        {
            LiveMonitorImage.Visibility = Visibility.Visible;
            LiveMonitorText.Visibility = Visibility.Collapsed;
        }
        else
        {
            LiveMonitorImage.Visibility = Visibility.Collapsed;
            LiveMonitorText.Visibility = Visibility.Visible;
            if (_vm.IsBlackout)
                LiveMonitorText.Text = "[BLACKOUT ACTIVE — Audience Output is Black]";
            else if (_vm.IsLogoActive)
                LiveMonitorText.Text = "[LOGO ACTIVE — Showing Logo on Audience Output]";
            else
                LiveMonitorText.Text = string.IsNullOrEmpty(_vm.LiveSlideText) ? "(No slide text is live)" : _vm.LiveSlideText;
        }

        if (_vm.LiveAutoAdvanceSeconds > 0)
        {
            AutoAdvanceBadge.Text = $"AUTO-NEXT {_vm.LiveAutoAdvanceSeconds}s";
            AutoAdvanceBadge.Visibility = Visibility.Visible;
        }
        else
        {
            AutoAdvanceBadge.Text = "";
            AutoAdvanceBadge.Visibility = Visibility.Collapsed;
        }

        if (!string.IsNullOrEmpty(_vm.CurrentScheduleFilePath))
        {
            ScheduleFileBadge.Text = $"· {Path.GetFileNameWithoutExtension(_vm.CurrentScheduleFilePath)}";
            ScheduleFileBadge.Visibility = Visibility.Visible;
        }
        else
        {
            ScheduleFileBadge.Text = "";
            ScheduleFileBadge.Visibility = Visibility.Collapsed;
        }
    }

    private void OnSaveScheduleClick(object sender, RoutedEventArgs e) => SaveScheduleRequested?.Invoke();
    private void OnSaveScheduleAsClick(object sender, RoutedEventArgs e) => SaveScheduleAsRequested?.Invoke();
    private void OnExportScheduleBundleClick(object sender, RoutedEventArgs e) => ExportScheduleBundleRequested?.Invoke();
    private void OnOpenScheduleClick(object sender, RoutedEventArgs e) => OpenScheduleRequested?.Invoke();
    private void OnImportScheduleClick(object sender, RoutedEventArgs e) => ImportScheduleRequested?.Invoke();
    private void OnClearScheduleClick(object sender, RoutedEventArgs e) => ClearScheduleRequested?.Invoke();

    private void OnEditArrangementClick(object sender, RoutedEventArgs e)
    {
        if (string.IsNullOrEmpty(_vm.SelectedItemId)) return;
        var active = _vm.SelectedItemArrangements.FirstOrDefault(a => a.Id == _vm.ActiveArrangementId);
        EditArrangementRequested?.Invoke(_vm.SelectedItemId, active);
    }

    private void OnQuickEditPreviewClick(object sender, RoutedEventArgs e)
    {
        if (PreviewSlidesList.SelectedItem is SlideDto sel)
        {
            QuickEditSlideRequested?.Invoke(sel);
        }
        else if (_vm.SelectedSlides.Count > 0)
        {
            QuickEditSlideRequested?.Invoke(_vm.SelectedSlides[0]);
        }
    }

    private void OnSlideContextFireLive(object sender, RoutedEventArgs e)
    {
        if ((sender as FrameworkElement)?.DataContext is SlideDto sl) _vm.FireSlideLive(sl.ItemId, sl.Index);
    }

    private void OnSlideContextQuickEdit(object sender, RoutedEventArgs e)
    {
        if ((sender as FrameworkElement)?.DataContext is SlideDto sl) QuickEditSlideRequested?.Invoke(sl);
    }

    private void OnSlideContextInsertAfter(object sender, RoutedEventArgs e)
    {
        if ((sender as FrameworkElement)?.DataContext is SlideDto sl)
            _vm.InsertSlide(sl.ItemId, sl.ResolvedMasterIndex + 1, sl.GroupLabel, sl.GroupColorHex, "", "");
    }

    private void OnSlideContextDelete(object sender, RoutedEventArgs e)
    {
        if ((sender as FrameworkElement)?.DataContext is SlideDto sl)
            _vm.DeleteSlide(sl.ItemId, sl.ResolvedMasterIndex);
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

    private int FindScheduleRowIndex(ScheduleItemDto item)
    {
        for (int i = 0; i < _vm.ScheduleItems.Count; i++)
        {
            if (ReferenceEquals(_vm.ScheduleItems[i], item)) return i;
        }
        return _vm.ScheduleItems.IndexOf(item);
    }

    private static int GetDropInsertionIndex(ListView listView, DragEventArgs e)
    {
        int count = listView.Items.Count;
        for (int i = 0; i < count; i++)
        {
            if (listView.ContainerFromIndex(i) is ListViewItem container && container.ActualHeight > 0)
            {
                var pos = e.GetPosition(container);
                if (pos.Y < container.ActualHeight * 0.5) return i;
                if (pos.Y <= container.ActualHeight) return i + 1;
            }
        }
        return count;
    }

    private void OnScriptureDragStarting(UIElement sender, DragStartingEventArgs args)
    {
        args.Data.SetText($"prezent-scripture:{ActiveBibleAbbrev}|{ScriptureBox.Text}");
        args.Data.RequestedOperation = DataPackageOperation.Copy;
    }

    private void OnScheduleDragItemsStarting(object sender, DragItemsStartingEventArgs e)
    {
        if (e.Items.FirstOrDefault() is ScheduleItemDto item)
        {
            _draggedScheduleIndex = FindScheduleRowIndex(item);
            e.Data.RequestedOperation = DataPackageOperation.Move;
            e.Data.SetText($"prezent-schedule:{_draggedScheduleIndex}|{item.ItemId}");
        }
    }

    private void OnScheduleDragItemsCompleted(ListViewBase sender, DragItemsCompletedEventArgs args)
    {
        int fromIndex = _draggedScheduleIndex;
        _draggedScheduleIndex = -1;
        if (args.DropResult != DataPackageOperation.Move || fromIndex < 0) return;

        if (args.Items.FirstOrDefault() is ScheduleItemDto moved)
        {
            int toIndex = FindScheduleRowIndex(moved);
            if (toIndex >= 0 && toIndex != fromIndex)
            {
                _vm.ReorderScheduleItem(fromIndex, toIndex);
            }
        }
    }

    private void OnScheduleDragOver(object sender, DragEventArgs e)
    {
        if (_draggedScheduleIndex >= 0)
        {
            e.AcceptedOperation = DataPackageOperation.Move;
            e.DragUIOverride.Caption = "Move";
            e.DragUIOverride.IsCaptionVisible = true;
            e.DragUIOverride.IsGlyphVisible = true;
            return;
        }

        if (e.DataView.Contains(StandardDataFormats.StorageItems) || e.DataView.Contains(StandardDataFormats.Text))
        {
            e.AcceptedOperation = DataPackageOperation.Copy;
            e.DragUIOverride.Caption = "Insert into Schedule";
            e.DragUIOverride.IsCaptionVisible = true;
            e.DragUIOverride.IsGlyphVisible = true;
        }
        else
        {
            e.AcceptedOperation = DataPackageOperation.None;
        }
    }

    private async void OnScheduleDrop(object sender, DragEventArgs e)
    {
        // Internal ListView reorder is finalized cleanly in OnScheduleDragItemsCompleted.
        if (_draggedScheduleIndex >= 0) return;

        int insertIndex = GetDropInsertionIndex(ScheduleView, e);
        var files = new List<string>();
        var deferral = e.GetDeferral();
        try
        {
            if (e.DataView.Contains(StandardDataFormats.StorageItems))
            {
                foreach (var storageItem in await e.DataView.GetStorageItemsAsync())
                {
                    if (storageItem is StorageFile file) files.Add(file.Path);
                }
            }
            else if (e.DataView.Contains(StandardDataFormats.Text))
            {
                var payload = await e.DataView.GetTextAsync();
                _vm.HandleScheduleDropText(payload, insertIndex);
            }
        }
        catch (Exception ex)
        {
            // async void: nothing else would catch an unreadable file or a failed import.
            CrashLog.Write("schedule drop", ex);
        }
        finally
        {
            // The program the files were dragged from waits for this. A bundle or a deck can take
            // minutes to import, so the drop is finished first and the files are imported after it.
            deferral.Complete();
        }

        try
        {
            int offset = 0;
            foreach (var path in files)
            {
                var handled = await _vm.HandleDroppedFileAsync(path, preferAudioBus: false, insertScheduleAt: insertIndex + offset);
                if (handled == "item") offset++;
            }
        }
        catch (Exception ex)
        {
            CrashLog.Write("schedule drop import", ex);
        }
    }

    private void OnScheduleRowMoveUp(object sender, RoutedEventArgs e)
    {
        if ((sender as FrameworkElement)?.DataContext is ScheduleItemDto item)
        {
            int idx = FindScheduleRowIndex(item);
            if (idx > 0) _vm.ReorderScheduleItem(idx, idx - 1);
        }
    }

    private void OnScheduleRowMoveDown(object sender, RoutedEventArgs e)
    {
        if ((sender as FrameworkElement)?.DataContext is ScheduleItemDto item)
        {
            int idx = FindScheduleRowIndex(item);
            if (idx >= 0 && idx + 1 < _vm.ScheduleItems.Count) _vm.ReorderScheduleItem(idx, idx + 1);
        }
    }

    private void OnScheduleRowRemove(object sender, RoutedEventArgs e)
    {
        if ((sender as FrameworkElement)?.DataContext is ScheduleItemDto item)
        {
            int idx = FindScheduleRowIndex(item);
            if (idx >= 0) _vm.RemoveScheduleItem(idx);
        }
    }

    private void OnMonitorDragOver(object sender, DragEventArgs e)
    {
        if (e.DataView.Contains(StandardDataFormats.StorageItems) || e.DataView.Contains(StandardDataFormats.Text))
        {
            e.AcceptedOperation = DataPackageOperation.Copy;
            e.DragUIOverride.Caption = "Set Live Background";
            LiveMonitorBorder.BorderBrush = _dropHighlightBrush;
        }
        else
        {
            e.AcceptedOperation = DataPackageOperation.None;
        }
    }

    private void OnMonitorDragLeave(object sender, DragEventArgs e)
    {
        if (Application.Current.Resources.TryGetValue("TallyLiveBrush", out var brush) && brush is Brush liveBrush)
        {
            LiveMonitorBorder.BorderBrush = liveBrush;
        }
    }

    private async void OnMonitorDrop(object sender, DragEventArgs e)
    {
        OnMonitorDragLeave(sender, e);
        var files = new List<string>();
        var deferral = e.GetDeferral();
        try
        {
            if (e.DataView.Contains(StandardDataFormats.StorageItems))
            {
                foreach (var storageItem in await e.DataView.GetStorageItemsAsync())
                {
                    if (storageItem is StorageFile file) files.Add(file.Path);
                }
            }
            else if (e.DataView.Contains(StandardDataFormats.Text))
            {
                var payload = await e.DataView.GetTextAsync();
                _vm.HandleScheduleDropText(payload);
            }
        }
        catch (Exception ex)
        {
            CrashLog.Write("monitor drop", ex);
        }
        finally
        {
            deferral.Complete();   // before the import: see OnScheduleDrop
        }

        try
        {
            foreach (var path in files) await _vm.HandleDroppedFileAsync(path);
        }
        catch (Exception ex)
        {
            CrashLog.Write("monitor drop import", ex);
        }
    }

    private void OnClearSlide(object sender, RoutedEventArgs e) => _vm.ClearLayers(PrezentLayerFlags.Slide);
    private void OnPickForegroundVideo(object sender, RoutedEventArgs e) => PickForegroundVideoRequested?.Invoke();
    // Toggle what the core says is on screen: MIDI, macros and the web remote change blackout / logo too.
    private void OnToggleBlackout(object sender, RoutedEventArgs e) => _vm.SetBlackout(!_vm.IsBlackout);
    private void OnToggleLogo(object sender, RoutedEventArgs e) => _vm.SetLogo(!_vm.IsLogoActive);
}
