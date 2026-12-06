using System.Buffers.Binary;
using System.Diagnostics;
using System.IO;
using System.Net;
using System.Net.Sockets;
using System.Text;

namespace war3launcherWPF.Services;

public sealed class LanRoomInfo
{
    public string RoomName { get; init; } = string.Empty;
    public string CleanRoomName => Utils.WarcraftColorText.StripCodes(RoomName);
    public string MapPath { get; init; } = string.Empty;
    public string MapName { get; init; } = string.Empty;
    public string CleanMapName => Utils.WarcraftColorText.StripCodes(MapName);
    public string HostCreator { get; init; } = string.Empty;
    public uint Version { get; init; }
    public string Product { get; init; } = "TFT";
    public string VersionDisplay => Version is > 0 and < 100 ? $"1.{Version}" : "未知";
    public uint HostCounter { get; init; }
    public int SlotsUsed { get; init; }
    public int SlotsTotal { get; init; }
    public string SlotsDisplay => SlotsTotal > 0 ? $"{SlotsUsed} / {SlotsTotal}" : "—";
    public ushort GamePort { get; init; } = 6112;
    public uint UpTimeSeconds { get; init; }
    public string SourceIp { get; init; } = string.Empty;
    public int LatencyMs { get; init; }
    public string EndpointDisplay => GamePort == 6112 ? SourceIp : $"{SourceIp}:{GamePort}";
    public string LatencyDisplay => $"{Math.Max(0, LatencyMs)} ms";
}

public sealed class PeerProbeResult
{
    public required string PeerSpec { get; init; }
    public string IpAddress { get; init; } = string.Empty;
    public int Port { get; init; } = 6112;
    public bool IsValidEndpoint { get; init; }
    public bool IcmpReachable { get; init; }
    public int? IcmpRttMs { get; init; }
    public bool W3gsRoomFound { get; init; }
    public int? W3gsRttMs { get; init; }
    public string ActiveRoomName { get; init; } = string.Empty;

    public string StatusSummary => !IsValidEndpoint
        ? $"{PeerSpec}：✕ 位址格式無效"
        : (Port == 6112 ? IpAddress : $"{IpAddress}:{Port}") + (W3gsRoomFound
            ? $"：✓ 已偵測到房間「{ActiveRoomName}」（UDP {W3gsRttMs ?? 0} ms）"
            : IcmpReachable
                ? $"：● 主機網路已連通（TCP 延遲 {IcmpRttMs ?? 0} ms · 目前尚未建房）"
                : "：⚠ 逾時無回應（對方可能未連線 VPN、防火牆攔截或尚未開機）");
}

public static class LanRoomScanner
{
    private const byte W3gsHeader = 0xF7, W3gsSearchGame = 0x2F, W3gsGameInfo = 0x30;
    private const uint ProductTftLe = 0x57335850u, ProductRocLe = 0x57415233u;

    private static uint U32(ReadOnlySpan<byte> s, int off) => BinaryPrimitives.ReadUInt32LittleEndian(s.Slice(off, 4));
    private static ushort U16(ReadOnlySpan<byte> s, int off) => BinaryPrimitives.ReadUInt16LittleEndian(s.Slice(off, 2));

    public static byte[] BuildSearchGamePacket(uint version = 27, uint productLe = ProductTftLe, uint hostCounter = 0)
    {
        byte[] pkt = new byte[16];
        pkt[0] = W3gsHeader; pkt[1] = W3gsSearchGame;
        BinaryPrimitives.WriteUInt16LittleEndian(pkt.AsSpan(2, 2), 16);
        BinaryPrimitives.WriteUInt32LittleEndian(pkt.AsSpan(4, 4), productLe);
        BinaryPrimitives.WriteUInt32LittleEndian(pkt.AsSpan(8, 4), version);
        BinaryPrimitives.WriteUInt32LittleEndian(pkt.AsSpan(12, 4), hostCounter);
        return pkt;
    }

    public static byte[] EncodeStatString(string mapPath, string hostCreator)
    {
        byte[] mapBytes = Encoding.UTF8.GetBytes(mapPath ?? string.Empty);
        byte[] hostBytes = Encoding.UTF8.GetBytes(hostCreator ?? string.Empty);
        byte[] src = new byte[13 + mapBytes.Length + 1 + hostBytes.Length + 2];
        src[0] = 0x03;
        mapBytes.CopyTo(src, 13);
        hostBytes.CopyTo(src, 14 + mapBytes.Length);

        var encoded = new List<byte>(src.Length + src.Length / 7 + 4);
        Span<byte> block = stackalloc byte[8];
        for (int idx = 0; idx < src.Length;)
        {
            int chunk = Math.Min(7, src.Length - idx);
            byte mask = 1;
            for (int j = 0; j < chunk; j++)
            {
                byte b = src[idx + j];
                if ((b & 1) == 0) block[j + 1] = (byte)(b + 1);
                else { block[j + 1] = b; mask |= (byte)(1 << (j + 1)); }
            }
            block[0] = mask;
            for (int k = 0; k <= chunk; k++) encoded.Add(block[k]);
            idx += chunk;
        }
        return encoded.ToArray();
    }

