# d4r RDNA 4 (`gfx1201`) 本地缓存优化脚本

本目录**不包含**任何 NVIDIA DLL、提取出的 PTX，也不包含任何 `.hlsl` / `.dxil` / `.spv` 衍生缓存文件。所有优化均由脚本在**你自己的电脑上**直接对你本地生成的 `%LOCALAPPDATA%\d4r\nvxrt` 缓存做原地转换（首次运行自动备份到 `.rdna4_opt_backup\initial\`，支持一键回滚）。

## 使用前准备

1. 先按官方 `countervolts/d4r` 安装流程运行一次游戏，让它生成 `%LOCALAPPDATA%\d4r\nvxrt\`。
2. 安装 **Python 3.10+**。
3. 可选：`dxc.exe`（若在 `PATH` / `%VULKAN_SDK%\Bin\` 下会自动预编译；没有也没关系，d4r host 首次启动游戏会自动 JIT）。

## 方式一：只优化本地缓存（最简单，30 秒）

直接双击 `apply_rdna4_opt.cmd`，或在 PowerShell 中运行：

```powershell
# 预览将要执行的修改（不写入任何文件）
powershell -NoProfile -ExecutionPolicy Bypass -File .\apply_rdna4_opt.ps1 -DryRun

# 默认优化（Lite + Full HLSL 优化 + 选择性 WaveSize(64) + 25b 24x32 对齐）
powershell -NoProfile -ExecutionPolicy Bypass -File .\apply_rdna4_opt.ps1

# 激进模式：额外移除 rt.hlsl 单次访存越界 clamp（Lite 再省 ~0.097 ms，仍保留 dispatch 级指针检查，会清空旧 dxil 由 host 重编译）
powershell -NoProfile -ExecutionPolicy Bypass -File .\apply_rdna4_opt.ps1 -NoPointerClamp

# 一键回滚到初始备份
powershell -NoProfile -ExecutionPolicy Bypass -File .\apply_rdna4_opt.ps1 -Rollback
```

## 方式二：完整优化（含 DL1Net 卷积重编 / 纯融合 Decoder Group / Full 硬件纹理 Blend）

如果你本地克隆了 `countervolts/d4r`（commit `d17fb5f`）：

```powershell
cd path\to\d4r
git checkout d17fb5f
git apply path\to\d4r-opt\patches\01-dl1-rdna4-convs.patch
git apply path\to\d4r-opt\patches\02-glsl2hlsl-matrix-regex.patch
git apply path\to\d4r-opt\patches\03-rt-hlsl-rdna4-fast.patch
# 可选（若想在源码层面移除 pointer-heap clamp）：
# git apply path\to\d4r-opt\patches\04-rt-hlsl-no-pointer-clamp.patch

# 传入 -D4rRepo 执行完整优化（Full 硬件纹理 Blend 额外需要 Vulkan SDK 的 glslangValidator）
powershell -NoProfile -ExecutionPolicy Bypass -File .\apply_rdna4_opt.ps1 -D4rRepo path\to\d4r
```

## 脚本清单

- `apply_20261213_patches.py`：幂等应用 2026-12-13 已验证 0 像素差的 RDNA 4 HLSL 优化（`2b9970f9`/`d5bd8c06` 16×16、`90fdbb7d` bit-packing、`ca6fa2e7` empty-tile early-exit、`aff0f846.hw`、`7185c71d`、`c5e79e25`、`c7af1550.hw`、`62f162bb`、`groups/dl2_b1c2.meta` `grid 64 1 1`）。
- `apply_wave64_parity.py`：静态审计并安全将合格 kernel 切换为 `[WaveSize(64)]`（排除 `7947c805`/`39e86087`/`aff0f846`），应用 4 项 D3D12/Vulkan parity 覆写及可选 `-NoPointerClamp`。
- `refresh_dl1_convs.py`：从已打补丁的 `d4r` 仓库刷新 DL1Net `k_conv_fp16_nhwc` `.fa.{hlsl,dxil}` 与 `.meta`。
- `gen_dxil_dec_groups.py`：生成纯融合单 dispatch `dxgrp_dl1_dec{4,8,16}.fa.*`。
- `gen_hw_blend.py`：生成 Full 模型（310.7.0）`99eae6a2` 的硬件纹理过滤 `.hw.spv`（约 `-0.31 ms/帧`）。

## 风险说明

- `-NoPointerClamp` 会移除单次访存的 `min(..., memLast)` 保护，仅保留 dispatch 级指针检查。离线 200 帧验证 0 像素差，但如果你更看重绝对安全边界，可以不加 `-NoPointerClamp`。
- 切换前脚本会自动把原 `hlsl/`、`dxil/`、`groups/` 与 `kernels/**/*.meta` 备份到 `.rdna4_opt_backup\initial\`，随时可用 `-Rollback` 还原。
