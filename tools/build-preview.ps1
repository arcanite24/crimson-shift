[CmdletBinding()]
param(
    [ValidateSet('Release', 'RelWithDebInfo')]
    [string]$Configuration = 'Release',
    [switch]$SkipCodegen,
    [switch]$RunTests
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$buildDir = Join-Path $repoRoot ('out/build/win-amd64-' + $Configuration.ToLowerInvariant())

Push-Location $repoRoot
try {
    $step = if ($SkipCodegen) { 'game' } else { 'all' }
    & (Join-Path $PSScriptRoot 'build.ps1') -Step $step
    if ($LASTEXITCODE -ne 0) {
        throw "build.ps1 -Step $step failed with exit code $LASTEXITCODE"
    }
    $exe = Join-Path $buildDir 'crimson_shift.exe'
    if (Test-Path -LiteralPath $exe -PathType Leaf) {
        $hash = (Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash.ToUpperInvariant()
        $gitRev = (& git rev-parse --short=12 HEAD 2>$null)
        $record = [ordered]@{
            schema            = 'crimson-shift.build-provenance.v1'
            configuration     = $Configuration
            git_revision      = "$gitRev"
            built_utc         = (Get-Date).ToUniversalTime().ToString('yyyy-MM-ddTHH:mm:ssZ')
            executable_sha256 = $hash
        }
        $record | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $buildDir 'crimson_shift_build.json') -Encoding UTF8
    }
    if ($RunTests) {
        & ctest --test-dir $buildDir --output-on-failure
        if ($LASTEXITCODE -ne 0) { throw "ctest failed with exit code $LASTEXITCODE" }
    }
} finally {
    Pop-Location
}
