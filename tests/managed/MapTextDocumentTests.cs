using System.Globalization;
using System.IO;
using System.Text;
using war3launcherWPF.Services;

internal static class MapTextDocumentTests
{
    public static void Run(Action<bool, string> check)
    {
        Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);
        var previous = CultureInfo.CurrentCulture;
        try
        {
            // Invalid UTF-8 followed by the exact Big5-invalid pair from the user's error.
            byte[] protectedString = Encoding.ASCII.GetBytes("call BJDebugMsg(\"")
                .Concat(new byte[] { 0x80, 0xCC, 0x94, 0xC8, 0x25 })
                .Concat(Encoding.ASCII.GetBytes("\")\r\n")).ToArray();
            foreach (string culture in new[] { "zh-TW", "zh-CN", "en-US" })
            {
                CultureInfo.CurrentCulture = CultureInfo.GetCultureInfo(culture);
                try
                {
                    var document = MapTextDocument.Decode(protectedString);
                    check(document.Encode(document.Text).SequenceEqual(protectedString),
                        culture + " previews mixed script bytes and exports every original byte unchanged");
                }
                catch (DecoderFallbackException error)
                {
                    Console.WriteLine(error.Message);
                    check(false, culture + " previews mixed script bytes and exports every original byte unchanged");
                }
            }
            foreach (var sample in new[] { (Culture: "zh-TW", CodePage: 950, Text: "繁體地圖測試"),
                                          (Culture: "zh-CN", CodePage: 936, Text: "简体地图测试") })
            {
                CultureInfo.CurrentCulture = CultureInfo.GetCultureInfo(sample.Culture);
                byte[] bytes = Encoding.GetEncoding(sample.CodePage).GetBytes(sample.Text);
                var document = MapTextDocument.Decode(bytes);
                check(document.Text == sample.Text && document.Encode(document.Text).SequenceEqual(bytes),
                    sample.Culture + " keeps readable local legacy text and its original encoding");
            }
            CultureInfo.CurrentCulture = CultureInfo.GetCultureInfo("zh-TW");
            try
            {
                var mixed = MapTextDocument.Decode(protectedString);
                const string appended = "// new ASCII comment\r\n";
                check(mixed.Encode(mixed.Text + appended).SequenceEqual(protectedString.Concat(Encoding.ASCII.GetBytes(appended))),
                    "editing readable ASCII in mixed script preserves all untouched bytes");
                bool rejectsLossyEdit = false;
                try { mixed.Encode(mixed.Text + "中文"); } catch (EncoderFallbackException) { rejectsLossyEdit = true; }
                check(rejectsLossyEdit, "original byte encoding refuses silent question-mark replacement of new Unicode text");
            }
            catch (DecoderFallbackException)
            {
                check(false, "editing readable ASCII in mixed script preserves all untouched bytes");
                check(false, "original byte encoding refuses silent question-mark replacement of new Unicode text");
            }
            foreach (Encoding encoding in new Encoding[] { new UTF8Encoding(false, true), new UTF8Encoding(true, true),
                        new UnicodeEncoding(false, true, true), new UnicodeEncoding(true, true, true) })
            {
                const string original = "中文腳本 \U0001F30F\r\nfunction main takes nothing returns nothing\r\nendfunction\r\n";
                byte[] bytes = encoding.GetPreamble().Concat(encoding.GetBytes(original)).ToArray();
                var document = MapTextDocument.Decode(bytes);
                check(document.Text == original && document.Encode(document.Text).SequenceEqual(bytes),
                    "Unicode text and exact BOM round trip: " + encoding.WebName + " preamble=" + encoding.GetPreamble().Length);
            }
            bool rejectsBinary = false;
            try { MapTextDocument.Decode(new byte[] { 0x80, 0xCC, 0x94, 0 }); }
            catch (InvalidDataException) { rejectsBinary = true; }
            catch (DecoderFallbackException) { }
            check(rejectsBinary, "mixed-byte fallback still rejects a binary NUL instead of editing a binary file");
        }
        finally { CultureInfo.CurrentCulture = previous; }
    }
}
