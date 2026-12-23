param(
    [string]$Cache = (Join-Path $env:LOCALAPPDATA 'd4r\nvxrt'),
    [string]$D4rRepo = '',
    [string]$Dxc = '',
    [ValidateSet('all', 'lite', 'full')][string]$Mode = 'all',
    [switch]$NoPointerClamp,
    [switch]$SkipWave64,
    [switch]$SkipParity,
    [switch]$NoCompile,
    [switch]$DryRun,
    [switch]$Rollback
)

$ErrorActionPreference = 'Stop'
$scriptDir = Join-Path $PSScriptRoot 'scripts'
$patchDir = Join-Path $PSScriptRoot 'patches'
$cachePath = [System.IO.Path]::GetFullPath($Cache)
$backupRoot = Join-Path $cachePath '.rdna4_opt_backup\initial'

if (-not (Test-Path (Join-Path $cachePath 'hlsl'))) {
    throw "d4r cache not found at '$cachePath' (missing hlsl\). Run d4r once first to generate your local cache."
}

if ($Rollback) {
    if (-not (Test-Path $backupRoot)) {
        throw "No backup found at '$backupRoot'; cannot rollback."
    }
    Write-Host "Restoring original cache state from $backupRoot ..."
    foreach ($sub in @('hlsl', 'dxil', 'groups')) {
        $src = Join-Path $backupRoot $sub
        $dst = Join-Path $cachePath $sub
        if (Test-Path $src) {
            if (Test-Path $dst) { Remove-Item -Recurse -Force $dst }
            Copy-Item -Recurse -Force $src $dst
        }
    }
    $metaBak = Join-Path $backupRoot 'kernels_meta'
    if (Test-Path $metaBak) {
        Get-ChildItem $metaBak -Recurse -Filter '*.meta' | ForEach-Object {
            $rel = $_.FullName.Substring($metaBak.Length + 1)
            $dst = Join-Path (Join-Path $cachePath 'kernels') $rel
            New-Item -ItemType Directory -Force (Split-Path $dst -Parent) | Out-Null
            Copy-Item -Force $_.FullName $dst
        }
    }
    Write-Host "Rollback complete."
    exit 0
}

# Locate Python
$py = ''
foreach ($cand in @('python', 'python3', 'py')) {
    $cmd = Get-Command $cand -ErrorAction SilentlyContinue
    if ($cmd -and $cmd.Source -notmatch 'WindowsApps') {
        $py = $cmd.Source
        break
    }
}
if (-not $py) {
    $localPy = Get-ChildItem "$env:LOCALAPPDATA\Python\bin\python.exe", "$env:LOCALAPPDATA\Programs\Python\Python*\python.exe" -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($localPy) { $py = $localPy.FullName }
}
if (-not $py) {
    throw "Python 3 not found. Install Python 3.10+ and re-run."
}

# Auto-detect dxc.exe (optional; host JITs missing DXILs on first launch if absent)
if (-not $Dxc) {
    $dxcCmd = Get-Command dxc.exe -ErrorAction SilentlyContinue
    if ($dxcCmd) { $Dxc = $dxcCmd.Source }
    elseif (Test-Path (Join-Path $PSScriptRoot 'dxc\dxc.exe')) { $Dxc = Join-Path $PSScriptRoot 'dxc\dxc.exe' }
    elseif ($env:VULKAN_SDK -and (Test-Path "$env:VULKAN_SDK\Bin\dxc.exe")) { $Dxc = "$env:VULKAN_SDK\Bin\dxc.exe" }
}
if ($Dxc -and (Test-Path $Dxc)) {
    Write-Host "DXC: $Dxc"
} else {
    Write-Host "DXC: not found (HLSL patches will still apply; d4r host will JIT DXIL on first run)"
    $Dxc = ''
}

