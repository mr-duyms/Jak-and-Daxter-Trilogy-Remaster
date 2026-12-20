"""Reorganize, deduplicate, and filter Textures_For_AI_Upscale/.

1. Archives all originals covered by expanded UpscaledHero (10) & UserUpscaled (16)
   sets into _Already_Upscaled_Originals_Archive/ (preserving *-beach-01 sand).
2. Moves updated character & mob textures (01_Characters/ + all 71 actors in
   JakTextureTool/CharacterNanoPipeline + JakTextureTool/01_Original_Jak_Textures
   + character/mob eyes/eyelids) into _Skipped_Characters_And_Mobs_Archive/,
   renaming remaining Characters_Enemies_And_Props/ -> Props_And_Vehicles/.
3. Deduplicates all remaining repeats across 04_Levels/ (exact MD5 + RGB-bytes
   MD5 + PS2 CLUT palette-reindexed cross-level copies with matching base stem
   and 16x16 RGB MAD <= 2.0) into _Deduplicated_Repeats_Archive/, keeping the
   earliest-level canonical copy and recording canonical_path in CSV.
4. Isolates main world cliff, rock, wall, and ground textures into
   00_Priority_Cliffs_Walls_And_Ground/<Hub>/<SurfaceSubfolder>/ so the user can
   upscale core area surfaces cleanly without hunting across 22 level folders.

Idempotent: safe to re-run without losing original_export_path metadata.
"""
from __future__ import annotations

import csv
import hashlib
import json
import shutil
import struct
from collections import Counter, defaultdict
from pathlib import Path

import numpy as np
from PIL import Image

import sys
REPO_ROOT = Path(__file__).resolve().parents[1]
TOOLS_DIR = REPO_ROOT / "tools"
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))
from texture_pack_paths import JAK1_CHARS_DIR, JAK1_OUTFIT_TOOL_DIR, JAK1_WORLD_DIR

AI_DIR = JAK1_WORLD_DIR
RAW_ASSETS_DIR = REPO_ROOT / "JakHybridUE" / "RawAssets"
JTT_DIR = JAK1_OUTFIT_TOOL_DIR
CNP_DIR = JAK1_CHARS_DIR

HERO_MANIFEST_PATH = RAW_ASSETS_DIR / "Textures" / "UpscaledHero" / "hero_10_manifest.json"
USER_MANIFEST_PATH = RAW_ASSETS_DIR / "Textures" / "UserUpscaled" / "user_batch_manifest.json"
CSV_PATH = AI_DIR / "texture_manifest.csv"
README_PATH = AI_DIR / "README.md"

PRIORITY_DIR = AI_DIR / "00_Priority_Cliffs_Walls_And_Ground"
ARCH_UPSCALED_DIR = AI_DIR / "_Already_Upscaled_Originals_Archive"
ARCH_CHARS_DIR = AI_DIR / "_Skipped_Characters_And_Mobs_Archive"
ARCH_DUPES_DIR = AI_DIR / "_Deduplicated_Repeats_Archive"

LEVEL_PREFIXES = (
    "vil1-", "vil2-", "vil3-", "vil-", "bch-", "tra-", "trn-", "jngb-", "jng-",
    "mis-", "fcn-", "sun-", "swp-", "rol-", "ogr-", "org-", "snow-", "snw-",
    "cav-", "cv-", "lava-", "citb-", "cit-", "fin-", "cmn-", "v2-", "lv1-",
    "gen-", "pbot-",
)

LEVEL_TO_HUB = {
    "00_Intro_Cutscene": "01_Area1_Sandover_Hub",
    "01_Geyser_Rock_Training": "01_Area1_Sandover_Hub",
    "02_Sandover_Village": "01_Area1_Sandover_Hub",
    "03_Sentinel_Beach": "01_Area1_Sandover_Hub",
    "04_Forbidden_Jungle": "01_Area1_Sandover_Hub",
    "05_Forbidden_Jungle_Temple": "01_Area1_Sandover_Hub",
    "06_Misty_Island": "01_Area1_Sandover_Hub",
    "07_Fire_Canyon": "01_Area1_Sandover_Hub",
    "08_Rock_Village": "02_Area2_Rock_Village_Hub",
    "09_Lost_Precursor_City": "02_Area2_Rock_Village_Hub",
    "10_Lost_Precursor_City_Chamber": "02_Area2_Rock_Village_Hub",
    "11_Boggy_Swamp": "02_Area2_Rock_Village_Hub",
    "12_Precursor_Basin": "02_Area2_Rock_Village_Hub",
    "13_Mountain_Pass": "02_Area2_Rock_Village_Hub",
    "14_Volcanic_Crater": "03_Area3_Volcanic_Crater_Hub",
    "15_Snowy_Mountain": "03_Area3_Volcanic_Crater_Hub",
    "16_Spider_Cave_Main": "03_Area3_Volcanic_Crater_Hub",
    "17_Spider_Cave_Dark": "03_Area3_Volcanic_Crater_Hub",
    "18_Spider_Cave_Robot": "03_Area3_Volcanic_Crater_Hub",
    "19_Lava_Tube": "03_Area3_Volcanic_Crater_Hub",
    "20_Gol_And_Maias_Citadel": "04_Area4_Citadel_And_Final_Boss",
    "21_Final_Boss_Silo": "04_Area4_Citadel_And_Final_Boss",
}

