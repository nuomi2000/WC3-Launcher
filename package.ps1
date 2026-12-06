# Builds, tests, and packages the distribution archive using a local read-only FULLPACK template.
. "$PSScriptRoot/scripts/Toolchain.ps1"
. "$PSScriptRoot/scripts/JapiCompatibility.ps1"
$fullpackPath = Join-Path $WorkspaceRoot 'FULLPACK'
if (-not (Test-Path -LiteralPath $fullpackPath)) {
    throw "FULLPACK/ directory not found at '$fullpackPath'. Third-party/redistributable FULLPACK assets are excluded from the public repository. Use '.\build.ps1 -Publish' to build all executables and SodaFat.mix directly from source."
}
& "$PSScriptRoot/build.ps1" -Publish -Test -RequireGameDll
$output = Join-Path $WorkspaceRoot ('artifacts/packages/WC3-' + (Get-Date -Format 'yyyyMMdd-HHmmss') + '-' + [Guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Path $output | Out-Null
# The installer generates the model-pack folder and note. Keep real extension payloads, if any.
foreach ($entry in Get-ChildItem -LiteralPath (Join-Path $WorkspaceRoot 'FULLPACK') -Force) {
    if ($entry.Name -in @('API環境安裝.exe', '安裝說明.txt', 'Mods', 'war3launch', 'Fonts')) {
        continue
    } elseif ($entry.PSIsContainer -and $entry.Name -eq 'Extensions') {
        $payload = @(Get-ChildItem -LiteralPath $entry.FullName -Force | Where-Object { $_.Name -ne '在這裡放入你的模型包.txt' })
        if ($payload.Count -gt 0) {
            $extensionOutput = Join-Path $output 'Extensions'
            New-Item -ItemType Directory -Path $extensionOutput | Out-Null
            $payload | Copy-Item -Destination $extensionOutput -Recurse
        }
    } elseif ($entry.PSIsContainer -and $entry.Name -eq 'root') {
        New-Item -ItemType Directory -Path (Join-Path $output 'root') -Force | Out-Null
    } else {
        Copy-Item -LiteralPath $entry.FullName -Destination $output -Recurse
    }
}
$licensesOutput = Join-Path $output 'licenses'
New-Item -ItemType Directory -Path $licensesOutput -Force | Out-Null
$rootLicense = Join-Path $WorkspaceRoot 'LICENSE'
if (Test-Path -LiteralPath $rootLicense -PathType Leaf) {
    Copy-Item -LiteralPath $rootLicense -Destination (Join-Path $licensesOutput 'WC3-Launcher.MIT.txt') -Force
}
Get-ChildItem -Path (Join-Path $WorkspaceRoot 'licenses/*.txt') -File -ErrorAction SilentlyContinue | ForEach-Object {
    Copy-Item -LiteralPath $_.FullName -Destination (Join-Path $licensesOutput $_.Name) -Force
}
Assert-CompatibleJapi -Directory (Get-JapiRuntimeRoot)
# Preserve the player's executable and patch; enable LAA directly on their existing War3.exe.
foreach ($name in @('War3Patch.mpq', 'War3.exe')) {
    $preservedGameFile = Join-Path $output ('root/' + $name)
    if (Test-Path -LiteralPath $preservedGameFile) { Remove-Item -LiteralPath $preservedGameFile }
}
# Share the exact retirement list with upgrade installation and old-version removal.
foreach ($entry in Get-Content -LiteralPath "$PSScriptRoot/scripts/obsolete-resources.txt" -Encoding UTF8) {
    $entry = $entry.Trim()
    if ($entry -eq '' -or $entry.StartsWith('#')) { continue }
    $relative = if ($entry.Contains('/')) { $entry } else { 'root/' + $entry }
    $target = [IO.Path]::GetFullPath((Join-Path $output $relative))
    if (-not $target.StartsWith([IO.Path]::GetFullPath($output).TrimEnd('\') + '\', [StringComparison]::OrdinalIgnoreCase)) {
        throw "Obsolete resource escapes package: $entry"
    }
    if (Test-Path -LiteralPath $target) { Remove-Item -LiteralPath $target }
}
# Chat is now hosted by the launcher. Keep the original template untouched.
$legacyChatExecutable = Join-Path $output 'war3launch/SodaFatChat.exe'
if (Test-Path -LiteralPath $legacyChatExecutable) { Remove-Item -LiteralPath $legacyChatExecutable }
# Font repair is also hosted in the launcher; preserve any legacy JSON for import.
foreach ($directory in @('root', 'Mods', 'Extensions')) {
    foreach ($name in @('StormBreaker.dll', 'StormBreaker.PathCapUnlock.dll', 'StormBreaker.asi', 'ShowTrade.dll', 'FullScreenSwitcher.dll', 'WarcraftHelper.dll', 'JassDebug.dll', 'ShowUnitInfo.dll', 'SodaFatPlatformName.dll', 'FontOptimization.dll', 'SodaFat.dll', 'WFEDll.dll', 'WFE.mix')) {
        $legacyMemoryFile = Join-Path $output ($directory + '/' + $name)
        if (Test-Path -LiteralPath $legacyMemoryFile) { Remove-Item -LiteralPath $legacyMemoryFile }
    }
}
# Game assistance is compiled from source; existing profiles are imported on upgrade.
foreach ($relative in @('Mods/WFE.mpq', 'Mods/Localisation.ini', 'Mods/WFESettings.ini',
    'Mods/Profiles/WFEConfig.ini', 'Mods/Modules/d3d8to9.dll')) {
    $target = Join-Path $output $relative
    if (Test-Path -LiteralPath $target) { Remove-Item -LiteralPath $target }
}
# The built-in map reveal uses launcher settings; keep player-owned INIs only on existing installations.
$legacyMapRevealSettings = Join-Path $output 'Mods/Soda.ini'
if (Test-Path -LiteralPath $legacyMapRevealSettings) { Remove-Item -LiteralPath $legacyMapRevealSettings }
# Keep only the YDWE files used by "YDWEConfig.exe -launchwar3" unless a full editor (YDWE.exe) is shipped.
$launchRoot = Join-Path $output 'war3launch'
if (-not (Test-Path -LiteralPath (Join-Path $launchRoot 'YDWE.exe'))) {
    foreach ($entry in Get-Content -LiteralPath "$PSScriptRoot/scripts/ydwe-slim.txt" -Encoding UTF8) {
        $entry = $entry.Trim()
        if ($entry -eq '' -or $entry.StartsWith('#')) { continue }
        $target = [IO.Path]::GetFullPath((Join-Path $launchRoot ($entry.TrimEnd('/').Replace('/', '\'))))
        $launchPrefix = [IO.Path]::GetFullPath($launchRoot).TrimEnd('\') + '\'
        if (-not $target.StartsWith($launchPrefix, [StringComparison]::OrdinalIgnoreCase)) { throw "ydwe-slim.txt entry escapes war3launch: $entry" }
        if (Test-Path -LiteralPath $target) { Remove-Item -LiteralPath $target -Recurse -Force }
        if (Test-Path -LiteralPath $target) { throw "YDWE slim entry still present after pruning: $entry" }
    }
}
foreach ($name in @('War3FixFont.exe', 'War3FixFont.exe.config', 'War3FixFont.pdb')) {
    $legacyFontFile = Join-Path $output ('war3launch/War3FixFont/' + $name)
    if (Test-Path -LiteralPath $legacyFontFile) { Remove-Item -LiteralPath $legacyFontFile }
}
Copy-Item -LiteralPath "$WorkspaceRoot/artifacts/publish/war3apienvWPF/war3apienvWPF.exe" -Destination "$output/API環境安裝.exe" -Force
Copy-Item -LiteralPath "$WorkspaceRoot/artifacts/publish/war3launcherWPF/war3launcherWPF.exe" -Destination "$output/root/魔獸啟動器.exe" -Force
# Ship the freshly built SodaFat.mix (dllloader.dll) embedding JAPI 2.0.9 and PanCjkFont.ttf.
Copy-Item -LiteralPath "$WorkspaceRoot/artifacts/native/Release/dllloader.dll" -Destination "$output/root/SodaFat.mix" -Force
Get-ChildItem -Path (Join-Path $output 'resource/u1/UI/console/Human/*.tga') -File -ErrorAction SilentlyContinue | Where-Object { Test-Path -LiteralPath ([IO.Path]::ChangeExtension($_.FullName, '.blp')) } | Remove-Item -Force
Get-ChildItem -Path (Join-Path $output 'resource/u1/loadingscreen*.blp') -File -ErrorAction SilentlyContinue | Remove-Item -Force
foreach ($dupCursor in @('NightElfCursor.blp', 'OrcCursor.blp', 'UndeadCursor.blp')) {
    $dupPath = Join-Path $output ("resource/u1/UI/Cursor/$dupCursor")
    if (Test-Path -LiteralPath $dupPath) { Remove-Item -LiteralPath $dupPath -Force }
}
$karMix = Join-Path $output 'resource/u1/kar.mix'
if (Test-Path -LiteralPath $karMix) { Remove-Item -LiteralPath $karMix -Force }
$bnetGlue = Join-Path $output 'resource/u1/UI/Glues/BattleNet'
if (Test-Path -LiteralPath $bnetGlue) { Remove-Item -LiteralPath $bnetGlue -Recurse -Force }
$humanLoadMdx = Join-Path $output 'resource/u1/UI/Glues/Loading/Multiplayer/Load-Multiplayer-Human.mdx'
if (Test-Path -LiteralPath $humanLoadMdx) {
    foreach ($loadMdx in @('Load-Generic/Load-Generic.mdx', 'Multiplayer/Load-Multiplayer-NightElf.mdx', 'Multiplayer/Load-Multiplayer-Orc.mdx', 'Multiplayer/Load-Multiplayer-Random.mdx', 'Multiplayer/Load-Multiplayer-Undead.mdx')) {
        $targetMdx = Join-Path $output ("resource/u1/UI/Glues/Loading/$loadMdx")
        if (Test-Path -LiteralPath $targetMdx) { Copy-Item -LiteralPath $humanLoadMdx -Destination $targetMdx -Force }
    }
    $genericLoadDir = Join-Path $output 'resource/u1/UI/Glues/Loading/Load-Generic'
    Get-ChildItem -Path (Join-Path $genericLoadDir '*.blp') -File -ErrorAction SilentlyContinue | Remove-Item -Force
    foreach ($race in @('NightElf', 'Orc', 'Random', 'Undead')) {
        foreach ($part in @('TopRight', 'BotRight')) {
            $dupLoadBlp = Join-Path $output ("resource/u1/UI/Glues/Loading/Multiplayer/Loading-$race-$part.blp")
            if (Test-Path -LiteralPath $dupLoadBlp) { Remove-Item -LiteralPath $dupLoadBlp -Force }
        }
    }
}
$humanVicMdx = Join-Path $output 'resource/u1/UI/Glues/ScoreScreen/ScoreScreen-HumanVictoryExpansion/ScoreScreen-HumanVictoryExpansion.mdx'
if (Test-Path -LiteralPath $humanVicMdx) {
    foreach ($race in @('NightElf', 'Orc', 'Undead')) {
        $raceDir = Join-Path $output ("resource/u1/UI/Glues/ScoreScreen/ScoreScreen-${race}VictoryExpansion")
        $targetVicMdx = Join-Path $raceDir ("ScoreScreen-${race}VictoryExpansion.mdx")
        if (Test-Path -LiteralPath $targetVicMdx) { Copy-Item -LiteralPath $humanVicMdx -Destination $targetVicMdx -Force }
        Get-ChildItem -Path (Join-Path $raceDir '*.blp') -File -ErrorAction SilentlyContinue | Remove-Item -Force
    }
}
$unreferencedLogo = Join-Path $output 'resource/u1/UI/Glues/MainMenu/WarCraftIIILogo_exp/War3xLogo.blp'
if (Test-Path -LiteralPath $unreferencedLogo) { Remove-Item -LiteralPath $unreferencedLogo -Force }
if (-not ('Wc3TgaSlimmer' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.IO;
public static class Wc3TgaSlimmer {
    public static bool ConvertOpaque32BitRleTo24Bit(string path) {
        byte[] src = File.ReadAllBytes(path);
        if (src.Length < 18) return false;
        int idLen = src[0], cmapType = src[1], imgType = src[2], bpp = src[16];
        if (cmapType != 0 || imgType != 10 || bpp != 32) return false;
        int width = src[12] | (src[13] << 8);
        int height = src[14] | (src[15] << 8);
        long totalPixels = (long)width * height;
        int pos = 18 + idLen;
        if (totalPixels <= 0 || pos >= src.Length) return false;
        byte[] dst = new byte[src.Length];
        Buffer.BlockCopy(src, 0, dst, 0, pos);
        dst[16] = 24;
        dst[17] = (byte)(src[17] & 0xF0);
        int outPos = pos;
        long pixels = 0;
        while (pixels < totalPixels && pos < src.Length) {
            byte hdr = src[pos++];
            dst[outPos++] = hdr;
            int count = (hdr & 0x7F) + 1;
            if ((hdr & 0x80) != 0) {
                if (pos + 4 > src.Length || src[pos + 3] != 255) return false;
                dst[outPos++] = src[pos]; dst[outPos++] = src[pos + 1]; dst[outPos++] = src[pos + 2];
                pos += 4; pixels += count;
            } else {
                if (pos + count * 4 > src.Length) return false;
                for (int i = 0; i < count; i++) {
                    if (src[pos + 3] != 255) return false;
                    dst[outPos++] = src[pos]; dst[outPos++] = src[pos + 1]; dst[outPos++] = src[pos + 2];
                    pos += 4;
                }
                pixels += count;
            }
        }
        if (pixels != totalPixels) return false;
        int tail = src.Length - pos;
        if (tail > 0) { Buffer.BlockCopy(src, pos, dst, outPos, tail); outPos += tail; }
        using (var fs = new FileStream(path, FileMode.Create, FileAccess.Write, FileShare.None))
            fs.Write(dst, 0, outPos);
        return true;
    }
    public static bool Strip2dBlpSecondaryMipmaps(string path) {
        byte[] src = File.ReadAllBytes(path);
        if (src.Length < 160) return false;
        if (src[0] != (byte)'B' || src[1] != (byte)'L' || src[2] != (byte)'P' || src[3] != (byte)'1') return false;
        uint compression = BitConverter.ToUInt32(src, 4);
        uint mip0Offset = BitConverter.ToUInt32(src, 28);
        uint mip0Size = BitConverter.ToUInt32(src, 92);
        int headerAndTableSize;
        if (compression == 0) {
            uint jpegHeaderSize = BitConverter.ToUInt32(src, 156);
            if (160UL + jpegHeaderSize > (ulong)src.Length) return false;
            headerAndTableSize = 160 + (int)jpegHeaderSize;
        } else if (compression == 1) {
            if (src.Length < 1180) return false;
            headerAndTableSize = 1180; // 156-byte BLP1 header + 1024-byte 256-color BGRA palette
        } else {
            return false;
        }
        if (mip0Size == 0 || mip0Offset < (uint)headerAndTableSize || (ulong)mip0Offset + mip0Size > (ulong)src.Length) return false;
        int newMip0Offset = headerAndTableSize;
        if ((ulong)newMip0Offset + mip0Size >= (ulong)src.Length) return false;
        int newTotalLen = newMip0Offset + (int)mip0Size;
        byte[] dst = new byte[newTotalLen];
        Buffer.BlockCopy(src, 0, dst, 0, newMip0Offset);
        Array.Clear(dst, 24, 4); // hasMipmaps = 0 (single Mip0 for 2D UI)
        Buffer.BlockCopy(BitConverter.GetBytes((uint)newMip0Offset), 0, dst, 28, 4);
        Array.Clear(dst, 32, 60); // mipOffsets[1..15] = 0
        Buffer.BlockCopy(BitConverter.GetBytes(mip0Size), 0, dst, 92, 4);
        Array.Clear(dst, 96, 60); // mipSizes[1..15] = 0
        Buffer.BlockCopy(src, (int)mip0Offset, dst, newMip0Offset, (int)mip0Size);
        using (var fs = new FileStream(path, FileMode.Create, FileAccess.Write, FileShare.None))
            fs.Write(dst, 0, dst.Length);
        return true;
    }
}
'@
}
foreach ($tgaRel in @('resource/u1/UI/Glues/ScoreScreen/ScoreScreen-Background/b.tga', 'resource/u1/UI/Glues/MainMenu/MainMenu3D_exp/MainMenu.tga')) {
    $tgaPath = Join-Path $output $tgaRel
    if (Test-Path -LiteralPath $tgaPath) { [void][Wc3TgaSlimmer]::ConvertOpaque32BitRleTo24Bit($tgaPath) }
}
foreach ($blpRelRoot in @('resource/u1/UI', 'resource/u1/ReplaceableTextures/CommandButtons', 'resource/u1/Textures')) {
    $blpRoot = Join-Path $output $blpRelRoot
    if (Test-Path -LiteralPath $blpRoot) {
        Get-ChildItem -LiteralPath $blpRoot -Filter '*.blp' -Recurse -File | ForEach-Object {
            [void][Wc3TgaSlimmer]::Strip2dBlpSecondaryMipmaps($_.FullName)
        }
    }
}
$u1Root = [IO.Path]::GetFullPath((Join-Path $output 'resource/u1'))
if (Test-Path -LiteralPath $u1Root) {
    $dupMap = [ordered]@{}
    $u1Files = Get-ChildItem -LiteralPath $u1Root -Recurse -File | ForEach-Object {
        [pscustomobject]@{
            FullName = $_.FullName
            RelPath  = $_.FullName.Substring($u1Root.Length + 1).Replace('\', '/')
            SHA256   = Get-CachedFileSha256 -LiteralPath $_.FullName
        }
    }
    foreach ($group in ($u1Files | Group-Object SHA256 | Where-Object { $_.Count -gt 1 } | Sort-Object { ($_.Group | Sort-Object RelPath | Select-Object -First 1).RelPath })) {
        $sorted = @($group.Group | Sort-Object RelPath)
        $canonical = $sorted[0].RelPath
        $dups = @($sorted | Select-Object -Skip 1 | ForEach-Object { $_.RelPath })
        $dupMap[$canonical] = $dups
        foreach ($dupItem in ($sorted | Select-Object -Skip 1)) {
            Remove-Item -LiteralPath $dupItem.FullName -Force
        }
    }
    if ($dupMap.Count -gt 0) {
        $dupJson = ConvertTo-Json -InputObject $dupMap -Depth 3 -Compress
        [System.IO.File]::WriteAllText((Join-Path $u1Root 'duplicates.json'), $dupJson + "`r`n", (New-Object System.Text.UTF8Encoding($false)))
    }
}
New-Item -ItemType Directory -Path (Join-Path $output 'resource') -Force | Out-Null
[System.IO.File]::WriteAllText((Join-Path $output 'resource/themes.json'), "{`r`n    `"u0`": `"無主題`",`r`n    `"u1`": `"白聖女與黑牧師（自訂介面主題）`"`r`n}`r`n", (New-Object System.Text.UTF8Encoding($false)))
Get-ChildItem -LiteralPath $output -Recurse -Directory -Force | Sort-Object { $_.FullName.Length } -Descending | Where-Object { @(Get-ChildItem -LiteralPath $_.FullName -Force).Count -eq 0 } | ForEach-Object { Remove-Item -LiteralPath $_.FullName -Force }
if (Test-Path -LiteralPath (Join-Path $output 'war3launch')) {
    throw 'war3launch must be integrated into SodaFat.mix and omitted from the package'
}
if (Test-Path -LiteralPath (Join-Path $output 'Fonts')) {
    throw 'Fonts must be integrated into SodaFat.mix and omitted from the package'
}
foreach ($existingManifest in @('manifest.json', 'resource/manifest.json')) {
    $existingManifestPath = Join-Path $output $existingManifest
    if (Test-Path -LiteralPath $existingManifestPath) { Remove-Item -LiteralPath $existingManifestPath -Force }
}
$manifest = Get-ChildItem -LiteralPath $output -Recurse -File | ForEach-Object {
    [pscustomobject]@{
        Path = $_.FullName.Substring($output.Length + 1)
        Bytes = $_.Length
        SHA256 = Get-CachedFileSha256 -LiteralPath $_.FullName
    }
}
$manifestJson = ConvertTo-Json -InputObject @($manifest) -Depth 3 -Compress
New-Item -ItemType Directory -Path (Join-Path $output 'resource') -Force | Out-Null
[System.IO.File]::WriteAllText("$output/resource/manifest.json", $manifestJson + "`r`n", (New-Object System.Text.UTF8Encoding($false)))
foreach ($verifyTarget in @(
    @{ Exe = (Join-Path $output 'API環境安裝.exe'); WorkDir = $output; Args = '--verify-ui --require-payload' },
    @{ Exe = (Join-Path $output 'root/魔獸啟動器.exe'); WorkDir = (Join-Path $output 'root'); Args = '--verify-ui' }
)) {
    $verifyPsi = New-Object System.Diagnostics.ProcessStartInfo($verifyTarget.Exe, $verifyTarget.Args)
    $verifyPsi.WorkingDirectory = $verifyTarget.WorkDir
    $verifyPsi.UseShellExecute = $false
    $verifyPsi.RedirectStandardOutput = $true
    $verifyPsi.RedirectStandardError = $true
    $verifyProc = [System.Diagnostics.Process]::Start($verifyPsi)
    try {
        $verifyOutTask = $verifyProc.StandardOutput.ReadToEndAsync()
        $verifyErrTask = $verifyProc.StandardError.ReadToEndAsync()
        if (-not $verifyProc.WaitForExit(120000)) {
            try { $verifyProc.Kill($true) } catch { try { $verifyProc.Kill() } catch {} }
            throw "Packaged E2E verification timed out after 120s for $($verifyTarget.Exe)"
        }
        $verifyOut = $verifyOutTask.GetAwaiter().GetResult()
        $verifyErr = $verifyErrTask.GetAwaiter().GetResult()
        if ($verifyProc.ExitCode -ne 0) {
            throw "Packaged E2E verification failed for $($verifyTarget.Exe) ($($verifyProc.ExitCode)): $verifyOut $verifyErr"
        }
    } finally {
        $verifyProc.Dispose()
    }
}
Add-Type -AssemblyName System.IO.Compression.FileSystem
$zipOutput = "$output.zip"
if (Test-Path -LiteralPath $zipOutput) { Remove-Item -LiteralPath $zipOutput -Force }
[System.IO.Compression.ZipFile]::CreateFromDirectory($output, $zipOutput, [System.IO.Compression.CompressionLevel]::Optimal, $false)
Write-Host "Package ready: $output ($zipOutput)"