    public static byte[] BuildGameInfoPacketForTest(
        string roomName, string mapPath, string hostCreator, uint version = 27,
        uint hostCounter = 1, uint slotsTotal = 8, uint slotsOpen = 5, ushort gamePort = 6112, uint upTimeSec = 12)
    {
        using var ms = new MemoryStream();
        void WriteU32(params uint[] vals)
        {
            Span<byte> buf = stackalloc byte[4];
            foreach (uint v in vals) { BinaryPrimitives.WriteUInt32LittleEndian(buf, v); ms.Write(buf); }
        }
        ms.Write([W3gsHeader, W3gsGameInfo, 0, 0]);
        WriteU32(ProductTftLe, version, hostCounter, 0x12345678u);
        ms.Write(Encoding.UTF8.GetBytes(roomName));
        ms.Write([0, 0]);
        ms.Write(EncodeStatString(mapPath, hostCreator));
        ms.WriteByte(0);
        WriteU32(slotsTotal, 0x09u, 1u, slotsOpen, upTimeSec);
        Span<byte> u16 = stackalloc byte[2];
        BinaryPrimitives.WriteUInt16LittleEndian(u16, gamePort);
        ms.Write(u16);

        byte[] packet = ms.ToArray();
        BinaryPrimitives.WriteUInt16LittleEndian(packet.AsSpan(2, 2), (ushort)packet.Length);
        return packet;
    }

    private static bool TryReadNullTerminated(ReadOnlySpan<byte> body, ref int pos, out ReadOnlySpan<byte> slice)
    {
        int nul = body[pos..].IndexOf((byte)0);
        if (nul < 0) { slice = default; return false; }
        slice = body.Slice(pos, nul);
        pos += nul + 1;
        return true;
    }

    public static bool TryParseGameInfoPacket(ReadOnlySpan<byte> packet, IPEndPoint remoteEndPoint, int latencyMs, out LanRoomInfo? room)
    {
        room = null;
        if (packet.Length < 38 || packet[0] != W3gsHeader || packet[1] != W3gsGameInfo) return false;
        ushort declaredLen = U16(packet, 2);
        if (declaredLen < 38 || declaredLen > packet.Length) return false;

        ReadOnlySpan<byte> body = packet[..declaredLen];
        int pos = 20;
        if (!TryReadNullTerminated(body, ref pos, out var roomSpan) || pos >= body.Length) return false;
        string roomName = CrashLogAnalyzerService.DecodeUtf8OrSystemText(roomSpan, 936);
        pos++; // password/settings byte
        if (!TryReadNullTerminated(body, ref pos, out var statSpan)) return false;

        ReplayParser.DecodeStatString(statSpan, out string mapPath, out string creator);
        uint slotsTotal = 0, slotsOpen = 0, upTime = 0;
        ushort gamePort = (ushort)(remoteEndPoint.Port > 0 ? remoteEndPoint.Port : 6112);
        if (pos + 22 <= body.Length)
        {
            (slotsTotal, slotsOpen, upTime) = (U32(body, pos), U32(body, pos + 12), U32(body, pos + 16));
            if (U16(body, pos + 20) is > 0 and ushort parsedPort) gamePort = parsedPort;
        }

        int total = (int)Math.Clamp(slotsTotal, 0u, 24u), open = (int)Math.Clamp(slotsOpen, 0u, (uint)total);
        room = new LanRoomInfo
        {
            RoomName = string.IsNullOrWhiteSpace(roomName) ? "未命名房間" : roomName,
            MapPath = mapPath,
            MapName = string.IsNullOrWhiteSpace(mapPath) ? "未知地圖" : Path.GetFileNameWithoutExtension(mapPath.Replace('/', '\\')),
            HostCreator = creator,
            Version = U32(body, 8),
            Product = U32(body, 4) == ProductRocLe ? "RoC" : "TFT",
            HostCounter = U32(body, 12),
            SlotsTotal = total,
            SlotsUsed = total > 0 ? Math.Max(1, total - open) : 0,
            GamePort = gamePort,
            UpTimeSeconds = upTime,
            SourceIp = remoteEndPoint.Address.MapToIPv4().ToString(),
            LatencyMs = Math.Max(0, latencyMs)
        };
        return true;
    }

    public static async Task<List<LanRoomInfo>> ScanAsync(IReadOnlyList<string>? configuredPeerIps, int timeoutMs = 1100, CancellationToken ct = default)
    {
        var targets = new List<IPEndPoint> { new(IPAddress.Broadcast, 6112), new(IPAddress.Loopback, 6112) };
        void AddUnique(IPAddress addr, int port)
        {
            if (!targets.Any(x => x.Address.Equals(addr) && x.Port == port)) targets.Add(new(addr, port));
        }

        try
        {
            foreach (var adapter in RadminService.GetActiveIpv4Adapters())
                if (IPAddress.TryParse(adapter.DirectedBroadcast, out var bcast)) AddUnique(bcast, 6112);
        }
        catch { }

        if (configuredPeerIps != null)
            foreach (string raw in configuredPeerIps)
                if (ConfigValidator.TryParseIpv4Endpoint(raw, out string ipText, out int port) && IPAddress.TryParse(ipText, out var peerIp))
                    AddUnique(peerIp, port);

        return await ScanEndpointsAsync(targets, timeoutMs, ct).ConfigureAwait(false);
    }

