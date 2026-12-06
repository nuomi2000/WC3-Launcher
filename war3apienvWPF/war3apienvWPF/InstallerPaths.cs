namespace war3apienvWPF;

public static class InstallerPaths
{
    private static string? s_overrideBaseDirectory;

    public static string BaseDirectory => s_overrideBaseDirectory ?? AppContext.BaseDirectory;

    public static void OverrideBaseDirectory(string? directory) =>
        s_overrideBaseDirectory = string.IsNullOrWhiteSpace(directory)
            ? null
            : PathGuard.Full(directory).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar) + Path.DirectorySeparatorChar;
}
