<#
.SYNOPSIS
Import a Forza Motorsport 4 (4D530910) save from a Xenia content folder into Crimson Shift.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string]$XeniaSaveDir,
    [string]$StateRoot
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$resolvedState = if ($StateRoot) { [IO.Path]::GetFullPath($StateRoot) } else { Join-Path $repoRoot '.local/preview' }
$src = (Resolve-Path -LiteralPath $XeniaSaveDir).Path

if (@(Get-Process -Name 'crimson_shift' -ErrorAction SilentlyContinue).Count -ne 0) {
    throw 'Close Crimson Shift before importing a Xenia save.'
}

$dst = Join-Path $resolvedState 'user'
[void](New-Item -ItemType Directory -Force -Path $dst)
if ((Get-ChildItem -LiteralPath $dst -ErrorAction SilentlyContinue | Measure-Object).Count -gt 0) {
    $stamp = (Get-Date).ToUniversalTime().ToString('yyyyMMddTHHmmssZ')
    $backup = Join-Path $resolvedState ("backups/pre-xenia-import-$stamp")
    [void](New-Item -ItemType Directory -Force -Path $backup)
    Copy-Item -Path (Join-Path $dst '*') -Destination $backup -Recurse -Force
    Write-Host "Backed up existing save to $backup"
}

Copy-Item -Path (Join-Path $src '*') -Destination $dst -Recurse -Force
Write-Host "Imported Xenia FM4 (4D530910) save from $src into $dst"
