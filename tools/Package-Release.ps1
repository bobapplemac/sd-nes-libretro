[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Core,
    [Parameter(Mandatory)][string]$Output,
    [string]$SdlDirectory
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$version = (Get-Content -LiteralPath (Join-Path $root 'VERSION') -Raw).Trim()
$Core = (Resolve-Path -LiteralPath $Core).Path
$outputPath = (New-Item -ItemType Directory -Force -Path $Output).FullName
if (Get-ChildItem -LiteralPath $outputPath -Force) {
    throw 'Choose an empty release output directory.'
}

$app = Join-Path $outputPath 'desktop'
$standalone = (New-Item -ItemType Directory -Path (Join-Path $outputPath 'core')).FullName
& (Join-Path $PSScriptRoot 'Package-Runner.ps1') -Core $Core -Output $app -SdlDirectory $SdlDirectory -SelfContained

$noticeDirectory = (New-Item -ItemType Directory -Path (Join-Path $standalone 'third-party')).FullName
Copy-Item -LiteralPath $Core -Destination (Join-Path $standalone 'sd_nes_libretro.dll')
Copy-Item -LiteralPath (Join-Path $root 'LICENSE') -Destination (Join-Path $standalone 'LICENSE.txt')
Copy-Item -LiteralPath (Join-Path $root 'third_party/libretro/LICENSE') -Destination (Join-Path $noticeDirectory 'Libretro-LICENSE.txt')
Copy-Item -LiteralPath (Join-Path $root 'third_party/persune/LICENSE') -Destination (Join-Path $noticeDirectory 'Persune-LICENSE.txt')
(Get-Content -LiteralPath (Join-Path $root 'src/libretro/sd_nes_libretro.info') -Raw).Replace('@SDNES_VERSION@', $version).TrimEnd() |
    Set-Content -LiteralPath (Join-Path $standalone 'sd_nes_libretro.info') -Encoding utf8NoBOM
Copy-Item -LiteralPath (Join-Path $root 'docs/distribution/desktop.txt') -Destination (Join-Path $app 'README.txt')
Copy-Item -LiteralPath (Join-Path $root 'docs/distribution/core.txt') -Destination (Join-Path $standalone 'README.txt')

$desktopZip = Join-Path $outputPath "sd-nes-libretro-v$version-windows-x64.zip"
$coreZip = Join-Path $outputPath "sd-nes-libretro-core-v$version-windows-x64.zip"
[IO.Compression.ZipFile]::CreateFromDirectory($app, $desktopZip, 'Optimal', $false)
[IO.Compression.ZipFile]::CreateFromDirectory($standalone, $coreZip, 'Optimal', $false)
$entries = Get-FileHash -LiteralPath $desktopZip, $coreZip | ForEach-Object {
    "$($_.Hash.ToLowerInvariant())  $([IO.Path]::GetFileName($_.Path))"
}
$entries | Set-Content -LiteralPath (Join-Path $outputPath 'SHA256SUMS.txt') -Encoding ascii
