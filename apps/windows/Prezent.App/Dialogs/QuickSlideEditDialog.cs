using Microsoft.UI.Text;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Prezent.CoreInterop;

namespace Prezent.App.Dialogs;

public static class QuickSlideEditDialog
{
    public static ContentDialog CreateSlideEditor(EngineViewModel vm, SlideDto slide, Action<string> showNotice)
    {
        var labelBox = new TextBox
        {
            Header = "Section Label",
            Text = slide.GroupLabel,
            PlaceholderText = "Verse 1, Chorus, Bridge…",
            Width = 200
        };

        var colorBox = new TextBox
        {
            Header = "Badge Color (#RRGGBB)",
            Text = string.IsNullOrWhiteSpace(slide.GroupColorHex) ? "#4F46E5" : slide.GroupColorHex,
            Width = 140
        };

        var presetRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 4 };
        (string Label, string Hex)[] presets =
        [
            ("Verse 1", "#4F46E5"),
            ("Chorus", "#10B981"),
            ("Pre-Chorus", "#EC4899"),
            ("Bridge", "#F59E0B"),
            ("Tag", "#06B6D4"),
            ("Outro", "#8B5CF6")
        ];
        foreach (var (lbl, hex) in presets)
        {
            var btn = new Button { Content = lbl, Padding = new Thickness(8, 3, 8, 3), FontSize = 11 };
            btn.Click += (_, _) =>
            {
                labelBox.Text = lbl;
                colorBox.Text = hex;
            };
            presetRow.Children.Add(btn);
        }

        var textBox = new TextBox
        {
            Header = "Primary Slide Lyrics / Text (Updates Live & All Repeated Arrangement Sections)",
            Text = slide.Text,
            AcceptsReturn = true,
            TextWrapping = TextWrapping.Wrap,
            Height = 105
        };

        var secondaryTextBox = new TextBox
        {
            Header = "Secondary Language / Bilingual Translation (Optional)",
            Text = slide.SecondaryText,
            AcceptsReturn = true,
            TextWrapping = TextWrapping.Wrap,
            Height = 64
        };

        var chordsPreview = new TextBlock
        {
            FontSize = 10.5,
            Opacity = 0.78,
            Text = string.IsNullOrWhiteSpace(slide.ChordsText)
                ? "Enter ChordPro inline chords e.g. [G]Amazing [C]grace — musicians see live transpose & Nashville numbers on /stage?mode=chords"
                : $"Nashville preview: {vm.TransposeChordPro(slide.ChordsText, 0, nashvilleMode: true)}"
        };
        var chordsBox = new TextBox
        {
            Header = "Musician Chords (ChordPro format)",
            Text = slide.ChordsText,
            AcceptsReturn = true,
            TextWrapping = TextWrapping.Wrap,
            Height = 60
        };
        chordsBox.TextChanged += (_, _) =>
        {
            chordsPreview.Text = string.IsNullOrWhiteSpace(chordsBox.Text)
                ? "Musicians see live transpose & Nashville numbers on /stage?mode=chords"
                : $"Nashville preview: {vm.TransposeChordPro(chordsBox.Text, 0, nashvilleMode: true)}";
        };

        var notesBox = new TextBox
        {
            Header = "Stage Display Speaker / Band Notes",
            Text = slide.Notes,
            PlaceholderText = "e.g. Acoustic guitar + pad only…"
        };

        int initialAutoAdvance = vm.GetSlideAutoAdvance(slide.ItemId, slide.ResolvedMasterIndex);
        var autoAdvanceBox = new NumberBox
        {
            Header = "Go-to-Next Auto-Advance (sec, 0 = off)",
            Value = initialAutoAdvance,
            Minimum = 0,
            Maximum = 300,
            SmallChange = 1,
            LargeChange = 5,
            SpinButtonPlacementMode = NumberBoxSpinButtonPlacementMode.Inline,
            Width = 220,
            HorizontalAlignment = HorizontalAlignment.Left
        };

        var transOverrideToggle = new ToggleSwitch
        {
            Header = "Per-Slide Transition Override",
            OnContent = "Custom",
            OffContent = "Use Global",
            IsOn = slide.HasTransitionOverride
        };
        var transKindCombo = new ComboBox { Header = "Transition Effect", Width = 200, IsEnabled = slide.HasTransitionOverride };
        foreach (var label in new[] { "Cut (Instant)", "Dissolve", "Fade Through Black", "Slide Left", "Slide Right", "Push Up" })
            transKindCombo.Items.Add(label);
        transKindCombo.SelectedIndex = Math.Clamp((int)slide.TransitionKind, 0, 5);

