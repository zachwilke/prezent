using System.ComponentModel;
using System.Diagnostics;
using System.Net.Http;

namespace Prezent.CoreInterop;

public enum FirewallStatusKind
{
    Unchecked = 0,
    AllowedFirewallOff,
    AllowedByRule,
    BlockedAllIncoming,
    BlockedAppRule,
    BlockedNoAllowRule,
    BlockedLanProbe,
    Unknown
}

public sealed record FirewallDiagnosis(
    FirewallStatusKind Kind,
    string ExecutablePath,
    ushort Port,
    IReadOnlyList<string> BlockingRuleNames,
    string Summary,
    string Detail,
    bool CanAutoFix)
{
    public static readonly FirewallDiagnosis Unchecked = new(
        FirewallStatusKind.Unchecked, "", 0, Array.Empty<string>(), "", "", false);

    public bool IsBlocking => Kind is
        FirewallStatusKind.BlockedAllIncoming or
        FirewallStatusKind.BlockedAppRule or
        FirewallStatusKind.BlockedNoAllowRule or
        FirewallStatusKind.BlockedLanProbe;

    public bool IsAllowed => Kind is
        FirewallStatusKind.AllowedFirewallOff or
        FirewallStatusKind.AllowedByRule;

    public string FixButtonTitle => Kind == FirewallStatusKind.BlockedAllIncoming
        ? "Disable Block-All & Allow Prezent…"
        : "Allow in Windows Firewall…";
}

public enum FirewallFixOutcomeKind
{
    Applied,
    Cancelled,
    Failed
}

public sealed record FirewallFixResult(FirewallFixOutcomeKind Outcome, string Message = "");

/// <summary>
/// Pure, deterministic parser and official <c>netsh advfirewall</c> command builder for Windows Defender Firewall.
/// Kept platform-neutral inside Prezent.CoreInterop so every firewall state is unit-testable on any OS.
/// </summary>
public static class WindowsFirewallParser
{
    public const string PrezentRuleName = "Prezent Phone Remote";

    public readonly record struct ProfileInfo(bool? IsEnabled, bool BlockInbound, bool BlockAllInbound);

    public static ProfileInfo ParseCurrentProfile(string netshProfileOutput)
    {
        if (string.IsNullOrWhiteSpace(netshProfileOutput))
            return new ProfileInfo(null, false, false);

        bool? enabled = null;
        bool blockInbound = false;
        bool blockAll = false;

        foreach (var rawLine in netshProfileOutput.Split(['\r', '\n'], StringSplitOptions.RemoveEmptyEntries))
        {
            var line = rawLine.Trim();
            if (line.StartsWith("State", StringComparison.OrdinalIgnoreCase))
            {
                var parts = line.Split([' ', '\t'], StringSplitOptions.RemoveEmptyEntries);
                if (parts.Length >= 2)
                {
                    if (parts[^1].Equals("ON", StringComparison.OrdinalIgnoreCase)) enabled = true;
                    else if (parts[^1].Equals("OFF", StringComparison.OrdinalIgnoreCase)) enabled = false;
                }
            }
            else if (line.StartsWith("Firewall Policy", StringComparison.OrdinalIgnoreCase))
            {
                if (line.Contains("BlockInboundAlways", StringComparison.OrdinalIgnoreCase))
                {
                    blockAll = true;
                    blockInbound = true;
                }
                else if (line.Contains("BlockInbound", StringComparison.OrdinalIgnoreCase))
                {
                    blockInbound = true;
                }
            }
        }
        return new ProfileInfo(enabled, blockInbound, blockAll);
    }

