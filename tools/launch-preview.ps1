[CmdletBinding()]
param(
    [ValidateSet('Release', 'RelWithDebInfo')]
    [string]$Configuration = 'Release',
    [string]$GameRoot,
    [string]$StateRoot,
    [string]$BuildDirectory,
    [string]$RenderDocCommand,
    [string]$RenderDocCapturePrefix,
    [string]$NsightCommand,
    [string]$NsightOutputDir,
    [int]$NsightStartAfterFrames = 0,
    [ValidateRange(1, 10)]
    [int]$NsightFrames = 1,
    [ValidateRange(1, 3600)]
    [int]$RenderTestTimeoutSeconds,
    [switch]$RecordSession,
    [string]$ShaderPack,
    [string]$CatalogPath,
    [switch]$SkipShaderPreparation,
    [string[]]$GameArguments = @(),
    [string]$GameArgumentsJson,
    [switch]$Json,
    [switch]$Hidden
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$resolvedBuildDirectory = if ($BuildDirectory) {
    (Resolve-Path -LiteralPath $BuildDirectory).Path
} else {
    Join-Path $repoRoot ('out/build/win-amd64-' + $Configuration.ToLowerInvariant())
}
$executable = Join-Path $resolvedBuildDirectory 'crimson_shift.exe'
$resolvedGameRoot = if ($GameRoot) {
    [IO.Path]::GetFullPath($GameRoot)
} else {
    Join-Path $repoRoot '.local/game/disc'
}
$resolvedStateRoot = if ($StateRoot) {
    [IO.Path]::GetFullPath($StateRoot)
} else {
    Join-Path $repoRoot '.local/preview'
}

if (-not (Test-Path -LiteralPath $executable -PathType Leaf)) {
    throw "Crimson Shift has not been built at $executable. Run tools/build-preview.ps1 first."
}
if (-not (Test-Path -LiteralPath (Join-Path $resolvedGameRoot 'default.xex') -PathType Leaf)) {
    throw "FM4 Disc 1 files are missing at $resolvedGameRoot (default.xex not found)."
}
$tuDir = Join-Path (Split-Path -Parent $resolvedGameRoot) 'update/disc001'
foreach ($xexp in @('default.xexp', 'XMediaFacade_default.xexp', 'SpeechFacade_default.xexp')) {
    if (-not (Test-Path -LiteralPath (Join-Path $tuDir $xexp) -PathType Leaf)) {
        throw "FM4 TU v4 patch missing: $(Join-Path $tuDir $xexp)"
    }
}
if (@(Get-Process -Name 'crimson_shift' -ErrorAction SilentlyContinue).Count -ne 0) {
    throw 'Crimson Shift is already running.'
}

# Safety guard: refuse to write directly into read-only pinned seeds.
$seedsDir = [IO.Path]::GetFullPath((Join-Path $repoRoot '.local/seeds'))
if ($resolvedStateRoot.StartsWith($seedsDir, [StringComparison]::OrdinalIgnoreCase)) {
    throw "Refusing to launch directly against read-only seed directory: $resolvedStateRoot"
}

foreach ($sub in @('', 'cache', 'config', 'crashes', 'logs', 'reports', 'user')) {
    $dir = if ($sub) { Join-Path $resolvedStateRoot $sub } else { $resolvedStateRoot }
    [void](New-Item -ItemType Directory -Force -Path $dir)
}

# Prepare AOT fm4-artifacts.json shader pack receipt & persistent Vulkan pipeline cache directory
# (matching horizon1-recomp/tools/launch-preview.ps1).
$stagedNativeShaderPack = $null
$stagedNativePipelineCache = $null
if (-not $SkipShaderPreparation) {
    $prepParams = @{
        StateRoot  = $resolvedStateRoot
        GameRoot   = $resolvedGameRoot
        JsonEvents = [bool]$Json
    }
    if ($ShaderPack) { $prepParams['ShaderPack'] = $ShaderPack }
    if ($CatalogPath) { $prepParams['CatalogPath'] = $CatalogPath }
    & (Join-Path $PSScriptRoot 'prepare-fm4-shaders.ps1') @prepParams
    $stagedNativeShaderPack = Join-Path $resolvedStateRoot 'cache/fm4-artifacts.json'
    $stagedNativePipelineCache = Join-Path $resolvedStateRoot 'cache'
}

# Automatic non-destructive save backup before interactive launch
$userDir = Join-Path $resolvedStateRoot 'user'
$backupStamp = (Get-Date).ToUniversalTime().ToString('yyyyMMddTHHmmssZ')
$backupRoot = Join-Path $resolvedStateRoot 'backups'
if ((Get-ChildItem -LiteralPath $userDir -ErrorAction SilentlyContinue | Measure-Object).Count -gt 0) {
    $backupDst = Join-Path $backupRoot $backupStamp
    [void](New-Item -ItemType Directory -Force -Path $backupDst)
    Copy-Item -Path (Join-Path $userDir '*') -Destination $backupDst -Recurse -Force -ErrorAction SilentlyContinue
}

$extraArgs = @($GameArguments)
if ($GameArgumentsJson) {
    $extraArgs += @(ConvertFrom-Json -InputObject $GameArgumentsJson)
}
if ($RecordSession) {
    $extraArgs += '--crimson_session_record=true'
}
if ($Hidden) {
    $extraArgs += '--headless_hidden_window=true'
}

$launchArgs = @(
    "--game_data_root=$resolvedGameRoot",
    "--update_data_root=$tuDir",
    "--user_data_root=$userDir",
    '--xex_apply_patches=true',
    '--xam_xstudio_request_unsupported=true',
    '--gpu_backend=vulkan',
    "--log_file=$(Join-Path $resolvedStateRoot 'logs/runtime.log')",
    "--perf_log_csv=$(Join-Path $resolvedStateRoot 'logs/perf.perf.csv')"
) + $extraArgs

$finalExe = $executable
$finalArgs = $launchArgs
if ($RenderDocCommand) {
    $finalExe = $RenderDocCommand
    $prefix = if ($RenderDocCapturePrefix) { $RenderDocCapturePrefix } else { Join-Path $resolvedStateRoot 'reports/rdoc' }
    $finalArgs = @('capture', '-c', $prefix, '--', $executable) + $launchArgs
} elseif ($NsightCommand) {
    $finalExe = $NsightCommand
    $nsOut = if ($NsightOutputDir) { $NsightOutputDir } else { Join-Path $resolvedStateRoot 'reports/nsight' }
    [void](New-Item -ItemType Directory -Force -Path $nsOut)
    $finalArgs = @(
        'launch', '--activity=GPU Trace Profiler',
        "--output-dir=$nsOut",
        "--start-after-frames=$NsightStartAfterFrames",
        "--num-frames=$NsightFrames",
        '--', $executable
    ) + $launchArgs
}

$proc = Start-Process -FilePath $finalExe -ArgumentList $finalArgs -WorkingDirectory $resolvedBuildDirectory -PassThru
if ($RenderTestTimeoutSeconds) {
    if (-not $proc.WaitForExit($RenderTestTimeoutSeconds * 1000)) {
        Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue
        throw "Crimson Shift timed out after $RenderTestTimeoutSeconds s"
    }
} else {
    $proc.WaitForExit()
}

if ($Json) {
    @{
        executable        = $executable
        state_root        = $resolvedStateRoot
        shader_artifacts  = $stagedNativeShaderPack
        pipeline_cache    = $stagedNativePipelineCache
        exit_code         = $proc.ExitCode
    } | ConvertTo-Json -Compress
}
exit $proc.ExitCode
