using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Security.Principal;
using System.Text;
using System.Text.RegularExpressions;
using Microsoft.Win32;
using war3launcherWPF.Constants;
using war3launcherWPF.Services.Interfaces;

namespace war3launcherWPF.Services;

public sealed class LanAdapterInfo
{
    public string Name { get; init; } = string.Empty;
    public string Description { get; init; } = string.Empty;
    public string Kind { get; init; } = string.Empty;
    public string Ipv4Address { get; init; } = string.Empty;
    public string SubnetMask { get; init; } = string.Empty;
    public string DirectedBroadcast { get; init; } = string.Empty;
    public bool IsVirtualVpn { get; init; }
    public int Priority { get; init; }
    public string SummaryDisplay => $"{Kind} · {Ipv4Address}";
}

public class RadminService : IRadminService
{
    private const int CommandTimeoutMs = 30_000;
    private const string FirewallRulesKey = @"SYSTEM\CurrentControlSet\Services\SharedAccess\Parameters\FirewallPolicy\FirewallRules";
    private static readonly (string Name, string Dir, bool ProgramScoped)[] ManagedRules =
    [
        ("WC3_War3_LAN_In", "in", true),
        ("WC3_War3_LAN_Out", "out", true),
        ("WC3_War3_UDP6112_In", "in", false)
    ];

    private readonly ILogger _logger;
    private RadminStatus? _cachedStatus;
    private DateTime _lastStatusCheck = DateTime.MinValue;
    private readonly TimeSpan _statusCacheExpiration = TimeSpan.FromSeconds(2);

    public RadminService(ILogger logger) => _logger = logger;

    public async Task<RadminStatus> GetStatusAsync()
    {
        try
        {
            if (_cachedStatus != null && DateTime.Now - _lastStatusCheck < _statusCacheExpiration) return _cachedStatus;
            int stateCode = !IsServiceInstalledInRegistry(AppConstants.RadminServiceName)
                ? -1 : ParseStateCode(await RunScQueryAsync(AppConstants.RadminServiceName));
            var status = CreateStatusFromStateCode(stateCode);
            _cachedStatus = status; _lastStatusCheck = DateTime.Now;
            _logger.LogInformation($"Radmin 服務狀態: {status.StatusText} (狀態碼: {stateCode})");
            return status;
        }
        catch (Exception ex)
        {
            _logger.LogError("檢查 Radmin 狀態時發生錯誤", ex);
            return new RadminStatus { StatusText = "讀取失敗", ColorResource = AppConstants.DefaultStatusColorResource, IsRunning = false, ButtonText = AppConstants.RadminStartButtonText };
        }
    }

    public Task StartAsync() => ChangeServiceStateAsync("start", "啟動");
    public Task StopAsync() => ChangeServiceStateAsync("stop", "停止");

    private async Task ChangeServiceStateAsync(string verb, string label)
    {
        try
        {
            _logger.LogInformation($"{label} Radmin VPN 服務");
            await RunNetCommandAsync($"{verb} {AppConstants.RadminServiceName}");
            await Task.Delay(1000);
            ClearStatusCache();
            _logger.LogInformation($"Radmin VPN 服務{label}成功");
        }
        catch (Exception ex) { _logger.LogError($"{label} Radmin VPN 服務時發生錯誤", ex); throw; }
    }

