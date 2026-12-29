[CmdletBinding()]
param(
    [Parameter(Mandatory)] [ValidateNotNullOrEmpty()] [string]$ExtractedRoot,
    [switch]$Json
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$root = $PSCmdlet.GetUnresolvedProviderPathFromPSPath($ExtractedRoot)
$parent = Split-Path -Parent $root
$tuDir = Join-Path $parent 'update/disc001'
$disc2Dir = Join-Path $parent 'content'

$requiredDisc1 = @('default.xex', 'XMediaFacade_default.xex', 'SpeechFacade_default.xex')
$requiredTu4 = @('default.xexp', 'XMediaFacade_default.xexp', 'SpeechFacade_default.xexp', 'media.zip')

$missing = New-Object System.Collections.Generic.List[string]
$hashes = [ordered]@{}

foreach ($f in $requiredDisc1) {
    $p = Join-Path $root $f
    if (-not (Test-Path -LiteralPath $p -PathType Leaf)) {
        $missing.Add("disc1:$f")
    } else {
        $hashes["disc1/$f"] = (Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash.ToUpperInvariant()
    }
}
foreach ($f in $requiredTu4) {
    $p = Join-Path $tuDir $f
    if (-not (Test-Path -LiteralPath $p -PathType Leaf)) {
        $missing.Add("tu4:$f")
    } else {
        $hashes["tu4/$f"] = (Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash.ToUpperInvariant()
    }
}
$hasMedia = (Test-Path -LiteralPath (Join-Path $root 'Media') -PathType Container) -or
            (Test-Path -LiteralPath (Join-Path $root 'media') -PathType Container)
if (-not $hasMedia) { $missing.Add('disc1:Media/') }

$result = [ordered]@{
    schema       = 'crimson-shift.verify-extracted-game.v1'
    title_id     = '4D530910'
    disc1_root   = $root
    tu4_root     = $tuDir
    disc2_present = (Test-Path -LiteralPath $disc2Dir -PathType Container)
    ok           = ($missing.Count -eq 0)
    missing      = @($missing)
    hashes       = $hashes
}

if ($Json) {
    $result | ConvertTo-Json -Depth 4
} else {
    if ($result.ok) {
        Write-Host "FM4 TU v4 installation verified: $root (Disc 2 present=$($result.disc2_present))"
    } else {
        Write-Error ("FM4 verification failed; missing: " + ($missing -join ', '))
    }
}
if (-not $result.ok) { exit 1 }