    public static (bool HasAllowRule, IReadOnlyList<string> BlockingRuleNames) ParseInboundRules(
        string netshRulesOutput,
        string executablePath,
        ushort port)
    {
        if (string.IsNullOrWhiteSpace(netshRulesOutput))
            return (false, Array.Empty<string>());

        var normExe = NormalizeWinPath(executablePath);
        bool hasAllow = false;
        var blockingNames = new List<string>();

        string ruleName = "";
        bool enabled = false;
        bool isInbound = true;
        string action = "";
        string program = "";
        string protocol = "";
        string localPort = "";

        void FlushRule()
        {
            if (string.IsNullOrWhiteSpace(ruleName) || !enabled || !isInbound) return;

            bool exeMatches = !string.IsNullOrEmpty(normExe) &&
                              !string.IsNullOrEmpty(program) &&
                              NormalizeWinPath(program).Equals(normExe, StringComparison.OrdinalIgnoreCase);
            bool programIsAny = string.IsNullOrEmpty(program) ||
                                program.Equals("Any", StringComparison.OrdinalIgnoreCase);
            bool protocolMatches = string.IsNullOrEmpty(protocol) ||
                                   protocol.Equals("Any", StringComparison.OrdinalIgnoreCase) ||
                                   protocol.Equals("TCP", StringComparison.OrdinalIgnoreCase);
            bool portMatches = PortMatchesSpec(localPort, port);

            if (action.Equals("Block", StringComparison.OrdinalIgnoreCase))
            {
                // Explicit inbound block rule targeting Prezent's executable (often created when dismissing Windows Security Alert)
                if (exeMatches && protocolMatches && portMatches)
                {
                    if (!blockingNames.Contains(ruleName, StringComparer.OrdinalIgnoreCase))
                        blockingNames.Add(ruleName);
                }
            }
            else if (action.Equals("Allow", StringComparison.OrdinalIgnoreCase))
            {
                if ((exeMatches && protocolMatches && portMatches) ||
                    (programIsAny && protocolMatches && !string.IsNullOrEmpty(localPort) &&
                     !localPort.Equals("Any", StringComparison.OrdinalIgnoreCase) && portMatches))
                {
                    hasAllow = true;
                }
            }
        }

        foreach (var rawLine in netshRulesOutput.Split(['\r', '\n'], StringSplitOptions.RemoveEmptyEntries))
        {
            var line = rawLine.Trim();
            int colon = line.IndexOf(':');
            if (colon <= 0) continue;

            var key = line[..colon].Trim();
            var val = line[(colon + 1)..].Trim();

            if (key.Equals("Rule Name", StringComparison.OrdinalIgnoreCase))
            {
                FlushRule();
                ruleName = val;
                enabled = false;
                isInbound = true;
                action = "";
                program = "";
                protocol = "";
                localPort = "";
            }
            else if (key.Equals("Enabled", StringComparison.OrdinalIgnoreCase))
            {
                enabled = val.Equals("Yes", StringComparison.OrdinalIgnoreCase) ||
                          val.Equals("True", StringComparison.OrdinalIgnoreCase);
            }
            else if (key.Equals("Direction", StringComparison.OrdinalIgnoreCase))
            {
                isInbound = val.Equals("In", StringComparison.OrdinalIgnoreCase) ||
                            val.Equals("Inbound", StringComparison.OrdinalIgnoreCase);
            }
            else if (key.Equals("Action", StringComparison.OrdinalIgnoreCase))
            {
                action = val;
            }
            else if (key.Equals("Program", StringComparison.OrdinalIgnoreCase))
            {
                program = val;
            }
            else if (key.Equals("Protocol", StringComparison.OrdinalIgnoreCase))
            {
                protocol = val;
            }
            else if (key.Equals("LocalPort", StringComparison.OrdinalIgnoreCase))
            {
                localPort = val;
            }
        }
        FlushRule();

        return (hasAllow, blockingNames);
    }

