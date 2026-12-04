using System.Text.Json;
using System.Xml.Linq;

namespace Prezent.CoreInterop;

/// <summary>A newer Prezent release found in the update feed.</summary>
public sealed record AppUpdateOffer(Version Version, Uri PackageUri)
{
    public string DisplayVersion => AppUpdateFeed.DisplayVersion(Version);
}

/// <summary>
/// The Windows update feed: Prezent.appinstaller at the stable "latest release" URL (written by
/// packaging/windows/generate_appinstaller.py). Prezent checks it itself; Windows never updates Prezent on its own.
/// </summary>
public static class AppUpdateFeed
{
    public static readonly Uri FeedUri = new("https://github.com/zachwilke/prezent/releases/latest/download/Prezent.appinstaller");
    public static readonly Uri ReleasesPageUri = new("https://github.com/zachwilke/prezent/releases/latest");
    public static readonly TimeSpan CheckInterval = TimeSpan.FromHours(24);
    private const int MaxFeedBytes = 64 * 1024;

    /// <summary>MainPackage version and package URL from an .appinstaller file, or null when it has none.</summary>
    public static AppUpdateOffer? ParseAppInstaller(string xml)
    {
        XDocument doc;
        try { doc = XDocument.Parse(xml); }
        catch (System.Xml.XmlException) { return null; }
        var main = doc.Root?.Elements().FirstOrDefault(e => e.Name.LocalName == "MainPackage");
        if (main is null) return null;
        if (!Version.TryParse((string?)main.Attribute("Version"), out var version)) return null;
        if (!Uri.TryCreate((string?)main.Attribute("Uri"), UriKind.Absolute, out var uri) || uri.Scheme != Uri.UriSchemeHttps) return null;
        return new AppUpdateOffer(Normalize(version), uri);
    }

    /// <summary>True when <paramref name="offered"/> is a later version than <paramref name="current"/>.</summary>
    public static bool IsNewer(Version offered, Version current) => Normalize(offered) > Normalize(current);

    /// <summary>Whether a scheduled check is due (none yet, the last one is a day old, or the clock went back).</summary>
    public static bool IsCheckDue(DateTimeOffset? lastCheck, DateTimeOffset now) =>
        lastCheck is null || now - lastCheck.Value >= CheckInterval || lastCheck.Value > now;

    /// <summary>"1.7.0" for 1.7.0.0; the fourth part only when it is set.</summary>
    public static string DisplayVersion(Version v)
    {
        var n = Normalize(v);
        return n.Revision > 0 ? n.ToString(4) : n.ToString(3);
    }

    /// <summary>Downloads and parses the feed; null when it holds no usable package.</summary>
    public static async Task<AppUpdateOffer?> FetchAsync(HttpClient http, CancellationToken cancel)
    {
        using var response = await http.GetAsync(FeedUri, HttpCompletionOption.ResponseHeadersRead, cancel);
        response.EnsureSuccessStatusCode();
        await using var stream = await response.Content.ReadAsStreamAsync(cancel);
        var buffer = new byte[MaxFeedBytes];
        int total = 0, read;
        while (total < buffer.Length && (read = await stream.ReadAsync(buffer.AsMemory(total), cancel)) > 0) total += read;
        if (total == buffer.Length) throw new InvalidDataException("The update feed is larger than expected.");
        return ParseAppInstaller(System.Text.Encoding.UTF8.GetString(buffer, 0, total));
    }

    private static Version Normalize(Version v) =>
        new(Math.Max(0, v.Major), Math.Max(0, v.Minor), Math.Max(0, v.Build), Math.Max(0, v.Revision));
}

/// <summary>
/// Settings > General > Software Updates. Defaults: check daily and notify; download and install only when the
/// operator chooses (or turns on automatic installs, which apply when Prezent is closed).
/// </summary>
public sealed record AppUpdatePreferences(bool AutomaticallyCheck = true, bool AutomaticallyInstall = false, DateTimeOffset? LastCheck = null)
{
    public static AppUpdatePreferences Load(string path)
    {
        try
        {
            if (File.Exists(path)) return JsonSerializer.Deserialize<AppUpdatePreferences>(File.ReadAllText(path)) ?? new();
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
