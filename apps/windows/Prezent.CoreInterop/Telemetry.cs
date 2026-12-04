using System.Text.Json;
using System.Text.Json.Nodes;

namespace Prezent.CoreInterop;

// Anonymous usage statistics (opt-out; asked at onboarding, or once by a notice for existing installs).
// What is sent is exactly what TelemetryPayload builds: the computer's hardware and Windows version, Prezent's
// version and language, and once a day which features were used (yes/no) with a rough library size. Never library
// content, titles, file paths, device or computer names, network details or account data. Events go to PostHog
// without person profiles and without GeoIP; the PostHog project also discards IPs. The ID is a random GUID made
// on this computer and deleted when sharing is turned off. See docs/TELEMETRY.md.

/// <summary>The computer Prezent runs on, as reported: model class and parts, never names or serial numbers.</summary>
public sealed record TelemetryDevice(
    string OsVersion,
    string CpuArch,
    string CpuModel,
    int CpuCores,
    int RamGb,
    string GpuModel,
    IReadOnlyList<string> Displays,   // "3840x2160"
    string AppVersion,
    string Language);                 // language only ("en"), no region

/// <summary>Features the daily summary reports as used / not used, sampled from app state.</summary>
public static class TelemetryFeatures
{
    public const string AudienceOutput = "audience_output";
    public const string StageOutput = "stage_output";
    public const string LanServer = "lan_stage_display_or_remote";
    public const string Ndi = "ndi_output";
    public const string Recording = "recording";
    public const string Streaming = "rtmp_streaming";
    public const string LiveCaptions = "live_captions";
    public const string LiveVideoInput = "live_video_input";

    public static readonly IReadOnlyList<string> All =
        [AudienceOutput, StageOutput, LanServer, Ndi, Recording, Streaming, LiveCaptions, LiveVideoInput];
}

/// <summary>Builds the exact PostHog batch body. Pure, so tests can check that nothing beyond these fields is sent.</summary>
public static class TelemetryPayload
{
    public static readonly Uri Endpoint = new("https://us.i.posthog.com/batch/");
    /// <summary>Public, write-only project key (it can only add events, never read them).</summary>
    public const string ProjectKey = "phc_kENhHMXx4xU5dPCELDAeADCfD7G8rbzsDBvhcDNLfke7";

    public static string LibrarySizeBucket(int count, bool truncated) =>
        truncated ? "1000+" : count switch
        {
            0 => "0",
            < 50 => "1-49",
            < 200 => "50-199",
            < 500 => "200-499",
            < 1000 => "500-999",
            _ => "1000+"
        };

    public static JsonObject AppStarted(string installId, TelemetryDevice device, string workspaceMode, DateTimeOffset now)
    {
        var props = BaseProperties(installId, device.AppVersion);
        props["$os"] = "Windows";
        props["$os_version"] = device.OsVersion;
        props["cpu_arch"] = device.CpuArch;
        props["cpu_model"] = device.CpuModel;
        props["cpu_cores"] = device.CpuCores;
        props["ram_gb"] = device.RamGb;
        props["gpu_model"] = device.GpuModel;
        props["display_count"] = device.Displays.Count;
        props["displays"] = new JsonArray(device.Displays.Select(d => (JsonNode?)JsonValue.Create(d)).ToArray());
        props["app_language"] = device.Language;
        props["workspace_mode"] = workspaceMode;
        return Event("app_started", props, now);
    }

    public static JsonObject DailyUsage(string installId, string appVersion, string day, IReadOnlyCollection<string> features,
                                        int maxOpenScreens, string librarySize, DateTimeOffset now)
    {
        var props = BaseProperties(installId, appVersion);
        props["day"] = day;
        foreach (var feature in TelemetryFeatures.All) props[$"used_{feature}"] = features.Contains(feature);
        props["max_open_screens"] = maxOpenScreens;
        props["library_size"] = librarySize;
        return Event("daily_usage", props, now);
    }

    public static JsonObject BatchBody(params JsonObject[] events) =>
        new() { ["api_key"] = ProjectKey, ["batch"] = new JsonArray(events) };

    public static string DayString(DateTimeOffset local) => local.ToString("yyyy-MM-dd", System.Globalization.CultureInfo.InvariantCulture);

    private static JsonObject BaseProperties(string installId, string appVersion) => new()
    {
        ["distinct_id"] = installId,
        ["$process_person_profile"] = false,   // anonymous events: PostHog makes no person profile
        ["$geoip_disable"] = true,              // no location lookup
        ["$lib"] = "prezent-windows",
        ["$lib_version"] = appVersion,
        ["platform"] = "windows",
        ["app_version"] = appVersion
    };

    private static JsonObject Event(string name, JsonObject properties, DateTimeOffset now) => new()
    {
        ["event"] = name,
        ["properties"] = properties,
        ["timestamp"] = now.ToUniversalTime().ToString("O")
    };
}

/// <summary>
/// The sharing choice and the day's usage tally, in telemetry.json. Enabled by default; nothing is sent until
/// NoticeShown (onboarding or the one-time notice showed the choice).
/// </summary>
public sealed record TelemetryState(
    bool Enabled = true,
    bool NoticeShown = false,
    string? InstallId = null,
    string? UsageDay = null,
    string[]? UsageFeatures = null,
    int UsageMaxScreens = 0,
    string? UsageLibrarySize = null)
{
    public bool IsActive => Enabled && NoticeShown;

    /// <summary>Turning sharing off also forgets the install ID and the day's tally.</summary>
    public TelemetryState WithEnabled(bool enabled) => enabled
        ? this with { Enabled = true }
        : new TelemetryState(Enabled: false, NoticeShown: NoticeShown);

    public TelemetryState EnsureInstallId() => InstallId is null ? this with { InstallId = Guid.NewGuid().ToString() } : this;

    /// <summary>Starts <paramref name="today"/>'s tally when the stored one is for another day.</summary>
    public TelemetryState ForDay(string today) => UsageDay == today
        ? this
        : this with { UsageDay = today, UsageFeatures = [], UsageMaxScreens = 0, UsageLibrarySize = null };

    public static TelemetryState Load(string path)
    {
        try
        {
            if (File.Exists(path)) return JsonSerializer.Deserialize<TelemetryState>(File.ReadAllText(path)) ?? new();
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException) { }
        return new();
    }

    public void Save(string path)
    {
        try { File.WriteAllText(path, JsonSerializer.Serialize(this)); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
    }
}
