"""Process, power-of-2 normalize (2K), bake 3D PBR maps (_N + _ORM), and stage all
57 Area 1 (01_Area1_Sandover_Hub) upscaled world surface textures into:
  JakHybridUE/RawAssets/Textures/Area1Surfaces/

Also archives the PS2 originals into _Already_Upscaled_Originals_Archive/,
saves 2K previews + raw uploads into _Already_Upscaled_Area1_Surfaces/,
updates texture_manifest.csv & READMEs, and cleans up 01_Area1_Sandover_Hub/.
"""
from __future__ import annotations

import argparse
import csv
import hashlib
import json
import math
import shutil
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

from tone_match_and_bake_pbr import bake_multiscale_pbr_maps, tone_match_oklab

from texture_pack_paths import JAK1_WORLD_DIR

AI_DIR = JAK1_WORLD_DIR
PRIORITY_DIR = AI_DIR / "00_Priority_Cliffs_Walls_And_Ground"
HUB1_DIR = PRIORITY_DIR / "01_Area1_Sandover_Hub"
PREVIEW_DIR = AI_DIR / "_Already_Upscaled_Area1_Surfaces"
RAW_UPLOADS_DIR = PREVIEW_DIR / "raw_uploads"
UNUSED_UPLOADS_DIR = RAW_UPLOADS_DIR / "_unused"
ARCH_UPSCALED_DIR = AI_DIR / "_Already_Upscaled_Originals_Archive"
ARCH_DUPES_DIR = AI_DIR / "_Deduplicated_Repeats_Archive"
STAGED_DIR = REPO_ROOT / "JakHybridUE" / "RawAssets" / "Textures" / "Area1Surfaces"
CSV_PATH = AI_DIR / "texture_manifest.csv"

SUBFOLDERS = (
    "01_Cliffs_And_Rocks",
    "02_Ground_Grass_Sand_Paths",
    "03_Walls_Architecture_And_Floors",
)

# Misnamed upload in 02_Ground_Grass_Sand_Paths: visually verified to be fcn-coal
EXPLICIT_RENAME_MAP = {
    ("02_Ground_Grass_Sand_Paths", "trn-geyser"): "fcn-coal",
}

# Canonical Area 1 stem without a separate upscale file that shares identical artwork
EXTRA_CANONICAL_LINKS = {
    "cmn-precursor-stonehenge-rim-hitweak": ["cmn-precursor-stonehenge-rim"],
}

NON_TILING_HERO_KEYWORDS = (
    "statue-rock",
    "treebark-01-end",
    "watchtower-base",
    "stonehengetop",
    "circuitpattern-andwall",
    "sculptstone",
    "bridgepod",
)

CATEGORY_PBR_DEFAULTS = {
    "01_Cliffs_And_Rocks": {
        "bump_strength": 3.2,
        "base_rough": 0.82,
        "detail_tiling": 0.0028,
        "detail_normal_strength": 0.62,
        "detail_ao_strength": 0.34,
        "detail_rough_strength": 0.72,
    },
    "02_Ground_Grass_Sand_Paths": {
        "bump_strength": 2.6,
        "base_rough": 0.84,
        "detail_tiling": 0.0050,
        "detail_normal_strength": 0.52,
        "detail_ao_strength": 0.28,
        "detail_rough_strength": 0.68,
    },
    "03_Walls_Architecture_And_Floors": {
        "bump_strength": 2.8,
        "base_rough": 0.74,
        "detail_tiling": 0.0065,
        "detail_normal_strength": 0.50,
        "detail_ao_strength": 0.30,
        "detail_rough_strength": 0.70,
    },
}


def _nearest_po2(val: int, lo: int = 512, hi: int = 8192) -> int:
    val = max(lo, min(hi, int(val)))
    p_lo = 1 << (val.bit_length() - 1)
    p_hi = min(hi, p_lo << 1)
    if p_lo < lo:
        return lo
    # Choose nearest Po2 in log space so 5760 -> 4096, 2880 -> 2048, 3072 -> 4096
    if p_hi > p_lo and (val / p_lo) >= math.sqrt(2.0):
        return p_hi
    return p_lo