    private static bool IsServiceInstalledInRegistry(string serviceName)
    {
        if (string.IsNullOrWhiteSpace(serviceName) || serviceName.IndexOfAny(['\\', '/']) >= 0) return false;
        try
        {
            string subPath = @"SYSTEM\CurrentControlSet\Services\" + serviceName;
            using var base64 = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64);
            using var sub64 = base64.OpenSubKey(subPath, false);
            if (sub64 != null) return true;
            using var subDef = Registry.LocalMachine.OpenSubKey(subPath, false);
            return subDef != null;
        }
        catch { return true; }
    }

    private static Encoding GetOemEncoding()
    {
        try { Encoding.RegisterProvider(CodePagesEncodingProvider.Instance); return Encoding.GetEncoding(CultureInfo.CurrentCulture.TextInfo.OEMCodePage); }
        catch { return Encoding.UTF8; }
    }

    // Absolute System32 path: an elevated launcher must not resolve "net"/"sc"/"netsh" through PATH.
    private static string SystemTool(string name) => Path.Combine(Environment.SystemDirectory, name);

    private static ProcessStartInfo CreateSystemPsi(string toolName, bool captureOutput, bool captureError = false, params string[] args)
    {
        var oem = captureOutput || captureError ? GetOemEncoding() : null;
        var psi = new ProcessStartInfo(SystemTool(toolName))
        {
            UseShellExecute = false, CreateNoWindow = true,
            RedirectStandardOutput = captureOutput, RedirectStandardError = captureError,
            StandardOutputEncoding = captureOutput ? oem : null, StandardErrorEncoding = captureError ? oem : null
        };
        foreach (string arg in args) psi.ArgumentList.Add(arg);
        return psi;
    }

    private static void ObserveFaulted(Task task) => _ = task.ContinueWith(t => _ = t.Exception, TaskContinuationOptions.OnlyOnFaulted);

    public static int QueryServiceStateNative(string serviceName)
    {
        if (!IsServiceInstalledInRegistry(serviceName)) return -1;
        try
        {
            using var process = Process.Start(CreateSystemPsi("sc.exe", captureOutput: true, args: ["query", serviceName]));
            if (process == null) return -2;
            var outputTask = process.StandardOutput.ReadToEndAsync();
            if (!process.WaitForExit(3000)) { try { process.Kill(true); } catch { } ObserveFaulted(outputTask); return -2; }
            return ParseStateCode(outputTask.Wait(1000) ? outputTask.Result : string.Empty);
        }
        catch { return -2; }
    }

    private static async Task<(bool Completed, int ExitCode, string StdOut, string StdErr)> RunCapturedAsync(ProcessStartInfo psi)
    {
        using var process = Process.Start(psi) ?? throw new InvalidOperationException($"無法執行 {Path.GetFileName(psi.FileName)}");
        var outTask = psi.RedirectStandardOutput ? process.StandardOutput.ReadToEndAsync() : Task.FromResult(string.Empty);
        var errTask = psi.RedirectStandardError ? process.StandardError.ReadToEndAsync() : Task.FromResult(string.Empty);
        using var cts = new CancellationTokenSource(CommandTimeoutMs);
        try { await process.WaitForExitAsync(cts.Token).ConfigureAwait(false); }
        catch (OperationCanceledException)
        {
            try { process.Kill(true); } catch { }
            ObserveFaulted(outTask); ObserveFaulted(errTask);
            return (false, -1, string.Empty, string.Empty);
        }
        string stdOut = string.Empty, stdErr = string.Empty;
        try { stdOut = await outTask.WaitAsync(TimeSpan.FromSeconds(2)).ConfigureAwait(false); } catch { }
        try { stdErr = await errTask.WaitAsync(TimeSpan.FromSeconds(2)).ConfigureAwait(false); } catch { }
        return (true, process.ExitCode, stdOut, stdErr);
    }

    private static async Task<string> RunScQueryAsync(string? serviceName = null)
    {
        string target = string.IsNullOrWhiteSpace(serviceName) ? AppConstants.RadminServiceName : serviceName;
        var res = await RunCapturedAsync(CreateSystemPsi("sc.exe", captureOutput: true, args: ["query", target])).ConfigureAwait(false);
        return res.Completed ? res.StdOut : string.Empty;
    }

    private static int ParseStateCode(string scOutput) =>
        Regex.Match(scOutput, @"STATE\s*:\s*(\d+)") is { Success: true } m ? int.Parse(m.Groups[1].Value) : -1;

    private static RadminStatus CreateStatusFromStateCode(int stateCode) => stateCode switch
    {
        4 => new() { StatusText = AppConstants.RadminRunningText, ColorResource = AppConstants.RunningColorResource, IsRunning = true, ButtonText = AppConstants.RadminStopButtonText },
        1 => new() { StatusText = AppConstants.RadminStoppedText, ColorResource = AppConstants.StoppedColorResource, IsRunning = false, ButtonText = AppConstants.RadminStartButtonText },
        _ => new() { StatusText = $"{AppConstants.RadminUnknownText}({stateCode})", ColorResource = AppConstants.DefaultStatusColorResource, IsRunning = false, ButtonText = AppConstants.RadminStartButtonText }
    };

    private static async Task RunNetCommandAsync(string args)
    {
        var psi = CreateSystemPsi("net.exe", captureOutput: true, captureError: true);
        psi.Arguments = args;
        var (completed, code, stdOut, stdErr) = await RunCapturedAsync(psi).ConfigureAwait(false);
        if (!completed) throw new TimeoutException($"net {args} 超過 {CommandTimeoutMs / 1000} 秒未完成。");
        if (code != 0) throw new InvalidOperationException($"net {args} 失敗（代碼 {code}）：{(stdErr + stdOut).Trim()}");
    }

    public void ClearStatusCache() { _cachedStatus = null; _lastStatusCheck = DateTime.MinValue; _logger.LogDebug("Radmin 狀態快取已清除"); }

    public static IPAddress ComputeDirectedBroadcast(IPAddress ipv4, IPAddress subnetMask)
    {
        byte[] ip = ipv4.GetAddressBytes(), mask = subnetMask.GetAddressBytes();
        if (ip.Length != 4 || mask.Length != 4 ||
            (mask[0] | mask[1] | mask[2] | mask[3]) == 0 || (mask[0] & mask[1] & mask[2] & mask[3]) == 255)
            return IPAddress.Broadcast;
        return new IPAddress([(byte)(ip[0] | ~mask[0]), (byte)(ip[1] | ~mask[1]), (byte)(ip[2] | ~mask[2]), (byte)(ip[3] | ~mask[3])]);
    }

    private static readonly (string Kind, int Priority, Func<byte[], bool> IpMatch, string[] NameTokens, string[] DescTokens)[] AdapterRules =
    [
        ("Radmin VPN", 0, b => b.Length == 4 && b[0] == 26, ["Radmin"], ["Radmin", "Famatech"]),
        ("Tailscale", 1, b => b.Length == 4 && b[0] == 100 && b[1] is >= 64 and <= 127, ["Tailscale"], ["Tailscale"]),
        ("ZeroTier", 2, _ => false, ["ZeroTier"], ["ZeroTier"]),
        ("虛擬區域網路", 3, _ => false, ["Hamachi"], ["Hamachi", "TAP-Windows", "WireGuard", "OpenVPN"])
    ];

    public static string ClassifyAdapterKind(string? name, string? description, IPAddress ipv4, out bool isVirtualVpn, out int priority)
    {
        string n = name ?? string.Empty, d = description ?? string.Empty;
        byte[] b = ipv4.GetAddressBytes();
        foreach (var rule in AdapterRules)
            if (rule.IpMatch(b) || rule.NameTokens.Any(t => n.Contains(t, StringComparison.OrdinalIgnoreCase)) ||
                rule.DescTokens.Any(t => d.Contains(t, StringComparison.OrdinalIgnoreCase)))
            { isVirtualVpn = true; priority = rule.Priority; return rule.Kind; }
        isVirtualVpn = false; priority = 4; return "實體區域網路";
    }

    public static List<LanAdapterInfo> GetActiveIpv4Adapters()
    {
        var list = new List<LanAdapterInfo>();
        try
        {
            foreach (var nic in NetworkInterface.GetAllNetworkInterfaces())
            {
                if (nic.OperationalStatus != OperationalStatus.Up || nic.NetworkInterfaceType == NetworkInterfaceType.Loopback) continue;
                IPInterfaceProperties ipProps;
                try { ipProps = nic.GetIPProperties(); } catch { continue; }
                foreach (var ua in ipProps.UnicastAddresses)
                {
                    if (ua.Address.AddressFamily != AddressFamily.InterNetwork) continue;
                    byte[] bytes = ua.Address.GetAddressBytes();
                    if (bytes.Length != 4 || bytes[0] == 127 || (bytes[0] == 169 && bytes[1] == 254)) continue;
                    IPAddress mask = ua.IPv4Mask ?? new IPAddress([255, 255, 255, 0]);
                    string kind = ClassifyAdapterKind(nic.Name, nic.Description, ua.Address, out bool isVpn, out int priority);
                    list.Add(new LanAdapterInfo
                    {
                        Name = nic.Name, Description = nic.Description, Kind = kind,
                        Ipv4Address = ua.Address.ToString(), SubnetMask = mask.ToString(),
                        DirectedBroadcast = ComputeDirectedBroadcast(ua.Address, mask).ToString(),
                        IsVirtualVpn = isVpn, Priority = priority
                    });
                }
            }
        }
        catch { }
        return list.OrderBy(a => a.Priority).ThenBy(a => a.Name, StringComparer.OrdinalIgnoreCase).ToList();
    }

    public static LanAdapterInfo? GetPreferredVirtualAdapter(IReadOnlyList<LanAdapterInfo>? adapters = null) =>
        (adapters ?? GetActiveIpv4Adapters()).FirstOrDefault(a => a.IsVirtualVpn);

    public static (bool IsInUse, string StatusText) ProbeUdpPort(int port = 6112)
    {
        try
        {
            return IPGlobalProperties.GetIPGlobalProperties().GetActiveUdpListeners().Any(ep => ep.Port == port)
                ? (true, $"UDP {port} 已有程式監聽中（若魔獸正在區域網路畫面屬正常；若未啟動魔獸則可能被其他程式佔用）")
                : (false, $"UDP {port} 空閒可用（魔獸預設局域網連接埠正常）");
        }
        catch (Exception ex) { return (false, $"無法讀取 UDP {port} 狀態：{ex.Message}"); }
    }

    internal static bool TryExtractFirewallRuleApp(string ruleText, out string rawApp)
    {
        rawApp = string.Empty;
        if (string.IsNullOrEmpty(ruleText)) return false;
        const string marker = "|App=";
        int idx = ruleText.IndexOf(marker, StringComparison.OrdinalIgnoreCase);
        if (idx < 0) return false;
        int start = idx + marker.Length, end = ruleText.IndexOf('|', start);
        rawApp = (end >= 0 ? ruleText[start..end] : ruleText[start..]).Trim();
        return rawApp.Length > 0;
    }

    internal static bool FirewallRuleMatchesApp(string ruleText, string targetExeFullPath)
    {
        if (string.IsNullOrWhiteSpace(targetExeFullPath) || !TryExtractFirewallRuleApp(ruleText, out string rawApp)) return false;
        if (rawApp.Equals(targetExeFullPath, StringComparison.OrdinalIgnoreCase)) return true;
        try
        {
            string expanded = Environment.ExpandEnvironmentVariables(rawApp);
            return expanded.Equals(targetExeFullPath, StringComparison.OrdinalIgnoreCase) ||
                   Path.GetFullPath(expanded).Equals(targetExeFullPath, StringComparison.OrdinalIgnoreCase);
        }
        catch { return false; }
    }

    private static List<(string ValueName, string RuleText)>? ReadFirewallRulesFromRegistry()
    {
        using var key = Registry.LocalMachine.OpenSubKey(FirewallRulesKey, false);
        if (key == null) return null;
        return key.GetValueNames()
            .Select(n => (Name: n, Text: key.GetValue(n) as string))
            .Where(x => !string.IsNullOrWhiteSpace(x.Text))
            .Select(x => (x.Name, x.Text!)).ToList();
    }

    internal static IReadOnlyList<string> CollectInboundProgramTokensToClear(string war3ExeFullPath, IEnumerable<string>? ruleTexts)
    {
        var tokens = new List<string> { war3ExeFullPath };
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase) { war3ExeFullPath };
        foreach (string ruleText in ruleTexts ?? [])
            if (ruleText.Contains("Dir=In", StringComparison.OrdinalIgnoreCase) &&
                ruleText.Contains("Action=Block", StringComparison.OrdinalIgnoreCase) &&
                FirewallRuleMatchesApp(ruleText, war3ExeFullPath) &&
                TryExtractFirewallRuleApp(ruleText, out string rawApp) &&
                rawApp.IndexOfAny(['"', '\r', '\n', '\0']) < 0 && seen.Add(rawApp))
                tokens.Add(rawApp);
        return tokens;
    }

    internal static string[][] BuildFirewallDeleteCommands(string war3ExeFullPath, IEnumerable<string>? ruleTexts = null) =>
        ManagedRules.Select(r => new[] { "advfirewall", "firewall", "delete", "rule", $"name={r.Name}" })
            .Concat(CollectInboundProgramTokensToClear(war3ExeFullPath, ruleTexts)
                .Select(token => new[] { "advfirewall", "firewall", "delete", "rule", "name=all", "dir=in", $"program={token}" }))
            .ToArray();

    internal static string BuildElevatedFirewallScript(string war3ExeFullPath, string netshPath, IEnumerable<string>? ruleTexts = null)
    {
        var sb = new StringBuilder("$ErrorActionPreference='Stop';");
        sb.Append($"$exe=[Text.Encoding]::UTF8.GetString([Convert]::FromBase64String('{Convert.ToBase64String(Encoding.UTF8.GetBytes(war3ExeFullPath))}'));");
        sb.Append($"$netsh='{netshPath.Replace("'", "''")}';");
        foreach (var rule in ManagedRules) sb.Append($"& $netsh advfirewall firewall delete rule name='{rule.Name}' | Out-Null;");
        int idx = 0;
        foreach (string token in CollectInboundProgramTokensToClear(war3ExeFullPath, ruleTexts))
        {
            sb.Append($"$p{idx}=[Text.Encoding]::UTF8.GetString([Convert]::FromBase64String('{Convert.ToBase64String(Encoding.UTF8.GetBytes(token))}'));");
            sb.Append($"& $netsh advfirewall firewall delete rule name=all dir=in ('program='+$p{idx}) | Out-Null;");
            idx++;
        }
        for (int i = 0; i < ManagedRules.Length; i++)
        {
            var r = ManagedRules[i];
            string target = r.ProgramScoped ? "('program='+$exe)" : "protocol=UDP localport=6112";
            sb.Append($"& $netsh advfirewall firewall add rule name='{r.Name}' dir={r.Dir} action=allow {target} enable=yes profile=any | Out-Null; if($LASTEXITCODE -ne 0){{exit $LASTEXITCODE}}");
            if (i + 1 < ManagedRules.Length) sb.Append(';');
        }
        return sb.ToString();
    }

    public static (bool IsAllowed, string StatusText) CheckWar3FirewallStatus(string basePath)
    {
        try
        {
            string war3Exe = string.IsNullOrWhiteSpace(basePath) ? string.Empty : Path.GetFullPath(Path.Combine(basePath, "War3.exe"));
            var rules = ReadFirewallRulesFromRegistry();
            if (rules == null) return (false, "無法讀取 Windows 防火牆規則登錄機碼");

            bool hasAllow = false, hasBlock = false;
            foreach (var (valueName, ruleText) in rules)
            {
                if (!ruleText.Contains("Active=TRUE", StringComparison.OrdinalIgnoreCase) || !ruleText.Contains("Dir=In", StringComparison.OrdinalIgnoreCase)) continue;
                if (!string.IsNullOrEmpty(war3Exe) && FirewallRuleMatchesApp(ruleText, war3Exe))
                {
                    if (ruleText.Contains("Action=Block", StringComparison.OrdinalIgnoreCase)) hasBlock = true;
                    else if (ruleText.Contains("Action=Allow", StringComparison.OrdinalIgnoreCase)) hasAllow = true;
                }
                else if (string.IsNullOrEmpty(war3Exe) && valueName.StartsWith("WC3_War3_LAN_", StringComparison.OrdinalIgnoreCase) &&
                    ruleText.Contains("Action=Allow", StringComparison.OrdinalIgnoreCase)) hasAllow = true;
            }
            return hasBlock ? (false, "偵測到 Windows 防火牆封鎖規則（建議點擊一鍵放行修復）")
                : hasAllow ? (true, "已放行 War3.exe 區域網路入站連線")
                : (false, "尚未建立目前遊戲目錄 War3.exe 的入站放行規則（開房看不到房間時建議放行）");
        }
        catch (Exception ex) { return (false, $"檢查防火牆規則失敗：{ex.Message}"); }
    }

    private static async Task<int> RunNetshArgsAsync(string[] args, CancellationToken token)
    {
        using var proc = Process.Start(CreateSystemPsi("netsh.exe", false, args: args))
            ?? throw new InvalidOperationException("無法啟動 netsh.exe 設定防火牆規則。");
        await proc.WaitForExitAsync(token).ConfigureAwait(false);
        return proc.ExitCode;
    }

    public static async Task EnsureWar3FirewallRulesAsync(string basePath)
    {
        if (string.IsNullOrWhiteSpace(basePath)) throw new ArgumentException("遊戲目錄不可為空。", nameof(basePath));
        string war3Exe = Path.GetFullPath(Path.Combine(basePath, "War3.exe"));
        if (!File.Exists(war3Exe)) throw new FileNotFoundException("在目前遊戲目錄找不到 War3.exe。", war3Exe);
        if (war3Exe.IndexOfAny(['"', '\r', '\n', '\0']) >= 0) throw new InvalidDataException("War3.exe 路徑包含不允許的字元。");

        bool isElevated = false;
        try { using var id = WindowsIdentity.GetCurrent(); isElevated = new WindowsPrincipal(id).IsInRole(WindowsBuiltInRole.Administrator); } catch { }

        using var cts = new CancellationTokenSource(CommandTimeoutMs);
        List<string>? existingRules = null;
        try { existingRules = ReadFirewallRulesFromRegistry()?.Select(r => r.RuleText).ToList(); } catch { }

        if (isElevated)
        {
            foreach (var cmd in BuildFirewallDeleteCommands(war3Exe, existingRules))
                await RunNetshArgsAsync(cmd, cts.Token).ConfigureAwait(false);
            foreach (var r in ManagedRules)
            {
                string[] addCmd = r.ProgramScoped
                    ? ["advfirewall", "firewall", "add", "rule", $"name={r.Name}", $"dir={r.Dir}", "action=allow", $"program={war3Exe}", "enable=yes", "profile=any"]
                    : ["advfirewall", "firewall", "add", "rule", $"name={r.Name}", $"dir={r.Dir}", "action=allow", "protocol=UDP", "localport=6112", "enable=yes", "profile=any"];
                int code = await RunNetshArgsAsync(addCmd, cts.Token).ConfigureAwait(false);
                if (code != 0) throw new InvalidOperationException($"設定防火牆規則返回非零代碼 ({code})。");
            }
            return;
        }

        string psScript = BuildElevatedFirewallScript(war3Exe, SystemTool("netsh.exe"), existingRules);
        var psi = new ProcessStartInfo(Path.Combine(Environment.SystemDirectory, "WindowsPowerShell", "v1.0", "powershell.exe"),
            $"-NoProfile -NonInteractive -WindowStyle Hidden -EncodedCommand {Convert.ToBase64String(Encoding.Unicode.GetBytes(psScript))}")
        { UseShellExecute = true, Verb = "runas", WindowStyle = ProcessWindowStyle.Hidden };
        using var proc = Process.Start(psi) ?? throw new InvalidOperationException("無法啟動系統權限程序設定防火牆規則。");
        await proc.WaitForExitAsync(cts.Token).ConfigureAwait(false);
        if (proc.ExitCode != 0) throw new InvalidOperationException($"設定防火牆規則返回非零代碼 ({proc.ExitCode})。");
    }
}