VIS_PRIORITY = {
    "Terrain_And_Architecture": 0,
    "Foliage_And_Small_Props": 1,
    "Characters_Enemies_And_Props": 2,
    "Props_And_Vehicles": 2,
    "Sky_Clouds_And_Overlays": 3,
    "Water_And_Liquids": 4,
}

# Explicit character/mob-only stems/prefixes not recovered directly from *_orig_source.glb
EXTRA_CHAR_EYE_MARKERS = (
    "eyelid", "eye-lid", "eyecentered", "eye-centered", "eyelense",
    "iris-16x16", "eyebrows", "jakwhite-lid", "eseye", "mentoreye",
)
EXTRA_CHAR_STEMS = {
    "beardandsideburns", "fingers", "hair", "skinhair", "staffrings",
    "fishc", "ambientfish", "ambientfish2", "flut-eye", "mayor-white-eye",
    "sculptor-eye", "fman-eye", "hudax-eyelid", "war-eyelid",
    "bottomlurker-shinguard-lod", "rammer-metal", "roboss-precmetal-plainsmall",
    "es-precursor-metal-01", "cit-temp-precursor-plain",
}
EXTRA_CHAR_PREFIXES = (
    "mentor", "bird-", "puff-", "puffmean-", "roboss-cit-", "bab-",
    "starfish-", "spideregg-", "yelsage-", "mineshort-", "minetall-",
    "mayor-", "fman-", "flut-", "es-", "rammer-", "assis-", "blady-",
    "bluesage-", "evilbro-", "explorer-", "gambler-", "geo-", "sculptor-",
)

# Priority surface classification rules
EXCLUDE_SURFACE_KW = (
    "black", "white", "envmap", "4x4", "8x8", "16x16", "glow", "flash",
    "bluelight", "light-blue", "lamp", "book", "apple", "fish", "vase",
    "pillow", "bed", "scroll", "chisel", "binoc", "bucket", "kettle",
    "cage", "barrel", "rope", "net", "cloth", "curtain", "tarp", "sail",
    "balloon", "egg", "tooth", "bone", "goggle", "wheel", "cannon",
    "valve", "grate", "shield", "sphere", "circuit", "glass", "nail",
    "bolt", "rivet", "plate", "brace", "ring", "trim", "hang", "fringe",
    "leaf", "leaves", "plant", "flower", "bush", "shrub", "fern", "vine",
    "palm", "kelp", "coral-leaf", "cattail", "weed", "lily", "lilly", "mushroom",
    "pine", "canopy", "branch", "splinter", "debris", "notes", "map",
    "schematic", "crate", "sack", "haybale", "chest", "tool", "pole",
    "handle", "conductor", "eyelid", "fur", "skin", "diaper", "pendant",
    "bab-", "screw", "hinge", "mine-", "coil", "rail", "crusher", "roll",
    "gondola", "metalband", "metal-pitted", "metal-edge", "metal-edging",
    "metal-plain", "plainmetal", "pipemetal", "metalshingle", "metalplating",
    "paddle", "endcap", "lens", "target", "brassbase", "sage-green",
    "firebarrel", "vent-fire", "darkcrystal", "roofweb", "web-",
    "logtrapwood-horn", "plank-splintered", "hose", "launch-light", "torch",
    "bumper", "swp-water", "metalstrip",
)

