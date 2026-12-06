using System.Buffers.Binary;
using System.ComponentModel;
using System.IO;
using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32.SafeHandles;
using SharedUI;
using war3launcherWPF.Constants;
using static war3launcherWPF.Services.SafeArchiveIo;

namespace war3launcherWPF.Services;

public static class SodaFatRuntime
{
    private const uint LoadLibraryAsDatafile = 0x00000002, LoadLibraryAsImageResource = 0x00000020;
    private const int RtRcdata = 10;
    private const uint MaxSfz1UncompressedBytes = 64u * 1024u * 1024u;
    internal const long MaxResidualConfigBytes = 1024 * 1024;
    private const uint GenericRead = 0x80000000u;
    private const uint FileReadAttributes = 0x00000080u;
    private const uint FileWriteAttributes = 0x00000100u;
    private const uint FileShareAll = 0x00000007u;
    private const uint OpenExisting = 3u;
    private const uint FileFlagOpenReparsePoint = 0x00200000u;
    private const uint FileFlagBackupSemantics = 0x02000000u;
    private const uint FileAttributeReadOnly = 0x00000001u;
    private const uint FileAttributeDirectory = 0x00000010u;
    private const uint FileAttributeNormal = 0x00000080u;
    private const uint FileAttributeReparsePoint = 0x00000400u;
    private const int FileBasicInfoClass = 0;
    private static readonly string EverConfigRel = Path.Combine("bin", "EverConfig.cfg");
    private static readonly string PluginConfigRel = Path.Combine("plugin", "warcraft3", "config.cfg");

    private static readonly uint[][] Crc32Tables = CreateCrc32Tables();
    private static readonly Encoding Utf8NoBom = new UTF8Encoding(false);
    private static readonly object ExtractGate = new();

    private static readonly (ushort ResourceId, string RelativePath)[] EmbeddedResources =
    [
        (5201, @"bin\YDWEConfig.exe"), (5202, @"bin\ydbase.dll"), (5203, @"bin\scriptrunner.dll"),
        (5204, @"plugin\warcraft3\yd_loader.dll"), (5205, @"plugin\warcraft3\yd_jass_api.dll"),
        (5206, @"plugin\warcraft3\yd_lua_engine.dll"), (5207, @"plugin\warcraft3\kkapi.dll"),
        (5208, @"plugin\warcraft3\kkapi_local_plugin.dll")
    ];

    private static readonly HashSet<string> AllowedProtectedBinFiles = new(StringComparer.OrdinalIgnoreCase)
        { "YDWEConfig.exe", "ydbase.dll", "scriptrunner.dll", "EverConfig.cfg" };

    private static readonly HashSet<string> AllowedProtectedPluginFiles = new(StringComparer.OrdinalIgnoreCase)
        { "yd_loader.dll", "yd_jass_api.dll", "yd_lua_engine.dll", "kkapi.dll", "kkapi_local_plugin.dll", "config.cfg" };

    private static readonly HashSet<string> SideloadExtensions = new(StringComparer.OrdinalIgnoreCase)
        { ".dll", ".exe", ".asi", ".mix", ".flt", ".m3d", ".manifest", ".local" };

    [StructLayout(LayoutKind.Sequential)]
    private struct FileBasicInfo
    {
        public long CreationTime;
        public long LastAccessTime;
        public long LastWriteTime;
        public long ChangeTime;
        public uint FileAttributes;
    }

    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    private static extern SafeFileHandle CreateFileW(
        string lpFileName, uint dwDesiredAccess, uint dwShareMode, IntPtr lpSecurityAttributes,
        uint dwCreationDisposition, uint dwFlagsAndAttributes, IntPtr hTemplateFile);
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool GetFileInformationByHandleEx(
        SafeFileHandle hFile, int fileInformationClass, out FileBasicInfo lpFileInformation, uint dwBufferSize);
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool SetFileInformationByHandle(
        SafeFileHandle hFile, int fileInformationClass, ref FileBasicInfo lpFileInformation, uint dwBufferSize);
    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    private static extern IntPtr LoadLibraryExW(string lpLibFileName, IntPtr hFile, uint dwFlags);
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool FreeLibrary(IntPtr hLibModule);
    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    private static extern IntPtr FindResourceW(IntPtr hModule, IntPtr lpName, IntPtr lpType);
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern IntPtr LoadResource(IntPtr hModule, IntPtr hResInfo);
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern IntPtr LockResource(IntPtr hResData);
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern uint SizeofResource(IntPtr hModule, IntPtr hResInfo);

