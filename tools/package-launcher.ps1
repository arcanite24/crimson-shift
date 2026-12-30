[CmdletBinding()]
param(
    [string]$Configuration = 'Release',
    [string]$RuntimeDir = '',
    [string]$Version = '0.1.0',
    [switch]$SkipLauncherBuild
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$artifacts = Join-Path $root '.artifacts/launcher'
$publish = Join-Path $artifacts 'publish'
$binOut = Join-Path $publish 'bin'
$releaseZip = Join-Path $root '.artifacts/CrimsonShift-Launcher.zip'

if (-not $RuntimeDir) {
    $RuntimeDir = Join-Path $root 'out/build/win-amd64-release'
}
if (-not (Test-Path -LiteralPath $RuntimeDir -PathType Container)) {
    throw "Compiled runtime directory not found: $RuntimeDir"
}

Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem
function New-DeterministicZip {
    param(
        [Parameter(Mandatory)] [string]$SourceDirectory,
        [Parameter(Mandatory)] [string]$DestinationPath
    )

    if (Test-Path -LiteralPath $DestinationPath) {
        Remove-Item -LiteralPath $DestinationPath -Force
    }
    $fixedTimestamp = [DateTimeOffset]::FromUnixTimeSeconds(1784764800)
    $archive = [IO.Compression.ZipFile]::Open(
        $DestinationPath, [IO.Compression.ZipArchiveMode]::Create)
    try {
        Get-ChildItem -LiteralPath $SourceDirectory -Recurse -File |
            Sort-Object { $_.FullName.Substring($SourceDirectory.Length).Replace([char]92, [char]47) } |
            ForEach-Object {
                $entryName = $_.FullName.Substring($SourceDirectory.Length).TrimStart([char]92, [char]47).Replace([char]92, [char]47)
                $entry = $archive.CreateEntry(
                    $entryName, [IO.Compression.CompressionLevel]::Optimal)
                $entry.LastWriteTime = $fixedTimestamp
                $sourceStream = [IO.File]::OpenRead($_.FullName)
                $entryStream = $entry.Open()
                try {
                    $sourceStream.CopyTo($entryStream)
                }
                finally {
                    $entryStream.Dispose()
                    $sourceStream.Dispose()
                }
            }
    }
    finally {
        $archive.Dispose()
    }
}

if (Test-Path -LiteralPath $publish) { Remove-Item -LiteralPath $publish -Recurse -Force }
[void](New-Item -ItemType Directory -Force -Path $publish)
[void](New-Item -ItemType Directory -Force -Path $binOut)

$fileVersion = ($Version -split '-', 2)[0] + '.0'

if (-not $SkipLauncherBuild) {
    $csproj = Join-Path $root 'launcher/CrimsonShift.Launcher.Desktop/CrimsonShift.Launcher.Desktop.csproj'
    & dotnet publish $csproj `
        -c $Configuration -r win-x64 --self-contained true -o $publish `
        "-p:BaseOutputPath=$(Join-Path $artifacts 'build')/" `
        "-p:Version=$Version" "-p:FileVersion=$fileVersion"
    if ($LASTEXITCODE -ne 0) { throw 'Crimson Shift launcher publish failed.' }
}

# Required prebuilt Crimson Shift runtime executables & DLLs (binary release payload).
$requiredRuntimeFiles = @(
    'crimson_shift.exe',
    'crimson_shift_SpeechFacade_default.dll',
    'crimson_shift_XMediaFacade_default.dll',
    'rexgpu-fh1.dll',
    'rexruntime.dll',
    'shift_forzatech_render.dll',
    'shift_forzatech_audio.dll'
)
foreach ($name in $requiredRuntimeFiles) {
    $src = Join-Path $RuntimeDir $name
    if (-not (Test-Path -LiteralPath $src -PathType Leaf)) {
        throw "Required runtime file is missing: $src"
    }
    Copy-Item -LiteralPath $src -Destination (Join-Path $binOut $name) -Force
}

# Optional companion runtime files & MSVC redistributables when present.
$optionalRuntimeFiles = @(
    'gamecontrollerdb.txt',
    'vcruntime140.dll',
    'vcruntime140_1.dll',
    'vcruntime140_threads.dll',
    'msvcp140.dll',
    'msvcp140_1.dll',
    'msvcp140_2.dll',
    'msvcp140_atomic_wait.dll',
    'msvcp140_codecvt_ids.dll',
    'concrt140.dll',
    'vccorlib140.dll'
)
foreach ($name in $optionalRuntimeFiles) {
    $src = Join-Path $RuntimeDir $name
    if (Test-Path -LiteralPath $src -PathType Leaf) {
        Copy-Item -LiteralPath $src -Destination (Join-Path $binOut $name) -Force
    }
}

# Bundled upscaler runtimes (FSR / FidelityFX / DLSS) when present.
$upscalersDir = Join-Path $RuntimeDir 'upscalers'
if (Test-Path -LiteralPath $upscalersDir -PathType Container) {
    Copy-Item -LiteralPath $upscalersDir -Destination (Join-Path $binOut 'upscalers') -Recurse -Force
}

# Portable default marker so all user data stays under {install}/data/.
[IO.File]::WriteAllText((Join-Path $publish 'portable.txt'), '', [Text.UTF8Encoding]::new($false))

# Record clean-room binary release provenance.
$configOut = Join-Path $publish 'config'
[void](New-Item -ItemType Directory -Force -Path $configOut)
$git = Get-Command git.exe -ErrorAction Stop
$commit = @(& $git.Source -C $root rev-parse HEAD 2>$null | Select-Object -First 1)
if ($commit.Count -ne 1 -or $commit[0] -notmatch '^[0-9a-fA-F]{40}$') {
    throw 'Unable to record the Crimson Shift commit for the binary release.'
}
$provenance = [ordered]@{
    schema_version = 1
    release_kind = 'binary'
    product = 'Crimson Shift'
    title_id = '4D530910'
    version = $Version
    commit = $commit[0].ToLowerInvariant()
    dirty = (@(& $git.Source -C $root status --porcelain).Count -ne 0)
}
[IO.File]::WriteAllText(
    (Join-Path $configOut 'release-provenance.json'),
    ($provenance | ConvertTo-Json) + [Environment]::NewLine,
    [Text.UTF8Encoding]::new($false))

# Strict forbidden-content guard (zero retail discs/XEX, debug symbols, link libs, Android artifacts, user data).
$forbiddenExts = @('.iso', '.xex', '.xexp', '.pdb', '.obj', '.lib', '.so', '.apk', '.aab', '.idsig', '.keystore', '.jks', '.dex', '.dxil')
Get-ChildItem -LiteralPath $publish -Recurse -File | Where-Object {
    $_.Extension.ToLowerInvariant() -in $forbiddenExts
} | ForEach-Object { throw "Forbidden file entered binary release package: $($_.FullName)" }

foreach ($badPath in @('data', '.local', 'crimson-shift-source.zip')) {
    if (Test-Path -LiteralPath (Join-Path $publish $badPath)) {
        throw "Forbidden directory/archive entered binary release package: $badPath"
    }
}

New-DeterministicZip -SourceDirectory $publish -DestinationPath $releaseZip

$hash = (Get-FileHash -LiteralPath $releaseZip -Algorithm SHA256).Hash
[IO.File]::WriteAllText(
    "$releaseZip.sha256",
    "$($hash.ToLowerInvariant())  CrimsonShift-Launcher.zip`n",
    [Text.UTF8Encoding]::new($false))

[pscustomobject]@{
    launcher = Join-Path $publish 'CrimsonShiftLauncher.exe'
    runtime_dir = $binOut
    release = $releaseZip
    release_sha256 = $hash
}