CLIFF_ROCK_KW = (
    "rockwall", "rockblockin", "spikerock", "largerock", "smallrocks",
    "statue-rock", "boulder", "breakaway-rock", "beachrock", "icewall",
    "cv-wall", "wall-02", "wall-bumps", "wallbumps", "wall-wave",
    "wall-to-ground", "wall-roof", "wall-tube", "geyser", "rock", "cliff",
)
GROUND_KW = (
    "ground", "grass", "beach-01", "sand", "path", "dirt", "soil", "mud",
    "quicksand", "crackedfloor", "cavefloor", "lava-ground", "lava-floor",
    "lava-flow", "thicklava", "coal", "moss", "turf", "scum", "tar",
    "hutfloor", "floor-0", "vil2-floor", "stonefloor", "snow-ice",
    "snow-clumps", "snow-treesnow", "snow-03",
)
WALL_ARCH_KW = (
    "wall", "stonehenge", "stone", "brick", "idol", "plaster", "roof",
    "under-roof", "plank", "hutwood", "hut-wood", "woodfloor", "anglewood",
    "wooddeck", "wood-plank", "wood-01", "wood-02", "wood-ice", "woodpanels",
    "ram-wood", "gate-wood", "gate-cap", "gate-metal", "metalroof", "fortwall",
    "forwall", "bridge", "pillar", "temple", "treebark", "logwood", "coping",
    "structure", "outpost", "watchtower-base", "prestatue", "cavelaunchdoor",
    "hut-planterbox", "huttoprim", "floor", "deck", "tree", "bark",
)


def strip_level_prefix(stem: str) -> str:
    s = stem.lower()
    changed = True
    while changed:
        changed = False
        for pr in LEVEL_PREFIXES:
            if s.startswith(pr):
                s = s[len(pr):]
                changed = True
                break
    return s


def read_glb_image_stems(glb_path: Path) -> set[str]:
    out: set[str] = set()
    try:
        with open(glb_path, "rb") as f:
            hdr = f.read(12)
            if len(hdr) < 12:
                return out
            magic, _, _ = struct.unpack("<III", hdr)
            if magic != 0x46546C67:
                return out
            jlen, jtype = struct.unpack("<II", f.read(8))
            if jtype != 0x4E4F534A:
                return out
            gltf = json.loads(f.read(jlen).decode("utf-8"))
        for im in gltf.get("images", []):
            nm = (im.get("name") or "").strip().lower()
            if nm:
                b = nm.split(".")[0]
                if b.endswith("-envmap-strength"):
                    b = b[: -len("-envmap-strength")]
                out.add(b)
        for m in gltf.get("materials", []):
            nm = (m.get("name") or "").strip().lower()
            if nm:
                out.add(nm.replace("-envmap", ""))
    except Exception:
        pass
    return out


def collect_character_mob_stems() -> set[str]:
    stems: set[str] = set()
    cnp_names: set[str] = set()
    if CNP_DIR.is_dir():
        for d in sorted(CNP_DIR.iterdir()):
            if not d.is_dir():
                continue
            cnp_names.add(d.name.lower())
            for g in d.glob("*_orig_source.glb"):
                stems |= read_glb_image_stems(g)
            ma = d / "ortho_views" / "material_audit.json"
            if ma.is_file():
                try:
                    data = json.loads(ma.read_text(encoding="utf-8"))
                    items = data if isinstance(data, list) else data.get("materials", [])
                    for item in items:
                        if isinstance(item, dict):
                            for k in ("name", "material", "tex_name", "image", "base_name"):
                                v = item.get(k)
                                if isinstance(v, str) and v:
                                    stems.add(v.split(".")[0].lower().replace("-envmap", ""))
                except Exception:
                    pass

    for sub in ("Characters", "NPCs", "MercActors"):
        sdir = RAW_ASSETS_DIR / sub
        if not sdir.is_dir():
            continue
        for g in sdir.rglob("*.glb"):
            gs = g.stem.lower()
            if (
                any(gs == cn or gs.startswith(cn + "-") or gs.startswith(cn + "_") for cn in cnp_names)
                or "eichar" in gs
                or "sidekick" in gs
                or "jak" in gs
                or "daxter" in gs
            ):
                stems |= read_glb_image_stems(g)

    jak_manifest = JTT_DIR / "01_Original_Jak_Textures" / "manifest.json"
    if jak_manifest.is_file():
        jm = json.loads(jak_manifest.read_text(encoding="utf-8"))
        for k in jm.get("textures", {}).keys():
            stems.add(k.lower())

    stems |= EXTRA_CHAR_STEMS
    return stems