    public static bool PortMatchesSpec(string spec, ushort targetPort)
    {
        if (string.IsNullOrWhiteSpace(spec) || spec.Equals("Any", StringComparison.OrdinalIgnoreCase))
            return true;

        foreach (var part in spec.Split(',', StringSplitOptions.RemoveEmptyEntries))
        {
            var trimmed = part.Trim();
            int dash = trimmed.IndexOf('-');
            if (dash > 0)
            {
                if (int.TryParse(trimmed[..dash], out int lo) &&
                    int.TryParse(trimmed[(dash + 1)..], out int hi) &&
                    targetPort >= lo && targetPort <= hi)
                    return true;
            }
            else if (int.TryParse(trimmed, out int exact) && exact == targetPort)
            {
                return true;
            }
        }
        return false;
    }

    public static FirewallDiagnosis Evaluate(
        string currentProfileOutput,
        string inboundRulesOutput,
        string executablePath,
        string lanHost,
        ushort port,
        bool lanProbeBlocked)
    {
        var profile = ParseCurrentProfile(currentProfileOutput);
        bool canFix = !string.IsNullOrWhiteSpace(executablePath) && port > 0;

        if (profile.IsEnabled == false)
        {
            if (lanProbeBlocked)
                return LanProbeDiagnosis(executablePath, lanHost, port, canFix);

            return new FirewallDiagnosis(
                FirewallStatusKind.AllowedFirewallOff,
                executablePath,
                port,
                Array.Empty<string>(),
                "Windows Defender Firewall is off — Phone Remote is reachable on local Wi-Fi.",
                $"No Windows Defender Firewall rule is blocking port {port}.",
                false);
        }

        if (profile.IsEnabled == true)
        {
            var (hasAllow, blockingNames) = ParseInboundRules(inboundRulesOutput, executablePath, port);

            if (profile.BlockAllInbound)
            {
                return new FirewallDiagnosis(
                    FirewallStatusKind.BlockedAllIncoming,
                    executablePath,
                    port,
                    blockingNames,
                    "Windows Firewall is set to “Block all incoming connections” — phones on Wi-Fi cannot reach Prezent.",
                    "Windows Firewall's Block-All policy rejects every incoming connection even for allowed apps. Click “Disable Block-All & Allow Prezent…” to fix it.",
                    canFix);
            }

            if (blockingNames.Count > 0)
            {
                return new FirewallDiagnosis(
                    FirewallStatusKind.BlockedAppRule,
                    executablePath,
                    port,
                    blockingNames,
                    "Windows Defender Firewall has an active block rule for Prezent — phones on Wi-Fi cannot connect.",
                    $"Found {blockingNames.Count} inbound block rule(s) targeting Prezent. Click “Allow in Windows Firewall…” to remove the block and permit port {port}.",
                    canFix);
            }

            if (hasAllow)
            {
                if (lanProbeBlocked)
                    return LanProbeDiagnosis(executablePath, lanHost, port, canFix);

                return new FirewallDiagnosis(
                    FirewallStatusKind.AllowedByRule,
                    executablePath,
                    port,
                    Array.Empty<string>(),
                    $"Windows Defender Firewall allows Prezent Phone Remote (port {port}).",
                    $"Phones on the same Wi-Fi network can reach Prezent on port {port}.",
                    false);
            }

            if (profile.BlockInbound)
            {
                return new FirewallDiagnosis(
                    FirewallStatusKind.BlockedNoAllowRule,
                    executablePath,
                    port,
                    Array.Empty<string>(),
                    $"Windows Defender Firewall is blocking incoming Wi-Fi connections to Prezent on port {port}.",
                    $"Prezent does not have a Windows Firewall inbound allow rule for TCP port {port} yet. Click “Allow in Windows Firewall…” to add one.",
                    canFix);
            }
        }

        if (lanProbeBlocked)
            return LanProbeDiagnosis(executablePath, lanHost, port, canFix);

        return new FirewallDiagnosis(
            FirewallStatusKind.Unknown,
            executablePath,
            port,
            Array.Empty<string>(),
            "Could not verify Windows Firewall status.",
            $"If your phone cannot connect, allow Prezent on TCP port {port} in Windows Defender Firewall.",
            canFix);
    }

