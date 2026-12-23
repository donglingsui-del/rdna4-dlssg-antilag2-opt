# OptiScaler 改动说明与源码构建

本目录下的补丁与新增文件完整对应发布的 `winmm.dll`（`OptiScaler.dll`），基于上游 **`optiscaler/OptiScaler` commit `3323e84`**（GPL-3.0）。

## 包含内容

1. **Anti-Lag 2 替代方案（`GpuSyncController`）与 4 项修复**
   - `OptiScaler/low_latency/input/input_common.{h,cpp}`、`OptiScaler/low_latency/low_latency_tech/ll_antilag2.{h,cpp}`、`low_latency_tech.h`
   - 切入 `GpuSync` 时主动向驱动发送 `APIData_v1 (eMode=2, maxFPS=0)` 禁用原生 Anti-Lag 2，并在外部接管期间屏蔽冲突 marker。
   - `Auto Smart`（`AggressiveGpuSync = 1`）滞回退出、卡顿复位、`PostPresent` 兜底（无原生 wake 信号时也能接管）。
   - 帧率上限 / PLL 解耦，以及未休眠时禁止继续向后偏移。
   - `FlipMeter` 异步背压保护（已修复双缓冲 `queuedDepth == 2` 误报，仅在真正 stall 或 `>= 3` 时触发）。
   - 实测（Dying Light 2 DX12，RX 9070 XT，4X MFG）：`GpuQ` 从 `17.2 ms` 降至 `0.3 ms`（`Input->GpuDone` 从 `62.7 ms` 降至 `32.3 ms`）。
2. **5 项通用无损 DX12 优化**
   - `FlipMeterFG_Dx12.cpp`：合并入口/出口 `ResourceBarrier`（按资源去重，消除 eval 间多余 `UAV<->COMMON` 排空）。
   - `input_common.{h,cpp}` + `FlipMeterSwapChain.cpp`：将 GPU 时间戳并入 `_gameCopies.list`（每帧省 1 次 `ExecuteCommandLists`），并在未触发安全阀等待时复用 `doneBefore`。
   - `OS_Dx12.cpp`：将 `SetComputeRootSignature` 提到 4-strip 循环外（8 → 1 次），移除 `NeuralAniso` 冗余重绑。
   - `D3D12_Hooks.cpp`：`GetCmdListState()` 增加无锁 `thread_local` 1-slot 缓存。
   - `IFeature_{Dx12,Vk,VkwDx12}.cpp`：将每 30 帧一次的 `PROBE` 日志由 `LOG_INFO` 降级为 `LOG_DEBUG`。
3. **当前工作树一并包含的既有本地改进（GPL-3.0 源码完整性要求）**
   - `FlipMeter`：`AllowAsync`、`DynamicMFG`（转视角动态降倍）、菜单内 GPU 耗时显示。
   - `OutputScaling`：`Ginseng3`、`Kaiser3` 分离式 H/V、`NeuralAniso` / `guide24` / `rnn`（仓库作者自训权重，非 NVIDIA 文件）。
   - `FrameWarp` 雏形（默认关闭：`FrameWarp = false`）、`AutoFsr4Preset`、`AutoMipBias`。

## 从源码复现构建（Windows / VS 2022）

```powershell
git clone https://github.com/optiscaler/OptiScaler.git
cd OptiScaler
git checkout 3323e84

# 应用 tracked 改动（包含二进制 .cso/.spv，需要 --binary）
git apply --binary path\to\optiscaler\optiscaler-full-changes.patch

# 复制未跟踪源码文件（shaders/warp/* 与 BCDS_neural_*）
Copy-Item -Recurse -Force path\to\optiscaler\untracked\* .

# 编译 Release|x64
MSBuild.exe OptiScaler.sln /p:Configuration=Release /p:Platform=x64 /m
# 产物位于 x64\Release\a\OptiScaler.dll，按需重命名为 winmm.dll / dxgi.dll / version.dll
```