def is_character_mob_stem(stem_low: str, cnp_stems: set[str], in_pris_dir: bool) -> bool:
    if not in_pris_dir:
        # In Terrain/Foliage folders only catch strictly character-only textures (bab-*, es-*, eyelids)
        return (
            stem_low.startswith("bab-")
            or stem_low in ("es-precursor-metal-01",)
            or any(mk in stem_low for mk in EXTRA_CHAR_EYE_MARKERS)
        )
    if stem_low in cnp_stems:
        return True
    if stem_low.startswith("scarecrow"):
        return False
    if any(mk in stem_low for mk in EXTRA_CHAR_EYE_MARKERS):
        return True
    if stem_low.endswith("-eye") or stem_low.endswith("-eyert"):
        return True
    if any(stem_low.startswith(pr) for pr in EXTRA_CHAR_PREFIXES):
        return True
    return False


def match_upscaled_rule(stem_low: str, hero_sets: list[dict], user_sets: list[dict]) -> str | None:
    for r in hero_sets:
        if any(s in stem_low for s in r["match_substrings"]) and not any(
            e in stem_low for e in r["exclude_substrings"]
        ):
            return str(r["key"])
    for r in user_sets:
        inc = r["match_substrings"]
        exc = r["exclude_substrings"]
        ok = (
            any(stem_low.startswith(s) for s in inc)
            if r.get("starts_with_only", False)
            else any(s in stem_low for s in inc)
        )
        if ok and not any(e in stem_low for e in exc):
            return str(r["stem"])
    return None


def image_signature(path: Path) -> tuple[str, str, tuple[int, int], str, np.ndarray]:
    raw_bytes = path.read_bytes()
    file_md5 = hashlib.md5(raw_bytes).hexdigest()
    with Image.open(path) as im:
        sz = im.size
        mode = im.mode
        rgb = im.convert("RGB")
        px_md5 = hashlib.md5(im.tobytes()).hexdigest() if mode == "RGBA" else hashlib.md5(rgb.tobytes()).hexdigest()
        small = np.asarray(rgb.resize((16, 16), Image.Resampling.BILINEAR), dtype=np.float32)
    return file_md5, px_md5, sz, mode, small


def classify_priority_surface(stem_low: str, color_mode: str, size: tuple[int, int], vis_cat: str) -> str | None:
    if vis_cat != "Terrain_And_Architecture":
        return None
    if color_mode != "RGB" or max(size) < 32:
        return None
    if "andwall" in stem_low and "glow" not in stem_low:
        return "03_Walls_Architecture_And_Floors"
    if "ropebridge-plank" in stem_low:
        return "03_Walls_Architecture_And_Floors"
    if any(ek in stem_low for ek in EXCLUDE_SURFACE_KW):
        return None
    if any(ck in stem_low for ck in CLIFF_ROCK_KW):
        return "01_Cliffs_And_Rocks"
    if stem_low == "snow" or any(gk in stem_low for gk in GROUND_KW):
        return "02_Ground_Grass_Sand_Paths"
    if any(wk in stem_low for wk in WALL_ARCH_KW):
        return "03_Walls_Architecture_And_Floors"
    return None


def move_file_rel(src_rel: str, dst_rel: str) -> str:
    src = AI_DIR / src_rel
    dst = AI_DIR / dst_rel
    if src == dst:
        return dst_rel
    if not src.exists():
        if dst.exists():
            return dst_rel
        raise FileNotFoundError(f"Missing expected source file: {src}")
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.move(str(src), str(dst))
    return dst_rel


def remove_empty_dirs(root: Path) -> None:
    if not root.exists():
        return
    for d in sorted([p for p in root.rglob("*") if p.is_dir()], key=lambda p: len(p.parts), reverse=True):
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


