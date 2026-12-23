#!/usr/bin/env python3
"""Generate the .hw (hardware texture-unit filtering) variant of the Full model's blend kernel (99eae6a2).

Requires glslangValidator (on PATH or via VULKAN_SDK) and a local countervolts/d4r clone.
Measured on RX 9070 XT (4K/1440p 4x, 6 paired rounds): p50 -0.31 ms/real frame (-4.1%).
"""
from __future__ import annotations

import argparse
import os
import shutil
import sys


def main() -> int:
    default_cache = os.path.join(os.environ.get("LOCALAPPDATA", "."), "d4r", "nvxrt")
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--d4r-repo", required=True, help="Path to local countervolts/d4r clone")
    ap.add_argument("--cache", default=default_cache, help="Path to local d4r nvxrt cache")
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()

    d4r_trans = os.path.join(os.path.abspath(args.d4r_repo), "fg", "dlssg", "translator")
    if not os.path.isdir(d4r_trans):
        sys.exit(f"ERROR: invalid --d4r-repo (missing fg/dlssg/translator): {args.d4r_repo}")

    # Ensure glslangValidator is discoverable from VULKAN_SDK if not on PATH
    if not shutil.which("glslangValidator"):
        vk_sdk = os.environ.get("VULKAN_SDK", "")
        vk_bin = os.path.join(vk_sdk, "Bin")
        if vk_sdk and os.path.isdir(vk_bin):
            os.environ["PATH"] = vk_bin + os.pathsep + os.environ.get("PATH", "")
    if not shutil.which("glslangValidator"):
        print("SKIP gen_hw_blend: glslangValidator not found (install Vulkan SDK or add to PATH)")
        return 0

    kroot = os.path.join(os.path.abspath(args.cache), "kernels")
    if not os.path.isdir(kroot):
        print(f"SKIP gen_hw_blend: missing {kroot}")
        return 0
    matches = [os.path.join(kroot, d) for d in os.listdir(kroot) if d.startswith("99eae6a2")]
    if not matches:
        print("SKIP gen_hw_blend: no 99eae6a2 (Full model) module in cache")
        return 0

    kdir = matches[0]
    src_path = os.path.join(kdir, "main_kernel.t1.comp")
    if not os.path.isfile(src_path):
        print(f"SKIP gen_hw_blend: missing {src_path}")
        return 0

    if args.dry_run:
        print(f"[DRY-RUN] would build 99eae6a2 main_kernel.hw.spv in {kdir}")
        return 0

    sys.path.insert(0, d4r_trans)
    import ptxc  # noqa: E402

    src = open(src_path, encoding="utf-8").read()
    if not ptxc.uses_filtered_tex(src):
        print("SKIP gen_hw_blend: blend kernel has no filtered fetches")
        return 0

    base = os.path.join(kdir, "main_kernel")
    with open(base + ".hw.comp", "w", encoding="utf-8", newline="\n") as f:
        f.write(ptxc.hw_filter_source(src))
    ptxc.compile_glsl(base + ".hw.comp", base + ".hw.spv")
    print("OK gen_hw_blend: %s.hw.spv %d KB" % (os.path.basename(kdir)[:8], os.path.getsize(base + ".hw.spv") // 1024))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
