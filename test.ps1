param(
    [switch]$RequireGameDll
)
. "$PSScriptRoot/scripts/Toolchain.ps1"
. "$PSScriptRoot/scripts/JapiCompatibility.ps1"
Assert-CompatibleJapi -Directory (Get-JapiRuntimeRoot)

$gameDllPath = Join-Path $WorkspaceRoot 'plugin/Game.dll'
$hasGameDll = Test-Path -LiteralPath $gameDllPath -PathType Leaf
if ($RequireGameDll -and -not $hasGameDll) {
    throw "Required Warcraft III 1.27a binary not found: $gameDllPath (-RequireGameDll was specified)."
}
if (-not $hasGameDll) {
    Write-Host "[test.ps1] Notice: '$gameDllPath' not found. Native binary-signature tests that inspect local 1.27a plugin/Game.dll will be skipped; all Game.dll-independent native tests, CLI parity/simulation modes, managed regression tests, and bidirectional JSONL parity checks will still run. Pass -RequireGameDll to enforce a full local run."
}
$skippedGameDllTests = [System.Collections.Generic.List[string]]::new()

function Invoke-NativeBatch {
    param(
        [Parameter(Mandatory)][array]$Specs,
        [bool]$AllowSkipGameDll = $false,
        [System.Collections.Generic.List[string]]$SkippedList = $null
    )
    $activeSpecs = @()
    foreach ($spec in $Specs) {
        $needsGameDll = $spec.ContainsKey('RequiresGameDll') -and [bool]$spec['RequiresGameDll']
        if ($needsGameDll -and $AllowSkipGameDll) {
            if ($null -ne $SkippedList) {
                $exeName = [IO.Path]::GetFileName([string]$spec['Exe'])
                $argSuffix = if ($spec.ContainsKey('Args') -and @($spec['Args']).Count -gt 0) { ' ' + (@($spec['Args']) -join ' ') } else { '' }
                $SkippedList.Add("$exeName$argSuffix")
            }
            continue
        }
        $activeSpecs += $spec
    }
    if ($activeSpecs.Count -eq 0) { return }
    $running = @()
    $failures = @()
    try {
        foreach ($spec in $activeSpecs) {
            $dirVal = if ($spec.ContainsKey('Dir')) { $spec['Dir'] } else { $null }
            $exeVal = $spec['Exe']
            $argsVal = if ($spec.ContainsKey('Args')) { @($spec['Args']) } else { @() }
            $workDir = if ($dirVal) { Join-Path $WorkspaceRoot $dirVal } else { $WorkspaceRoot }
            $exePath = if ([IO.Path]::IsPathRooted($exeVal)) { $exeVal } else { Join-Path $workDir $exeVal }
            $psi = New-Object System.Diagnostics.ProcessStartInfo
            $psi.FileName = $exePath
            $psi.WorkingDirectory = $workDir
            $psi.UseShellExecute = $false
            $psi.RedirectStandardOutput = $true
            $psi.RedirectStandardError = $true
            $psi.StandardOutputEncoding = [System.Text.Encoding]::UTF8
            $psi.StandardErrorEncoding = [System.Text.Encoding]::UTF8
            if (@($argsVal).Count -gt 0) {
                $escaped = @($argsVal) | ForEach-Object {
                    $s = [string]$_
                    if ($s.Length -eq 0) {
                        '""'
                    } elseif ($s -match '[\s"]') {
                        $q = [regex]::Replace($s, '(\\*)"', '$1$1\"')
                        $q = [regex]::Replace($q, '(\\+)$', '$1$1')
                        '"' + $q + '"'
                    } else {
                        $s
                    }
                }
                $psi.Arguments = ($escaped -join ' ')
            }
            $proc = New-Object System.Diagnostics.Process
            $proc.StartInfo = $psi
            [void]$proc.Start()
            $running += [PSCustomObject]@{
                Exe = $exeVal
                Args = $argsVal
                Process = $proc
                OutTask = $proc.StandardOutput.ReadToEndAsync()
                ErrTask = $proc.StandardError.ReadToEndAsync()
            }
        }
        foreach ($item in $running) {
            $item.Process.WaitForExit()
            $out = $item.OutTask.GetAwaiter().GetResult()
            $err = $item.ErrTask.GetAwaiter().GetResult()
            if ($out) { [Console]::Out.Write($out) }
            if ($err) { [Console]::Error.Write($err) }
            $exitCode = $item.Process.ExitCode
            if ($exitCode -ne 0) {
                $failures += "Command failed ($exitCode): $($item.Exe) $($item.Args -join ' ')"
            }
        }
    } finally {
        foreach ($item in $running) {
            try {
                if (-not $item.Process.HasExited) {
                    try { $item.Process.Kill($true) } catch { try { $item.Process.Kill() } catch {} }
                    try { [void]$item.Process.WaitForExit(5000) } catch {}
                }
            } catch {}
            try { $item.Process.Dispose() } catch {}
        }
    }
    if ($failures.Count -gt 0) {
        throw ($failures -join [Environment]::NewLine)
    }
}

