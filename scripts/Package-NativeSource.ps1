param([Parameter(Mandatory)][string]$Destination)
$ErrorActionPreference = 'Stop'
$sourceRoot = Split-Path $PSScriptRoot -Parent
# Windows PowerShell 5.1 does not load System.IO.Compression (ZipArchiveMode) with the FileSystem assembly.
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem
$folders = @('dllloader/common', 'dllloader/dllloader', 'dllloader/YDWEConfig', 'dllloader/yd_loader', 'dllloader/ydbase',
    'dllloader/yd_jass_api', 'dllloader/yd_lua_engine', 'dllloader/scriptrunner', 'dllloader/kkapi', 'dllloader/kkapi_local_plugin',
    'plugin/StormBreaker/StormMemPoolFix', 'plugin/StormBreakerIntegrated', 'plugin/StormLib', 'plugin/MapArchiveNative',
    'tests/native/third_party/lua53', 'licenses')
$extensions = @('.c', '.cpp', '.h', '.hpp', '.inl', '.inc', '.asm', '.def', '.rc', '.vcxproj', '.props',
    '.targets', '.cmake', '.in', '.txt', '.md', '.ps1', '.html')
$files = @('tests/native/NativeTests.proj', 'tests/native/HotSettingsTests.cpp', 'tests/native/HotSettingsTests.vcxproj', 'tests/native/GameWindowControlsTests.cpp', 'tests/native/GameWindowControlsTests.vcxproj', 'tests/native/MapRevealRecoveryCases.h', 'tests/native/MapRevealReloadCases.h', 'build-native.ps1', 'scripts/Toolchain.ps1', 'scripts/Package-NativeSource.ps1',
    'scripts/Build-MapArchive.ps1', 'scripts/Build-PlatformPlayerName.ps1', 'tests/native/MapRevealTests.cpp',
    'tests/native/MapRevealTests.vcxproj', 'tests/native/AssistIntegrationTests.cpp', 'tests/native/AssistIntegrationTests.vcxproj',
    'tests/native/AssistSourceFastMenuTests.cpp', 'tests/native/AssistSourceFastMenuTests.vcxproj', 'tests/native/PlatformPlayerNameTests.cpp',
    'tests/native/AssistSourceFontTests.cpp', 'tests/native/AssistSourceFontTests.vcxproj',
    'tests/native/AssistSourceAspectRatioTests.cpp', 'tests/native/AssistSourceAspectRatioTests.vcxproj',
    'tests/native/AssistSourceConfigTests.cpp', 'tests/native/AssistSourceConfigTests.vcxproj',
    'tests/native/AssistSourceInfoLayoutPlanTests.cpp', 'tests/native/AssistSourceInfoLayoutPlanTests.vcxproj',
    'tests/native/AssistSourceInfoBindingsTests.cpp', 'tests/native/AssistSourceInfoBindingsTests.vcxproj',
    'tests/native/AssistSourcePatchesTests.cpp', 'tests/native/AssistSourcePatchesTests.vcxproj',
    'tests/native/AssistSourceCursorTests.cpp', 'tests/native/AssistSourceCursorTests.vcxproj', 'tests/native/AssistSourceInterfaceControlsTests.cpp', 'tests/native/AssistSourceInterfaceControlsTests.vcxproj',
    'tests/native/AssistSourceAllyAbilitiesTests.cpp', 'tests/native/AssistSourceAllyAbilitiesTests.vcxproj',
    'tests/native/AssistSourceInterfaceTests.cpp', 'tests/native/AssistSourceInterfaceTests.vcxproj',
    'tests/native/AssistSourceUpgradedRuntimeTests.cpp', 'tests/native/AssistSourceUpgradedRuntimeTests.vcxproj',
    'tests/native/AssistSourceInputRoutingTests.cpp', 'tests/native/AssistSourceInputRoutingTests.vcxproj',
    'tests/native/AssistUpgradedLayoutAdapterProbe.inl',
    'tests/native/AssistUpgradedVisualAdapterProbe.inl',
    'tests/native/AssistUpgradedControllerProbe.inl',
    'tests/native/AssistUpgradedHeroProbe.inl',
    'tests/native/AssistUpgradedResourceProbe.inl',
    'tests/native/AssistUpgradedInfoProbe.inl',
    'tests/native/AssistSourceUtilitiesTests.cpp', 'tests/native/AssistSourceUtilitiesTests.vcxproj',
    'tests/native/AssistWideScreenTests.cpp', 'tests/native/AssistWideScreenTests.vcxproj',
    'tests/native/AssistSourceWindowTests.cpp', 'tests/native/AssistSourceWindowTests.vcxproj',
    'tests/native/AssistSourceInputTests.cpp', 'tests/native/AssistSourceInputTests.vcxproj',
    'tests/native/AssistSourceFramesTests.cpp', 'tests/native/AssistSourceFramesTests.vcxproj',
    'tests/native/AssistSourceCooldownsTests.cpp', 'tests/native/AssistSourceCooldownsTests.vcxproj',
    'tests/native/AssistSourceBuffsTests.cpp', 'tests/native/AssistSourceBuffsTests.vcxproj', 'tests/native/AssistSourceFrameFixture.h',
    'tests/native/AssistSourceHealthTextTests.cpp', 'tests/native/AssistSourceHealthTextTests.vcxproj',
    'tests/native/AssistSourceGraphicsTests.cpp', 'tests/native/AssistSourceGraphicsTests.vcxproj',
    'tests/native/AssistSourceBarsTests.cpp', 'tests/native/AssistSourceBarsTests.vcxproj',
    'tests/native/AssistSourceDamageTests.cpp', 'tests/native/AssistSourceDamageTests.vcxproj',
    'tests/native/AssistSourceTooltipsTests.cpp', 'tests/native/AssistSourceTooltipsTests.vcxproj',
    'tests/native/AssistSourceAutoCastTests.cpp', 'tests/native/AssistSourceAutoCastTests.vcxproj',
    'tests/native/AssistSourceCameraTests.cpp', 'tests/native/AssistSourceCameraTests.vcxproj',
    'tests/native/AssistSourceRuntimeTests.cpp', 'tests/native/AssistSourceRuntimeTests.vcxproj',
    'tests/native/AssistSourceBackendTests.cpp', 'tests/native/AssistSourceBackendTests.vcxproj',
    'tests/native/PlatformPlayerNameTests.vcxproj', 'tests/native/ConfigTests.cpp', 'tests/native/ConfigTests.vcxproj',
    'tests/native/ArchiveStormFixture.cpp', 'tests/native/ArchiveStormFixture.def', 'tests/native/ArchiveStormFixture.vcxproj',
    'tests/fixtures/legacy-resource-loader.mix',
    'tests/native/MemoryGuardIntegrationTests.cpp', 'tests/native/MemoryGuardIntegrationTests.vcxproj',
    'tests/native/MemoryGuardRuntimeTests.cpp', 'tests/native/MemoryGuardRuntimeTests.vcxproj',
    'tests/native/UnitInfoChatTests.cpp', 'tests/native/UnitInfoChatTests.vcxproj',
    'tests/native/HookThreadTests.cpp', 'tests/native/HookThreadTests.vcxproj',
    'tests/native/MapFileCaptureTests.cpp', 'tests/native/MapFileCaptureTests.vcxproj',
    'tests/native/ShowHpBarTests.cpp', 'tests/native/ShowHpBarTests.vcxproj',
    'tests/native/SmartCastTests.cpp', 'tests/native/SmartCastTests.vcxproj',
    'tests/native/ReplayTests.cpp', 'tests/native/ReplayTests.vcxproj',
    'tests/native/DeferredHelperTests.cpp', 'tests/native/DeferredHelperTests.vcxproj',
    'tests/native/HelperWindowFixerTests.cpp', 'tests/native/HelperWindowFixerTests.vcxproj',
    'tests/native/GameOptTests.cpp', 'tests/native/GameOptTests.vcxproj',
    'tests/native/JassDebugTests.cpp', 'tests/native/JassDebugTests.vcxproj',
    'plugin/StormBreaker/LICENSE.txt') | ForEach-Object { Get-Item -LiteralPath (Join-Path $sourceRoot $_) }
