# Release Notes — `v1.1.0`

## 本版更新（相对 `v1.0.0`）

- **新增实验性 Vulkan 后端包（`d4r-vk/`）**
  - 随包提供去符号静态编译的 `VkLayer_nvxrt.dll`、`nvxrt-scan.exe`（基于 `countervolts/d4r` `d17fb5f` + `d4r-host/d4r-nvxrt-vulkan-rdna4.patch`，`-O2 -s -static`，零本机调试路径、无 `libwinpthread-1.dll` 依赖）。
  - 随包提供干净的 `nvxrt_layer.json`、`configs/{P,E}.json`、`run_vulkan_game_isolated.ps1`、`launch_vk_{P,E}.bat`、`d4r-mode.ps1`、`build_vk_layer.ps1`、`build_vk_cache.ps1` 及 `d4r-vk/README.md`。
  - **实验性支持说明**：Vulkan DLSS-MFG 目前仅在菜单中看过确实能跑，**未验证实机帧节奏**，**效率比 DX12 慢一点**，且**还不能用改过的 Anti-Lag 2（`GpuSyncController`）**。
- **更新 `_nvngx.dll_dlssg_host.dll`**：将 `VkLayer_nvxrt.dll` 未加载报错文案由旧硬编码提示改为通用启动器提示（`launch_vk_P.bat` / `launch_vk_E.bat`），源码补丁同步更新于 `d4r-host/d4r-host-dualmode.patch`。
- **同步最新 `README.md`**：包含已移除的冗余 `winmm.dll` FAQ 及与用户自备望月 `dlssnr-amd.asi` 的共存兼容说明。
- `winmm.dll` 与 `v1.0.0` 完全一致（未重编）。

## 资产内容 (`rdna4-dlssg-antilag2-opt-v1.1.0.zip`)

- `winmm.dll`（`28,871,680 B`，`SHA256: E58E4CAAE95E971CE75DCA561E643EDF883FDE2DB63A16EC1F3FED7C6E109D0E`）
- `_nvngx.dll_dlssg_host.dll`（`1,449,472 B`，`SHA256: E4804BCCC072EA080C7246BD114DA5ACAA26048C08A94706F1E66FFB8AEFC886`）
- `d4r-vk/VkLayer_nvxrt.dll`（`1,282,048 B`，`SHA256: F42C05EF0EF09892CCC395F44962D0BD8F10104876F5BA1D0BE5ABA33A403CF5`）
- `d4r-vk/nvxrt-scan.exe`（`247,296 B`，`SHA256: DA41C6C20627B081DB90615403CDCC61ACF9A8D19A354C11D7246F199E3ABFDB`）
- `d4r-vk/`：`nvxrt_layer.json`、`configs/{P,E}.json`、`run_vulkan_game_isolated.ps1`、`launch_vk_{P,E}.bat`、`d4r-mode.ps1`、`build_vk_layer.ps1`、`build_vk_cache.ps1`、`README.md`。
- `configs/`：`OptiScaler_recommended.ini`、`dlssg_host.ini`、`d4r.ini`。
- `d4r-opt/`：`apply_rdna4_opt.cmd` / `.ps1`、4 个源码补丁与 5 个可移植 Python 脚本。
- `LICENSE`、`THIRD_PARTY_NOTICES.md`、`README.md`、`RELEASE_NOTES.md`、`SHA256SUMS.txt`。

## 合规声明

- 不含任何 NVIDIA 专有 DLL（`nvngx_dlss*.dll`、`sl.*.dll`、`nvapi64.dll`）、`dlssnr-amd.asi` 或 `.bin` 模型权重。
- 不含任何 PTX 或衍生缓存（`.hlsl` / `.dxil` / `.spv` / `.meta`）。
- 仅限无反作弊的单机游戏使用。

## 校验方式

```powershell
Get-FileHash .\winmm.dll -Algorithm SHA256
Get-FileHash .\_nvngx.dll_dlssg_host.dll -Algorithm SHA256
Get-FileHash .\d4r-vk\VkLayer_nvxrt.dll -Algorithm SHA256
Get-FileHash .\d4r-vk\nvxrt-scan.exe -Algorithm SHA256
```
