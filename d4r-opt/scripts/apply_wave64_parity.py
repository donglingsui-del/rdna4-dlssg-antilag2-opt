#!/usr/bin/env python3
"""Idempotent Wave64 + D3D12 parity cache optimizer for d4r on RDNA 4 (gfx1201).

Combines the verified 2026-12-15 selective [WaveSize(64)] pass and the 2026-12-16
D3D12/Vulkan parity pass (all 0 pixel diff in offline parity lab):
  1. Static audit across cache hlsl/*.hlsl (excluding WMMA, subgroup/wave intrinsics,
     threads < 64 or threads % 64 != 0, and known exclusions 7947c805 / 39e86087 / aff0f846)
     -> switch eligible [WaveSize(32)] kernels to [WaveSize(64)].
  2. Explicit parity overrides (applied only when the matching kernel exists):
       - 7185c71d_Kernel_Prev2CurrUnpackPull.hlsl : WaveSize 32 -> 64
       - c7af1550_Kernel_DL1Net_Input.hw.hlsl     : WaveSize 32 -> 64
       - ca6fa2e7_main_kernel.hlsl                : WaveSize 32 -> 64 (Full)
       - 25b494d3_Kernel_InputMvecProcessing.hlsl : WaveSize 64 -> 32
         + meta t1_block 24 32 1 / t1_grid 2 3 1 2 1 1 (Lite)
  3. Optional --no-pointer-clamp: removes the per-access pointer-heap clamp in hlsl/rt.hlsl
     (-0.097 ms p50 on Lite; dispatch-time pointer checks remain the guard) and deletes
     all stale *.dxil because rt.hlsl is an include.

Operates ONLY on the user's local cache. Ships no NVIDIA binaries, HLSL, DXIL, or SPV.
"""
from __future__ import annotations

import argparse
import os
import re
import sys
from pathlib import Path

EXCLUDE_PATTERNS = [
    ("wmma", re.compile(r"\b(ags_wmma\.hlsli|wmma_emul\.hlsli|matrixShared|D4R_WMMA_SHARED_WORDS)\b")),
    ("wave_lane_idx", re.compile(r"\bWaveGetLaneIndex\b")),
    ("wave_lane_cnt", re.compile(r"\bWaveGetLaneCount\b")),
    ("wave_read_at", re.compile(r"\bWaveReadLaneAt\b")),
    ("wave_active", re.compile(r"\bWaveActive\w*")),
    ("wave_prefix", re.compile(r"\bWavePrefix\w*")),
    ("quad_read", re.compile(r"\bQuadRead\w*")),
    ("subgroup", re.compile(r"\bsubgroup\w*")),
]

# Known functional/perf exclusions from RX 9070 XT A/B parity tests
EXPLICIT_W64_EXCLUDES = (
    "7947c805",  # DownsampleRGBAndEstimateUIFused (implicit 32-lane smem reduction -> pixel diffs)
    "39e86087",  # Full DownsampleRGBAndEstimateUIFused (same 32-lane reduction)
    "aff0f846",  # BlendCandidatesFGLite.hw (Wave32 faster on Lite)
    "25b494d3",  # InputMvecProcessing (explicitly Wave32 + 24x32x1 below)
)

PARITY_WAVE_OVERRIDES = [
    ("7185c71d_Kernel_Prev2CurrUnpackPull.hlsl", 64),
    ("c7af1550_Kernel_DL1Net_Input.hw.hlsl", 64),
    ("ca6fa2e7_main_kernel.hlsl", 64),
    ("25b494d3_Kernel_InputMvecProcessing.hlsl", 32),
]

META_25B_GLOB = "25b494d3*"
META_25B_NAME = "Kernel_InputMvecProcessing.meta"
META_25B_BLOCK = "t1_block 24 32 1"
META_25B_GRID = "t1_grid 2 3 1 2 1 1"

RT_OLD = (
    b"uint nvx_off(uint64_t a) { return uint(min(a - packUint2x32(uint2(nvx_ext.memLo, nvx_ext.memHi)), "
    b"uint64_t(nvx_ext.memLast))); }"
)
RT_NEW = b"uint nvx_off(uint64_t a) { return uint(a - packUint2x32(uint2(nvx_ext.memLo, nvx_ext.memHi))); }"
DOC_OLD = (
    b"// The pointer heap: a root UAV (no bounds, but AMD's fastest loads and stores; a bounded view costs ~0.6 ms per real\n"
    b"// frame at 4x). Offsets are clamped to the heap (nvx_off), so a stray address stays inside it: the executor sends launches\n"
    b"// whose pointers lie outside the heap to the Vulkan route, the clamp only keeps a bug from reaching other GPU memory."
)
DOC_NEW = (
    b"// The pointer heap: a root UAV (no bounds, but AMD's fastest loads and stores; a bounded view costs ~0.6 ms per real\n"
    b"// frame at 4x). Offsets are the pointer minus the heap base (nvx_off); the executor sends launches whose pointers lie\n"
    b"// outside the heap to the Vulkan route. No per-access clamp: the dispatch-time pointer checks are the only guard, as\n"
    b"// in the Vulkan route's buffer_reference arithmetic."
)

