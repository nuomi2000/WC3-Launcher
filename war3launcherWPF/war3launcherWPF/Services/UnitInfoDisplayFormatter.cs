using System.Globalization;

namespace war3launcherWPF.Services;

/// <summary>Preview counterpart of UnitInfoPresentation.h; parity examples are covered by tests.</summary>
public static class UnitInfoDisplayFormatter
{
    public static string Number(double value, int style)
    {
        if (!double.IsFinite(value)) return "—";
        if (Math.Abs(value) < 0.0005) value = 0;
        double magnitude = Math.Abs(value);
        if (style == 1 && magnitude >= 99999999.5) return (value / 100000000).ToString("F2", CultureInfo.InvariantCulture) + "億";
        if (style == 1 && magnitude >= 9999.995) return (value / 10000).ToString("F2", CultureInfo.InvariantCulture) + "萬";
        if (magnitude >= 1e15) return value.ToString("0.000e+00", CultureInfo.InvariantCulture);
        return value.ToString(style == 2 ? "F3" : "F2", CultureInfo.InvariantCulture);
    }
}
