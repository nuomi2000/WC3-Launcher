$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$metadata = Invoke-RestMethod 'https://builds.dotnet.microsoft.com/dotnet/release-metadata/8.0/releases.json'
$sdk = $metadata.releases | Where-Object { $_.sdk.version -eq '8.0.425' } | Select-Object -First 1
if (!$sdk) { throw 'SDK 8.0.425 was not found in official release metadata.' }
# The x64 SDK is used only as the build host toolchain; projects still publish win-x86 binaries.
$file = $sdk.sdk.files | Where-Object { $_.rid -eq 'win-x64' -and $_.name -like '*.zip' } | Select-Object -First 1
if (!$file) { throw 'SDK 8.0.425 win-x64 zip was not found in official release metadata.' }
$archive = Join-Path $root '.tools/dotnet-sdk.zip'
$destination = Join-Path $root '.tools/dotnet'
New-Item -ItemType Directory -Force $destination | Out-Null
if (!(Test-Path -LiteralPath $archive) -or (Get-FileHash $archive -Algorithm SHA512).Hash -ne $file.hash) {
    Invoke-WebRequest $file.url -OutFile $archive
}
if ((Get-FileHash $archive -Algorithm SHA512).Hash -ne $file.hash) { throw 'SDK SHA512 verification failed.' }
Expand-Archive -LiteralPath $archive -DestinationPath $destination -Force
& (Join-Path $destination 'dotnet.exe') --version
if ($LASTEXITCODE -ne 0) { throw 'SDK installation verification failed.' }