WAVE_SIZE_RE = re.compile(r"\[WaveSize\((\d+)\)\]")
DXIL_RE = re.compile(r"^(?P<stem>.+)\.(?P<bx>\d+)x(?P<by>\d+)x(?P<bz>\d+)\.dxil$")


def strip_comments(s: str) -> str:
    s = re.sub(r"/\*.*?\*/", "", s, flags=re.S)
    s = re.sub(r"//.*", "", s)
    return s


def parse_define(text: str, name: str) -> int | None:
    vals = re.findall(rf"^\s*#define\s+{name}\s+(\d+)u?", text, flags=re.M)
    return int(vals[-1]) if vals else None


def find_block_dims(hlsl_path: Path, dxil_dir: Path) -> tuple[int, int, int] | None:
    stem = hlsl_path.stem
    for dx in sorted(dxil_dir.glob(f"{stem}.*.dxil")):
        m = DXIL_RE.match(dx.name)
        if m and m.group("stem") == stem:
            return int(m.group("bx")), int(m.group("by")), int(m.group("bz"))
    return None


def delete_kernel_dxils(dxil_dir: Path, stem: str, dry_run: bool) -> list[str]:
    removed = []
    if not dxil_dir.is_dir():
        return removed
    for dx in sorted(dxil_dir.glob(f"{stem}.*.dxil")):
        m = DXIL_RE.match(dx.name)
        if m and m.group("stem") == stem:
            removed.append(dx.name)
            if not dry_run:
                dx.unlink()
    return removed


