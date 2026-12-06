namespace war3launcherWPF.Services.Interfaces;

public interface IRadminService
{
    Task<RadminStatus> GetStatusAsync();
    Task StartAsync();
    Task StopAsync();
}

public class RadminStatus
{
    public string StatusText { get; set; } = string.Empty;
    public string ColorResource { get; set; } = "DefaultStatusColor";
    public bool IsRunning { get; set; }
    public string ButtonText { get; set; } = "啟動 VPN";
}
