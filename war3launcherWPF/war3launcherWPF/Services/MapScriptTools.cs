using System.Buffers;
using System.Buffers.Text;
using System.Collections.Concurrent;
using System.Globalization;
using System.IO;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Runtime.Intrinsics;
using System.Text;
using System.Text.RegularExpressions;

namespace war3launcherWPF.Services;

public sealed record MapTextDocument(string Text, Encoding Encoding, bool HasPreamble)
{
    private byte[]? PreservedPreamble { get; init; }
    public string EncodingDescription => Encoding.CodePage == 28591 ? "原始位元組（保留原始編碼可無損保存）" : Encoding.WebName;

    public byte[] Encode(string text)
    {
        if (!HasPreamble) return Encoding.GetBytes(text);
        byte[] preamble = PreservedPreamble ?? Encoding.GetPreamble();
        if (preamble.Length == 0) return Encoding.GetBytes(text);
        byte[] result = new byte[preamble.Length + Encoding.GetByteCount(text)];
        Buffer.BlockCopy(preamble, 0, result, 0, preamble.Length);
        Encoding.GetBytes(text, 0, text.Length, result, preamble.Length);
        return result;
    }

    public static MapTextDocument Decode(byte[] bytes)
    {
        Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);
        static Encoding StrictPage(int cp) => Encoding.GetEncoding(cp, EncoderFallback.ExceptionFallback, DecoderFallback.ExceptionFallback);
        ReadOnlySpan<byte> span = bytes;
        var (encoding, skip) = span.StartsWith(new byte[] { 0xEF, 0xBB, 0xBF }) ? ((Encoding)new UTF8Encoding(true, true), 3)
            : span.StartsWith(new byte[] { 0xFF, 0xFE }) ? (new UnicodeEncoding(false, true, true), 2)
            : span.StartsWith(new byte[] { 0xFE, 0xFF }) ? (new UnicodeEncoding(true, true, true), 2)
            : (null!, 0);
        if (encoding == null)
        {
            encoding = new UTF8Encoding(false, true);
            try { return FromDecoded(encoding.GetString(bytes), encoding, false); }
            catch (DecoderFallbackException) { }
            encoding = StrictPage(CultureInfo.CurrentCulture.TextInfo.ANSICodePage);
            try
            {
                string legacyText = encoding.GetString(bytes);
                if (encoding.GetBytes(legacyText).AsSpan().SequenceEqual(bytes)) return FromDecoded(legacyText, encoding, false);
            }
            catch (Exception ex) when (ex is DecoderFallbackException or EncoderFallbackException) { }
            // Protected scripts may contain mixed non-NUL bytes; preserve losslessly via strict Latin-1.
            encoding = StrictPage(28591);
        }
        try { return FromDecoded(encoding.GetString(bytes, skip, bytes.Length - skip), encoding, skip > 0); }
        catch (DecoderFallbackException) when (skip == 3 && encoding.CodePage == 65001)
        {
            var raw = StrictPage(28591);
            return FromDecoded(raw.GetString(bytes, skip, bytes.Length - skip), raw, true) with { PreservedPreamble = bytes[..skip] };
        }
    }

    private static MapTextDocument FromDecoded(string text, Encoding encoding, bool hasPreamble) =>
        text.Contains('\0') ? throw new InvalidDataException("這是二進位檔案，請用匯出與替換功能處理。") : new(text, encoding, hasPreamble);
}

public static class MapScriptTools
{
    public static string Mask(string source)
    {
        var chars = new char[source.Length];
        MaskInto(source, chars);
        return new(chars);
    }

