"""Process, power-of-2 normalize, bake 3D PBR maps (_BC, _N, _ORM), and stage
any upscaled world surface textures placed in Textures_For_AI_Upscale_Jak2/ or
Textures_For_AI_Upscale_Jak3/.

Automatically detects any upscaled file (.png with dimensions strictly larger
than its original CSV dimensions or >= 512px, or .jpg/.jpeg/.webp replacement),
resolves all deduplicated within-game & cross-game aliases from
`texture_manifest.csv`, and outputs UE-ready PBR sets into:
  JakHybridUE/RawAssets/Textures/TrilogySurfaces_Jak2/
  JakHybridUE/RawAssets/Textures/TrilogySurfaces_Jak3/

Usage:
  python tools/stage_trilogy_surfaces.py --game all
  python tools/stage_trilogy_surfaces.py --game jak2
"""
from __future__ import annotations

import argparse
import csv
import json
import math
import re
import sys
from collections import defaultdict
from concurrent.futures import ProcessPoolExecutor, as_completed
from pathlib import Path

import numpy as np
from PIL import Image, ImageFilter

REPO_ROOT = Path(__file__).resolve().parents[1]
TOOLS_DIR = REPO_ROOT / "tools"
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))
from texture_pack_paths import JAK2_WORLD_DIR, JAK3_WORLD_DIR, JAKX_WORLD_DIR
from tone_match_and_bake_pbr import bake_multiscale_pbr_maps
RAW_TEXTURES_DIR = REPO_ROOT / "JakHybridUE" / "RawAssets" / "Textures"

GAME_DIRS = {
    "jak2": {
        "ai_dir": JAK2_WORLD_DIR,
        "staged_dir": RAW_TEXTURES_DIR / "TrilogySurfaces_Jak2",
        "manifest": "trilogy_surfaces_jak2_manifest.json",
        "prefix": "T_Jak2Up",
    },
    "jak3": {
        "ai_dir": JAK3_WORLD_DIR,
        "staged_dir": RAW_TEXTURES_DIR / "TrilogySurfaces_Jak3",
        "manifest": "trilogy_surfaces_jak3_manifest.json",
        "prefix": "T_Jak3Up",
    },
    "jakx": {
        "ai_dir": JAKX_WORLD_DIR,
        "staged_dir": RAW_TEXTURES_DIR / "TrilogySurfaces_JakX",
        "manifest": "trilogy_surfaces_jakx_manifest.json",
        "prefix": "T_JakXUp",
    },
}


def _nearest_po2(val: int, lo: int = 512, hi: int = 8192) -> int:
    val = max(lo, min(hi, int(val)))
    p_lo = 1 << (val.bit_length() - 1)
    p_hi = min(hi, p_lo << 1)
    if p_lo < lo:
        return lo
    if p_hi > p_lo and (val / p_lo) >= math.sqrt(2.0):
        return p_hi
    return p_lo