def main() -> None:
    hero_sets = json.loads(HERO_MANIFEST_PATH.read_text(encoding="utf-8"))["hero_sets"]
    user_sets = json.loads(USER_MANIFEST_PATH.read_text(encoding="utf-8"))["batch_sets"]
    cnp_stems = collect_character_mob_stems()

    with open(CSV_PATH, newline="", encoding="utf-8") as f:
        reader = csv.DictReader(f)
        rows = list(reader)
        fieldnames = list(reader.fieldnames or [])

    for extra_col in ("upscale_status", "original_export_path", "canonical_path", "canonical_stem"):
        if extra_col not in fieldnames:
            fieldnames.append(extra_col)

    archive_prefixes = (
        ARCH_UPSCALED_DIR.name + "/",
        ARCH_CHARS_DIR.name + "/",
        ARCH_DUPES_DIR.name + "/",
    )

    # Ensure original_export_path is populated cleanly
    for r in rows:
        if not r.get("original_export_path"):
            rel = r["relative_path"]
            for ap in archive_prefixes:
                if rel.startswith(ap):
                    rel = rel[len(ap):]
                    break
            r["original_export_path"] = rel
        r.setdefault("canonical_path", "")
        r.setdefault("canonical_stem", "")

    # Restore any files from _Deduplicated_Repeats_Archive, 00_Priority_Cliffs_Walls_And_Ground,
    # or mistakenly-archived non-pris files so re-runs are completely idempotent and exact
    for r in rows:
        rel = r["relative_path"]
        orig_rel = r["original_export_path"]
        if (
            rel.startswith(ARCH_DUPES_DIR.name + "/")
            or rel.startswith(PRIORITY_DIR.name + "/")
            or (
                rel.startswith(ARCH_CHARS_DIR.name + "/")
                and orig_rel.startswith("04_Levels/")
                and not orig_rel.split("/")[2] == "Characters_Enemies_And_Props"
            )
        ):
            r["relative_path"] = move_file_rel(rel, orig_rel)
            r["upscale_status"] = "todo"
            r["canonical_path"] = ""
            r["canonical_stem"] = ""

    # Precompute signatures of already-archived upscaled originals (excluding 10_beach_path for beach sand protection)
    upscaled_sigs: list[tuple[str, str, tuple[int, int], str, np.ndarray, str]] = []
    seen_up_px: set[str] = set()
    for r in rows:
        st = r.get("upscale_status", "")
        if not st.startswith("already_upscaled_and_wired:"):
            continue
        p = AI_DIR / r["relative_path"]
        if not p.is_file():
            continue
        key = st.split(":", 1)[1]
        _, px_md5, sz, mode, small = image_signature(p)
        if px_md5 not in seen_up_px:
            seen_up_px.add(px_md5)
            upscaled_sigs.append((px_md5, strip_level_prefix(p.stem), sz, mode, small, key))

    counts: Counter[str] = Counter()

    # ------------------------------------------------------------------
    # PHASE A & B: Upscaled originals + Character/Mob skipping
    # ------------------------------------------------------------------
    for r in rows:
        rel = r["relative_path"]
        orig_rel = r["original_export_path"]

        # Already in one of our archive folders? Keep its status
        if rel.startswith(ARCH_UPSCALED_DIR.name + "/"):
            counts["already_upscaled_kept"] += 1
            continue

        # Phase B1: Entire 01_Characters/ directory -> _Skipped_Characters_And_Mobs_Archive/
        if orig_rel.startswith("01_Characters/"):
            dst_rel = f"{ARCH_CHARS_DIR.name}/{orig_rel}"
            r["relative_path"] = move_file_rel(rel, dst_rel)
            r["upscale_status"] = "skipped_character_already_done"
            r["canonical_path"] = ""
            r["canonical_stem"] = ""
            counts["skipped_01_characters"] += 1
            continue

        if not orig_rel.startswith("04_Levels/"):
            continue

        src_file = AI_DIR / rel
        if not src_file.is_file():
            continue

        stem_low = src_file.stem.lower()
        orig_parts = orig_rel.split("/")
        vis_cat = orig_parts[2] if len(orig_parts) >= 3 else ""
        in_pris = vis_cat == "Characters_Enemies_And_Props"

        # Check Phase B2 FIRST for character/mob-only textures so roboss/es/rammer go to chars archive
        if is_character_mob_stem(stem_low, cnp_stems, in_pris):
            dst_rel = f"{ARCH_CHARS_DIR.name}/{orig_rel}"
            r["relative_path"] = move_file_rel(rel, dst_rel)
            r["upscale_status"] = "skipped_character_or_mob_already_done"
            r["canonical_path"] = ""
            r["canonical_stem"] = ""
            counts["skipped_level_char_mob"] += 1
            continue

        # Check Phase A: Updated Hero-10 / User-Batch-1 rules + exact/near-identical archive matches
        matched_key = match_upscaled_rule(stem_low, hero_sets, user_sets)
        if matched_key is None and "beach-01" not in stem_low:
            _, px_md5, sz, mode, small = image_signature(src_file)
            base_st = strip_level_prefix(stem_low)
            for up_px, up_base, up_sz, up_mode, up_small, up_key in upscaled_sigs:
                if up_key == "10_beach_path":
                    continue
                if px_md5 == up_px and mode == up_mode:
                    matched_key = up_key
                    break
                if (
                    max(sz) > 8
                    and sz == up_sz
                    and mode == up_mode
                    and base_st == up_base
                    and float(np.mean(np.abs(small - up_small))) <= 2.0
                ):
                    matched_key = up_key
                    break

        if matched_key is not None:
            dst_rel = f"{ARCH_UPSCALED_DIR.name}/{orig_rel}"
            r["relative_path"] = move_file_rel(rel, dst_rel)
            r["upscale_status"] = f"already_upscaled_and_wired:{matched_key}"
            r["canonical_path"] = ""
            r["canonical_stem"] = ""
            counts["archived_upscaled"] += 1
            continue

    # Rename any remaining active 04_Levels/*/Characters_Enemies_And_Props -> Props_And_Vehicles
    levels_root = AI_DIR / "04_Levels"
    for r in rows:
        rel = r["relative_path"]
        parts = rel.split("/")
        if len(parts) == 4 and parts[0] == "04_Levels" and parts[2] == "Characters_Enemies_And_Props":
            new_rel = f"04_Levels/{parts[1]}/Props_And_Vehicles/{parts[3]}"
            r["relative_path"] = move_file_rel(rel, new_rel)

    # ------------------------------------------------------------------
    # PHASE C: Deduplicate ALL remaining repeats across 04_Levels (+ vs 02_Global_Shared)
    # ------------------------------------------------------------------
    global_by_fmd5: dict[str, tuple[str, str]] = {}
    global_by_px: dict[tuple[str, str], tuple[str, str]] = {}
    for r in rows:
        rel = r["relative_path"]
        if rel.startswith("02_Global_Shared/"):
            p = AI_DIR / rel
            if p.is_file():
                fmd5, px_md5, _, mode, _ = image_signature(p)
                global_by_fmd5.setdefault(fmd5, (rel, p.stem))
                global_by_px.setdefault((px_md5, mode), (rel, p.stem))

    def sort_key_for_dedupe(row: dict[str, str]) -> tuple[str, int, str]:
        orig_parts = row["original_export_path"].split("/")
        lvl = orig_parts[1] if len(orig_parts) > 1 else "99"
        cat = orig_parts[2] if len(orig_parts) > 2 else ""
        return (lvl, VIS_PRIORITY.get(cat, 9), orig_parts[-1])

    active_level_rows = [
        r for r in rows
        if r["relative_path"].startswith("04_Levels/")
        or r["relative_path"].startswith(PRIORITY_DIR.name + "/")
    ]
    active_level_rows.sort(key=sort_key_for_dedupe)

    kept_by_fmd5: dict[str, tuple[str, str]] = dict(global_by_fmd5)
    kept_by_px: dict[tuple[str, str], tuple[str, str]] = dict(global_by_px)
    kept_by_base: dict[tuple[str, tuple[int, int], str], list[tuple[np.ndarray, str, str]]] = defaultdict(list)

    for r in active_level_rows:
        rel = r["relative_path"]
        orig_rel = r["original_export_path"]
        p = AI_DIR / rel
        if not p.is_file():
            continue
        fmd5, px_md5, sz, mode, small = image_signature(p)

        canon: tuple[str, str] | None = None
        if fmd5 in kept_by_fmd5:
            canon = kept_by_fmd5[fmd5]
        elif (px_md5, mode) in kept_by_px:
            canon = kept_by_px[(px_md5, mode)]
        elif max(sz) > 8:
            base_key = (strip_level_prefix(p.stem), sz, mode)
            for k_small, k_rel, k_stem in kept_by_base.get(base_key, []):
                if float(np.mean(np.abs(small - k_small))) <= 2.0:
                    canon = (k_rel, k_stem)
                    break

        if canon is not None:
            dst_rel = f"{ARCH_DUPES_DIR.name}/{orig_rel}"
            r["relative_path"] = move_file_rel(rel, dst_rel)
            r["upscale_status"] = "deduplicated_repeat"
            r["canonical_path"] = canon[0]
            r["canonical_stem"] = canon[1]
            counts["deduped_repeats"] += 1
        else:
            r["upscale_status"] = "todo"
            r["canonical_path"] = rel
            r["canonical_stem"] = p.stem
            kept_by_fmd5[fmd5] = (rel, p.stem)
            kept_by_px[(px_md5, mode)] = (rel, p.stem)
            if max(sz) > 8:
                kept_by_base[(strip_level_prefix(p.stem), sz, mode)].append((small, rel, p.stem))
            counts["kept_unique_level"] += 1

    # ------------------------------------------------------------------
    # PHASE D: Isolate Priority Cliffs, Walls & Ground into 00_Priority_Cliffs_Walls_And_Ground/
    # ------------------------------------------------------------------
    moved_map: dict[str, str] = {}
    used_priority_paths: set[str] = set()

    # Preserve existing files if already in PRIORITY_DIR on idempotent re-run
    for r in rows:
        rel = r["relative_path"]
        if rel.startswith(PRIORITY_DIR.name + "/"):
            used_priority_paths.add(rel)

    for r in rows:
        rel = r["relative_path"]
        if not rel.startswith("04_Levels/"):
            continue
        p = AI_DIR / rel
        if not p.is_file():
            continue
        orig_parts = r["original_export_path"].split("/")
        lvl = orig_parts[1] if len(orig_parts) > 1 else ""
        vis_cat = orig_parts[2] if len(orig_parts) > 2 else ""
        hub = LEVEL_TO_HUB.get(lvl)
        if not hub:
            continue
        with Image.open(p) as im:
            sz = im.size
            mode = im.mode
        surf_cat = classify_priority_surface(p.stem.lower(), mode, sz, vis_cat)
        if surf_cat is None:
            continue

        dst_rel = f"{PRIORITY_DIR.name}/{hub}/{surf_cat}/{p.name}"
        if dst_rel in used_priority_paths and dst_rel != rel:
            lvl_prefix = lvl.split("_", 1)[0]
            dst_rel = f"{PRIORITY_DIR.name}/{hub}/{surf_cat}/{lvl_prefix}_{p.name}"
        used_priority_paths.add(dst_rel)

        new_rel = move_file_rel(rel, dst_rel)
        moved_map[rel] = new_rel
        r["relative_path"] = new_rel
        r["canonical_path"] = new_rel
        counts[f"priority_{hub}"] += 1

    # Update canonical_path on deduplicated rows if their canonical file moved into 00_Priority_Cliffs_Walls_And_Ground
    for r in rows:
        cp = r.get("canonical_path", "")
        if cp in moved_map:
            r["canonical_path"] = moved_map[cp]

    # Clean up empty dirs
    remove_empty_dirs(AI_DIR / "01_Characters")
    remove_empty_dirs(AI_DIR / "04_Levels")

    # Sort & write texture_manifest.csv
    rows.sort(key=lambda r: (r["original_export_path"], r["relative_path"]))
    with open(CSV_PATH, "w", newline="", encoding="utf-8") as f:
        writer = csv.DictWriter(f, fieldnames=fieldnames)
        writer.writeheader()
        writer.writerows(rows)

    write_priority_readme(rows)
    write_root_readme(rows)

    print("=== Reorganization Summary ===")
    for k, v in sorted(counts.items()):
        print(f"  {k}: {v}")


