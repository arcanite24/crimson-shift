[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string]$StateRoot,
    [string]$Executable,
    [string]$OutputZip
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$state = (Resolve-Path -LiteralPath $StateRoot).Path
$reportsDir = Join-Path $state 'reports'
[void](New-Item -ItemType Directory -Force -Path $reportsDir)
$stamp = (Get-Date).ToUniversalTime().ToString('yyyyMMddTHHmmssZ')
$zipPath = if ($OutputZip) { [IO.Path]::GetFullPath($OutputZip) } else { Join-Path $reportsDir "crimson-crash-report-$stamp.zip" }

$staging = Join-Path ([IO.Path]::GetTempPath()) "crimson_crash_bundle_$stamp"
[void](New-Item -ItemType Directory -Force -Path $staging)
try {
    foreach ($sub in @('crashes', 'logs')) {
        $srcDir = Join-Path $state $sub
        if (Test-Path -LiteralPath $srcDir -PathType Container) {
            Get-ChildItem -LiteralPath $srcDir -File | Sort-Object LastWriteTimeUtc -Descending | Select-Object -First 8 | ForEach-Object {
                Copy-Item -LiteralPath $_.FullName -Destination $staging -Force
            }
        }
    }
    if ($Executable -and (Test-Path -LiteralPath $Executable -PathType Leaf)) {
        $buildJson = Join-Path (Split-Path -Parent $Executable) 'crimson_shift_build.json'
        if (Test-Path -LiteralPath $buildJson -PathType Leaf) {
            Copy-Item -LiteralPath $buildJson -Destination $staging -Force
        }
    }
    Compress-Archive -Path (Join-Path $staging '*') -DestinationPath $zipPath -Force
    Write-Host "Wrote crash report archive: $zipPath"
} finally {
    Remove-Item -LiteralPath $staging -Recurse -Force -ErrorAction SilentlyContinue
}
