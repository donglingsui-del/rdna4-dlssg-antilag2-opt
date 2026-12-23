# d4r Vulkan 后端（`VkLayer_nvxrt.dll`）与启动脚本【实验性支持】

> [!WARNING]
> **实验性支持说明**
> - 本分支的 Vulkan DLSS-MFG 仅在菜单界面验证过可正常运行，**未验证实机帧节奏（frame pacing）**；
> - 运行效率**略低于 DX12 路线**；
> - **暂不能使用**本仓改版 Anti-Lag 2（`GpuSyncController`）。

本目录提供 Windows Vulkan 层 `VkLayer_nvxrt.dll` 及缓存扫描工具 `nvxrt-scan.exe` 的构建脚本、干净层清单、隔离启动器与本地缓存生成脚本。

- Release `v1.1.0` 中的 `VkLayer_nvxrt.dll` 与 `nvxrt-scan.exe` 均基于 `countervolts/d4r` commit `d17fb5f` + [d4r-host/d4r-nvxrt-vulkan-rdna4.patch](../d4r-host/d4r-nvxrt-vulkan-rdna4.patch)，使用 `-O2 -s -static` 去符号静态编译（零本机调试路径，不依赖 `libwinpthread-1.dll`）。
- **不包含**任何 NVIDIA DLL 或 `%LOCALAPPDATA%\d4r\nvxrt_vk` SPIR-V 衍生缓存；请使用 `build_vk_cache.ps1` 在本地自行生成。

## 目录部署

1. 确保已按主 README 部署 `winmm.dll` 与 `OptiScaler\custom\d4r\dlssg\_nvngx.dll_dlssg_host.dll`（及 `configs/dlssg_host.ini`、`configs/d4r.ini`、`lite\nvngx_dlssg.dll` 或 `full\nvngx_dlssg.dll`）。
2. 将以下文件放入游戏目录 `OptiScaler\custom\d4r\dlssg\vk\`：
   - `VkLayer_nvxrt.dll`（来自 Release 或 `build_vk_layer.ps1` 构建产物）
   - `nvxrt_layer.json`
   - `run_vulkan_game_isolated.ps1`
   - `configs\P.json`、`configs\E.json`
3. 将 `launch_vk_P.bat`、`launch_vk_E.bat`、`d4r-mode.ps1` 放到游戏 `.exe` 同级目录。

## 生成本地 Vulkan SPIR-V 缓存（必需）

> **注意**：Vulkan 缓存（`%LOCALAPPDATA%\d4r\nvxrt_vk`）与 DX12 缓存（`%LOCALAPPDATA%\d4r\nvxrt`）内容不同，**严禁混用或互相复制**。

需要本地克隆 `countervolts/d4r`（commit `d17fb5f`）、安装 Python 3.10+ 与 LunarG Vulkan SDK（含 `glslangValidator.exe`），然后运行：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\d4r-vk\build_vk_cache.ps1 `
    -D4rRepo path\to\d4r `
    -LiteDll path\to\lite\nvngx_dlssg.dll `
    -FullDll path\to\full\nvngx_dlssg.dll
```

## 切换配置与启动游戏

1. 切换 `OptiScaler.ini` 档位（启动器不会自动改写 `ini`）：
   ```powershell
   # 仅支持超分的 Vulkan 游戏（由 OptiScaler 超分 + d4r 补帧）
   powershell -NoProfile -ExecutionPolicy Bypass -File .\d4r-mode.ps1 -Mode vk-upscaler

   # 原生支持 Vulkan DLSS-G 的游戏
   powershell -NoProfile -ExecutionPolicy Bypass -File .\d4r-mode.ps1 -Mode vk-dlssg

   # 切回 DX12
   powershell -NoProfile -ExecutionPolicy Bypass -File .\d4r-mode.ps1 -Mode dx12
   ```
2. **不要直接双击游戏 `.exe`**，改为将游戏 `.exe` 拖到 `launch_vk_P.bat`（性能档：`WAVE64=1 + TEX=hw + ACC=fast`）或 `launch_vk_E.bat`（精确档：`WAVE64=1`）上启动（或将 exe 完整路径写入同目录 `vk_game_exe.txt` 后双击）。
   - 启动器仅对游戏子进程注入 `VK_ADD_LAYER_PATH` / `VK_INSTANCE_LAYERS` / `NVXRT_ENABLE=1` / `NVXRT_CACHE=%LOCALAPPDATA%\d4r\nvxrt_vk`，不写注册表，退出后自动恢复。
   - 排障日志：`%LOCALAPPDATA%\d4r\logs\nvxrt_vk.log` 与 `OptiScaler\custom\d4r\dlssg\dlssg_host.log`。

## 复现构建

```powershell
git clone https://github.com/countervolts/d4r.git
cd d4r
git checkout d17fb5f
git apply path\to\d4r-host\d4r-nvxrt-vulkan-rdna4.patch
powershell -NoProfile -ExecutionPolicy Bypass -File path\to\d4r-vk\build_vk_layer.ps1 -D4rRepo .
```
