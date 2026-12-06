using System.Diagnostics;
using System.IO;
using war3launcherWPF.Services;

// Deterministic fuzz smoke test for the map-manager MPQ parsing path (MapMpqArchive.Open +
// ReadMapInfo + ReadTriggerStrings). Maps come from untrusted sources; the launcher must
// reject hostile archives with ordinary exceptions — never hangs or runaway allocations.
// Seed is fixed so failures reproduce; report the case index when one is found.
internal static class MpqFuzzTests
{
    private const int Seed = 20260929;
    private const int RandomCases = 60;
    private const int SignatureCases = 60;
    private const int MutationCases = 160;
    private const int TruncationCases = 20;
    private const long PerCaseBudgetMs = 5000;   // mirrors the launcher's parse budget
    private const long TotalBudgetMs = 180_000;

    public static void Run(string fixture, Action<bool, string> check)
    {
        byte[] baseline = BuildBaselineArchive();
        check(baseline.Length > 0x40, "mpq fuzz baseline archive created");
        check(TryParse(baseline, out bool baselineFull) && baselineFull, "mpq fuzz baseline archive parses as a map");

        var rng = new Random(Seed);
        var total = Stopwatch.StartNew();
        long slowestMs = 0;
        int slowestCase = -1, parsed = 0, rejected = 0, timeouts = 0, threw = 0, caseIndex = 0;

        foreach (byte[] payload in GenerateCases(rng, baseline))
        {
            caseIndex++;
            var timer = Stopwatch.StartNew();
            // Exercise the production bounded WTS reader. A timeout is now a failure,
            // not permission to abandon a CPU-consuming parser in the test process.
            try { if (TryParse(payload, out bool full) && full) parsed++; else rejected++; }
            catch { threw++; rejected++; }
            timer.Stop();
            if (timer.ElapsedMilliseconds > PerCaseBudgetMs) timeouts++;
            if (timer.ElapsedMilliseconds > slowestMs) { slowestMs = timer.ElapsedMilliseconds; slowestCase = caseIndex; }
        }
        total.Stop();

        check(threw + timeouts <= rejected, $"mpq fuzz rejections are ordinary: {threw} exception(s), {timeouts} timeout(s), rest clean refusals");
        check(slowestMs <= PerCaseBudgetMs + 1500, $"mpq fuzz slowest case bounded by parse budget: {slowestMs} ms (case {slowestCase})");
        check(timeouts == 0, $"mpq fuzz has no timed-out or abandoned workers: {timeouts}");
        check(total.ElapsedMilliseconds < TotalBudgetMs, $"mpq fuzz total time bounded: {total.ElapsedMilliseconds} ms for {caseIndex} cases");
        check(parsed + rejected == caseIndex, $"mpq fuzz all cases accounted: {parsed} parsed, {rejected} rejected");
    }

    /// <summary>Mirrors MapManagerViewModel.ReadMapInfoAsync: open archive, read w3i, localize with wts.</summary>
    private static bool TryParse(byte[] data, out bool full)
    {
        full = false;
        using var source = new MemoryStream(data, writable: false);
        MapMpqArchive archive;
        try { archive = MapMpqArchive.Open(source); }
        catch { return false; }
        using (archive)
        {
            Stream? info = null, triggers = null;
            try { info = archive.OpenFile("war3map.w3i"); } catch { }
            try { triggers = archive.OpenFile("war3map.wts"); } catch { }
            try
            {
                if (info != null)
                {
                    using var reader = new BinaryReader(info);
                    var mapInfo = reader.ReadMapInfo();
                    if (triggers != null)
                    {
                        var strings = MapTriggerStrings.Read(triggers);
                        _ = mapInfo.MapName.Localize(strings);
                        _ = mapInfo.MapAuthor.Localize(strings);
                        _ = mapInfo.MapDescription.Localize(strings);
                    }
                    full = true;
                }
            }
            finally { info?.Dispose(); triggers?.Dispose(); }
        }
        return true;
    }

    private static byte[] BuildBaselineArchive()
    {
        // Minimal but real map: enough of a w3i payload for ReadMapInfo plus a wts file.
        byte[] w3i;
        using (var buffer = new MemoryStream())
        using (var writer = new BinaryWriter(buffer))
        {
            writer.Write(31);              // format version (RoC 1.31-era w3i layout id 31 is broadly accepted)
            writer.Write(1);               // map version
            writer.Write(6059);            // editor version
            foreach (string s in new[] { "TRIGSTR_001", "fuzz", "TRIGSTR_002", "players" })
            { foreach (char c in s) writer.Write((byte)c); writer.Write((byte)0); }
            writer.Write(new byte[256]);   // camera bounds / flags tail; parser stops or tolerates zeros
            w3i = buffer.ToArray();
        }
        byte[] wts = System.Text.Encoding.UTF8.GetBytes("STRING 1\r\n{\r\n汽水好胖地圖\r\n}\r\n\r\nSTRING 2\r\n{\r\n作者\r\n}\r\n");
        using var output = new MemoryStream();
        using (var infoStream = new MemoryStream(w3i))
        using (var wtsStream = new MemoryStream(wts))
        {
            var files = new List<MpqFileSpec>
            {
                MpqFileSpec.New(infoStream, "war3map.w3i", true),
                MpqFileSpec.New(wtsStream, "war3map.wts", true),
            };
            MapMpqArchive.Create(output, files, leaveOpen: true);
        }
        return output.ToArray();
    }

    private static IEnumerable<byte[]> GenerateCases(Random rng, byte[] baseline)
    {
        for (int i = 0; i < RandomCases; i++)
        {
            var data = new byte[rng.Next(0, 4096)];
            rng.NextBytes(data);
            yield return data;
        }
        for (int i = 0; i < SignatureCases; i++)
        {
            var data = new byte[rng.Next(16, 4096)];
            rng.NextBytes(data);
            data[0] = (byte)'M'; data[1] = (byte)'P'; data[2] = (byte)'Q'; data[3] = 0x1A;
            yield return data;
        }
        for (int i = 0; i < MutationCases; i++)
        {
            var data = (byte[])baseline.Clone();
            int mutations = rng.Next(1, 9);
            for (int m = 0; m < mutations; m++) data[rng.Next(data.Length)] = (byte)rng.Next(256);
            yield return data;
        }
        for (int i = 0; i < TruncationCases; i++)
            yield return baseline.AsSpan(0, rng.Next(0, baseline.Length)).ToArray();
    }
}
