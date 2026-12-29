[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string]$Disc1Path,
    [string]$Disc2Path,
    [Parameter(Mandatory)] [string]$TitleUpdatePath,
    [ValidateSet('Release', 'RelWithDebInfo')]
    [string]$Configuration = 'Release',
    [switch]$SkipBuild
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$setupArgs = @('--disc1', $Disc1Path, '--tu', $TitleUpdatePath)
if ($Disc2Path) {
    $setupArgs += @('--disc2', $Disc2Path)
}

Push-Location $repoRoot
try {
    & python (Join-Path $PSScriptRoot 'crimson_setup.py') @setupArgs
    if ($LASTEXITCODE -ne 0) { throw "crimson_setup.py failed ($LASTEXITCODE)" }

    & (Join-Path $PSScriptRoot 'verify-extracted-game.ps1') -ExtractedRoot (Join-Path $repoRoot '.local/game/disc')
    if (-not $SkipBuild) {
        & (Join-Path $PSScriptRoot 'build-preview.ps1') -Configuration $Configuration -RunTests
    }
} finally {
    Pop-Location
}
