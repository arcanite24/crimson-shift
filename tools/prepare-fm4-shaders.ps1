[CmdletBinding()]
param(
    [string]$StateRoot,
    [string]$GameRoot,
    [string]$ShaderPack,
    [string]$CatalogPath,
    [switch]$JsonEvents
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$resolvedState = if ($StateRoot) { [IO.Path]::GetFullPath($StateRoot) } else { Join-Path $repoRoot '.local/preview' }
$cacheDir = Join-Path $resolvedState 'cache'
$vkCacheDir = Join-Path $cacheDir 'native_render'
$shareableDir = Join-Path $cacheDir 'shaders/shareable'
foreach ($d in @($cacheDir, $vkCacheDir, $shareableDir)) {
    [void](New-Item -ItemType Directory -Force -Path $d)
}

$python = Join-Path $repoRoot '.local/toolchain/python-3.13.15/python.exe'
if (-not (Test-Path -LiteralPath $python -PathType Leaf)) { $python = 'python' }

# Auto-discover a staged .pnsp shader pack if caller did not pass -ShaderPack explicitly.
if (-not $ShaderPack) {
    $candidates = @(
        (Join-Path $repoRoot '.local/native-renderer/fm4-vulkan.pnsp'),
        (Join-Path $shareableDir '4D530910.pnsp')
    )
    foreach ($cand in $candidates) {
        if (Test-Path -LiteralPath $cand -PathType Leaf) {
            $ShaderPack = $cand
            break
        }
    }
}

$stagedPack = $null
if ($ShaderPack -and (Test-Path -LiteralPath $ShaderPack -PathType Leaf)) {
    & $python (Join-Path $PSScriptRoot 'native-shader-pack.py') stage $ShaderPack --state-root $resolvedState | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "native-shader-pack.py stage failed ($LASTEXITCODE)" }
    $stagedPack = [IO.Path]::GetFullPath($ShaderPack)
}

$aotOut = $null
if ($CatalogPath -and (Test-Path -LiteralPath $CatalogPath -PathType Leaf)) {
    $corpusDir = Join-Path $repoRoot '.local/re/world/all/shaders'
    if (Test-Path -LiteralPath (Join-Path $corpusDir 'corpus.blob') -PathType Leaf) {
        $aotCandidate = Join-Path $shareableDir '4D530910.fbo.aot.xpso'
        & $python (Join-Path $PSScriptRoot 'fm4_aot_pipelines.py') generate --corpus $corpusDir --catalog $CatalogPath --output $aotCandidate | Out-Null
        if ($LASTEXITCODE -ne 0) { throw "fm4_aot_pipelines.py generate failed ($LASTEXITCODE)" }
        $aotOut = $aotCandidate
    }
}

$vkPipelineCache = Join-Path $cacheDir 'fm4_vk_pipeline_cache.bin'
$artifactsPath = Join-Path $cacheDir 'fm4-artifacts.json'
$receipt = [ordered]@{
    schema_version          = 1
    title_id                = '4D530910'
    backend                 = 'vulkan'
    prepared_utc            = [DateTime]::UtcNow.ToString('o')
    pipeline_cache_dir      = $cacheDir
    vk_pipeline_cache       = $vkPipelineCache
    vk_pipeline_cache_ready = (Test-Path -LiteralPath $vkPipelineCache -PathType Leaf)
    shader_pack             = $stagedPack
    aot_pipeline_catalog    = $aotOut
}
$tmpArtifacts = "$artifactsPath.$([Guid]::NewGuid().ToString('N')).tmp"
[IO.File]::WriteAllText($tmpArtifacts, ($receipt | ConvertTo-Json -Depth 4), [Text.UTF8Encoding]::new($false))
Move-Item -LiteralPath $tmpArtifacts -Destination $artifactsPath -Force

if (-not $JsonEvents) {
    Write-Host "FM4 shaders & Vulkan pipeline cache prepared under $cacheDir ($artifactsPath)"
}
