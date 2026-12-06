using System.IO;
using System.Text;
using System.Text.Json;
using war3launcherWPF.Config;

namespace war3launcherWPF.Services;

internal static class ConfigurationJson
{
    // Must match WfeSourceConfig::MaximumBytes: the native reader consumes the whole file.
    internal const int MaximumBytes = 1024 * 1024;
    internal static readonly JsonSerializerOptions Options = new() { WriteIndented = true };

    internal static string Serialize(AppConfig config)
    {
        string json = JsonSerializer.Serialize(config, Options);
        ValidateSize(json);
        return json;
    }

    internal static AppConfig? Deserialize(string json)
    {
        if (string.IsNullOrWhiteSpace(json)) return null;
        ValidateSize(json);
        return JsonSerializer.Deserialize<AppConfig>(json, Options);
    }

    // Multi-file operations own one complete document before their first await.
    internal static AppConfig Snapshot(AppConfig config)
    {
        ArgumentNullException.ThrowIfNull(config);
        return JsonSerializer.Deserialize<AppConfig>(Serialize(config), Options)
            ?? throw new InvalidDataException("設定快照為空，未寫入任何設定。");
    }

    internal static void ValidateSize(string json)
    {
        int bytes = Encoding.UTF8.GetByteCount(json);
        if (bytes > MaximumBytes)
            throw new IOException($"設定保存後共 {bytes:N0} 位元組，超過遊戲載入器的 1 MiB 上限。請縮短快捷發話文字或減少清單後重試；原設定及完整編輯內容保留，尚未寫入任何設定。");
    }
}
