param(
    [Parameter(Mandatory=$true)][string]$D4rRepo,
    [string]$OutDir = "$PSScriptRoot\out",
    [string]$VulkanInclude = "",
    [string]$Gxx = ""
)
$ErrorActionPreference = 'Stop'

$repo = (Resolve-Path $D4rRepo).Path
$hostDir = Join-Path $repo 'fg\dlssg\host'
$utilCpp = Join-Path $repo 'fg\dlssg\nvxrt\util.cpp'
if (-not (Test-Path (Join-Path $hostDir 'dlssg_host.cpp'))) {
    throw "d4r host source not found at $hostDir (apply d4r-host-dualmode.patch to commit d17fb5f first)"
}

if (-not $Gxx) {
    $cmd = Get-Command x86_64-w64-mingw32-g++ -ErrorAction SilentlyContinue
    if (-not $cmd) { $cmd = Get-Command g++ -ErrorAction SilentlyContinue }
    if (-not $cmd) { throw "MinGW-w64 g++ not found on PATH; pass -Gxx" }
    $Gxx = $cmd.Source
}

if (-not $VulkanInclude) {
    if ($env:VULKAN_SDK -and (Test-Path "$env:VULKAN_SDK\Include\vulkan\vulkan.h")) {
        $VulkanInclude = "$env:VULKAN_SDK\Include"
    } else {
        throw "Vulkan SDK headers not found; set VULKAN_SDK or pass -VulkanInclude"
    }
}

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$outDll = Join-Path (Resolve-Path $OutDir).Path '_nvngx.dll_dlssg_host.dll'

# Build release stripped DLL (-O2 -s, NO -g) so no local debug paths are embedded
& $Gxx -std=c++17 -O2 -s -w -I $hostDir -I $VulkanInclude -shared -static -static-libgcc -static-libstdc++ `
    -o $outDll `
    (Join-Path $hostDir 'dlssg_host.cpp') `
    (Join-Path $hostDir 'cubin_d3d12.cpp') `
    $utilCpp `
    -ldxguid -luuid -lsetupapi

if ($LASTEXITCODE -ne 0) { throw "build failed with exit code $LASTEXITCODE" }
$fi = Get-Item $outDll
$sha = (Get-FileHash $outDll -Algorithm SHA256).Hash
Write-Host "Built: $outDll ($($fi.Length) B) SHA256=$sha"
