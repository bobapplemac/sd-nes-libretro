[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Core,
    [string]$Output,
    [string]$SdlDirectory,
    [switch]$SelfContained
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
$feeds = if ($SelfContained) { '<add key="nuget.org" value="https://api.nuget.org/v3/index.json" />' } else { '' }
"<configuration><packageSources><clear />$feeds</packageSources></configuration>" |
    Set-Content -LiteralPath $nuget -Encoding utf8
$deployment = @('-p:SelfContained=false')
if ($SelfContained) {
    $runtime = '10.0.12'
    $deployment = @('-p:SelfContained=true', "-p:RuntimeFrameworkVersion=$runtime")
}
dotnet restore $project --configfile $nuget --artifacts-path $artifacts -r win-x64 @deployment
dotnet publish $project -c Release --no-restore --artifacts-path $artifacts -r win-x64 @deployment -p:DebugType=None -o $publish
Copy-Item -LiteralPath $Core -Destination (Join-Path $publish 'sd_nes_libretro.dll')
Copy-Item -LiteralPath $sdl -Destination (Join-Path $publish 'SDL3.dll')
Copy-Item -LiteralPath (Join-Path $root 'LICENSE') -Destination (Join-Path $publish 'LICENSE.txt')
Copy-Item -LiteralPath (Join-Path $root 'third_party/libretro/LICENSE') -Destination (Join-Path $notices 'Libretro-LICENSE.txt')
Copy-Item -LiteralPath (Join-Path $root 'third_party/persune/LICENSE') -Destination (Join-Path $notices 'Persune-LICENSE.txt')
Copy-Item -LiteralPath $sdlLicense -Destination (Join-Path $notices 'SDL-LICENSE.txt')

if ($SelfContained) {
    $assets = Get-Content -LiteralPath (Join-Path $artifacts 'obj/SDNES.Runner/project.assets.json') -Raw |
        ConvertFrom-Json -AsHashtable
    $files = @{
        "microsoft.netcore.app.runtime.win-x64/$runtime/LICENSE.TXT" = 'Dotnet-LICENSE.txt'
        "microsoft.netcore.app.runtime.win-x64/$runtime/THIRD-PARTY-NOTICES.TXT" = 'Dotnet-THIRD-PARTY-NOTICES.txt'
        "microsoft.windowsdesktop.app.runtime.win-x64/$runtime/LICENSE" = 'WindowsDesktop-LICENSE.txt'
    }
    foreach ($file in $files.Keys) {
        $source = $assets.packageFolders.Keys | ForEach-Object { Join-Path $_ $file } |
            Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } | Select-Object -First 1
        if (!$source) { throw "Missing runtime notice `$file." }
        Copy-Item -LiteralPath $source -Destination (Join-Path $notices $files[$file])
    }
}
