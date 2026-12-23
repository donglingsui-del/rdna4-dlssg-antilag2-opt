# rdna4-dlssg-antilag2-opt

面向 **AMD RDNA 4（RX 9070 XT / `gfx1201`，Windows DX12）** 的 **DLSS-G / FlipMeter 多帧生成（MFG）低延迟 Anti-Lag 2 替代方案（`GpuSyncController`）**、**5 项通用无损 DX12 优化**，以及配套 **`d4r` 双模 Host（DX12 + Vulkan）与本地缓存 RDNA 4 优化脚本**。

> [!IMPORTANT]
> **合规与内容边界说明（必读）**
> - 本仓库与 Release **不包含**任何 NVIDIA 专有二进制（`nvngx_dlss*.dll`、`sl.*.dll`、`nvapi64.dll`），也**不包含**任何提取出的 PTX 或衍生缓存（`.hlsl` / `.dxil` / `.spv` / `.meta`）。
> - 本项目与 NVIDIA、AMD、`optiscaler/OptiScaler` 及 `countervolts/d4r` **无隶属或背书关系**。上游 `d4r` 明确声明 `"DLSS 5 is PURPOSELY not supported."`，本项目为独立仓，不请求也不宣称上游支持 DLSS 5。
> - 全部修改遵循 **GPL-3.0**（见 [LICENSE](LICENSE) 与 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)），Release 中发布的每一个 DLL 均在仓库内附带**逐字节对应的完整修改源码补丁与构建脚本**。
> - **仅限无反作弊的单机游戏使用**，替换前请务必备份原游戏文件与 `%LOCALAPPDATA%\d4r\nvxrt`。

---

## 核心解决什么问题？

1. **原生 Anti-Lag 2 在部分 DLSS-G / MFG 游戏里压不住延迟**
   - 在《消逝的光芒 2》（Dying Light 2，DX12 + 4X MFG）等游戏中，原生 Anti-Lag 2 会让渲染队列堆积、`GpuQ` 飙升至 `17+ ms`，端到端延迟达 `62+ ms`。
   - 本改版 **`GpuSyncController`**（推荐 **`Auto Smart` + `0.45`**）接管后：
     - 主动发送 `APIData_v1 (eMode=2, maxFPS=0)` 禁用驱动原生 Anti-Lag 2，避免双方打架；
     - 在无原生 wake 信号时自动切入 `PostPresent` 兜底；
     - 与帧率上限 / PLL 解耦，修复未休眠时仍向后偏移的问题；
     - 修复双缓冲 `FlipMeter` 的 `queuedDepth == 2` 误报，避免在原生 Anti-Lag 2 本来能压住的游戏里掉帧或周期性跳延迟。
2. **5 项通用无损 DX12 性能/开销优化**
   - `FlipMeterFG_Dx12.cpp`：合并并按资源去重入口/出口 `ResourceBarrier`，减少 eval 间的 `UAV↔COMMON` 排空。
   - `input_common` + `FlipMeterSwapChain.cpp`：GPU 时间戳并入 `_gameCopies.list`（每帧减少 1 次 `ExecuteCommandLists`），未等待安全阀时复用 `doneBefore`。
   - `OS_Dx12.cpp`：将 `SetComputeRootSignature` 提到 4-strip 循环外（8 → 1 次），移除 `NeuralAniso` 冗余重绑。
   - `D3D12_Hooks.cpp`：`GetCmdListState()` 无锁 `thread_local` 1-slot 缓存。
   - `IFeature_{Dx12,Vk,VkwDx12}.cpp`：每 30 帧一次的 `PROBE` 日志由 `LOG_INFO` 降级为 `LOG_DEBUG`。
3. **如何在不分发缓存/NVIDIA DLL 的前提下用上 `d4r` RDNA 4 优化？**
   - 用户先按官方 `countervolts/d4r` 安装流程在本地生成 `%LOCALAPPDATA%\d4r\nvxrt`；
   - 再双击运行 [d4r-opt/apply_rdna4_opt.cmd](d4r-opt/apply_rdna4_opt.cmd)，脚本会**自动备份**并**在你本地**完成 0 像素差优化（支持 `-DryRun` 预览、`-NoPointerClamp` 激进选项与 `-Rollback` 一键回滚）。
