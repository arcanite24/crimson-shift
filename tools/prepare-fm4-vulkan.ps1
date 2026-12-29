[CmdletBinding()]
param(
    [string]$StateRoot,
    [string]$GameRoot,
    [string]$CatalogPath
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$resolvedState = if ($StateRoot) { [IO.Path]::GetFullPath($StateRoot) } else { Join-Path $repoRoot '.local/preview' }
$vkCacheDir = Join-Path $resolvedState 'cache/native_render'
[void](New-Item -ItemType Directory -Force -Path $vkCacheDir)

if ($CatalogPath -and (Test-Path -LiteralPath $CatalogPath -PathType Leaf)) {
    & (Join-Path $PSScriptRoot 'prepare-fm4-shaders.ps1') -StateRoot $resolvedState -GameRoot $GameRoot -CatalogPath $CatalogPath
}
Write-Host "FM4 Vulkan pipeline cache directory ready: $vkCacheDir"