    internal static void MaskInto(string source, char[] chars)
    {
        bool quoted = false, comment = false, raw = false;
        int len = source.Length;
        for (int i = 0; i < len; i++)
        {
            char ch = source[i];
            if (comment) { if (ch is '\r' or '\n') { comment = false; chars[i] = ch; } else chars[i] = ' '; continue; }
            if (quoted || raw)
            {
                chars[i] = ch is '\r' or '\n' ? ch : ' ';
                if (ch == '\\' && i + 1 < len) { char next = source[++i]; chars[i] = next is '\r' or '\n' ? next : ' '; continue; }
                if (quoted && ch == '"') quoted = false;
                if (raw && ch == '\'') raw = false;
                continue;
            }
            if (ch == '/' && i + 1 < len && source[i + 1] == '/') { chars[i] = ' '; chars[++i] = ' '; comment = true; }
            else if (ch == '"') { chars[i] = ' '; quoted = true; }
            else if (ch == '\'') { chars[i] = ' '; raw = true; }
            else chars[i] = ch;
        }
        if (quoted || raw) throw new InvalidDataException("腳本包含未結束的字串或原始碼字元。");
    }

    private static Match Find(string pattern, string source) =>
        Regex.Match(source, pattern, RegexOptions.Multiline | RegexOptions.CultureInvariant, TimeSpan.FromSeconds(2));

    public static string Inject(string original, string globals, string functions, string main)
    {
        string newline = original.Contains("\r\n", StringComparison.Ordinal) ? "\r\n" : original.Contains('\r') && !original.Contains('\n') ? "\r" : "\n";
        string masked = Mask(original);
        if (newline == "\r") masked = masked.Replace('\r', '\n');
        var mainMatch = Find(@"^[ \t]*function[ \t]+main[ \t]+takes[ \t]+nothing[ \t]+returns[ \t]+nothing[^\r\n]*(?:\r?\n|$)", masked);
        if (!mainMatch.Success || Find(@"^[ \t]*function[ \t]+main\b", masked[(mainMatch.Index + mainMatch.Length)..]).Success)
            throw new InvalidDataException("找不到唯一的 function main takes nothing returns nothing。請使用文字編輯手動注入。");
        var functionEnd = Find(@"^[ \t]*endfunction\b", masked[(mainMatch.Index + mainMatch.Length)..]);
        if (!functionEnd.Success) throw new InvalidDataException("main 函式沒有 endfunction，無法注入。");

        int insertion = mainMatch.Index + mainMatch.Length, mainLimit = insertion + functionEnd.Index;
        while (insertion < mainLimit)
        {
            int relEnd = masked.AsSpan(insertion, mainLimit - insertion).IndexOfAny('\r', '\n');
            int end = relEnd < 0 ? mainLimit - 1 : insertion + relEnd;
            if (end + 1 < mainLimit && masked[end] == '\r' && masked[end + 1] == '\n') end++;
            string line = masked[insertion..(end + 1)].Trim();
            if (line.Length != 0 && !Regex.IsMatch(line, @"^local\s")) break;
            insertion = end + 1;
        }

        var edits = new List<(int Position, string Text)>();
        if (!string.IsNullOrWhiteSpace(main)) edits.Add((insertion, main.Trim() + newline));
        if (!string.IsNullOrWhiteSpace(functions))
        {
            var declarations = new HashSet<string>(StringComparer.Ordinal);
            foreach (Match fn in Regex.Matches(Mask(functions), @"\bfunction\s+(\w+)\s+takes\b", RegexOptions.CultureInvariant, TimeSpan.FromSeconds(2)))
            {
                if (!declarations.Add(fn.Groups[1].Value)) throw new InvalidDataException("注入模板內函式重名：" + fn.Groups[1].Value);
                if (Regex.IsMatch(masked, @"\b(?:function|native)\s+" + Regex.Escape(fn.Groups[1].Value) + @"\b"))
                    throw new InvalidDataException("注入函式與原腳本重名：" + fn.Groups[1].Value);
            }
            edits.Add((mainMatch.Index, functions.Trim() + newline + newline));
        }
        if (!string.IsNullOrWhiteSpace(globals))
        {
            var begin = Find(@"^[ \t]*globals\b", masked);
            var end = Find(@"^[ \t]*endglobals\b", masked);
            if (begin.Success != end.Success || (begin.Success && begin.Index >= end.Index)) throw new InvalidDataException("globals 區塊不完整。");
            string snippet = globals.Trim();
            if (Regex.IsMatch(Mask(snippet), @"\b(?:globals|endglobals)\b")) throw new InvalidDataException("全域變數區只需輸入宣告，不包含 globals/endglobals。");
            const string declaration = @"^[ \t]*(?:constant[ \t]+)?\w+[ \t]+(?:array[ \t]+)?([A-Za-z_]\w*)\b";
            var names = new HashSet<string>(StringComparer.Ordinal);
            if (begin.Success)
                foreach (Match v in Regex.Matches(masked[(begin.Index + begin.Length)..end.Index], declaration, RegexOptions.Multiline)) names.Add(v.Groups[1].Value);
            foreach (Match v in Regex.Matches(Mask(snippet), declaration, RegexOptions.Multiline))
                if (!names.Add(v.Groups[1].Value)) throw new InvalidDataException("注入全域變數重名：" + v.Groups[1].Value);
            var firstFunction = Find(@"^[ \t]*function\b", masked);
            edits.Add(begin.Success ? (end.Index, snippet + newline)
                : (firstFunction.Success ? firstFunction.Index : mainMatch.Index, $"globals{newline}{snippet}{newline}endglobals{newline}"));
        }

        string result = original;
        foreach (var edit in edits.OrderByDescending(e => e.Position)) result = result.Insert(edit.Position, edit.Text);
        return result;
    }