4. **可与望月 `dlssnr-amd.asi` 共存兼容**
   - 本版 `winmm.dll` 保留了完整的 ASI 插件加载能力，已在 DX12 下实测可与用户自行获取的望月 `dlssnr-amd.asi`（放入 `OptiScaler\plugins\`）及 `d4r` 4X MFG 正常共存。本仓库**不提供也不分发**任何 `dlssnr-amd` 二进制或模型权重（`.bin`），且此说明仅针对独立共存使用，与 `d4r` 上游无涉。
5. **Vulkan DLSS-MFG 实验性支持（`v1.1.0` 新增）**
   - `v1.1.0` 随包附带去符号静态编译的 `VkLayer_nvxrt.dll`、`nvxrt-scan.exe` 及配套脚本（见 [d4r-vk/](d4r-vk/)），无 `libwinpthread-1.dll` 依赖。
   - **重要限制**：目前仅进游戏菜单验证过确实能跑，**未验证实机帧节奏（frame pacing）**，**效率比 DX12 慢一点**，且**还不能用改过的 Anti-Lag 2（`GpuSyncController`）**。

---

## 实测结果摘要（RX 9070 XT，DX12）

### 1. Dying Light 2（4X MFG，原生 Anti-Lag 2 压不住的场景）

| 指标 | 接管前 / 原生基线 | `Auto Smart` (`mode=1`, `cushion=0.45`) | 最新通用优化版 (`n=73`) |
| --- | ---: | ---: | ---: |
| `GpuQ`（排队延迟） | `17.2 ms` | **`0.3 ms`** | med **`1.40`** / avg `1.92` / p95 `4.70 ms` |
| `Input → GpuDone` | `62.7 ms` | **`32.3 ms`** | med **`38.30`** / avg **`38.33`** / p95 **`44.20 ms`**（对比上轮 p95 `62.70 ms`） |
| `FlipMeter` 背压误报 (`bp==1`) | 修复前存在误报 | **`0 / 60`**（`q>=2` 出现 `39/60`） | **`0 / 73`**（`q>=2` 出现 `42/73`） |
| `PROBE` 日志刷屏 | `289` 条 | — | **`0` 条** |
| 时间戳回退 | — | GPU | **`110/110` 全 GPU（0 CPU 回退）** |

### 2. `d4r` RDNA 4 本地优化脚本（离线 4K 输出 / 1440p 渲染，4X MFG，0 像素差）

| 优化阶段 | Lite (`310.9.16`) p50 | Full (`310.7.0`) p50 | 像素一致性 |
| --- | ---: | ---: | :---: |
| 2026-12-13 HLSL + DL1 调优 | `~2.96 → ~2.20 ms`（**-26%**） | `~7.4–7.7 → ~5.55 ms`（**-26%**） | 0 像素差 |
| 2026-12-15 选择性 `WaveSize(64)` | `2.365 → 2.170 ms`（**-8.27%**） | `6.280 → 6.119 ms`（**-2.57%**） | 0 像素差 |
| 2026-12-16 DX12/Vulkan Parity（含 `-NoPointerClamp`） | `2.178 → 2.052 ms`（比 Vulkan P 快 `0.014 ms`） | `5.091 → 4.801 ms`（比 Vulkan P 快 `0.161 ms`） | 0 像素差 |

> 注：以上为 `d4r` 离线 bench 交替配对 A/B 实测值；不同游戏、驱动与场景会有波动。`gen_hw_blend.py`（Full 硬件纹理过滤）实测再降 `~0.31 ms/帧`，但存在极少量纹理采样数值差异（与 Lite 默认 `TexHw=1` 一致）。

---

## 三步快速上手

### 第一步：部署 `winmm.dll`（改版 OptiScaler）与推荐参数

1. 从 [Releases](../../releases) 下载压缩包并解压，先备份游戏目录原有的 `winmm.dll`（若已用 `dxgi.dll` / `version.dll` 挂载 OptiScaler，请按你原本的 DLL 名重命名替换）。
2. 将 `winmm.dll` 放入游戏 `.exe` 同级目录。
3. 打开你的 `OptiScaler.ini`，参考 [configs/OptiScaler_recommended.ini](configs/OptiScaler_recommended.ini) 合并以下关键项（不要盲目覆盖整个 `ini`）：
   ```ini
   [fakenvapi]
   AggressiveGpuSync = 1
   AggressiveGpuSyncLead = 0.45

   [FlipMeter]
   AllowAsync = false
   ```
   > 经验建议：原生 Anti-Lag 2 压不住的游戏选 **`Auto Smart`（`1`）+ `0.45`**；若场景帧时间波动很大可调到 `0.6–0.8`；`AllowAsync` 保持 `false`（开异步会增加延迟）。

### 第二步：（可选）使用本仓双模 `d4r` Host DLL

上游 `countervolts/d4r` 的 Windows Release 本身就提供 DLL 形态（`-asi` 只是给已有 OptiScaler 用户的可选包）。如果你希望用本仓附带源码的双模 `_nvngx.dll_dlssg_host.dll`（同时导出 D3D12 与 Vulkan 接口）：

1. 放到 `OptiScaler\custom\d4r\dlssg\_nvngx.dll_dlssg_host.dll`。
2. 复制 [configs/dlssg_host.ini](configs/dlssg_host.ini) 和 [configs/d4r.ini](configs/d4r.ini) 到同目录。
3. **切勿**把 `nvngx_dlssg.dll` 直接放在 `custom\d4r\dlssg\` 根目录！请放在 `lite\nvngx_dlssg.dll`（310.9.16+）或 `full\nvngx_dlssg.dll`（310.7.0）子目录下，否则 OptiScaler 会绕过 host DLL。

### 第三步：本地一键优化 `d4r` 缓存

1. 先按官方 `countervolts/d4r` 指南运行一次游戏，生成 `%LOCALAPPDATA%\d4r\nvxrt\`。
2. 确保已安装 Python 3.10+，进入 `d4r-opt\` 目录双击 `apply_rdna4_opt.cmd`（或用 PowerShell）：
   ```powershell
   # 预览
   powershell -NoProfile -ExecutionPolicy Bypass -File .\d4r-opt\apply_rdna4_opt.ps1 -DryRun
   # 执行（自动备份到 %LOCALAPPDATA%\d4r\nvxrt\.rdna4_opt_backup\initial\）
   powershell -NoProfile -ExecutionPolicy Bypass -File .\d4r-opt\apply_rdna4_opt.ps1
   # 激进模式（额外移除 rt.hlsl 单次访存 clamp，Lite 再省 ~0.097 ms）
   powershell -NoProfile -ExecutionPolicy Bypass -File .\d4r-opt\apply_rdna4_opt.ps1 -NoPointerClamp
   # 回滚
   powershell -NoProfile -ExecutionPolicy Bypass -File .\d4r-opt\apply_rdna4_opt.ps1 -Rollback
   ```
   若你还本地克隆了 `countervolts/d4r`（commit `d17fb5f`）并打上了 `d4r-opt\patches\01..03*.patch`，可加 `-D4rRepo <path>` 一并重编 DL1Net 卷积、纯融合 decoder group 与 Full 硬件纹理 Blend（详见 [d4r-opt/README.md](d4r-opt/README.md)）。

### 第四步：（可选 / 实验性）在 Vulkan 游戏中启用 DLSS-MFG

> [!WARNING]
> **实验性支持**：仅在菜单中确认过可运行，**未验证帧节奏**，**效率比 DX12 慢一点**，**暂不能使用改版 Anti-Lag 2**。

1. 将 `d4r-vk/` 中的 `VkLayer_nvxrt.dll`、`nvxrt_layer.json`、`run_vulkan_game_isolated.ps1`、`configs\{P,E}.json` 放入 `OptiScaler\custom\d4r\dlssg\vk\`；将 `launch_vk_P.bat`、`launch_vk_E.bat`、`d4r-mode.ps1` 放到游戏 `.exe` 同级目录。
2. 用 `d4r-vk\build_vk_cache.ps1` 在本地生成独立 Vulkan 缓存 `%LOCALAPPDATA%\d4r\nvxrt_vk`（严禁与 DX12 的 `nvxrt` 混用）。
3. 先用 `.\d4r-mode.ps1 -Mode vk-upscaler`（或 `vk-dlssg`）切换 `OptiScaler.ini`，再用 `launch_vk_P.bat` / `launch_vk_E.bat` 拖入启动游戏 `.exe`（详见 [d4r-vk/README.md](d4r-vk/README.md)）。

---

## 目录结构

```text
rdna4-dlssg-antilag2-opt/
├── configs/                # OptiScaler 推荐项、dlssg_host.ini、d4r.ini 模板
├── optiscaler/             # 对应 winmm.dll 的完整 GPL-3.0 补丁、未跟踪源码与构建指南
├── d4r-host/               # 对应 _nvngx.dll_dlssg_host.dll 与 VkLayer_nvxrt.dll 的 GPL-3.0 补丁
├── d4r-vk/                 # 实验性 Vulkan 后端构建脚本、层清单、隔离启动器与本地缓存生成脚本
├── d4r-opt/                # 零闭源/零缓存依赖的 d4r RDNA 4 本地优化脚本与上游补丁
├── LICENSE                 # GNU GPL v3.0
├── THIRD_PARTY_NOTICES.md  # 上游鸣谢、合规边界与免责声明
└── RELEASE_NOTES.md        # 版本说明与校验值
```

## 常见问题

- **Q：为什么本包里的 `_nvngx.dll_dlssg_host.dll` 没有 `CopyFmt` 参数？**
  - 本仓严格遵循 GPL-3.0：只发布本机存有完整对应源码、并用 `-O2 -s` 去除本机调试路径重编的干净版本（基于 `d4r` `d17fb5f` + `d4r-host/d4r-host-dualmode.patch`）。
- **Q：支持 N 卡或其他 A 卡吗？**
  - `GpuSyncController` 与通用 DX12 优化理论上不挑显卡，但 `d4r-opt/` 下的 WaveSize/tile 调优是专门针对 **RDNA 4（`gfx1201` / 64 CU）** 实测调校的；RDNA 2/3 上请自行 A/B 验证或加 `-Rollback` 回滚。
- **Q：为什么 `optiscaler/` 补丁里还带了 `Ginseng3` / `FrameWarp` / `DynamicMFG`？**
  - 为确保 `winmm.dll` 与源码 **100% 一一对应**（GPL-3.0 要求），当前导出的是已验证的完整工作树。`FrameWarp` 默认关闭（`false`），不影响日常使用；若你只关注低延迟部分，按上面的 3 项 ini 配置即可。