def write_priority_readme(rows: list[dict[str, str]]) -> None:
    PRIORITY_DIR.mkdir(parents=True, exist_ok=True)
    hub_counts: dict[str, Counter[str]] = defaultdict(Counter)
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
        "## Area 1 Surfaces Already Upscaled (Do Not Redo)",
        "",
        "- **Hero 10 (`../_Already_Upscaled_Hero_10/`):**",
        "  - `01_hut_wood_floor` (Sandover hut floors & Rock Village anglewood)",
        "  - `02_hut_plank_wood` (Sandover/Beach/Training wood planks & benches)",
        "  - `03_hut_wall_plaster` (Sandover/Beach hut plaster walls)",
        "  - `04_hut_roof_tile` (Sandover/Beach terracotta roof tiles)",
        "  - `05_hut_straw_roof` (Sandover/Beach thatched straw roofs)",
        "  - `06_samos_rug` (Samos's hut woven rug)",
        "  - `09_beach_rock` (Sandover/Sentinel Beach/Training/Fire Canyon sandstone cliffs)",
        "  - `10_beach_path` (Sandover/Beach/Jungle sandy dirt paths — *note: golden beach sand `bch-beach-01` is kept separate in `01_Area1_Sandover_Hub/02_Ground_Grass_Sand_Paths/`*)",
        "  - `11_beach_idol_brick` (Sentinel Beach carved idol bricks & outpost walls)",
        "  - `12_village_leafy_ground` (Sandover/Beach/Jungle/Rock Village/Basin/Mountain Pass grassy meadow turf)",
        "- **User Batch 1 (`../_Already_Upscaled_User_Batch1/`):**",
        "  - Precursor metals, edging & scripts (`precursor-metal-plain-01`, `precursor-metal-plain-01dk`, `precursor-metal-edge-01`, `vil1-precursor-metal-edging-01`, `precursor-tube-script-01`, `gen-precursor-tube-script`, `gen-metal-plain`, `gen-metal-dark`, `gen-metal-dark-light`, `cmn-precursor-stonehengetop`, `gen-bluelight`, `bluelight`) + palm trees (`vil1-palm-leaf-colorful`, `vil1-palmtree-beard`, `vil1-palmtree-trunk-01`, `vil1-sages-palmbase`).",
        "",
        "## Priority Folder Breakdown",
        "",
        "| Area / Hub | Cliffs & Rocks | Ground / Grass / Sand | Walls / Arch / Floors | Total |",
        "| --- | ---: | ---: | ---: | ---: |",
    ]
    for hub in sorted(hub_counts.keys()):
        c = hub_counts[hub]
        cr = c["01_Cliffs_And_Rocks"]
        gr = c["02_Ground_Grass_Sand_Paths"]
        wl = c["03_Walls_Architecture_And_Floors"]
        lines.append(f"| `{hub}/` | {cr} | {gr} | {wl} | {cr + gr + wl} |")
    lines.append("")
    (PRIORITY_DIR / "README_PRIORITY_SURFACES.md").write_text("\n".join(lines), encoding="utf-8")


