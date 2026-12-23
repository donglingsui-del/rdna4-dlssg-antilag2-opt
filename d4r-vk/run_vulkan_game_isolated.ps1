#requires -Version 5.1
<#
  Launch a Vulkan game with VkLayer_nvxrt.dll loaded ONLY in that game process.

  No system/user environment variable and no Vulkan registry key is written. Variables changed
  here are restored when this launcher exits; the child process keeps the copy it received.

  Defaults:
    layer   : this script's directory (VkLayer_nvxrt.dll + nvxrt_layer.json)
    configs : .\configs\P.json | E.json
    cache   : %LOCALAPPDATA%\d4r\nvxrt_vk   (never the DX12 %LOCALAPPDATA%\d4r\nvxrt)
    log     : %LOCALAPPDATA%\d4r\logs\nvxrt_vk.log
#>
[CmdletBinding()]
param(
    [string]$GameExe = '',
    [string]$GameArgs = '',
    [ValidateSet('P', 'E')][string]$Config = 'P',
    [string]$LayerDir = '',
    [string]$ConfigDir = '',
    [string]$CacheDir = '',
    [string]$LogPath = '',
    [switch]$Validation,
    [switch]$Wait,
    [string]$StdOut = '',
    [string]$StdErr = ''
)
$ErrorActionPreference = 'Stop'

function Get-FullPath {
    param([string]$Path)
    if ([string]::IsNullOrWhiteSpace($Path)) { return '' }
    $p = $Path.Trim().Trim('"')
    if (-not [System.IO.Path]::IsPathRooted($p)) {
        $p = Join-Path (Get-Location).ProviderPath $p
    }
    return [System.IO.Path]::GetFullPath($p)
}

if ([string]::IsNullOrWhiteSpace($LayerDir)) { $LayerDir = $PSScriptRoot }
if ([string]::IsNullOrWhiteSpace($ConfigDir)) { $ConfigDir = Join-Path $PSScriptRoot 'configs' }
if ([string]::IsNullOrWhiteSpace($CacheDir)) {
    if ([string]::IsNullOrWhiteSpace($env:LOCALAPPDATA)) { throw 'LOCALAPPDATA is not set; pass -CacheDir' }
    $CacheDir = Join-Path $env:LOCALAPPDATA 'd4r\nvxrt_vk'
}
if ([string]::IsNullOrWhiteSpace($LogPath)) {
    if ([string]::IsNullOrWhiteSpace($env:LOCALAPPDATA)) { throw 'LOCALAPPDATA is not set; pass -LogPath' }
    $LogPath = Join-Path $env:LOCALAPPDATA 'd4r\logs\nvxrt_vk.log'
}
if ([string]::IsNullOrWhiteSpace($GameExe)) {
    $exeFile = Join-Path $PSScriptRoot 'vk_game_exe.txt'
    if (Test-Path -LiteralPath $exeFile -PathType Leaf) {
        $GameExe = ([string](Get-Content -LiteralPath $exeFile -TotalCount 1))
    }
}
$GameExe = ([string]$GameExe).Trim().Trim('"')
if ([string]::IsNullOrWhiteSpace($GameExe)) {
    throw 'no game exe: drag a .exe onto launch_vk_P.bat/launch_vk_E.bat, create vk_game_exe.txt next to them, or pass -GameExe'
}
$GameExe = Get-FullPath $GameExe
if (-not (Test-Path -LiteralPath $GameExe -PathType Leaf)) { throw "game exe not found: $GameExe" }

$LayerDir = Get-FullPath $LayerDir
$ConfigDir = Get-FullPath $ConfigDir
$CacheDir = Get-FullPath $CacheDir
$LogPath = Get-FullPath $LogPath
if (-not (Test-Path -LiteralPath (Join-Path $LayerDir 'VkLayer_nvxrt.dll') -PathType Leaf)) {
    throw "missing VkLayer_nvxrt.dll in layer dir: $LayerDir"
}
if (-not (Test-Path -LiteralPath (Join-Path $LayerDir 'nvxrt_layer.json') -PathType Leaf)) {
    throw "missing nvxrt_layer.json in layer dir: $LayerDir"
}
$cfgFile = Join-Path $ConfigDir ($Config + '.json')
if (-not (Test-Path -LiteralPath $cfgFile -PathType Leaf)) { throw "missing config: $cfgFile" }
$cfg = Get-Content -Raw -LiteralPath $cfgFile -Encoding UTF8 | ConvertFrom-Json

foreach ($dir in @(
        $CacheDir,
        (Split-Path -Parent $LogPath),
        $(if ($StdOut) { Split-Path -Parent (Get-FullPath $StdOut) }),
        $(if ($StdErr) { Split-Path -Parent (Get-FullPath $StdErr) })
    )) {
    if ($dir -and -not (Test-Path -LiteralPath $dir -PathType Container)) {
        New-Item -ItemType Directory -Force -Path $dir | Out-Null
    }
}
if (-not (Test-Path -LiteralPath (Join-Path $CacheDir 'arch') -PathType Leaf) -or
    -not (Test-Path -LiteralPath (Join-Path $CacheDir 'kernels') -PathType Container)) {
    Write-Warning ("Vulkan SPIR-V cache at '{0}' looks incomplete (need arch and kernels). Run build_vk_cache.ps1 to generate it before launching." -f $CacheDir)
}

