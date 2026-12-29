# Runs tools/crimson_android.py with Python:
#   tools/android.ps1 doctor
#   tools/android.ps1 build --jobs 10
#   tools/android.ps1 --serial bd89bfde install

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$python = Join-Path $PSScriptRoot '..\.local\toolchain\python-3.13.15\python.exe'
if (-not (Test-Path $python)) { $python = 'python' }
$env:PYTHONUNBUFFERED = '1'
$env:PYTHONIOENCODING = 'utf-8'
& $python -E -s (Join-Path $PSScriptRoot 'crimson_android.py') @args
exit $LASTEXITCODE
