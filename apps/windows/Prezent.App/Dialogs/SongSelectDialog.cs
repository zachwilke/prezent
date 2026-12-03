using Microsoft.UI.Text;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Prezent.CoreInterop;

namespace Prezent.App.Dialogs;

/// <summary>
/// Tier 2.1 SongSelect Browser, Smart Clipboard Importer, Online Lyric Search (LRCLIB / Hymnary)
/// &amp; Built-In Offline Public-Domain Hymnal for Windows WinUI 3 (parity with macOS SongSelectPanel).
/// </summary>
public static class SongSelectDialog
{
    public static ContentDialog Create(EngineViewModel vm, Action<string> showNotice)
    {
        var pivot = new Pivot { Width = 720, Height = 500 };

        // ---- Tab 1: Smart Clipboard Paste (SongSelect / ChordPro / Plain Lyrics) ----
        var pasteBox = new TextBox
        {
            Header = "Paste SongSelect, ChordPro, or Lyrics Text",
            AcceptsReturn = true,
            TextWrapping = TextWrapping.Wrap,
            Height = 230,
            PlaceholderText = "Paste lyrics from SongSelect, Planning Center, or ChordPro here…"
        };
        ScrollViewer.SetVerticalScrollBarVisibility(pasteBox, ScrollBarVisibility.Auto);

        var detectStatus = new TextBlock
        {
            Text = "Paste lyrics above to auto-detect title, author, CCLI #, and verse/chorus sections.",
            FontSize = 12,
            TextWrapping = TextWrapping.Wrap,
            Opacity = 0.85
        };

        var addPasteToSchedule = new CheckBox { Content = "Add imported song to active schedule", IsChecked = true };
        var pasteClipBtn = new Button { Content = "Paste from Clipboard" };
        var importPasteBtn = new Button
        {
            Content = "Import Song",
            IsEnabled = false
        };

        void UpdatePasteInspection()
        {
            var raw = pasteBox.Text ?? "";
            if (string.IsNullOrWhiteSpace(raw))
            {
                detectStatus.Text = "Paste lyrics above to auto-detect title, author, CCLI #, and verse/chorus sections.";
                importPasteBtn.IsEnabled = false;
                return;
            }
            var prev = vm.InspectSmartPaste(raw);
            if (prev.Detected != 0)
            {
                var ccli = prev.GetCcliNumber();
                var ccliPart = string.IsNullOrEmpty(ccli) ? "" : $" • CCLI #{ccli}";
                detectStatus.Text = $"Detected {prev.GetFormatKind()}: \"{prev.GetTitle()}\" — {prev.GetAuthor()}{ccliPart} ({prev.EstimatedSlides} slides)";
            }
            else
            {
                detectStatus.Text = $"Plain text detected (~{Math.Max(1, prev.EstimatedSlides)} slide(s)). Ready to import.";
            }
            importPasteBtn.IsEnabled = true;
        }

        pasteBox.TextChanged += (_, _) => UpdatePasteInspection();
        pasteClipBtn.Click += async (_, _) =>
        {
            try
            {
                var view = global::Windows.ApplicationModel.DataTransfer.Clipboard.GetContent();
                if (view.Contains(global::Windows.ApplicationModel.DataTransfer.StandardDataFormats.Text))
                {
                    pasteBox.Text = await view.GetTextAsync();
                }
            }
            catch { }
        };
        importPasteBtn.Click += (_, _) =>
        {
            var res = vm.ImportSmartPaste(pasteBox.Text ?? "", addPasteToSchedule.IsChecked == true);
            var msg = res.GetMessage();
            detectStatus.Text = string.IsNullOrEmpty(msg)
                ? (res.Ok != 0 ? $"Imported {res.SlidesImported} slide(s)." : "Import failed.")
                : msg;
            if (res.Ok != 0)
            {
                showNotice(detectStatus.Text);
                pasteBox.Text = "";
            }
        };

        var pasteActions = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        pasteActions.Children.Add(pasteClipBtn);
        pasteActions.Children.Add(importPasteBtn);

        var pastePanel = new StackPanel { Spacing = 10, Padding = new Thickness(0, 10, 0, 0) };
        pastePanel.Children.Add(pasteBox);
        pastePanel.Children.Add(detectStatus);
        pastePanel.Children.Add(addPasteToSchedule);
        pastePanel.Children.Add(pasteActions);
        pivot.Items.Add(new PivotItem { Header = "Smart Paste", Content = pastePanel });

        // ---- Tab 2: Online Lyric Search (LRCLIB / Hymnary) ----
        var providerCombo = new ComboBox { Width = 190 };
        providerCombo.Items.Add("LRCLIB (Worship & Songs)");
        providerCombo.Items.Add("Hymnary.org (Hymns)");
        providerCombo.SelectedIndex = 0;

        var onlineQueryBox = new TextBox
        {
            PlaceholderText = "Search song title or artist (e.g. Living Hope, Holy Forever)…",
            Width = 370
        };
        var onlineSearchBtn = new Button { Content = "Search" };
        var onlineStatus = new TextBlock
        {
            Text = "Search online lyric databases and import directly into your library & schedule.",
            FontSize = 12,
            Opacity = 0.85,
            TextWrapping = TextWrapping.Wrap
        };

        var onlineHits = new List<PrezentOnlineSongHit>();
        var onlineList = new ListView { Height = 260, SelectionMode = ListViewSelectionMode.Single };
        var importHitBtn = new Button { Content = "Import Selected to Schedule", IsEnabled = false };

        onlineList.SelectionChanged += (_, _) =>
            importHitBtn.IsEnabled = onlineList.SelectedIndex >= 0 && onlineList.SelectedIndex < onlineHits.Count;

        async Task RunOnlineSearchAsync()
        {
            var q = onlineQueryBox.Text?.Trim() ?? "";
            if (string.IsNullOrEmpty(q)) return;
            var provider = providerCombo.SelectedIndex == 1 ? "hymnary" : "lrclib";
            onlineSearchBtn.IsEnabled = false;
            onlineStatus.Text = $"Searching {provider.ToUpperInvariant()} for \"{q}\"…";
            try
            {
                var hits = await vm.SearchOnlineSongsAsync(provider, q);
                onlineHits.Clear();
                onlineList.Items.Clear();
                foreach (var h in hits)
                {
                    onlineHits.Add(h);
                    var preview = h.GetPreviewLyrics().Replace('\n', ' ').Trim();
                    if (preview.Length > 100) preview = preview[..100] + "…";
                    var row = new StackPanel { Spacing = 2, Padding = new Thickness(0, 4, 0, 4) };
                    row.Children.Add(new TextBlock
                    {
                        Text = string.IsNullOrEmpty(h.GetAuthor()) ? h.GetTitle() : $"{h.GetTitle()} — {h.GetAuthor()}",
                        FontSize = 13,
                        FontWeight = FontWeights.SemiBold
                    });
                    if (!string.IsNullOrEmpty(preview))
                    {
                        row.Children.Add(new TextBlock { Text = preview, FontSize = 11.5, Opacity = 0.75, TextWrapping = TextWrapping.Wrap });
                    }
                    onlineList.Items.Add(row);
                }
                onlineStatus.Text = hits.Count > 0
                    ? $"Found {hits.Count} match(es). Select a song and click Import."
                    : $"No matches found on {provider.ToUpperInvariant()} for \"{q}\".";
            }
            catch (Exception ex)
            {
                onlineStatus.Text = $"Online search error: {ex.Message}";
            }
            finally
            {
                onlineSearchBtn.IsEnabled = true;
            }
        }

        onlineSearchBtn.Click += async (_, _) => await RunOnlineSearchAsync();
        onlineQueryBox.KeyDown += async (_, e) =>
        {
            if (e.Key == global::Windows.System.VirtualKey.Enter) await RunOnlineSearchAsync();
        };
        importHitBtn.Click += (_, _) =>
        {
            int idx = onlineList.SelectedIndex;
            if (idx < 0 || idx >= onlineHits.Count) return;
            var hit = onlineHits[idx];
            var id = vm.ImportOnlineSongHit(hit, addToSchedule: true);
            if (!string.IsNullOrEmpty(id))
            {
                var msg = $"Imported \"{hit.GetTitle()}\" into Library & Active Schedule.";
                onlineStatus.Text = msg;
                showNotice(msg);
            }
            else
            {
                onlineStatus.Text = $"Could not import \"{hit.GetTitle()}\".";
            }
        };

        var onlineSearchRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        onlineSearchRow.Children.Add(providerCombo);
        onlineSearchRow.Children.Add(onlineQueryBox);
        onlineSearchRow.Children.Add(onlineSearchBtn);

        var onlinePanel = new StackPanel { Spacing = 10, Padding = new Thickness(0, 10, 0, 0) };
        onlinePanel.Children.Add(onlineSearchRow);
        onlinePanel.Children.Add(onlineStatus);
        onlinePanel.Children.Add(onlineList);
        onlinePanel.Children.Add(importHitBtn);
        pivot.Items.Add(new PivotItem { Header = "Online Search", Content = onlinePanel });

        // ---- Tab 3: Offline Public-Domain Hymnal ----
        var hymnalFilterBox = new TextBox { PlaceholderText = "Filter offline library & hymns…", Width = 430 };
        var seedHymnalBtn = new Button { Content = "Install 25 Built-In Hymns" };
        var hymnalStatus = new TextBlock { FontSize = 12, Opacity = 0.85, TextWrapping = TextWrapping.Wrap };
        var hymnalItems = new List<LibraryItemDto>();
        var hymnalList = new ListView { Height = 260, SelectionMode = ListViewSelectionMode.Single };
        var addHymnBtn = new Button { Content = "Add to Schedule", IsEnabled = false };
        var fireHymnBtn = new Button { Content = "Add & Fire Live", IsEnabled = false };

        void RefreshHymnalList()
        {
            var items = vm.QueryLibraryItems(hymnalFilterBox.Text?.Trim() ?? "", 100);
            hymnalItems.Clear();
            hymnalList.Items.Clear();
            foreach (var it in items)
            {
                hymnalItems.Add(it);
                var ccli = string.IsNullOrEmpty(it.CcliNumber) ? "" : $" • CCLI #{it.CcliNumber}";
                var sub = $"{it.Author}{(string.IsNullOrEmpty(it.Author) ? "" : " • ")}{it.Kind}{ccli}";
                var row = new StackPanel { Spacing = 1, Padding = new Thickness(0, 3, 0, 3) };
                row.Children.Add(new TextBlock { Text = it.Title, FontSize = 13, FontWeight = FontWeights.SemiBold });
                row.Children.Add(new TextBlock { Text = sub, FontSize = 11, Opacity = 0.72 });
                hymnalList.Items.Add(row);
            }
            hymnalStatus.Text = $"{hymnalItems.Count} library song(s)/item(s) ready offline.";
            addHymnBtn.IsEnabled = false;
            fireHymnBtn.IsEnabled = false;
        }

        hymnalList.SelectionChanged += (_, _) =>
        {
            bool hasSel = hymnalList.SelectedIndex >= 0 && hymnalList.SelectedIndex < hymnalItems.Count;
            addHymnBtn.IsEnabled = hasSel;
            fireHymnBtn.IsEnabled = hasSel;
        };
        hymnalFilterBox.TextChanged += (_, _) => RefreshHymnalList();
        seedHymnalBtn.Click += (_, _) =>
        {
            int added = vm.SeedPublicDomainHymnal();
            RefreshHymnalList();
            hymnalStatus.Text = added > 0
                ? $"Installed {added} classic public-domain hymns into your offline library."
                : "All 25 built-in public-domain hymns are already installed.";
            showNotice(hymnalStatus.Text);
        };
        addHymnBtn.Click += (_, _) =>
        {
            int idx = hymnalList.SelectedIndex;
            if (idx < 0 || idx >= hymnalItems.Count) return;
            var it = hymnalItems[idx];
            if (vm.AddItemToSchedule(it.ItemId))
                showNotice($"Added \"{it.Title}\" to active schedule.");
        };
        fireHymnBtn.Click += (_, _) =>
        {
            int idx = hymnalList.SelectedIndex;
            if (idx < 0 || idx >= hymnalItems.Count) return;
            var it = hymnalItems[idx];
            vm.AddItemToSchedule(it.ItemId);
            vm.SelectScheduleItem(it.ItemId);
            vm.FireSlideLive(it.ItemId, 0);
            showNotice($"Live: \"{it.Title}\"");
        };

        RefreshHymnalList();

        var hymnalTopRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        hymnalTopRow.Children.Add(hymnalFilterBox);
        hymnalTopRow.Children.Add(seedHymnalBtn);

        var hymnalBtns = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        hymnalBtns.Children.Add(addHymnBtn);
        hymnalBtns.Children.Add(fireHymnBtn);

        var hymnalPanel = new StackPanel { Spacing = 10, Padding = new Thickness(0, 10, 0, 0) };
        hymnalPanel.Children.Add(hymnalTopRow);
        hymnalPanel.Children.Add(hymnalStatus);
        hymnalPanel.Children.Add(hymnalList);
        hymnalPanel.Children.Add(hymnalBtns);
        pivot.Items.Add(new PivotItem { Header = "Offline Hymnal & Library", Content = hymnalPanel });

        return new ContentDialog
        {
            Title = "SongSelect, Online Lyrics & Offline Hymnal",
            Content = pivot,
            CloseButtonText = "Done",
            DefaultButton = ContentDialogButton.Close
        };
    }
}
