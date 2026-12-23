#requires -Version 5.1
<#
  Build the local Vulkan SPIR-V cache (%LOCALAPPDATA%\d4r\nvxrt_vk) from the user's own
  nvngx_dlssg.dll and a local clone of countervolts/d4r (commit d17fb5f).

  Does NOT touch the DX12 cache (%LOCALAPPDATA%\d4r\nvxrt). DX12 and Vulkan caches must stay separate.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$D4rRepo,
    [string]$LiteDll = '',
    [string]$FullDll = '',
    [string]$ScanExe = '',
    [string]$CacheDir = '',
    [string]$Python = '',
    [switch]$Clean
)
$ErrorActionPreference = 'Stop'

$repo = (Resolve-Path $D4rRepo).Path
$transDir = Join-Path $repo 'fg\dlssg\translator'
$t1Dir = Join-Path $repo 'fg\dlssg\t1'
if (-not (Test-Path (Join-Path $transDir 'build_cache.py'))) {
    throw "d4r translator not found at $transDir (clone countervolts/d4r at commit d17fb5f)"
}
if (-not $LiteDll -and -not $FullDll) {
    throw "Provide -LiteDll <path\to\lite\nvngx_dlssg.dll> and/or -FullDll <path\to\full\nvngx_dlssg.dll>"
}

if (-not $ScanExe) {
    $candidates = @(
        (Join-Path $PSScriptRoot 'nvxrt-scan.exe'),
        (Join-Path $PSScriptRoot 'out\nvxrt-scan.exe')
    )
    foreach ($c in $candidates) {
        if (Test-Path -LiteralPath $c -PathType Leaf) { $ScanExe = $c; break }
    }
    if (-not $ScanExe) { throw "nvxrt-scan.exe not found; pass -ScanExe or build it with build_vk_layer.ps1" }
}
$ScanExe = (Resolve-Path $ScanExe).Path

if (-not $Python) {
    foreach ($cand in @('python3', 'py', 'python')) {
        $cmd = Get-Command $cand -ErrorAction SilentlyContinue
        if ($cmd -and $cmd.Source -notmatch 'WindowsApps') { $Python = $cmd.Source; break }
    }
    if (-not $Python -and (Test-Path "$env:LOCALAPPDATA\Python\bin\python.exe")) {
        $Python = "$env:LOCALAPPDATA\Python\bin\python.exe"
    }
    if (-not $Python) { throw "Python 3.10+ not found; pass -Python <path\to\python.exe>" }
}

if (-not (Get-Command glslangValidator.exe -ErrorAction SilentlyContinue)) {
    if ($env:VULKAN_SDK -and (Test-Path "$env:VULKAN_SDK\Bin\glslangValidator.exe")) {
        $env:PATH = "$env:VULKAN_SDK\Bin;$env:PATH"
    } else {
        throw "glslangValidator.exe not found; install the LunarG Vulkan SDK or add it to PATH"
    }
}

if (-not $CacheDir) {
    if (-not $env:LOCALAPPDATA) { throw "LOCALAPPDATA is not set; pass -CacheDir" }
    $CacheDir = Join-Path $env:LOCALAPPDATA 'd4r\nvxrt_vk'
}
$CacheDir = [System.IO.Path]::GetFullPath($CacheDir)
$dx12Default = if ($env:LOCALAPPDATA) { [System.IO.Path]::GetFullPath((Join-Path $env:LOCALAPPDATA 'd4r\nvxrt')) } else { '' }
if ($dx12Default -and ($CacheDir -ieq $dx12Default)) {
    throw "Refusing to write Vulkan SPIR-V cache into the DX12 cache directory: $CacheDir"
}

if ($Clean -and (Test-Path -LiteralPath $CacheDir)) {
    Remove-Item -Recurse -Force -LiteralPath $CacheDir
}
New-Item -ItemType Directory -Force -Path $CacheDir | Out-Null
Set-Content -Path (Join-Path $CacheDir 'arch') -Value 'gfx12' -Encoding ASCII

$env:NVXRT_T1_DIR = $t1Dir
$env:PTXC_LAYOUT = 'gfx12'

function Invoke-Step {
    param([string]$Label, [scriptblock]$Cmd)
    Write-Host ">> $Label"
    & $Cmd
    if ($LASTEXITCODE -ne 0) { throw "$Label failed (exit $LASTEXITCODE)" }
}

if ($LiteDll) {
    $lite = (Resolve-Path $LiteDll).Path
    Invoke-Step "nvxrt-scan (Lite)" { & $ScanExe $lite $CacheDir }
}
if ($FullDll) {
    $full = (Resolve-Path $FullDll).Path
    Invoke-Step "nvxrt-scan (Full)" { & $ScanExe $full $CacheDir }
}

$pyArgsPrefix = if ((Split-Path -Leaf $Python) -ieq 'py.exe') { @('-3', '-I') } else { @('-I') }
Invoke-Step "build_cache.py" { & $Python @pyArgsPrefix (Join-Path $transDir 'build_cache.py') $CacheDir }
Invoke-Step "t1_apply.py (exact)" { & $Python @pyArgsPrefix (Join-Path $transDir 't1_apply.py') $CacheDir $t1Dir }
Invoke-Step "t1_apply.py (fast)" { & $Python @pyArgsPrefix (Join-Path $transDir 't1_apply.py') $CacheDir $t1Dir --acc fast }

# Optional Full-model (310.7.0) hardware-filter blend variant (99eae6a2.hw.spv) used by profile P
$hwScript = Join-Path (Split-Path -Parent $PSScriptRoot) 'd4r-opt\scripts\gen_hw_blend.py'
if (Test-Path -LiteralPath $hwScript -PathType Leaf) {
    Invoke-Step "gen_hw_blend.py (99eae6a2.hw.spv)" { & $Python @pyArgsPrefix $hwScript --d4r-repo $repo --cache $CacheDir }
}

# RDNA 4 (64 CU): persistent grid-barrier kernel dl2_b1c2 must fit resident workgroups (112 -> 64)
$meta = Join-Path $CacheDir 'groups\dl2_b1c2.meta'
if (Test-Path -LiteralPath $meta -PathType Leaf) {
    $content = Get-Content -Raw -LiteralPath $meta
    $updated = $content -replace '(?m)^grid 112 1 1(\r?)$', 'grid 64 1 1$1'
    if ($updated -ne $content) {
        [System.IO.File]::WriteAllText($meta, $updated, (New-Object System.Text.UTF8Encoding($false)))
        Write-Host ">> Patched groups\dl2_b1c2.meta: grid 112 1 1 -> grid 64 1 1"
    } else {
        Write-Host ">> groups\dl2_b1c2.meta already patched or differs from grid 112 1 1"
    }
}

$spvCount = (Get-ChildItem -LiteralPath (Join-Path $CacheDir 'kernels') -Recurse -Filter '*.spv' -ErrorAction SilentlyContinue | Measure-Object).Count
$grpCount = (Get-ChildItem -LiteralPath (Join-Path $CacheDir 'groups') -Filter '*.spv' -ErrorAction SilentlyContinue | Measure-Object).Count
Write-Host "Done: Vulkan cache ready at $CacheDir ($spvCount kernel .spv, $grpCount group .spv)"