$profileKeys = @()
if ($cfg.env) { $profileKeys = @($cfg.env.PSObject.Properties | ForEach-Object { $_.Name }) }
$baseManaged = @(
    'PATH', 'VK_ADD_LAYER_PATH', 'VK_INSTANCE_LAYERS', 'VK_LOADER_DEBUG',
    'NVXRT_ENABLE', 'NVXRT_DISABLE', 'NVXRT_CACHE', 'NVXRT_LOG',
    'NVXRT_WAVE64', 'NVXRT_TEX', 'NVXRT_ACC', 'NVXRT_SHADOW', 'NVXRT_SHADOW_LOG',
    'NVXRT_TIMING', 'NVXRT_TRACE', 'NVXRT_SERIALIZE', 'NVXRT_EXEC', 'NVXRT_FEATURE_LOG'
)
$managed = @($baseManaged + $profileKeys | Select-Object -Unique)
$saved = @{}
foreach ($n in $managed) { $saved[$n] = [Environment]::GetEnvironmentVariable($n, 'Process') }

function Set-ProcessVar {
    param([string]$Name, [AllowNull()][string]$Value)
    if ($null -eq $Value) {
        [Environment]::SetEnvironmentVariable($Name, $null, 'Process')
    } else {
        [Environment]::SetEnvironmentVariable($Name, $Value, 'Process')
    }
}

$exitCode = 0
try {
    $layers = 'VK_LAYER_NVXRT_nvx'
    if ($Validation) { $layers = $layers + ';VK_LAYER_KHRONOS_validation' }
    $oldPath = [Environment]::GetEnvironmentVariable('PATH', 'Process')
    if ($oldPath) { Set-ProcessVar 'PATH' ($LayerDir + ';' + $oldPath) }
    else { Set-ProcessVar 'PATH' $LayerDir }
    [Environment]::SetEnvironmentVariable('VK_LOADER_DEBUG', $null, 'Process')
    Set-ProcessVar 'VK_ADD_LAYER_PATH' $LayerDir
    Set-ProcessVar 'VK_INSTANCE_LAYERS' $layers
    Set-ProcessVar 'NVXRT_ENABLE' '1'
    Set-ProcessVar 'NVXRT_DISABLE' $null
    Set-ProcessVar 'NVXRT_CACHE' $CacheDir
    Set-ProcessVar 'NVXRT_LOG' $LogPath
    foreach ($n in @('NVXRT_WAVE64', 'NVXRT_TEX', 'NVXRT_ACC', 'NVXRT_SHADOW', 'NVXRT_SHADOW_LOG',
                     'NVXRT_TIMING', 'NVXRT_TRACE', 'NVXRT_SERIALIZE', 'NVXRT_EXEC', 'NVXRT_FEATURE_LOG')) {
        Set-ProcessVar $n $null
    }
    if ($cfg.env) {
        foreach ($p in $cfg.env.PSObject.Properties) {
            $v = [string]$p.Value
            if ($v -eq '') { Set-ProcessVar $p.Name $null } else { Set-ProcessVar $p.Name $v }
        }
    }

    Write-Host ("launch profile {0}: {1}" -f $Config, $cfg.description)
    Write-Host ("  exe   : {0} {1}" -f $GameExe, $GameArgs)
    Write-Host ("  layer : {0} ({1})" -f $LayerDir, $layers)
    Write-Host ("  cache : {0}" -f $CacheDir)
    Write-Host ("  log   : {0}" -f $LogPath)
    Write-Host ("  NVXRT_WAVE64={0} NVXRT_TEX={1} NVXRT_ACC={2}" -f `
        [Environment]::GetEnvironmentVariable('NVXRT_WAVE64', 'Process'), `
        [Environment]::GetEnvironmentVariable('NVXRT_TEX', 'Process'), `
        [Environment]::GetEnvironmentVariable('NVXRT_ACC', 'Process'))

    $sp = @{ FilePath = $GameExe; WorkingDirectory = (Split-Path -Parent $GameExe); PassThru = $true }
    if ($GameArgs) { $sp.ArgumentList = $GameArgs }
    if ($StdOut) { $sp.RedirectStandardOutput = (Get-FullPath $StdOut) }
    if ($StdErr) { $sp.RedirectStandardError = (Get-FullPath $StdErr) }
    if ($Wait) { $sp.Wait = $true }
    $proc = Start-Process @sp
    if ($Wait -and $proc) { $exitCode = $proc.ExitCode }
} finally {
    foreach ($n in $managed) { Set-ProcessVar $n $saved[$n] }
}
if ($Wait) { exit $exitCode }