def _target_po2_size(w: int, h: int, max_dim: int = 8192) -> tuple[int, int]:
    """Zero-downscale power-of-2 sizing up to max_dim (never caps 4K/8K world textures to 2K)."""
    aspect = w / max(h, 1)
    mx = max(w, h)
    if mx >= 6000:
        hi = min(8192, max_dim)
    elif mx >= 3000:
        hi = min(4096, max_dim)
    elif mx >= 1500:
        hi = min(2048, max_dim)
    else:
        hi = min(1024, max_dim)
    if aspect >= 3.0:
        return (hi, max(256, hi // 4))
    if aspect >= 1.5:
        return (hi, max(512, hi // 2))
    if aspect <= 0.34:
        return (max(256, hi // 4), hi)
    if aspect <= 0.67:
        return (max(512, hi // 2), hi)
    return (hi, hi)


def _category_params(rel_path: str) -> tuple[float, float, float]:
    """Return (bump_strength, base_roughness, pom_height_ratio)."""
    low = rel_path.lower()
    if "cliffs_and_rocks" in low or "terrain" in low:
        return 3.2, 0.82, 0.036
    if "ground_grass_sand_paths" in low:
        return 2.6, 0.84, 0.028
    if "walls_architecture" in low or "metal" in low:
        return 2.8, 0.74, 0.024
    return 2.4, 0.78, 0.020


def _bake_multi_scale_pbr(
    albedo_rgb: Image.Image,
    bump_strength: float,
    base_rough: float,
) -> tuple[Image.Image, Image.Image]:
    """Generate 4-octave tangent-space normal (_N) + cavity/roughness/height (_ORM, B=Height for POM)."""
    nrm_img, _rough_img, orm_img, _height_img = bake_multiscale_pbr_maps(
        albedo_rgb, bump_strength=bump_strength, base_rough=base_rough
    )
    return nrm_img, orm_img


def _safe_ue_stem(stem: str) -> str:
    return re.sub(r"[^a-zA-Z0-9_]+", "_", stem.lower()).strip("_")


def _stage_one_trilogy_item(
    idx: int,
    canon_rel: str,
    src_p_str: str,
    w: int,
    h: int,
    stem: str,
    prefix: str,
    staged_dir_str: str,
    match_stems: list[str],
    max_dim: int = 8192,
) -> dict:
    src_p = Path(src_p_str)
    staged_dir = Path(staged_dir_str)
    bump_str, base_rough, pom_ratio = _category_params(canon_rel)
    tw, th = _target_po2_size(w, h, max_dim=max_dim)
    with Image.open(src_p) as im:
        rgba = im.convert("RGBA")
        alpha_ch = np.asarray(rgba, dtype=np.uint8)[:, :, 3]
        # PS2 GS stores alpha=128 uniformly on opaque textures; require genuine alpha variation.
        has_alpha = bool(int(np.ptp(alpha_ch)) > 8 and int(alpha_ch.min()) < 250)
        if rgba.size != (tw, th):
            rgba = rgba.resize((tw, th), Image.Resampling.LANCZOS)
        rgb = rgba.convert("RGB")
        bc_out = rgba if has_alpha else rgb

    nrm_img, orm_img = _bake_multi_scale_pbr(rgb, bump_strength=bump_str, base_rough=base_rough)
    ue_prefix = f"{prefix}_{idx:04d}_{_safe_ue_stem(stem)}"[:96]

    bc_p = staged_dir / f"{ue_prefix}_BC.png"
    n_p = staged_dir / f"{ue_prefix}_N.png"
    orm_p = staged_dir / f"{ue_prefix}_ORM.png"
    bc_out.save(bc_p)
    nrm_img.save(n_p)
    orm_img.save(orm_p)

    return {
        "stem": stem,
        "canon_rel": canon_rel,
        "ue_prefix": ue_prefix,
        "size": [tw, th],
        "raw_size": [w, h],
        "has_alpha": has_alpha,
        "base_roughness": base_rough,
        "pom_height_ratio": pom_ratio,
        "uv_tiling_scale": 1.0,
        "uv_normal_strength": 0.90,
        "uv_ao_strength": 0.65,
        "uv_rough_strength": 0.88,
        "match_stems": match_stems,
        "files": {
            "BC": bc_p.name,
            "N": n_p.name,
            "ORM": orm_p.name,
        },
    }


def stage_game(game: str, workers: int = 10, max_dim: int = 8192) -> Path:
    cfg = GAME_DIRS[game]
    ai_dir: Path = cfg["ai_dir"]
    staged_dir: Path = cfg["staged_dir"]
    csv_path = ai_dir / "texture_manifest.csv"
    staged_dir.mkdir(parents=True, exist_ok=True)
    manifest_out = staged_dir / cfg["manifest"]

    if not csv_path.is_file():
        manifest_out.write_text(
            json.dumps({"game": game, "surface_sets": []}, indent=2),
            encoding="utf-8",
        )
        print(f"[Stage:{game}] No texture_manifest.csv yet; wrote empty manifest.", flush=True)
        return manifest_out

    orig_dims_by_rel: dict[str, tuple[int, int, str]] = {}
    aliases_by_canonical: dict[str, set[str]] = defaultdict(set)

    with open(csv_path, "r", encoding="utf-8") as f:
        for row in csv.DictReader(f):
            act = row.get("active_path", "")
            stem = row.get("stem", "").lower()
            canon_src = row.get("canonical_source", "")
            canon_path = row.get("canonical_path", "")
            if act:
                orig_dims_by_rel[act] = (int(row["width"]), int(row["height"]), stem)
                aliases_by_canonical[act].add(stem)
            elif canon_src == game and canon_path and stem:
                aliases_by_canonical[canon_path].add(stem)

    # Scan active folders for any user-upscaled files
    upscaled_candidates: list[tuple[str, Path, int, int, str]] = []
    for folder in ("00_Priority_Cliffs_Walls_And_Ground", "01_Vehicles_And_Characters", "04_Levels"):
        root = ai_dir / folder
        if not root.is_dir():
            continue
        for p in sorted(root.rglob("*")):
            if not p.is_file() or p.suffix.lower() not in (".png", ".jpg", ".jpeg", ".webp"):
                continue
            if p.stem.lower().endswith(("_n", "_r", "_h", "_m", "_orm", "_ao")):
                continue
            rel_same_png = p.with_suffix(".png").relative_to(ai_dir).as_posix()
            with Image.open(p) as im:
                w, h = im.size
            if rel_same_png in orig_dims_by_rel:
                ow, oh, stem = orig_dims_by_rel[rel_same_png]
                is_upscaled = (p.suffix.lower() != ".png") or (w > ow) or (h > oh) or (max(w, h) >= 512 and (w, h) != (ow, oh))
            else:
                stem = p.stem.lower()
                is_upscaled = (p.suffix.lower() != ".png") or (max(w, h) >= 512)
            if is_upscaled:
                upscaled_candidates.append((rel_same_png, p, w, h, stem))

    surface_sets: list[dict] = []
    if upscaled_candidates:
        tasks = [
            (
                idx,
                canon_rel,
                str(src_p),
                w,
                h,
                stem,
                cfg["prefix"],
                str(staged_dir),
                sorted(aliases_by_canonical.get(canon_rel, {stem}) | {stem}),
                max_dim,
            )
            for idx, (canon_rel, src_p, w, h, stem) in enumerate(upscaled_candidates, 1)
        ]
        by_prefix: dict[str, dict] = {}
        with ProcessPoolExecutor(max_workers=max(1, min(workers, len(tasks)))) as ex:
            futs = [ex.submit(_stage_one_trilogy_item, *t) for t in tasks]
            for fut in as_completed(futs):
                entry = fut.result()
                by_prefix[entry["ue_prefix"]] = entry
        surface_sets = [by_prefix[k] for k in sorted(by_prefix.keys())]

    manifest_out.write_text(
        json.dumps({"game": game, "surface_sets": surface_sets}, indent=2),
        encoding="utf-8",
    )
    print(f"[Stage:{game}] Baked & staged {len(surface_sets)} 3D PBR surface sets -> {manifest_out}", flush=True)
    return manifest_out


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--game", choices=("jak2", "jak3", "jakx", "all"), default="all")
    ap.add_argument("--workers", type=int, default=10)
    ap.add_argument("--max-dim", type=int, default=8192)
    args = ap.parse_args()
    games = ("jak2", "jak3", "jakx") if args.game == "all" else (args.game,)
    for g in games:
        stage_game(g, workers=args.workers, max_dim=args.max_dim)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
