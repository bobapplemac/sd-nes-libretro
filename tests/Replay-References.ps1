[CmdletBinding()]
param(
    [switch]$VerifyFaultDetection,
    [switch]$AudioVideo,
    [ValidatePattern('^[0-9a-f]{40}$')]
    [string]$Canonical = 'cc27e0fec5a5e0d4b9e9314719190b3c05817fc8',
    [ValidatePattern('^[0-9a-f]{40}$')]
    [string]$Turbo = '0a62dc87aa66dfcc60c7c75bb94f8fa09aae21e9',
    [string]$MapperWorkload,
    [ValidateRange(1, 100000)][int]$Batches = 670
)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$root = Split-Path $PSScriptRoot
$gitRoot = Split-Path $root
$output = Join-Path $root 'out/reference-replay'
if ($MapperWorkload) {
    if (!$PSBoundParameters.ContainsKey('Canonical') -or !$PSBoundParameters.ContainsKey('Turbo')) {
        throw 'Supply exact canonical and Turbo revisions with mapper support.'
    }
    $MapperWorkload = (Resolve-Path -LiteralPath $MapperWorkload).Path
    $output = Join-Path $root "out/mapper-replay/$Canonical-$Turbo"
}
elseif ($PSBoundParameters.ContainsKey('Canonical') -or $PSBoundParameters.ContainsKey('Turbo')) {
    throw 'Explicit revisions require a mapper workload so the historical reports stay separate.'
}

