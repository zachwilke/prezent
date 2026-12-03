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

public sealed partial class ProStudioShell : UserControl
{
    private const uint MonitorPreviewW = 480;
    private const uint MonitorPreviewH = 270;
    private readonly EngineViewModel _vm;
    private readonly MediaTransportBarControl _mediaTransportBar;
    private readonly WriteableBitmap _liveMonitorBitmap = new((int)MonitorPreviewW, (int)MonitorPreviewH);
    private string _lastLiveRenderKey = "";
    private int _draggedScheduleIndex = -1;
    private readonly SolidColorBrush _dropHighlightBrush = new(ColorHelper.FromArgb(255, 34, 211, 238));

    public Action? SaveScheduleRequested { get; set; }
    public Action? SaveScheduleAsRequested { get; set; }
    public Action? ExportScheduleBundleRequested { get; set; }
    public Action? OpenScheduleRequested { get; set; }
    public Action? ImportScheduleRequested { get; set; }
    public Action? ClearScheduleRequested { get; set; }
    public Action? OpenThemeDesignerRequested { get; set; }
    public Action<SlideDto>? QuickEditSlideRequested { get; set; }
    public Action<string, SongArrangementDto?>? EditArrangementRequested { get; set; }
    public Action? PickBackgroundMediaRequested { get; set; }
    public Action? PickForegroundVideoRequested { get; set; }

    private bool _syncingArrangements;
    private readonly List<string> _arrangementIds = [];

    public ProStudioShell(EngineViewModel vm)
    {
        _vm = vm;   // before InitializeComponent: handlers wired in XAML can fire while it runs
        InitializeComponent();
        _mediaTransportBar = new MediaTransportBarControl(_vm);
        MediaTransportHost.Content = _mediaTransportBar;
        LiveMonitorImage.Source = _liveMonitorBitmap;
        PlaylistView.ItemsSource = _vm.ScheduleItems;
        SlideGrid.ItemsSource = _vm.SelectedSlides;
        BibleTranslationBox.ItemsSource = _vm.BibleTranslations;
        BibleTranslationBox.SelectedValue = _vm.SelectedBibleTranslation;
        _vm.PropertyChanged += (_, _) => UpdateMonitors();
        _vm.SelectedItemArrangements.CollectionChanged += (_, _) => RefreshArrangementCombo();
        UpdateMonitors();
        RefreshArrangementCombo();
        UpdateScriptureHint();

        // Wire interactive splitters so every Studio section is cleanly resizable
        PanelSplitterHelper.AttachColumnSplitter(LeftSplitter, LeftRailCol, 160, 460, 250, inverted: false, referenceFrame: StudioRootGrid);
        PanelSplitterHelper.AttachColumnSplitter(RightSplitter, RightRailCol, 260, 640, 360, inverted: true, referenceFrame: StudioRootGrid);
        PanelSplitterHelper.AttachRowSplitter(RightMonitorSplitter, LiveMonitorRow, 110, 420, 186, inverted: false, referenceFrame: StudioRootGrid);
        PanelSplitterHelper.AttachRowSplitter(BottomSplitter, BottomDockRow, 120, 620, 230, inverted: true, referenceFrame: StudioRootGrid);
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
        var renderKey = $"{_vm.LiveItemId}|{_vm.LiveSlideIndex}|{_vm.LiveSlideText}|{_vm.IsBlackout}|{_vm.IsLogoActive}|{_vm.ActiveMediaPath}|{_vm.SelectedItemThemeId}";
        bool bitmapRendered = false;
        if (!_vm.IsBlackout && !_vm.IsLogoActive)
        {
            if (renderKey != _lastLiveRenderKey)
            {
                var rgba = _vm.RenderScreenPreviewRgba("screen_main", isPreviewDeck: false, MonitorPreviewW, MonitorPreviewH);
                if (RgbaBitmapHelper.UploadRgba(_liveMonitorBitmap, rgba, (int)MonitorPreviewW, (int)MonitorPreviewH))
                {
                    _lastLiveRenderKey = renderKey;
                    bitmapRendered = true;
                }
            }
            else if (!string.IsNullOrEmpty(_lastLiveRenderKey))
            {
                bitmapRendered = true;
            }
        }
        else
        {
            _lastLiveRenderKey = "";
        }

        if (bitmapRendered)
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

    private void OnPlaylistSelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (PlaylistView.SelectedItem is ScheduleItemDto item)
        {
            _vm.SelectScheduleItem(item.ItemId);
            RefreshArrangementCombo();
        }
    }

