using System.Diagnostics;
using Microsoft.UI;
using Microsoft.UI.Text;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Prezent.CoreInterop;

namespace Prezent.App.Controls;

/// <summary>
/// Tier 4.2: Windows On-Device Live Captions Bridge (local whisper.cpp / speech CLI process + manual input)
/// and WCAG AAA congregational phone reader (/captions) QR dialog. Zero cloud dependency, zero telemetry.
/// </summary>
public sealed class WindowsLiveCaptionsBridge : IDisposable
{
    private Process? _process;
    private bool _disposed;

    public bool IsRunning => _process is { HasExited: false };
    public string StatusText { get; private set; } = "Ready (Offline On-Device Captions / whisper.cpp CLI)";

    public bool StartWhisperCli(string executablePath, string arguments, Action<string, bool> onCaption, Action<string> onStatus)
    {
        Stop();
        if (string.IsNullOrWhiteSpace(executablePath) || !File.Exists(executablePath))
        {
            StatusText = "Point to local whisper-stream.exe / whisper-cli.exe (or type live captions manually below).";
            onStatus(StatusText);
            return false;
        }
        try
        {
            var psi = new ProcessStartInfo
            {
                FileName = executablePath.Trim(),
                Arguments = string.IsNullOrWhiteSpace(arguments) ? "--step 1500 --length 4000" : arguments.Trim(),
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                UseShellExecute = false,
                CreateNoWindow = true
            };
            var proc = new Process { StartInfo = psi, EnableRaisingEvents = true };
            proc.OutputDataReceived += (_, e) =>
            {
                if (string.IsNullOrWhiteSpace(e.Data)) return;
                var line = e.Data.Trim();
                if (!string.IsNullOrEmpty(line)) onCaption(line, true);
            };
            proc.Exited += (_, _) =>
            {
                StatusText = "Local speech process exited.";
                onStatus(StatusText);
            };
            if (!proc.Start())
            {
                StatusText = "Could not launch local speech executable.";
                onStatus(StatusText);
                return false;
            }
            proc.BeginOutputReadLine();
            _process = proc;
            StatusText = $"Listening offline via {Path.GetFileName(executablePath)}";
            onStatus(StatusText);
            return true;
        }
        catch (Exception ex)
        {
            StatusText = $"Speech bridge error: {ex.Message}";
            onStatus(StatusText);
            return false;
        }
    }

    public void Stop()
    {
        try
        {
            if (_process is { HasExited: false })
            {
                _process.Kill(entireProcessTree: true);
            }
        }
        catch { }
        try { _process?.Dispose(); } catch { }
        _process = null;
        StatusText = "Stopped";
    }

    public void Dispose()
    {
        if (_disposed) return;
        _disposed = true;
        Stop();
    }

