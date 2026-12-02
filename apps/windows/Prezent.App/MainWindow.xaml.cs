using Microsoft.UI.Xaml;
using Prezent.App.Shells;
using Prezent.CoreInterop;

namespace Prezent.App;

public sealed partial class MainWindow : Window
{
    private readonly EngineViewModel _vm;
    private readonly ProStudioShell _studioShell;
    private readonly ClassicScheduleShell _classicShell;

    public MainWindow()
    {
        InitializeComponent();

        var appData = Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
            "Prezent");
        Directory.CreateDirectory(appData);
        var dbPath = Path.Combine(appData, "prezent.sqlite3");

        _vm = new EngineViewModel(dbPath, enableGpuRenderer: true);
        _studioShell = new ProStudioShell(_vm);
        _classicShell = new ClassicScheduleShell(_vm);

        WorkspaceShellHost.Content = _vm.WorkspaceMode == PrezentWorkspaceMode.Classic
            ? _classicShell
            : _studioShell;

        Closed += (_, _) => _vm.Dispose();
    }

    private void OnStudioModeChecked(object sender, RoutedEventArgs e)
    {
        if (_vm is null) return;
        _vm.SetWorkspaceMode(PrezentWorkspaceMode.Studio);
        WorkspaceShellHost.Content = _studioShell;
    }

    private void OnClassicModeChecked(object sender, RoutedEventArgs e)
    {
        if (_vm is null) return;
        _vm.SetWorkspaceMode(PrezentWorkspaceMode.Classic);
        WorkspaceShellHost.Content = _classicShell;
    }

    private void OnToggleAudienceOutput(object sender, RoutedEventArgs e)
    {
        _vm.ToggleAudienceOutput();
        AudienceOutputButton.Content = _vm.IsAudienceOutputOpen
            ? "Close Audience Output"
            : "Audience Fullscreen (D3D11)";
    }
}
