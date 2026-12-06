param([ValidateSet('Debug', 'Release')][string]$Configuration = 'Release')
. "$PSScriptRoot/scripts/Toolchain.ps1"
$msbuild = Get-MSBuild
Push-Location $WorkspaceRoot
try {
    & "$PSScriptRoot/scripts/Build-MapArchive.ps1" -Configuration $Configuration
    $nativeOutput = Join-Path $WorkspaceRoot "artifacts/native/$Configuration/"
    Invoke-Checked $msbuild @('dllloader/YDWEConfig/YDWEConfig.vcxproj', '/m', '/p:MultiProcessorCompilation=true', "/p:Configuration=$Configuration", '/p:Platform=Win32',
        "/p:OutDir=$nativeOutput", "/p:IntDir=${nativeOutput}obj-ydweconfig/", '/v:minimal', '/nologo')
    Invoke-Checked $msbuild @('dllloader/yd_loader/yd_loader.vcxproj', '/m', '/p:MultiProcessorCompilation=true', "/p:Configuration=$Configuration", '/p:Platform=Win32',
        "/p:OutDir=$nativeOutput", "/p:IntDir=${nativeOutput}obj-ydloader/", '/v:minimal', '/nologo')
    Invoke-Checked $msbuild @('dllloader/ydbase/ydbase.vcxproj', '/m', '/p:MultiProcessorCompilation=true', "/p:Configuration=$Configuration", '/p:Platform=Win32',
        "/p:OutDir=$nativeOutput", "/p:IntDir=${nativeOutput}obj-ydbase/", '/v:minimal', '/nologo')
    Invoke-Checked $msbuild @('dllloader/yd_jass_api/yd_jass_api.vcxproj', '/m', '/p:MultiProcessorCompilation=true', "/p:Configuration=$Configuration", '/p:Platform=Win32',
        "/p:OutDir=$nativeOutput", "/p:IntDir=${nativeOutput}obj-ydjassapi/", '/v:minimal', '/nologo')
    Invoke-Checked $msbuild @('dllloader/yd_lua_engine/yd_lua_engine.vcxproj', '/m', '/p:MultiProcessorCompilation=true', "/p:Configuration=$Configuration", '/p:Platform=Win32',
        "/p:OutDir=$nativeOutput", "/p:IntDir=${nativeOutput}obj-ydluaengine/", '/v:minimal', '/nologo')
    Invoke-Checked $msbuild @('dllloader/scriptrunner/scriptrunner.vcxproj', '/m', '/p:MultiProcessorCompilation=true', "/p:Configuration=$Configuration", '/p:Platform=Win32',
        "/p:OutDir=$nativeOutput", "/p:IntDir=${nativeOutput}obj-scriptrunner/", '/v:minimal', '/nologo')
    Invoke-Checked $msbuild @('dllloader/kkapi/kkapi.vcxproj', '/m', '/p:MultiProcessorCompilation=true', "/p:Configuration=$Configuration", '/p:Platform=Win32',
        "/p:OutDir=$nativeOutput", "/p:IntDir=${nativeOutput}obj-kkapi/", '/v:minimal', '/nologo')
    Invoke-Checked $msbuild @('dllloader/kkapi_local_plugin/kkapi_local_plugin.vcxproj', '/m', '/p:MultiProcessorCompilation=true', "/p:Configuration=$Configuration", '/p:Platform=Win32',
        "/p:OutDir=$nativeOutput", "/p:IntDir=${nativeOutput}obj-kkapi-local/", '/v:minimal', '/nologo')

    $runtimeRoot = Join-Path $WorkspaceRoot 'runtime/japi-2.0.9'
    $japiJsonPath = Join-Path $runtimeRoot 'JapiRuntime.json'
    $dllloaderExtraProps = @()
    if ($Configuration -eq 'Release') {
        New-Item -ItemType Directory -Path (Join-Path $runtimeRoot 'bin') -Force | Out-Null
        New-Item -ItemType Directory -Path (Join-Path $runtimeRoot 'plugin/warcraft3') -Force | Out-Null
        foreach ($binName in @('YDWEConfig.exe', 'ydbase.dll', 'scriptrunner.dll')) {
            $src = Join-Path $nativeOutput $binName
            $dst = Join-Path $runtimeRoot "bin/$binName"
            if (Test-Path -LiteralPath $src) {
                Copy-Item -LiteralPath $src -Destination $dst -Force
                (Get-Item -LiteralPath $dst).LastWriteTimeUtc = [DateTime]::UtcNow
            }
        }
        foreach ($pluginName in @('yd_loader.dll', 'yd_jass_api.dll', 'yd_lua_engine.dll', 'kkapi.dll', 'kkapi_local_plugin.dll')) {
            $src = Join-Path $nativeOutput $pluginName
            $dst = Join-Path $runtimeRoot "plugin/warcraft3/$pluginName"
            if (Test-Path -LiteralPath $src) {
                Copy-Item -LiteralPath $src -Destination $dst -Force
                (Get-Item -LiteralPath $dst).LastWriteTimeUtc = [DateTime]::UtcNow
            }
        }
        $manifestEntries = @()
        foreach ($relPath in @(
            'bin/scriptrunner.dll',
            'bin/ydbase.dll',
            'bin/YDWEConfig.exe',
            'plugin/warcraft3/kkapi.dll',
            'plugin/warcraft3/kkapi_local_plugin.dll',
            'plugin/warcraft3/yd_jass_api.dll',
            'plugin/warcraft3/yd_loader.dll',
            'plugin/warcraft3/yd_lua_engine.dll'
        )) {
            $dstFile = Join-Path $runtimeRoot $relPath
            if (-not (Test-Path -LiteralPath $dstFile -PathType Leaf)) {
                throw "Expected built JAPI runtime binary missing: $dstFile"
            }
            $item = Get-Item -LiteralPath $dstFile
            $sha = (Get-FileHash -LiteralPath $dstFile -Algorithm SHA256).Hash.ToUpperInvariant()
            $manifestEntries += [PSCustomObject]@{
                Path = $relPath
                Bytes = [int64]$item.Length
                SHA256 = $sha
            }
        }
        $manifestObj = [PSCustomObject]@{
            SchemaVersion = 1
            RuntimeVersion = '2.0.9.2522'
            Source = 'Open-source JAPI / OpenDzAPI runtime'
            Files = @($manifestEntries)
        }
        [System.IO.File]::WriteAllText($japiJsonPath, ($manifestObj | ConvertTo-Json -Depth 4), (New-Object System.Text.UTF8Encoding($false)))
        $sfz1Stage = [IO.Path]::GetFullPath((Join-Path $nativeOutput 'sfz1-embed'))
        & "$PSScriptRoot/scripts/Write-Sfz1Stage.ps1" -JapiRoot $runtimeRoot -FontPath (Join-Path $WorkspaceRoot 'dllloader/dllloader/assets/PanCjkFont.ttf') -StageDir $sfz1Stage
        $dllloaderExtraProps = @("/p:JapiCustomEmbedRcDir=$sfz1Stage")
    } else {
        $embedStage = [IO.Path]::GetFullPath((Join-Path $nativeOutput 'japi-embed'))
        New-Item -ItemType Directory -Path (Join-Path $embedStage 'bin') -Force | Out-Null
        New-Item -ItemType Directory -Path (Join-Path $embedStage 'plugin/warcraft3') -Force | Out-Null
        foreach ($binName in @('YDWEConfig.exe', 'ydbase.dll', 'scriptrunner.dll')) {
            Copy-Item -LiteralPath (Join-Path $nativeOutput $binName) -Destination (Join-Path $embedStage "bin/$binName") -Force
        }
        foreach ($pluginName in @('yd_loader.dll', 'yd_jass_api.dll', 'yd_lua_engine.dll', 'kkapi.dll', 'kkapi_local_plugin.dll')) {
            Copy-Item -LiteralPath (Join-Path $nativeOutput $pluginName) -Destination (Join-Path $embedStage "plugin/warcraft3/$pluginName") -Force
        }
        $sfz1Stage = [IO.Path]::GetFullPath((Join-Path $nativeOutput 'sfz1-embed'))
        & "$PSScriptRoot/scripts/Write-Sfz1Stage.ps1" -JapiRoot $embedStage -FontPath (Join-Path $WorkspaceRoot 'dllloader/dllloader/assets/PanCjkFont.ttf') -StageDir $sfz1Stage
        $dllloaderExtraProps = @("/p:JapiEmbedRoot=$embedStage", "/p:JapiCustomEmbedRcDir=$sfz1Stage")
    }
    foreach ($staleRes in @('obj/AssistAssets.res', 'obj/WfeAssets.res', 'obj/dllloader.tlog/rc.read.1.tlog', 'obj/dllloader.tlog/rc.write.1.tlog')) {
        $resPath = Join-Path $nativeOutput $staleRes
        if (Test-Path -LiteralPath $resPath) { Remove-Item -LiteralPath $resPath -Force }
    }

    Invoke-Checked $msbuild (@('dllloader/dllloader/dllloader.vcxproj', '/m', '/p:MultiProcessorCompilation=true', "/p:Configuration=$Configuration", '/p:Platform=Win32',
        "/p:OutDir=$nativeOutput", "/p:IntDir=${nativeOutput}obj/", '/v:minimal', '/nologo') + $dllloaderExtraProps)
} finally { Pop-Location }
