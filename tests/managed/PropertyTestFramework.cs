using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Numerics;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;

/// <summary>
/// 零外部依賴之 WC3 託管端屬性測試（Property-Based Testing）核心框架。
/// PRNG 演算法（FNV-1a 64 + SplitMix64 + Xoshiro256**）與原生 C++ PropertyTestFramework.h 完全位元對齊。
/// </summary>
internal static class PbtConstants
{
    // ASCII "WC3PBT &" — C++ 與 C# 兩端完全一致之預設種子
    public const ulong DefaultSeed = 0x5743335042542026UL;
    public const int DefaultFastIterations = 32;
    public const int DefaultIoIterations = 8;
    public const int DefaultMaxShrinks = 250;
}

internal sealed class PbtConfig
{
    public ulong GlobalSeed { get; init; } = PbtConstants.DefaultSeed;
    public int? IterationsOverride { get; init; }
    public int MaxShrinks { get; init; } = PbtConstants.DefaultMaxShrinks;
    public string? Filter { get; init; }
    public string? ReproSpec { get; init; }
    public string? ExportXbPath { get; init; }
    public string? VerifyXbPath { get; init; }

    public int ResolveIterations(int defaultFast, bool isHeavyIo = false)
    {
        if (IterationsOverride is int n && n > 0)
            return isHeavyIo ? Math.Max(2, Math.Min(n, Math.Max(defaultFast, n / 3))) : n;
        return defaultFast;
    }

    public bool MatchesFilter(string propId, string title)
    {
        if (string.IsNullOrWhiteSpace(Filter)) return true;
        return propId.Contains(Filter, StringComparison.OrdinalIgnoreCase) ||
               title.Contains(Filter, StringComparison.OrdinalIgnoreCase);
    }

    public bool TryGetRepro(string propId, out ulong seed, out int caseIndex)
    {
        seed = 0;
        caseIndex = -1;
        if (string.IsNullOrWhiteSpace(ReproSpec)) return false;
        var parts = ReproSpec.Split(':');
        if (parts.Length != 3) return false;
        if (!parts[0].Equals(propId, StringComparison.OrdinalIgnoreCase)) return false;
        return TryParseSeed(parts[1], out seed) && int.TryParse(parts[2], NumberStyles.Integer, CultureInfo.InvariantCulture, out caseIndex) && caseIndex >= 0;
    }

    public static bool TryParseSeed(string? raw, out ulong seed)
    {
        seed = PbtConstants.DefaultSeed;
        if (string.IsNullOrWhiteSpace(raw)) return false;
        string s = raw.Trim();
        if (s.StartsWith("0x", StringComparison.OrdinalIgnoreCase))
            return ulong.TryParse(s[2..], NumberStyles.HexNumber, CultureInfo.InvariantCulture, out seed);
        return ulong.TryParse(s, NumberStyles.Integer, CultureInfo.InvariantCulture, out seed);
    }

    public static PbtConfig FromEnvironment(string[]? args = null)
    {
        ulong seed = PbtConstants.DefaultSeed;
        if (TryParseSeed(Environment.GetEnvironmentVariable("WC3_PBT_SEED"), out ulong envSeed))
            seed = envSeed;

        int? iterations = null;
        string? iterEnv = Environment.GetEnvironmentVariable("WC3_PBT_ITERATIONS")
                       ?? Environment.GetEnvironmentVariable("WC3_PBT_CASES");
        if (int.TryParse(iterEnv, NumberStyles.Integer, CultureInfo.InvariantCulture, out int envIter) && envIter > 0)
            iterations = envIter;

        int maxShrinks = PbtConstants.DefaultMaxShrinks;
        if (int.TryParse(Environment.GetEnvironmentVariable("WC3_PBT_MAX_SHRINKS"), NumberStyles.Integer, CultureInfo.InvariantCulture, out int envShrinks) && envShrinks >= 0)
            maxShrinks = envShrinks;

        string? filter = Environment.GetEnvironmentVariable("WC3_PBT_FILTER");
        string? repro = Environment.GetEnvironmentVariable("WC3_PBT_REPRO");
        string? exportXb = Environment.GetEnvironmentVariable("WC3_PBT_EXPORT_XB");
        string? verifyXb = Environment.GetEnvironmentVariable("WC3_PBT_VERIFY_XB");

        if (args != null)
        {
            for (int i = 0; i < args.Length; i++)
            {
                string a = args[i];
                if (a.StartsWith("--seed=", StringComparison.OrdinalIgnoreCase) && TryParseSeed(a[7..], out ulong argSeed))
                    seed = argSeed;
                else if ((a.StartsWith("--cases=", StringComparison.OrdinalIgnoreCase) || a.StartsWith("--iterations=", StringComparison.OrdinalIgnoreCase)))
                {
                    int eq = a.IndexOf('=');
                    if (int.TryParse(a[(eq + 1)..], NumberStyles.Integer, CultureInfo.InvariantCulture, out int n) && n > 0)
                        iterations = n;
                }
                else if (a.StartsWith("--max-shrinks=", StringComparison.OrdinalIgnoreCase) &&
                         int.TryParse(a[14..], NumberStyles.Integer, CultureInfo.InvariantCulture, out int ms) && ms >= 0)
                    maxShrinks = ms;
                else if (a.StartsWith("--filter=", StringComparison.OrdinalIgnoreCase))
                    filter = a[9..];
                else if (a.StartsWith("--repro=", StringComparison.OrdinalIgnoreCase))
                    repro = a[8..];
                else if (a.StartsWith("--export-xb=", StringComparison.OrdinalIgnoreCase))
                    exportXb = a[12..];
                else if (a.Equals("--export-xb", StringComparison.OrdinalIgnoreCase) && i + 1 < args.Length)
                    exportXb = args[++i];
                else if (a.StartsWith("--verify-xb=", StringComparison.OrdinalIgnoreCase))
                    verifyXb = a[12..];
                else if (a.Equals("--verify-xb", StringComparison.OrdinalIgnoreCase) && i + 1 < args.Length)
                    verifyXb = args[++i];
            }
        }

        return new PbtConfig
        {
            GlobalSeed = seed,
            IterationsOverride = iterations,
            MaxShrinks = maxShrinks,
            Filter = filter,
            ReproSpec = repro,
            ExportXbPath = exportXb,
            VerifyXbPath = verifyXb
        };
    }
}

/// <summary>
/// 確定性 PRNG：SplitMix64 種子展開 + Xoshiro256**，與原生 C++ 端完全位元對齊。
/// </summary>
internal sealed class PbtRng
{
    private ulong _s0, _s1, _s2, _s3;
    public ulong Seed { get; }

    public PbtRng(ulong seed)
    {
        Seed = seed;
        ulong sm = seed;
        _s0 = SplitMix64Next(ref sm);
        _s1 = SplitMix64Next(ref sm);
        _s2 = SplitMix64Next(ref sm);
        _s3 = SplitMix64Next(ref sm);
    }

