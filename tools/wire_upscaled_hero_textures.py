"""Import the 10 staged hero PBR sets into UE5 and wire them onto active Material Instances.

Usage via UnrealEditor-Cmd.exe:
  UnrealEditor-Cmd.exe JakHybridUE.uproject -run=pythonscript "-script=.../wire_upscaled_hero_textures.py" -unattended -nop4 -nosplash -NullRHI
"""
from __future__ import annotations

import json
from collections import Counter
from pathlib import Path
import unreal

ROOT_DIR = Path(__file__).resolve().parents[1]
MANIFEST_PATH = (
    ROOT_DIR
    / "JakHybridUE"
    / "RawAssets"
    / "Textures"
    / "UpscaledHero"
    / "hero_10_manifest.json"
)
UE_TEX_DEST = "/Game/Sandover/Textures/UpscaledHero"
CHAR_HYBRID_DIR = ROOT_DIR / "JakHybridUE" / "RawAssets" / "Textures" / "CharacterHybrid"
TARGET_ROOT_DIRS = (
    "/Game/Authentic",
    "/Game/Jak2/Authentic/village1",
    "/Game/MercActors",
    "/Game/Props",
    "/Game/FoliageKit",
    "/Game/Collectables",
)
SKIP_PARENT_PREFIXES = ("M_JakCharacter_HybridPBR", "M_Daxter_", "M_JakEye")

asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
eal = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary


def _log(msg: str) -> None:
    print(msg, flush=True)
    try:
        unreal.log(msg)
    except Exception:
        pass


def import_hero_textures(hero_sets: list[dict]) -> dict[str, dict[str, unreal.Texture2D]]:
    tasks = []
    to_configure: list[tuple[str, str, str, bool]] = []

    if not eal.does_directory_exist(UE_TEX_DEST):
        eal.make_directory(UE_TEX_DEST)

    for rule in hero_sets:
        prefix = rule["ue_prefix"]
        files = rule["files"]
        channels = [("BC", "default", True), ("N", "normal", False), ("R", "default", False)]
        if "ORM" in files:
            channels.append(("ORM", "masks", False))
        for ch, comp_kind, is_srgb in channels:
            raw_val = Path(files[ch])
            src_png = raw_val if raw_val.is_absolute() and raw_val.exists() else (MANIFEST_PATH.parent / raw_val.name)
            if not src_png.exists():
                raise FileNotFoundError(f"Missing staged PNG: {src_png}")
            asset_name = f"{prefix}_{ch}"
            t = unreal.AssetImportTask()
            t.filename = str(src_png)
            t.destination_path = UE_TEX_DEST
            t.destination_name = asset_name
            t.automated = True
            t.replace_existing = True
            t.replace_existing_settings = True
            t.save = False
            tasks.append(t)
            to_configure.append((prefix, ch, comp_kind, is_srgb))

    if tasks:
        asset_tools.import_asset_tasks(tasks)

    loaded: dict[str, dict[str, unreal.Texture2D]] = {}
    for prefix, ch, comp_kind, is_srgb in to_configure:
        asset_path = f"{UE_TEX_DEST}/{prefix}_{ch}"
        tex = eal.load_asset(asset_path)
        if not isinstance(tex, unreal.Texture2D):
            raise RuntimeError(f"Failed to import/load Texture2D: {asset_path}")
        changed = False
        if comp_kind == "normal":
            if tex.get_editor_property("compression_settings") != unreal.TextureCompressionSettings.TC_NORMALMAP:
                tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_NORMALMAP)
                changed = True
            if tex.get_editor_property("srgb"):
                tex.set_editor_property("srgb", False)
                changed = True
        elif comp_kind == "masks":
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
            if bool(tex.get_editor_property("srgb")) != is_srgb:
                tex.set_editor_property("srgb", is_srgb)
                changed = True

        if hasattr(unreal, "TextureAddress"):
            if tex.get_editor_property("address_x") != unreal.TextureAddress.TA_WRAP:
                tex.set_editor_property("address_x", unreal.TextureAddress.TA_WRAP)
                changed = True
            if tex.get_editor_property("address_y") != unreal.TextureAddress.TA_WRAP:
                tex.set_editor_property("address_y", unreal.TextureAddress.TA_WRAP)
                changed = True

        if hasattr(unreal, "TextureGroup"):
            if tex.get_editor_property("lod_group") != unreal.TextureGroup.TEXTUREGROUP_WORLD:
                tex.set_editor_property("lod_group", unreal.TextureGroup.TEXTUREGROUP_WORLD)
                changed = True

        if bool(tex.get_editor_property("never_stream")):
            tex.set_editor_property("never_stream", False)
            changed = True

        if changed:
            eal.save_loaded_asset(tex)
        loaded.setdefault(prefix, {})[ch] = tex

    _log(f"[HeroWire] Imported & configured {len(to_configure)} textures in {UE_TEX_DEST}")
    return loaded


def _get_char_hybrid_actors() -> set[str]:
    if not CHAR_HYBRID_DIR.is_dir():
        return set()
    return {d.name.lower() for d in CHAR_HYBRID_DIR.iterdir() if d.is_dir()}


def _is_skipped_merc_actor(pkg_path: str, char_hybrid_actors: set[str]) -> bool:
    if not pkg_path.startswith("/Game/MercActors/"):
        return False
    parts = pkg_path.split("/")
    if len(parts) > 3 and parts[3].lower() in char_hybrid_actors:
        return True
    return False


def _find_base_color_param(mi: unreal.MaterialInstanceConstant) -> str | None:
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
    for cand in ("BaseColorTex", "BaseColorTexture"):
        try:
            if mel.get_material_instance_texture_parameter_value(mi, cand) is not None:
                return cand
        except Exception:
            pass
    return None


