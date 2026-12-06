using static war3launcherWPF.Utils.Win32Native;

namespace war3launcherWPF.Services;

internal static class NativeGameWindowControls
{
    internal const uint Protocol = 0x31574353;
    internal const string OwnerProperty = "SodaFat.WindowControls.Owner";
    internal const string InputGenProperty = "SodaFat.WindowControls.InputGen";

    internal static bool HasOwnerProperty(nint window) =>
        window != 0 && GetPropW(window, OwnerProperty) == (nint)Protocol;

    internal static uint ReadInputGeneration(nint window) =>
        window == 0 ? 0u : unchecked((uint)(nuint)GetPropW(window, InputGenProperty)) & 0x7FFFFFFFu;

    internal static bool Owns(nint window)
    {
        if (window == 0) return false;
        if (GetPropW(window, OwnerProperty) == (nint)Protocol) return true;
        GetWindowThreadProcessId(window, out uint pid);
        return pid != 0 && EventExists("Local\\SodaFat.SharedWindowControls_" + pid);
    }

    // Null permits a version fallback. Rejection never starts a competing implementation.
    internal static uint? ReadStatus(nint window) => Read(window, 5, 0);
    internal static uint? ReadInputKey(nint window, uint chord) => Read(window, 8, chord);

    private static uint? Read(nint window, int command, uint argument) =>
        GetPropW(window, OwnerProperty) == (nint)Protocol &&
        TrySendWindowCommand(window, Protocol, command, unchecked((int)argument), 250, out nuint result) &&
        result <= uint.MaxValue
            ? (uint)result
            : null;

    internal static bool? Request(nint window, uint command, bool value = false) =>
        !Owns(window)
            ? null
            : TrySendWindowCommand(window, Protocol, checked((int)command), value ? 1 : 0, 500, out nuint result) && result == Protocol;
}