$files += foreach ($folder in $folders) {
    Get-ChildItem -LiteralPath (Join-Path $sourceRoot $folder) -Recurse -File | Where-Object {
        $rel = $_.FullName.Substring($sourceRoot.Length); $rel -notmatch '[\\/](\.git|\.vs|obj|bin|build|Release|Debug|x64|Win32)[\\/]' -and
        ($_.Extension -in $extensions -or $_.Name -match '^(LICENSE|COPYING|NOTICE|Makefile)(\..*)?$')
    }
}
# Embed translations, built-in Pan-CJK font, and minimal UI/indicator archives; keep legacy binaries local.
$files += Get-Item -LiteralPath (Join-Path $sourceRoot 'dllloader/dllloader/assets/Localisation.ini')
$files += Get-Item -LiteralPath (Join-Path $sourceRoot 'dllloader/dllloader/assets/SourceUiAssets.mpq')
$files += Get-Item -LiteralPath (Join-Path $sourceRoot 'dllloader/dllloader/assets/SourceIndicatorAssets.mpq')
$files += Get-Item -LiteralPath (Join-Path $sourceRoot 'dllloader/dllloader/assets/PanCjkFont.ttf')
$japiManifestPath = Join-Path $sourceRoot 'runtime/japi-2.0.9/JapiRuntime.json'
if (Test-Path -LiteralPath $japiManifestPath) {
    $files += Get-Item -LiteralPath $japiManifestPath
}
$files += Get-Item -LiteralPath (Join-Path $sourceRoot 'tests/native/AssistSourceUpgradedLayoutPlanTests.cpp')
$files += Get-Item -LiteralPath (Join-Path $sourceRoot 'tests/native/AssistSourceUpgradedLayoutPlanTests.vcxproj')
$files += Get-Item -LiteralPath (Join-Path $sourceRoot 'tests/fixtures/AssistUpgradedLayoutVectors.json')
$files += Get-Item -LiteralPath (Join-Path $sourceRoot 'tests/fixtures/AssistUpgradedResourceVectors.json')
$files += Get-Item -LiteralPath (Join-Path $sourceRoot 'tests/fixtures/AssistInfoLayoutVectors.json')
$files += Get-Item -LiteralPath (Join-Path $sourceRoot 'tests/native/AssistSourceRangesTests.cpp')
$files += Get-Item -LiteralPath (Join-Path $sourceRoot 'tests/native/AssistSourceRangesTests.vcxproj')
$files += Get-Item -LiteralPath (Join-Path $sourceRoot 'tests/native/AssistSourceRangeQueriesTests.cpp')
$files += Get-Item -LiteralPath (Join-Path $sourceRoot 'tests/native/AssistSourceRangeQueriesTests.vcxproj')
$files += Get-Item -LiteralPath (Join-Path $sourceRoot 'tests/native/AssistSourceDecalsTests.cpp')
$files += Get-Item -LiteralPath (Join-Path $sourceRoot 'tests/native/AssistSourceDecalsTests.vcxproj')
$files += Get-Item -LiteralPath (Join-Path $sourceRoot 'tests/native/AssistSourceIndicatorAssetsTests.cpp')
$files += Get-Item -LiteralPath (Join-Path $sourceRoot 'tests/native/AssistSourceIndicatorAssetsTests.vcxproj')
$files += Get-Item -LiteralPath (Join-Path $sourceRoot 'tests/native/AssistSourceSpriteAssetsTests.cpp')
$files += Get-Item -LiteralPath (Join-Path $sourceRoot 'tests/native/AssistSourceSpriteAssetsTests.vcxproj')
$files += Get-Item -LiteralPath (Join-Path $sourceRoot 'tests/native/AssistSourceSpritesTests.cpp')
$files += Get-Item -LiteralPath (Join-Path $sourceRoot 'tests/native/AssistSourceSpritesTests.vcxproj')
$files += Get-Item -LiteralPath (Join-Path $sourceRoot 'tests/native/AssistSourceSpriteFixture.h')
foreach ($extra in @(
    'tests/native/AssistSourceAutoCastFixture.inl',
    'tests/native/AssistSourceFontDefaultProbe.inl',
    'tests/native/AssistSourceInterfaceFixture.inl',
    'tests/native/AssistSourceInterfaceProbes.inl',
    'tests/native/ConfigArchiveTests.inl',
    'tests/native/PlatformPlayerNameSimTests.inl',
    'tests/native/FeatureConsolidationTests.cpp',
    'tests/native/FeatureConsolidationTests.vcxproj',
    'tests/native/FullScreenSwitcherTests.cpp',
    'tests/native/FullScreenSwitcherTests.vcxproj',
    'tests/native/TradeDisplayTests.cpp',
    'tests/native/TradeDisplayTests.vcxproj',
    'tests/native/UnitInfoTests.cpp',
    'tests/native/UnitInfoTests.vcxproj',
    'tests/native/LanBroadcastTests.cpp',
    'tests/native/LanBroadcastTests.vcxproj',
    'tests/native/OpenDzApiTests.inl',
    'tests/native/PortFixJassApiTests.inl',
    'tests/native/PortFixKkapiTests.inl',
    'tests/native/PortFixLuaTests.inl',
    'tests/native/PortFixYdbaseTests.inl',
    'tests/native/PropertyTests.vcxproj',
    'tests/native/PropertyTests.cpp',
    'tests/native/PropertyTestFramework.h',
    'tests/native/PropertyTestsCore.inl',
    'tests/native/PropertyTestsRuntime.inl',
    'scripts/Write-Sfz1Stage.ps1'
)) {
    $files += Get-Item -LiteralPath (Join-Path $sourceRoot $extra)
}
$resolvedDest = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Destination)
$destParent = Split-Path -Parent $resolvedDest
if ($destParent -and -not (Test-Path -LiteralPath $destParent)) {
    New-Item -ItemType Directory -Path $destParent -Force | Out-Null
}
$tempZip = "$resolvedDest.tmp-$PID-$([Guid]::NewGuid().ToString('N'))"
$archive = $null
try {
    $archive = [System.IO.Compression.ZipFile]::Open($tempZip, [System.IO.Compression.ZipArchiveMode]::Create)
    foreach ($file in ($files | Sort-Object FullName -Unique)) {
        $relative = $file.FullName.Substring($sourceRoot.Length + 1).Replace('\', '/')
        [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $file.FullName, $relative,
            [System.IO.Compression.CompressionLevel]::Optimal) | Out-Null
    }
    $archive.Dispose()
    $archive = $null
    Move-Item -LiteralPath $tempZip -Destination $resolvedDest -Force
} finally {
    if ($null -ne $archive) { $archive.Dispose() }
    if (Test-Path -LiteralPath $tempZip) { Remove-Item -LiteralPath $tempZip -Force -ErrorAction SilentlyContinue }
}