    /// <summary>
    /// Produces the official <c>netsh advfirewall</c> commands run via Windows UAC elevation when the user clicks Fix.
    /// Scoped strictly to Prezent's executable and exact TCP port.
    /// </summary>
    public static IReadOnlyList<string> BuildElevatedFixCommands(FirewallDiagnosis diag)
    {
        var cmds = new List<string>();
        if (diag.Kind == FirewallStatusKind.BlockedAllIncoming)
        {
            cmds.Add("netsh advfirewall set currentprofile firewallpolicy blockinbound,allowoutbound");
        }
        foreach (var badRule in diag.BlockingRuleNames)
        {
            var safe = SanitizeNetshValue(badRule);
            if (!string.IsNullOrEmpty(safe))
                cmds.Add($"netsh advfirewall firewall delete rule name=\"{safe}\" dir=in");
        }
        cmds.Add($"netsh advfirewall firewall delete rule name=\"{PrezentRuleName}\" dir=in");

        var safeExe = SanitizeNetshValue(diag.ExecutablePath);
        if (!string.IsNullOrEmpty(safeExe) && diag.Port > 0)
        {
            cmds.Add(
                $"netsh advfirewall firewall add rule name=\"{PrezentRuleName}\" dir=in action=allow " +
                $"program=\"{safeExe}\" protocol=TCP localport={diag.Port} profile=private,domain,public enable=yes");
        }
        return cmds;
    }

    private static FirewallDiagnosis LanProbeDiagnosis(string exePath, string lanHost, ushort port, bool canFix)
    {
        var label = string.IsNullOrWhiteSpace(lanHost) ? $"port {port}" : $"{lanHost}:{port}";
        return new FirewallDiagnosis(
            FirewallStatusKind.BlockedLanProbe,
            exePath,
            port,
            Array.Empty<string>(),
            $"A local firewall appears to be blocking Prezent's Wi-Fi web server ({label}).",
            $"Prezent is listening locally, but a reachability check to {label} failed. Allow Prezent in Windows Firewall or check third-party security software.",
            canFix);
    }

    public static string SanitizeNetshValue(string value)
    {
        if (string.IsNullOrWhiteSpace(value)) return "";
        // Strip characters that could break cmd.exe/netsh double-quoted values
        return value.Replace("\"", "").Replace("\r", "").Replace("\n", "").Replace("&", "").Replace("|", "").Replace("^", "").Trim();
    }

    private static string NormalizeWinPath(string p)
    {
        if (string.IsNullOrWhiteSpace(p)) return "";
        var expanded = Environment.ExpandEnvironmentVariables(p.Trim().Trim('"'));
        return expanded.Replace('/', '\\').TrimEnd('\\');
    }
}

/// <summary>
/// Runtime Windows Defender Firewall inspector and UAC-elevated allow-rule helper.
/// </summary>
public static class WindowsFirewallService
{
    public static async Task<FirewallDiagnosis> InspectAsync(string lanHost, ushort port)
    {
        if (!OperatingSystem.IsWindows())
            return FirewallDiagnosis.Unchecked;

        var exePath = Environment.ProcessPath ?? "";
        return await Task.Run(async () =>
        {
            var profileOut = RunNetsh("advfirewall show currentprofile");
            var rulesOut = RunNetsh("advfirewall firewall show rule name=all dir=in verbose");
            bool probeBlocked = await CheckLanProbeBlockedAsync(lanHost, port).ConfigureAwait(false);
            return WindowsFirewallParser.Evaluate(profileOut, rulesOut, exePath, lanHost, port, probeBlocked);
        }).ConfigureAwait(false);
    }

