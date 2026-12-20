"""Audit and wire 3D PBR world surfaces (_BC, _N, _ORM) onto /Game/Jak2 & /Game/Jak3 MIs in UE 5.9.

1. Audits all Material Instances under `/Game/Jak2/{Authentic,MercActors}` and
   `/Game/Jak3/{Authentic,MercActors}` so opaque world MIs inherit from `/Game/Sandover/M_JakWorldOpaque`
   (which provides `BaseColorTex`, `UVNormalTex`, `UVORMTex`, `POMHeightRatio`, `UVNormalStrength`,
   `UVAOStrength`, `UVRoughStrength`). Any straggler opaque MIs not inheriting `M_JakWorldOpaque`
   are reparented while preserving their original `BaseColorTex` (unless `JAK_AUDIT_ONLY=1`).
2. Wires staged Jak II & Jak 3 surface sets (`JakHybridUE/RawAssets/Textures/TrilogySurfaces_Jak{2,3}/`),
   imported with `TC_DEFAULT`/`TC_NORMALMAP`/`TC_MASKS`, `TA_WRAP`, `never_stream=True`.
3. Cross-game bonus: Automatically links any shared textures in `Textures_For_AI_Upscale_Jak{2,3}/texture_manifest.csv`
   whose `canonical_source` points to an already-upscaled Jak 1 Hero/User/Area1 PBR set!

Env controls:
  JAK_SURFACE_GAMES=jak2,jak3   (default: jak2,jak3)
  JAK_AUDIT_ONLY=1              (report counts only without saving/wiring assets)
"""
from __future__ import annotations

import csv
import json
import os
import re
from collections import Counter
from pathlib import Path
import unreal

import sys
ROOT_DIR = Path(__file__).resolve().parents[1]
TOOLS_DIR = ROOT_DIR / "tools"
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))
from texture_pack_paths import JAK2_WORLD_DIR, JAK3_WORLD_DIR, JAKX_WORLD_DIR
RAW_TEXTURES = ROOT_DIR / "JakHybridUE" / "RawAssets" / "Textures"
OPAQUE_MAT_PATH = "/Game/Sandover/M_JakWorldOpaque"
MASKED_MAT_PATH = "/Game/Sandover/M_JakWorldMasked"
SKIP_PARENT_PREFIXES = ("M_JakCharacter_HybridPBR", "M_Daxter_", "M_JakEye")

GAME_CONFIG = {
    "jak2": {
        "ai_dir": JAK2_WORLD_DIR,
        "staged_dir": RAW_TEXTURES / "TrilogySurfaces_Jak2",
        "manifest": "trilogy_surfaces_jak2_manifest.json",
        "ue_tex_dest": "/Game/Jak2/Textures/UpscaledSurfaces",
        "char_hybrid_dir": RAW_TEXTURES / "CharacterHybrid_Jak2",
        "target_dirs": ("/Game/Jak2/Authentic", "/Game/Jak2/MercActors"),
    },
    "jak3": {
        "ai_dir": JAK3_WORLD_DIR,
        "staged_dir": RAW_TEXTURES / "TrilogySurfaces_Jak3",
        "manifest": "trilogy_surfaces_jak3_manifest.json",
        "ue_tex_dest": "/Game/Jak3/Textures/UpscaledSurfaces",
        "char_hybrid_dir": RAW_TEXTURES / "CharacterHybrid_Jak3",
        "target_dirs": ("/Game/Jak3/Authentic", "/Game/Jak3/MercActors"),
    },
    "jakx": {
        "ai_dir": JAKX_WORLD_DIR,
        "staged_dir": RAW_TEXTURES / "TrilogySurfaces_JakX",
        "manifest": "trilogy_surfaces_jakx_manifest.json",
        "ue_tex_dest": "/Game/JakX/Textures/UpscaledSurfaces",
        "char_hybrid_dir": RAW_TEXTURES / "CharacterHybrid_JakX",
        "target_dirs": ("/Game/JakX/Authentic", "/Game/JakX/MercActors"),
    },
}

asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
eal = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary


def _log(msg: str) -> None:
    print(msg, flush=True)
    try:
        unreal.log(msg)
    except Exception:
        pass


def _normalize_mi_stem(mi_name: str) -> str:
    s = mi_name.lower()
    if s.startswith("dirt_"):
        s = s[5:]
    s = re.sub(r"_\d+$", "", s)
    s = s.replace("-envmap", "")
    return s