    // Warcraft's SStrHash2 uses Jenkins lookup2 mixing on ASCII-normalized UTF-8 bytes.
    public static int StringHash(string value)
    {
        ReadOnlySpan<char> chars = value.AsSpan();
        int nul = chars.IndexOf('\0');
        if (nul >= 0) chars = chars[..nul];
        int maxBytes = Encoding.UTF8.GetMaxByteCount(chars.Length);
        byte[]? rented = null;
        Span<byte> buf = maxBytes <= 256 ? stackalloc byte[256] : (rented = ArrayPool<byte>.Shared.Rent(maxBytes));
        try { return StringHashBytes(buf[..Encoding.UTF8.GetBytes(chars, buf)]); }
        finally { if (rented != null) ArrayPool<byte>.Shared.Return(rented); }
    }

    [MethodImpl(MethodImplOptions.AggressiveInlining)]
    private static byte NormalizeHashByte(byte x) => x == 47 ? (byte)92 : (uint)(x - 97) <= (122 - 97) ? (byte)(x - 32) : x;

    [MethodImpl(MethodImplOptions.AggressiveInlining)]
    private static int StringHashBytes(ReadOnlySpan<byte> raw)
    {
        int len = raw.Length;
        unchecked
        {
            uint a = 0x9E3779B9u, b = 0x9E3779B9u, c = 0u;
            int i = 0;
            while (len - i >= 12)
            {
                a += NormalizeHashByte(raw[i]) | ((uint)NormalizeHashByte(raw[i + 1]) << 8) | ((uint)NormalizeHashByte(raw[i + 2]) << 16) | ((uint)NormalizeHashByte(raw[i + 3]) << 24);
                b += NormalizeHashByte(raw[i + 4]) | ((uint)NormalizeHashByte(raw[i + 5]) << 8) | ((uint)NormalizeHashByte(raw[i + 6]) << 16) | ((uint)NormalizeHashByte(raw[i + 7]) << 24);
                c += NormalizeHashByte(raw[i + 8]) | ((uint)NormalizeHashByte(raw[i + 9]) << 8) | ((uint)NormalizeHashByte(raw[i + 10]) << 16) | ((uint)NormalizeHashByte(raw[i + 11]) << 24);
                Mix(ref a, ref b, ref c);
                i += 12;
            }
            c += (uint)len;
            int rem = len - i;
            if (rem >= 11) c += (uint)NormalizeHashByte(raw[i + 10]) << 24;
            if (rem >= 10) c += (uint)NormalizeHashByte(raw[i + 9]) << 16;
            if (rem >= 9) c += (uint)NormalizeHashByte(raw[i + 8]) << 8;
            if (rem >= 8) b += (uint)NormalizeHashByte(raw[i + 7]) << 24;
            if (rem >= 7) b += (uint)NormalizeHashByte(raw[i + 6]) << 16;
            if (rem >= 6) b += (uint)NormalizeHashByte(raw[i + 5]) << 8;
            if (rem >= 5) b += NormalizeHashByte(raw[i + 4]);
            if (rem >= 4) a += (uint)NormalizeHashByte(raw[i + 3]) << 24;
            if (rem >= 3) a += (uint)NormalizeHashByte(raw[i + 2]) << 16;
            if (rem >= 2) a += (uint)NormalizeHashByte(raw[i + 1]) << 8;
            if (rem >= 1) a += NormalizeHashByte(raw[i]);
            Mix(ref a, ref b, ref c);
            return (int)c;
        }
    }

