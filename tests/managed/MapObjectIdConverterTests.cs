using System.Globalization;
using war3launcherWPF.Services;

internal static class MapObjectIdConverterTests
{
    public static void Run(Action<bool, string> check)
    {
        foreach (var vector in new[] {
            (Id:"hfoo",Number:1751543663u,Hex:"0x68666F6F"),
            (Id:"Hfoo",Number:1214672751u,Hex:"0x48666F6F"),
            (Id:"I001",Number:1227894833u,Hex:"0x49303031"),
            (Id:"A000",Number:1093677104u,Hex:"0x41303030"),
            (Id:"0000",Number:808464432u,Hex:"0x30303030"),
            (Id:"    ",Number:538976288u,Hex:"0x20202020")
        }) {
            var raw = MapObjectIdConverter.FromRawcode(vector.Id);
            var dec = MapObjectIdConverter.FromDecimal(vector.Number.ToString(CultureInfo.InvariantCulture));
            var hex = MapObjectIdConverter.FromHex(vector.Hex);
            check(raw.Value == vector.Number && raw.HexText == vector.Hex && raw.DecimalText == vector.Number.ToString(CultureInfo.InvariantCulture) &&
                dec.RawcodeText == vector.Id && hex.RawcodeText == vector.Id && raw.JassLiteral == "'" + vector.Id + "'" && raw.HasPrintableId,
                "rawcode / decimal / hex match independent Warcraft vectors: [" + vector.Id + "]");
        }
        check(MapObjectIdConverter.FromRawcode("  'hfoo'  ").Value == 1751543663 &&
            MapObjectIdConverter.FromHex("  $68666f6f  ").RawcodeText == "hfoo" &&
            MapObjectIdConverter.FromHex("68666f6f").RawcodeText == "hfoo", "JASS quotes, hex prefixes, lowercase digits and pasted outside whitespace are supported");
        var negative = MapObjectIdConverter.FromDecimal("-1");
        check(negative.Value == uint.MaxValue && negative.HexText == "0xFFFFFFFF" && negative.SignedText == "-1" &&
            negative.RawcodeText == @"\xFF\xFF\xFF\xFF" && negative.JassLiteral == "$FFFFFFFF" && !negative.HasPrintableId,
            "signed -1 retains all 32 bits and escapes non-ASCII bytes without clipboard control characters");
        var min = MapObjectIdConverter.FromDecimal("-2147483648");
        check(min.Value == 0x80000000u && min.SignedText == "-2147483648" && min.HexText == "0x80000000", "signed Int32 minimum maps to the same unsigned bit pattern");
        var max = MapObjectIdConverter.FromDecimal("4294967295");
        check(max == negative && MapObjectIdConverter.FromHex("FFFFFFFF") == negative, "unsigned maximum, signed negative and hex represent the same ID bits");
        check(MapObjectIdConverter.FromHex("0").RawcodeText == @"\x00\x00\x00\x00" &&
            MapObjectIdConverter.FromRawcode(@"\x00\x00\x00\x01").Value == 1 &&
            MapObjectIdConverter.FromRawcode(@"\X80\x00\x00\x00").Value == 0x80000000u, "zero and escaped byte IDs round-trip without padding raw text or losing byte order");
        check(MapObjectIdConverter.FromHex("27272727").RawcodeText == @"\x27\x27\x27\x27" &&
            MapObjectIdConverter.FromHex("5C5C5C5C").JassLiteral == "$5C5C5C5C", "quote and backslash bytes use an unambiguous numeric JASS representation");
        bool roundtrip = true; var random = new Random(75291);
        for (int i = 0; i < 4096; i++) {
            uint value = (uint)random.NextInt64(0, 1L << 32);
            var first = MapObjectIdConverter.FromHex(value.ToString("X8", CultureInfo.InvariantCulture));
            roundtrip &= MapObjectIdConverter.FromRawcode(first.RawcodeText).Value == value &&
                MapObjectIdConverter.FromDecimal(first.SignedText).Value == value &&
                MapObjectIdConverter.FromDecimal(first.DecimalText).Value == value;
        }
        check(roundtrip, "4096 arbitrary 32-bit values round-trip through signed, unsigned, hex and raw/escaped ID formats");
        static bool Rejects(Func<MapIdConversion> convert) {
            try { convert(); return false; } catch (ArgumentException) { return true; }
        }
        check(new[] { "", "foo", "hfooo", "中文字元", "'foo'", "😀AB", @"\x00\xGG\x00\x00", @"\x00\x00\x00" }
            .All(value => Rejects(() => MapObjectIdConverter.FromRawcode(value))), "raw ID rejects wrong lengths, Unicode truncation and malformed byte escapes");
        check(new[] { "", "4294967296", "-2147483649", "1.5", "1e3", "0x1234", "12 34", "1,000", "99999999999999999999" }
            .All(value => Rejects(() => MapObjectIdConverter.FromDecimal(value))), "decimal rejects overflow and noninteger syntax instead of silently wrapping");
        check(new[] { "", "0x", "100000000", "-1", "0xGG", "1 2", "$$1234", "68666F6Fx" }
            .All(value => Rejects(() => MapObjectIdConverter.FromHex(value))), "hex rejects overflow, signs and invalid or partial digits");
        var previous = CultureInfo.CurrentCulture;
        try {
            CultureInfo.CurrentCulture = CultureInfo.GetCultureInfo("ar-SA");
            check(MapObjectIdConverter.FromDecimal("1751543663").HexText == "0x68666F6F" &&
                MapObjectIdConverter.FromRawcode("hfoo").DecimalText == "1751543663", "conversion remains culture independent on non-Latin regional settings");
        } finally { CultureInfo.CurrentCulture = previous; }
    }
}
