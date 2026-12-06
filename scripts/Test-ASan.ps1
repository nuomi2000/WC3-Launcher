# Builds and runs the native test suite with AddressSanitizer (/fsanitize=address) and
# asynchronous exception unwinding (/EHa). One-off hardening pass; mirrors test.ps1 invocation.
# Outputs land in artifacts/asan/<project>/ so regular test outputs are untouched.
param(
    [switch]$RequireGameDll
)
. "$PSScriptRoot/Toolchain.ps1"
. "$PSScriptRoot/JapiCompatibility.ps1"
Assert-CompatibleJapi -Directory (Get-JapiRuntimeRoot)
$gameDllPath = Join-Path $WorkspaceRoot 'plugin/Game.dll'
$hasGameDll = Test-Path -LiteralPath $gameDllPath -PathType Leaf
if ($RequireGameDll -and -not $hasGameDll) {
    throw "Required Warcraft III 1.27a binary not found: $gameDllPath (-RequireGameDll was specified)."
}
if (-not $hasGameDll) {
    Write-Host "[Test-ASan.ps1] Notice: '$gameDllPath' not found. Skipping native binary-signature tests that inspect local 1.27a plugin/Game.dll; all Game.dll-independent ASan tests and CLI parity/simulation modes will still run. Pass -RequireGameDll to enforce."
}
$msbuild = Get-MSBuild
$asanRoot = Join-Path $WorkspaceRoot 'artifacts/asan'
# MSBuild's up-to-date check cannot see _CL_ changes; always start from a clean slate.
if (Test-Path -LiteralPath $asanRoot) { Remove-Item -LiteralPath $asanRoot -Recurse -Force }
New-Item -ItemType Directory -Force $asanRoot | Out-Null

& "$PSScriptRoot/Build-MapArchive.ps1" -Configuration Release
$mapNativeDll = Join-Path $WorkspaceRoot 'artifacts/map-native/Win32/Release/MapArchiveNative.dll'

$managedFixtureDir = Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows'
$assistBatchPairs = @(
    @('--camera-settings-parity', 'wfe-camera-parity.json'),
    @('--camera-defaults-settings-parity', 'wfe-camera-defaults-parity.json'),
    @('--quick-chat-boundary', 'wfe-quick-chat-boundary.json'),
    @('--quick-chat-settings-parity', 'wfe-quick-chat-parity.json'),
    @('--utility-settings-parity', 'wfe-utility-parity.json'),
    @('--interface-settings-parity', 'wfe-interface-parity.json'),
    @('--upgraded-interface-settings-parity', 'wfe-upgraded-interface-parity.json'),
    @('--enforce-hotkeys-settings-parity', 'wfe-enforce-hotkeys-parity.json'),
    @('--profile-export-settings-parity', 'wfe-profile-export-parity.json'),
    @('--cursor-settings-parity', 'wfe-cursor-parity.json'),
    @('--hud-settings-parity', 'wfe-hud-parity.json'),
    @('--hud-elements-settings-parity', 'wfe-hud-elements-parity.json'),
    @('--hero-bar-settings-parity', 'wfe-hero-bar-parity.json'),
    @('--hud-controls-settings-parity', 'wfe-hud-controls-parity.json'),
    @('--hud-panels-settings-parity', 'wfe-hud-panels-parity.json'),
    @('--black-bars-settings-parity', 'wfe-black-bars-parity.json'),
    @('--info-bar-settings-parity', 'wfe-info-bar-parity.json'),
    @('--command-ui-settings-parity', 'wfe-command-ui-parity.json'),
    @('--board-ui-settings-parity', 'wfe-board-ui-parity.json'),
    @('--range-settings-parity', 'wfe-range-parity.json'),
    @('--ally-ability-settings-parity', 'wfe-ally-ability-parity.json'),
    @('--replay-ui-settings-parity', 'wfe-replay-ui-parity.json'),
    @('--buff-settings-parity', 'wfe-buff-parity.json'),
    @('--graphics-settings-parity', 'wfe-graphics-parity.json'),
    @('--unit-settings-parity', 'wfe-unit-parity.json'),
    @('--hero-settings-parity', 'wfe-hero-parity.json'),
    @('--mouse-settings-parity', 'wfe-mouse-parity.json'),
    @('--command-settings-parity', 'wfe-command-parity.json'),
    @('--bars-settings-parity', 'wfe-bars-parity.json'),
    @('--settings-parity', 'wfe-parity.json')
)
$requiredParityFixtures = @(
    'wfe-graphics-request.bin',
    'shared-feature-config.json',
    'shared-chat-config.json',
    'hotkey-parity.json'
) + ($assistBatchPairs | ForEach-Object { $_[1] })
$regressionTestsDll = Join-Path $managedFixtureDir 'RegressionTests.dll'

