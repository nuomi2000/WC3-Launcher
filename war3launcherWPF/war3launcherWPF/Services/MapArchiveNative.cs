using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.AccessControl;
using System.Security.Cryptography;
using System.Security.Principal;
using Microsoft.Win32.SafeHandles;
using static war3launcherWPF.Services.SafeArchiveIo;
using static war3launcherWPF.Utils.Win32Native;

namespace war3launcherWPF.Services;

internal static class MapArchiveNative
{
    internal static readonly object Gate = new(); // StormLib's file locale is process-global.
    private const string Library = "MapArchiveNative";
    private static readonly Lazy<IntPtr> Module = new(LoadLibrary);
    static MapArchiveNative() => NativeLibrary.SetDllImportResolver(typeof(MapArchiveNative).Assembly,
        (name, _, _) => name == Library ? Module.Value : IntPtr.Zero);

    private static readonly SecurityIdentifier AdminSid = new(WellKnownSidType.BuiltinAdministratorsSid, null);
    private static readonly SecurityIdentifier SystemSid = new(WellKnownSidType.LocalSystemSid, null);
    private static readonly SecurityIdentifier UsersSid = new(WellKnownSidType.BuiltinUsersSid, null);

    [StructLayout(LayoutKind.Sequential)] private struct LUID { public uint LowPart; public int HighPart; }
    [StructLayout(LayoutKind.Sequential)] private struct TOKEN_PRIVILEGES { public uint PrivilegeCount; public LUID Luid; public uint Attributes; }