    [MethodImpl(MethodImplOptions.AggressiveInlining)]
    private static int StringHashPreNormalizedShort(ReadOnlySpan<byte> norm)
    {
        int len = norm.Length;
        unchecked
        {
            uint a = 0x9E3779B9u, b = 0x9E3779B9u, c = (uint)len;
            if (len >= 8) b += (uint)norm[7] << 24;
            if (len >= 7) b += (uint)norm[6] << 16;
            if (len >= 6) b += (uint)norm[5] << 8;
            if (len >= 5) b += norm[4];
            if (len >= 4) a += (uint)norm[3] << 24;
            if (len >= 3) a += (uint)norm[2] << 16;
            if (len >= 2) a += (uint)norm[1] << 8;
            if (len >= 1) a += norm[0];
            Mix(ref a, ref b, ref c);
            return (int)c;
        }
    }

    [MethodImpl(MethodImplOptions.AggressiveInlining)]
    private static void Mix(ref uint a, ref uint b, ref uint c)
    {
        unchecked
        {
            a -= b; a -= c; a ^= c >> 13; b -= c; b -= a; b ^= a << 8; c -= a; c -= b; c ^= b >> 13;
            a -= b; a -= c; a ^= c >> 12; b -= c; b -= a; b ^= a << 16; c -= a; c -= b; c ^= b >> 5;
            a -= b; a -= c; a ^= c >> 3; b -= c; b -= a; b ^= a << 10; c -= a; c -= b; c ^= b >> 15;
        }
    }

    [MethodImpl(MethodImplOptions.AggressiveInlining)]
    private static int FinishIterations(int hash, int iterations, Span<byte> numBuf)
    {
        for (int it = 1; it < iterations; it++)
        {
            Utf8Formatter.TryFormat(hash, numBuf, out int written);
            hash = StringHashBytes(numBuf[..written]);
        }
        return hash;
    }

    public static int IteratedHash(string value, int iterations, bool hexInput = false)
    {
        if (iterations is < 1 or > 100_000) throw new ArgumentOutOfRangeException(nameof(iterations), "雜湊次數須介於 1 與 100000。");
        if (hexInput) value = ParseHash(value).ToString(CultureInfo.InvariantCulture);
        int hash = StringHash(value);
        if (iterations == 1) return hash;
        Span<byte> numBuf = stackalloc byte[16];
        return FinishIterations(hash, iterations, numBuf);
    }

    public static int ParseHash(string value) => value.Trim().StartsWith("0x", StringComparison.OrdinalIgnoreCase)
        ? unchecked((int)uint.Parse(value.Trim()[2..], NumberStyles.HexNumber, CultureInfo.InvariantCulture))
        : int.Parse(value, CultureInfo.InvariantCulture);