    public static ulong Fnv1a64(string text)
    {
        byte[] bytes = Encoding.UTF8.GetBytes(text ?? string.Empty);
        return Fnv1a64(bytes);
    }

    public static ulong Fnv1a64(ReadOnlySpan<byte> bytes)
    {
        ulong hash = 14695981039346656037UL;
        for (int i = 0; i < bytes.Length; i++)
        {
            hash ^= bytes[i];
            hash *= 1099511628211UL;
        }
        return hash;
    }

    public static ulong SplitMix64Next(ref ulong state)
    {
        ulong z = state += 0x9E3779B97F4A7C15UL;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9UL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBUL;
        return z ^ (z >> 31);
    }

    public static ulong DerivePropertySeed(ulong globalSeed, string propId)
    {
        ulong state = globalSeed ^ Fnv1a64(propId);
        return SplitMix64Next(ref state);
    }

    public static ulong DeriveCaseSeed(ulong propSeed, int caseIndex)
    {
        ulong state = propSeed ^ ((ulong)(uint)caseIndex * 0x9E3779B97F4A7C15UL);
        return SplitMix64Next(ref state);
    }

    public ulong NextU64()
    {
        ulong result = BitOperations.RotateLeft(_s1 * 5UL, 7) * 9UL;
        ulong t = _s1 << 17;
        _s2 ^= _s0;
        _s3 ^= _s1;
        _s1 ^= _s2;
        _s0 ^= _s3;
        _s2 ^= t;
        _s3 = BitOperations.RotateLeft(_s3, 45);
        return result;
    }

    public uint NextU32() => (uint)(NextU64() >> 32);

    public ulong NextU64Range(ulong minInclusive, ulong maxInclusive)
    {
        if (maxInclusive <= minInclusive) return minInclusive;
        ulong span = maxInclusive - minInclusive;
        if (span == ulong.MaxValue) return NextU64();
        ulong bound = span + 1UL;
        ulong threshold = (0UL - bound) % bound;
        while (true)
        {
            ulong r = NextU64();
            if (r >= threshold) return minInclusive + (r % bound);
        }
    }

    public int NextInt(int minInclusive, int maxInclusive)
    {
        if (maxInclusive <= minInclusive) return minInclusive;
        ulong span = (ulong)((long)maxInclusive - minInclusive);
        return (int)((long)minInclusive + (long)NextU64Range(0UL, span));
    }

    public long NextLong(long minInclusive, long maxInclusive)
    {
        if (maxInclusive <= minInclusive) return minInclusive;
        ulong span = unchecked((ulong)maxInclusive - (ulong)minInclusive);
        return unchecked((long)((ulong)minInclusive + NextU64Range(0UL, span)));
    }

    public bool NextBool(double trueProbability = 0.5) => NextDouble() < trueProbability;

    public double NextDouble() => (NextU64() >> 11) * (1.0 / (1UL << 53));

    public byte[] NextBytes(int length)
    {
        if (length <= 0) return Array.Empty<byte>();
        byte[] buf = new byte[length];
        int i = 0;
        while (i < length)
        {
            ulong v = NextU64();
            int take = Math.Min(8, length - i);
            for (int b = 0; b < take; b++)
                buf[i + b] = (byte)(v >> (b * 8));
            i += take;
        }
        return buf;
    }

    public T Pick<T>(ReadOnlySpan<T> items) => items[NextInt(0, items.Length - 1)];

    public T PickList<T>(IReadOnlyList<T> items) => items[NextInt(0, items.Count - 1)];

    public void Shuffle<T>(IList<T> list)
    {
        for (int i = list.Count - 1; i > 0; i--)
        {
            int j = NextInt(0, i);
            (list[i], list[j]) = (list[j], list[i]);
        }
    }

    public PbtRng Fork() => new(NextU64());
}

/// <summary>
/// 偏向邊界值與對抗語料產生器集合。
/// </summary>
internal static class PbtGen
{
    private static readonly int[] EdgeInt32 =
    [
        0, 1, -1, 2, -2, 15, 16, 31, 32, 63, 64, 127, 128, 255, 256,
        512, 1023, 1024, 4096, 65535, 65536, int.MaxValue - 1, int.MaxValue,
        int.MinValue, int.MinValue + 1
    ];

    private static readonly uint[] EdgeUInt32 =
    [
        0u, 1u, 2u, 3u, 4u, 15u, 16u, 31u, 32u, 255u, 256u, 512u, 1024u, 4096u,
        65535u, 65536u, 0x7FFFFFFEu, 0x7FFFFFFFu, 0x80000000u, 0xFFFF0000u,
        0xFFFF0010u, uint.MaxValue - 1u, uint.MaxValue
    ];

    private static readonly long[] EdgeInt64 =
    [
        0L, 1L, -1L, int.MinValue, int.MaxValue, (long)int.MaxValue + 1L,
        (long)uint.MaxValue, (long)uint.MaxValue + 1L, long.MinValue, long.MaxValue
    ];

    private static readonly string[] ReservedDeviceNames =
    [
        "CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM9", "LPT1", "LPT9",
        "con.ttf", "Nul.otf", "Com1.txt", "lpt9.w3x"
    ];

    private static readonly string[] AdversarialPathCorpus =
    [
        "", " ", "   ", @"C:\", "C:", @"D:\", "D:",
        @"C:\War3", @"C:\War3\", @"C:\War3\\\", @"C:/War3/Maps/",
        @"\\?\C:\War3", @"\\?\C:\War3\", @"\\?\D:\", @"\\?\D:",
        @"\\?\UNC\fileserver\share\War3", @"\\fileserver\share\War3",
        @"\\.\pipe\wc3test", @"\Maps\Download\Test.w3x",
        @"..\outside.txt", @"Maps\..\..\Windows\win.ini",
        @"Extensions\Hero..v2.mpq", @"Mods\pack..mix",
        @"DZ_W3_~1.INI", @"WAR3LA~1\a.txt",
        @"Save\hero.txt:hidden", @"file.txt:Zone.Identifier",
        @"C:\魔獸爭霸III\Frozen Throne", @"D:\日本語ゲーム\魔獸 1.27a\",
        "CON", "NUL.ttf", "COM1.w3x", "aux.", "trailing. ", "embedded\0null.txt"
    ];

    private static readonly string[] ValidHotkeys =
    [
        "A", "Z", "Q", "W", "E", "R", "0", "1", "9",
        "F1", "F2", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12",
        "Space", "Enter", "Escape",
        "Ctrl+A", "Alt+Q", "Shift+F5", "Ctrl+Shift+F1", "Ctrl+Alt+F9", "Ctrl+Alt+Shift+F12",
        "Alt+1", "Ctrl+Space", "Shift+Enter"
    ];

