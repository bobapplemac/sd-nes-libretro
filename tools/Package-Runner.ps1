[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Core,
    [string]$Output,
    [string]$SdlDirectory
)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$root = Split-Path $PSScriptRoot
$Core = (Resolve-Path -LiteralPath $Core).Path
if (!$Output) { $Output = Join-Path $root 'dist/win-x64' }
if (!$SdlDirectory) { $SdlDirectory = Join-Path $root '.deps/sdl3-3.4.20' }
$sdl = Join-Path $SdlDirectory 'SDL3.dll'
$sdlLicense = Join-Path $SdlDirectory 'LICENSE.txt'
if ((Get-FileHash -LiteralPath $sdl).Hash -ne '66844f10251cc1c10619ed5d8e4e3224f564900ee6d69ba87d63de782addae40' -or
    (Get-FileHash -LiteralPath $sdlLicense).Hash -ne '1c040b8271b37e5076359f8fd54240e371114112924d2df81ef87c7d6a1dfdfd') {
    throw 'Use SDL3 3.4.20 and the accompanying license from its official Windows x64 archive.'
}

$publish = (New-Item -ItemType Directory -Force -Path $Output).FullName
$notices = (New-Item -ItemType Directory -Force -Path (Join-Path $publish 'third-party')).FullName
$artifacts = (New-Item -ItemType Directory -Force -Path (Join-Path $root 'out/runner-package')).FullName
$project = Join-Path $root 'src/runner/SDNES.Runner.csproj'
$nuget = Join-Path $artifacts 'NuGet.Config'
'<configuration><packageSources><clear /></packageSources></configuration>' |
    Set-Content -LiteralPath $nuget -Encoding utf8
dotnet restore $project --configfile $nuget --artifacts-path $artifacts -r win-x64
dotnet publish $project -c Release --no-restore --artifacts-path $artifacts -r win-x64 --no-self-contained -o $publish
Copy-Item -LiteralPath $Core -Destination (Join-Path $publish 'sd_nes_libretro.dll')
Copy-Item -LiteralPath $sdl -Destination (Join-Path $publish 'SDL3.dll')
Copy-Item -LiteralPath (Join-Path $root 'LICENSE') -Destination (Join-Path $publish 'LICENSE.txt')
Copy-Item -LiteralPath (Join-Path $root 'third_party/libretro/LICENSE') -Destination (Join-Path $notices 'Libretro-LICENSE.txt')
Copy-Item -LiteralPath (Join-Path $root 'third_party/persune/LICENSE') -Destination (Join-Path $notices 'Persune-LICENSE.txt')
Copy-Item -LiteralPath $sdlLicense -Destination (Join-Path $notices 'SDL-LICENSE.txt')