        var transDurBox = new NumberBox
        {
            Header = "Duration (ms)",
            Value = slide.TransitionDurationMs > 0 ? slide.TransitionDurationMs : 220,
            Minimum = 0,
            Maximum = 3000,
            SmallChange = 50,
            SpinButtonPlacementMode = NumberBoxSpinButtonPlacementMode.Inline,
            Width = 150,
            IsEnabled = slide.HasTransitionOverride
        };
        transOverrideToggle.Toggled += (_, _) =>
        {
            transKindCombo.IsEnabled = transOverrideToggle.IsOn;
            transDurBox.IsEnabled = transOverrideToggle.IsOn;
        };

        var transRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 10 };
        transRow.Children.Add(transKindCombo);
        transRow.Children.Add(transDurBox);

        var headerRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 10 };
        headerRow.Children.Add(labelBox);
        headerRow.Children.Add(colorBox);

        var stack = new StackPanel { Spacing = 8, Width = 540 };
        stack.Children.Add(headerRow);
        stack.Children.Add(presetRow);
        stack.Children.Add(textBox);
        stack.Children.Add(secondaryTextBox);
        stack.Children.Add(chordsBox);
        stack.Children.Add(chordsPreview);
        stack.Children.Add(notesBox);
        stack.Children.Add(autoAdvanceBox);
        stack.Children.Add(transOverrideToggle);
        stack.Children.Add(transRow);

        var dlg = new ContentDialog
        {
            Title = $"Quick Edit Slide #{slide.Index + 1}",
            PrimaryButtonText = "Update Live",
            SecondaryButtonText = "Insert Blank Slide After",
            CloseButtonText = "Cancel",
            DefaultButton = ContentDialogButton.Primary,
            Content = new ScrollViewer { MaxHeight = 520, Content = stack }
        };
        dlg.Resources["ContentDialogMaxWidth"] = 640.0;

        dlg.PrimaryButtonClick += (_, _) =>
        {
            int autoSec = double.IsNaN(autoAdvanceBox.Value) ? 0 : Math.Clamp((int)Math.Round(autoAdvanceBox.Value), 0, 300);
            uint durMs = double.IsNaN(transDurBox.Value) ? 220u : (uint)Math.Clamp((int)Math.Round(transDurBox.Value), 0, 3000);
            var tk = (PrezentTransitionKind)Math.Clamp(transKindCombo.SelectedIndex, 0, 5);
            bool ok = vm.UpdateSlideDetails(slide.ItemId, slide.ResolvedMasterIndex, textBox.Text, labelBox.Text, colorBox.Text, notesBox.Text);
            vm.UpdateSlideBilingualAndChords(slide.ItemId, slide.ResolvedMasterIndex, secondaryTextBox.Text, chordsBox.Text);
            vm.SetSlideAutoAdvance(slide.ItemId, slide.ResolvedMasterIndex, autoSec);
            vm.SetSlideTransition(slide.ItemId, slide.ResolvedMasterIndex, transOverrideToggle.IsOn, tk, durMs);
            if (ok)
            {
                var timerNote = autoSec > 0 ? $" (Auto-Advance {autoSec}s)" : "";
                showNotice($"Updated slide #{slide.Index + 1} live{timerNote}");
            }
        };

        dlg.SecondaryButtonClick += (_, _) =>
        {
            if (vm.InsertSlide(slide.ItemId, slide.ResolvedMasterIndex + 1, labelBox.Text, colorBox.Text, "", ""))
            {
                showNotice("Inserted blank slide");
            }
        };

        return dlg;
    }

    public static ContentDialog CreateArrangementEditor(
        EngineViewModel vm,
        string itemId,
        SongArrangementDto? existing,
        Action<string> showNotice)
    {
        var nameBox = new TextBox
        {
            Header = "Arrangement Name",
            Text = existing?.Name ?? "Sunday 9 AM",
            PlaceholderText = "e.g. Sunday 9 AM, Acoustic, Short"
        };

        var sequence = new List<string>(
            existing is not null
                ? existing.Groups
                : vm.SelectedItemMasterGroups.Select(g => g.Label));

        var sequenceList = new ListView
        {
            Height = 180,
            SelectionMode = ListViewSelectionMode.Single
        };

        void RefreshSequenceList(int selectIdx = -1)
        {
            sequenceList.Items.Clear();
            for (int i = 0; i < sequence.Count; ++i)
            {
                sequenceList.Items.Add($"{i + 1}.  {sequence[i]}");
            }
            if (selectIdx >= 0 && selectIdx < sequence.Count) sequenceList.SelectedIndex = selectIdx;
        }
        RefreshSequenceList();

        var addRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6 };
        foreach (var grp in vm.SelectedItemMasterGroups)
        {
            var gLabel = grp.Label;
            var chip = new Button { Content = $"+ {gLabel}", Padding = new Thickness(9, 4, 9, 4), FontSize = 11.5 };
            chip.Click += (_, _) =>
            {
                sequence.Add(gLabel);
                RefreshSequenceList(sequence.Count - 1);
            };
            addRow.Children.Add(chip);
        }

        var moveUpBtn = new Button { Content = "Move Up" };
        moveUpBtn.Click += (_, _) =>
        {
            int idx = sequenceList.SelectedIndex;
            if (idx > 0 && idx < sequence.Count)
            {
                (sequence[idx - 1], sequence[idx]) = (sequence[idx], sequence[idx - 1]);
                RefreshSequenceList(idx - 1);
            }
        };

        var moveDownBtn = new Button { Content = "Move Down" };
        moveDownBtn.Click += (_, _) =>
        {
            int idx = sequenceList.SelectedIndex;
            if (idx >= 0 && idx + 1 < sequence.Count)
            {
                (sequence[idx + 1], sequence[idx]) = (sequence[idx], sequence[idx + 1]);
                RefreshSequenceList(idx + 1);
            }
        };

        var removeBtn = new Button { Content = "Remove" };
        removeBtn.Click += (_, _) =>
        {
            int idx = sequenceList.SelectedIndex;
            if (idx >= 0 && idx < sequence.Count)
            {
                sequence.RemoveAt(idx);
                RefreshSequenceList(Math.Min(idx, sequence.Count - 1));
            }
        };

        var orderBtns = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6 };
        orderBtns.Children.Add(moveUpBtn);
        orderBtns.Children.Add(moveDownBtn);
        orderBtns.Children.Add(removeBtn);

        var stack = new StackPanel { Spacing = 10, Width = 500 };
        stack.Children.Add(nameBox);
        stack.Children.Add(new TextBlock { Text = "Click a song section to append it to the playback order:", FontSize = 11.5, FontWeight = FontWeights.SemiBold, Opacity = 0.8 });
        stack.Children.Add(new ScrollViewer
        {
            HorizontalScrollBarVisibility = ScrollBarVisibility.Auto,
            VerticalScrollBarVisibility = ScrollBarVisibility.Disabled,
            Content = addRow
        });
        stack.Children.Add(new TextBlock { Text = "Playback Sequence (non-destructive — master slides stay synced):", FontSize = 11.5, FontWeight = FontWeights.SemiBold, Opacity = 0.8 });
        stack.Children.Add(sequenceList);
        stack.Children.Add(orderBtns);

        var dlg = new ContentDialog
        {
            Title = existing is null ? "New Song Arrangement" : $"Edit Arrangement — {existing.Name}",
            PrimaryButtonText = "Save Arrangement",
            SecondaryButtonText = existing is not null ? "Delete Arrangement" : null,
            CloseButtonText = "Cancel",
            DefaultButton = ContentDialogButton.Primary,
            Content = stack
        };
        dlg.Resources["ContentDialogMaxWidth"] = 580.0;

        dlg.PrimaryButtonClick += (_, _) =>
        {
            if (sequence.Count > 0 && !string.IsNullOrWhiteSpace(nameBox.Text))
            {
                var id = vm.SaveItemArrangement(itemId, existing?.Id ?? "", nameBox.Text.Trim(), sequence, setAsDefault: true);
                if (!string.IsNullOrEmpty(id))
                {
                    showNotice($"Saved arrangement “{nameBox.Text.Trim()}” ({sequence.Count} sections)");
                }
            }
        };

        if (existing is not null)
        {
            dlg.SecondaryButtonClick += (_, _) =>
            {
                if (vm.DeleteItemArrangement(existing.Id))
                {
                    showNotice($"Deleted arrangement “{existing.Name}”");
                }
            };
        }

        return dlg;
    }
}
