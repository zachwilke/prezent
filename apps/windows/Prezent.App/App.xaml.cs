using Microsoft.UI;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Prezent.CoreInterop;

namespace Prezent.App;

/// <summary>Appends unexpected errors to %LocalAppData%\Prezent\crash.log. Never throws.</summary>
internal static class CrashLog
{
    private static readonly object Gate = new();

    public static void Write(string where, Exception? ex)
    {
        try
        {
            var dir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Prezent");
            Directory.CreateDirectory(dir);
            lock (Gate)
            {
                File.AppendAllText(Path.Combine(dir, "crash.log"), $"{DateTime.UtcNow:O} [{where}] {ex}{Environment.NewLine}");
            }
        }
        catch
        {
            // Logging is best effort: a full disk must not turn one error into two.
        }
    }
}

public partial class App : Application
{
    private Window? _mainWindow;
    private readonly string _appDataDir =
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Prezent");

    public App()
    {
        InitializeComponent();

        // A bug in one handler must not end the service: log it and keep the operator window and the
        // audience output running.
        UnhandledException += (_, e) =>
        {
            CrashLog.Write("UI thread", e.Exception);
            e.Handled = true;
        };
        TaskScheduler.UnobservedTaskException += (_, e) =>
        {
            CrashLog.Write("background task", e.Exception);
            e.SetObserved();
        };
        // Cannot be marked handled (the runtime is already going down): the log entry is what is left.
        AppDomain.CurrentDomain.UnhandledException += (_, e) => CrashLog.Write("fatal", e.ExceptionObject as Exception);
    }

    protected override void OnLaunched(LaunchActivatedEventArgs args)
    {
        try
        {
            Directory.CreateDirectory(_appDataDir);
        }
        catch (Exception ex)
        {
            CrashLog.Write("startup", ex);
            ShowStartupProblem($"The folder '{_appDataDir}' could not be created: {ex.Message}", dbPath: null);
            return;
        }
        OpenLibrary(Path.Combine(_appDataDir, "prezent.sqlite3"));
    }

    // Opens the library and shows the operator window. When the library cannot be opened the operator
    // decides what happens next: the app never quietly carries on with an empty or temporary one.
    private void OpenLibrary(string dbPath)
    {
        EngineViewModel vm;
        try
        {
            // Sub-1s cold launch: load only Schedule + Active Shell synchronously, defer D3D11 & Library/Bibles until first frame!
            vm = new EngineViewModel(dbPath, enableGpuRenderer: false, deferSecondaryRefresh: true);
        }
        catch (EngineCreateException ex)
        {
            ShowStartupProblem(ex.Reason, dbPath, ex.Code);
            return;
        }
        catch (Exception ex)
        {
            // Native libraries missing, or from a different version than the app (ABI check).
            CrashLog.Write("startup", ex);
            ShowStartupProblem(ex.Message, dbPath: null);
            return;
        }

        MainWindow window;
        try
        {
            window = new MainWindow(vm, _appDataDir);
        }
        catch (Exception ex)
        {
            vm.Dispose();
            CrashLog.Write("startup", ex);
            ShowStartupProblem(ex.Message, dbPath: null);
            return;
        }
        ReplaceWindow(window);
    }

    // The new window is shown before the old one closes, so the app is never left without a window.
    private void ReplaceWindow(Window window)
    {
        var previous = _mainWindow;
        _mainWindow = window;
        window.Activate();
        previous?.Close();
    }