def main() -> int:
    default_cache = Path(os.environ.get("LOCALAPPDATA", ".")) / "d4r" / "nvxrt"
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--cache", type=Path, default=default_cache, help="Path to d4r nvxrt cache")
    ap.add_argument("--skip-wave64", action="store_true", help="Skip general WaveSize(32)->64 audit pass")
    ap.add_argument("--skip-parity", action="store_true", help="Skip 4 explicit parity WaveSize/25b overrides")
    ap.add_argument(
        "--no-pointer-clamp",
        action="store_true",
        help="Remove per-access heap clamp in hlsl/rt.hlsl and clear stale DXIL (-0.097 ms on Lite)",
    )
    ap.add_argument("--dry-run", action="store_true", help="Show planned changes without modifying files")
    args = ap.parse_args()

    cache = args.cache.resolve()
    hlsl_dir = cache / "hlsl"
    dxil_dir = cache / "dxil"
    kern_dir = cache / "kernels"

    if not hlsl_dir.is_dir():
        print(f"ERROR: missing hlsl directory in cache: {cache}", file=sys.stderr)
        return 1

    changed_hlsls: list[str] = []
    deleted_dxils: list[str] = []
    notes: list[str] = []

    # 1. General selective WaveSize(64) audit & patch (must run BEFORE --no-pointer-clamp
    #    deletes *.dxil, because existing DXIL filenames encode block thread counts!)
    override_names = {name for name, _ in PARITY_WAVE_OVERRIDES}
    if not args.skip_wave64:
        for hp in sorted(hlsl_dir.glob("*.hlsl")):
            if hp.name == "rt.hlsl" or hp.name in override_names:
                continue
            if any(hp.name.startswith(pref) for pref in EXPLICIT_W64_EXCLUDES):
                continue
            text = hp.read_text(encoding="utf-8", errors="ignore")
            code = strip_comments(text)
            ws_m = WAVE_SIZE_RE.search(code)
            if not ws_m or ws_m.group(1) != "32":
                continue
            if any(pat.search(code) for _, pat in EXCLUDE_PATTERNS):
                continue

            # Determine effective block thread count from #define overrides or existing DXIL filename
            ov_bx = parse_define(code, "NVX_BX")
            ov_by = parse_define(code, "NVX_BY")
            ov_bz = parse_define(code, "NVX_BZ")
            dims = find_block_dims(hp, dxil_dir)
            if ov_bx is not None and ov_by is not None and ov_bz is not None:
                eb_x, eb_y, eb_z = ov_bx, ov_by, ov_bz
            elif dims is not None:
                eb_x = ov_bx if ov_bx is not None else dims[0]
                eb_y = ov_by if ov_by is not None else dims[1]
                eb_z = ov_bz if ov_bz is not None else dims[2]
            else:
                # Without a DXIL or explicit defines, skip safely instead of guessing thread count.
                continue

            threads = eb_x * eb_y * eb_z
            if threads < 64 or threads % 64 != 0:
                continue

            new_text, count = re.subn(r"\[WaveSize\(32\)\]", "[WaveSize(64)]", text)
            if count == 1:
                if not args.dry_run:
                    hp.write_text(new_text, encoding="utf-8", newline="\n")
                changed_hlsls.append(f"{hp.name} (WaveSize 32->64)")
                deleted_dxils.extend(delete_kernel_dxils(dxil_dir, hp.stem, args.dry_run))

    # 2. Optional rt.hlsl no-pointer-clamp (idempotent; clears all stale DXILs because rt.hlsl is included)
    if args.no_pointer_clamp:
        rt = hlsl_dir / "rt.hlsl"
        if not rt.is_file():
            notes.append("rt.hlsl: missing (skipped)")
        else:
            raw = rt.read_bytes()
            if RT_NEW in raw:
                notes.append("rt.hlsl: no-pointer-clamp already applied")
            elif RT_OLD in raw:
                updated = raw.replace(RT_OLD, RT_NEW, 1)
                if DOC_OLD in updated:
                    updated = updated.replace(DOC_OLD, DOC_NEW, 1)
                if not args.dry_run:
                    rt.write_bytes(updated)
                changed_hlsls.append("rt.hlsl (no-pointer-clamp)")
                if dxil_dir.is_dir():
                    for dx in sorted(dxil_dir.glob("*.dxil")):
                        if dx.name not in deleted_dxils:
                            deleted_dxils.append(dx.name)
                        if not args.dry_run:
                            dx.unlink()
            else:
                notes.append("rt.hlsl: nvx_off signature did not match expected upstream line (skipped)")

    # 3. Explicit parity WaveSize overrides + 25b meta
    if not args.skip_parity:
        for name, target_ws in PARITY_WAVE_OVERRIDES:
            hp = hlsl_dir / name
            if not hp.is_file():
                notes.append(f"{name}: not in cache (skipped)")
                continue
            text = hp.read_text(encoding="utf-8", errors="ignore")
            ws_m = WAVE_SIZE_RE.search(text)
            if not ws_m:
                notes.append(f"{name}: no [WaveSize(...)] attribute (skipped)")
                continue
            cur_ws = int(ws_m.group(1))
            if cur_ws == target_ws:
                notes.append(f"{name}: already WaveSize({target_ws})")
                continue
            new_text, count = re.subn(rf"\[WaveSize\({cur_ws}\)\]", f"[WaveSize({target_ws})]", text)
            if count != 1:
                notes.append(f"{name}: expected 1 [WaveSize({cur_ws})], found {count} (skipped)")
                continue
            if not args.dry_run:
                hp.write_text(new_text, encoding="utf-8", newline="\n")
            changed_hlsls.append(f"{name} (WaveSize {cur_ws}->{target_ws})")
            deleted_dxils.extend(delete_kernel_dxils(dxil_dir, hp.stem, args.dry_run))

        # 25b494d3 meta alignment (replace any existing t1_block/t1_grid cleanly to avoid duplicate lines)
        meta_matches = list(kern_dir.glob(f"{META_25B_GLOB}/{META_25B_NAME}")) if kern_dir.is_dir() else []
        if len(meta_matches) == 1:
            meta = meta_matches[0]
            lines = meta.read_text(encoding="utf-8").splitlines()
            new_lines = [l for l in lines if not l.startswith("t1_block ") and not l.startswith("t1_grid ")]
            new_lines.extend([META_25B_BLOCK, META_25B_GRID])
            if new_lines != lines:
                if not args.dry_run:
                    meta.write_text("\n".join(new_lines) + "\n", encoding="utf-8", newline="\n")
                notes.append(f"{meta.relative_to(cache)}: set {META_25B_BLOCK}, {META_25B_GRID}")
            else:
                notes.append(f"{meta.relative_to(cache)}: already aligned (24x32x1)")
        elif len(meta_matches) == 0:
            notes.append(f"{META_25B_NAME}: not in cache (Lite-only step skipped)")
        else:
            notes.append(f"{META_25B_NAME}: multiple matches ({len(meta_matches)}), skipped")

    mode_tag = "[DRY-RUN] " if args.dry_run else ""
    print(f"{mode_tag}cache: {cache}")
    print(f"{mode_tag}changed HLSL: {len(changed_hlsls)}")
    for item in changed_hlsls:
        print(f"  * {item}")
    print(f"{mode_tag}deleted stale DXIL: {len(deleted_dxils)} (host will JIT cleanly on first use)")
    for n in notes:
        print(f"  - {n}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
