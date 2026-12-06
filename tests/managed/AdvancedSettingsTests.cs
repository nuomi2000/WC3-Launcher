using System.IO;
using System.Text;
using war3launcherWPF.Constants;
using war3launcherWPF.Services;
using war3launcherWPF.Services.Interfaces;

internal static class AdvancedSettingsTests
{
    public static void Run(string fixture, Action<bool, string> check)
    {
        bool Rejects(Action action) { try { action(); return false; } catch { return true; } }
        var ini = IniSettingsFile.Parse("; keep\r\n[MapTest]\r\n LaunchWindowed = 1 ; choice\r\n[Custom]\r\nLaunchWindowed = other\r\nUnknown = 中文\r\n");
        ini.Set("MapTest", "LaunchWindowed", "0");
        string result = Encoding.UTF8.GetString(ini.ToBytes());
        check(result.Contains(" LaunchWindowed = 0 ; choice") && result.Contains("LaunchWindowed = other") && result.Contains("Unknown = 中文") && result.StartsWith("; keep\r\n"), "advanced INI updates only the intended section and preserves comments");
        ini.Set("MapTest", "New", "new-value");
        ini.Set("Added", "Value", "X");
        check(IniSettingsFile.Parse(Encoding.UTF8.GetString(ini.ToBytes())).Get("MapTest", "New") == "new-value" && ini.Get("Added", "Value") == "X", "advanced INI inserts missing keys under correct sections");
        check(Rejects(() => IniSettingsFile.Parse("[A]\nB=1\nb=0")), "advanced INI rejects duplicate ambiguous keys");
        check(Rejects(() => ini.Set("MapTest", "New", "x\n[Injected]\na=b")), "advanced INI rejects newline injection");
        string bomPath = Path.Combine(fixture, "unicode.cfg");
        File.WriteAllText(bomPath, "[MapTest]\r\nName = 中文\r\n", new UnicodeEncoding(false, true));
        ini = IniSettingsFile.Read(bomPath); ini.Set("MapTest", "Name", "繁體");
        check(ini.ToBytes().AsSpan().StartsWith(new byte[] { 255, 254 }) && Encoding.Unicode.GetString(ini.ToBytes()).Contains("繁體"), "advanced INI preserves UTF-16 BOM and text");

        string root = Path.Combine(fixture, "advanced");
        var session = new AdvancedSettingsSession(root);
        Directory.CreateDirectory(Path.GetDirectoryName(session.ConfigPath)!);
        Directory.CreateDirectory(Path.GetDirectoryName(session.PluginPath)!);
        string config = "[MapTest]\r\nLaunchRenderingEngine = OpenGL\r\nLaunchWideScreenSupport = 1\r\nLaunchFixedRatioWindowed = 0\r\nUserName = 原名稱\r\nVirtualMpq = 保留\r\n[Custom]\r\nUnknown = 42\r\n";
        File.WriteAllText(session.ConfigPath, config, new UTF8Encoding(true));
        File.WriteAllText(session.PluginPath, "[Enable]\nother.dll = 0\nyd_jass_debug.dll = 0\n; retain\n");
        foreach (string name in new[] { "other.dll", "yd_jass_debug.dll", "yd_loader.dll" }) File.WriteAllText(Path.Combine(Path.GetDirectoryName(session.PluginPath)!, name), "fixture only");
        session.Load();
        check(session.Get("Enable", "yd_jass_debug.dll").Enabled == false && session.Options.All(o => o.Key != "yd_loader.dll"), "advanced plugins keep debugger off and exclude loader");
        check(session.Save() == null, "advanced unchanged settings do not write files or backups");
        session.Get("MapTest", "LaunchWindowed").Value = "0";
        string? backup = session.Save();
        ini = IniSettingsFile.Read(session.ConfigPath);
        check(ini.Get("MapTest", "LaunchWindowed") == "0" && ini.Get("Custom", "Unknown") == "42" && ini.Get("MapTest", "VirtualMpq") == "保留", "advanced saving preserves unknown and hidden settings");
        check(backup != null && File.ReadAllText(Path.Combine(backup, "EverConfig.cfg")) == config && File.ReadAllBytes(session.ConfigPath).AsSpan().StartsWith(new byte[] {239,187,191}), "advanced save backs up original and preserves UTF-8 BOM");
        session.Get("Font", "FontSize").Value = "abc";
        byte[] before = File.ReadAllBytes(session.ConfigPath);
        check(Rejects(() => session.Save()) && File.ReadAllBytes(session.ConfigPath).SequenceEqual(before), "advanced invalid numeric input leaves files unchanged");
        session.Get("Font", "FontSize").Value = "12";
        session.Get("MapTest", "LaunchFixedRatioWindowed").Value = "1";
        check(Rejects(() => session.Save()), "advanced rejects incompatible aspect ratio settings");
        session.Get("MapTest", "LaunchFixedRatioWindowed").Value = "0";
        session.Get("ScriptCompiler", "EnableCJass").Value = "1";
        check(Rejects(() => session.Save()), "advanced rejects conflicting CJass options");
        session.Get("ScriptCompiler", "EnableCJass").Value = "0";
        session.Get("War3Patch", "Option").Value = "2";
        check(Rejects(() => session.Save()), "advanced rejects missing patch packages");
        session.Get("War3Patch", "Option").Value = "0";

        session.Get("MapTest", "LaunchRenderingEngine").Value = "Direct3D 9";
        ini = IniSettingsFile.Read(session.ConfigPath); ini.Set("MapTest", "LaunchRenderingEngine", "Direct3D 8");
        File.WriteAllBytes(session.ConfigPath, ini.ToBytes());
        check(Rejects(() => session.Save()) && IniSettingsFile.Read(session.ConfigPath).Get("MapTest", "LaunchRenderingEngine") == "Direct3D 8", "advanced stale changes cannot overwrite concurrent edits");
        session.Load();
        session.Get("MapTest", "LaunchWindowed").Value = "1";
        ini = IniSettingsFile.Read(session.ConfigPath); ini.Set("Custom", "Unknown", "external"); File.WriteAllBytes(session.ConfigPath, ini.ToBytes());
        session.Save();
        check(IniSettingsFile.Read(session.ConfigPath).Get("Custom", "Unknown") == "external", "advanced save merges independent external changes");

        session.Load();
        session.Get("MapTest", "LaunchWindowed").Value = "0";
        session.Get("Enable", "other.dll").Value = "1";
        before = File.ReadAllBytes(session.ConfigPath);
        using (var locked = new FileStream(session.PluginPath, FileMode.Open, FileAccess.Read, FileShare.Read))
            check(Rejects(() => session.Save()) && File.ReadAllBytes(session.ConfigPath).SequenceEqual(before), "advanced plugin write failure rolls back earlier config write");
        check(!Directory.GetFiles(root, "*.tmp", SearchOption.AllDirectories).Any(), "advanced failure cleans temporary files");
        session.Load();
        File.WriteAllText(session.PluginPath, "[Enable]\nother.dll=0\n");
        session.Load(); session.Save();
        check(IniSettingsFile.Read(session.PluginPath).Get("Enable", "yd_jass_debug.dll") == "0", "advanced missing debugger switch is explicitly saved disabled");

        var warcraft = new WarcraftService(new NullLogger());
        warcraft.UpdateEverConfigAsync(root, AppConstants.CompatibilityMode).GetAwaiter().GetResult();
        check(IniSettingsFile.Read(session.ConfigPath).Get("MapTest", "LaunchRenderingEngine") == "Direct3D 8", "launch preserves compatibility renderer");
        check(IniSettingsFile.Read(session.ConfigPath).Get("MapTest", "UserName") == "原名稱", "renderer update must not erase the YDWE player name");
        check(IniSettingsFile.Read(session.ConfigPath).Get("Custom", "Unknown") == "external", "launch engine update retains unrelated advanced settings");
        var configModel = ConfigValidator.GetDefaultConfig(); configModel.Mode = AppConstants.CompatibilityMode;
        check(ConfigValidator.ValidateConfig(configModel).IsValid && Enumerable.Range(0,3).All(i => RendererModes.FromEngine(RendererModes.Engine(i)) == i && RendererModes.FromMode(RendererModes.Mode(i)) == i), "all three launch modes round trip and validate");
        File.WriteAllText(session.ConfigPath, "broken");
        check(Rejects(session.Load) && File.ReadAllText(session.ConfigPath) == "broken", "advanced corrupt files are reported without replacement");
    }
    private sealed class NullLogger : ILogger
    {
        public void LogInformation(string message) { }
        public void LogWarning(string message) { }
        public void LogError(string message, Exception? exception = null) { }
        public void LogDebug(string message) { }
    }
}
