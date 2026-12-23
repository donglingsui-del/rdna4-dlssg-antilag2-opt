#!/usr/bin/env python3
"""Generate and optionally compile pure-fused single-dispatch DXIL decoder groups (dl1_dec4, dl1_dec8, dl1_dec16)."""
from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys


def build_pure_fused_glsl(ptxc, glsl2hlsl, _conv, _dec, _fuse, G, TH, conv_build):
    SH = {4: 2, 8: 3, 16: 4, 32: 5}[G]
    pre = (
        "\n    for (uint p_ = lid; p_ < %du; p_ += nthr)\n"
        "        nvx_dec_setup(p_, uint(clamp(x0 + int(p_ %%%% 16u), 0, W - 1)), uint(clamp(y0 + int(p_ / 16u), 0, H - 1)));"
        % (16 * TH)
    )
    glsl, meta = conv_build(None, hooks={"loadin": "nvx_dec_load_fused(cl * 2u + hh, p)", "pre": pre})
    words, body = _fuse.split_kernel(glsl, _conv.RT)
    DT = (words + 3) // 4 * 4
    total_words = (DT + 16 * TH * 10 + 3) // 4 * 4

    body = re.sub(r"\bnvx_p32\(", "nvx_mp32(2u, ", body)
    body = re.sub(r"\bnvx_p64\(", "nvx_mp64(2u, ", body)

    helpers_start = _dec.HELPERS.index("uint nvx_mp32(")
    helpers_end = _dec.HELPERS.index("// the conv's input staging")
    helpers = _dec.HELPERS[helpers_start:helpers_end]
    helpers = helpers.replace(
        "uint nvx_mp32(uint k, uint off) { return NvxPW(nvx_reg + 256ul + uint64_t(k) * 256ul + uint64_t(off)).v; }\n"
        "uint64_t nvx_mp64(uint k, uint off) { return packUint2x32(uvec2(nvx_mp32(k, off), nvx_mp32(k, off + 4u))); }",
        "uint nvx_mp32(uint k, uint off) { return nvx_p32(k * 256u + off); }\n"
        "uint64_t nvx_mp64(uint k, uint off) { return nvx_p64(k * 256u + off); }",
    )

    fused_load = r"""
uvec4 nvx_dec_load_fused(uint cg, uint p)
{
    uint b = %(DT)du + p * 10u;
    NvxUC u;
    u.i00 = smem[b]; u.i01 = smem[b + 1u]; u.i10 = smem[b + 2u]; u.i11 = smem[b + 3u];
    u.w26 = smem[b + 4u]; u.w27 = smem[b + 5u]; u.w28 = smem[b + 6u]; u.w29 = smem[b + 7u];
    uvec4 a = smem[b + 9u] != 0u ? uvec4(0u) : nvx_up_apply(u, cg);
    return nvx_ew_add(a, cg, smem[b + 8u]);
}
"""
    g = dict(G=G, SH=SH, DT=DT, NRES=1)
    src = (
        ptxc.HEADER
        + "#extension GL_EXT_shared_memory_block : require\n"
        + "#extension GL_EXT_control_flow_attributes : require\n"
        + "shared NvxSMU { uint smem[%d]; };\n"
        "shared NvxSMH { float16_t smh[%d]; };\n"
        "shared NvxSMV { uvec4 smv[%d]; };\n" % (total_words, total_words * 2, total_words // 4)
        + _conv.RT
        + (helpers % g)
        + (fused_load % g)
        + body
    )
    block = _fuse.t1_block(meta)
    return src, block


def main() -> int:
    default_cache = os.path.join(os.environ.get("LOCALAPPDATA", "."), "d4r", "nvxrt")
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--d4r-repo", required=True, help="Path to local countervolts/d4r clone (patched with d4r-opt/patches)")
    ap.add_argument("--cache", default=default_cache, help="Path to local d4r nvxrt cache")
    ap.add_argument("--dxc", default=shutil.which("dxc") or "", help="Optional path to dxc.exe for precompilation")
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()

    d4r_repo = os.path.abspath(args.d4r_repo)
    d4r_t1 = os.path.join(d4r_repo, "fg", "dlssg", "t1")
    d4r_trans = os.path.join(d4r_repo, "fg", "dlssg", "translator")
    if not os.path.isdir(d4r_t1) or not os.path.isdir(d4r_trans):
        sys.exit(f"ERROR: invalid --d4r-repo (missing fg/dlssg/t1 or translator): {d4r_repo}")

    cache = os.path.abspath(args.cache)
    hlsl_dir = os.path.join(cache, "hlsl")
    dxil_dir = os.path.join(cache, "dxil")
    os.makedirs(hlsl_dir, exist_ok=True)
    os.makedirs(dxil_dir, exist_ok=True)

    os.environ["NVX_T1_ACC"] = "fast"
    sys.path.insert(0, d4r_trans)
    sys.path.insert(0, d4r_t1)

    import glsl2hlsl  # noqa: E402
    import _conv  # noqa: E402
    import _dec  # noqa: E402
    import _fuse  # noqa: E402
    import g_dl1_dec4  # noqa: E402
    import g_dl1_dec8  # noqa: E402
    import g_dl1_dec16  # noqa: E402

    specs = [
        ("dxgrp_dl1_dec4", 4, 8, g_dl1_dec4.conv),
        ("dxgrp_dl1_dec8", 8, 4, g_dl1_dec8.conv),
        ("dxgrp_dl1_dec16", 16, 4, g_dl1_dec16.conv),
    ]
    for name, G, TH, conv_build in specs:
        glsl, block = build_pure_fused_glsl(_conv.ptxc, glsl2hlsl, _conv, _dec, _fuse, G, TH, conv_build)
        hlsl_text, flags, _ = glsl2hlsl.convert(glsl)
        if "-O3" not in flags:
            flags.append("-O3")
        hlsl_out = "// dxc: %s\n%s" % (" ".join(flags), hlsl_text)
        hlsl_path = os.path.join(hlsl_dir, name + ".fa.hlsl")
        dxil_name = "%s.fa.%dx%dx%d.dxil" % (name, block[0], block[1], block[2])
        dxil_path = os.path.join(dxil_dir, dxil_name)

        if args.dry_run:
            print(f"[DRY-RUN] would write {hlsl_path} and compile {dxil_name}")
            continue

        with open(hlsl_path, "w", encoding="utf-8", newline="\n") as f:
            f.write(hlsl_out)

        if args.dxc and os.path.isfile(args.dxc):
            cmd = [
                args.dxc, "-nologo", *flags,
                "-DNVX_BX=%d" % block[0], "-DNVX_BY=%d" % block[1], "-DNVX_BZ=%d" % block[2],
                "-I", hlsl_dir, "-Fo", dxil_path, hlsl_path,
            ]
            res = subprocess.run(cmd, capture_output=True, text=True)
            if res.returncode != 0:
                print(f"FAILED {dxil_name}:\n{res.stdout}\n{res.stderr}", file=sys.stderr)
                return 1
            print(f"OK {dxil_name} ({os.path.getsize(dxil_path)} bytes, block {block[0]}x{block[1]}x{block[2]})")
        else:
            if os.path.isfile(dxil_path):
                os.unlink(dxil_path)
            print(f"OK {name}.fa.hlsl (no dxc; host will JIT {dxil_name} on first use)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
