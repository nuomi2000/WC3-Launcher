param([ValidateSet('Debug', 'Release')][string]$Configuration = 'Release')
. "$PSScriptRoot/Toolchain.ps1"
Push-Location $WorkspaceRoot
try {
    Invoke-Checked (Get-MSBuild) @('dllloader/dllloader/PlatformPlayerName.vcxproj',
        "/p:Configuration=$Configuration", '/p:Platform=Win32', '/v:minimal', '/nologo')
} finally { Pop-Location }