# Backup original cache once (never overwrite initial backup)
if (-not $DryRun -and -not (Test-Path $backupRoot)) {
    Write-Host "Backing up initial cache to $backupRoot ..."
    New-Item -ItemType Directory -Force $backupRoot | Out-Null
    foreach ($sub in @('hlsl', 'dxil', 'groups')) {
        $src = Join-Path $cachePath $sub
        if (Test-Path $src) {
            Copy-Item -Recurse -Force $src (Join-Path $backupRoot $sub)
        }
    }
    $kernSrc = Join-Path $cachePath 'kernels'
    if (Test-Path $kernSrc) {
        $metaBak = Join-Path $backupRoot 'kernels_meta'
        Get-ChildItem $kernSrc -Recurse -Filter '*.meta' | ForEach-Object {
            $rel = $_.FullName.Substring($kernSrc.Length + 1)
            $dst = Join-Path $metaBak $rel
            New-Item -ItemType Directory -Force (Split-Path $dst -Parent) | Out-Null
            Copy-Item -Force $_.FullName $dst
        }
    }
}

$dryArg = if ($DryRun) { @('--dry-run') } else { @() }

# Step 1: Optional source-driven passes (requires user's local countervolts/d4r clone)
if ($D4rRepo) {
    $repoPath = (Resolve-Path $D4rRepo).Path
    Write-Host "`n[1/3] Running d4r-repo passes (DL1 convs, decoder groups, Full hw blend)..."
    Write-Host "  Note: ensure patches 01/02/03 from $patchDir are already applied to $repoPath (commit d17fb5f)."
    $dxcArgs = if ($Dxc) { @('--dxc', $Dxc) } else { @() }
    & $py (Join-Path $scriptDir 'refresh_dl1_convs.py') --d4r-repo $repoPath --cache $cachePath @dxcArgs @dryArg
    if ($LASTEXITCODE -ne 0) { throw "refresh_dl1_convs failed" }
    & $py (Join-Path $scriptDir 'gen_dxil_dec_groups.py') --d4r-repo $repoPath --cache $cachePath @dxcArgs @dryArg
    if ($LASTEXITCODE -ne 0) { throw "gen_dxil_dec_groups failed" }
    if ($Mode -in @('all', 'full')) {
        & $py (Join-Path $scriptDir 'gen_hw_blend.py') --d4r-repo $repoPath --cache $cachePath @dryArg
        if ($LASTEXITCODE -ne 0) { throw "gen_hw_blend failed" }
    }
} else {
    Write-Host "`n[1/3] Skipping d4r-repo passes (no -D4rRepo supplied; pass -D4rRepo <path> to also rebuild DL1 convs / decoder groups / Full hw blend)."
}

# Step 2: Verified 2026-12-13 cache HLSL patches (idempotent)
Write-Host "`n[2/3] Applying 2026-12-13 RDNA 4 HLSL optimizations (mode=$Mode)..."
$p13Args = @('--cache', $cachePath, '--mode', $Mode)
if ($Dxc -and -not $NoCompile) { $p13Args += @('--compile', '--dxc', $Dxc) }
if ($DryRun) { $p13Args += '--dry-run' }
& $py (Join-Path $scriptDir 'apply_20261213_patches.py') @p13Args
if ($LASTEXITCODE -ne 0) { throw "apply_20261213_patches failed" }

# Step 3: Selective WaveSize(64) + D3D12 parity overrides (+ optional no-pointer-clamp)
Write-Host "`n[3/3] Applying selective WaveSize(64) & D3D12 parity overrides..."
$w64Args = @('--cache', $cachePath)
if ($SkipWave64) { $w64Args += '--skip-wave64' }
if ($SkipParity) { $w64Args += '--skip-parity' }
if ($NoPointerClamp) { $w64Args += '--no-pointer-clamp' }
if ($DryRun) { $w64Args += '--dry-run' }
& $py (Join-Path $scriptDir 'apply_wave64_parity.py') @w64Args
if ($LASTEXITCODE -ne 0) { throw "apply_wave64_parity failed" }

Write-Host "`nDone! Use '-Rollback' anytime to restore your initial backup."