    private static readonly string[] InvalidHotkeys =
    [
        "", "   ", "F0", "F00", "F01", "F09", "F+1", "F13", "F99",
        "Ctrl+Ctrl+F1", "Alt+Alt+Q", "Shift+Shift+A",
        "F1+Ctrl", "A+Alt", "Q+Shift",
        "Ctrl+", "+A", "Ctrl++A", "A+B", "Ctrl+Alt+",
        "Ｆ１", "Ctrl+中文", "Win+Win+A", "Tab", "UnknownKey"
    ];

    private static readonly string[] PlayerNameCorpus =
    [
        "", " ", "   ", "填入ID", " 填入ID ", "玩家", "?", "???", "Why??", "A?B",
        "Player1", "汽水好胖", "魔獸爭霸三玩家名稱超長測試一二三四五",
        "|cFFFF0000紅名|r", "Hello\0World", "Emoji🔥🎮玩家", "Name\tWith\r\nCtrl"
    ];

    public static int BiasedInt32(PbtRng rng, int min = int.MinValue, int max = int.MaxValue)
    {
        if (max <= min) return min;
        if (rng.NextBool(0.30))
        {
            int[] inRange = EdgeInt32.Where(v => v >= min && v <= max).ToArray();
            if (inRange.Length > 0) return rng.Pick<int>(inRange);
        }
        return rng.NextInt(min, max);
    }

    public static uint BiasedUInt32(PbtRng rng, uint min = 0u, uint max = uint.MaxValue)
    {
        if (max <= min) return min;
        if (rng.NextBool(0.30))
        {
            uint[] inRange = EdgeUInt32.Where(v => v >= min && v <= max).ToArray();
            if (inRange.Length > 0) return rng.Pick<uint>(inRange);
        }
        return (uint)rng.NextU64Range(min, max);
    }

    public static long BiasedInt64(PbtRng rng, long min = long.MinValue, long max = long.MaxValue)
    {
        if (max <= min) return min;
        if (rng.NextBool(0.30))
        {
            long[] inRange = EdgeInt64.Where(v => v >= min && v <= max).ToArray();
            if (inRange.Length > 0) return rng.Pick<long>(inRange);
        }
        return rng.NextLong(min, max);
    }

    public static double BiasedDouble(PbtRng rng, double min = -1e6, double max = 1e6, bool allowNonFinite = false)
    {
        if (allowNonFinite && rng.NextBool(0.15))
        {
            return rng.Pick<double>([double.NaN, double.PositiveInfinity, double.NegativeInfinity, -0.0, 0.0]);
        }
        if (rng.NextBool(0.25))
        {
            double[] edges = [min, max, 0.0, 1.0, -1.0, 0.5, 120.6, 1650.25, 2400.75];
            var valid = edges.Where(v => v >= min && v <= max).ToArray();
            if (valid.Length > 0) return rng.Pick<double>(valid);
        }
        return min + rng.NextDouble() * (max - min);
    }

    public static string AsciiIdentifier(PbtRng rng, int minLen = 1, int maxLen = 16)
    {
        const string alphabet = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-";
        int len = rng.NextInt(minLen, maxLen);
        var chars = new char[len];
        for (int i = 0; i < len; i++) chars[i] = alphabet[rng.NextInt(0, alphabet.Length - 1)];
        return new string(chars);
    }

    public static string UnicodeText(PbtRng rng, int minLen = 0, int maxLen = 40, bool allowControls = false)
    {
        const string pool = "abcXYZ0123456789_- .,;:#|\"'\\/()[]{}=+?魔獸爭霸汽水好胖測試中文日本語한국어";
        int len = rng.NextInt(minLen, maxLen);
        var sb = new StringBuilder(len);
        for (int i = 0; i < len; i++)
        {
            if (allowControls && rng.NextBool(0.08))
            {
                sb.Append(rng.Pick<char>(['\0', '\r', '\n', '\t', (char)0x07]));
            }
            else if (rng.NextBool(0.05))
            {
                sb.Append("🔥");
            }
            else
            {
                sb.Append(pool[rng.NextInt(0, pool.Length - 1)]);
            }
        }
        return sb.ToString();
    }

