using Microsoft.UI;
using Microsoft.UI.Text;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Prezent.CoreInterop;

namespace Prezent.App.Dialogs;

/// <summary>
/// Tier 4.5 (1-Click Sunday Pre-Flight Check) & Tier 4.4 (Volunteer Booth Lock / Safe Operate Mode PIN dialog).
/// </summary>
public static class PreflightCheckDialog
{
    public static ContentDialog CreatePreflightDialog(
        EngineViewModel vm,
        IReadOnlyList<DisplayDto> attachedDisplays,
        Action<string> onActionHint)
    {
        var listPanel = new StackPanel { Spacing = 8 };
        var summaryBlock = new TextBlock { FontSize = 12, Opacity = 0.85 };
        ContentDialog? dialogRef = null;

        void Populate()
        {
            listPanel.Children.Clear();
            var checks = vm.RunPreflightCheck(attachedDisplays);
            int fails = checks.Count(c => c.Status == PrezentPreflightStatus.Fail);
            int warns = checks.Count(c => c.Status == PrezentPreflightStatus.Warn);
            summaryBlock.Text = fails == 0 && warns == 0
                ? "All systems green — ready for Sunday worship!"
                : $"{fails} critical issue{(fails == 1 ? "" : "s")}, {warns} advisory warning{(warns == 1 ? "" : "s")}";

            foreach (var item in checks)
            {
                var accent = item.Status switch
                {
                    PrezentPreflightStatus.Fail => ColorHelper.FromArgb(255, 239, 68, 68),
                    PrezentPreflightStatus.Warn => ColorHelper.FromArgb(255, 245, 158, 11),
                    _ => ColorHelper.FromArgb(255, 16, 185, 129)
                };
                var badgeText = item.Status switch
                {
                    PrezentPreflightStatus.Fail => "FAIL",
                    PrezentPreflightStatus.Warn => "WARN",
                    _ => "PASS"
                };

                var row = new Grid { ColumnSpacing = 10 };
                row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(52) });
                row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
                row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });

                var badge = new Border
                {
                    Background = new SolidColorBrush(ColorHelper.FromArgb(40, accent.R, accent.G, accent.B)),
                    BorderBrush = new SolidColorBrush(accent),
                    BorderThickness = new Thickness(1),
                    CornerRadius = new CornerRadius(4),
                    Padding = new Thickness(6, 2, 6, 2),
                    VerticalAlignment = VerticalAlignment.Center,
                    Child = new TextBlock
                    {
                        Text = badgeText,
                        FontSize = 10,
                        FontWeight = FontWeights.Bold,
                        Foreground = new SolidColorBrush(accent),
                        HorizontalAlignment = HorizontalAlignment.Center
                    }
                };
                Grid.SetColumn(badge, 0);
                row.Children.Add(badge);

                var infoStack = new StackPanel { Spacing = 2 };
                infoStack.Children.Add(new TextBlock
                {
                    Text = $"[{item.Category}] {item.Title}",
                    FontSize = 12.5,
                    FontWeight = FontWeights.SemiBold
                });
                infoStack.Children.Add(new TextBlock
                {
                    Text = item.Detail,
                    FontSize = 11,
                    Opacity = 0.82,
                    TextWrapping = TextWrapping.Wrap
                });
                Grid.SetColumn(infoStack, 1);
                row.Children.Add(infoStack);

                if (item.Status != PrezentPreflightStatus.Pass && !string.IsNullOrWhiteSpace(item.ActionHint))
                {
                    var hint = item.ActionHint;
                    var fixBtn = new Button
                    {
                        Content = hint switch
                        {
                            "open_screens" => "Configure Screens…",
                            "open_settings_general" => "Open Settings…",
                            "open_network" => "Network…",
                            "enable_keep_awake" => "Enable Keep-Awake",
                            "reset_timers" => "Reset Timers",
                            _ => "Fix"
                        },
                        VerticalAlignment = VerticalAlignment.Center
                    };
                    fixBtn.Click += (_, _) =>
                    {
                        if (hint == "enable_keep_awake")
                        {
                            vm.SetPreventSleepWhileOpen(true);
                            Populate();
                        }
                        else if (hint == "reset_timers")
                        {
                            vm.ResetAllTimers();
                            Populate();
                        }
                        else
                        {
                            dialogRef?.Hide();
                            onActionHint(hint);
                        }
                    };
                    Grid.SetColumn(fixBtn, 2);
                    row.Children.Add(fixBtn);
                }

                listPanel.Children.Add(new Border
                {
                    BorderBrush = new SolidColorBrush(ColorHelper.FromArgb(65, 148, 163, 184)),
                    BorderThickness = new Thickness(1),
                    CornerRadius = new CornerRadius(7),
                    Padding = new Thickness(10),
                    Child = row
                });
            }
        }

        Populate();

        var root = new StackPanel { Spacing = 10, Width = 620 };
        root.Children.Add(summaryBlock);
        root.Children.Add(new ScrollViewer { MaxHeight = 380, Content = listPanel });

        var dlg = new ContentDialog
        {
            Title = "Sunday Pre-Flight Check",
            PrimaryButtonText = "Re-Run Checks",
            CloseButtonText = "Done",
            Content = root
        };
        dlg.Resources["ContentDialogMaxWidth"] = 700.0;
        dialogRef = dlg;
        dlg.PrimaryButtonClick += (_, args) =>
        {
            args.Cancel = true;
            Populate();
        };
        return dlg;
    }

    public static ContentDialog CreateBoothLockDialog(EngineViewModel vm, Action<string> showNotice, Action onLockStateChanged)
    {
        bool isLocked = vm.IsBoothLocked;
        var pinBox = new PasswordBox
        {
            Header = isLocked ? "Enter Booth PIN to Unlock" : "Optional 4-6 Digit PIN (leave empty for 1-click lock)",
            PlaceholderText = isLocked ? "Booth PIN" : "Optional PIN"
        };
        var errorText = new TextBlock
        {
            Foreground = new SolidColorBrush(ColorHelper.FromArgb(255, 239, 68, 68)),
            FontSize = 11.5,
            Visibility = Visibility.Collapsed
        };

        var stack = new StackPanel { Spacing = 10, Width = 380 };
        stack.Children.Add(new TextBlock
        {
            Text = isLocked
                ? "Volunteer Booth Lock is currently ACTIVE. Unlock to restore editing, deleting, and settings access."
                : "Volunteer Booth Lock hides destructive actions (clear schedule, delete, settings) so volunteers can operate slides and timers with confidence.",
            TextWrapping = TextWrapping.Wrap,
            FontSize = 12,
            Opacity = 0.85
        });
        if (!isLocked || vm.BoothLockHasPin)
        {
            stack.Children.Add(pinBox);
        }
        stack.Children.Add(errorText);

        var dlg = new ContentDialog
        {
            Title = isLocked ? "Unlock Volunteer Booth Mode" : "Enable Volunteer Booth Lock",
            PrimaryButtonText = isLocked ? "Unlock Booth" : "Lock Booth",
            CloseButtonText = "Cancel",
            DefaultButton = ContentDialogButton.Primary,
            Content = stack
        };

        dlg.PrimaryButtonClick += (_, args) =>
        {
            errorText.Visibility = Visibility.Collapsed;
            if (isLocked)
            {
                if (vm.UnlockBooth(pinBox.Password))
                {
                    onLockStateChanged();
                    showNotice("Booth Unlocked — full editing enabled");
                }
                else
                {
                    args.Cancel = true;
                    errorText.Text = "Incorrect PIN. Please try again.";
                    errorText.Visibility = Visibility.Visible;
                }
            }
            else
            {
                if (vm.LockBooth(pinBox.Password))
                {
                    onLockStateChanged();
                    showNotice(vm.BoothLockHasPin
                        ? "Volunteer Booth Lock active (PIN protected)"
                        : "Volunteer Booth Lock active (Safe Operate Mode)");
                }
            }
        };

        return dlg;
    }
}
