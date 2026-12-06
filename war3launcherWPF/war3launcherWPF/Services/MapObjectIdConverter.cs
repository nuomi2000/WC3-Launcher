using System.Buffers.Binary;
using System.Globalization;
using System.Text;

namespace war3launcherWPF.Services;

public sealed record MapIdConversion(uint Value, string RawcodeText, bool HasPrintableId)
{
    public string DecimalText => Value.ToString(CultureInfo.InvariantCulture);
    public string HexText => $"0x{Value:X8}";
    public string SignedText => unchecked((int)Value).ToString(CultureInfo.InvariantCulture);
    public string JassLiteral => HasPrintableId ? "'" + RawcodeText + "'" : $"${Value:X8}";
}

public static class MapObjectIdConverter
{
    public static MapIdConversion FromRawcode(string input)
    {
        ArgumentNullException.ThrowIfNull(input);
        // Keep spaces when the input itself is exactly four characters.
        string id = input.Length == 4 ? input : input.Trim();
        if (id.Length == 6 && id[0] == '\'' && id[^1] == '\'') id = id[1..^1];
        if (id.Length == 16 && id.StartsWith(@"\x", StringComparison.OrdinalIgnoreCase)) {
            Span<byte> bytes = stackalloc byte[4];
            for (int i = 0; i < 4; i++) {
                if (id[i * 4] != '\\' || char.ToLowerInvariant(id[i * 4 + 1]) != 'x' ||
                    !byte.TryParse(id.AsSpan(i * 4 + 2, 2), NumberStyles.AllowHexSpecifier, CultureInfo.InvariantCulture, out bytes[i]))
                    throw new ArgumentException(@"位元組表示須為四組 \xNN，例如 \x00\x00\x00\x01。");
            }
            return FromValue(BinaryPrimitives.ReadUInt32BigEndian(bytes));
        }
        return FromValue(MapObjectIds.RawcodeNumber(id));
    }
    public static MapIdConversion FromDecimal(string input)
    {
        ArgumentNullException.ThrowIfNull(input);
        if (!long.TryParse(input.Trim(), NumberStyles.AllowLeadingSign, CultureInfo.InvariantCulture, out long number) ||
            number < int.MinValue || number > uint.MaxValue)
            throw new ArgumentException("十進位須為 -2147483648 至 4294967295 之間的整數。");
        return FromValue(unchecked((uint)number));
    }
    public static MapIdConversion FromHex(string input)
    {
        ArgumentNullException.ThrowIfNull(input);
        string hex = input.Trim();
        if (hex.StartsWith("0x", StringComparison.OrdinalIgnoreCase)) hex = hex[2..];
        else if (hex.StartsWith('$')) hex = hex[1..];
        if (hex.Length is < 1 or > 8 || !uint.TryParse(hex, NumberStyles.AllowHexSpecifier, CultureInfo.InvariantCulture, out uint number))
            throw new ArgumentException("十六進位須為 1 至 8 位的 0–9、A–F，可加上 0x 或 $ 前綴。");
        return FromValue(number);
    }
    private static MapIdConversion FromValue(uint number)
    {
        Span<byte> bytes = stackalloc byte[4]; BinaryPrimitives.WriteUInt32BigEndian(bytes, number);
        bool printable = true;
        foreach (byte value in bytes) if (value < 32 || value > 126 || value == (byte)'\'' || value == (byte)'\\') { printable = false; break; }
        string text = printable ? Encoding.ASCII.GetString(bytes) :
            string.Concat(bytes.ToArray().Select(value => $"\\x{value:X2}"));
        return new(number, text, printable);
    }
}
