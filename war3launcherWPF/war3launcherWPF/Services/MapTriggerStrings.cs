using System.Buffers;
using System.Globalization;
using System.IO;
using System.Text;

namespace war3launcherWPF.Services;

public sealed class TriggerString
{
    public uint Key { get; set; }
    public uint KeyPrecision { get; set; }
    public string Value { get; set; } = string.Empty;
}

public sealed class TriggerStrings
{
    private Dictionary<uint, TriggerString>? _index;
    private int _indexedCount = -1;
    public List<TriggerString> Strings { get; } = new();

    internal bool TryGet(uint key, out TriggerString? entry)
    {
        int count = Strings.Count;
        if (_index == null || _indexedCount != count)
        {
            var index = new Dictionary<uint, TriggerString>(count);
            for (int i = 0; i < count; i++) index.TryAdd(Strings[i].Key, Strings[i]);
            (_index, _indexedCount) = (index, count);
        }
        return _index.TryGetValue(key, out entry);
    }

    internal void SetPrebuiltIndex(Dictionary<uint, TriggerString> index) => (_index, _indexedCount) = (index, Strings.Count);
}

// Read bounded WTS input and require every STRING block to close.
public static class MapTriggerStrings
{
    public const int MaxBytes = 16 * 1024 * 1024;

    public static string? Localize(this string? value, TriggerStrings? triggerStrings) =>
        value is not null && triggerStrings is not null && value.StartsWith("TRIGSTR_", StringComparison.Ordinal) &&
        uint.TryParse(value.AsSpan(8).Trim(), NumberStyles.None, CultureInfo.InvariantCulture, out uint key) &&
        triggerStrings.TryGet(key, out var entry) && entry != null
            ? entry.Value : value;

    public static TriggerStrings Read(Stream stream)
    {
        using var bounded = new MemoryStream(stream.CanSeek ? (int)Math.Min(Math.Max(stream.Length, 0), MaxBytes) : 4096);
        byte[] buffer = ArrayPool<byte>.Shared.Rent(16384);
        try
        {
            int count;
            while ((count = stream.Read(buffer, 0, buffer.Length)) != 0)
            {
                if (bounded.Length + count > MaxBytes) throw new InvalidDataException("地圖字串檔過大。");
                bounded.Write(buffer, 0, count);
            }
        }
        finally { ArrayPool<byte>.Shared.Return(buffer); }

        bounded.Position = 0;
        using var reader = new StreamReader(bounded, Encoding.UTF8, detectEncodingFromByteOrderMarks: true);
        var result = new TriggerStrings();
        var index = new Dictionary<uint, TriggerString>();
        while (NextContentLine(reader) is string line)
        {
            if (!line.StartsWith("STRING ", StringComparison.Ordinal)) throw new InvalidDataException("地圖字串檔缺少 STRING 標頭。");
            string digits = line[7..].Trim();
            if (!uint.TryParse(digits, NumberStyles.None, CultureInfo.InvariantCulture, out uint key) || index.ContainsKey(key))
                throw new InvalidDataException("地圖字串編號無效或重複。");
            if (NextContentLine(reader) != "{") throw new InvalidDataException("地圖字串檔缺少開括號。");
            var value = new StringBuilder();
            for (bool first = true; ; first = false)
            {
                string body = reader.ReadLine() ?? throw new InvalidDataException("地圖字串檔未結束即遇到 EOF。");
                if (body.Trim() == "}") break;
                if (!first) value.AppendLine();
                value.Append(body);
            }
            var item = new TriggerString { Key = key, KeyPrecision = (uint)digits.Length, Value = value.ToString() };
            result.Strings.Add(item);
            index.Add(key, item);
        }
        result.SetPrebuiltIndex(index);
        return result;
    }

    private static string? NextContentLine(TextReader reader)
    {
        while (reader.ReadLine() is string raw)
            if (raw.Trim() is { Length: > 0 } line && !line.StartsWith("//", StringComparison.Ordinal)) return line;
        return null;
    }
}
