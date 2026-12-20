"""Apply reimagined Jak PNG textures from JakTextureTool/04_Put_Reimagined_Textures_Here/
onto Upgraded OG Jak (/Game/Characters/Jak/eichar_upgraded_ue) in UE5 with auto-generated Normal & Roughness maps.

Run via active-RHI UnrealEditor.exe (or click JakTextureTool/Apply_Jak_Textures.cmd):
  UnrealEditor.exe JakHybridUE/JakHybridUE.uproject /Engine/Maps/Entry -ExecCmds="py .../tools/apply_jak_reimagined_textures.py" -nop4 -nosplash
"""
from __future__ import annotations

import hashlib
import json
import sys
from pathlib import Path
from PIL import Image
import unreal

REPO_ROOT = Path(__file__).resolve().parents[1]
TOOLS_DIR = REPO_ROOT / "tools"
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

from tone_match_and_bake_pbr import bake_normal_and_roughness

from texture_pack_paths import JAK1_OUTFIT_TOOL_DIR

TOOL_DIR = JAK1_OUTFIT_TOOL_DIR
EDIT_DIR = TOOL_DIR / "04_Put_Reimagined_Textures_Here"
ORIG_DIR = TOOL_DIR / "01_Original_Jak_Textures"
RAW_CHAR_TEX = REPO_ROOT / "JakHybridUE" / "RawAssets" / "Textures" / "JakUpgraded"
UE_TEX_DIR = "/Game/Characters/Jak/eichar_upgraded_ue/Textures/Reimagined"
UE_MAT_DIR = "/Game/Characters/Jak/eichar_upgraded_ue/Materials"

eal = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary
asset_tools = unreal.AssetToolsHelpers.get_asset_tools()


def _sha256(p: Path) -> str:
    return hashlib.sha256(p.read_bytes()).hexdigest()


def _import_tex(png_path: Path, dest_dir: str, dest_name: str, is_normal: bool = False, srgb: bool = True) -> unreal.Texture2D | None:
    eal.make_directory(dest_dir)
    task = unreal.AssetImportTask()
    task.filename = str(png_path)
    task.destination_path = dest_dir
    task.destination_name = dest_name
    task.automated = True
    task.replace_existing = True
    task.replace_existing_settings = True
    task.save = False
    asset_tools.import_asset_tasks([task])
    tex = eal.load_asset(f"{dest_dir}/{dest_name}")
    if isinstance(tex, unreal.Texture2D):
        if is_normal:
            tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_NORMALMAP)
            tex.set_editor_property("srgb", False)
        elif not srgb:
            tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_GRAYSCALE)
            tex.set_editor_property("srgb", False)
        else:
            tex.set_editor_property("srgb", True)
        tex.set_editor_property("never_stream", True)
        eal.save_loaded_asset(tex)
        return tex
    return None


def main() -> None:
    manifest_p = ORIG_DIR / "manifest.json"
    if not manifest_p.exists():
        raise FileNotFoundError(f"Missing manifest: {manifest_p}")
    manifest = json.loads(manifest_p.read_text(encoding="utf-8"))

    RAW_CHAR_TEX.mkdir(parents=True, exist_ok=True)
    updated = 0
    for nm, info in manifest.get("textures", {}).items():
        ed_png = EDIT_DIR / info["file"]
        orig_png = ORIG_DIR / info["file"]
        if not ed_png.exists():
            continue
        if orig_png.exists() and _sha256(ed_png) == _sha256(orig_png):
            continue

        img = Image.open(ed_png).convert("RGBA")
        bump = 1.6 if "dullwhite" in nm or "hair" in nm else 2.6
        rough = 0.62 if ("armor" in nm or "nail" in nm) else (0.55 if "leather" in nm else 0.78)
        nrm_img, rough_img = bake_normal_and_roughness(img, bump_strength=bump, base_rough=rough)

        bc_out = RAW_CHAR_TEX / f"{nm}_BC.png"
        n_out = RAW_CHAR_TEX / f"{nm}_N.png"
        r_out = RAW_CHAR_TEX / f"{nm}_R.png"
        img.save(bc_out)
        nrm_img.save(n_out)
        rough_img.save(r_out)

        safe_stem = nm.replace("-", "_")
        bc_tex = _import_tex(bc_out, UE_TEX_DIR, f"T_{safe_stem}_BC", is_normal=False, srgb=True)
        n_tex = _import_tex(n_out, UE_TEX_DIR, f"T_{safe_stem}_N", is_normal=True, srgb=False)
        _r_tex = _import_tex(r_out, UE_TEX_DIR, f"T_{safe_stem}_R", is_normal=False, srgb=False)

        slot_name = info["material_slot"]
        mi_path = f"{UE_MAT_DIR}/{slot_name}"
        if not eal.does_asset_exist(mi_path):
            print(f"[WARN] Missing MI: {mi_path}", flush=True)
            continue
        mi = eal.load_asset(mi_path)
        if not isinstance(mi, unreal.MaterialInstanceConstant):
            continue
        if bc_tex:
            mel.set_material_instance_texture_parameter_value(mi, "BaseColorTex", bc_tex)
        if n_tex:
            for p_name in mel.get_texture_parameter_names(mi) or []:
                if "normal" in str(p_name).lower():
                    mel.set_material_instance_texture_parameter_value(mi, p_name, n_tex)
                    break
        mel.set_material_instance_scalar_parameter_value(mi, "Roughness", rough)
        mel.update_material_instance(mi)
        eal.save_loaded_asset(mi)
        updated += 1
        print(f"[apply_jak_textures] Applied reimagined texture '{nm}' -> {mi_path}", flush=True)

    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
    print(f"[apply_jak_textures] Done. Updated {updated} materials.", flush=True)


if __name__ == "__main__":
    main()