    public static async Task<List<LanRoomInfo>> ScanEndpointsAsync(IReadOnlyList<IPEndPoint> targets, int timeoutMs = 1100, CancellationToken ct = default)
    {
        if (targets == null || targets.Count == 0) return [];
        var discovered = new Dictionary<string, LanRoomInfo>(StringComparer.OrdinalIgnoreCase);

        using var udp = new UdpClient(new IPEndPoint(IPAddress.Any, 0)) { EnableBroadcast = true };
        try { udp.Client.IOControl((IOControlCode)(-1744830452), [0, 0, 0, 0], null); } catch { }

        var sw = Stopwatch.StartNew();
        foreach (uint ver in (uint[])[27u, 26u, 24u, 20u, 0u])
        {
            byte[] probe = BuildSearchGamePacket(ver, ProductTftLe, 0);
            foreach (var ep in targets)
            {
                ct.ThrowIfCancellationRequested();
                try { await udp.SendAsync(probe, ep, ct).ConfigureAwait(false); } catch { }
            }
        }

        using var timeoutCts = CancellationTokenSource.CreateLinkedTokenSource(ct);
        timeoutCts.CancelAfter(Math.Clamp(timeoutMs, 100, 5000));
        try
        {
            while (!timeoutCts.IsCancellationRequested)
            {
                var recv = await udp.ReceiveAsync(timeoutCts.Token).ConfigureAwait(false);
                if (TryParseGameInfoPacket(recv.Buffer, recv.RemoteEndPoint, (int)sw.ElapsedMilliseconds, out var room) && room != null && discovered.Count < 256)
                    discovered.TryAdd($"{room.SourceIp}:{room.GamePort}:{room.HostCounter}:{room.RoomName}", room);
            }
        }
        catch (OperationCanceledException) when (!ct.IsCancellationRequested) { }
        catch (SocketException) { }

        return discovered.Values.OrderBy(r => r.LatencyMs).ThenBy(r => r.CleanRoomName, StringComparer.CurrentCultureIgnoreCase).ToList();
    }

    public static async Task<List<PeerProbeResult>> ProbePeerEndpointsAsync(IReadOnlyList<string>? peerSpecs, int timeoutMs = 800, CancellationToken ct = default)
    {
        if (peerSpecs == null || peerSpecs.Count == 0) return [];
        int clamped = Math.Clamp(timeoutMs, 150, 4000);
        return (await Task.WhenAll(peerSpecs.Where(s => !string.IsNullOrWhiteSpace(s)).Select(spec => ProbeSinglePeerAsync(spec.Trim(), clamped, ct))).ConfigureAwait(false)).ToList();
    }

    private static async Task<PeerProbeResult> ProbeSinglePeerAsync(string spec, int timeoutMs, CancellationToken ct)
    {
        if (!ConfigValidator.TryParseIpv4Endpoint(spec, out string ipText, out int port) || !IPAddress.TryParse(ipText, out var ip))
            return new() { PeerSpec = spec, IsValidEndpoint = false };

        var udpTask = ScanEndpointsAsync([new(ip, port)], timeoutMs, ct);
        var tcpTask = TryProbeTcpHostReachabilityAsync(ip, port, timeoutMs, ct);
        await Task.WhenAll(udpTask, tcpTask).ConfigureAwait(false);
        var firstRoom = (await udpTask.ConfigureAwait(false)).FirstOrDefault();
        var (hostReachable, hostRttMs) = await tcpTask.ConfigureAwait(false);
        return new()
        {
            PeerSpec = spec, IpAddress = ipText, Port = port, IsValidEndpoint = true,
            IcmpReachable = hostReachable, IcmpRttMs = hostRttMs,
            W3gsRoomFound = firstRoom != null, W3gsRttMs = firstRoom?.LatencyMs,
            ActiveRoomName = firstRoom?.CleanRoomName ?? string.Empty
        };
    }

    private static async Task<(bool Ok, int? RttMs)> TryProbeTcpHostReachabilityAsync(IPAddress ip, int port, int timeoutMs, CancellationToken ct)
    {
        using var timeoutCts = CancellationTokenSource.CreateLinkedTokenSource(ct);
        timeoutCts.CancelAfter(timeoutMs);
        using var sock = new Socket(AddressFamily.InterNetwork, SocketType.Stream, ProtocolType.Tcp);
        var sw = Stopwatch.StartNew();
        try { await sock.ConnectAsync(new IPEndPoint(ip, port), timeoutCts.Token).ConfigureAwait(false); return (true, (int)Math.Max(0, sw.ElapsedMilliseconds)); }
        catch (SocketException ex) when (ex.SocketErrorCode == SocketError.ConnectionRefused) { return (true, (int)Math.Max(0, sw.ElapsedMilliseconds)); }
        catch { return (false, null); }
    }
}