Push-Location $WorkspaceRoot
try {
    Invoke-Checked (Get-MSBuild) @('tests/native/NativeTests.proj', '/m', '/p:MultiProcessorCompilation=true', '/v:minimal', '/nologo')
    Invoke-NativeBatch -AllowSkipGameDll:(-not $hasGameDll) -SkippedList $skippedGameDllTests -Specs @(
        @{ Exe = 'artifacts/tests/hot-settings/HotSettingsTests.exe' },
        @{ Exe = 'artifacts/tests/feature-consolidation/FeatureConsolidationTests.exe' },
        @{ Exe = 'artifacts/tests/game-window-controls/GameWindowControlsTests.exe' },
        @{ Exe = 'artifacts/tests/helper-window-fixer/HelperWindowFixerTests.exe' },
        @{ Exe = 'artifacts/tests/wfe-source-config/AssistSourceConfigTests.exe' },
        @{ Dir = 'artifacts/tests/wfe-source-info-bindings'; Exe = 'AssistSourceInfoBindingsTests.exe'; RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/wfe-source-font'; Exe = 'AssistSourceFontTests.exe'; RequiresGameDll = $true },
        @{ Exe = 'artifacts/tests/wfe-source-info-layout-plan/AssistSourceInfoLayoutPlanTests.exe'; Args = @((Join-Path $WorkspaceRoot 'tests/fixtures/AssistInfoLayoutVectors.json')) },
        @{ Exe = 'artifacts/tests/wfe-upgraded-layout-plan/AssistSourceUpgradedLayoutPlanTests.exe'; Args = @((Join-Path $WorkspaceRoot 'tests/fixtures/AssistUpgradedLayoutVectors.json')) },
        @{ Dir = 'artifacts/tests/wfe-source-range-queries'; Exe = 'AssistSourceRangeQueriesTests.exe'; RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/wfe-source-ranges'; Exe = 'AssistSourceRangesTests.exe'; RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/wfe-source-decals'; Exe = 'AssistSourceDecalsTests.exe'; RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/wfe-source-ally-abilities'; Exe = 'AssistSourceAllyAbilitiesTests.exe'; RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/wfe-source-aspect-ratio'; Exe = 'AssistSourceAspectRatioTests.exe' },
        @{ Dir = 'artifacts/tests/wfe-source-cursor'; Exe = 'AssistSourceCursorTests.exe'; RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/wfe-source-interface-controls'; Exe = 'AssistSourceInterfaceControlsTests.exe'; RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/wfe-source-interface'; Exe = 'AssistSourceInterfaceTests.exe'; RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/wfe-source-upgraded-runtime'; Exe = 'AssistSourceUpgradedRuntimeTests.exe' },
        @{ Exe = 'artifacts/tests/wfe-wide-screen/AssistWideScreenTests.exe' },
        @{ Exe = 'artifacts/tests/pbt/PropertyTests.exe' }
    )
    & "$PSScriptRoot/scripts/Build-MapArchive.ps1" -Configuration Release
    $regArgs = @('run', '--project', 'tests/managed/RegressionTests.csproj', '-c', 'Release', '--nologo', '-p:SkipMapArchiveBuild=true')
    Invoke-Checked (Get-DotNet) $regArgs
    Copy-Item -LiteralPath 'tests/fixtures/legacy-resource-loader.mix' -Destination 'artifacts/tests/native/legacy-resource-loader.mix' -Force
    Copy-Item -LiteralPath 'artifacts/map-native/Win32/Release/MapArchiveNative.dll' -Destination 'artifacts/tests/native/MapArchiveNative.dll' -Force
    Invoke-NativeBatch -AllowSkipGameDll:(-not $hasGameDll) -SkippedList $skippedGameDllTests -Specs @(
        @{ Dir = 'artifacts/tests/wfe-source-menu'; Exe = 'AssistSourceFastMenuTests.exe'; RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/wfe-source-patches'; Exe = 'AssistSourcePatchesTests.exe'; RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/wfe-source-camera'; Exe = 'AssistSourceCameraTests.exe'; RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/wfe-source-utilities'; Exe = 'AssistSourceUtilitiesTests.exe'; RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/wfe-source-window'; Exe = 'AssistSourceWindowTests.exe'; RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/wfe-source-input'; Exe = 'AssistSourceInputTests.exe'; RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/wfe-indicator-assets'; Exe = 'AssistSourceIndicatorAssetsTests.exe' },
        @{ Dir = 'artifacts/tests/wfe-sprite-assets'; Exe = 'AssistSourceSpriteAssetsTests.exe' },
        @{ Dir = 'artifacts/tests/wfe-source-sprites'; Exe = 'AssistSourceSpritesTests.exe'; RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/wfe-source-frames'; Exe = 'AssistSourceFramesTests.exe'; RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/wfe-source-cooldowns'; Exe = 'AssistSourceCooldownsTests.exe'; RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/wfe-source-buffs'; Exe = 'AssistSourceBuffsTests.exe'; RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/wfe-source-health-text'; Exe = 'AssistSourceHealthTextTests.exe'; RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/wfe-source-graphics'; Exe = 'AssistSourceGraphicsTests.exe'; Args = @('--managed-graphics-request', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-graphics-request.bin')); RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/wfe-source-bars'; Exe = 'AssistSourceBarsTests.exe'; RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/wfe-source-damage'; Exe = 'AssistSourceDamageTests.exe'; RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/wfe-source-tooltips'; Exe = 'AssistSourceTooltipsTests.exe'; RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/wfe-source-autocast'; Exe = 'AssistSourceAutoCastTests.exe'; RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/wfe-source-runtime'; Exe = 'AssistSourceRuntimeTests.exe' },
        @{ Dir = 'artifacts/tests/wfe-source-backend'; Exe = 'AssistSourceBackendTests.exe'; RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/wfe-source-backend'; Exe = 'AssistSourceBackendTests.exe'; Args = @('--prior-pause-hook'); RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/wfe-source-backend'; Exe = 'AssistSourceBackendTests.exe'; Args = @('--unknown-pause-hook'); RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/wfe-source-backend'; Exe = 'AssistSourceBackendTests.exe'; Args = @('--default-settings'); RequiresGameDll = $true },
        @{ Exe = 'artifacts/tests/native/ConfigTests.exe'; Args = @('--shared-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/shared-feature-config.json')) },
        @{ Exe = 'artifacts/tests/native/ConfigTests.exe'; Args = @('--shared-chat-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/shared-chat-config.json')) },
        @{ Dir = 'artifacts/tests/stormbreaker'; Exe = 'MemoryGuardIntegrationTests.exe' },
        @{ Exe = 'artifacts/tests/stormbreaker-runtime/MemoryGuardRuntimeTests.exe' },
        @{ Dir = 'artifacts/tests/hook-threads'; Exe = 'HookThreadTests.exe' },
        @{ Dir = 'artifacts/tests/showhp'; Exe = 'ShowHpBarTests.exe' },
        @{ Exe = 'artifacts/tests/replay/ReplayTests.exe' },
        @{ Exe = 'artifacts/tests/helper-deferred/DeferredHelperTests.exe' },
        @{ Dir = 'artifacts/tests/trade'; Exe = 'TradeDisplayTests.exe' },
        @{ Dir = 'artifacts/tests/mapreveal'; Exe = 'MapRevealTests.exe'; RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/fullscreen'; Exe = 'FullScreenSwitcherTests.exe' },
        @{ Dir = 'artifacts/tests/jassdebug'; Exe = 'JassDebugTests.exe' },
        @{ Dir = 'artifacts/tests/unitinfo'; Exe = 'UnitInfoTests.exe' },
        @{ Exe = 'artifacts/tests/unit-info-chat/UnitInfoChatTests.exe' },
        @{ Dir = 'artifacts/tests/smartcast'; Exe = 'SmartCastTests.exe'; RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/wfe-source-input-routing'; Exe = 'AssistSourceInputRoutingTests.exe' },
        @{ Dir = 'artifacts/tests/helper'; Exe = 'GameOptTests.exe' },
        @{ Dir = 'artifacts/tests/map-capture'; Exe = 'MapFileCaptureTests.exe' },
        @{ Exe = 'artifacts/tests/lan-broadcast/LanBroadcastTests.exe' },
        @{ Dir = 'artifacts/tests/platform-name'; Exe = 'PlatformPlayerNameTests.exe'; RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/platform-name'; Exe = 'PlatformPlayerNameTests.exe'; Args = @('--local-values') },
        @{ Dir = 'artifacts/tests/platform-name'; Exe = 'PlatformPlayerNameTests.exe'; Args = @('--local-values-with-name') },
        @{ Dir = 'artifacts/tests/platform-name'; Exe = 'PlatformPlayerNameTests.exe'; Args = @('--platform-disabled') },
        @{ Dir = 'artifacts/tests/platform-name'; Exe = 'PlatformPlayerNameTests.exe'; Args = @('--editable-fixed') },
        @{ Dir = 'artifacts/tests/platform-name'; Exe = 'PlatformPlayerNameTests.exe'; Args = @('--editable-random') },
        @{ Dir = 'artifacts/tests/platform-name'; Exe = 'PlatformPlayerNameTests.exe'; Args = @('--editable-original') },
        @{ Dir = 'artifacts/tests/platform-name'; Exe = 'PlatformPlayerNameTests.exe'; Args = @('--legacy-platform-missing') },
        @{ Dir = 'artifacts/tests/platform-name'; Exe = 'PlatformPlayerNameTests.exe'; Args = @('--legacy-billing') },
        @{ Dir = 'artifacts/tests/platform-name'; Exe = 'PlatformPlayerNameTests.exe'; Args = @('--legacy-billing-filter') },
        @{ Dir = 'artifacts/tests/platform-name'; Exe = 'PlatformPlayerNameTests.exe'; Args = @('--legacy-billing-disabled') },
        @{ Dir = 'artifacts/tests/platform-name'; Exe = 'PlatformPlayerNameTests.exe'; Args = @('--legacy-billing-no-name') },
        @{ Dir = 'artifacts/tests/wfe'; Exe = 'AssistIntegrationTests.exe' },
        @{ Dir = 'artifacts/tests/wfe'; Exe = 'AssistIntegrationTests.exe'; Args = @('--batch',
            '--camera-settings-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-camera-parity.json'),
            '--camera-defaults-settings-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-camera-defaults-parity.json'),
            '--quick-chat-boundary', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-quick-chat-boundary.json'),
            '--quick-chat-settings-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-quick-chat-parity.json'),
            '--utility-settings-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-utility-parity.json'),
            '--interface-settings-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-interface-parity.json'),
            '--upgraded-interface-settings-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-upgraded-interface-parity.json'),
            '--enforce-hotkeys-settings-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-enforce-hotkeys-parity.json'),
            '--profile-export-settings-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-profile-export-parity.json'),
            '--cursor-settings-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-cursor-parity.json'),
            '--hud-settings-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-hud-parity.json'),
            '--hud-elements-settings-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-hud-elements-parity.json'),
            '--hero-bar-settings-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-hero-bar-parity.json'),
            '--hud-controls-settings-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-hud-controls-parity.json'),
            '--hud-panels-settings-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-hud-panels-parity.json'),
            '--black-bars-settings-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-black-bars-parity.json'),
            '--info-bar-settings-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-info-bar-parity.json'),
            '--command-ui-settings-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-command-ui-parity.json'),
            '--board-ui-settings-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-board-ui-parity.json'),
            '--range-settings-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-range-parity.json'),
            '--ally-ability-settings-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-ally-ability-parity.json'),
            '--replay-ui-settings-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-replay-ui-parity.json'),
            '--buff-settings-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-buff-parity.json'),
            '--graphics-settings-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-graphics-parity.json'),
            '--unit-settings-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-unit-parity.json'),
            '--hero-settings-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-hero-parity.json'),
            '--mouse-settings-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-mouse-parity.json'),
            '--command-settings-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-command-parity.json'),
            '--bars-settings-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-bars-parity.json'),
            '--settings-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/wfe-parity.json')) },
        @{ Dir = 'artifacts/tests/native'; Exe = 'ConfigTests.exe'; RequiresGameDll = $true },
        @{ Dir = 'artifacts/tests/native'; Exe = 'ConfigTests.exe'; Args = @('--hotkey-parity', (Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/hotkey-parity.json')) },
        @{ Dir = 'artifacts/tests/native'; Exe = 'ConfigTests.exe'; Args = @('--archive-lifetime') }
    )
    Push-Location 'artifacts/tests/wfe'
    try {
        Invoke-Checked (Get-DotNet) @((Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/RegressionTests.dll'),'--wfe-camera-native-profile')
    } finally { Pop-Location }
    $xbTempDir = Join-Path ([IO.Path]::GetTempPath()) ('wc3-pbt-xb-' + [Guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $xbTempDir -Force | Out-Null
    try {
        $cppXbPath = Join-Path $xbTempDir 'cpp-xb.jsonl'
        $csXbPath = Join-Path $xbTempDir 'cs-xb.jsonl'
        $pbtExe = Join-Path $WorkspaceRoot 'artifacts/tests/pbt/PropertyTests.exe'
        $regDll = Join-Path $WorkspaceRoot 'tests/managed/bin/Release/net8.0-windows/RegressionTests.dll'
        Invoke-Checked $pbtExe @('--export-xb', $cppXbPath, '--filter=XB-ONLY')
        Invoke-Checked (Get-DotNet) @($regDll, '--verify-xb', $cppXbPath)
        Invoke-Checked (Get-DotNet) @($regDll, '--export-xb', $csXbPath)
        Invoke-Checked $pbtExe @('--verify-xb', $csXbPath, '--filter=XB-ONLY')
    } finally {
        if (Test-Path -LiteralPath $xbTempDir) { Remove-Item -LiteralPath $xbTempDir -Recurse -Force }
    }
    if ($skippedGameDllTests.Count -gt 0) {
        $skippedUniqueExes = @($skippedGameDllTests | ForEach-Object { ($_ -split ' ', 2)[0] } | Sort-Object -Unique)
        Write-Host ("[test.ps1] Completed cleanly without plugin/Game.dll. Skipped {0} invocation(s) across {1} Game.dll-dependent native test executable(s): {2}" -f $skippedGameDllTests.Count, $skippedUniqueExes.Count, ($skippedUniqueExes -join ', '))
    }
} finally { Pop-Location }