function Export-Reference([string]$Name, [string]$Commit, [string[]]$Paths,
                          [string]$OutputName = $Commit) {
    $repository = Join-Path $gitRoot $Name
    $destination = Join-Path $output $OutputName
    $archive = Join-Path $output "$OutputName.tar"
    New-Item -ItemType Directory -Force -Path $destination | Out-Null
    git -c "safe.directory=$($repository.Replace('\', '/'))" -C $repository archive `
        --format=tar "--output=$archive" $Commit -- @Paths
    tar -xf $archive -C $destination
    return $destination
}

$canonicalPaths = @('src/SDNES.Core')
$turboPaths = @(
    'src/SDNES.Core', 'tests/Differential', 'docs/Performance/Headless/BenchmarkFixture.cs', 'global.json'
)
if ($AudioVideo) {
    $canonicalPaths += 'src/SDNES.Presentation'
    $turboPaths += @('src/SDNES.Presentation', 'docs/Performance/ObservationReplay')
}
$canonicalSource = Export-Reference 'sd-nes' $canonical $canonicalPaths
$turboSource = Export-Reference 'sd-nes-turbo' $turbo $turboPaths
$project = Join-Path $turboSource 'tests/Differential/Differential.csproj'
$canonicalCore = Join-Path $canonicalSource 'src/SDNES.Core/SDNES.Core.csproj'
$canonicalBuild = Join-Path $output 'canonical-build'
$turboBuild = Join-Path $output 'turbo-build'
$nugetConfig = Join-Path $output 'NuGet.Config'
'<configuration><packageSources><clear /></packageSources></configuration>' |
    Set-Content -LiteralPath $nugetConfig -Encoding utf8

Push-Location $turboSource
try {
    dotnet restore $project --configfile $nugetConfig --artifacts-path $canonicalBuild `
        "-p:CoreProject=$canonicalCore"
    dotnet build $project -c Release --no-restore --artifacts-path $canonicalBuild `
        "-p:CoreProject=$canonicalCore"
    dotnet restore $project --configfile $nugetConfig --artifacts-path $turboBuild
    dotnet build $project -c Release --no-restore --artifacts-path $turboBuild
    $compare = Join-Path $turboSource 'tests/Differential/Compare.ps1'
    $canonicalProbe = Join-Path $canonicalBuild 'bin/Differential/release/SDNES.Core.Tests.dll'
    $turboProbe = Join-Path $turboBuild 'bin/Differential/release/SDNES.Core.Tests.dll'
    # The inherited probe uses exit code 2 as a recorded simulation fault.
    $PSNativeCommandUseErrorActionPreference = $false
    if ($MapperWorkload) {
        & $compare -Reference $canonicalProbe -Candidate $turboProbe `
            -Workloads $MapperWorkload -Edges ($Batches * 12001)
    }
    else {
        & $compare -Reference $canonicalProbe -Candidate $turboProbe `
            -Workloads @('render', 'transfers', 'rendering-read')
    }

    if ($VerifyFaultDetection) {
        $PSNativeCommandUseErrorActionPreference = $true
        $faultSource = Export-Reference 'sd-nes-turbo' $turbo $turboPaths 'injected-probe'
        $probeSource = Join-Path $faultSource 'tests/Differential/Program.cs'
        $source = Get-Content -Raw -LiteralPath $probeSource
        $original = 'ControllerButtons.A | ControllerButtons.Right'
        if (-not $source.Contains($original)) { throw 'The probe input to replace was absent.' }
        $source.Replace($original, 'ControllerButtons.B | ControllerButtons.Right') |
            Set-Content -LiteralPath $probeSource -Encoding utf8
        $faultProject = Join-Path $faultSource 'tests/Differential/Differential.csproj'
        $faultBuild = Join-Path $output 'fault-build'
        dotnet restore $faultProject --configfile $nugetConfig --artifacts-path $faultBuild
        dotnet build $faultProject -c Release --no-restore --artifacts-path $faultBuild
        $faultProbe = Join-Path $faultBuild 'bin/Differential/release/SDNES.Core.Tests.dll'

        $PSNativeCommandUseErrorActionPreference = $false
        try {
            & $compare -Reference $canonicalProbe -Candidate $faultProbe `
                -Workloads 'transfers' -Offsets 0
            throw 'The comparator missed the injected controller change.'
        }
        catch {
            if ($_.Exception.Message -notlike 'transfers diverged at alignment 0 *') { throw }
            "Injected controller change detected. $($_.Exception.Message)"
        }
    }

    if ($AudioVideo) {
        $PSNativeCommandUseErrorActionPreference = $true
        $replayProject = Join-Path $turboSource 'docs/Performance/ObservationReplay/ObservationReplay.csproj'
        if ($MapperWorkload) {
            # Both references use the same observer protocol with their own core and presentation.
            # Adapt only the fixture selection and batch count in the exported observer.
            $observer = Join-Path (Split-Path $replayProject) 'Program.cs'
            $source = Get-Content -LiteralPath $observer -Raw
            if (!$source.Contains('BenchmarkFixture.Cartridge()') -or !$source.Contains('batch <= 260')) {
                throw 'The pinned observer no longer has the expected fixture and duration.'
            }
            $source.Replace('BenchmarkFixture.Cartridge()',
                'SDNES.Cartridges.CartridgeImageLoader.LoadSupported(File.ReadAllBytes(args[0]))').
                Replace('batch <= 260', 'batch <= int.Parse(args[1])') |
                Set-Content -LiteralPath $observer -Encoding utf8
        }
        foreach ($reference in @('canonical', 'turbo')) {
            $sourceRoot = if ($reference -eq 'canonical') { $canonicalSource } else { $turboSource }
            $build = Join-Path $output "$reference-av"
            dotnet restore $replayProject --configfile $nugetConfig --artifacts-path $build `
                "-p:SourceRoot=$sourceRoot"
            dotnet build $replayProject -c Release --no-restore --artifacts-path $build `
                "-p:SourceRoot=$sourceRoot"
            $observerArgs = if ($MapperWorkload) { @($MapperWorkload, "$Batches") } else { @() }
            $report = @(dotnet (Join-Path $build 'bin/ObservationReplay/release/ObservationReplay.dll') @observerArgs)
            $report | Set-Content -LiteralPath (Join-Path $output "$reference-av.txt") -Encoding utf8
            $report
        }
    }
}
finally {
    Pop-Location
}
