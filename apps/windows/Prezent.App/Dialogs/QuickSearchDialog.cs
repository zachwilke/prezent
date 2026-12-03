using Microsoft.UI.Text;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Prezent.CoreInterop;

namespace Prezent.App.Dialogs;

/// <summary>
/// Tier 2.1 Fast Ctrl+F Quick Search Palette across Library Songs/Presentations and Scripture
/// (fuzzy reference + FTS5 keyword lookup) with 1-click Add to Schedule or Fire Live.
/// </summary>
public static class QuickSearchDialog
{
    private sealed record QuickResult(
        string KindBadge,
        string Title,
        string Subtitle,
        string? ItemId,
        string? BibleAbbrev,
        string? ScriptureRef);

    public static ContentDialog Create(EngineViewModel vm, Action<string> showNotice)
    {
        var dialog = new ContentDialog
        {
            Title = "Quick Search (Library & Scripture)",
            CloseButtonText = "Close",
            DefaultButton = ContentDialogButton.Close
        };

        var queryBox = new TextBox
        {
            PlaceholderText = "Type a song title, CCLI #, Bible reference (jn 3:16), or scripture keyword…",
            Width = 640
        };
        var results = new List<QuickResult>();
        var list = new ListView
        {
            Height = 320,
            SelectionMode = ListViewSelectionMode.Single
        };
        var summaryText = new TextBlock { FontSize = 11.5, Opacity = 0.78 };
        var addBtn = new Button { Content = "Add to Schedule", IsEnabled = false };
        var fireBtn = new Button { Content = "Add & Fire Live", IsEnabled = false };

        void RefreshResults()
        {
            var q = queryBox.Text?.Trim() ?? "";
            results.Clear();
            list.Items.Clear();

            // 1. Library songs / presentations / media items
            var libHits = vm.QueryLibraryItems(q, 30);
            foreach (var it in libHits)
            {
                var ccli = string.IsNullOrEmpty(it.CcliNumber) ? "" : $" • CCLI #{it.CcliNumber}";
                results.Add(new QuickResult(
                    it.Kind.ToUpperInvariant(),
                    it.Title,
                    $"{(string.IsNullOrEmpty(it.Author) ? it.LibraryName : it.Author)}{ccli}",
                    it.ItemId,
                    null,
                    null));
            }

            // 2. Scripture suggestions & FTS5 keyword search (when query non-empty)
            if (!string.IsNullOrEmpty(q))
            {
                var abbrev = string.IsNullOrEmpty(vm.SelectedBibleTranslation) ? "BSB" : vm.SelectedBibleTranslation;
                var suggestions = vm.SuggestScripture(abbrev, q, 8);
                foreach (var s in suggestions)
                {
                    if (s.Kind == PrezentScriptureSuggestionKind.Book) continue;
                    results.Add(new QuickResult(
                        $"BIBLE · {s.BibleAbbrev}",
                        s.DisplayRef,
                        s.Snippet,
                        null,
                        s.BibleAbbrev,
                        s.DisplayRef));
                }
                if (suggestions.Count == 0 && q.Length >= 3)
                {
                    var kw = vm.SearchScriptureKeyword(abbrev, q, 6);
                    foreach (var k in kw)
                    {
                        results.Add(new QuickResult(
                            $"BIBLE · {k.BibleAbbrev}",
                            k.Reference,
                            k.Text,
                            null,
                            k.BibleAbbrev,
                            k.Reference));
                    }
                }
            }

            foreach (var r in results)
            {
                var row = new StackPanel { Spacing = 2, Padding = new Thickness(0, 4, 0, 4) };
                var top = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
                top.Children.Add(new TextBlock { Text = $"[{r.KindBadge}]", FontSize = 10.5, FontWeight = FontWeights.Bold, Opacity = 0.72, VerticalAlignment = VerticalAlignment.Center });
                top.Children.Add(new TextBlock { Text = r.Title, FontSize = 13, FontWeight = FontWeights.SemiBold, VerticalAlignment = VerticalAlignment.Center });
                row.Children.Add(top);
                if (!string.IsNullOrWhiteSpace(r.Subtitle))
                {
                    var sub = r.Subtitle.Length > 110 ? r.Subtitle[..110] + "…" : r.Subtitle;
                    row.Children.Add(new TextBlock { Text = sub, FontSize = 11.5, Opacity = 0.78, TextWrapping = TextWrapping.Wrap });
                }
                list.Items.Add(row);
            }

            if (results.Count > 0) list.SelectedIndex = 0;
            bool hasSel = list.SelectedIndex >= 0 && list.SelectedIndex < results.Count;
            addBtn.IsEnabled = hasSel;
            fireBtn.IsEnabled = hasSel;
            summaryText.Text = results.Count > 0
                ? $"{results.Count} result(s) — Enter to add to schedule, or click Add & Fire Live."
                : $"No library items or scriptures matched \"{q}\".";
        }

        void ExecuteSelection(bool fireLive)
        {
            int idx = list.SelectedIndex;
            if (idx < 0 || idx >= results.Count) return;
            var r = results[idx];
            string? targetItemId = r.ItemId;
            if (targetItemId is not null)
            {
                vm.AddItemToSchedule(targetItemId);
            }
            else if (!string.IsNullOrEmpty(r.BibleAbbrev) && !string.IsNullOrEmpty(r.ScriptureRef))
            {
                targetItemId = vm.AddScriptureToSchedule(r.BibleAbbrev, r.ScriptureRef);
            }

            if (string.IsNullOrEmpty(targetItemId))
            {
                showNotice($"Could not add \"{r.Title}\" to schedule.");
                return;
            }

            vm.SelectScheduleItem(targetItemId);
            if (fireLive)
            {
                vm.FireSlideLive(targetItemId, 0);
                showNotice($"Live: {r.Title}");
            }
            else
            {
                showNotice($"Added \"{r.Title}\" to active schedule.");
            }
            dialog.Hide();
        }

        list.SelectionChanged += (_, _) =>
        {
            bool hasSel = list.SelectedIndex >= 0 && list.SelectedIndex < results.Count;
            addBtn.IsEnabled = hasSel;
            fireBtn.IsEnabled = hasSel;
        };
        list.DoubleTapped += (_, _) => ExecuteSelection(fireLive: false);
        queryBox.TextChanged += (_, _) => RefreshResults();
        queryBox.KeyDown += (_, e) =>
        {
            if (e.Key == global::Windows.System.VirtualKey.Enter) ExecuteSelection(fireLive: false);
        };
        addBtn.Click += (_, _) => ExecuteSelection(fireLive: false);
        fireBtn.Click += (_, _) => ExecuteSelection(fireLive: true);

        RefreshResults();

        var actions = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        actions.Children.Add(addBtn);
        actions.Children.Add(fireBtn);

        var body = new StackPanel { Spacing = 10, Width = 640 };
        body.Children.Add(queryBox);
        body.Children.Add(summaryText);
        body.Children.Add(list);
        body.Children.Add(actions);

        dialog.Content = body;
        return dialog;
    }
}