    public static string AdversarialPath(PbtRng rng)
    {
        if (rng.NextBool(0.55)) return rng.Pick<string>(AdversarialPathCorpus);
        if (rng.NextBool(0.15)) return rng.Pick<string>(ReservedDeviceNames);
        string drive = rng.Pick<string>(["C", "D", "E", "c", "d"]);
        string prefix = rng.Pick<string>([$"{drive}:\\", $@"\\?\{drive}:\", $@"\\srv\share\", $@"\\?\UNC\srv\share\"]);
        int depth = rng.NextInt(0, 4);
        var parts = new List<string>(depth);
        for (int i = 0; i < depth; i++)
        {
            parts.Add(rng.NextInt(0, 4) switch
            {
                0 => "War3_" + AsciiIdentifier(rng, 1, 6),
                1 => rng.Pick<string>(["魔獸爭霸", "Frozen Throne", "日本語", "a..b", "Maps"]),
                2 => "..",
                3 => rng.Pick<string>(ReservedDeviceNames),
                _ => AsciiIdentifier(rng, 2, 10)
            });
        }
        string sep = rng.NextBool(0.75) ? "\\" : "/";
        string tail = rng.Pick<string>(["", "\\", "\\\\", "/"]);
        return prefix + string.Join(sep, parts) + tail;
    }

    public static string ValidWindowsPath(PbtRng rng)
    {
        string drive = rng.Pick<string>(["C", "D", "E", "c", "d"]);
        string prefix = rng.Pick<string>([$"{drive}:\\", $@"\\?\{drive}:\", $@"\\server\share\", $@"\\?\UNC\server\share\"]);
        int depth = rng.NextInt(1, 3);
        var parts = new List<string>(depth);
        for (int i = 0; i < depth; i++)
        {
            parts.Add(rng.NextInt(0, 3) switch
            {
                0 => "War3_" + AsciiIdentifier(rng, 2, 8),
                1 => rng.Pick<string>(["魔獸爭霸III", "Frozen Throne", "日本語遊戲", "Game 1.27a", "SubFolder"]),
                _ => "Dir" + rng.NextInt(1, 99).ToString(CultureInfo.InvariantCulture)
            });
        }
        string sep = rng.NextBool(0.8) ? "\\" : "/";
        string tail = rng.Pick<string>(["", "\\", "\\\\", "/"]);
        return prefix + string.Join(sep, parts) + tail;
    }

    public static string HotkeyExpr(PbtRng rng, bool includeInvalid = true)
    {
        if (includeInvalid && rng.NextBool(0.45))
            return rng.Pick<string>(InvalidHotkeys);
        if (rng.NextBool(0.60))
            return rng.Pick<string>(ValidHotkeys);

        var mods = new List<string>();
        if (rng.NextBool(0.4)) mods.Add("Ctrl");
        if (rng.NextBool(0.4)) mods.Add("Alt");
        if (rng.NextBool(0.4)) mods.Add("Shift");
        if (includeInvalid && rng.NextBool(0.15)) mods.Add("Win");
        string main = rng.NextInt(0, 3) switch
        {
            0 => ((char)rng.NextInt('A', 'Z')).ToString(),
            1 => ((char)rng.NextInt('0', '9')).ToString(),
            2 => "F" + rng.NextInt(1, 12).ToString(CultureInfo.InvariantCulture),
            _ => rng.Pick<string>(["Space", "Enter", "Escape"])
        };
        mods.Add(main);
        string joined = string.Join("+", mods);
        return rng.NextBool(0.2) ? " " + joined.ToLowerInvariant() + " " : joined;
    }

    public static string PlayerName(PbtRng rng)
    {
        if (rng.NextBool(0.6)) return rng.Pick<string>(PlayerNameCorpus);
        return UnicodeText(rng, 1, 24, allowControls: rng.NextBool(0.2));
    }

    public static byte[] MutateBytes(PbtRng rng, byte[] baseline, int maxMutations = 4)
    {
        byte[] copy = (byte[])baseline.Clone();
        if (copy.Length == 0) return copy;
        int ops = rng.NextInt(1, Math.Max(1, maxMutations));
        for (int i = 0; i < ops; i++)
        {
            int mode = rng.NextInt(0, 3);
            if (mode == 0)
            {
                int idx = rng.NextInt(0, copy.Length - 1);
                copy[idx] ^= (byte)(1 << rng.NextInt(0, 7));
            }
            else if (mode == 1)
            {
                int idx = rng.NextInt(0, copy.Length - 1);
                copy[idx] = rng.Pick<byte>([0x00, 0xFF, 0x7F, 0x80, (byte)rng.NextInt(0, 255)]);
            }
            else if (mode == 2 && copy.Length > 1)
            {
                int newLen = rng.NextInt(0, copy.Length - 1);
                Array.Resize(ref copy, newLen);
                if (copy.Length == 0) break;
            }
            else
            {
                int extra = rng.NextInt(1, 16);
                int oldLen = copy.Length;
                Array.Resize(ref copy, oldLen + extra);
                rng.NextBytes(extra).CopyTo(copy, oldLen);
            }
        }
        return copy;
    }

    public static List<TCmd> CommandSequence<TCmd>(PbtRng rng, int minLen, int maxLen, Func<PbtRng, int, TCmd> genCmd)
    {
        int len = rng.NextInt(minLen, maxLen);
        var list = new List<TCmd>(len);
        for (int i = 0; i < len; i++) list.Add(genCmd(rng, i));
        return list;
    }
}

/// <summary>
/// 自動反例縮減器（Shrinking）：支援數值二分、字串／路徑／位元組與命令序列 Zeller ddmin。
/// </summary>
internal static class PbtShrink
{
    public static IEnumerable<int> Int32(int value, int target = 0)
    {
        if (value == target) yield break;
        yield return target;
        long diff = (long)value - target;
        long step = diff / 2;
        while (step != 0)
        {
            long cand = value - step;
            if (cand != value && cand != target) yield return (int)cand;
            step /= 2;
        }
        long oneStep = value > target ? (long)value - 1 : (long)value + 1;
        if (oneStep != value && oneStep != target) yield return (int)oneStep;
    }

    public static IEnumerable<uint> UInt32(uint value, uint target = 0u)
    {
        if (value == target) yield break;
        yield return target;
        ulong diff = value > target ? value - target : target - value;
        ulong step = diff / 2;
        while (step != 0)
        {
            uint cand = value > target ? (uint)(value - step) : (uint)(value + step);
            if (cand != value && cand != target) yield return cand;
            step /= 2;
        }
        uint oneStep = value > target ? value - 1u : value + 1u;
        if (oneStep != value && oneStep != target) yield return oneStep;
    }

    public static IEnumerable<long> Int64(long value, long target = 0L)
    {
        if (value == target) yield break;
        yield return target;
        long step = (value - target) / 2;
        while (step != 0)
        {
            long cand = value - step;
            if (cand != value && cand != target) yield return cand;
            step /= 2;
        }
        long oneStep = value > target ? value - 1L : value + 1L;
        if (oneStep != value && oneStep != target) yield return oneStep;
    }

    public static IEnumerable<double> Double(double value)
    {
        if (double.IsNaN(value) || double.IsInfinity(value)) yield break;
        if (value == 0.0) yield break;
        yield return 0.0;
        double trunc = Math.Truncate(value);
        if (trunc != value && trunc != 0.0) yield return trunc;
        double half = value / 2.0;
        if (Math.Abs(half) >= 1e-6 && half != value) yield return half;
    }

    public static IEnumerable<string> String(string value)
    {
        if (string.IsNullOrEmpty(value)) yield break;
        yield return string.Empty;
        int len = value.Length;
        if (len > 1)
        {
            int half = len / 2;
            yield return value[..half];
            yield return value[half..];
            for (int i = 0; i < len && i < 32; i++)
                yield return value.Remove(i, 1);
        }
        for (int i = 0; i < len && i < 16; i++)
        {
            char c = value[i];
            if (c != 'a')
            {
                char[] arr = value.ToCharArray();
                arr[i] = c > 'a' ? 'a' : '0';
                string cand = new(arr);
                if (cand != value) yield return cand;
            }
        }
    }

    public static IEnumerable<string> PathString(string path)
    {
        if (string.IsNullOrEmpty(path)) yield break;
        string[] segs = path.Split(['\\', '/']);
        if (segs.Length > 2)
        {
            for (int i = 1; i < segs.Length; i++)
            {
                var reduced = segs.Where((_, idx) => idx != i);
                yield return string.Join("\\", reduced);
            }
        }
        foreach (string s in String(path)) yield return s;
    }

    public static IEnumerable<byte[]> Bytes(byte[] data)
    {
        if (data.Length == 0) yield break;
        yield return Array.Empty<byte>();
        if (data.Length > 1)
        {
            int half = data.Length / 2;
            yield return data[..half];
            yield return data[half..];
            int step = Math.Max(1, data.Length / 16);
            for (int i = 0; i < data.Length; i += step)
            {
                byte[] smaller = new byte[data.Length - 1];
                Buffer.BlockCopy(data, 0, smaller, 0, i);
                Buffer.BlockCopy(data, i + 1, smaller, i, data.Length - i - 1);
                yield return smaller;
            }
        }
        for (int i = 0; i < data.Length && i < 16; i++)
        {
            if (data[i] != 0)
            {
                byte[] copy = (byte[])data.Clone();
                copy[i] = 0;
                yield return copy;
            }
        }
    }

    /// <summary>
    /// Zeller Delta Debugging (ddmin) 演算法：以對數至線性步數將失敗序列縮減至 1-minimal。
    /// </summary>
    public static (List<T> Minimal, int Steps) Ddmin<T>(
        IReadOnlyList<T> items,
        Func<IReadOnlyList<T>, bool> stillFails,
        int maxSteps = 200)
    {
        var current = items.ToList();
        int steps = 0;
        if (current.Count <= 1 || maxSteps <= 0) return (current, 0);

        int n = 2;
        while (current.Count >= 2 && steps < maxSteps)
        {
            int len = current.Count;
            n = Math.Min(n, len);
            int chunkSize = (len + n - 1) / n;
            bool reduced = false;

            // 1. 先嘗試單獨保留某一塊（快速對半收斂）
            for (int i = 0; i < len && steps < maxSteps; i += chunkSize)
            {
                int take = Math.Min(chunkSize, len - i);
                if (take >= len) continue;
                var subset = current.GetRange(i, take);
                steps++;
                if (stillFails(subset))
                {
                    current = subset;
                    n = 2;
                    reduced = true;
                    break;
                }
            }
            if (reduced) continue;

            // 2. 嘗試移除某一塊（補集）
            if (n > 2)
            {
                for (int i = 0; i < len && steps < maxSteps; i += chunkSize)
                {
                    int skip = Math.Min(chunkSize, len - i);
                    var complement = new List<T>(len - skip);
                    if (i > 0) complement.AddRange(current.GetRange(0, i));
                    if (i + skip < len) complement.AddRange(current.GetRange(i + skip, len - i - skip));
                    if (complement.Count == 0) continue;
                    steps++;
                    if (stillFails(complement))
                    {
                        current = complement;
                        n = Math.Max(n - 1, 2);
                        reduced = true;
                        break;
                    }
                }
                if (reduced) continue;
            }

            if (n >= current.Count) break;
            n = Math.Min(current.Count, n * 2);
        }

        // 若剩餘長度為 1，也嘗試空序列
        if (current.Count == 1 && steps < maxSteps)
        {
            steps++;
            if (stillFails(Array.Empty<T>()))
                current.Clear();
        }

        return (current, steps);
    }

    public static (List<TCmd> Minimal, int Steps) CommandSequence<TCmd>(
        IReadOnlyList<TCmd> sequence,
        Func<IReadOnlyList<TCmd>, bool> stillFails,
        Func<TCmd, IEnumerable<TCmd>>? shrinkCmd = null,
        int maxSteps = 250)
    {
        var (minimal, steps) = Ddmin(sequence, stillFails, maxSteps);
        if (shrinkCmd == null || steps >= maxSteps) return (minimal, steps);

        bool improved = true;
        while (improved && steps < maxSteps)
        {
            improved = false;
            for (int i = 0; i < minimal.Count && steps < maxSteps; i++)
            {
                foreach (TCmd cand in shrinkCmd(minimal[i]))
                {
                    if (steps >= maxSteps) break;
                    var trial = new List<TCmd>(minimal) { [i] = cand };
                    steps++;
                    if (stillFails(trial))
                    {
                        minimal = trial;
                        improved = true;
                        break;
                    }
                }
            }
        }
        return (minimal, steps);
    }

    public static (string Minimal, int Steps) ShrinkStringDdmin(string value, Func<string, bool> stillFails, int maxSteps = 150)
    {
        var (chars, steps) = Ddmin(value.ToCharArray(), list => stillFails(new string(list.ToArray())), maxSteps);
        string cur = new(chars.ToArray());
        bool improved = true;
        while (improved && steps < maxSteps)
        {
            improved = false;
            for (int i = 0; i < cur.Length && steps < maxSteps; i++)
            {
                char c = cur[i];
                char[] simpler = c switch
                {
                    'a' => Array.Empty<char>(),
                    '0' => Array.Empty<char>(),
                    _ when char.IsLetter(c) => ['a'],
                    _ when char.IsDigit(c) => ['0'],
                    _ => ['a', '0', ' ']
                };
                foreach (char rep in simpler)
                {
                    if (steps >= maxSteps) break;
                    char[] arr = cur.ToCharArray();
                    arr[i] = rep;
                    string cand = new(arr);
                    steps++;
                    if (stillFails(cand))
                    {
                        cur = cand;
                        improved = true;
                        break;
                    }
                }
            }
        }
        return (cur, steps);
    }

    public static (byte[] Minimal, int Steps) ShrinkBytesDdmin(byte[] data, Func<byte[], bool> stillFails, int maxSteps = 150)
    {
        var (list, steps) = Ddmin(data, seq => stillFails(seq.ToArray()), maxSteps);
        byte[] cur = list.ToArray();
        for (int i = 0; i < cur.Length && steps < maxSteps; i++)
        {
            if (cur[i] == 0) continue;
            byte[] cand = (byte[])cur.Clone();
            cand[i] = 0;
            steps++;
            if (stillFails(cand)) cur = cand;
        }
        return (cur, steps);
    }
}

internal sealed record PbtResult(
    bool Passed,
    string PropertyId,
    string Title,
    int CasesRun,
    ulong Seed,
    int FailingCaseIndex,
    int ShrinkSteps,
    string? FailureReason,
    string? MinimalInput,
    double ElapsedMs)
{
    public string ToDisplayName()
    {
        if (Passed)
            return $"{PropertyId} {Title} ({CasesRun} cases, seed=0x{Seed:X16}, {ElapsedMs:F0}ms)";
        return $"{PropertyId} {Title} [FAILED case={FailingCaseIndex}, seed=0x{Seed:X16}, shrunk={ShrinkSteps}]: {FailureReason} | minimal={MinimalInput}";
    }
}

internal sealed class PbtStateMachineSpec<TModel, TSut, TCmd>
{
    public required Func<TModel> InitModel { get; init; }
    public required Func<TSut> InitSut { get; init; }
    public Func<TModel, TCmd, bool>? Precondition { get; init; }
    public required Func<TModel, TSut, TCmd, (bool Ok, string? Reason)> ApplyAndCheck { get; init; }
    public Func<TModel, TSut, (bool Ok, string? Reason)>? Invariant { get; init; }
    public Action<TSut>? CleanupSut { get; init; }
    public required Func<PbtRng, TModel, int, TCmd> GenCommand { get; init; }
    public Func<TCmd, IEnumerable<TCmd>>? ShrinkCommand { get; init; }
    public Func<TCmd, string>? FormatCommand { get; init; }
    public int MinSteps { get; init; } = 4;
    public int MaxSteps { get; init; } = 24;
}

internal static class PbtRunner
{
    public static PbtResult ForAll<T>(
        string propId,
        string title,
        Func<PbtRng, int, T> generator,
        Func<T, (bool Ok, string? Reason)> predicate,
        Func<T, IEnumerable<T>>? shrinker = null,
        Func<T, string>? format = null,
        int? casesOverride = null,
        bool isHeavyIo = false,
        PbtConfig? config = null)
    {
        config ??= PbtConfig.FromEnvironment();
        if (!config.MatchesFilter(propId, title))
            return new PbtResult(true, propId, title + " [filtered]", 0, config.GlobalSeed, -1, 0, null, null, 0);

        var sw = Stopwatch.StartNew();
        ulong propSeed = PbtRng.DerivePropertySeed(config.GlobalSeed, propId);
        int totalCases = casesOverride ?? config.ResolveIterations(isHeavyIo ? PbtConstants.DefaultIoIterations : PbtConstants.DefaultFastIterations, isHeavyIo);
        int startCase = 0;

        if (config.TryGetRepro(propId, out ulong reproSeed, out int reproCase))
        {
            propSeed = reproSeed;
            startCase = reproCase;
            totalCases = reproCase + 1;
        }

        int ran = 0;
        for (int c = startCase; c < totalCases; c++)
        {
            ran++;
            var caseRng = new PbtRng(PbtRng.DeriveCaseSeed(propSeed, c));
            T input = generator(caseRng, c);
            var (ok, reason) = SafeEval(predicate, input);
            if (!ok)
            {
                T minimal = input;
                string? minReason = reason;
                int shrinkSteps = 0;
                if (shrinker != null && config.MaxShrinks > 0)
                {
                    bool improved = true;
                    while (improved && shrinkSteps < config.MaxShrinks)
                    {
                        improved = false;
                        foreach (T cand in shrinker(minimal))
                        {
                            if (shrinkSteps >= config.MaxShrinks) break;
                            shrinkSteps++;
                            var (candOk, candReason) = SafeEval(predicate, cand);
                            if (!candOk)
                            {
                                minimal = cand;
                                minReason = candReason;
                                improved = true;
                                break;
                            }
                        }
                    }
                }
                sw.Stop();
                string formatted = format != null ? format(minimal) : (minimal?.ToString() ?? "<null>");
                return new PbtResult(false, propId, title, ran, propSeed, c, shrinkSteps, minReason, formatted, sw.Elapsed.TotalMilliseconds);
            }
        }

        sw.Stop();
        return new PbtResult(true, propId, title, ran, propSeed, -1, 0, null, null, sw.Elapsed.TotalMilliseconds);
    }

    public static async Task<PbtResult> ForAllAsync<T>(
        string propId,
        string title,
        Func<PbtRng, int, T> generator,
        Func<T, Task<(bool Ok, string? Reason)>> predicate,
        Func<T, IEnumerable<T>>? shrinker = null,
        Func<T, string>? format = null,
        int? casesOverride = null,
        bool isHeavyIo = false,
        PbtConfig? config = null)
    {
        config ??= PbtConfig.FromEnvironment();
        if (!config.MatchesFilter(propId, title))
            return new PbtResult(true, propId, title + " [filtered]", 0, config.GlobalSeed, -1, 0, null, null, 0);

        var sw = Stopwatch.StartNew();
        ulong propSeed = PbtRng.DerivePropertySeed(config.GlobalSeed, propId);
        int totalCases = casesOverride ?? config.ResolveIterations(isHeavyIo ? PbtConstants.DefaultIoIterations : PbtConstants.DefaultFastIterations, isHeavyIo);
        int startCase = 0;

        if (config.TryGetRepro(propId, out ulong reproSeed, out int reproCase))
        {
            propSeed = reproSeed;
            startCase = reproCase;
            totalCases = reproCase + 1;
        }

        int ran = 0;
        for (int c = startCase; c < totalCases; c++)
        {
            ran++;
            var caseRng = new PbtRng(PbtRng.DeriveCaseSeed(propSeed, c));
            T input = generator(caseRng, c);
            var (ok, reason) = await SafeEvalAsync(predicate, input).ConfigureAwait(false);
            if (!ok)
            {
                T minimal = input;
                string? minReason = reason;
                int shrinkSteps = 0;
                if (shrinker != null && config.MaxShrinks > 0)
                {
                    bool improved = true;
                    while (improved && shrinkSteps < config.MaxShrinks)
                    {
                        improved = false;
                        foreach (T cand in shrinker(minimal))
                        {
                            if (shrinkSteps >= config.MaxShrinks) break;
                            shrinkSteps++;
                            var (candOk, candReason) = await SafeEvalAsync(predicate, cand).ConfigureAwait(false);
                            if (!candOk)
                            {
                                minimal = cand;
                                minReason = candReason;
                                improved = true;
                                break;
                            }
                        }
                    }
                }
                sw.Stop();
                string formatted = format != null ? format(minimal) : (minimal?.ToString() ?? "<null>");
                return new PbtResult(false, propId, title, ran, propSeed, c, shrinkSteps, minReason, formatted, sw.Elapsed.TotalMilliseconds);
            }
        }

        sw.Stop();
        return new PbtResult(true, propId, title, ran, propSeed, -1, 0, null, null, sw.Elapsed.TotalMilliseconds);
    }

    public static PbtResult RunStateMachine<TModel, TSut, TCmd>(
        string propId,
        string title,
        PbtStateMachineSpec<TModel, TSut, TCmd> spec,
        int? casesOverride = null,
        bool isHeavyIo = false,
        PbtConfig? config = null)
    {
        config ??= PbtConfig.FromEnvironment();
        if (!config.MatchesFilter(propId, title))
            return new PbtResult(true, propId, title + " [filtered]", 0, config.GlobalSeed, -1, 0, null, null, 0);

        var sw = Stopwatch.StartNew();
        ulong propSeed = PbtRng.DerivePropertySeed(config.GlobalSeed, propId);
        int totalCases = casesOverride ?? config.ResolveIterations(isHeavyIo ? PbtConstants.DefaultIoIterations : PbtConstants.DefaultFastIterations, isHeavyIo);
        int startCase = 0;
        if (config.TryGetRepro(propId, out ulong reproSeed, out int reproCase))
        {
            propSeed = reproSeed;
            startCase = reproCase;
            totalCases = reproCase + 1;
        }

        (bool Ok, string? Reason) Execute(IReadOnlyList<TCmd> commands)
        {
            TModel model = spec.InitModel();
            TSut sut = spec.InitSut();
            try
            {
                for (int i = 0; i < commands.Count; i++)
                {
                    TCmd cmd = commands[i];
                    if (spec.Precondition != null && !spec.Precondition(model, cmd))
                        continue;
                    var stepRes = spec.ApplyAndCheck(model, sut, cmd);
                    if (!stepRes.Ok)
                        return (false, $"step[{i}] {FormatCmd(cmd)}: {stepRes.Reason}");
                    if (spec.Invariant != null)
                    {
                        var invRes = spec.Invariant(model, sut);
                        if (!invRes.Ok)
                            return (false, $"invariant after step[{i}] {FormatCmd(cmd)}: {invRes.Reason}");
                    }
                }
                return (true, null);
            }
            catch (Exception ex)
            {
                return (false, $"unhandled {ex.GetType().Name}: {ex.Message}");
            }
            finally
            {
                spec.CleanupSut?.Invoke(sut);
            }
        }

        string FormatCmd(TCmd cmd) => spec.FormatCommand != null ? spec.FormatCommand(cmd) : (cmd?.ToString() ?? "<null>");

        int ran = 0;
        for (int c = startCase; c < totalCases; c++)
        {
            ran++;
            var caseRng = new PbtRng(PbtRng.DeriveCaseSeed(propSeed, c));
            int steps = caseRng.NextInt(spec.MinSteps, spec.MaxSteps);
            TModel genModel = spec.InitModel();
            var seq = new List<TCmd>(steps);
            for (int s = 0; s < steps; s++)
                seq.Add(spec.GenCommand(caseRng, genModel, s));

            var (ok, reason) = Execute(seq);
            if (!ok)
            {
                string? minReason = reason;
                var (minimal, shrinkSteps) = PbtShrink.CommandSequence(
                    seq,
                    trial =>
                    {
                        var r = Execute(trial);
                        if (!r.Ok) minReason = r.Reason;
                        return !r.Ok;
                    },
                    spec.ShrinkCommand,
                    config.MaxShrinks);
                sw.Stop();
                string summary = "[" + string.Join(" -> ", minimal.Select(FormatCmd)) + "]";
                return new PbtResult(false, propId, title, ran, propSeed, c, shrinkSteps, minReason, summary, sw.Elapsed.TotalMilliseconds);
            }
        }

        sw.Stop();
        return new PbtResult(true, propId, title, ran, propSeed, -1, 0, null, null, sw.Elapsed.TotalMilliseconds);
    }

    public static void Report(Action<bool, string> check, PbtResult result)
        => check(result.Passed, result.ToDisplayName());

    private static (bool Ok, string? Reason) SafeEval<T>(Func<T, (bool Ok, string? Reason)> predicate, T input)
    {
        try { return predicate(input); }
        catch (Exception ex) { return (false, $"unhandled {ex.GetType().Name}: {ex.Message}"); }
    }

    private static async Task<(bool Ok, string? Reason)> SafeEvalAsync<T>(Func<T, Task<(bool Ok, string? Reason)>> predicate, T input)
    {
        try { return await predicate(input).ConfigureAwait(false); }
        catch (Exception ex) { return (false, $"unhandled {ex.GetType().Name}: {ex.Message}"); }
    }

    /// <summary>
    /// 框架自檢（Meta-Test）：驗證確定性 PRNG 向量，以及整數／字串／位元組／狀態機 ddmin 縮減器對故意注入故障皆能縮減至最小反例。
    /// </summary>
    public static void RunFrameworkSelfChecks(Action<bool, string> check, PbtConfig? config = null)
    {
        config ??= PbtConfig.FromEnvironment();

        // 1. PRNG 確定性與獨立性質種子隔離檢查
        var r1 = new PbtRng(PbtConstants.DefaultSeed);
        var r2 = new PbtRng(PbtConstants.DefaultSeed);
        ulong[] seq1 = Enumerable.Range(0, 8).Select(_ => r1.NextU64()).ToArray();
        ulong[] seq2 = Enumerable.Range(0, 8).Select(_ => r2.NextU64()).ToArray();
        ulong sA = PbtRng.DerivePropertySeed(PbtConstants.DefaultSeed, "PROP-CS-001");
        ulong sB = PbtRng.DerivePropertySeed(PbtConstants.DefaultSeed, "PROP-CS-002");
        check(seq1.SequenceEqual(seq2) && sA != sB && seq1.Distinct().Count() == 8,
            "PBT-META-001 SplitMix64+Xoshiro256** PRNG deterministic & per-property seed isolated");

        // 2. 整數二分縮減器自檢：注入「value >= 42 失敗」，應自動收斂至精確最小反例 42
        var intFail = ForAll(
            "PBT-META-INT", "injected int failure",
            (rng, _) => rng.NextInt(500, 100000),
            v => (v < 42, $"expected < 42, got {v}"),
            v => PbtShrink.Int32(v, 0),
            v => v.ToString(CultureInfo.InvariantCulture),
            casesOverride: 10,
            config: new PbtConfig { GlobalSeed = config.GlobalSeed, MaxShrinks = 200 });
        check(!intFail.Passed && intFail.MinimalInput == "42" && intFail.ShrinkSteps > 0,
            $"PBT-META-002 Int32 shrinker converges injected failure to exact minimal 42 (got={intFail.MinimalInput}, steps={intFail.ShrinkSteps})");

        // 3. 字串 ddmin 縮減器自檢：注入「包含 'X' 且包含 'Y' 失敗」，100 字元輸入應縮減至 2 字元 ("XY" 或 "YX")
        var strRng = new PbtRng(PbtRng.DerivePropertySeed(config.GlobalSeed, "PBT-META-STR"));
        string noisy = PbtGen.AsciiIdentifier(strRng, 40, 40) + "X" + PbtGen.AsciiIdentifier(strRng, 40, 40) + "Y" + PbtGen.AsciiIdentifier(strRng, 20, 20);
        var (minStr, strSteps) = PbtShrink.ShrinkStringDdmin(noisy, s => s.Contains('X') && s.Contains('Y'), 200);
        check(minStr.Length == 2 && minStr.Contains('X') && minStr.Contains('Y'),
            $"PBT-META-003 String ddmin shrinker reduces 102-char failure to 2-char minimal '{minStr}' (steps={strSteps})");

        // 4. 位元組陣列 ddmin 縮減器自檢：注入「含 0xDE 與 0xAD 失敗」，256B 雜訊應縮減至 2B
        byte[] noisyBytes = strRng.NextBytes(256);
        for (int i = 0; i < noisyBytes.Length; i++)
            if (noisyBytes[i] is 0xDE or 0xAD) noisyBytes[i] = 0x11;
        noisyBytes[37] = 0xDE;
        noisyBytes[201] = 0xAD;
        var (minBytes, byteSteps) = PbtShrink.ShrinkBytesDdmin(noisyBytes, b => b.Contains((byte)0xDE) && b.Contains((byte)0xAD), 200);
        check(minBytes.Length == 2 && minBytes[0] == 0xDE && minBytes[1] == 0xAD,
            $"PBT-META-004 Byte-array ddmin shrinker reduces 256B failure to 2B [DE,AD] (len={minBytes.Length}, steps={byteSteps})");

        // 5. 命令序列狀態機 ddmin 縮減器自檢：30 步命令內含「先 Open 再 Corrupt 再 Close」失敗，應縮減至 <= 3 步
        var cmds = new List<string>();
        for (int i = 0; i < 10; i++) cmds.Add("Noop");
        cmds.Add("Open");
        for (int i = 0; i < 8; i++) cmds.Add("Noop");
        cmds.Add("Corrupt");
        for (int i = 0; i < 8; i++) cmds.Add("Noop");
        cmds.Add("Close");
        for (int i = 0; i < 5; i++) cmds.Add("Noop");

        var (minSeq, seqSteps) = PbtShrink.CommandSequence<string>(
            cmds,
            trial =>
            {
                bool open = false, corrupted = false;
                foreach (string op in trial)
                {
                    if (op == "Open") open = true;
                    else if (op == "Corrupt" && open) corrupted = true;
                    else if (op == "Close" && open && corrupted) return true; // fails!
                }
                return false;
            },
            maxSteps: 200);
        check(minSeq.SequenceEqual(["Open", "Corrupt", "Close"]),
            $"PBT-META-005 StateMachine ddmin shrinks 34-step command trace to exact 3-step [Open->Corrupt->Close] (actual={minSeq.Count}, steps={seqSteps})");
    }
}

/// <summary>
/// 隔離暫存沙盒：一律置於 Path.GetTempPath() 之下，Dispose 時清除唯讀屬性並完全刪除。
/// </summary>
internal sealed class PbtTempSandbox : IDisposable
{
    public string Root { get; }

    public PbtTempSandbox(string prefix)
    {
        Root = Path.Combine(Path.GetTempPath(), $"wc3-pbt-{prefix}-{Guid.NewGuid():N}");
        Directory.CreateDirectory(Root);
    }

    public string Combine(params string[] parts)
    {
        string path = Root;
        foreach (string p in parts) path = Path.Combine(path, p);
        return path;
    }

    public string CreateSubdir(params string[] parts)
    {
        string dir = Combine(parts);
        Directory.CreateDirectory(dir);
        return dir;
    }

    public void Dispose()
    {
        TryDeleteDirectory(Root);
    }

    public static void TryDeleteDirectory(string dir)
    {
        if (string.IsNullOrEmpty(dir) || !Directory.Exists(dir)) return;
        try
        {
            // 先移除可能存在的目錄連結或檔案連結，避免遞迴誤傷外部目標
            ClearReadOnlyAttributesSafe(dir);
            Directory.Delete(dir, recursive: true);
        }
        catch
        {
            // 某些測試可能剛釋放句柄，重試一次
            try
            {
                Thread.Sleep(15);
                ClearReadOnlyAttributesSafe(dir);
                Directory.Delete(dir, recursive: true);
            }
            catch { }
        }
    }

    private static void ClearReadOnlyAttributesSafe(string dir)
    {
        try
        {
            var info = new DirectoryInfo(dir);
            if ((info.Attributes & FileAttributes.ReparsePoint) != 0)
            {
                info.Attributes &= ~FileAttributes.ReadOnly;
                return;
            }
            foreach (var entry in info.EnumerateFileSystemInfos("*", SearchOption.TopDirectoryOnly))
            {
                try
                {
                    if ((entry.Attributes & FileAttributes.ReparsePoint) != 0)
                    {
                        entry.Attributes &= ~FileAttributes.ReadOnly;
                        if (entry is DirectoryInfo subLink) subLink.Delete(false);
                        else entry.Delete();
                        continue;
                    }
                    if ((entry.Attributes & FileAttributes.ReadOnly) != 0)
                        entry.Attributes &= ~FileAttributes.ReadOnly;
                    if (entry is DirectoryInfo subDir)
                        ClearReadOnlyAttributesSafe(subDir.FullName);
                }
                catch { }
            }
            if ((info.Attributes & FileAttributes.ReadOnly) != 0)
                info.Attributes &= ~FileAttributes.ReadOnly;
        }
        catch { }
    }
}

/// <summary>
/// 跨語言（C# ↔ C++）JSONL 測試向量匯出與對拍輔助工具。
/// 每行輸出標準 JSON 物件：{"kind":"...","id":"...","seed":"0x...","input":...,"expected":...}
/// </summary>
internal static class PbtCrossBoundaryJsonl
{
    public static readonly JsonSerializerOptions LineOptions = new()
    {
        WriteIndented = false,
        Encoder = System.Text.Encodings.Web.JavaScriptEncoder.UnsafeRelaxedJsonEscaping
    };

    public static void WriteRecords(string path, IEnumerable<object> records)
    {
        string full = Path.GetFullPath(path);
        string? dir = Path.GetDirectoryName(full);
        if (!string.IsNullOrEmpty(dir)) Directory.CreateDirectory(dir);
        using var sw = new StreamWriter(full, append: false, new UTF8Encoding(encoderShouldEmitUTF8Identifier: false));
        foreach (object rec in records)
            sw.WriteLine(JsonSerializer.Serialize(rec, LineOptions));
    }

    public static List<JsonDocument> ReadRecords(string path)
    {
        var list = new List<JsonDocument>();
        foreach (string line in File.ReadLines(path, Encoding.UTF8))
        {
            if (string.IsNullOrWhiteSpace(line)) continue;
            list.Add(JsonDocument.Parse(line));
        }
        return list;
    }

    /// <summary>向上搜尋專案根目錄（定位 build.ps1），不依賴硬編碼絕對路徑。</summary>
    public static string? FindRepoRoot()
    {
        string?[] starts = [AppContext.BaseDirectory, Environment.CurrentDirectory];
        foreach (string? start in starts)
        {
            if (string.IsNullOrEmpty(start)) continue;
            var dir = new DirectoryInfo(Path.GetFullPath(start));
            for (int depth = 0; depth < 10 && dir != null; depth++, dir = dir.Parent)
            {
                if (File.Exists(Path.Combine(dir.FullName, "build.ps1")) &&
                    Directory.Exists(Path.Combine(dir.FullName, "war3launcherWPF")))
                {
                    return dir.FullName;
                }
            }
        }
        return null;
    }
}

/// <summary>
/// 託管端屬性測試主入口（partial class 分散於 7 個主題檔案，覆蓋 PROP-CS-001..044 與 PROP-XB-001..008）。
/// </summary>
internal static partial class BugPropertyTests
{
    public static void Run(string fixture, Action<bool, string> check, PbtConfig? config = null)
    {
        config ??= PbtConfig.FromEnvironment();
        PbtRunner.RunFrameworkSelfChecks(check, config);
        RunFontAndChat(fixture, check, config);
        RunMpqAndImages(fixture, check, config);
        RunConfigAndHotkeys(fixture, check, config);
        RunMapsAndMods(fixture, check, config);
        RunReplaySaveMedia(fixture, check, config);
        RunInstallerAndPaths(fixture, check, config);
        RunCrossBoundary(fixture, check, config);
    }

    public static void RunFromArgs(string[] args, string fixture, Action<bool, string> check)
    {
        var config = PbtConfig.FromEnvironment(args);
        if (!string.IsNullOrWhiteSpace(config.ExportXbPath))
        {
            ExportCrossBoundaryJsonl(config.ExportXbPath!, config);
            check(File.Exists(config.ExportXbPath!), $"PBT --export-xb wrote JSONL vectors to {Path.GetFileName(config.ExportXbPath)}");
            return;
        }
        if (!string.IsNullOrWhiteSpace(config.VerifyXbPath))
        {
            VerifyCrossBoundaryJsonl(config.VerifyXbPath!, check);
            return;
        }
        Run(fixture, check, config);
    }
}
