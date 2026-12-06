using System.IO;
using Microsoft.Win32;

namespace war3launcherWPF.Services;

// Resolve once per launcher process. Every settings and game service shares
// this root even if another installation later changes the global registry.
internal static class GameDirectory
{
    private static string? _overrideDirectory;
    private static readonly Lazy<string> Selected=new(()=>Resolve(AppContext.BaseDirectory,ReadRegistered));
    internal static string Current=>_overrideDirectory??Selected.Value;
    internal static void OverrideForProcess(string? directory)=>
        _overrideDirectory=string.IsNullOrWhiteSpace(directory)?null:Path.TrimEndingDirectorySeparator(Path.GetFullPath(directory));
    internal static string Resolve(string executableDirectory,Func<string?> registered)
    {
        string local=Path.TrimEndingDirectorySeparator(Path.GetFullPath(executableDirectory));
        if(IsGame(local))return local;
        try{
            string? value=registered();
            if(!string.IsNullOrWhiteSpace(value)){
                string candidate=Path.TrimEndingDirectorySeparator(Path.GetFullPath(value));
                if(IsGame(candidate))return candidate;
            }
        }catch(Exception error)when(error is IOException or UnauthorizedAccessException or ArgumentException or NotSupportedException or System.Security.SecurityException){ }
        return local;
    }
    private static bool IsGame(string root)=>File.Exists(Path.Combine(root,"war3.exe"))||File.Exists(Path.Combine(root,"Warcraft III.exe"));
    private static string? ReadRegistered(){using var key=Registry.CurrentUser.OpenSubKey(@"Software\Blizzard Entertainment\Warcraft III");return key?.GetValue("InstallPath") as string;}
}