def _find_base_color_param(mi: unreal.MaterialInstanceConstant) -> str | None:
    for cand in ("BaseColorTex", "BaseColorTexture", "BaseColor", "Diffuse", "Albedo"):
        try:
            if mel.get_material_instance_texture_parameter_value(mi, cand) is not None:
                return cand
        except Exception:
            pass
    try:
        param_names = {
            str(p.get_editor_property("parameter_info").get_editor_property("name"))
            for p in mi.get_editor_property("texture_parameter_values")
        }
    except Exception:
        param_names = set()
    for cand in ("BaseColorTex", "BaseColorTexture", "BaseColor", "Diffuse", "Albedo"):
        if cand in param_names:
            return cand
    return "BaseColorTex"


def _configure_tex(tex: unreal.Texture2D, kind: str) -> None:
    changed = False
    if kind == "N":
        if tex.get_editor_property("compression_settings") != unreal.TextureCompressionSettings.TC_NORMALMAP:
            tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_NORMALMAP)
            changed = True
        if tex.get_editor_property("srgb"):
            tex.set_editor_property("srgb", False)
            changed = True
    elif kind == "ORM":
        if tex.get_editor_property("compression_settings") != unreal.TextureCompressionSettings.TC_MASKS:
            tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_MASKS)
            changed = True
        if tex.get_editor_property("srgb"):
            tex.set_editor_property("srgb", False)
            changed = True
    else:
        if tex.get_editor_property("compression_settings") != unreal.TextureCompressionSettings.TC_DEFAULT:
            tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_DEFAULT)
            changed = True
        if not bool(tex.get_editor_property("srgb")):
            tex.set_editor_property("srgb", True)
            changed = True
    if hasattr(unreal, "TextureAddress"):
        if tex.get_editor_property("address_x") != unreal.TextureAddress.TA_WRAP:
            tex.set_editor_property("address_x", unreal.TextureAddress.TA_WRAP)
            changed = True
        if tex.get_editor_property("address_y") != unreal.TextureAddress.TA_WRAP:
            tex.set_editor_property("address_y", unreal.TextureAddress.TA_WRAP)
            changed = True
    if not bool(tex.get_editor_property("never_stream")):
        tex.set_editor_property("never_stream", True)
        changed = True
    if changed:
        eal.save_loaded_asset(tex)


def _build_jak1_existing_pbr_lookup() -> dict[str, dict[str, object]]:
    """Map Jak 1 stems (without modifying any Chat 135e001c assets) -> already-imported UE textures + PBR params."""
    out: dict[str, dict[str, object]] = {}
    sources = [
        (RAW_TEXTURES / "UpscaledHero" / "hero_10_manifest.json", "sets", "/Game/Sandover/Textures/UpscaledHero"),
        (RAW_TEXTURES / "UserUpscaled" / "user_batch_manifest.json", "sets", "/Game/Sandover/Textures/UserUpscaled"),
        (RAW_TEXTURES / "Area1Surfaces" / "area1_surfaces_manifest.json", "surface_sets", "/Game/Sandover/Textures/Area1Surfaces"),
    ]
    for mpath, list_key, ue_dir in sources:
        if not mpath.is_file():
            continue
        data = json.loads(mpath.read_text(encoding="utf-8"))
        entries = data.get(list_key) or data.get("hero_sets") or []
        for e in entries:
            prefix = e.get("ue_prefix")
            if not prefix:
                continue
            bc = eal.load_asset(f"{ue_dir}/{prefix}_BC")
            if not isinstance(bc, unreal.Texture2D):
                continue
            n = eal.load_asset(f"{ue_dir}/{prefix}_N")
            orm = eal.load_asset(f"{ue_dir}/{prefix}_ORM")
            rec = {
                "BC": bc,
                "N": n if isinstance(n, unreal.Texture2D) else None,
                "ORM": orm if isinstance(orm, unreal.Texture2D) else None,
                "pom_height_ratio": float(e.get("pom_height_ratio", 0.028)),
                "uv_normal_strength": float(e.get("uv_normal_strength", 0.90)),
                "uv_ao_strength": float(e.get("uv_ao_strength", 0.65)),
                "uv_rough_strength": float(e.get("uv_rough_strength", 0.88)),
                "base_roughness": float(e.get("base_roughness", 0.78)),
            }
            for ms in e.get("match_stems") or [e.get("stem", "")]:
                if ms:
                    out[ms.lower()] = rec
    return out


