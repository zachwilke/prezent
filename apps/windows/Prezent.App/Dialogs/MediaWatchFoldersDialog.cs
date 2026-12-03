using Microsoft.UI;
using Microsoft.UI.Text;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Prezent.CoreInterop;

namespace Prezent.App.Dialogs;

/// <summary>
/// Tier 3.2: Watch Folders & Smart Media Library Dialog — add local folders, filter by tag
/// (All / Motion / Stills / Announcements / Videos), retag, and 1-click Background Loop vs Foreground Play.
/// </summary>
public static class MediaWatchFoldersDialog
{
    public static ContentDialog Create(
        EngineViewModel vm,
        Func<Task<string?>> pickFolderAsync,
        Action<string> showNotice)
    {
        string activeTag = "";
        string activeQuery = "";

        var foldersList = new StackPanel { Spacing = 6 };
        var assetsList = new StackPanel { Spacing = 6 };
        var tagCombo = new ComboBox { Width = 140 };
        foreach (var t in new[] { "Motion", "Stills", "Announcements", "Videos" }) tagCombo.Items.Add(t);
        tagCombo.SelectedIndex = 0;

        var filterCombo = new ComboBox { Width = 150 };
        string[] filterTags = ["", "Motion", "Stills", "Announcements", "Videos"];
        string[] filterLabels = ["All Tags", "Motion", "Stills", "Announcements", "Videos"];
        foreach (var lbl in filterLabels) filterCombo.Items.Add(lbl);
        filterCombo.SelectedIndex = 0;

        var searchBox = new TextBox { PlaceholderText = "Search indexed media…", Width = 220 };

        void RebuildUi()
        {
            vm.RefreshWatchFolders();
            vm.RefreshMediaAssets(activeTag, activeQuery);

            foldersList.Children.Clear();
            if (vm.WatchFolders.Count == 0)
            {
                foldersList.Children.Add(new TextBlock
                {
                    Text = "No watch folders yet. Add a folder of motion loops, stills, or announcement videos to auto-index.",
                    FontSize = 11.5,
                    Opacity = 0.78,
                    TextWrapping = TextWrapping.Wrap
                });
            }
            else
            {
                foreach (var wf in vm.WatchFolders)
                {
                    var row = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
                    row.Children.Add(new TextBlock
                    {
                        Text = $"{wf.Label}  ({wf.DefaultTag} · {wf.ItemCount} files) — {wf.FolderPath}",
                        FontSize = 11.5,
                        VerticalAlignment = VerticalAlignment.Center
                    });
                    if (!vm.IsBoothLocked)
                    {
                        var id = wf.Id;
                        var rmBtn = new Button { Content = "Remove", Padding = new Thickness(8, 2, 8, 2), FontSize = 11 };
                        rmBtn.Click += (_, _) =>
                        {
                            vm.RemoveWatchFolder(id);
                            RebuildUi();
                        };
                        row.Children.Add(rmBtn);
                    }
                    foldersList.Children.Add(row);
                }
            }

            assetsList.Children.Clear();
            if (vm.MediaAssets.Count == 0)
            {
                assetsList.Children.Add(new TextBlock
                {
                    Text = "No indexed media matches this filter.",
                    FontSize = 11.5,
                    Opacity = 0.75
                });
            }
            else
            {
                foreach (var asset in vm.MediaAssets)
                {
                    var cardGrid = new Grid { ColumnSpacing = 8 };
                    cardGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
                    cardGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
                    cardGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });

                    var meta = new StackPanel { Spacing = 2 };
                    meta.Children.Add(new TextBlock { Text = asset.Title, FontSize = 12, FontWeight = FontWeights.SemiBold });
                    meta.Children.Add(new TextBlock
                    {
                        Text = $"[{asset.Tag}] {asset.MediaKind} • {EngineViewModel.FormatByteSize((ulong)Math.Max(0L, asset.FileSizeBytes))}",
                        FontSize = 10.5,
                        Opacity = 0.75
                    });
                    Grid.SetColumn(meta, 0);
                    cardGrid.Children.Add(meta);

                    var path = asset.FilePath;
                    var title = asset.Title;
                    var bgBtn = new Button { Content = "Background Loop", Padding = new Thickness(9, 3, 9, 3), FontSize = 11 };
                    bgBtn.Click += (_, _) =>
                    {
                        vm.SetActiveMedia(path, isForeground: false, PrezentMediaEndAction.Hold);
                        showNotice($"Background loop active: {title}");
                    };
                    Grid.SetColumn(bgBtn, 1);
                    cardGrid.Children.Add(bgBtn);

                    var fgBtn = new Button { Content = "Play Foreground", Padding = new Thickness(9, 3, 9, 3), FontSize = 11 };
                    fgBtn.Click += (_, _) =>
                    {
                        vm.SetActiveMedia(path, isForeground: true, PrezentMediaEndAction.Clear);
                        showNotice($"Playing foreground media: {title}");
                    };
                    Grid.SetColumn(fgBtn, 2);
                    cardGrid.Children.Add(fgBtn);

                    assetsList.Children.Add(new Border
                    {
                        BorderBrush = new SolidColorBrush(ColorHelper.FromArgb(65, 148, 163, 184)),
                        BorderThickness = new Thickness(1),
                        CornerRadius = new CornerRadius(6),
                        Padding = new Thickness(9),
                        Child = cardGrid
                    });
                }
            }
        }

        var addFolderBtn = new Button { Content = "+ Add Watch Folder…" };
        addFolderBtn.Click += async (_, _) =>
        {
            var folder = await pickFolderAsync();
            if (!string.IsNullOrWhiteSpace(folder))
            {
                var chosenTag = (tagCombo.SelectedItem as string) ?? "Motion";
                vm.AddWatchFolder(folder, Path.GetFileName(folder), chosenTag);
                RebuildUi();
                showNotice($"Indexed watch folder: {Path.GetFileName(folder)}");
            }
        };

        var rescanBtn = new Button { Content = "Rescan All" };
        rescanBtn.Click += (_, _) =>
        {
            int count = vm.ScanWatchFolders();
            RebuildUi();
            showNotice($"Smart Media Library scanned ({count} assets)");
        };

        filterCombo.SelectionChanged += (_, _) =>
        {
            int idx = Math.Clamp(filterCombo.SelectedIndex, 0, filterTags.Length - 1);
            activeTag = filterTags[idx];
            RebuildUi();
        };
        searchBox.TextChanged += (_, _) =>
        {
            activeQuery = searchBox.Text;
            RebuildUi();
        };

        var topBar = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        topBar.Children.Add(tagCombo);
        topBar.Children.Add(addFolderBtn);
        topBar.Children.Add(rescanBtn);

        var filterBar = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        filterBar.Children.Add(filterCombo);
        filterBar.Children.Add(searchBox);

        var root = new StackPanel { Spacing = 10, Width = 720 };
        root.Children.Add(topBar);
        root.Children.Add(foldersList);
        root.Children.Add(filterBar);
        root.Children.Add(new ScrollViewer { Height = 300, Content = assetsList });

        RebuildUi();

        var dlg = new ContentDialog
        {
            Title = "Watch Folders & Smart Media Library",
            CloseButtonText = "Done",
            Content = root
        };
        dlg.Resources["ContentDialogMaxWidth"] = 780.0;
        return dlg;
    }
}
