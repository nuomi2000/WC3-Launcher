$ErrorActionPreference = 'Stop'
$reportPath = Join-Path (Split-Path -LiteralPath $planPath) 'result.txt'
$messages = [Collections.Generic.List[string]]::new()
function Get-FullPath([string]$value) { [IO.Path]::GetFullPath($value).TrimEnd('\') }
function Test-Within([string]$value, [string]$parent) { $value.Equals($parent, [StringComparison]::OrdinalIgnoreCase) -or $value.StartsWith($parent + '\', [StringComparison]::OrdinalIgnoreCase) }
function Test-CloudSyncReparsePoint([string]$literalPath) {
    if (-not ('Wc3CleanupNative' -as [type])) {
        Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class Wc3CleanupNative {
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    public struct WIN32_FIND_DATAW {
        public uint dwFileAttributes, ftCreationTimeLow, ftCreationTimeHigh, ftLastAccessTimeLow, ftLastAccessTimeHigh, ftLastWriteTimeLow, ftLastWriteTimeHigh, nFileSizeHigh, nFileSizeLow, dwReserved0, dwReserved1;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 260)] public string cFileName;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 14)] public string cAlternateFileName;
    }
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern IntPtr FindFirstFileW(string lpFileName, out WIN32_FIND_DATAW lpFindFileData);
    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool FindClose(IntPtr hFindFile);
    public static bool IsCloudSync(string path) {
        IntPtr h = FindFirstFileW(path.TrimEnd('\\', '/'), out WIN32_FIND_DATAW d);
        if (h == IntPtr.Zero || h == new IntPtr(-1)) return false;
        try { return (d.dwFileAttributes & 0x400u) != 0 && (d.dwReserved0 & 0x20000000u) == 0 && (d.dwReserved0 & 0xFFFF0FFFu) == 0x9000001Au; }
        finally { FindClose(h); }
    }
}
'@
    }
    return [Wc3CleanupNative]::IsCloudSync($literalPath)
}
function Assert-NoLinks([string]$value, [bool]$allowCloud = $false) {
    while ($value) {
        if ((Test-Path -LiteralPath $value) -and ((Get-Item -LiteralPath $value -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            if (-not ($allowCloud -and (Test-CloudSyncReparsePoint $value))) { throw 'Linked path refused.' }
        }
        $value = [IO.Path]::GetDirectoryName($value)
    }
}
function Clear-ProtectedAttributes([string]$literalPath, [bool]$isDirectory) {
    $mask = [int]([IO.FileAttributes]::ReadOnly -bor [IO.FileAttributes]::Hidden -bor [IO.FileAttributes]::System)
    if ($isDirectory) {
        $di = New-Object System.IO.DirectoryInfo($literalPath)
        $cur = [int]$di.Attributes
        if (($cur -band $mask) -ne 0) {
            $di.Attributes = [IO.FileAttributes]($cur -band (-bnot $mask))
        }
    } else {
        $cur = [int][System.IO.File]::GetAttributes($literalPath)
        if (($cur -band $mask) -ne 0) {
            $next = $cur -band (-bnot $mask)
            if ($next -eq 0) { $next = [int][IO.FileAttributes]::Normal }
            [System.IO.File]::SetAttributes($literalPath, [IO.FileAttributes]$next)
        }
    }
}
try {
    if ((Get-FileHash -LiteralPath $planPath -Algorithm SHA256).Hash -ne $planHash) { throw 'Cleanup plan changed.' }
    $plan = Get-Content -LiteralPath $planPath -Raw -Encoding UTF8 | ConvertFrom-Json
    $package = Get-FullPath $plan.Package
    $game = Get-FullPath $plan.Game
    if ($package -eq ([IO.Path]::GetPathRoot($package).TrimEnd('\')) -or (Test-Within $package $game) -or (Test-Within $game $package)) { throw 'Overlapping or unsafe roots.' }
    Assert-NoLinks $package $true
    Assert-NoLinks $game $false
    if (!(Test-Path -LiteralPath (Join-Path $game 'War3.exe')) -or !(Test-Path -LiteralPath (Join-Path $game '魔獸啟動器.exe'))) { throw 'Installed game not found.' }
    $deadline = [DateTime]::UtcNow.AddSeconds(60)
    while ($parentId -gt 0) {
        $parent = Get-Process -Id $parentId -ErrorAction SilentlyContinue
        if (!$parent) { break }
        $sameParent = $false
        try {
            $sameParent = ($parent.StartTime.ToUniversalTime().Ticks -eq $parentTicks)
        } catch {
            # Process exited concurrently or StartTime is inaccessible; stop waiting on this PID.
            break
        }
        if (-not $sameParent) { break }
        if ([DateTime]::UtcNow -gt $deadline) { throw 'Installer is still running; cleanup canceled.' }
        Start-Sleep -Milliseconds 250
    }
    $allowedDirs = @('root','war3launch','Fonts','Mods','Extensions','resource','licenses')
    $allowedFiles = @('API環境安裝.exe','WORKSPACE-README.md','安裝說明.txt','manifest.json','HOT-SETTINGS.md','MAP-EDITOR.md','NATIVE-SOURCE.md','PLATFORM-PLAYER-NAME.md','SodaFat-source.zip')
    $targets = @()
    # Validate every absolute target before any deletion. Never recursively delete a directory.
    foreach ($entry in $plan.Files) {
        $relative = [string]$entry.Path
        $parts = $relative.Replace('/','\').Split('\')
        if ([IO.Path]::IsPathRooted($relative) -or $relative.Contains(':') -or @($parts | Where-Object { $_ -eq '' -or $_ -eq '.' -or $_ -eq '..' -or $_.EndsWith(' ') -or $_.EndsWith('.') }).Count) { throw 'Invalid relative path.' }
        if (($parts.Length -eq 1 -and $parts[0] -notin $allowedFiles) -or ($parts.Length -gt 1 -and $parts[0] -notin $allowedDirs)) { throw 'Non-package file refused.' }
        $target = Get-FullPath (Join-Path $package $relative)
        if (!(Test-Within $target $package) -or $target -eq $package -or (Test-Within $target $game)) { throw 'Target outside package.' }
        Assert-NoLinks $target $true
        $targets += [pscustomobject]@{ Path = $target; Hash = $entry.SHA256; Bytes = $entry.Bytes }
    }
    # Delete API環境安裝.exe last so its executable image has maximum time to release after process exit.
    $orderedTargets = @(
        $targets | Where-Object { [IO.Path]::GetFileName($_.Path) -ine 'API環境安裝.exe' }
        $targets | Where-Object { [IO.Path]::GetFileName($_.Path) -ieq 'API環境安裝.exe' }
    )
    $dirs = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    foreach ($target in $orderedTargets) {
        try {
            Assert-NoLinks $target.Path $true
            if (Test-Path -LiteralPath $target.Path -PathType Leaf) {
                $file = Get-Item -LiteralPath $target.Path -Force
                if ($file.Length -eq $target.Bytes -and (Get-FileHash -LiteralPath $target.Path -Algorithm SHA256).Hash -eq $target.Hash) {
                    Clear-ProtectedAttributes $target.Path $false
                    $deleted = $false
                    $lastErr = $null
                    for ($attempt = 0; $attempt -lt 8; $attempt++) {
                        try {
                            [System.IO.File]::Delete($target.Path)
                            $deleted = $true
                            break
                        } catch [System.IO.IOException], [System.UnauthorizedAccessException] {
                            $lastErr = $_
                            Start-Sleep -Milliseconds 150
                        }
                    }
                    if (-not $deleted) { throw $lastErr.Exception }
                    $messages.Add('Deleted: ' + $target.Path)
                } else { $messages.Add('Kept modified: ' + $target.Path) }
            }
            $dir = [IO.Path]::GetDirectoryName($target.Path)
            while ($dir -and $dir -ne $package -and (Test-Within $dir $package)) { [void]$dirs.Add($dir); $dir = [IO.Path]::GetDirectoryName($dir) }
        } catch { $messages.Add('Kept: ' + $target.Path + ' : ' + $_.Exception.Message) }
    }
    foreach ($dir in ($dirs | Sort-Object Length -Descending)) {
        try {
            Assert-NoLinks $dir $true
            if ((Test-Path -LiteralPath $dir -PathType Container) -and !(Get-ChildItem -LiteralPath $dir -Force | Select-Object -First 1)) {
                Clear-ProtectedAttributes $dir $true
                (New-Object System.IO.DirectoryInfo($dir)).Delete($false)
            }
        } catch { $messages.Add('Kept folder: ' + $dir) }
    }
    $messages.Add('Cleanup finished. Package container and non-package files were retained.')
} catch { $messages.Add('Cleanup stopped: ' + $_.Exception.Message) }
$messages | Set-Content -LiteralPath $reportPath -Encoding UTF8
