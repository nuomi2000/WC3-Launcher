using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using war3launcherWPF.Services;
using war3launcherWPF.ViewModels;

namespace war3launcherWPF;

public partial class LanAssistantPage : UserControl
{
    private static readonly Dictionary<string, string> RoomSortMap = new()
    {
        ["房間名稱"] = nameof(LanRoomInfo.CleanRoomName),
        ["地圖名稱"] = nameof(LanRoomInfo.CleanMapName),
        ["房主"] = nameof(LanRoomInfo.HostCreator),
        ["人數"] = nameof(LanRoomInfo.SlotsUsed),
        ["版本"] = nameof(LanRoomInfo.Version),
        ["來源位址"] = nameof(LanRoomInfo.EndpointDisplay),
        ["延遲"] = nameof(LanRoomInfo.LatencyMs)
    };

    private readonly ListViewSortController _roomSorter;
    private bool _hasLoadedOnce;
    private bool _isRefreshing;
    private bool _refreshQueued;

    public LanAssistantPage()
    {
        InitializeComponent();
        _roomSorter = new ListViewSortController(roomsListView, RoomSortMap);
        IsVisibleChanged += async (_, e) =>
        {
            if (e.NewValue is true && _hasLoadedOnce)
                await RefreshDiagnosticsAsync();
        };
    }

    public bool HasInvalidInput => !string.IsNullOrEmpty(ValidationError);

    public string? ValidationError =>
        ConfigValidator.ValidateLanPeerIps(ConfigValidator.NormalizeLanPeerIpsText(lanPeerIpsBox?.Text));

    private async void Page_Loaded(object sender, RoutedEventArgs e)
    {
        UpdatePeerValidationBanner();
        if (_hasLoadedOnce) return;
        _hasLoadedOnce = true;
        await RefreshDiagnosticsAsync();
    }

    public async Task RefreshDiagnosticsAsync()
    {
        if (_isRefreshing) { _refreshQueued = true; return; }
        _isRefreshing = true;
        if (refreshDiagButton != null) refreshDiagButton.IsEnabled = false;
        try
        {
            do
            {
                _refreshQueued = false;
                string basePath = CatalogUiHelpers.ResolveBasePath(this);
                if (DataContext is MainViewModel vm)
                    await vm.UpdateRadminStatusAsync();

                var (adapters, udpStatus, fwStatus) = await Task.Run(() => (
                    RadminService.GetActiveIpv4Adapters(),
                    RadminService.ProbeUdpPort(6112),
                    RadminService.CheckWar3FirewallStatus(basePath)));

                adaptersItemsControl.ItemsSource = adapters;
                noAdaptersText.Visibility = adapters.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
                udpPortStatusText.Text = udpStatus.StatusText;
                firewallStatusText.Text = fwStatus.StatusText;
                firewallStatusText.Foreground = new SolidColorBrush(fwStatus.IsAllowed
                    ? Color.FromRgb(22, 163, 74)
                    : Color.FromRgb(180, 83, 9));
            }
            while (_refreshQueued);
        }
        catch (Exception ex)
        {
            if (udpPortStatusText != null) udpPortStatusText.Text = $"讀取網路診斷失敗：{ex.Message}";
        }
        finally
        {
            _isRefreshing = false;
            if (refreshDiagButton != null) refreshDiagButton.IsEnabled = true;
        }
    }

    private void UpdatePeerValidationBanner()
    {
        if (lanPeerValidationText == null) return;
        string? err = ValidationError;
        lanPeerValidationText.Text = err ?? string.Empty;
        lanPeerValidationText.Visibility = string.IsNullOrEmpty(err) ? Visibility.Collapsed : Visibility.Visible;
    }

    private void LanPeerIpsBox_TextChanged(object sender, TextChangedEventArgs e) => UpdatePeerValidationBanner();
    private async void RefreshDiag_Click(object sender, RoutedEventArgs e) => await RefreshDiagnosticsAsync();
    private async void ScanLanRooms_Click(object sender, RoutedEventArgs e) => await ScanRoomsAsync();
    private async void ProbePeers_Click(object sender, RoutedEventArgs e) => await ProbeConfiguredPeersAsync();

    public async Task<IReadOnlyList<LanRoomInfo>> ScanRoomsAsync(int timeoutMs = 1100)
    {
        if (scanLanRoomsButton != null) scanLanRoomsButton.IsEnabled = false;
        if (lanRadarStatusText != null) lanRadarStatusText.Text = "正在向區網、VPN 網段與直連清單發送 W3GS 房間探測封包…";
        try
        {
            var peerIps = ConfigValidator.NormalizeLanPeerIpsText(lanPeerIpsBox?.Text);
            var rooms = await LanRoomScanner.ScanAsync(peerIps, timeoutMs);
            if (roomsListView != null)
            {
                roomsListView.ItemsSource = rooms;
                _roomSorter.ApplyCurrent();
            }
            if (lanRadarStatusText != null)
            {
                lanRadarStatusText.Text = rooms.Count == 0
                    ? $"於 {DateTime.Now:HH:mm:ss} 掃描完成：目前未探測到等待中的魔獸區網房間。"
                    : $"於 {DateTime.Now:HH:mm:ss} 掃描完成：共探測到 {rooms.Count} 個活動房間！";
            }
            return rooms;
        }
        catch (Exception ex)
        {
            if (lanRadarStatusText != null) lanRadarStatusText.Text = $"房間探測失敗：{ex.Message}";
            return Array.Empty<LanRoomInfo>();
        }
        finally
        {
            if (scanLanRoomsButton != null) scanLanRoomsButton.IsEnabled = true;
        }
    }