def write_root_readme(rows: list[dict[str, str]]) -> None:
    folder_counts: Counter[str] = Counter()
    status_counts: Counter[str] = Counter()
    for r in rows:
        top = r["relative_path"].split("/")[0]
        folder_counts[top] += 1
        st = r.get("upscale_status", "todo")
        if st.startswith("already_upscaled_and_wired:"):
            status_counts["already_upscaled"] += 1
        else:
            status_counts[st] += 1

    envmap_masks = sum(1 for r in rows if r.get("envmap_mask_path"))
    lines = [
        "# Jak & Daxter: The Precursor Legacy — Textures for AI Upscaling & Reimagining",
        "",
        "This workspace has been **deduplicated and filtered** so you never double up on already-upscaled surfaces, updated characters/mobs, or cross-level texture repeats.",
        "",
        f"- **Remaining TODO textures to upscale:** **{status_counts['todo']:,}** unique files (down from 4,080!)",
        f"  - `00_Priority_Cliffs_Walls_And_Ground/`: **{folder_counts['00_Priority_Cliffs_Walls_And_Ground']:,}** main world cliff, rock, wall, ground, grass, sand, and path textures grouped by Hub/Area.",
        f"  - `04_Levels/`: **{folder_counts['04_Levels']:,}** remaining unique level props, vehicles, foliage cutouts, sky overlays, and liquids.",
        f"  - `02_Global_Shared/`: **{folder_counts['02_Global_Shared']:,}** shared collectables, VFX particles, ocean, and reflection maps.",
        f"  - `03_UI_HUD_And_Screens/`: **{folder_counts['03_UI_HUD_And_Screens']:,}** UI, HUD, fonts, title & demo screens.",
        f"  - `05_UE5_Custom_And_Procedural/`: **{folder_counts['05_UE5_Custom_And_Procedural']:,}** custom UE5 PBR/procedural maps.",
        f"- **Archived (Do Not Upscale):**",
        f"  - `_Already_Upscaled_Originals_Archive/`: **{folder_counts['_Already_Upscaled_Originals_Archive']:,}** PS2 originals already replaced by `_Already_Upscaled_Hero_10/` & `_Already_Upscaled_User_Batch1/`.",
        f"  - `_Skipped_Characters_And_Mobs_Archive/`: **{folder_counts['_Skipped_Characters_And_Mobs_Archive']:,}** character & mob textures already updated via `JakTextureTool/` & `CharacterHybrid`.",
        f"  - `_Deduplicated_Repeats_Archive/`: **{folder_counts['_Deduplicated_Repeats_Archive']:,}** exact and palette-reindexed cross-level duplicates (mapped back to their canonical file via `canonical_path` in `texture_manifest.csv`).",
        f"  - `06_PS2_Envmap_Shininess_Masks/`: **{envmap_masks:,}** grayscale PS2 shininess masks.",
        "",
        "## Where to Start",
        "",
        "1. Open `00_Priority_Cliffs_Walls_And_Ground/01_Area1_Sandover_Hub/` (see `README_PRIORITY_SURFACES.md` inside for what Hero 10 + User Batch 1 already cover).",
        "2. Save upscaled outputs with the exact same filename inside `_Upscaled_Output/` — `texture_manifest.csv` tracks every `original_export_path` and `canonical_path` so automation can wire every matching level & duplicate automatically.",
        "",
    ]
    README_PATH.write_text("\n".join(lines), encoding="utf-8")


if __name__ == "__main__":
    main()
