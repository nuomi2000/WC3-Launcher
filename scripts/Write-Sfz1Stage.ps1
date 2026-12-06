param(
    [Parameter(Mandatory)][string]$JapiRoot,
    [Parameter(Mandatory)][string]$FontPath,
    [Parameter(Mandatory)][string]$StageDir
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

if (-not ('Wc3Sfz1Packer' -as [type])) {
    Add-Type -TypeDefinition @"
using System;
using System.IO;
using System.IO.Compression;

public static class Wc3Sfz1Packer
{
    private static readonly uint[] Table = InitTable();

    private static uint[] InitTable()
    {
        uint[] t = new uint[256];
        for (uint i = 0; i < 256; i++)
        {
            uint c = i;
            for (int k = 0; k < 8; k++)
            {
                c = (c & 1u) != 0 ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            t[i] = c;
        }
        return t;
    }

    public static uint ComputeCrc32(byte[] data)
    {
        uint crc = 0xFFFFFFFFu;
        for (int i = 0; i < data.Length; i++)
        {
            crc = Table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
        }
        return crc ^ 0xFFFFFFFFu;
    }

    public static void PackFile(string srcPath, string dstPath)
    {
        byte[] raw = File.ReadAllBytes(srcPath);
        uint crc = ComputeCrc32(raw);
        using (MemoryStream ms = new MemoryStream(raw.Length / 2 + 64))
        {
            ms.WriteByte((byte)'S');
            ms.WriteByte((byte)'F');
            ms.WriteByte((byte)'Z');
            ms.WriteByte((byte)'1');
            byte[] lenBytes = BitConverter.GetBytes((uint)raw.Length);
            byte[] crcBytes = BitConverter.GetBytes(crc);
            ms.Write(lenBytes, 0, 4);
            ms.Write(crcBytes, 0, 4);
            using (DeflateStream ds = new DeflateStream(ms, CompressionLevel.Optimal, true))
            {
                ds.Write(raw, 0, raw.Length);
            }
            string dir = Path.GetDirectoryName(dstPath);
            if (!string.IsNullOrEmpty(dir))
            {
                Directory.CreateDirectory(dir);
            }
            File.WriteAllBytes(dstPath, ms.ToArray());
        }
    }
}
"@ -ReferencedAssemblies 'System.IO.Compression'
}

$fullStage = [IO.Path]::GetFullPath($StageDir)
New-Item -ItemType Directory -Path $fullStage -Force | Out-Null

$entries = @(
    @{ Id = 5201; Src = (Join-Path $JapiRoot 'bin/YDWEConfig.exe'); Out = '5201_YDWEConfig.sfz1' },
    @{ Id = 5202; Src = (Join-Path $JapiRoot 'bin/ydbase.dll'); Out = '5202_ydbase.sfz1' },
    @{ Id = 5203; Src = (Join-Path $JapiRoot 'bin/scriptrunner.dll'); Out = '5203_scriptrunner.sfz1' },
    @{ Id = 5204; Src = (Join-Path $JapiRoot 'plugin/warcraft3/yd_loader.dll'); Out = '5204_yd_loader.sfz1' },
    @{ Id = 5205; Src = (Join-Path $JapiRoot 'plugin/warcraft3/yd_jass_api.dll'); Out = '5205_yd_jass_api.sfz1' },
    @{ Id = 5206; Src = (Join-Path $JapiRoot 'plugin/warcraft3/yd_lua_engine.dll'); Out = '5206_yd_lua_engine.sfz1' },
    @{ Id = 5207; Src = (Join-Path $JapiRoot 'plugin/warcraft3/kkapi.dll'); Out = '5207_kkapi.sfz1' },
    @{ Id = 5208; Src = (Join-Path $JapiRoot 'plugin/warcraft3/kkapi_local_plugin.dll'); Out = '5208_kkapi_local_plugin.sfz1' },
    @{ Id = 5209; Src = [IO.Path]::GetFullPath($FontPath); Out = '5209_PanCjkFont.sfz1' }
)

$stageSlash = $fullStage.Replace('\', '/')
$rcBuilder = New-Object System.Collections.Generic.List[string]
$rcBuilder.Add('#pragma code_page(65001)')

foreach ($entry in $entries) {
    $srcPath = [IO.Path]::GetFullPath($entry['Src'])
    if (-not (Test-Path -LiteralPath $srcPath)) {
        throw "SFZ1 source missing: $srcPath"
    }
    $dstPath = Join-Path $fullStage $entry['Out']
    $shaSidecar = "$dstPath.sha256"
    $srcHash = (Get-FileHash -LiteralPath $srcPath -Algorithm SHA256).Hash.ToUpperInvariant()
    $needPack = $true
    if ((Test-Path -LiteralPath $dstPath) -and (Test-Path -LiteralPath $shaSidecar)) {
        $cachedHash = ([System.IO.File]::ReadAllText($shaSidecar, [System.Text.Encoding]::UTF8)).Trim()
        if ($cachedHash -eq $srcHash -and (Get-Item -LiteralPath $dstPath).Length -gt 12) {
            $needPack = $false
        }
    }
    if ($needPack) {
        [Wc3Sfz1Packer]::PackFile($srcPath, $dstPath)
        [System.IO.File]::WriteAllText($shaSidecar, $srcHash, (New-Object System.Text.UTF8Encoding($false)))
    }
    $rcBuilder.Add("$($entry['Id']) RCDATA `"$stageSlash/$($entry['Out'])`"")
}

$rcBuilder.Add('#pragma code_page(default)')
$rcText = ($rcBuilder -join "`r`n") + "`r`n"
[System.IO.File]::WriteAllText((Join-Path $fullStage 'JapiEmbedPaths.rc'), $rcText, (New-Object System.Text.UTF8Encoding($false)))
