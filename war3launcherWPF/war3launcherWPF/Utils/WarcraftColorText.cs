using System.Globalization;
using System.Text;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Media;

namespace war3launcherWPF.Utils;

public static class WarcraftColorText
{
    public static string StripCodes(string? input, bool preserveNewlines = false)
    {
        if (string.IsNullOrEmpty(input)) return string.Empty;
        var sb = new StringBuilder(input.Length);
        for (int i = 0; i < input.Length; i++)
        {
            char ch = input[i];
            if (ch == '|' && i + 1 < input.Length)
            {
                char cmd = char.ToLowerInvariant(input[i + 1]);
                if (cmd == 'c' && i + 9 < input.Length && TryParseHexColor(input.AsSpan(i + 2, 8), out _)) { i += 9; continue; }
                if (cmd == 'r') { i++; continue; }
                if (cmd == 'n') { sb.Append(preserveNewlines ? '\n' : ' '); i++; continue; }
            }
            sb.Append(ch);
        }
        return sb.ToString().Trim();
    }

    public static void PopulateInlines(TextBlock target, string? input, Brush? defaultBrush = null)
    {
        ArgumentNullException.ThrowIfNull(target);
        target.Inlines.Clear();
        if (string.IsNullOrEmpty(input)) return;

        Brush baseBrush = defaultBrush ?? target.Foreground ?? Brushes.White, currentBrush = baseBrush;
        var seg = new StringBuilder();
        void Flush() { if (seg.Length > 0) { target.Inlines.Add(new Run(seg.ToString()) { Foreground = currentBrush }); seg.Clear(); } }

        for (int i = 0; i < input.Length; i++)
        {
            char ch = input[i];
            if (ch == '|' && i + 1 < input.Length)
            {
                char cmd = char.ToLowerInvariant(input[i + 1]);
                if (cmd == 'c' && i + 9 < input.Length && TryParseHexColor(input.AsSpan(i + 2, 8), out Color parsed))
                {
                    Flush();
                    var brush = new SolidColorBrush(Color.FromRgb(parsed.R, parsed.G, parsed.B));
                    brush.Freeze();
                    currentBrush = brush;
                    i += 9;
                    continue;
                }
                if (cmd == 'r') { Flush(); currentBrush = baseBrush; i++; continue; }
                if (cmd == 'n') { Flush(); target.Inlines.Add(new LineBreak()); i++; continue; }
            }
            if (ch is '\r' or '\n')
            {
                if (ch == '\r' && i + 1 < input.Length && input[i + 1] == '\n') i++;
                Flush();
                target.Inlines.Add(new LineBreak());
                continue;
            }
            seg.Append(ch);
        }
        Flush();
    }

    private static bool TryParseHexColor(ReadOnlySpan<char> span, out Color color)
    {
        color = Colors.White;
        if (span.Length != 8 || !uint.TryParse(span, NumberStyles.AllowHexSpecifier, CultureInfo.InvariantCulture, out uint argb))
            return false;
        byte a = (byte)(argb >> 24);
        color = Color.FromArgb(a == 0 ? (byte)255 : a, (byte)(argb >> 16), (byte)(argb >> 8), (byte)argb);
        return true;
    }
}
