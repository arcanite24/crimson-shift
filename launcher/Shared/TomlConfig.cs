using System.Text;

namespace CrimsonShift.Launcher.Setup;

/// <summary>Flat TOML reader/writer for user/config/crimson_shift.toml that preserves
/// comments, section headers, and every unrelated key verbatim.</summary>
public static class TomlConfig
{
    public static Dictionary<string, string> ReadFlat(string path)
    {
        var map = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        if (!File.Exists(path)) return map;
        try
        {
            foreach (var raw in File.ReadAllLines(path))
            {
                var line = raw.Trim();
                if (line.Length == 0 || line.StartsWith('#') || line.StartsWith('[')) continue;
                var eq = line.IndexOf('=');
                if (eq <= 0) continue;
                var key = line[..eq].Trim();
                var val = line[(eq + 1)..].Trim();
                if (val.StartsWith('"'))
                {
                    var close = val.IndexOf('"', 1);
                    val = close > 0 ? val[1..close] : val.Trim('"');
                }
                else
                {
                    var hash = val.IndexOf('#');
                    if (hash >= 0) val = val[..hash].Trim();
                }
                map[key] = val;
            }
        }
        catch (IOException) { }
        return map;
    }

    public static void WriteUpdates(string path, IReadOnlyDictionary<string, string> updates)
    {
        var dir = Path.GetDirectoryName(path);
        if (!string.IsNullOrEmpty(dir)) Directory.CreateDirectory(dir);
        var lines = File.Exists(path)
            ? File.ReadAllLines(path).ToList()
            : ["# Crimson Shift settings (shared with the in-game F6 menu)."];
        var remaining = new Dictionary<string, string>(updates, StringComparer.OrdinalIgnoreCase);

        for (var i = 0; i < lines.Count; i++)
        {
            var trimmed = lines[i].TrimStart();
            if (trimmed.Length == 0 || trimmed.StartsWith('#') || trimmed.StartsWith('[')) continue;
            var eq = trimmed.IndexOf('=');
            if (eq <= 0) continue;
            var key = trimmed[..eq].Trim();
            if (!remaining.Remove(key, out var rawVal)) continue;
            lines[i] = $"{key} = {rawVal}";
        }

        foreach (var (key, rawVal) in remaining)
            lines.Add($"{key} = {rawVal}");

        var temp = path + ".tmp";
        File.WriteAllLines(temp, lines, new UTF8Encoding(encoderShouldEmitUTF8Identifier: false));
        File.Move(temp, path, overwrite: true);
    }

    public static string Quote(string value) =>
        "\"" + value.Replace("\\", "\\\\").Replace("\"", "\\\"") + "\"";
}