    public static ContentDialog CreateDialog(
        EngineViewModel vm,
        WindowsLiveCaptionsBridge bridge,
        string lanHost,
        ushort stagePort,
        bool stageServerRunning,
        Action toggleStageServer,
        Action<string> showNotice)
    {
        var enableToggle = new ToggleSwitch
        {
            Header = "Show Live Captions Overlay on Screens",
            OnContent = "Visible",
            OffContent = "Hidden",
            IsOn = vm.GetProductionStatus().LiveCaptionsEnabled != 0
        };
        enableToggle.Toggled += (_, _) => vm.SetLiveCaptionsEnabled(enableToggle.IsOn);

        var statusText = new TextBlock { Text = bridge.StatusText, FontSize = 11.5, Opacity = 0.85, TextWrapping = TextWrapping.Wrap };
        var exeBox = new TextBox
        {
            Header = "Optional Local whisper.cpp / whisper-stream.exe Path (100% Free & Offline)",
            PlaceholderText = @"C:\Tools\whisper\whisper-stream.exe"
        };
        var argsBox = new TextBox
        {
            Header = "Arguments",
            Text = "-m ggml-base.en.bin --step 1500 --length 4000"
        };

        var startStopBtn = new Button
        {
            Content = bridge.IsRunning ? "Stop Offline Speech Bridge" : "Start Offline Speech Bridge"
        };
        startStopBtn.Click += (_, _) =>
        {
            if (bridge.IsRunning)
            {
                bridge.Stop();
                statusText.Text = bridge.StatusText;
                startStopBtn.Content = "Start Offline Speech Bridge";
            }
            else
            {
                vm.SetLiveCaptionsEnabled(true);
                enableToggle.IsOn = true;
                bool ok = bridge.StartWhisperCli(
                    exeBox.Text,
                    argsBox.Text,
                    (text, isFinal) => vm.PushLiveCaption(text, isFinal),
                    st => statusText.Text = st);
                if (ok) startStopBtn.Content = "Stop Offline Speech Bridge";
            }
        };

        var manualInput = new TextBox
        {
            Header = "Manual / Live Caption Line (broadcasts immediately to screens & /captions)",
            PlaceholderText = "Type a caption or translation line and click Push…"
        };
        var pushBtn = new Button { Content = "Push Caption" };
        pushBtn.Click += (_, _) =>
        {
            var txt = manualInput.Text.Trim();
            if (!string.IsNullOrEmpty(txt))
            {
                if (!enableToggle.IsOn) { vm.SetLiveCaptionsEnabled(true); enableToggle.IsOn = true; }
                vm.PushLiveCaption(txt, isFinal: true);
                manualInput.Text = "";
                showNotice($"Live caption pushed: {txt}");
            }
        };
        var clearBtn = new Button { Content = "Clear" };
        clearBtn.Click += (_, _) => vm.PushLiveCaption("", isFinal: true);

        var pushRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        pushRow.Children.Add(pushBtn);
        pushRow.Children.Add(clearBtn);

        var leftCol = new StackPanel { Spacing = 10, Width = 390 };
        leftCol.Children.Add(enableToggle);
        leftCol.Children.Add(exeBox);
        leftCol.Children.Add(argsBox);
        leftCol.Children.Add(startStopBtn);
        leftCol.Children.Add(statusText);
        leftCol.Children.Add(manualInput);
        leftCol.Children.Add(pushRow);

        var rightCol = new StackPanel { Spacing = 8, Width = 220, HorizontalAlignment = HorizontalAlignment.Center };
        rightCol.Children.Add(new TextBlock
        {
            Text = "CONGREGATIONAL /captions QR",
            FontSize = 11,
            FontWeight = FontWeights.SemiBold,
            Foreground = new SolidColorBrush(ColorHelper.FromArgb(255, 34, 211, 238)),
            HorizontalAlignment = HorizontalAlignment.Center
        });

        var captionsUrl = vm.BuildCaptionsUrl(string.IsNullOrWhiteSpace(lanHost) ? "localhost" : lanHost, stagePort > 0 ? stagePort : (ushort)48720);
        if (stageServerRunning)
        {
            var qr = new QrCodeControl(172);
            qr.SetPayload(captionsUrl);
            rightCol.Children.Add(qr);
            rightCol.Children.Add(new TextBlock
            {
                Text = captionsUrl,
                FontSize = 10.5,
                FontFamily = new FontFamily("Consolas"),
                TextWrapping = TextWrapping.Wrap,
                TextAlignment = TextAlignment.Center,
                IsTextSelectionEnabled = true
            });
            var copyBtn = new Button { Content = "Copy /captions URL", HorizontalAlignment = HorizontalAlignment.Stretch };
            copyBtn.Click += (_, _) =>
            {
                var dp = new global::Windows.ApplicationModel.DataTransfer.DataPackage();
                dp.SetText(captionsUrl);
                global::Windows.ApplicationModel.DataTransfer.Clipboard.SetContent(dp);
                showNotice("Copied congregational /captions URL");
            };
            rightCol.Children.Add(copyBtn);
        }
        else
        {
            rightCol.Children.Add(new TextBlock
            {
                Text = "Enable Local Wi-Fi Server so congregation phones can scan and read WCAG AAA live captions offline.",
                FontSize = 11,
                TextWrapping = TextWrapping.Wrap,
                Opacity = 0.85
            });
            var startSrvBtn = new Button { Content = "Enable Wi-Fi Server", HorizontalAlignment = HorizontalAlignment.Stretch };
            startSrvBtn.Click += (_, _) =>
            {
                toggleStageServer();
                showNotice("Started local Wi-Fi server — reopen Captions for QR code");
            };
            rightCol.Children.Add(startSrvBtn);
        }

        var root = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 18 };
        root.Children.Add(leftCol);
        root.Children.Add(rightCol);

        var dlg = new ContentDialog
        {
            Title = "On-Device Live Captions & Congregational Phone Reader (/captions)",
            CloseButtonText = "Done",
            Content = root
        };
        dlg.Resources["ContentDialogMaxWidth"] = 720.0;
        return dlg;
    }
}