    [DllImport("advapi32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool OpenProcessToken(IntPtr processHandle, uint desiredAccess, out IntPtr tokenHandle);
    [DllImport("advapi32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool LookupPrivilegeValueW(string? lpSystemName, string lpName, out LUID lpLuid);
    [DllImport("advapi32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool AdjustTokenPrivileges(IntPtr tokenHandle, [MarshalAs(UnmanagedType.Bool)] bool disableAllPrivileges,
        ref TOKEN_PRIVILEGES newState, uint bufferLength, IntPtr previousState, IntPtr returnLength);
    [DllImport("kernel32.dll")]
    private static extern IntPtr GetCurrentProcess();

    internal static bool IsRunningElevated()
    {
        try { using var id = WindowsIdentity.GetCurrent(); return new WindowsPrincipal(id).IsInRole(WindowsBuiltInRole.Administrator); }
        catch { return false; }
    }

    private static void TryEnablePrivilege(string privilegeName)
    {
        if (!OpenProcessToken(GetCurrentProcess(), 0x0028, out IntPtr token)) return;
        try
        {
            if (!LookupPrivilegeValueW(null, privilegeName, out LUID luid)) return;
            var tp = new TOKEN_PRIVILEGES { PrivilegeCount = 1, Luid = luid, Attributes = 2 };
            AdjustTokenPrivileges(token, false, ref tp, 0, IntPtr.Zero, IntPtr.Zero);
        }
        finally { CloseHandle(token); }
    }

    internal static bool IsTrustedAdminOwner(IdentityReference? owner)
    {
        if (owner is SecurityIdentifier sid) return sid.Equals(AdminSid) || sid.Equals(SystemSid);
        try { var translated = owner?.Translate(typeof(SecurityIdentifier)) as SecurityIdentifier; return translated != null && (translated.Equals(AdminSid) || translated.Equals(SystemSid)); }
        catch { return false; }
    }

    private static T BuildProtectedSecurity<T>(InheritanceFlags inherit) where T : FileSystemSecurity, new()
    {
        var sec = new T();
        sec.SetAccessRuleProtection(isProtected: true, preserveInheritance: false);
        sec.AddAccessRule(new FileSystemAccessRule(AdminSid, FileSystemRights.FullControl, inherit, PropagationFlags.None, AccessControlType.Allow));
        sec.AddAccessRule(new FileSystemAccessRule(SystemSid, FileSystemRights.FullControl, inherit, PropagationFlags.None, AccessControlType.Allow));
        sec.AddAccessRule(new FileSystemAccessRule(UsersSid, FileSystemRights.ReadAndExecute, inherit, PropagationFlags.None, AccessControlType.Allow));
        return sec;
    }

    private static void ApplyProtectedAcl<T>(string path, string kindLabel, bool elevated, Func<T> getOwnerSec, Action<T> setSec, InheritanceFlags inherit)
        where T : FileSystemSecurity, new()
    {
        if (elevated)
        {
            bool trustedOwner;
            try { trustedOwner = IsTrustedAdminOwner(getOwnerSec().GetOwner(typeof(SecurityIdentifier))); }
            catch (UnauthorizedAccessException) { trustedOwner = false; }
            if (!trustedOwner)
            {
                TryEnablePrivilege("SeTakeOwnershipPrivilege");
                TryEnablePrivilege("SeRestorePrivilege");
                MapArchiveEditor.RejectExportLinks(path);
                var ownerSec = new T();
                ownerSec.SetOwner(AdminSid);
                setSec(ownerSec);
            }
        }
        MapArchiveEditor.RejectExportLinks(path);
        setSec(BuildProtectedSecurity<T>(inherit));
        MapArchiveEditor.RejectExportLinks(path);
        if (elevated && !IsTrustedAdminOwner(getOwnerSec().GetOwner(typeof(SecurityIdentifier))))
            throw new UnauthorizedAccessException($"受保護{kindLabel}擁有權驗證失敗：{path}");
    }

    internal static void EnsureProtectedAdminDirectory(string path)
    {
        MapArchiveEditor.RejectExportLinks(path);
        if (!Directory.Exists(path)) Directory.CreateDirectory(path);
        MapArchiveEditor.RejectExportLinks(path);
        var info = new DirectoryInfo(path);
        ApplyProtectedAcl(path, "目錄", IsRunningElevated(),
            () => info.GetAccessControl(AccessControlSections.Owner), info.SetAccessControl,
            InheritanceFlags.ContainerInherit | InheritanceFlags.ObjectInherit);
    }

    internal static void EnsureProtectedAdminFile(string filePath)
    {
        MapArchiveEditor.RejectExportLinks(filePath);
        if (!File.Exists(filePath) || !IsRunningElevated()) return;
        var info = new FileInfo(filePath);
        ApplyProtectedAcl(filePath, "檔案", elevated: true,
            () => info.GetAccessControl(AccessControlSections.Owner), info.SetAccessControl, InheritanceFlags.None);
    }

    internal static string GetMapEditorCacheRoot(bool elevated) =>
        Path.Combine(Environment.GetFolderPath(elevated ? Environment.SpecialFolder.CommonApplicationData : Environment.SpecialFolder.LocalApplicationData),
            "SodaFat", "MapEditor");

    private static IntPtr LoadLibrary()
    {
        using var resource = typeof(MapArchiveNative).Assembly.GetManifestResourceStream("MapArchiveNative." + (Environment.Is64BitProcess ? "x64" : "x86"))
            ?? throw new InvalidOperationException("缺少內置的地圖編輯核心，請重新建置啟動器。");
        using var memory = new MemoryStream();
        resource.CopyTo(memory);
        byte[] bytes = memory.ToArray(), expectedHash = SHA256.HashData(bytes);
        string hash = Convert.ToHexString(expectedHash);

        bool elevated = IsRunningElevated();
        string cacheRoot = GetMapEditorCacheRoot(elevated), folder = Path.Combine(cacheRoot, hash);
        if (elevated)
        {
            EnsureProtectedAdminDirectory(Path.GetDirectoryName(cacheRoot)!);
            EnsureProtectedAdminDirectory(cacheRoot);
            EnsureProtectedAdminDirectory(folder);
        }
        else EnsureSafeDirectory(folder);

        string path = Path.Combine(folder, "MapArchiveNative.dll");
        using var mutex = new Mutex(false, (elevated ? @"Local\SodaFat-MapCore-Admin-" : @"Local\SodaFat-MapCore-") + hash);
        bool acquired = false;
        try { acquired = mutex.WaitOne(TimeSpan.FromSeconds(10)); }
        catch (AbandonedMutexException) { acquired = true; }

        try
        {
            if (!acquired)
                path = Path.Combine(folder, $"MapArchiveNative.{Environment.ProcessId}.{Guid.NewGuid():N}.dll");

            MapArchiveEditor.RejectExportLinks(path);
            if (File.Exists(path))
            {
                if (elevated) EnsureProtectedAdminFile(path);
                using var checkStream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read);
                if (SHA256.HashData(checkStream).SequenceEqual(expectedHash))
                    return NativeLibrary.Load(path);
            }

            string temporary = path + "." + Guid.NewGuid().ToString("N");
            MapArchiveEditor.RejectExportLinks(temporary);
            try
            {
                File.WriteAllBytes(temporary, bytes);
                if (elevated) EnsureProtectedAdminFile(temporary);
                MapArchiveEditor.RejectExportLinks(path);
                File.Move(temporary, path, true);
                if (elevated) EnsureProtectedAdminFile(path);
            }
            finally { SafeDelete(temporary); }

            MapArchiveEditor.RejectExportLinks(path);
            if (elevated) EnsureProtectedAdminFile(path);
            using var lockedStream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read);
            if (!SHA256.HashData(lockedStream).SequenceEqual(expectedHash))
                throw new InvalidDataException("地圖編輯核心 DLL 雜湊驗證失敗。");
            return NativeLibrary.Load(path);
        }
        finally { if (acquired) try { mutex.ReleaseMutex(); } catch { } }
    }

    internal static void Check(uint error)
    {
        if (error != 0) throw new IOException($"地圖編輯失敗：{new Win32Exception((int)error).Message}（{error}）");
    }

    internal sealed class ArchiveHandle : SafeHandleZeroOrMinusOneIsInvalid
    {
        public ArchiveHandle() : base(true) { }
        protected override bool ReleaseHandle() => MapArchiveNative.Close(handle) == 0;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate void EntryCallback(IntPtr name, uint size, uint compressed, uint flags, uint block, uint hash, uint locale);
    [DllImport(Library, EntryPoint = "MpqOpen", CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Unicode)]
    internal static extern uint Open(string path, uint flags, out ArchiveHandle archive);
    [DllImport(Library, EntryPoint = "MpqClose", CallingConvention = CallingConvention.Cdecl)]
    private static extern uint Close(IntPtr archive);
    [DllImport(Library, EntryPoint = "MpqFlush", CallingConvention = CallingConvention.Cdecl)]
    internal static extern uint Flush(ArchiveHandle archive);
    [DllImport(Library, EntryPoint = "MpqCreate", CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Unicode)]
    internal static extern uint Create(string path, uint version, uint count, uint sector, out ArchiveHandle archive);
    [DllImport(Library, EntryPoint = "MpqList", CallingConvention = CallingConvention.Cdecl)]
    internal static extern uint List(ArchiveHandle archive, EntryCallback callback);
    [DllImport(Library, EntryPoint = "MpqListFile", CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Unicode)]
    internal static extern uint ListFile(ArchiveHandle archive, string path);
    [DllImport(Library, EntryPoint = "MpqRead", CallingConvention = CallingConvention.Cdecl)]
    internal static extern uint Read(ArchiveHandle archive, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, uint locale, byte[]? buffer, uint capacity, out uint length);
    [DllImport(Library, EntryPoint = "MpqExtract", CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Unicode)]
    internal static extern uint Extract(ArchiveHandle archive, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, uint locale, string path);
    [DllImport(Library, EntryPoint = "MpqWrite", CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Unicode)]
    internal static extern uint Write(ArchiveHandle archive, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, uint locale, string path, uint force);
    [DllImport(Library, EntryPoint = "MpqRecompress", CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Unicode)]
    internal static extern uint RecompressEntry(ArchiveHandle archive, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, uint locale, string path);
    [DllImport(Library, EntryPoint = "MpqWritable", CallingConvention = CallingConvention.Cdecl)]
    internal static extern uint Writable(ArchiveHandle archive);
    [DllImport(Library, EntryPoint = "MpqRemove", CallingConvention = CallingConvention.Cdecl)]
    internal static extern uint Remove(ArchiveHandle archive, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, uint locale);
    [DllImport(Library, EntryPoint = "MpqRename", CallingConvention = CallingConvention.Cdecl)]
    internal static extern uint Rename(ArchiveHandle archive, [MarshalAs(UnmanagedType.LPUTF8Str)] string oldName, [MarshalAs(UnmanagedType.LPUTF8Str)] string newName, uint locale);
    [DllImport(Library, EntryPoint = "MpqCompact", CallingConvention = CallingConvention.Cdecl)]
    internal static extern uint Compact(ArchiveHandle archive);
    [DllImport(Library, EntryPoint = "MpqMaxFiles", CallingConvention = CallingConvention.Cdecl)]
    internal static extern uint MaxFiles(ArchiveHandle archive, uint count);
    [DllImport(Library, EntryPoint = "MpqAttributes", CallingConvention = CallingConvention.Cdecl)]
    internal static extern uint Attributes(ArchiveHandle archive);
    [DllImport(Library, EntryPoint = "MpqSign", CallingConvention = CallingConvention.Cdecl)]
    internal static extern uint Sign(ArchiveHandle archive);
    [DllImport(Library, EntryPoint = "MpqVerify", CallingConvention = CallingConvention.Cdecl)]
    internal static extern uint Verify(ArchiveHandle archive);
    [DllImport(Library, EntryPoint = "MpqInfo", CallingConvention = CallingConvention.Cdecl)]
    internal static extern uint Info(ArchiveHandle archive, uint kind, byte[]? buffer, uint size, out uint needed);
}
