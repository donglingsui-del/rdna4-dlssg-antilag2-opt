#!/usr/bin/env python3
"""Refresh DL1Net k_conv_fp16_nhwc .fa.{hlsl,dxil} and .meta files from a patched countervolts/d4r clone."""
from __future__ import annotations

import argparse
import importlib.util
import os
import shutil
import subprocess
import sys
import time


def main() -> int:
    default_cache = os.path.join(os.environ.get("LOCALAPPDATA", "."), "d4r", "nvxrt")
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--d4r-repo", required=True, help="Path to local countervolts/d4r clone (patched with 01/02/03 patches)")
    ap.add_argument("--cache", default=default_cache, help="Path to local d4r nvxrt cache")
    ap.add_argument("--dxc", default=shutil.which("dxc") or "", help="Optional path to dxc.exe for precompilation")
    ap.add_argument("--only", default="", help="Optional comma-separated 8-char hash prefixes to refresh")
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()

    d4r_repo = os.path.abspath(args.d4r_repo)
    d4r_t1 = os.path.join(d4r_repo, "fg", "dlssg", "t1")
    d4r_trans = os.path.join(d4r_repo, "fg", "dlssg", "translator")
    if not os.path.isdir(d4r_t1) or not os.path.isdir(d4r_trans):
        sys.exit(f"ERROR: invalid --d4r-repo (missing fg/dlssg/t1 or translator): {d4r_repo}")

    only = {x.strip() for x in args.only.split(",") if x.strip()}
    cache = os.path.abspath(args.cache)
    hlsl_dir = os.path.join(cache, "hlsl")
    dxil_dir = os.path.join(cache, "dxil")
    kern_dir = os.path.join(cache, "kernels")

    os.environ["NVX_T1_ACC"] = "fast"
    sys.path.insert(0, d4r_trans)
    sys.path.insert(0, d4r_t1)
    import glsl2hlsl  # noqa: E402

    refreshed = 0
    for fn in sorted(os.listdir(d4r_t1)):
        if not fn.startswith("dl1_conv_") or not fn.endswith(".py"):
            continue
        spec = importlib.util.spec_from_file_location("dl1r_" + fn[:-3], os.path.join(d4r_t1, fn))
        m = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(m)
        h8 = m.HASH[:8]
        if only and h8 not in only:
            continue

        meta_path = os.path.join(kern_dir, m.HASH, m.ENTRY + ".meta")
        if not os.path.exists(meta_path):
            continue

        glsl, meta = m.build(None)
        blk_line = next(l for l in meta if l.startswith("t1_block "))
        grd_line = next(l for l in meta if l.startswith("t1_grid "))
        bx, by, bz = [int(x) for x in blk_line.split()[1:4]]

        hlsl_name = "%s_%s.fa.hlsl" % (h8, m.ENTRY)
        dxil_name = "%s_%s.fa.%dx%dx%d.dxil" % (h8, m.ENTRY, bx, by, bz)
        if args.dry_run:
            print(f"[DRY-RUN] would refresh {hlsl_name} ({blk_line}, {grd_line})")
            refreshed += 1
            continue

        old_lines = open(meta_path, "r", encoding="utf-8").read().splitlines()
        new_lines = [l for l in old_lines if not l.startswith("t1_block ") and not l.startswith("t1_grid ")]
        new_lines.extend([blk_line, grd_line])
        with open(meta_path, "w", encoding="utf-8", newline="\n") as f:
            f.write("\n".join(new_lines) + "\n")

        hlsl_text, flags, _ = glsl2hlsl.convert(glsl)
        if "-O3" not in flags:
            flags.append("-O3")
        hlsl_path = os.path.join(hlsl_dir, hlsl_name)
        with open(hlsl_path, "w", encoding="utf-8", newline="\n") as f:
            f.write("// dxc: %s\n%s" % (" ".join(flags), hlsl_text))

        # Remove stale DXILs for this kernel
        prefix = "%s_%s.fa." % (h8, m.ENTRY)
        if os.path.isdir(dxil_dir):
            for old_dxil in os.listdir(dxil_dir):
                if old_dxil.startswith(prefix) and old_dxil.endswith(".dxil"):
                    os.unlink(os.path.join(dxil_dir, old_dxil))

        dxil_path = os.path.join(dxil_dir, dxil_name)
        if args.dxc and os.path.isfile(args.dxc):
            cmd = [
                args.dxc, "-nologo", *flags,
                "-DNVX_BX=%d" % bx, "-DNVX_BY=%d" % by, "-DNVX_BZ=%d" % bz,
                "-I", hlsl_dir, "-Fo", dxil_path, hlsl_path,
            ]
            res = subprocess.run(cmd, capture_output=True, text=True)
            if res.returncode != 0:
                raise RuntimeError("dxc failed for %s:\n%s\n%s" % (dxil_name, res.stdout, res.stderr))
            now = time.time()
            os.utime(hlsl_path, (now - 10, now - 10))
            os.utime(dxil_path, (now, now))
            print(f"OK {dxil_name:<42s} ({os.path.getsize(dxil_path):6d} B, {blk_line}, {grd_line})")
        else:
            print(f"OK {hlsl_name:<42s} (no dxc; host will JIT {dxil_name})")
        refreshed += 1

    print(f"Refreshed {refreshed} DL1Net k_conv_fp16_nhwc kernels in {cache}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
