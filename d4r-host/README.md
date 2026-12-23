# d4r 双模 Host DLL（DX12 + Vulkan）源码与构建说明

本目录提供与发布的 `_nvngx.dll_dlssg_host.dll`（Release `-O2 -s` 去符号版）**逐字节源码对应**的 GPL-3.0 补丁，基于 **`countervolts/d4r` commit `d17fb5f`**。

## 包含文件

- `d4r-host-dualmode.patch`：`d17fb5f` 到双模 host 的完整 `git diff`（`fg/dlssg/host/{dlssg_host.cpp, cubin_d3d12.cpp, cubin_d3d12.h}`）：
  - 在原有 19 个 D3D12 导出基础上，新增 17 个 `NVSDK_NGX_VULKAN_*` 导出；
  - 保留 NVAPI `0x190 → 0x1b0` 架构伪装（支持 Full 310.7.0）；
  - 包含精确 `nvx_p64` 偏移扫描、DXIL 状态惰性跟踪、纯融合 decoder group (`dxTryDecoderGroup`)、`PtrHeapMB` 默认优化与相对路径解析修复（`Next`/`FG`/`d4r.ini` 优先查 DLL 同目录）；
  - `v1.1.0` 起将 `VkLayer_nvxrt.dll` 未加载提示统一改为通用启动器指引（`launch_vk_P.bat` / `launch_vk_E.bat`）。
  - *注意*：不包含任何个人本机调试路径，也不包含未找到源码的私有 `CopyFmt` 试验补丁（严守 GPL-3.0 源码对应要求）。
- `build_host.ps1`：使用 MinGW-w64 + Vulkan SDK 头文件编译 stripped DLL（无 `-g`，含 `-s`）。
- `d4r-nvxrt-vulkan-rdna4.patch`：`VkLayer_nvxrt.dll` 对应补丁（修复 `nvxrt.cpp` 在 `DestroyInstance`/`DestroyDevice` 的 UAF，以及合并独立 Vulkan 1.2/1.3 特性结构体）；构建与启动脚本见 [d4r-vk/](../d4r-vk/)。

## 复现构建

```powershell
git clone https://github.com/countervolts/d4r.git
cd d4r
git checkout d17fb5f
git apply path\to\d4r-host\d4r-host-dualmode.patch

# 需要 MinGW-w64 (x86_64-w64-mingw32-g++) 与 LunarG Vulkan SDK 头文件
powershell -NoProfile -ExecutionPolicy Bypass -File path\to\d4r-host\build_host.ps1 -D4rRepo .
```

> 说明：上游 `countervolts/d4r` 的 Windows Release 本身也是 DLL 分发（`dxgi.dll` 等 + 自动下载 `nvngx_dlssg.dll`），`-asi` 只是给已有 OptiScaler 用户准备的可选包。本补丁版 `_nvngx.dll_dlssg_host.dll` 需配合 [configs/dlssg_host.ini](../configs/dlssg_host.ini) 与 [configs/d4r.ini](../configs/d4r.ini) 放置在 `OptiScaler\custom\d4r\dlssg\` 下使用。
