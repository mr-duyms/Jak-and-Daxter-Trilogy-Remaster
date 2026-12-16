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
TARGET_LEVEL_DIRS = (
    "/Game/Authentic/village1",
    "/Game/Authentic/village1_dirt",
    "/Game/Authentic/beach",
    "/Game/Authentic/training",
    "/Game/Authentic/jungle",
    "/Game/Authentic/firecanyon",
)

asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
eal = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary


def import_hero_textures(hero_sets: list[dict]) -> dict[str, dict[str, unreal.Texture2D]]:
    tasks = []
    to_configure: list[tuple[str, str, bool, bool]] = []

    for rule in hero_sets:
        prefix = rule["ue_prefix"]
        files = rule["files"]
        for ch, is_normal, is_srgb in (("BC", False, True), ("N", True, False), ("R", False, False)):
            raw_val = Path(files[ch])
            src_png = raw_val if raw_val.is_absolute() and raw_val.exists() else (MANIFEST_PATH.parent / raw_val.name)
            if not src_png.exists():
                raise FileNotFoundError(f"Missing staged PNG: {src_png}")
            asset_name = f"{prefix}_{ch}"
            asset_path = f"{UE_TEX_DEST}/{asset_name}"
            if not eal.does_asset_exist(asset_path):
                t = unreal.AssetImportTask()
                t.filename = str(src_png)
                t.destination_path = UE_TEX_DEST
                t.destination_name = asset_name
                t.automated = True
                t.replace_existing = True
                t.replace_existing_settings = True
                t.save = True
                tasks.append(t)
            to_configure.append((prefix, ch, is_normal, is_srgb))

    if tasks:
        asset_tools.import_asset_tasks(tasks)

    loaded: dict[str, dict[str, unreal.Texture2D]] = {}
    for prefix, ch, is_normal, is_srgb in to_configure:
        asset_path = f"{UE_TEX_DEST}/{prefix}_{ch}"
        tex = eal.load_asset(asset_path)
        if not isinstance(tex, unreal.Texture2D):
            raise RuntimeError(f"Failed to import/load Texture2D: {asset_path}")
        changed = False
        if is_normal:
            if (
                tex.get_editor_property("compression_settings")
                != unreal.TextureCompressionSettings.TC_NORMALMAP
            ):
                tex.set_editor_property(
                    "compression_settings",
                    unreal.TextureCompressionSettings.TC_NORMALMAP,
                )
                changed = True
            if tex.get_editor_property("srgb"):
                tex.set_editor_property("srgb", False)
                changed = True
        else:
            if bool(tex.get_editor_property("srgb")) != is_srgb:
                tex.set_editor_property("srgb", is_srgb)
                changed = True
        if changed:
            eal.save_loaded_asset(tex)
        loaded.setdefault(prefix, {})[ch] = tex

    print(f"[HeroWire] Imported & configured {len(to_configure)} textures in {UE_TEX_DEST}")
    return loaded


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

    loaded_tex = import_hero_textures(hero_sets)

    opaque_mat = eal.load_asset("/Game/Sandover/M_JakWorldOpaque")
    dirt_mat = eal.load_asset("/Game/Sandover/M_JakWorldDirt")
    masked_mat = eal.load_asset("/Game/Sandover/M_JakWorldMasked")
    if not opaque_mat or not masked_mat:
        raise RuntimeError(
            "Missing /Game/Sandover/M_JakWorldOpaque or M_JakWorldMasked"
        )
    valid_parents = {m for m in (opaque_mat, dirt_mat, masked_mat) if m is not None}

    counts_by_key: Counter[str] = Counter()
    counts_by_dir: Counter[str] = Counter()
    reparented_leafy = 0

    for ldir in TARGET_LEVEL_DIRS:
        if not eal.does_directory_exist(ldir):
            print(f"[HeroWire] Skipping missing directory: {ldir}")
            continue
        for ap in list(eal.list_assets(ldir, recursive=True, include_folder=False) or []):
            pkg = ap.split(".")[0]
            obj = eal.load_asset(pkg)
            if not isinstance(obj, unreal.MaterialInstanceConstant):
                continue
            parent = obj.get_editor_property("parent")
            if parent not in valid_parents:
                continue

            rule = match_rule(obj.get_name(), hero_sets)
            if rule is None:
                continue

            if parent == masked_mat:
                if rule["key"] != "12_village_leafy_ground":
                    continue
                obj.set_editor_property("parent", opaque_mat)
                parent = opaque_mat
                mel.set_material_instance_scalar_parameter_value(obj, "DetailTiling", 0.0065)
                mel.set_material_instance_scalar_parameter_value(obj, "DetailNormalStrength", 0.45)
                mel.set_material_instance_scalar_parameter_value(obj, "Roughness", 0.88)
                mel.set_material_instance_scalar_parameter_value(obj, "Specular", 0.28)
                mel.set_material_instance_scalar_parameter_value(obj, "VertexColorStrength", 0.32)
                reparented_leafy += 1

            prefix = rule["ue_prefix"]
            tex_map = loaded_tex[prefix]
            mel.set_material_instance_texture_parameter_value(
                obj, "BaseColorTex", tex_map["BC"]
            )
            if parent == opaque_mat and rule.get("apply_detail_normal", False):
                mel.set_material_instance_texture_parameter_value(
                    obj, "DetailNormalTex", tex_map["N"]
                )

            mel.update_material_instance(obj)
            eal.save_loaded_asset(obj)
            counts_by_key[rule["key"]] += 1
            counts_by_dir[ldir] += 1

    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
    print(
        f"[HeroWire] Total Material Instances updated: {sum(counts_by_key.values())} "
        f"(reparented solid leafyground MIs to Opaque: {reparented_leafy})"
    )
    for rule in hero_sets:
        k = rule["key"]
        print(f"  {k}: {counts_by_key[k]} MIs")
    for ldir, cnt in sorted(counts_by_dir.items()):
        print(f"  dir {ldir}: {cnt} MIs")

    missing_sets = [r["key"] for r in hero_sets if counts_by_key[r["key"]] == 0]
    if missing_sets:
        print(f"[HeroWire][WARN] Zero MIs updated for hero sets (maps may not be imported yet): {missing_sets}")


if __name__ == "__main__":
    main()