    public static IReadOnlyList<string> GuessHash(int target, IEnumerable<string> dictionary, string alphabet, int maxLength,
        int iterations, CancellationToken cancellation, IProgress<long>? progress = null, long maxAttempts = 10_000_000)
    {
        if (maxLength is < 0 or > 8 || alphabet.Length > 80 || iterations is < 1 or > 1000 || maxAttempts < 1)
            throw new ArgumentOutOfRangeException(nameof(maxLength));
        var results = new HashSet<string>(StringComparer.Ordinal);
        long attempts = 0;
        foreach (string word in dictionary)
        {
            cancellation.ThrowIfCancellationRequested();
            if (++attempts > maxAttempts) { attempts = maxAttempts; break; }
            if (IteratedHash(word, iterations) == target) results.Add(word);
            if (attempts % 4096 == 0) progress?.Report(attempts);
            if (results.Count >= 100) break;
        }

        char[] charset = alphabet.Distinct().ToArray();
        bool allSimpleAscii = charset.Length > 0 && charset.All(ch => ch > 0 && ch < 128);

        if (allSimpleAscii && attempts < maxAttempts && results.Count < 100)
        {
            byte[] alphaNorm = new byte[charset.Length];
            for (int i = 0; i < charset.Length; i++) alphaNorm[i] = NormalizeHashByte((byte)charset[i]);

            for (int length = 1; length <= maxLength && attempts < maxAttempts && results.Count < 100; length++)
            {
                long space = PowCapped(charset.Length, length, maxAttempts - attempts);
                if (space <= 0) break;
                if (space >= 16384 && length >= 2)
                {
                    SearchLengthParallelAscii(target, charset, alphaNorm, length, iterations, space, results, cancellation);
                    attempts += space;
                    progress?.Report(attempts);
                }
                else SearchLengthSequentialAscii(target, charset, alphaNorm, length, iterations, space, ref attempts, results, cancellation, progress);
            }
        }
        else
        {
            void Enumerate(char[] word, int position)
            {
                if (attempts >= maxAttempts || results.Count >= 100) return;
                if (position == word.Length)
                {
                    cancellation.ThrowIfCancellationRequested();
                    if (++attempts > maxAttempts) return;
                    string text = new(word);
                    if (IteratedHash(text, iterations) == target) results.Add(text);
                    if (attempts % 4096 == 0) progress?.Report(attempts);
                    return;
                }
                foreach (char letter in charset)
                {
                    if (attempts >= maxAttempts || results.Count >= 100) break;
                    word[position] = letter;
                    Enumerate(word, position + 1);
                }
            }
            for (int length = 1; length <= maxLength && charset.Length > 0 && attempts < maxAttempts && results.Count < 100; length++)
                Enumerate(new char[length], 0);
        }

        progress?.Report(attempts);
        return results.OrderBy(s => s, StringComparer.Ordinal).ToArray();
    }

    private static long PowCapped(int radix, int exp, long cap)
    {
        long p = 1;
        for (int i = 0; i < exp; i++) { if (p > cap / radix) return cap; p *= radix; }
        return Math.Min(p, cap);
    }

    private static string FormatWord(char[] charset, ReadOnlySpan<int> digits, int length)
    {
        char[] chars = new char[length];
        for (int i = 0; i < length; i++) chars[i] = charset[digits[i]];
        return new(chars);
    }

    private static string FormatPrefixedWord(char[] charset, ReadOnlySpan<int> prefDigits, int prefLen, int hi, int lo)
    {
        char[] chars = new char[prefLen + 2];
        for (int pos = 0; pos < prefLen; pos++) chars[pos] = charset[prefDigits[pos]];
        (chars[prefLen], chars[prefLen + 1]) = (charset[hi], charset[lo]);
        return new(chars);
    }

    private static void DecodeDigits(long value, int radix, Span<int> digits, int count)
    {
        for (int pos = count - 1; pos >= 0; pos--) { digits[pos] = (int)(value % radix); value /= radix; }
    }

    private static void SearchLengthSequentialAscii(int target, char[] charset, byte[] alphaNorm, int length,
        int iterations, long count, ref long attempts, HashSet<string> results, CancellationToken ct, IProgress<long>? progress)
    {
        int n = charset.Length;
        Span<int> digits = stackalloc int[8];
        Span<byte> normBuf = stackalloc byte[8], numBuf = stackalloc byte[16];
        for (int i = 0; i < length; i++) normBuf[i] = alphaNorm[0];

        for (long idx = 0; idx < count && results.Count < 100; idx++)
        {
            ct.ThrowIfCancellationRequested();
            attempts++;
            int h = FinishIterations(StringHashPreNormalizedShort(normBuf[..length]), iterations, numBuf);
            if (h == target) results.Add(FormatWord(charset, digits, length));
            if ((attempts & 4095) == 0) progress?.Report(attempts);
            for (int pos = length - 1; pos >= 0; pos--)
            {
                int d = ++digits[pos];
                if (d < n) { normBuf[pos] = alphaNorm[d]; break; }
                digits[pos] = 0;
                normBuf[pos] = alphaNorm[0];
            }
        }
    }

