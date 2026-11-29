[CmdletBinding()]
param([Parameter(Mandatory)][string]$Native)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$root = Split-Path $PSScriptRoot
$Native = (Resolve-Path -LiteralPath $Native).Path
$turbo = Join-Path (Split-Path $root) 'sd-nes-turbo'
$output = (New-Item -ItemType Directory -Force (Join-Path $root 'out/throughput')).FullName
$source = (New-Item -ItemType Directory -Force (Join-Path $output 'source')).FullName
$archive = Join-Path $output 'turbo.tar'
$pin = '0a62dc87aa66dfcc60c7c75bb94f8fa09aae21e9'
git -c "safe.directory=$($turbo.Replace('\','/'))" -C $turbo archive --format=tar "--output=$archive" `
    $pin -- src/SDNES.Core src/SDNES.Presentation docs/Performance/Headless global.json
tar -xf $archive -C $source
$project = Join-Path $source 'docs/Performance/Headless/Headless.csproj'
$build = Join-Path $output 'build'
$nuget = Join-Path $output 'NuGet.Config'
'<configuration><packageSources><clear /></packageSources></configuration>' |
    Set-Content -LiteralPath $nuget -Encoding utf8
Push-Location $source
try {
    dotnet restore $project --configfile $nuget --artifacts-path $build
    dotnet build $project --no-restore -c Release --artifacts-path $build
}
finally { Pop-Location }
$reference = Join-Path $build 'bin/Headless/release/SDNES.Core.Tests.dll'

foreach ($scenario in @('render', 'poll-controller')) {
    $arguments = @()
    if ($scenario -eq 'poll-controller') { $arguments += '--poll-controller' }
    foreach ($trial in 1..3) {
        "$scenario trial $trial"
        if ($trial -eq 2) {
            & $Native @arguments
            dotnet $reference board 384000000 768000000 0 @arguments
        }
        else {
            dotnet $reference board 384000000 768000000 0 @arguments
            & $Native @arguments
        }
    }
}