def match_rule(mi_name: str, hero_sets: list[dict]) -> dict | None:
    low = mi_name.lower()
    for rule in hero_sets:
        inc = rule["match_substrings"]
        exc = rule["exclude_substrings"]
        if any(s in low for s in inc) and not any(e in low for e in exc):
            return rule
    return None


def main() -> None:
    data = json.loads(MANIFEST_PATH.read_text(encoding="utf-8"))
    hero_sets: list[dict] = data["hero_sets"]
    char_hybrid_actors = _get_char_hybrid_actors()

    loaded_tex = import_hero_textures(hero_sets)

    opaque_mat = eal.load_asset("/Game/Sandover/M_JakWorldOpaque")
    masked_mat = eal.load_asset("/Game/Sandover/M_JakWorldMasked")
    if not opaque_mat or not masked_mat:
        raise RuntimeError(
            "Missing /Game/Sandover/M_JakWorldOpaque or M_JakWorldMasked"
        )

    counts_by_key: Counter[str] = Counter()
    counts_by_dir: Counter[str] = Counter()
    reparented_leafy = 0

    for ldir in TARGET_ROOT_DIRS:
        if not eal.does_directory_exist(ldir):
            print(f"[HeroWire] Skipping missing directory: {ldir}")
            continue
        for ap in list(eal.list_assets(ldir, recursive=True, include_folder=False) or []):
            pkg = ap.split(".")[0]
            if _is_skipped_merc_actor(pkg, char_hybrid_actors):
                continue
            obj = eal.load_asset(pkg)
            if not isinstance(obj, unreal.MaterialInstanceConstant):
                continue
            parent = obj.get_editor_property("parent")
            if parent is not None and parent.get_name().startswith(SKIP_PARENT_PREFIXES):
                continue

            rule = match_rule(obj.get_name(), hero_sets)
            if rule is None:
                continue

            if parent == masked_mat:
                if rule["key"] != "12_village_leafy_ground":
                    continue
                obj.set_editor_property("parent", opaque_mat)
                parent = opaque_mat
                mel.set_material_instance_scalar_parameter_value(obj, "Specular", 0.28)
                mel.set_material_instance_scalar_parameter_value(obj, "VertexColorStrength", 0.32)
                reparented_leafy += 1

            param_name = _find_base_color_param(obj)
            if param_name is None:
                continue

            prefix = rule["ue_prefix"]
            tex_map = loaded_tex[prefix]
            mel.set_material_instance_texture_parameter_value(
                obj, param_name, tex_map["BC"]
            )
            if parent == opaque_mat:
                if "N" in tex_map:
                    mel.set_material_instance_texture_parameter_value(
                        obj, "UVNormalTex", tex_map["N"]
                    )
                if "ORM" in tex_map:
                    mel.set_material_instance_texture_parameter_value(
                        obj, "UVORMTex", tex_map["ORM"]
                    )
                mel.set_material_instance_scalar_parameter_value(
                    obj,
                    "POMHeightRatio",
                    float(rule.get("pom_height_ratio", 0.014)),
                )
                mel.set_material_instance_scalar_parameter_value(
                    obj,
                    "UVNormalStrength",
                    float(rule.get("uv_normal_strength", 1.0)),
                )
                mel.set_material_instance_scalar_parameter_value(
                    obj,
                    "UVAOStrength",
                    float(rule.get("uv_ao_strength", 0.62)),
                )
                mel.set_material_instance_scalar_parameter_value(
                    obj,
                    "UVRoughStrength",
                    float(rule.get("uv_rough_strength", 0.90)),
                )
                mel.set_material_instance_scalar_parameter_value(
                    obj,
                    "Specular",
                    float(rule.get("specular", 0.44)),
                )
                mel.set_material_instance_scalar_parameter_value(
                    obj,
                    "Roughness",
                    float(rule.get("base_roughness", 0.80)),
                )
                mel.set_material_instance_scalar_parameter_value(
                    obj, "DetailNormalStrength", 0.0
                )
                mel.set_material_instance_scalar_parameter_value(
                    obj, "DetailAOStrength", 0.0
                )
                tiling_val = float(rule.get("uv_tiling_scale", 1.0))
                mi_low = obj.get_name().lower()
                for sub_key, sub_tile in (rule.get("uv_tiling_by_substring") or {}).items():
                    if str(sub_key).lower() in mi_low:
                        tiling_val = float(sub_tile)
                        break
                mel.set_material_instance_scalar_parameter_value(
                    obj, "UVTilingScale", tiling_val
                )
                mel.set_material_instance_scalar_parameter_value(
                    obj, "DetailRoughStrength", 0.0
                )

            mel.update_material_instance(obj)
            eal.save_loaded_asset(obj)
            counts_by_key[rule["key"]] += 1
            counts_by_dir[ldir] += 1

    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(False, True)
    _log(
        f"[HeroWire] Total Material Instances updated: {sum(counts_by_key.values())} "
        f"(reparented solid leafyground MIs to Opaque: {reparented_leafy})"
    )
    for rule in hero_sets:
        k = rule["key"]
        _log(f"  {k}: {counts_by_key[k]} MIs")
    for ldir, cnt in sorted(counts_by_dir.items()):
        _log(f"  dir {ldir}: {cnt} MIs")

    missing_sets = [r["key"] for r in hero_sets if counts_by_key[r["key"]] == 0]
    if missing_sets:
        _log(f"[HeroWire][WARN] Zero MIs updated for hero sets (maps may not be imported yet): {missing_sets}")


if __name__ == "__main__":
    main()