    private void RoomsListView_SelectionChanged(object sender, SelectionChangedEventArgs e) =>
        CatalogUiHelpers.SetEnabledAll(roomsListView?.SelectedItem is LanRoomInfo, copyRoomIpButton, addRoomIpToPeerButton);

    private void CopyRoomIp_Click(object sender, RoutedEventArgs e)
    {
        if (roomsListView?.SelectedItem is not LanRoomInfo room || string.IsNullOrWhiteSpace(room.EndpointDisplay)) return;
        try
        {
            Clipboard.SetText(room.EndpointDisplay);
            lanRadarStatusText.Text = $"已複製房主位址：{room.EndpointDisplay}";
        }
        catch (Exception ex) { ErrorHandler.HandleException(ex, "複製房主位址"); }
    }

    private void AddRoomIpToPeer_Click(object sender, RoutedEventArgs e)
    {
        if (roomsListView?.SelectedItem is not LanRoomInfo room || string.IsNullOrWhiteSpace(room.EndpointDisplay)) return;
        var existing = ConfigValidator.NormalizeLanPeerIpsText(lanPeerIpsBox?.Text) ?? new List<string>();
        if (!existing.Contains(room.EndpointDisplay, StringComparer.OrdinalIgnoreCase) &&
            !existing.Contains(room.SourceIp, StringComparer.OrdinalIgnoreCase))
        {
            existing.Add(room.EndpointDisplay);
            string updated = string.Join(Environment.NewLine, existing);
            if (DataContext is MainViewModel vm) vm.LanPeerIpsText = updated;
            else if (lanPeerIpsBox != null) lanPeerIpsBox.Text = updated;
            lanRadarStatusText.Text = $"已將「{room.EndpointDisplay}」加入下方直連房主 IP 清單！";
        }
        else
        {
            lanRadarStatusText.Text = $"「{room.EndpointDisplay}」已在直連清單中。";
        }
    }

    private void CopyAdapterIp_Click(object sender, RoutedEventArgs e)
    {
        if (sender is Button { Tag: string ip } btn && !string.IsNullOrWhiteSpace(ip))
            CatalogUiHelpers.CopyWithButtonFeedback(btn, ip, "複製 IP", "複製 IP 位址");
    }

    private async void AllowFirewall_Click(object sender, RoutedEventArgs e)
    {
        string basePath = CatalogUiHelpers.ResolveBasePath(this);
        allowFirewallButton.IsEnabled = false;
        try
        {
            await RadminService.EnsureWar3FirewallRulesAsync(basePath);
            await RefreshDiagnosticsAsync();
            var fwStatus = await Task.Run(() => RadminService.CheckWar3FirewallStatus(basePath));
            WC3.SharedUI.AppDialog.Show(
                Window.GetWindow(this),
                fwStatus.IsAllowed
                    ? "已清除針對目前 War3.exe 的入站封鎖規則，並成功將 War3.exe 與 UDP 6112 加入 Windows 防火牆允許規則！"
                    : $"已套用放行指令，但目前防火牆檢查仍回報異常：\n{fwStatus.StatusText}\n\n若系統套用了群組原則或第三方安全軟體防火牆，請手動移除封鎖規則。",
                fwStatus.IsAllowed ? "防火牆規則設定完成" : "防火牆規則提醒",
                MessageBoxButton.OK,
                fwStatus.IsAllowed ? MessageBoxImage.Information : MessageBoxImage.Warning);
        }
        catch (Exception ex)
        {
            WC3.SharedUI.AppDialog.Show(Window.GetWindow(this),
                $"設定防火牆規則失敗（若取消管理員授權將不會套用）：\n{ex.Message}",
                "防火牆規則設定", MessageBoxButton.OK, MessageBoxImage.Warning);
        }
        finally
        {
            allowFirewallButton.IsEnabled = true;
        }
    }

    private void ShowPeerProbeMessage(string message)
    {
        if (peerProbeResultBorder == null || peerProbeResultText == null) return;
        peerProbeResultText.Text = message;
        peerProbeResultBorder.Visibility = Visibility.Visible;
    }

    public async Task<IReadOnlyList<PeerProbeResult>> ProbeConfiguredPeersAsync(int timeoutMs = 800)
    {
        var peers = ConfigValidator.NormalizeLanPeerIpsText(lanPeerIpsBox?.Text);
        if (peers == null || peers.Count == 0)
        {
            ShowPeerProbeMessage("請先在上方輸入至少一個直連房主 IP（例如隊友的 Radmin VPN 或 Tailscale IP）。");
            return Array.Empty<PeerProbeResult>();
        }

        if (probePeersButton != null) probePeersButton.IsEnabled = false;
        ShowPeerProbeMessage($"正在檢測 {peers.Count} 個直連端點的延遲與房間回應…");
        try
        {
            var results = await LanRoomScanner.ProbePeerEndpointsAsync(peers, timeoutMs);
            ShowPeerProbeMessage(string.Join(Environment.NewLine, results.Select(r => "• " + r.StatusSummary)));
            return results;
        }
        catch (Exception ex)
        {
            ShowPeerProbeMessage($"端點探測失敗：{ex.Message}");
            return Array.Empty<PeerProbeResult>();
        }
        finally
        {
            if (probePeersButton != null) probePeersButton.IsEnabled = true;
        }
    }
}