def _build_cross_game_links(ai_dir: Path, jak1_lookup: dict[str, dict[str, object]]) -> dict[str, dict[str, object]]:
    """For textures in Jak2/Jak3 CSV linked to Jak 1 canonical originals, resolve any Jak 1 upscaled PBR sets."""
    out: dict[str, dict[str, object]] = {}
    csv_path = ai_dir / "texture_manifest.csv"
    if not csv_path.is_file() or not jak1_lookup:
        return out
    with open(csv_path, "r", encoding="utf-8") as f:
        for row in csv.DictReader(f):
            csrc = row.get("canonical_source", "")
            stem = row.get("stem", "").lower()
            if csrc.startswith("jak1:") and stem:
                j1_stem = Path(csrc.split(":", 1)[1]).stem.lower()
                rec = jak1_lookup.get(j1_stem) or jak1_lookup.get(stem)
                if rec is not None:
                    out[stem] = rec
    return out


def _import_staged_game_textures(game: str) -> tuple[dict[str, dict[str, object]], dict[str, dict[str, object]]]:
    cfg = GAME_CONFIG[game]
    mpath = cfg["staged_dir"] / cfg["manifest"]
    if not mpath.is_file():
        return {}, {}
    data = json.loads(mpath.read_text(encoding="utf-8"))
    sets = data.get("surface_sets", [])
    if not sets:
        return {}, {}

    ue_dir = cfg["ue_tex_dest"]
    if not eal.does_directory_exist(ue_dir):
        eal.make_directory(ue_dir)

    tasks = []
    imported_keys = []
    for e in sets:
        prefix = e["ue_prefix"]
        for ch in ("BC", "N", "ORM"):
            fname = e["files"].get(ch)
            if not fname:
                continue
            src = cfg["staged_dir"] / fname
            if not src.is_file():
                continue
            t = unreal.AssetImportTask()
            t.filename = str(src)
            t.destination_path = ue_dir
            t.destination_name = f"{prefix}_{ch}"
            t.automated = True
            t.replace_existing = True
            t.replace_existing_settings = True
            t.save = False
            tasks.append(t)
            imported_keys.append((prefix, ch))

    if tasks:
        asset_tools.import_asset_tasks(tasks)

    by_prefix: dict[str, dict[str, object]] = {}
    for prefix, ch in imported_keys:
        tex = eal.load_asset(f"{ue_dir}/{prefix}_{ch}")
        if isinstance(tex, unreal.Texture2D):
            _configure_tex(tex, ch)
            by_prefix.setdefault(prefix, {})[ch] = tex

    by_stem: dict[str, dict[str, object]] = {}
    for e in sets:
        tmap = by_prefix.get(e["ue_prefix"], {})
        if "BC" not in tmap:
            continue
        rec = {
            **tmap,
            "pom_height_ratio": float(e.get("pom_height_ratio", 0.028)),
            "uv_normal_strength": float(e.get("uv_normal_strength", 0.90)),
            "uv_ao_strength": float(e.get("uv_ao_strength", 0.65)),
            "uv_rough_strength": float(e.get("uv_rough_strength", 0.88)),
            "base_roughness": float(e.get("base_roughness", 0.78)),
        }
        for ms in e.get("match_stems", []):
            by_stem[ms.lower()] = rec
    return by_prefix, by_stem