$missingBeforeGen = @($requiredParityFixtures | Where-Object { -not (Test-Path -LiteralPath (Join-Path $managedFixtureDir $_)) })
if ($missingBeforeGen.Count -gt 0 -or -not (Test-Path -LiteralPath $regressionTestsDll)) {
    Write-Host "== Generating managed parity fixtures via RegressionTests.csproj (missing $($missingBeforeGen.Count) fixture(s)) =="
    Push-Location $WorkspaceRoot
    try {
        Invoke-Checked (Get-DotNet) @('run', '--project', 'tests/managed/RegressionTests.csproj', '-c', 'Release', '--nologo', '-p:SkipMapArchiveBuild=true')
    } finally {
        Pop-Location
    }
}
$missingAfterGen = @($requiredParityFixtures | Where-Object { -not (Test-Path -LiteralPath (Join-Path $managedFixtureDir $_)) })
if ($missingAfterGen.Count -gt 0) {
    throw "Missing managed parity fixture(s) under $managedFixtureDir after running RegressionTests.csproj: $($missingAfterGen -join ', ')"
}
if (-not (Test-Path -LiteralPath $regressionTestsDll)) {
    throw "Missing RegressionTests.dll at $regressionTestsDll after running RegressionTests.csproj."
}

# MSVC 14.44 ships only the dynamic ASan runtime; the EnableASAN targets still ask /MT
# projects for the removed LIBVCASAN.lib, so inject the flags and libraries directly.
# _CL_/_LINK_ append after the project's own flags, so /EHa overrides /EHs[c] (last wins).
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$installation = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if ([string]::IsNullOrWhiteSpace($installation)) { throw 'Visual Studio VC++ x86/x64 toolset not found via vswhere.' }
$toolset = Get-ChildItem "$installation\VC\Tools\MSVC" -Directory -ErrorAction SilentlyContinue |
    Where-Object { $_ -and $_.Name -match '^\d+(\.\d+)+$' } |
    Sort-Object { [version]$_.Name } |
    Select-Object -Last 1