def _target_po2_size(w: int, h: int, max_dim: int = 8192) -> tuple[int, int]:
    """Zero-downscale power-of-2 sizing up to max_dim (never caps 4K/8K uploads to 2K)."""
    aspect = w / max(h, 1)
    hi = min(8192, max_dim)
    if aspect >= 3.0:
        if w >= 6000:
            return (hi, max(512, hi // 4))
        tw = min(hi, 4096) if w >= 3000 else max(1024, _nearest_po2(w, 512, hi))
        return (tw, max(256, tw // 4))
    if aspect >= 1.5:
        tw = min(hi, 8192) if w >= 6000 else (min(hi, 4096) if w >= 3000 else max(1024, _nearest_po2(w, 512, hi)))
        return (tw, max(512, tw // 2))
    if aspect <= 0.34:
        if h >= 6000:
            return (max(512, hi // 4), hi)
        th = min(hi, 4096) if h >= 3000 else max(1024, _nearest_po2(h, 512, hi))
        return (max(256, th // 4), th)
    if aspect <= 0.67:
        th = min(hi, 8192) if h >= 6000 else (min(hi, 4096) if h >= 3000 else max(1024, _nearest_po2(h, 512, hi)))
        return (max(512, th // 2), th)
    side = min(hi, 8192) if max(w, h) >= 6000 else (min(hi, 4096) if max(w, h) >= 3000 else max(1024, _nearest_po2(max(w, h), 512, hi)))
    return (side, side)


def _sample_corner_bg(orig_png: Path | None) -> tuple[int, int, int]:
    if orig_png is None or not orig_png.is_file():
        return (155, 130, 105)
    with Image.open(orig_png) as im:
        arr = np.asarray(im.convert("RGB"), dtype=np.uint8)
    corners = np.concatenate(
        [
            arr[:4, :4].reshape(-1, 3),
            arr[:4, -4:].reshape(-1, 3),
            arr[-4:, :4].reshape(-1, 3),
            arr[-4:, -4:].reshape(-1, 3),
        ],
        axis=0,
    )
    med = np.median(corners, axis=0)
    return (int(med[0]), int(med[1]), int(med[2]))


def _to_clean_rgb(src_path: Path, orig_png: Path | None) -> Image.Image:
    with Image.open(src_path) as im:
        if "A" in im.mode or im.mode == "P":
            rgba = im.convert("RGBA")
            arr = np.asarray(rgba, dtype=np.uint8)
            alpha = arr[:, :, 3]
            if float((alpha < 250).mean()) > 0.01:
                bg_rgb = _sample_corner_bg(orig_png)
                bg = Image.new("RGBA", rgba.size, (*bg_rgb, 255))
                comp = Image.alpha_composite(bg, rgba)
                return comp.convert("RGB")
        return im.convert("RGB")


def _bake_pbr_maps(
    albedo_rgb: Image.Image, bump_strength: float, base_rough: float
) -> tuple[Image.Image, Image.Image]:
    # 4-octave multiscale PBR preserving ORM.R=AO, ORM.G=Roughness, ORM.B=Height (for HLSL POM!)
    nrm_img, _rough_img, orm_img, _height_img = bake_multiscale_pbr_maps(
        albedo_rgb, bump_strength=bump_strength, base_rough=base_rough
    )
    return nrm_img, orm_img


def _safe_ue_stem(stem: str) -> str:
    return "".join(c if c.isalnum() else "_" for c in stem.lower()).strip("_")


def _move_rel(src_rel: str, dst_rel: str) -> str:
    src = AI_DIR / src_rel
    dst = AI_DIR / dst_rel
    if src == dst:
        return dst_rel
    if not src.exists():
        if dst.exists():
            return dst_rel
        raise FileNotFoundError(f"Missing expected file: {src}")
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.move(str(src), str(dst))
    return dst_rel


def _remove_empty_dirs(root: Path) -> None:
    if not root.exists():
        return
    for d in sorted(
        [p for p in root.rglob("*") if p.is_dir()],
        key=lambda p: len(p.parts),
        reverse=True,
    ):
        try:
            if not any(d.iterdir()):
                d.rmdir()
        except OSError:
            pass
    try:
        if not any(root.iterdir()):
            root.rmdir()
    except OSError:
        pass


def _find_raw_upload(entry: dict[str, object]) -> Path:
    candidates: list[str] = [str(entry["stem"])]
    for ms in entry.get("match_stems", []):  # type: ignore[union-attr]
        s = str(ms)
        if s not in candidates:
            candidates.append(s)
    for stem in candidates:
        for ext in (".png", ".jpg", ".jpeg", ".webp"):
            p = RAW_UPLOADS_DIR / f"{stem}{ext}"
            if p.is_file():
                return p
    # Case-insensitive fallback
    by_low = {p.stem.lower(): p for p in RAW_UPLOADS_DIR.iterdir() if p.is_file()}
    for stem in candidates:
        if stem.lower() in by_low:
            return by_low[stem.lower()]
    raise FileNotFoundError(
        f"No raw upload found in {RAW_UPLOADS_DIR} for stem={entry['stem']} (tried {candidates})"
    )


def _restage_one_entry(entry: dict[str, object]) -> dict[str, object]:
    primary_stem = str(entry["stem"])
    category = str(entry.get("category", "03_Walls_Architecture_And_Floors"))
    pbr_cfg = dict(CATEGORY_PBR_DEFAULTS.get(category, CATEGORY_PBR_DEFAULTS["03_Walls_Architecture_And_Floors"]))
    raw_dst = _find_raw_upload(entry)

    # Optional PS2 original reference for alpha-compositing fallback
    orig_png: Path | None = None
    for cand_p in ARCH_UPSCALED_DIR.rglob(f"{primary_stem}.png"):
        if cand_p.is_file():
            orig_png = cand_p
            break

    with Image.open(raw_dst) as im:
        rw, rh = im.size

    rgb_img = _to_clean_rgb(raw_dst, orig_png)
    target_w, target_h = _target_po2_size(*rgb_img.size)
    if rgb_img.size != (target_w, target_h):
        rgb_img = rgb_img.resize((target_w, target_h), Image.Resampling.LANCZOS)

    bump_strength = float(pbr_cfg["bump_strength"])
    base_rough = float(entry.get("base_roughness", pbr_cfg["base_rough"]))
    nrm_img, orm_img = _bake_pbr_maps(rgb_img, bump_strength=bump_strength, base_rough=base_rough)

    ue_prefix = str(entry["ue_prefix"])
    bc_name = f"{ue_prefix}_BC.png"
    n_name = f"{ue_prefix}_N.png"
    orm_name = f"{ue_prefix}_ORM.png"

    STAGED_DIR.mkdir(parents=True, exist_ok=True)
    PREVIEW_DIR.mkdir(parents=True, exist_ok=True)
    rgb_img.save(STAGED_DIR / bc_name, format="PNG")
    nrm_img.save(STAGED_DIR / n_name, format="PNG")
    orm_img.save(STAGED_DIR / orm_name, format="PNG")
    rgb_img.save(PREVIEW_DIR / f"{primary_stem}.png", format="PNG")

    updated = dict(entry)
    updated["size"] = [target_w, target_h]
    updated["raw_size"] = [rw, rh]
    updated["mode"] = "RGB"
    updated["uv_tiling_scale"] = 1.35 if primary_stem == "tra-grass" else float(entry.get("uv_tiling_scale", 1.0))
    updated["files"] = {"BC": bc_name, "N": n_name, "ORM": orm_name}
    updated["preview_file"] = (
        f"TextureUpgradePack/Jak1/World_Textures/_Already_Upscaled_Area1_Surfaces/{primary_stem}.png"
    )
    return updated


def restage_from_raw(workers: int = 10) -> None:
    manifest_path = STAGED_DIR / "area1_surfaces_manifest.json"
    if not manifest_path.is_file():
        raise FileNotFoundError(f"Missing existing manifest: {manifest_path}")
    data = json.loads(manifest_path.read_text(encoding="utf-8"))
    entries: list[dict[str, object]] = list(data["surface_sets"])
    print(f"[Area1Restage] Re-staging {len(entries)} Area 1 sets at full 4K/8K Po2 with {workers} workers...", flush=True)

    results_by_stem: dict[str, dict[str, object]] = {}
    with ProcessPoolExecutor(max_workers=max(1, int(workers))) as ex:
        futs = {ex.submit(_restage_one_entry, e): str(e["stem"]) for e in entries}
        for i, fut in enumerate(as_completed(futs), 1):
            res = fut.result()
            st = str(res["stem"])
            results_by_stem[st] = res
            print(f"  [{i:02d}/{len(entries)}] {st}: {res['raw_size']} -> {res['size']} (tiling={res['uv_tiling_scale']})", flush=True)

    ordered = [results_by_stem[str(e["stem"])] for e in entries]
    data["surface_sets"] = ordered
    manifest_path.write_text(json.dumps(data, indent=2), encoding="utf-8")
    print(f"[Area1Restage] Updated {manifest_path} with {len(ordered)} full-res sets (ORM.B=Height preserved).", flush=True)


def upgrade_leafyground_4k() -> None:
    hero_dir = REPO_ROOT / "JakHybridUE" / "RawAssets" / "Textures" / "UpscaledHero"
    hero_manifest_path = hero_dir / "hero_10_manifest.json"
    backup_dir = hero_dir / "_backup_2k_leafyground"
    hero_preview = AI_DIR / "_Already_Upscaled_Hero_10" / "12_village_leafy_ground.png"
    prefix = "T_JakUp_12_village_leafy_ground"
    channels = ("BC", "N", "R", "H", "ORM")

    backup_dir.mkdir(parents=True, exist_ok=True)
    for ch in channels:
        src = hero_dir / f"{prefix}_{ch}.png"
        dst = backup_dir / f"{prefix}_{ch}.png"
        if src.is_file() and not dst.is_file():
            shutil.copy2(src, dst)

    ref_bc_path = backup_dir / f"{prefix}_BC.png"
    src_grass_path = _find_raw_upload({"stem": "tra-grass", "match_stems": ["tra-grass"]})
    if not ref_bc_path.is_file():
        raise FileNotFoundError(f"Missing 2K leafyground reference backup: {ref_bc_path}")

    with Image.open(src_grass_path) as s_im, Image.open(ref_bc_path) as r_im:
        src_rgb = s_im.convert("RGB")
        tw, th = _target_po2_size(*src_rgb.size)
        if src_rgb.size != (tw, th):
            src_rgb = src_rgb.resize((tw, th), Image.Resampling.LANCZOS)
        matched_rgba = tone_match_oklab(src_rgb, r_im.convert("RGB"), strength=0.68)
        bc_rgb = matched_rgba.convert("RGB")

    nrm_img, rough_img, orm_img, height_img = bake_multiscale_pbr_maps(
        bc_rgb, bump_strength=2.6, base_rough=0.86
    )

    bc_rgb.save(hero_dir / f"{prefix}_BC.png", format="PNG")
    nrm_img.save(hero_dir / f"{prefix}_N.png", format="PNG")
    rough_img.save(hero_dir / f"{prefix}_R.png", format="PNG")
    height_img.save(hero_dir / f"{prefix}_H.png", format="PNG")
    orm_img.save(hero_dir / f"{prefix}_ORM.png", format="PNG")
    hero_preview.parent.mkdir(parents=True, exist_ok=True)
    bc_rgb.save(hero_preview, format="PNG")

    if hero_manifest_path.is_file():
        hdata = json.loads(hero_manifest_path.read_text(encoding="utf-8"))
        for entry in hdata.get("hero_sets", []):
            if entry.get("key") == "12_village_leafy_ground":
                entry["size"] = [tw, th]
                entry["raw_source"] = "Area1Surfaces/raw_uploads/tra-grass.png (OKLab tone-matched 0.68)"
                entry["base_roughness"] = 0.86
                entry["uv_tiling_scale"] = 1.4
                entry["uv_tiling_by_substring"] = {"vil1-jng-leafyground": 2.0}
                entry["preview_file"] = "TextureUpgradePack/Jak1/World_Textures/_Already_Upscaled_Hero_10/12_village_leafy_ground.png"
                break
        hero_manifest_path.write_text(json.dumps(hdata, indent=2), encoding="utf-8")

    print(f"[LeafyGround4K] Upgraded {prefix} to {tw}x{th} (tone-matched from tra-grass.png, ORM.B=Height intact, tiling=2.0 Sandover / 1.4 Beach+Jungle).", flush=True)


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--restage-from-raw", action="store_true", help="Re-stage existing 53 Area 1 sets from raw_uploads at full 4K/8K Po2.")
    ap.add_argument("--upgrade-leafyground-4k", action="store_true", help="Upgrade T_JakUp_12_village_leafy_ground to tone-matched 4K tra-grass.")
    ap.add_argument("--workers", type=int, default=10, help="Parallel worker count for --restage-from-raw.")
    args = ap.parse_args()

    if args.restage_from_raw or args.upgrade_leafyground_4k:
        if args.restage_from_raw:
            restage_from_raw(workers=args.workers)
        if args.upgrade_leafyground_4k:
            upgrade_leafyground_4k()
        return

    STAGED_DIR.mkdir(parents=True, exist_ok=True)
    PREVIEW_DIR.mkdir(parents=True, exist_ok=True)
    RAW_UPLOADS_DIR.mkdir(parents=True, exist_ok=True)
    ARCH_UPSCALED_DIR.mkdir(parents=True, exist_ok=True)

    with open(CSV_PATH, newline="", encoding="utf-8") as f:
        reader = csv.DictReader(f)
        rows = list(reader)
        fieldnames = list(reader.fieldnames or [])

    for extra_col in (
        "upscale_status",
        "original_export_path",
        "canonical_path",
        "canonical_stem",
    ):
        if extra_col not in fieldnames:
            fieldnames.append(extra_col)

    # 1. Gather all 57 expected Area 1 canonical rows and their deduplicated repeat rows
    area1_canon_rows: dict[str, dict[str, str]] = {}
    canon_to_repeats: dict[str, list[dict[str, str]]] = defaultdict(list)

    for r in rows:
        cp = r.get("canonical_path", "")
        rel = r["relative_path"]
        if rel.startswith("00_Priority_Cliffs_Walls_And_Ground/01_Area1_Sandover_Hub/"):
            stem_low = Path(rel).stem.lower()
            area1_canon_rows[stem_low] = r
        elif cp.startswith("00_Priority_Cliffs_Walls_And_Ground/01_Area1_Sandover_Hub/"):
            cstem = Path(cp).stem.lower()
            canon_to_repeats[cstem].append(r)

    if len(area1_canon_rows) != 57:
        raise RuntimeError(
            f"Expected 57 Area 1 canonical rows in texture_manifest.csv, found {len(area1_canon_rows)}. "
            "(If already staged, re-runs are not yet needed.)"
        )

    # 2. Discover upscaled source files & original PNGs inside 01_Area1_Sandover_Hub/
    # Index nested original PNGs by stem
    nested_orig_by_stem: dict[str, Path] = {}
    upscaled_items: list[tuple[str, str, Path]] = []  # (subfolder, stem_low, path)

    for sub in SUBFOLDERS:
        sub_dir = HUB1_DIR / sub
        if not sub_dir.is_dir():
            raise FileNotFoundError(f"Missing Area 1 subfolder: {sub_dir}")
        for p in sorted(sub_dir.iterdir()):
            if p.is_file() and p.suffix.lower() in (".png", ".jpg", ".jpeg"):
                raw_stem = p.stem.lower()
                mapped_stem = EXPLICIT_RENAME_MAP.get((sub, raw_stem), raw_stem)
                upscaled_items.append((sub, mapped_stem, p))
            elif p.is_dir():
                for np_file in sorted(p.rglob("*")):
                    if not np_file.is_file():
                        continue
                    if np_file.stem.lower() in area1_canon_rows:
                        nested_orig_by_stem[np_file.stem.lower()] = np_file
                    else:
                        # Unused draft upload (e.g. 19c42d25-*.jpg)
                        UNUSED_UPLOADS_DIR.mkdir(parents=True, exist_ok=True)
                        shutil.move(
                            str(np_file), str(UNUSED_UPLOADS_DIR / np_file.name)
                        )

    # Verify all 57 canonical stems are accounted for
    covered_stems = {stem for _, stem, _ in upscaled_items}
    for extra_list in EXTRA_CANONICAL_LINKS.values():
        covered_stems.update(extra_list)
    missing_canon = sorted(set(area1_canon_rows.keys()) - covered_stems)
    if missing_canon:
        raise RuntimeError(f"Missing upscaled files for Area 1 stems: {missing_canon}")

    # 3. Group upscaled files by source MD5 so identical upscales share one UE5 set
    by_md5: dict[str, list[tuple[str, str, Path]]] = defaultdict(list)
    for sub, stem, p in upscaled_items:
        h = hashlib.md5(p.read_bytes()).hexdigest()
        by_md5[h].append((sub, stem, p))

    manifest_entries: list[dict[str, object]] = []
    stem_to_primary_stem: dict[str, str] = {}

    for _md5, group in sorted(by_md5.items(), key=lambda kv: kv[1][0][1]):
        # Choose primary representative (prefer shorter/canonical name, or first sorted)
        group_sorted = sorted(group, key=lambda x: (len(x[1]), x[1]))
        primary_sub, primary_stem, primary_path = group_sorted[0]

        # Collect all canonical stems + deduplicated cross-level aliases for this set
        match_stems: set[str] = set()
        group_canon_stems: list[str] = []
        for _s, st, _p in group_sorted:
            group_canon_stems.append(st)
            match_stems.add(st)
            for extra in EXTRA_CANONICAL_LINKS.get(st, []):
                group_canon_stems.append(extra)
                match_stems.add(extra)
        for cs in list(group_canon_stems):
            for rep_row in canon_to_repeats.get(cs, []):
                match_stems.add(Path(rep_row["original_export_path"]).stem.lower())
            stem_to_primary_stem[cs] = primary_stem

        # Move raw upload(s) to _Already_Upscaled_Area1_Surfaces/raw_uploads/
        raw_dst = RAW_UPLOADS_DIR / f"{primary_stem}{primary_path.suffix.lower()}"
        shutil.move(str(primary_path), str(raw_dst))
        for _s, extra_stem, extra_p in group_sorted[1:]:
            extra_dst = RAW_UPLOADS_DIR / f"{extra_stem}{extra_p.suffix.lower()}"
            shutil.move(str(extra_p), str(extra_dst))

        # Convert, composite alpha if needed, resize to 2K PoT, and bake PBR maps
        orig_png = nested_orig_by_stem.get(primary_stem)
        rgb_img = _to_clean_rgb(raw_dst, orig_png)
        target_w, target_h = _target_po2_size(*rgb_img.size)
        if rgb_img.size != (target_w, target_h):
            rgb_img = rgb_img.resize((target_w, target_h), Image.Resampling.LANCZOS)

        pbr_cfg = dict(CATEGORY_PBR_DEFAULTS[primary_sub])
        if any(kw in primary_stem for kw in NON_TILING_HERO_KEYWORDS):
            pbr_cfg["detail_normal_strength"] = min(
                float(pbr_cfg["detail_normal_strength"]), 0.38
            )
            pbr_cfg["detail_ao_strength"] = min(
                float(pbr_cfg["detail_ao_strength"]), 0.22
            )

        nrm_img, orm_img = _bake_pbr_maps(
            rgb_img,
            bump_strength=float(pbr_cfg["bump_strength"]),
            base_rough=float(pbr_cfg["base_rough"]),
        )

        safe_stem = _safe_ue_stem(primary_stem)
        ue_prefix = f"T_JakArea1_{safe_stem}"
        bc_name = f"{ue_prefix}_BC.png"
        n_name = f"{ue_prefix}_N.png"
        orm_name = f"{ue_prefix}_ORM.png"

        rgb_img.save(STAGED_DIR / bc_name, format="PNG")
        nrm_img.save(STAGED_DIR / n_name, format="PNG")
        orm_img.save(STAGED_DIR / orm_name, format="PNG")

        preview_path = PREVIEW_DIR / f"{primary_stem}.png"
        rgb_img.save(preview_path, format="PNG")

        manifest_entries.append(
            {
                "stem": primary_stem,
                "ue_prefix": ue_prefix,
                "category": primary_sub,
                "size": [target_w, target_h],
                "mode": "RGB",
                "match_stems": sorted(match_stems),
                "detail_tiling": float(pbr_cfg["detail_tiling"]),
                "detail_normal_strength": float(pbr_cfg["detail_normal_strength"]),
                "detail_ao_strength": float(pbr_cfg["detail_ao_strength"]),
                "detail_rough_strength": float(pbr_cfg["detail_rough_strength"]),
                "base_roughness": float(pbr_cfg["base_rough"]),
                "files": {
                    "BC": bc_name,
                    "N": n_name,
                    "ORM": orm_name,
                },
                "preview_file": f"TextureUpgradePack/Jak1/World_Textures/_Already_Upscaled_Area1_Surfaces/{primary_stem}.png",
            }
        )

    manifest_path = STAGED_DIR / "area1_surfaces_manifest.json"
    manifest_path.write_text(
        json.dumps({"surface_sets": manifest_entries}, indent=2), encoding="utf-8"
    )

    # 4. Archive original PS2 PNGs (57 canonical + their deduplicated repeats) & update CSV
    archived_canon = 0
    archived_repeats = 0

    for cstem, r in area1_canon_rows.items():
        orig_rel = r["original_export_path"]
        arch_rel = f"{ARCH_UPSCALED_DIR.name}/{orig_rel}"
        primary_stem = stem_to_primary_stem[cstem]
        # Prefer moving the untouched PS2 PNG from nested_orig_by_stem (or top-level if any)
        nested_src = nested_orig_by_stem.get(cstem)
        top_src = AI_DIR / r["relative_path"]
        arch_dst = AI_DIR / arch_rel
        arch_dst.parent.mkdir(parents=True, exist_ok=True)
        if nested_src is not None and nested_src.is_file():
            shutil.move(str(nested_src), str(arch_dst))
            if top_src.is_file() and top_src != nested_src:
                top_src.unlink()
        elif top_src.is_file():
            shutil.move(str(top_src), str(arch_dst))
        elif not arch_dst.is_file():
            raise FileNotFoundError(f"Missing original PS2 PNG for {cstem}: {orig_rel}")

        r["relative_path"] = arch_rel
        r["upscale_status"] = f"already_upscaled_and_wired:area1:{primary_stem}"
        r["canonical_path"] = ""
        r["canonical_stem"] = ""
        archived_canon += 1

        for rep in canon_to_repeats.get(cstem, []):
            rep_orig = rep["original_export_path"]
            rep_arch = f"{ARCH_UPSCALED_DIR.name}/{rep_orig}"
            rep["relative_path"] = _move_rel(rep["relative_path"], rep_arch)
            rep["upscale_status"] = f"already_upscaled_and_wired:area1:{primary_stem}"
            rep["canonical_path"] = ""
            rep["canonical_stem"] = ""
            archived_repeats += 1

    # Remove empty 01_Area1_Sandover_Hub folders
    _remove_empty_dirs(HUB1_DIR)

    with open(CSV_PATH, "w", newline="", encoding="utf-8") as f:
        writer = csv.DictWriter(f, fieldnames=fieldnames)
        writer.writeheader()
        writer.writerows(rows)

    _update_readmes(manifest_entries, rows)

    print(
        f"[Area1Stage] Staged {len(manifest_entries)} unique PBR sets "
        f"({len(manifest_entries) * 3} PNGs: BC+N+ORM) -> {STAGED_DIR}"
    )
    print(
        f"[Area1Stage] Archived {archived_canon} Area 1 originals + "
        f"{archived_repeats} deduplicated repeat copies -> {ARCH_UPSCALED_DIR}"
    )


def _update_readmes(
    manifest_entries: list[dict[str, object]], rows: list[dict[str, str]]
) -> None:
    # 1. Update 00_Priority_Cliffs_Walls_And_Ground/README_PRIORITY_SURFACES.md
    hub_counts: dict[str, dict[str, int]] = defaultdict(lambda: defaultdict(int))
    for r in rows:
        rel = r["relative_path"]
        if rel.startswith(PRIORITY_DIR.name + "/"):
            parts = rel.split("/")
            if len(parts) >= 3:
                hub_counts[parts[1]][parts[2]] += 1

    lines = [
        "# Priority World Surfaces: Cliffs, Ground & Walls",
        "",
        "These are the **unique, deduplicated** main world terrain, cliff, rock, ground, grass, sand, path, wall, and floor textures remaining to upscale, grouped by Hub/Area.",
        "Every texture here automatically maps back to all duplicate/palettized copies across other levels via `../texture_manifest.csv` (`canonical_path`).",
        "",
        "## Area 1 Surfaces Already Upscaled (Complete)",
        "",
        "- **Hero 10 (`../_Already_Upscaled_Hero_10/`):** Core Sandover/Beach/Training huts, sandstone cliffs (`09_beach_rock`), dirt paths (`10_beach_path`), idol brick, leafy grass.",
        "- **User Batch 1 (`../_Already_Upscaled_User_Batch1/`):** Precursor metals, edging, scripts, stonehenge top, bluelight & palm trees.",
        f"- **Area 1 Surfaces (`../_Already_Upscaled_Area1_Surfaces/`):** All **{len(manifest_entries)}** unique Area 1 cliff, sand, grass, ground, stone wall, wood, and Precursor surface sets (covering all 57 canonical stems + cross-level aliases, 2K BaseColor + Normal + ORM).",
        "",
        "## Remaining Priority Folder Breakdown",
        "",
        "| Area / Hub | Cliffs & Rocks | Ground / Grass / Sand | Walls / Arch / Floors | Total |",
        "| --- | ---: | ---: | ---: | ---: |",
        "| `01_Area1_Sandover_Hub/` | 0 | 0 | 0 | **0 (Done!)** |",
    ]
    for hub in sorted(hub_counts.keys()):
        c = hub_counts[hub]
        cr = c.get("01_Cliffs_And_Rocks", 0)
        gr = c.get("02_Ground_Grass_Sand_Paths", 0)
        wl = c.get("03_Walls_Architecture_And_Floors", 0)
        lines.append(f"| `{hub}/` | {cr} | {gr} | {wl} | {cr + gr + wl} |")
    lines.append("")
    (PRIORITY_DIR / "README_PRIORITY_SURFACES.md").write_text(
        "\n".join(lines), encoding="utf-8"
    )

    # 2. Update root Textures_For_AI_Upscale/README.md
    folder_counts: dict[str, int] = defaultdict(int)
    todo_count = 0
    for r in rows:
        folder_counts[r["relative_path"].split("/")[0]] += 1
        if r.get("upscale_status", "todo") == "todo":
            todo_count += 1
    envmap_masks = sum(1 for r in rows if r.get("envmap_mask_path"))

    root_lines = [
        "# Jak & Daxter: The Precursor Legacy — Textures for AI Upscaling & Reimagining",
        "",
        "This workspace has been **deduplicated and filtered** so you never double up on already-upscaled surfaces, updated characters/mobs, or cross-level texture repeats.",
        "",
        f"- **Remaining TODO textures to upscale:** **{todo_count:,}** unique files",
        f"  - `00_Priority_Cliffs_Walls_And_Ground/`: **{folder_counts['00_Priority_Cliffs_Walls_And_Ground']:,}** remaining main world cliff, rock, wall, ground, and floor textures (Area 1 complete; Area 2 Rock Village Hub is next!).",
        f"  - `04_Levels/`: **{folder_counts['04_Levels']:,}** remaining unique level props, vehicles, foliage cutouts, sky overlays, and liquids.",
        f"  - `02_Global_Shared/`: **{folder_counts['02_Global_Shared']:,}** shared collectables, VFX particles, ocean, and reflection maps.",
        f"  - `03_UI_HUD_And_Screens/`: **{folder_counts['03_UI_HUD_And_Screens']:,}** UI, HUD, fonts, title & demo screens.",
        f"  - `05_UE5_Custom_And_Procedural/`: **{folder_counts['05_UE5_Custom_And_Procedural']:,}** custom UE5 PBR/procedural maps.",
        "- **Already Upscaled & Wired Into UE5:**",
        "  - `_Already_Upscaled_Hero_10/`: 10 core Sandover/Beach PBR sets.",
        "  - `_Already_Upscaled_User_Batch1/`: 16 Sandover/Precursor/palm sets.",
        f"  - `_Already_Upscaled_Area1_Surfaces/`: **{len(manifest_entries)}** Area 1 Sandover Hub cliff, ground, sand & wall 2K PBR sets (`BC + N + ORM`).",
        "- **Archived (Do Not Upscale):**",
        f"  - `_Already_Upscaled_Originals_Archive/`: **{folder_counts['_Already_Upscaled_Originals_Archive']:,}** PS2 originals already replaced.",
        f"  - `_Skipped_Characters_And_Mobs_Archive/`: **{folder_counts['_Skipped_Characters_And_Mobs_Archive']:,}** character & mob textures already updated via `JakTextureTool/` & `CharacterHybrid`.",
        f"  - `_Deduplicated_Repeats_Archive/`: **{folder_counts['_Deduplicated_Repeats_Archive']:,}** exact and palette-reindexed cross-level duplicates (`canonical_path` in `texture_manifest.csv`).",
        f"  - `06_PS2_Envmap_Shininess_Masks/`: **{envmap_masks:,}** grayscale PS2 shininess masks.",
        "",
    ]
    (AI_DIR / "README.md").write_text("\n".join(root_lines), encoding="utf-8")


if __name__ == "__main__":
    main()