    // `dbPath` is the library that failed to open, or null when the problem is not the library
    // (then the only choice is to quit). `code` says why it failed, which decides what is safe to
    // offer: a library that is merely in use, read-only or from a newer Prezent is intact, and
    // setting it aside would hide the operator's songs and services behind an empty one.
    private void ShowStartupProblem(string reason, string? dbPath, PrezentCreateError code = PrezentCreateError.Internal)
    {
        var (heading, explanation) = (dbPath, code) switch
        {
            (null, _) => ("Prezent could not start", ""),
            (_, PrezentCreateError.AlreadyOpen) => ("Prezent is already running",
                "Another copy of Prezent has your library open. Use that copy, or close it and start Prezent again."),
            (_, PrezentCreateError.ReadOnly) => ("Prezent cannot save to your library",
                "The library file or its folder cannot be written to. Check that the disk is not full or write-protected " +
                "and that you are allowed to change files in that folder, then start Prezent again."),
            (_, PrezentCreateError.NewerSchema) => ("Update Prezent to open your library",
                "Your library was saved by a newer version of Prezent. Install the latest Prezent on this computer to open it."),
            (_, PrezentCreateError.Corrupt) => ("Your library is damaged",
                "The library file cannot be read as a Prezent library."),
            _ => ("Prezent could not open your library",
                "The library could not be read. This is often temporary: a disconnected drive, a file another program is holding, or security software scanning it. Restart the computer and try again first.")
        };
        // Moving a library aside is only offered when the file itself is, or may be, the problem.
        var mayMoveAside = code is PrezentCreateError.Corrupt or PrezentCreateError.Io or PrezentCreateError.Internal;

        var detail = new TextBlock { Text = reason, TextWrapping = TextWrapping.Wrap, IsTextSelectionEnabled = true };
        var panel = new StackPanel { Spacing = 12, Padding = new Thickness(28), MaxWidth = 640, HorizontalAlignment = HorizontalAlignment.Left };
        panel.Children.Add(new TextBlock { Text = heading, FontSize = 22, TextWrapping = TextWrapping.Wrap });
        if (explanation.Length != 0) panel.Children.Add(new TextBlock { Text = explanation, TextWrapping = TextWrapping.Wrap });
        panel.Children.Add(detail);

        if (dbPath is not null)
        {
            panel.Children.Add(new TextBlock
            {
                Text = "Your library file has not been changed. Choose how to continue:",
                TextWrapping = TextWrapping.Wrap
            });

            if (mayMoveAside)
            {
                var startFresh = new Button { Content = "Set this library aside and start a new one" };
                startFresh.Click += (_, _) =>
                {
                    if (PrezentNative.QuarantineDatabase(dbPath) is null)
                    {
                        detail.Text = reason + "\n\nThe library could not be moved aside. If another copy of Prezent is running, close it and try again.";
                        return;
                    }
                    OpenLibrary(dbPath);
                };
                panel.Children.Add(startFresh);
                panel.Children.Add(new TextBlock
                {
                    Text = code == PrezentCreateError.Corrupt
                        ? "The existing file is kept in the same folder under a new name, so it can still be repaired or restored."
                        : "Warning: your library may be perfectly fine. Only do this if restarting did not help. Prezent then starts with an empty library; " +
                          "the existing file is kept in the same folder under a new name.",
                    TextWrapping = TextWrapping.Wrap,
                    FontSize = 12
                });
            }

            var temporary = new Button { Content = "Continue without saving (temporary session)" };
            temporary.Click += (_, _) => OpenLibrary(":memory:");
            panel.Children.Add(temporary);
            panel.Children.Add(new TextBlock
            {
                Text = "Gets you through this service: nothing you change is saved, and a warning stays on screen to say so.",
                TextWrapping = TextWrapping.Wrap,
                FontSize = 12
            });
        }

        var quit = new Button { Content = "Quit Prezent" };
        quit.Click += (_, _) => Exit();
        panel.Children.Add(quit);

        var root = new Grid
        {
            RequestedTheme = ElementTheme.Dark,
            Background = new SolidColorBrush(ColorHelper.FromArgb(255, 24, 24, 27))
        };
        root.Children.Add(new ScrollViewer { Content = panel });
        ReplaceWindow(new Window { Title = "Prezent", Content = root });
    }
}