    internal static FileNotFoundException CreateMissingSodaFatException(string gameDir, string targetPath) =>
        new($"找不到核心組件 SodaFat.mix（遊戲目錄：{Path.GetFullPath(gameDir)}）。請勿直接從解壓縮資料夾執行啟動器；請先執行「API環境安裝.exe」將環境安裝至該魔獸目錄，或檢查防毒軟體是否誤隔離了 SodaFat.mix。", targetPath);

    private static uint[][] CreateCrc32Tables()
    {
        uint[][] tables = new uint[8][];
        uint[] t0 = tables[0] = new uint[256];
        for (uint i = 0; i < 256; i++)
        {
            uint c = i;
            for (int k = 0; k < 8; k++) c = (c & 1u) != 0 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t0[i] = c;
        }
        for (int s = 1; s < 8; s++)
        {
            uint[] prev = tables[s - 1], curr = tables[s] = new uint[256];
            for (int i = 0; i < 256; i++) curr[i] = (prev[i] >> 8) ^ t0[prev[i] & 0xFFu];
        }
        return tables;
    }

    public static uint ComputeCrc32(ReadOnlySpan<byte> data)
    {
        uint crc = 0xFFFFFFFFu;
        uint[] t0 = Crc32Tables[0], t1 = Crc32Tables[1], t2 = Crc32Tables[2], t3 = Crc32Tables[3],
               t4 = Crc32Tables[4], t5 = Crc32Tables[5], t6 = Crc32Tables[6], t7 = Crc32Tables[7];
        int i = 0, len = data.Length;
        for (; i + 8 <= len; i += 8)
        {
            uint lo = crc ^ BinaryPrimitives.ReadUInt32LittleEndian(data.Slice(i, 4));
            uint hi = BinaryPrimitives.ReadUInt32LittleEndian(data.Slice(i + 4, 4));
            crc = t7[lo & 0xFFu] ^ t6[(lo >> 8) & 0xFFu] ^ t5[(lo >> 16) & 0xFFu] ^ t4[lo >> 24]
                ^ t3[hi & 0xFFu] ^ t2[(hi >> 8) & 0xFFu] ^ t1[(hi >> 16) & 0xFFu] ^ t0[hi >> 24];
        }
        for (; i < len; i++) crc = t0[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
        return crc ^ 0xFFFFFFFFu;
    }

    public static bool HasSfz1Magic(ReadOnlySpan<byte> payload) =>
        payload.Length >= 4 && payload[0] == 'S' && payload[1] == 'F' && payload[2] == 'Z' && payload[3] == '1';

    public static bool TryParseSfz1Header(ReadOnlySpan<byte> payload, out uint rawSize, out uint rawCrc32)
    {
        rawSize = rawCrc32 = 0;
        if (!HasSfz1Magic(payload) || payload.Length < 12) return false;
        rawSize = BinaryPrimitives.ReadUInt32LittleEndian(payload.Slice(4, 4));
        rawCrc32 = BinaryPrimitives.ReadUInt32LittleEndian(payload.Slice(8, 4));
        return rawSize is > 0 and <= MaxSfz1UncompressedBytes;
    }

    public static byte[] UnpackResourcePayload(byte[] payload)
    {
        if (!HasSfz1Magic(payload)) return payload;
        if (payload.Length < 12) throw new InvalidDataException("SFZ1 壓縮資源標頭不完整。");
        uint rawSize = BinaryPrimitives.ReadUInt32LittleEndian(payload.AsSpan(4, 4));
        uint rawCrc32 = BinaryPrimitives.ReadUInt32LittleEndian(payload.AsSpan(8, 4));
        if (rawSize == 0) throw new InvalidDataException("SFZ1 壓縮資源原始大小不可為 0。");
        if (rawSize > MaxSfz1UncompressedBytes)
            throw new InvalidDataException($"SFZ1 壓縮資源宣告大小 ({rawSize}) 超過安全上限 ({MaxSfz1UncompressedBytes})。");

        byte[] unpacked = new byte[rawSize];
        using (var ms = new MemoryStream(payload, 12, payload.Length - 12, writable: false))
        using (var deflate = new DeflateStream(ms, CompressionMode.Decompress))
        {
            if (deflate.ReadAtLeast(unpacked, unpacked.Length, throwOnEndOfStream: false) < unpacked.Length)
                throw new InvalidDataException("SFZ1 壓縮資源長度不足。");
            if (deflate.ReadByte() != -1) throw new InvalidDataException("SFZ1 壓縮資源長度超出標頭宣告大小。");
        }
        if (ComputeCrc32(unpacked) != rawCrc32) throw new InvalidDataException("SFZ1 壓縮資源 CRC32 校驗失敗。");
        return unpacked;
    }

    private static bool TryVerifyExistingPayload(string targetPath, bool exactBytesOnly, bool isSfz1, uint sfzRawSize, uint sfzRawCrc32, byte[] expectedBytes)
    {
        try
        {
            MapArchiveEditor.RejectExportLinks(targetPath);
            if (!File.Exists(targetPath)) return false;
            var share = exactBytesOnly ? FileShare.Read | FileShare.Delete : FileShare.Read | FileShare.Write | FileShare.Delete;
            using var stream = new FileStream(targetPath, FileMode.Open, FileAccess.Read, share);
            long expectedLen = !exactBytesOnly && isSfz1 ? sfzRawSize : expectedBytes.Length;
            if (stream.Length != expectedLen) return false;
            byte[] actual = new byte[expectedLen];
            if (stream.ReadAtLeast(actual, actual.Length, throwOnEndOfStream: false) < actual.Length) return false;
            return !exactBytesOnly && isSfz1 ? ComputeCrc32(actual) == sfzRawCrc32 : actual.AsSpan().SequenceEqual(expectedBytes);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { return false; }
    }

    private static void ClearReadOnlyOnReparsePoint(string path)
    {
        using var handle = CreateFileW(path, FileReadAttributes | FileWriteAttributes, FileShareAll, IntPtr.Zero,
            OpenExisting, FileFlagOpenReparsePoint | FileFlagBackupSemantics, IntPtr.Zero);
        if (handle.IsInvalid)
            throw new IOException($"無法開啟重剖析點以清除唯讀屬性：{Path.GetFileName(path)}", new Win32Exception(Marshal.GetLastWin32Error()));
        uint size = (uint)Marshal.SizeOf<FileBasicInfo>();
        if (!GetFileInformationByHandleEx(handle, FileBasicInfoClass, out var info, size))
            throw new IOException($"無法讀取重剖析點屬性：{Path.GetFileName(path)}", new Win32Exception(Marshal.GetLastWin32Error()));
        if ((info.FileAttributes & FileAttributeReparsePoint) == 0 || (info.FileAttributes & FileAttributeReadOnly) == 0)
            return;
        info.CreationTime = info.LastAccessTime = info.LastWriteTime = info.ChangeTime = 0;
        uint updatedAttrs = info.FileAttributes & ~(FileAttributeReadOnly | FileAttributeDirectory | FileAttributeReparsePoint);
        info.FileAttributes = updatedAttrs == 0 ? FileAttributeNormal : updatedAttrs;
        if (!SetFileInformationByHandle(handle, FileBasicInfoClass, ref info, size))
            throw new IOException($"無法清除重剖析點唯讀屬性：{Path.GetFileName(path)}", new Win32Exception(Marshal.GetLastWin32Error()));
    }

    internal static byte[]? ReadProtectedSyncConfigBytes(string src)
    {
        MapArchiveEditor.RejectExportLinks(src);
        if (!File.Exists(src)) return null;
        var info = new FileInfo(src);
        if ((info.Attributes & FileAttributes.ReparsePoint) != 0)
            throw new IOException("執行期設定檔來源不可為連結檔案。");
        if (info.Length is < 0 or > MaxResidualConfigBytes)
            throw new InvalidDataException($"執行期設定檔大小超過安全上限 ({MaxResidualConfigBytes} 位元組)：{Path.GetFileName(src)}");

        using var handle = CreateFileW(src, GenericRead, FileShareAll, IntPtr.Zero, OpenExisting, FileFlagOpenReparsePoint, IntPtr.Zero);
        if (handle.IsInvalid)
        {
            int err = Marshal.GetLastWin32Error();
            if (err is 2 or 3) return null;
            throw new IOException($"無法開啟執行期設定檔：{Path.GetFileName(src)}", new Win32Exception(err));
        }
        uint size = (uint)Marshal.SizeOf<FileBasicInfo>();
        if (!GetFileInformationByHandleEx(handle, FileBasicInfoClass, out var basicInfo, size))
            throw new IOException($"無法檢查執行期設定檔屬性：{Path.GetFileName(src)}", new Win32Exception(Marshal.GetLastWin32Error()));
        if ((basicInfo.FileAttributes & (FileAttributeReparsePoint | FileAttributeDirectory)) != 0)
            throw new IOException("執行期設定檔來源不可為符號連結或目錄。");

        using var stream = new FileStream(handle, FileAccess.Read);
        if (stream.Length is < 0 or > MaxResidualConfigBytes)
            throw new InvalidDataException($"執行期設定檔大小超過安全上限 ({MaxResidualConfigBytes} 位元組)：{Path.GetFileName(src)}");

        using var ms = new MemoryStream((int)Math.Min(stream.Length, MaxResidualConfigBytes));
        byte[] buf = new byte[8192];
        long total = 0;
        int read;
        while ((read = stream.Read(buf, 0, buf.Length)) > 0)
        {
            total += read;
            if (total > MaxResidualConfigBytes)
                throw new InvalidDataException($"執行期設定檔大小超過安全上限 ({MaxResidualConfigBytes} 位元組)：{Path.GetFileName(src)}");
            ms.Write(buf, 0, read);
        }
        return ms.ToArray();
    }

    internal static void CleanUnexpectedFilesInProtectedDirectory(string dirPath, HashSet<string> allowedFileNames)
    {
        if (!Directory.Exists(dirPath)) return;
        MapArchiveEditor.RejectExportLinks(dirPath);
        foreach (string entry in Directory.EnumerateFileSystemEntries(dirPath, "*", new EnumerationOptions { RecurseSubdirectories = false, IgnoreInaccessible = false }))
        {
            var attrs = File.GetAttributes(entry);
            bool isDir = (attrs & FileAttributes.Directory) != 0;
            if ((attrs & FileAttributes.ReparsePoint) != 0)
            {
                if ((attrs & FileAttributes.ReadOnly) != 0) ClearReadOnlyOnReparsePoint(entry);
                if (isDir) Directory.Delete(entry, false);
                else File.Delete(entry);
                continue;
            }
            if (isDir || allowedFileNames.Contains(Path.GetFileName(entry)) || !SideloadExtensions.Contains(Path.GetExtension(entry))) continue;
            MapArchiveNative.EnsureProtectedAdminFile(entry);
            if ((attrs & FileAttributes.ReadOnly) != 0) File.SetAttributes(entry, attrs & ~FileAttributes.ReadOnly);
            File.Delete(entry);
        }
    }

    public static string EnsureProtectedElevatedRuntime(string basePath)
    {
        if (string.IsNullOrWhiteSpace(basePath)) throw new ArgumentException("遊戲目錄不可為空。", nameof(basePath));
        string fullBase = NormalizeGameBasePath(basePath), userRuntimeDir = EnsureExtracted(fullBase);
        if (!MapArchiveNative.IsRunningElevated() || !UsesEmbeddedRuntime(fullBase)) return userRuntimeDir;

        string programData = Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData);
        string wc3Root = Path.Combine(programData, "WC3"), sodaRoot = Path.Combine(wc3Root, "SodaFat");
        string protectedDir = GetRuntimeDirectory(fullBase, programData);
        string protectedBin = Path.Combine(protectedDir, "bin"), protectedPluginRoot = Path.Combine(protectedDir, "plugin");
        string protectedPlugin = Path.Combine(protectedPluginRoot, "warcraft3");

        foreach (string dir in (string[])[wc3Root, sodaRoot, Path.Combine(sodaRoot, "Runtime"), protectedDir, protectedBin, protectedPluginRoot, protectedPlugin])
            MapArchiveNative.EnsureProtectedAdminDirectory(dir);

        CleanUnexpectedFilesInProtectedDirectory(protectedBin, AllowedProtectedBinFiles);
        CleanUnexpectedFilesInProtectedDirectory(protectedPlugin, AllowedProtectedPluginFiles);
        EnsureExtractedCore(fullBase, programData, protectedAdminTarget: true);

        lock (IniSettingsFile.Gate)
            foreach (string rel in (string[])[EverConfigRel, PluginConfigRel])
            {
                string src = Path.Combine(userRuntimeDir, rel), dst = Path.Combine(protectedDir, rel);
                if (ReadProtectedSyncConfigBytes(src) is { } configBytes)
                {
                    MapArchiveEditor.RejectExportLinks(dst);
                    IniSettingsFile.Replace(dst, configBytes);
                    MapArchiveNative.EnsureProtectedAdminFile(dst);
                }
            }
        return protectedDir;
    }

    private static bool HasActiveExternalLauncher(string fullBase, bool hasMix) =>
        File.Exists(Path.Combine(fullBase, "war3launch", "bin", "YDWEConfig.exe")) &&
        (!hasMix || (File.Exists(Path.Combine(fullBase, "war3launch", "bin", "ydbase.dll")) &&
                     File.Exists(Path.Combine(fullBase, "war3launch", "plugin", "warcraft3", "yd_loader.dll"))));

    public static bool UsesEmbeddedRuntime(string basePath)
    {
        if (string.IsNullOrWhiteSpace(basePath)) return false;
        string fullBase = Path.GetFullPath(basePath);
        bool hasMix = FindSodaFatMixPath(fullBase) != null;
        return hasMix && !HasActiveExternalLauncher(fullBase, hasMix);
    }

    private static bool TargetMatchesDefaultConfigTemplate(string targetPath, bool isEverConfig) =>
        RuntimePathHash.FileMatchesDefaultConfigTemplate(targetPath, isEverConfig, WarcraftService.DefaultEverConfig, WarcraftService.DefaultPluginConfig);

    private static bool CanCleanupLegacyWar3Launch(string fullBase, out string war3launchDir)
    {
        war3launchDir = Path.Combine(fullBase, "war3launch");
        if (!Directory.Exists(war3launchDir)) return false;
        MapArchiveEditor.RejectExportLinks(war3launchDir, allowCloudAncestors: true);
        return !HasActiveExternalLauncher(fullBase, FindSodaFatMixPath(fullBase) != null) &&
               !File.Exists(Path.Combine(war3launchDir, "YDWE.exe"));
    }

    private static void CleanupResidualGameCacheDirectory(string fullBase, string runtimeDir, HashSet<string> confirmedMigratedConfigs)
    {
        try
        {
            if (!CanCleanupLegacyWar3Launch(fullBase, out string war3launchDir)) return;
            string cacheDir = Path.Combine(war3launchDir, "cache");
            if (Directory.Exists(cacheDir))
            {
                try
                {
                    MapArchiveEditor.RejectExportLinks(cacheDir, allowCloudAncestors: true);
                    bool containsLink = false;
                    var pending = new Stack<string>([cacheDir]);
                    while (!containsLink && pending.TryPop(out string? dir))
                        foreach (var entry in new DirectoryInfo(dir).EnumerateFileSystemInfos())
                        {
                            if ((entry.Attributes & FileAttributes.ReparsePoint) != 0) { containsLink = true; break; }
                            if (entry is DirectoryInfo sub) pending.Push(sub.FullName);
                        }
                    if (!containsLink) Directory.Delete(cacheDir, recursive: true);
                }
                catch { }
            }

            foreach (var (orphanRel, requireMigrated) in new (string, bool)[] { (EverConfigRel, true), (Path.Combine("bin", "YDWEConfig.exe"), false), (PluginConfigRel, true) })
            {
                string orphanFile = Path.Combine(war3launchDir, orphanRel);
                if (!File.Exists(orphanFile)) continue;
                try
                {
                    MapArchiveEditor.RejectExportLinks(orphanFile, allowCloudAncestors: true);
                    var info = new FileInfo(orphanFile);
                    if ((info.Attributes & FileAttributes.ReparsePoint) != 0) continue;
                    if (requireMigrated && info.Length > 0)
                    {
                        string runtimeTarget = Path.Combine(runtimeDir, orphanRel);
                        if (info.Length > MaxResidualConfigBytes || !confirmedMigratedConfigs.Contains(orphanRel) ||
                            !File.Exists(runtimeTarget) || new FileInfo(runtimeTarget).Length <= 0)
                            continue;
                    }
                    if ((info.Attributes & FileAttributes.ReadOnly) != 0) File.SetAttributes(orphanFile, info.Attributes & ~FileAttributes.ReadOnly);
                    File.Delete(orphanFile);
                }
                catch { }
            }

            foreach (string subDir in (string[])[Path.Combine(war3launchDir, "plugin", "warcraft3"), Path.Combine(war3launchDir, "plugin"), Path.Combine(war3launchDir, "bin"), war3launchDir])
                if (Directory.Exists(subDir))
                    try { MapArchiveEditor.RejectExportLinks(subDir, allowCloudAncestors: true); if (Directory.GetFileSystemEntries(subDir).Length == 0) Directory.Delete(subDir, false); } catch { }
        }
        catch { }
    }

    public static string? FindSodaFatMixPath(string basePath)
    {
        if (string.IsNullOrWhiteSpace(basePath)) return null;
        string fullBase = Path.GetFullPath(basePath), active = Path.Combine(fullBase, "SodaFat.mix");
        return File.Exists(active) ? active : File.Exists(active + ".disabled") ? active + ".disabled" : null;
    }

    internal static string StripExtendedDevicePrefix(string path) => RuntimePathHash.StripExtendedDevicePrefix(path);
    internal static string NormalizeGameBasePath(string basePath) => RuntimePathHash.NormalizeGameBasePath(basePath);
    public static string ComputeFolderHash(string basePath) => RuntimePathHash.ComputeFolderHash(basePath);
    public static string GetRuntimeDirectory(string basePath, string? localAppDataOverride = null) => RuntimePathHash.GetRuntimeDirectory(basePath, localAppDataOverride);
    public static string ResolveLaunchRoot(string basePath) => UsesEmbeddedRuntime(basePath) ? EnsureExtracted(basePath) : Path.Combine(Path.GetFullPath(basePath), "war3launch");
    public static string ResolveEverConfigPath(string basePath) => Path.Combine(ResolveLaunchRoot(basePath), EverConfigRel);
    public static string ResolvePluginConfigPath(string basePath) => Path.Combine(ResolveLaunchRoot(basePath), PluginConfigRel);
    public static string ResolveYdweConfigExePath(string basePath) => Path.Combine(ResolveLaunchRoot(basePath), AppConstants.YDWEConfigExe);

    public static void EnsureLaunchConfigsReady(string basePath, bool requirePluginConfig = false)
    {
        string fullBase = Path.GetFullPath(basePath);
        if (UsesEmbeddedRuntime(fullBase)) { EnsureExtracted(fullBase); return; }

        bool hasExternalLauncher = HasActiveExternalLauncher(fullBase, FindSodaFatMixPath(fullBase) != null);
        void EnsureConfig(string cfgPath, string defaultTemplate)
        {
            if (File.Exists(cfgPath)) return;
            if (!hasExternalLauncher) throw CreateMissingSodaFatException(fullBase, Path.Combine(fullBase, "SodaFat.mix"));
            MapArchiveEditor.RejectExportLinks(cfgPath, allowCloudAncestors: true);
            Directory.CreateDirectory(Path.GetDirectoryName(cfgPath)!);
            lock (IniSettingsFile.Gate)
                if (!File.Exists(cfgPath)) IniSettingsFile.Replace(cfgPath, Utf8NoBom.GetBytes(defaultTemplate));
        }

        string launchRoot = Path.Combine(fullBase, "war3launch");
        EnsureConfig(Path.Combine(launchRoot, EverConfigRel), WarcraftService.DefaultEverConfig);
        if (requirePluginConfig) EnsureConfig(Path.Combine(launchRoot, PluginConfigRel), WarcraftService.DefaultPluginConfig);
    }

    private static HashSet<string> MigrateResidualConfigsIfNeeded(string fullBase, string runtimeDir)
    {
        var confirmedSafe = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        try
        {
            if (!CanCleanupLegacyWar3Launch(fullBase, out string war3launchDir)) return confirmedSafe;
            foreach (var (cfgRel, isEver) in new (string, bool)[] { (EverConfigRel, true), (PluginConfigRel, false) })
            {
                string legacyCfg = Path.Combine(war3launchDir, cfgRel), targetCfg = Path.Combine(runtimeDir, cfgRel);
                if (!File.Exists(legacyCfg)) { confirmedSafe.Add(cfgRel); continue; }
                try
                {
                    MapArchiveEditor.RejectExportLinks(legacyCfg, allowCloudAncestors: true);
                    var info = new FileInfo(legacyCfg);
                    if ((info.Attributes & FileAttributes.ReparsePoint) != 0 || info.Length is < 0 or > MaxResidualConfigBytes) continue;
                    if (info.Length == 0) { confirmedSafe.Add(cfgRel); continue; }
                    byte[] bytes = File.ReadAllBytes(legacyCfg);
                    MapArchiveEditor.RejectExportLinks(targetCfg, allowCloudAncestors: true);
                    if (File.Exists(targetCfg) && new FileInfo(targetCfg).Length > 0 && !TargetMatchesDefaultConfigTemplate(targetCfg, isEver))
                    { confirmedSafe.Add(cfgRel); continue; }
                    lock (IniSettingsFile.Gate)
                        if (!File.Exists(targetCfg) || new FileInfo(targetCfg).Length == 0 || TargetMatchesDefaultConfigTemplate(targetCfg, isEver))
                            IniSettingsFile.Replace(targetCfg, bytes);
                    if (File.Exists(targetCfg) && new FileInfo(targetCfg).Length > 0) confirmedSafe.Add(cfgRel);
                }
                catch { }
            }
        }
        catch { }
        return confirmedSafe;
    }

    private static bool HasPeMzHeader(string path)
    {
        try
        {
            using var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            Span<byte> magic = stackalloc byte[2];
            return fs.Length >= 64 && fs.Read(magic) == 2 && magic[0] == 'M' && magic[1] == 'Z';
        }
        catch { return true; }
    }

    private static IntPtr LoadResourceModuleWithRetry(string mixPath, string runtimeDir, bool protectedAdminTarget)
    {
        int lastError = 0;
        for (int attempt = 1; attempt <= 5; attempt++)
        {
            IntPtr hModule = LoadLibraryExW(mixPath, IntPtr.Zero, LoadLibraryAsDatafile | LoadLibraryAsImageResource);
            if (hModule != IntPtr.Zero) return hModule;
            lastError = Marshal.GetLastWin32Error();
            if (lastError is 32 or 33 or 5 or 110 && attempt < 5) { Thread.Sleep(60 * attempt); continue; }
            break;
        }
        if (!protectedAdminTarget && lastError is 193 or 191 or 192 && !HasPeMzHeader(mixPath) &&
            !File.Exists(Path.Combine(runtimeDir, "bin", "YDWEConfig.exe")))
            return IntPtr.Zero;
        throw new IOException(
            $"無法讀取 SodaFat.mix 內嵌執行期資源（Win32 錯誤 {lastError}），已中止以避免沿用舊版快取檔案；請確認檔案未被防毒鎖定後重試。",
            new Win32Exception(lastError));
    }

    public static string EnsureExtracted(string basePath, string? localAppDataOverride = null) =>
        EnsureExtractedCore(basePath, localAppDataOverride, protectedAdminTarget: false);

    private static string EnsureExtractedCore(string basePath, string? localAppDataOverride, bool protectedAdminTarget)
    {
        string fullBase = Path.GetFullPath(basePath), runtimeDir = GetRuntimeDirectory(fullBase, localAppDataOverride);
        string? mixPath = FindSodaFatMixPath(fullBase);

        lock (ExtractGate)
        {
            MapArchiveEditor.RejectExportLinks(runtimeDir);
            EnsureSafeDirectory(Path.Combine(runtimeDir, "bin"));
            EnsureSafeDirectory(Path.Combine(runtimeDir, "plugin", "warcraft3"));

            if (!protectedAdminTarget)
                CleanupResidualGameCacheDirectory(fullBase, runtimeDir, MigrateResidualConfigsIfNeeded(fullBase, runtimeDir));

            if (mixPath != null && File.Exists(mixPath) && LoadResourceModuleWithRetry(mixPath, runtimeDir, protectedAdminTarget) is var hModule && hModule != IntPtr.Zero)
                try { ExtractEmbeddedResources(hModule, runtimeDir, protectedAdminTarget); }
                finally { FreeLibrary(hModule); }

            foreach (var (rel, content) in new (string, string)[] { (EverConfigRel, WarcraftService.DefaultEverConfig), (PluginConfigRel, RuntimePathHash.EmbeddedDefaultPluginConfig) })
            {
                string cfgPath = Path.Combine(runtimeDir, rel);
                if (!File.Exists(cfgPath) || new FileInfo(cfgPath).Length == 0)
                {
                    lock (IniSettingsFile.Gate) IniSettingsFile.Replace(cfgPath, Utf8NoBom.GetBytes(content));
                    if (protectedAdminTarget) MapArchiveNative.EnsureProtectedAdminFile(cfgPath);
                }
            }
        }
        return runtimeDir;
    }

    private static void ExtractEmbeddedResources(IntPtr hModule, string runtimeDir, bool protectedAdminTarget)
    {
        foreach (var (resId, relPath) in EmbeddedResources)
        {
            IntPtr hResInfo = FindResourceW(hModule, (IntPtr)resId, (IntPtr)RtRcdata);
            if (hResInfo == IntPtr.Zero) continue;
            uint size = SizeofResource(hModule, hResInfo);
            IntPtr hResData = LoadResource(hModule, hResInfo);
            IntPtr ptr = hResData != IntPtr.Zero ? LockResource(hResData) : IntPtr.Zero;
            if (ptr == IntPtr.Zero || size == 0) continue;

            byte[] buffer = new byte[size];
            Marshal.Copy(ptr, buffer, 0, (int)size);
            bool isSfz1 = HasSfz1Magic(buffer);
            uint sfzRawSize = 0, sfzRawCrc32 = 0;
            if (isSfz1 && !TryParseSfz1Header(buffer, out sfzRawSize, out sfzRawCrc32))
                throw new InvalidDataException($"內嵌 SFZ1 資源 #{resId} 標頭損毀、長度為 0 或超過安全上限。");

            string targetPath = Path.Combine(runtimeDir, relPath);
            MapArchiveEditor.RejectExportLinks(targetPath);

            byte[]? payloadToWrite = null;
            if (protectedAdminTarget)
            {
                payloadToWrite = isSfz1 ? UnpackResourcePayload(buffer) : buffer;
                if (File.Exists(targetPath))
                {
                    MapArchiveNative.EnsureProtectedAdminFile(targetPath);
                    if (TryVerifyExistingPayload(targetPath, true, false, 0, 0, payloadToWrite)) continue;
                }
            }
            else if (File.Exists(targetPath) && TryVerifyExistingPayload(targetPath, false, isSfz1, sfzRawSize, sfzRawCrc32, buffer))
                continue;

            payloadToWrite ??= isSfz1 ? UnpackResourcePayload(buffer) : buffer;
            string tempPath = targetPath + ".tmp-" + Guid.NewGuid().ToString("N");
            MapArchiveEditor.RejectExportLinks(tempPath);
            try
            {
                Directory.CreateDirectory(Path.GetDirectoryName(targetPath)!);
                MapArchiveEditor.RejectExportLinks(targetPath);
                if (File.Exists(targetPath))
                {
                    var attrs = File.GetAttributes(targetPath);
                    if ((attrs & FileAttributes.ReparsePoint) != 0) throw new IOException("執行期快取目標路徑不可為連結檔案。");
                    if ((attrs & FileAttributes.ReadOnly) != 0) File.SetAttributes(targetPath, attrs & ~FileAttributes.ReadOnly);
                }
                File.WriteAllBytes(tempPath, payloadToWrite);
                if (protectedAdminTarget) MapArchiveNative.EnsureProtectedAdminFile(tempPath);
                MapArchiveEditor.RejectExportLinks(targetPath);
                File.Move(tempPath, targetPath, overwrite: true);
                if (protectedAdminTarget) MapArchiveNative.EnsureProtectedAdminFile(targetPath);
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
            {
                MapArchiveEditor.RejectExportLinks(targetPath);
                if (protectedAdminTarget) MapArchiveNative.EnsureProtectedAdminFile(targetPath);
                if (!TryVerifyExistingPayload(targetPath, protectedAdminTarget, isSfz1, sfzRawSize, sfzRawCrc32, payloadToWrite))
                    throw;
            }
            finally { SafeDelete(tempPath); }
        }
    }
}
