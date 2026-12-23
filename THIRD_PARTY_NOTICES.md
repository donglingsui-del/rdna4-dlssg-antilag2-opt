# Third-Party Notices & Compliance

This repository is licensed under the **GNU General Public License v3.0 (GPL-3.0)** (see [LICENSE](LICENSE)) to stay strictly compatible with both upstream projects it builds upon.

## 1. Upstream Projects

- **OptiScaler** (`optiscaler/OptiScaler`, base commit `3323e84`): GPL-3.0.
  - All modifications included in any released `winmm.dll` / `OptiScaler.dll` are shipped in exact corresponding source form under [optiscaler/](optiscaler/).
- **d4r** (`countervolts/d4r`, base commit `d17fb5f`): GPL-3.0.
  - Dual-mode host modifications included in any released `_nvngx.dll_dlssg_host.dll` are shipped in exact corresponding source form under [d4r-host/](d4r-host/).
  - Windows Vulkan layer (`VkLayer_nvxrt.dll`) and scanner (`nvxrt-scan.exe`) modifications are shipped in exact corresponding source form under [d4r-host/d4r-nvxrt-vulkan-rdna4.patch](d4r-host/d4r-nvxrt-vulkan-rdna4.patch) and [d4r-vk/](d4r-vk/).
  - Note: Upstream `d4r` explicitly states `"DLSS 5 is PURPOSELY not supported."` This repository is independent and does **not** request or claim official DLSS 5 support from `d4r`.

## 2. Proprietary Files & Derived Caches Policy

This repository and its release archives intentionally **do NOT contain or redistribute**:

- Any NVIDIA proprietary binaries (e.g. `nvngx_dlssg.dll`, `nvngx_dlss.dll`, `nvngx_dlssd.dll`, `sl.*.dll`, `nvapi64.dll`).
- Any extracted PTX or PTX-derived shader caches (`.hlsl`, `.dxil`, `.spv`, `kernels/*.meta`).
- Any AMD proprietary/signed binaries.

The scripts under [d4r-opt/](d4r-opt/) only transform the cache that the **user locally generated** on their own machine using their own files.

## 3. Non-Affiliation & Usage Scope

- This project is **not affiliated with, endorsed by, or sponsored by** NVIDIA, AMD, `optiscaler/OptiScaler`, or `countervolts/d4r`.
- Intended **only** for offline single-player games without anti-cheat. Do **not** inject unsigned DLLs into multiplayer/anti-cheat-protected titles.
- Back up your original game files and `%LOCALAPPDATA%\d4r\nvxrt` before applying any modification.