    private void RefreshArrangementCombo()
    {
        _syncingArrangements = true;
        try
        {
            ArrangementCombo.Items.Clear();
            _arrangementIds.Clear();
            ArrangementCombo.Items.Add("Master Order");
            _arrangementIds.Add("");
            int sel = 0;
            foreach (var arr in _vm.SelectedItemArrangements)
            {
                _arrangementIds.Add(arr.Id);
                ArrangementCombo.Items.Add($"{arr.Name} ({arr.EffectiveSlideCount})");
                if (arr.Id == _vm.ActiveArrangementId) sel = _arrangementIds.Count - 1;
            }
            ArrangementCombo.SelectedIndex = sel;
        }
        finally
        {
            _syncingArrangements = false;
        }
    }

    private void OnArrangementSelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_syncingArrangements || string.IsNullOrEmpty(_vm.SelectedItemId)) return;
        int idx = ArrangementCombo.SelectedIndex;
        if (idx >= 0 && idx < _arrangementIds.Count)
        {
            _vm.SetActiveItemArrangement(_vm.SelectedItemId, _arrangementIds[idx]);
        }
    }

    private void OnEditArrangementClick(object sender, RoutedEventArgs e)
    {
        if (string.IsNullOrEmpty(_vm.SelectedItemId)) return;
        var active = _vm.SelectedItemArrangements.FirstOrDefault(a => a.Id == _vm.ActiveArrangementId);
        EditArrangementRequested?.Invoke(_vm.SelectedItemId, active);
    }

    private void OnOpenThemesClick(object sender, RoutedEventArgs e) => OpenThemeDesignerRequested?.Invoke();

    private void OnQuickEditCurrentClick(object sender, RoutedEventArgs e)
    {
        SlideDto? target = null;
        if (_vm.LiveItemId == _vm.SelectedItemId && _vm.LiveSlideIndex >= 0 && _vm.LiveSlideIndex < _vm.SelectedSlides.Count)
            target = _vm.SelectedSlides[_vm.LiveSlideIndex];
        else if (_vm.SelectedSlides.Count > 0)
            target = _vm.SelectedSlides[0];
        if (target is not null) QuickEditSlideRequested?.Invoke(target);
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

    private void OnSlideContextDuplicate(object sender, RoutedEventArgs e)
    {
        if ((sender as FrameworkElement)?.DataContext is SlideDto sl)
            _vm.InsertSlide(sl.ItemId, sl.ResolvedMasterIndex + 1, sl.GroupLabel, sl.GroupColorHex, sl.Text, sl.Notes);
    }

    private void OnSlideContextDelete(object sender, RoutedEventArgs e)
    {
        if ((sender as FrameworkElement)?.DataContext is SlideDto sl)
            _vm.DeleteSlide(sl.ItemId, sl.ResolvedMasterIndex);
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
            e.DragUIOverride.Caption = "Insert into Playlist";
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

        int insertIndex = GetDropInsertionIndex(PlaylistView, e);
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

    private void OnPrevSlide(object sender, RoutedEventArgs e) => _vm.PreviousSlide();
    private void OnNextSlide(object sender, RoutedEventArgs e) => _vm.NextSlide();
    private void OnPickBackgroundMedia(object sender, RoutedEventArgs e) => PickBackgroundMediaRequested?.Invoke();
    private void OnPickForegroundVideo(object sender, RoutedEventArgs e) => PickForegroundVideoRequested?.Invoke();
    private void OnMacroWorship(object sender, RoutedEventArgs e) => _vm.TriggerMacro("macro_worship_mode");
    private void OnMacroSermon(object sender, RoutedEventArgs e) => _vm.TriggerMacro("macro_sermon_mode");
    private void OnMacroPreService(object sender, RoutedEventArgs e) => _vm.TriggerMacro("macro_preservice");
    private void OnClearAll(object sender, RoutedEventArgs e)
    {
        _vm.ClearLayers(PrezentLayerFlags.All);
        _vm.StopAudio();
    }
    // Toggle what the core says is on screen: MIDI, macros and the web remote change blackout / logo too.
    private void OnToggleBlackout(object sender, RoutedEventArgs e) => _vm.SetBlackout(!_vm.IsBlackout);
    private void OnToggleLogo(object sender, RoutedEventArgs e) => _vm.SetLogo(!_vm.IsLogoActive);
}
