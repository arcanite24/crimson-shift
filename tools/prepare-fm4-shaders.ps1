[CmdletBinding()]
param(
    [string]$StateRoot,
    [string]$GameRoot,
    [string]$ShaderPack,
    [string]$CatalogPath
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$resolvedState = if ($StateRoot) { [IO.Path]::GetFullPath($StateRoot) } else { Join-Path $repoRoot '.local/preview' }
$cacheDir = Join-Path $resolvedState 'cache'
[void](New-Item -ItemType Directory -Force -Path $cacheDir)

if ($ShaderPack -and (Test-Path -LiteralPath $ShaderPack -PathType Leaf)) {
    & python (Join-Path $PSScriptRoot 'native-shader-pack.py') stage $ShaderPack --state-root $resolvedState
    if ($LASTEXITCODE -ne 0) { throw "native-shader-pack.py stage failed ($LASTEXITCODE)" }
}

if ($CatalogPath -and (Test-Path -LiteralPath $CatalogPath -PathType Leaf)) {
    $corpusDir = Join-Path $repoRoot '.local/re/world/all/shaders'
    if (Test-Path -LiteralPath (Join-Path $corpusDir 'corpus.blob') -PathType Leaf) {
        $aotOut = Join-Path $cacheDir 'shaders/shareable/4D530910.fbo.aot.xpso'
        [void](New-Item -ItemType Directory -Force -Path (Split-Path -Parent $aotOut))
        & python (Join-Path $PSScriptRoot 'fm4_aot_pipelines.py') generate --corpus $corpusDir --catalog $CatalogPath --output $aotOut
        if ($LASTEXITCODE -ne 0) { throw "fm4_aot_pipelines.py generate failed ($LASTEXITCODE)" }
    }
}

Write-Host "FM4 shaders prepared under $cacheDir"
