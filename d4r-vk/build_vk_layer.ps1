param(
    [Parameter(Mandatory = $true)][string]$D4rRepo,
    [string]$OutDir = "$PSScriptRoot\out",
    [string]$VulkanInclude = "",
    [string]$Gxx = ""
)
$ErrorActionPreference = 'Stop'

$repo = (Resolve-Path $D4rRepo).Path
$nvxrtDir = Join-Path $repo 'fg\dlssg\nvxrt'
if (-not (Test-Path (Join-Path $nvxrtDir 'nvxrt.cpp'))) {
    throw "d4r nvxrt source not found at $nvxrtDir (apply d4r-host\d4r-nvxrt-vulkan-rdna4.patch to commit d17fb5f first)"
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
$outPath = (Resolve-Path $OutDir).Path
$layerDll = Join-Path $outPath 'VkLayer_nvxrt.dll'
$scanExe = Join-Path $outPath 'nvxrt-scan.exe'

# Build release stripped static binaries (-O2 -s -static, NO -g) so no local debug paths or libwinpthread-1.dll are needed
& $Gxx -std=c++17 -O2 -s -w -I $VulkanInclude -shared -static -static-libgcc -static-libstdc++ `
    -o $layerDll `
    (Join-Path $nvxrtDir 'nvxrt.cpp') `
    (Join-Path $nvxrtDir 'util.cpp')
if ($LASTEXITCODE -ne 0) { throw "VkLayer_nvxrt.dll build failed with exit code $LASTEXITCODE" }

& $Gxx -std=c++17 -O2 -s -w -I $VulkanInclude -static -static-libgcc -static-libstdc++ `
    -o $scanExe `
    (Join-Path $nvxrtDir 'scan.cpp') `
    (Join-Path $nvxrtDir 'util.cpp')
if ($LASTEXITCODE -ne 0) { throw "nvxrt-scan.exe build failed with exit code $LASTEXITCODE" }

foreach ($p in @($layerDll, $scanExe)) {
    $fi = Get-Item $p
    $sha = (Get-FileHash $p -Algorithm SHA256).Hash
    Write-Host "Built: $p ($($fi.Length) B) SHA256=$sha"
}