if (-not $toolset) { throw "No valid MSVC toolset directory found under $installation\VC\Tools\MSVC" }
# cl 19.44 object files carry /INFERASANLIBS directives that pick the right clang_rt
# libraries themselves; only incremental linking must be turned off.
# 14.44 ships the ASan reporting glue only for the DLL CRT (vcasan.lib; libvcasan.lib was
# removed), so the sanitizer pass forces /MD — appended flags win over the projects' /MT —
# and excludes the static-CRT default libs left behind by the original /MT objects.
$origPath = $env:PATH
$hadAsanOptions = Test-Path Env:ASAN_OPTIONS
$origAsanOptions = $env:ASAN_OPTIONS
$rebuiltDeps = $false
$depProjects = @(
    (Join-Path $WorkspaceRoot 'plugin/StormBreakerIntegrated/StormBreakerIntegrated.vcxproj'),
    (Join-Path $WorkspaceRoot 'dllloader/dllloader/PlatformPlayerName.vcxproj')
)
try {
    $env:_CL_ = '/MD /EHa /fsanitize=address /Zi'
    $env:_LINK_ = "/LIBPATH:`"$($toolset.FullName)\lib\x86`" /INCREMENTAL:NO /NODEFAULTLIB:libcmt.lib /NODEFAULTLIB:libvcasan.lib"
    try {
        foreach ($depProj in $depProjects) {
            $rebuiltDeps = $true
            Invoke-Checked $msbuild @($depProj, '/t:Rebuild', '/p:Configuration=Release', '/p:Platform=Win32',
                '/p:WholeProgramOptimization=false', '/p:LinkIncremental=false', '/v:minimal', '/nologo')
        }

        $stormFixtureOut = Join-Path $asanRoot 'native'
        Invoke-Checked $msbuild @((Join-Path $WorkspaceRoot 'tests/native/ArchiveStormFixture.vcxproj'),
            '/p:Configuration=Release', '/p:Platform=Win32',
            "/p:OutDir=$stormFixtureOut/", "/p:IntDir=$stormFixtureOut/obj/",
            '/p:WholeProgramOptimization=false', '/p:LinkIncremental=false', '/v:minimal', '/nologo')
        Copy-Item -LiteralPath $mapNativeDll -Destination (Join-Path $stormFixtureOut 'MapArchiveNative.dll') -Force

        $projects = Get-ChildItem (Join-Path $WorkspaceRoot 'tests/native') -Filter *.vcxproj |
            Where-Object { $_.Name -ne 'ArchiveStormFixture.vcxproj' }
        foreach ($project in $projects) {
            $out = Join-Path $asanRoot $project.BaseName
            Invoke-Checked $msbuild @($project.FullName, '/p:Configuration=Release', '/p:Platform=Win32',
                "/p:OutDir=$out/", "/p:IntDir=$out/obj/",
                '/p:WholeProgramOptimization=false', '/p:LinkIncremental=false', '/v:minimal', '/nologo')
        }
    } finally {
        Remove-Item Env:_CL_ -ErrorAction SilentlyContinue
        Remove-Item Env:_LINK_ -ErrorAction SilentlyContinue
    }

    $configTestDir = Join-Path $asanRoot 'ConfigTests'
    if (Test-Path -LiteralPath $configTestDir) {
        Copy-Item -LiteralPath (Join-Path $stormFixtureOut 'STORM.dll') -Destination (Join-Path $configTestDir 'STORM.dll') -Force
        Copy-Item -LiteralPath (Join-Path $WorkspaceRoot 'tests/fixtures/legacy-resource-loader.mix') -Destination (Join-Path $configTestDir 'legacy-resource-loader.mix') -Force
        Copy-Item -LiteralPath $mapNativeDll -Destination (Join-Path $configTestDir 'MapArchiveNative.dll') -Force
    }

    # The dynamic ASan runtime ships with the selected MSVC toolset; make it findable for /MD test builds.
    $asanBin = Join-Path $toolset.FullName 'bin\Hostx86\x86'
    if (Test-Path -LiteralPath $asanBin) { $env:PATH = "$asanBin;$env:PATH" }
    $env:ASAN_OPTIONS = 'halt_on_error=1:abort_on_error=0'

    $cameraNativeIni = Join-Path $managedFixtureDir 'wfe-camera-defaults-parity.json.native.ini'
    if (Test-Path -LiteralPath $cameraNativeIni) { Remove-Item -LiteralPath $cameraNativeIni -Force }

    $gameDllAlwaysRequiredExes = [System.Collections.Generic.HashSet[string]]::new([System.StringComparer]::OrdinalIgnoreCase)
    foreach ($reqExe in @(
        'AssistSourceAllyAbilitiesTests.exe',
        'AssistSourceAutoCastTests.exe',
        'AssistSourceBackendTests.exe',
        'AssistSourceBarsTests.exe',
        'AssistSourceBuffsTests.exe',
        'AssistSourceCameraTests.exe',
        'AssistSourceCooldownsTests.exe',
        'AssistSourceCursorTests.exe',
        'AssistSourceDamageTests.exe',
        'AssistSourceDecalsTests.exe',
        'AssistSourceFastMenuTests.exe',
        'AssistSourceFontTests.exe',
        'AssistSourceFramesTests.exe',
        'AssistSourceGraphicsTests.exe',
        'AssistSourceHealthTextTests.exe',
        'AssistSourceInfoBindingsTests.exe',
        'AssistSourceInputTests.exe',
        'AssistSourceInterfaceControlsTests.exe',
        'AssistSourceInterfaceTests.exe',
        'AssistSourcePatchesTests.exe',
        'AssistSourceRangeQueriesTests.exe',
        'AssistSourceRangesTests.exe',
        'AssistSourceSpritesTests.exe',
        'AssistSourceTooltipsTests.exe',
        'AssistSourceUtilitiesTests.exe',
        'AssistSourceWindowTests.exe',
        'MapRevealTests.exe',
        'SmartCastTests.exe'
    )) {
        [void]$gameDllAlwaysRequiredExes.Add($reqExe)
    }
    $skippedGameDllTests = [System.Collections.Generic.List[string]]::new()
    $executedCount = 0
    $failed = @()
    foreach ($exe in Get-ChildItem $asanRoot -Recurse -Filter *.exe) {
        if ($exe.Name -eq 'STORM.exe') { continue }
        if (-not $hasGameDll -and $gameDllAlwaysRequiredExes.Contains($exe.Name)) {
            $skippedGameDllTests.Add($exe.Name)
            Write-Host "== ASan skip (requires local 1.27a plugin/Game.dll): $($exe.Name) =="
            continue
        }
        $invocations = @( ,@() )
        if ($exe.Name -eq 'AssistSourceInfoLayoutPlanTests.exe') {
            $invocations = @( ,@((Join-Path $WorkspaceRoot 'tests/fixtures/AssistInfoLayoutVectors.json')) )
        } elseif ($exe.Name -eq 'AssistSourceUpgradedLayoutPlanTests.exe') {
            $invocations = @( ,@((Join-Path $WorkspaceRoot 'tests/fixtures/AssistUpgradedLayoutVectors.json')) )
        } elseif ($exe.Name -eq 'AssistSourceGraphicsTests.exe') {
            $gfxReq = Join-Path $managedFixtureDir 'wfe-graphics-request.bin'
            if (-not (Test-Path -LiteralPath $gfxReq)) { throw "Missing parity fixture: $gfxReq" }
            $invocations = @( ,@('--managed-graphics-request', $gfxReq) )
        } elseif ($exe.Name -eq 'ConfigTests.exe') {
            if (-not $hasGameDll) {
                $invocations = @()
                $skippedGameDllTests.Add('ConfigTests.exe (default Game.dll check)')
                Write-Host "== ASan skip (requires local 1.27a plugin/Game.dll): ConfigTests.exe (default invocation) =="
            }
            $invocations += ,@('--archive-lifetime')
            foreach ($cfgPair in @(
                @('--shared-parity', 'shared-feature-config.json'),
                @('--shared-chat-parity', 'shared-chat-config.json'),
                @('--hotkey-parity', 'hotkey-parity.json')
            )) {
                $p = Join-Path $managedFixtureDir $cfgPair[1]
                if (-not (Test-Path -LiteralPath $p)) { throw "Missing ConfigTests parity fixture: $p" }
                $invocations += ,@($cfgPair[0], $p)
            }
        } elseif ($exe.Name -eq 'AssistIntegrationTests.exe') {
            $batchArgs = [System.Collections.Generic.List[string]]::new()
            $batchArgs.Add('--batch')
            foreach ($pair in $assistBatchPairs) {
                $p = Join-Path $managedFixtureDir $pair[1]
                if (-not (Test-Path -LiteralPath $p)) { throw "Missing AssistIntegrationTests parity fixture: $p" }
                $batchArgs.Add($pair[0])
                $batchArgs.Add($p)
            }
            $invocations += ,@($batchArgs.ToArray())
        } elseif ($exe.Name -eq 'AssistSourceBackendTests.exe') {
            $invocations += ,@('--prior-pause-hook')
            $invocations += ,@('--unknown-pause-hook')
            $invocations += ,@('--default-settings')
        } elseif ($exe.Name -eq 'PlatformPlayerNameTests.exe') {
            if (-not $hasGameDll) {
                $invocations = @()
                $skippedGameDllTests.Add('PlatformPlayerNameTests.exe (default Game.dll check)')
                Write-Host "== ASan skip (requires local 1.27a plugin/Game.dll): PlatformPlayerNameTests.exe (default invocation) =="
            }
            foreach ($flag in @(
                '--local-values',
                '--local-values-with-name',
                '--platform-disabled',
                '--editable-fixed',
                '--editable-random',
                '--editable-original',
                '--legacy-platform-missing',
                '--legacy-billing',
                '--legacy-billing-filter',
                '--legacy-billing-disabled',
                '--legacy-billing-no-name'
            )) {
                $invocations += ,@($flag)
            }
        }
        Push-Location $exe.DirectoryName
        try {
            foreach ($testArgs in $invocations) {
                $argLabel = if ($testArgs.Count -gt 0) { ' ' + ($testArgs -join ' ') } else { '' }
                Write-Host "== ASan run: $($exe.Name)$argLabel =="
                & $exe.FullName @testArgs
                $executedCount++
                if ($LASTEXITCODE -ne 0) { $failed += "$($exe.Name)$argLabel (exit $LASTEXITCODE)" }
            }
        } finally { Pop-Location }
    }
    if ($failed.Count) { throw "ASan native test failures: $($failed -join ', ')" }

    if (-not (Test-Path -LiteralPath $cameraNativeIni)) {
        throw "ASan AssistIntegrationTests did not produce expected native camera profile output: $cameraNativeIni"
    }
    $asanWfeDir = Join-Path $asanRoot 'AssistIntegrationTests'
    Write-Host "== Managed roundtrip readback: RegressionTests.dll --wfe-camera-native-profile =="
    Push-Location $asanWfeDir
    try {
        Invoke-Checked (Get-DotNet) @($regressionTestsDll, '--wfe-camera-native-profile')
    } finally { Pop-Location }

    if ($skippedGameDllTests.Count -gt 0) {
        Write-Host ("ASan+/EHa native test run completed without plugin/Game.dll: {0} invocation(s) + camera profile readback green; skipped {1} Game.dll-dependent target(s): {2}" -f $executedCount, $skippedGameDllTests.Count, ($skippedGameDllTests -join ', '))
    } else {
        Write-Host "ASan+/EHa native test run completed: $((Get-ChildItem $asanRoot -Recurse -Filter *.exe).Count) executables + 34 parity fixtures + camera profile readback green."
    }
} finally {
    $env:PATH = $origPath
    if ($hadAsanOptions) {
        $env:ASAN_OPTIONS = $origAsanOptions
    } else {
        Remove-Item Env:ASAN_OPTIONS -ErrorAction SilentlyContinue
    }
    if ($rebuiltDeps) {
        foreach ($depProj in $depProjects) {
            Invoke-Checked $msbuild @($depProj, '/t:Rebuild', '/p:Configuration=Release', '/p:Platform=Win32', '/v:minimal', '/nologo')
        }
    }
}