    private static void SearchLengthParallelAscii(int target, char[] charset, byte[] alphaNorm, int length,
        int iterations, long count, HashSet<string> results, CancellationToken ct)
    {
        int n = charset.Length, innerSize = n * n, resultBudget = 100 - results.Count, foundCount = 0;
        long fullPrefixes = count / innerSize, tailCount = count - fullPrefixes * innerSize;
        var found = new ConcurrentBag<(long Index, string Text)>();

        if (fullPrefixes > 0)
        {
            var opts = new ParallelOptions { MaxDegreeOfParallelism = Environment.ProcessorCount, CancellationToken = ct };
            if (iterations == 1 && Vector256.IsHardwareAccelerated)
            {
                int padded = (innerSize + 7) & ~7, shiftHi = ((length - 2) & 3) * 8, shiftLo = ((length - 1) & 3) * 8;
                bool bothInA = length <= 4, splitAB = length == 5;
                uint[] pairA = new uint[padded], pairB = new uint[padded];
                for (int p = 0; p < innerSize; p++)
                {
                    uint bHi = alphaNorm[p / n], bLo = alphaNorm[p % n];
                    if (bothInA) pairA[p] = (bHi << shiftHi) | (bLo << shiftLo);
                    else if (splitAB) { pairA[p] = bHi << 24; pairB[p] = bLo; }
                    else pairB[p] = (bHi << shiftHi) | (bLo << shiftLo);
                }
                for (int p = innerSize; p < padded; p++) { pairA[p] = pairA[0]; pairB[p] = pairB[0]; }

                uint targetU = unchecked((uint)target);
                var vTarget = Vector256.Create(targetU);
                var vLen = Vector256.Create((uint)length);
                long chunk = Math.Max(64L, fullPrefixes / (Environment.ProcessorCount * 4L));
                int mode = bothInA ? 0 : (splitAB ? 1 : 2);
                Parallel.ForEach(Partitioner.Create(0L, fullPrefixes, chunk), opts, (range, loopState) =>
                {
                    Span<int> prefDigits = stackalloc int[6];
                    int prefLen = length - 2;
                    ref uint pARef = ref MemoryMarshal.GetArrayDataReference(pairA);
                    ref uint pBRef = ref MemoryMarshal.GetArrayDataReference(pairB);
                    for (long pref = range.Item1; pref < range.Item2; pref++)
                    {
                        if ((pref & 63) == 0 && Volatile.Read(ref foundCount) >= resultBudget) { loopState.Stop(); return; }
                        DecodeDigits(pref, n, prefDigits, prefLen);

                        uint aBase = 0x9E3779B9u, bBase = 0x9E3779B9u;
                        for (int pos = 0; pos < prefLen; pos++)
                        {
                            uint bv = alphaNorm[prefDigits[pos]];
                            if (pos < 4) aBase += bv << (pos * 8);
                            else bBase += bv << ((pos - 4) * 8);
                        }
                        var vA0 = Vector256.Create(aBase);
                        var vB0 = Vector256.Create(bBase);

                        for (int p = 0; p < padded; p += 8)
                        {
                            Vector256<uint> a = mode == 2 ? vA0 : Vector256.Add(vA0, Vector256.LoadUnsafe(ref pARef, (nuint)p));
                            Vector256<uint> b = mode == 0 ? vB0 : Vector256.Add(vB0, Vector256.LoadUnsafe(ref pBRef, (nuint)p));
                            var c = vLen;
                            // 8-wide AVX2 Jenkins lookup2 Mix
                            a = Vector256.Xor(Vector256.Subtract(Vector256.Subtract(a, b), c), Vector256.ShiftRightLogical(c, 13));
                            b = Vector256.Xor(Vector256.Subtract(Vector256.Subtract(b, c), a), Vector256.ShiftLeft(a, 8));
                            c = Vector256.Xor(Vector256.Subtract(Vector256.Subtract(c, a), b), Vector256.ShiftRightLogical(b, 13));
                            a = Vector256.Xor(Vector256.Subtract(Vector256.Subtract(a, b), c), Vector256.ShiftRightLogical(c, 12));
                            b = Vector256.Xor(Vector256.Subtract(Vector256.Subtract(b, c), a), Vector256.ShiftLeft(a, 16));
                            c = Vector256.Xor(Vector256.Subtract(Vector256.Subtract(c, a), b), Vector256.ShiftRightLogical(b, 5));
                            a = Vector256.Xor(Vector256.Subtract(Vector256.Subtract(a, b), c), Vector256.ShiftRightLogical(c, 3));
                            b = Vector256.Xor(Vector256.Subtract(Vector256.Subtract(b, c), a), Vector256.ShiftLeft(a, 10));
                            c = Vector256.Xor(Vector256.Subtract(Vector256.Subtract(c, a), b), Vector256.ShiftRightLogical(b, 15));

                            if (Vector256.EqualsAny(c, vTarget))
                            {
                                for (int lane = 0; lane < 8 && p + lane < innerSize; lane++)
                                    if (Vector256.GetElement(c, lane) == targetU)
                                    {
                                        int idx2 = p + lane;
                                        found.Add((pref * innerSize + idx2, FormatPrefixedWord(charset, prefDigits, prefLen, idx2 / n, idx2 % n)));
                                        Interlocked.Increment(ref foundCount);
                                    }
                            }
                        }
                    }
                });
            }
            else
            {
                Parallel.For(0L, fullPrefixes, opts, (pref, loopState) =>
                {
                    if (Volatile.Read(ref foundCount) >= resultBudget) { loopState.Stop(); return; }
                    Span<int> prefDigits = stackalloc int[6];
                    Span<byte> buf = stackalloc byte[8], numBuf = stackalloc byte[16];
                    int prefLen = length - 2;
                    DecodeDigits(pref, n, prefDigits, prefLen);
                    for (int pos = 0; pos < prefLen; pos++) buf[pos] = alphaNorm[prefDigits[pos]];

                    for (int iHi = 0; iHi < n; iHi++)
                    {
                        buf[length - 2] = alphaNorm[iHi];
                        for (int iLo = 0; iLo < n; iLo++)
                        {
                            buf[length - 1] = alphaNorm[iLo];
                            if (FinishIterations(StringHashPreNormalizedShort(buf[..length]), iterations, numBuf) == target)
                            {
                                found.Add((pref * innerSize + iHi * n + iLo, FormatPrefixedWord(charset, prefDigits, prefLen, iHi, iLo)));
                                if (Interlocked.Increment(ref foundCount) >= resultBudget) return;
                            }
                        }
                    }
                });
            }
        }

        foreach (var item in found.OrderBy(x => x.Index))
        {
            if (results.Count >= 100) break;
            results.Add(item.Text);
        }

        if (tailCount > 0 && results.Count < 100)
        {
            long baseIdx = fullPrefixes * innerSize;
            Span<int> digits = stackalloc int[8];
            Span<byte> buf = stackalloc byte[8], numBuf = stackalloc byte[16];
            for (long t = 0; t < tailCount && results.Count < 100; t++)
            {
                ct.ThrowIfCancellationRequested();
                DecodeDigits(baseIdx + t, n, digits, length);
                for (int pos = 0; pos < length; pos++) buf[pos] = alphaNorm[digits[pos]];
                if (FinishIterations(StringHashPreNormalizedShort(buf[..length]), iterations, numBuf) == target)
                    results.Add(FormatWord(charset, digits, length));
            }
        }
    }
}
