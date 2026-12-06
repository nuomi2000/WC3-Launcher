# Validates the built open-source JAPI / OpenDzAPI runtime manifest and binaries.
if (-not (Get-Variable -Name Wc3Sha256Cache -Scope Script -ErrorAction SilentlyContinue)) {
    $script:Wc3Sha256Cache = @{}
}

function Get-CachedFileSha256 {
    param([Parameter(Mandatory)][string]$LiteralPath)
    $item = Get-Item -LiteralPath $LiteralPath -Force
    $key = "$($item.FullName)|$($item.Length)|$($item.LastWriteTimeUtc.Ticks)"
    if ($script:Wc3Sha256Cache.ContainsKey($key)) {
        return $script:Wc3Sha256Cache[$key]
    }
    $hash = (Get-FileHash -LiteralPath $item.FullName -Algorithm SHA256).Hash
    $script:Wc3Sha256Cache[$key] = $hash
    return $hash
}

function Get-JapiRuntimeRoot {
    Join-Path (Split-Path $PSScriptRoot -Parent) 'runtime/japi-2.0.9'
}

function Get-JapiRuntimeManifest {
    $manifestPath = Join-Path (Get-JapiRuntimeRoot) 'JapiRuntime.json'
    if (-not (Test-Path -LiteralPath $manifestPath -PathType Leaf)) {
        throw "JapiRuntime.json not found. Run '.\build.ps1 -Configuration Release' first to build the open-source runtime."
    }
    Get-Content -LiteralPath $manifestPath -Raw -Encoding UTF8 | ConvertFrom-Json
}

function Assert-CompatibleJapi {
    param([Parameter(Mandatory)][string]$Directory)
    $manifest = Get-JapiRuntimeManifest
    $root = [IO.Path]::GetFullPath($Directory).TrimEnd('\') + '\'
    foreach ($file in $manifest.Files) {
        if (-not ($file.Path.StartsWith('bin/') -or $file.Path.StartsWith('plugin/')) -or $file.Path.EndsWith('.cfg', [StringComparison]::OrdinalIgnoreCase)) {
            throw "JAPI manifest contains invalid runtime relative path: $($file.Path)"
        }
        $path = [IO.Path]::GetFullPath((Join-Path $root $file.Path))
        if (!$path.StartsWith($root, [StringComparison]::OrdinalIgnoreCase)) { throw "JAPI manifest path escapes runtime: $($file.Path)" }
        if (!(Test-Path -LiteralPath $path -PathType Leaf)) { throw "JAPI runtime file missing: $path" }
        if ((Get-Item -LiteralPath $path).Length -ne $file.Bytes -or
            (Get-CachedFileSha256 -LiteralPath $path) -ne $file.SHA256) {
            throw "JAPI runtime differs from the built $($manifest.RuntimeVersion) runtime manifest: $path"
        }
    }
}
