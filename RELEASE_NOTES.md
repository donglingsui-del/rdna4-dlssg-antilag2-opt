# Release Notes — `v1.0.0`

## 资产内容 (`rdna4-dlssg-antilag2-opt-v1.0.0.zip`)

- `winmm.dll`（`28,871,680 B`，`SHA256: E58E4CAAE95E971CE75DCA561E643EDF883FDE2DB63A16EC1F3FED7C6E109D0E`）
  - 基于 `optiscaler/OptiScaler` `3323e84`，完整对应源码见仓库 `optiscaler/`。
  - 包含 `GpuSyncController`（`Auto Smart` + `0.45`）4 项 Anti-Lag 2 修复、双缓冲 `FlipMeter` `queuedDepth == 2` 误报热修，以及 5 项通用无损 DX12 优化。
- `_nvngx.dll_dlssg_host.dll`（`1,449,472 B`，`SHA256: D7D9406F9D363967C683E1041E5084D70CC0EA4F872DD3AF7BD8B0797558128F`）
  - 基于 `countervolts/d4r` `d17fb5f` + `d4r-host/d4r-host-dualmode.patch`，MinGW-w64 `-O2 -s` stripped 编译（含 D3D12 + 17 个 Vulkan 导出，零本机调试路径）。
- `configs/`：`OptiScaler_recommended.ini`、`dlssg_host.ini`、`d4r.ini`。
- `d4r-opt/`：`apply_rdna4_opt.cmd` / `.ps1`、4 个源码补丁与 5 个可移植 Python 脚本（自动备份/支持 `-DryRun` / `-Rollback`）。
- `LICENSE`、`THIRD_PARTY_NOTICES.md`、`README.md`、`SHA256SUMS.txt`。

## 合规声明

- 不含任何 NVIDIA 专有 DLL（`nvngx_dlss*.dll`、`sl.*.dll`、`nvapi64.dll`）。
- 不含任何 PTX 或衍生缓存（`.hlsl` / `.dxil` / `.spv` / `.meta`）。
- 仅限无反作弊的单机游戏使用。

## 校验方式

```powershell
Get-FileHash .\winmm.dll -Algorithm SHA256
Get-FileHash .\_nvngx.dll_dlssg_host.dll -Algorithm SHA256
```
