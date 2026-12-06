param(
    [ValidateSet('Debug','Release')][string]$Configuration = 'Release',
    [ValidateRange(1,64)][int]$Parallelism = 1,
    [switch]$Force
)
. "$PSScriptRoot/Toolchain.ps1"
$latestInput = Get-ChildItem -Path "$WorkspaceRoot/plugin/MapArchiveNative", "$WorkspaceRoot/plugin/StormLib" -Recurse -File |
    Sort-Object LastWriteTimeUtc -Descending | Select-Object -First 1
foreach ($architecture in @('Win32', 'x64')) {
    $mapBuild = Join-Path $WorkspaceRoot "artifacts/map-native/$architecture"
    $outputDll = Join-Path $mapBuild "$Configuration/MapArchiveNative.dll"
    if (-not $Force -and (Test-Path -LiteralPath $outputDll) -and $latestInput -and ((Get-Item -LiteralPath $outputDll).LastWriteTimeUtc -ge $latestInput.LastWriteTimeUtc)) {
        continue
    }
    $cmake = Get-CMake
    $cacheFile = Join-Path $mapBuild 'CMakeCache.txt'
    if (-not (Test-Path -LiteralPath $cacheFile)) {
        Invoke-Checked $cmake @('-S', "$WorkspaceRoot/plugin/MapArchiveNative", '-B', $mapBuild,
            '-G', 'Visual Studio 17 2022', '-A', $architecture)
    }
    # A single MSBuild node also supports hosts where Windows identity lookup fails in child nodes.
    Invoke-Checked $cmake @('--build', $mapBuild, '--config', $Configuration, '--parallel', [string]$Parallelism)
}
