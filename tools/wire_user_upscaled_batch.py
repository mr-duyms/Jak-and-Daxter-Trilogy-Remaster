"""Import the 16 staged user-upscaled textures into UE5 and wire them across Jak 1 assets.

Usage via UnrealEditor-Cmd.exe:
  UnrealEditor-Cmd.exe JakHybridUE.uproject -run=pythonscript "-script=.../wire_user_upscaled_batch.py" -unattended -nop4 -nosplash -NullRHI -stdout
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
    / "UserUpscaled"
    / "user_batch_manifest.json"
)
UE_TEX_DEST = "/Game/Sandover/Textures/UserUpscaled"
CHAR_HYBRID_DIR = ROOT_DIR / "JakHybridUE" / "RawAssets" / "Textures" / "CharacterHybrid"
SKIP_PARENT_PREFIXES = ("M_JakCharacter_HybridPBR", "M_Daxter_", "M_JakEye")
TARGET_ROOT_DIRS = (
    "/Game/Authentic",
    "/Game/Jak2/Authentic/village1",
    "/Game/FoliageKit",
    "/Game/Props",
    "/Game/MercActors",
    "/Game/Collectables",
)

asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
eal = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary


def import_user_textures(batch_sets: list[dict]) -> dict[str, dict[str, unreal.Texture2D]]:
    tasks = []
    to_configure: list[tuple[str, str, bool, bool]] = []

    for entry in batch_sets:
        prefix = entry["ue_prefix"]
        files = entry["files"]
        channels = [("BC", False, True)]
        if "N" in files:
            channels.append(("N", True, False))
        if "R" in files:
            channels.append(("R", False, False))
        if "ORM" in files:
            channels.append(("ORM", False, False))

        for ch, is_normal, is_srgb in channels:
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
        elif ch == "ORM":
            if (
                tex.get_editor_property("compression_settings")
                != unreal.TextureCompressionSettings.TC_MASKS
            ):
                tex.set_editor_property(
                    "compression_settings",
                    unreal.TextureCompressionSettings.TC_MASKS,
                )
                changed = True
            if tex.get_editor_property("srgb"):
                tex.set_editor_property("srgb", False)
                changed = True
        else:
            if (
                tex.get_editor_property("compression_settings")
                != unreal.TextureCompressionSettings.TC_DEFAULT
            ):
                tex.set_editor_property(
                    "compression_settings",
                    unreal.TextureCompressionSettings.TC_DEFAULT,
                )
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

        if not bool(tex.get_editor_property("never_stream")):
            tex.set_editor_property("never_stream", True)
            changed = True

        if changed:
            eal.save_loaded_asset(tex)
        loaded.setdefault(prefix, {})[ch] = tex

    print(f"[UserBatch] Imported & configured {len(to_configure)} textures in {UE_TEX_DEST}")
    return loaded


def match_rule(mi_name: str, batch_sets: list[dict]) -> dict | None:
    low = mi_name.lower()
    for entry in batch_sets:
        inc = entry["match_substrings"]
        exc = entry["exclude_substrings"]
        if entry.get("starts_with_only", False):
            ok = any(low.startswith(s) for s in inc)
        else:
            ok = any(s in low for s in inc)
        if ok and not any(e in low for e in exc):
            return entry
    return None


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
    # Also probe via MaterialEditingLibrary in case parent exposes BaseColorTex without override yet
    for cand in ("BaseColorTex", "BaseColorTexture"):
        try:
            if mel.get_material_instance_texture_parameter_value(mi, cand) is not None:
                return cand
        except Exception:
            pass
    return None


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


def main() -> None:
    data = json.loads(MANIFEST_PATH.read_text(encoding="utf-8"))
    batch_sets: list[dict] = data["batch_sets"]
    char_hybrid_actors = _get_char_hybrid_actors()

    loaded_tex = import_user_textures(batch_sets)
    opaque_mat = eal.load_asset("/Game/Sandover/M_JakWorldOpaque")

    counts_by_stem: Counter[str] = Counter()
    counts_by_dir: Counter[str] = Counter()

    for root_dir in TARGET_ROOT_DIRS:
        if not eal.does_directory_exist(root_dir):
            print(f"[UserBatch] Skipping missing dir: {root_dir}")
            continue
        for ap in list(eal.list_assets(root_dir, recursive=True, include_folder=False) or []):
            pkg = ap.split(".")[0]
            if _is_skipped_merc_actor(pkg, char_hybrid_actors):
                continue
            obj = eal.load_asset(pkg)
            if not isinstance(obj, unreal.MaterialInstanceConstant):
                continue
            parent = obj.get_editor_property("parent")
            if parent is not None and parent.get_name().startswith(SKIP_PARENT_PREFIXES):
                continue

            entry = match_rule(obj.get_name(), batch_sets)
            if entry is None:
                continue

            param_name = _find_base_color_param(obj)
            if param_name is None:
                continue

            prefix = entry["ue_prefix"]
            tex_map = loaded_tex[prefix]
            mel.set_material_instance_texture_parameter_value(
                obj, param_name, tex_map["BC"]
            )

            parent = obj.get_editor_property("parent")
            if (
                not entry.get("is_cutout", False)
                and opaque_mat is not None
                and parent == opaque_mat
            ):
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
                    float(entry.get("pom_height_ratio", 0.014)),
                )
                mel.set_material_instance_scalar_parameter_value(
                    obj,
                    "UVNormalStrength",
                    float(entry.get("uv_normal_strength", 1.0)),
                )
                mel.set_material_instance_scalar_parameter_value(
                    obj,
                    "UVAOStrength",
                    float(entry.get("uv_ao_strength", 0.62)),
                )
                mel.set_material_instance_scalar_parameter_value(
                    obj,
                    "UVRoughStrength",
                    float(entry.get("uv_rough_strength", 0.90)),
                )
                mel.set_material_instance_scalar_parameter_value(
                    obj,
                    "Specular",
                    float(entry.get("specular", 0.44)),
                )
                mel.set_material_instance_scalar_parameter_value(
                    obj,
                    "Roughness",
                    float(entry.get("base_roughness", 0.76)),
                )
                mel.set_material_instance_scalar_parameter_value(
                    obj, "DetailNormalStrength", 0.0
                )
                mel.set_material_instance_scalar_parameter_value(
                    obj, "DetailAOStrength", 0.0
                )
                mel.set_material_instance_scalar_parameter_value(
                    obj, "DetailRoughStrength", 0.0
                )

            mel.update_material_instance(obj)
            eal.save_loaded_asset(obj)
            counts_by_stem[entry["stem"]] += 1
            counts_by_dir[root_dir] += 1

    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(False, True)
    print(f"[UserBatch] Total Material Instances updated: {sum(counts_by_stem.values())}")
    for entry in batch_sets:
        st = entry["stem"]
        print(f"  {st}: {counts_by_stem[st]} MIs")
    for rdir, cnt in sorted(counts_by_dir.items()):
        print(f"  dir {rdir}: {cnt} MIs")

    missing = [e["stem"] for e in batch_sets if counts_by_stem[e["stem"]] == 0]
    if missing:
        print(f"[UserBatch][WARN] Zero MIs updated for user batch textures (maps may not be imported yet): {missing}")


if __name__ == "__main__":
    main()