    public static async Task<FirewallFixResult> ApplyFixWithUacAsync(FirewallDiagnosis diag)
    {
        if (!OperatingSystem.IsWindows())
            return new FirewallFixResult(FirewallFixOutcomeKind.Failed, "Windows Firewall fix is only supported on Windows.");

        var cmds = WindowsFirewallParser.BuildElevatedFixCommands(diag);
        if (cmds.Count == 0)
            return new FirewallFixResult(FirewallFixOutcomeKind.Failed, "No firewall rule commands to apply.");

        var tempScript = Path.Combine(Path.GetTempPath(), $"prezent_fw_{Guid.NewGuid():N}.cmd");
        try
        {
            var scriptLines = new List<string> { "@echo off" };
            scriptLines.AddRange(cmds);
            await File.WriteAllLinesAsync(tempScript, scriptLines).ConfigureAwait(false);

            var psi = new ProcessStartInfo
            {
                FileName = "cmd.exe",
                Arguments = $"/c \"{tempScript}\"",
                UseShellExecute = true,
                Verb = "runas",
                WindowStyle = ProcessWindowStyle.Hidden
            };

            using var proc = Process.Start(psi);
            if (proc is null)
                return new FirewallFixResult(FirewallFixOutcomeKind.Failed, "Could not launch Windows Firewall elevation.");

            await proc.WaitForExitAsync().ConfigureAwait(false);
            return proc.ExitCode == 0
                ? new FirewallFixResult(FirewallFixOutcomeKind.Applied)
                : new FirewallFixResult(FirewallFixOutcomeKind.Failed, $"Windows Firewall update exited with code {proc.ExitCode}.");
        }
        catch (Win32Exception ex) when (ex.NativeErrorCode == 1223)
        {
            return new FirewallFixResult(FirewallFixOutcomeKind.Cancelled, "Firewall update cancelled.");
        }
        catch (Exception ex)
        {
            return new FirewallFixResult(FirewallFixOutcomeKind.Failed, ex.Message);
        }
        finally
        {
            try { if (File.Exists(tempScript)) File.Delete(tempScript); } catch { }
        }
    }

    public static void OpenWindowsFirewallSettings()
    {
        if (!OperatingSystem.IsWindows()) return;
        try
        {
            Process.Start(new ProcessStartInfo { FileName = "wf.msc", UseShellExecute = true });
        }
        catch
        {
            try
            {
                Process.Start(new ProcessStartInfo { FileName = "ms-settings:windowsdefender", UseShellExecute = true });
            }
            catch { }
        }
    }

    private static string RunNetsh(string args)
    {
        try
        {
            using var proc = new Process
            {
                StartInfo = new ProcessStartInfo
                {
                    FileName = "netsh.exe",
                    Arguments = args,
                    RedirectStandardOutput = true,
                    RedirectStandardError = true,
                    UseShellExecute = false,
                    CreateNoWindow = true
                }
            };
            proc.Start();
            var output = proc.StandardOutput.ReadToEnd();
            proc.WaitForExit(4000);
            return output;
        }
        catch
        {
            return "";
        }
    }

    private static async Task<bool> CheckLanProbeBlockedAsync(string lanHost, ushort port)
    {
        if (port == 0 || string.IsNullOrWhiteSpace(lanHost) ||
            lanHost.Equals("localhost", StringComparison.OrdinalIgnoreCase) ||
            lanHost == "127.0.0.1")
            return false;

        if (!await ProbeHeadAsync("127.0.0.1", port).ConfigureAwait(false))
            return false;
        return !await ProbeHeadAsync(lanHost, port).ConfigureAwait(false);
    }

    private static async Task<bool> ProbeHeadAsync(string host, ushort port)
    {
        try
        {
            using var client = new HttpClient { Timeout = TimeSpan.FromMilliseconds(1200) };
            using var req = new HttpRequestMessage(HttpMethod.Head, $"http://{host}:{port}/stage");
            using var resp = await client.SendAsync(req).ConfigureAwait(false);
            return (int)resp.StatusCode == 200;
        }
        catch
        {
            return false;
        }
    }
}