def main() -> None:
    games_raw = os.environ.get("JAK_SURFACE_GAMES", "jak2,jak3")
    games = [g.strip().lower() for g in games_raw.split(",") if g.strip().lower() in GAME_CONFIG]
    audit_only = os.environ.get("JAK_AUDIT_ONLY", "0") == "1"

    opaque_mat = eal.load_asset(OPAQUE_MAT_PATH)
    masked_mat = eal.load_asset(MASKED_MAT_PATH)
    if not isinstance(opaque_mat, unreal.Material):
        raise RuntimeError(f"Missing master material {OPAQUE_MAT_PATH}")

    opaque_scalar_names = {str(n) for n in mel.get_scalar_parameter_names(opaque_mat)}
    opaque_tex_names = {str(n) for n in mel.get_texture_parameter_names(opaque_mat)}
    _log(f"[TrilogySurfaces] M_JakWorldOpaque tex_params={sorted(opaque_tex_names)} scalar_params={sorted(opaque_scalar_names)}")

    jak1_lookup = _build_jak1_existing_pbr_lookup()
    _log(f"[TrilogySurfaces] Indexed {len(jak1_lookup)} Jak 1 upscaled stems for cross-game sharing (audit_only={audit_only})")

    for game in games:
        cfg = GAME_CONFIG[game]
        char_actors = {d.name.lower() for d in cfg["char_hybrid_dir"].iterdir() if d.is_dir()} if cfg["char_hybrid_dir"].is_dir() else set()
        stem_map = _build_cross_game_links(cfg["ai_dir"], jak1_lookup)
        if not audit_only:
            _, staged_map = _import_staged_game_textures(game)
            stem_map.update(staged_map)

        stats: Counter[str] = Counter()
        for rdir in cfg["target_dirs"]:
            if not eal.does_directory_exist(rdir):
                _log(f"[TrilogySurfaces:{game}] Missing dir {rdir}")
                continue
            for ap in list(eal.list_assets(rdir, recursive=True, include_folder=False) or []):
                pkg = ap.split(".")[0]
                parts = pkg.split("/")
                if len(parts) > 4 and parts[3].lower() == "mercactors" and parts[4].lower() in char_actors:
                    stats["skipped_hybrid_char"] += 1
                    continue
                obj = eal.load_asset(pkg)
                if not isinstance(obj, unreal.MaterialInstanceConstant):
                    continue
                stats["total_mi"] += 1
                parent = obj.get_editor_property("parent")
                if parent == masked_mat:
                    stats["masked_mi"] += 1
                    continue
                if parent is not None and parent.get_name().startswith(SKIP_PARENT_PREFIXES):
                    stats["skipped_hybrid_char"] += 1
                    continue
                if parent == opaque_mat:
                    stats["opaque_ready_mi"] += 1
                else:
                    stats["other_parent_mi"] += 1

                if audit_only:
                    continue

                dirty = False
                if parent != opaque_mat:
                    obj.set_editor_property("parent", opaque_mat)
                    dirty = True

                norm_stem = _normalize_mi_stem(obj.get_name())
                rec = stem_map.get(norm_stem)
                if rec is not None:
                    bc_param = _find_base_color_param(obj) or "BaseColorTex"
                    mel.set_material_instance_texture_parameter_value(obj, bc_param, rec["BC"])
                    if "UVNormalTex" in opaque_tex_names and rec.get("N") is not None:
                        mel.set_material_instance_texture_parameter_value(obj, "UVNormalTex", rec["N"])
                    if "UVORMTex" in opaque_tex_names and rec.get("ORM") is not None:
                        mel.set_material_instance_texture_parameter_value(obj, "UVORMTex", rec["ORM"])
                    for sp_name, val in (
                        ("POMHeightRatio", rec["pom_height_ratio"]),
                        ("UVNormalStrength", rec["uv_normal_strength"]),
                        ("UVAOStrength", rec["uv_ao_strength"]),
                        ("UVRoughStrength", rec["uv_rough_strength"]),
                        ("Roughness", rec["base_roughness"]),
                        ("DetailNormalStrength", 0.0),
                        ("DetailAOStrength", 0.0),
                        ("DetailRoughStrength", 0.0),
                    ):
                        if sp_name in opaque_scalar_names:
                            mel.set_material_instance_scalar_parameter_value(obj, sp_name, float(val))
                    stats["wired_pbr_mi"] += 1
                    dirty = True

                if dirty:
                    mel.update_material_instance(obj)
                    eal.save_loaded_asset(obj)

        _log(
            f"[TrilogySurfaces:{game}] SUMMARY total_mi={stats['total_mi']} "
            f"opaque_ready={stats['opaque_ready_mi']} masked={stats['masked_mi']} "
            f"other_parent={stats['other_parent_mi']} wired_pbr={stats['wired_pbr_mi']}"
        )

    if not audit_only:
        unreal.EditorLoadingAndSavingUtils.save_dirty_packages(False, True)


if __name__ == "__main__":
    import traceback
    try:
        main()
    except Exception:
        _log("FATAL EXCEPTION:\n" + traceback.format_exc())
        if os.environ.get("JAK_QUIT_EDITOR", "1") != "0":
            unreal.SystemLibrary.quit_editor()
        raise
    if os.environ.get("JAK_QUIT_EDITOR", "1") != "0":
        unreal.SystemLibrary.quit_editor()
