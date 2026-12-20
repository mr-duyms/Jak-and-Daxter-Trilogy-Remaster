"""One-shot UE 5.9 importer for the 3 new re-bound Jak skins, 5 Authentic PS2
Classic copies, and HD eye texture wiring across all Jak/Daxter/Samos folders.

Run via active-RHI UnrealEditor.exe (NO -unattended):
  UnrealEditor.exe JakHybridUE/JakHybridUE.uproject /Engine/Maps/Entry `
    -ExecCmds="py <repo>/tools/import_skin_selector_assets_ue.py" -nop4 -nosplash
"""
from __future__ import annotations

import sys
import traceback
from pathlib import Path

import unreal

REPO_ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO_ROOT / "tools"))

import import_highres_trilogy_skins_ue as hri  # noqa: E402

DECOMP = REPO_ROOT / "opengoal" / "decompiler_out"
HR = REPO_ROOT / "JakHybridUE" / "RawAssets" / "HighResTrilogy"

NEW_SKIN_IMPORTS = [
    # (game, glb_path, ue_dest_dir, eye_l, eye_r)
    ("jak2", HR / "jak2" / "jak2_prison_highres.glb", "/Game/Characters/Skins/Jak2_PrisonHighRes", "01_jak_eye", "01_jak_eye"),
    ("jak2", HR / "jak2" / "jak2_jakone_highres.glb", "/Game/Characters/Skins/Jak2_JakOneHighRes", "01_jak_eye", "01_jak_eye"),
    ("jak3", HR / "jak3" / "jak3_jakone_highres.glb", "/Game/Characters/Skins/Jak3_JakOneHighRes", "01_jak_eye", "01_jak_eye"),
    # Untouched authentic PS2 Classic copies
    ("jak2", DECOMP / "jak2" / "levels" / "common" / "jakb-lod0.glb", "/Game/Characters/Skins/Jak2_Authentic_jakb", "01_jak_eye", "01_jak_eye"),
    ("jak2", DECOMP / "jak2" / "levels" / "common" / "daxter-lod0.glb", "/Game/Characters/Skins/Jak2_Authentic_daxter", "02_daxter_eye", "02_daxter_eye"),
    ("jak3", DECOMP / "jak3" / "levels" / "common" / "jakb-c-lod0.glb", "/Game/Characters/Skins/Jak3_Authentic_jakb_c", "01_jak_eye", "01_jak_eye"),
    ("jak3", DECOMP / "jak3" / "levels" / "common" / "daxter-lod0.glb", "/Game/Characters/Skins/Jak3_Authentic_daxter", "02_daxter_eye", "02_daxter_eye"),
    ("jakx", DECOMP / "jakx" / "levels" / "jaklev" / "jakd-lod0.glb", "/Game/Characters/Skins/JakX_Authentic_jakd", "01_jak_eye", "01_jak_eye"),
]

DAXTER_SKIN_IMPORTS = [
    ("jak1", HR / "jak1" / "daxter_jakx_pants.glb", "/Game/Characters/Skins/Jak1_DaxterJakXPants", "02_daxter_eye", "02_daxter_eye"),
    ("jak2", HR / "jak2" / "daxter_jakx_pants.glb", "/Game/Characters/Skins/Jak2_DaxterJakXPants", "02_daxter_eye", "02_daxter_eye"),
    ("jak3", HR / "jak3" / "daxter_jakx_pants.glb", "/Game/Characters/Skins/Jak3_DaxterJakXPants", "02_daxter_eye", "02_daxter_eye"),
    ("jakx", HR / "jakx" / "daxter_classic_highres.glb", "/Game/Characters/Skins/JakX_DaxterClassicHighRes", "02_daxter_eye", "02_daxter_eye"),
    ("jakx", HR / "jakx" / "dax_driver_classic_highres.glb", "/Game/Characters/Skins/JakX_DaxDriverClassicHighRes", "02_daxter_eye", "02_daxter_eye"),
    ("jakx", DECOMP / "jakx" / "levels" / "common" / "daxter-lod0.glb", "/Game/Characters/Skins/JakX_Authentic_daxter", "02_daxter_eye", "02_daxter_eye"),
    ("jakx", DECOMP / "jakx" / "levels" / "daxlev" / "dax-driver-lod0.glb", "/Game/Characters/Skins/JakX_Authentic_dax_driver", "02_daxter_eye", "02_daxter_eye"),
]

# Ensure crisp static 512/1K HD eye textures + M_JakEye parent are wired across ALL Jak/Daxter/Samos dirs
ALL_HERO_EYE_FIXUPS: dict[str, tuple[str, str]] = {
    "/Game/Characters/Jak/eichar_upgraded_ue": ("01_jak_eye", "01_jak_eye"),
    "/Game/Characters/Skins/Jak1_JakOneHighRes": ("01_jak_eye", "01_jak_eye"),
    "/Game/Characters/Daxter/sidekick_upgraded_ue": ("02_daxter_eye", "02_daxter_eye"),
    "/Game/NPCs/sage/sage_morphs_ue": ("03_samos_eye", "03_samos_eye"),
    "/Game/Jak2/MercActors/jakb": ("01_jak_eye", "01_jak_eye"),
    "/Game/Jak2/MercActors/jak-highres": ("01_jak_eye", "01_jak_eye"),
    "/Game/Jak2/MercActors/jak-highres-prison": ("01_jak_eye", "01_jak_eye"),
    "/Game/Jak2/MercActors/jakone-highres": ("01_jak_eye", "01_jak_eye"),
    "/Game/Jak2/MercActors/daxter": ("02_daxter_eye", "02_daxter_eye"),
    "/Game/Jak2/MercActors/daxter-highres": ("02_daxter_eye", "02_daxter_eye"),
    "/Game/Jak2/MercActors/samos": ("03_samos_eye", "03_samos_eye"),
    "/Game/Jak3/MercActors/jakb-c": ("01_jak_eye", "01_jak_eye"),
    "/Game/Jak3/MercActors/jakb-normal": ("01_jak_eye", "01_jak_eye"),
    "/Game/Jak3/MercActors/jakb": ("01_jak_eye", "01_jak_eye"),
    "/Game/Jak3/MercActors/jak-highres": ("01_jak_eye", "01_jak_eye"),
    "/Game/Jak3/MercActors/jakc-highres": ("01_jak_eye", "01_jak_eye"),
    "/Game/Jak3/MercActors/daxter": ("02_daxter_eye", "02_daxter_eye"),
    "/Game/Jak3/MercActors/daxter-highres": ("02_daxter_eye", "02_daxter_eye"),
    "/Game/Jak3/MercActors/samos-highres": ("03_samos_eye", "03_samos_eye"),
    "/Game/JakX/MercActors/jak": ("01_jak_eye", "01_jak_eye"),
    "/Game/JakX/MercActors/jakb": ("01_jak_eye", "01_jak_eye"),
    "/Game/JakX/MercActors/jakc": ("01_jak_eye", "01_jak_eye"),
    "/Game/JakX/MercActors/jakd": ("01_jak_eye", "01_jak_eye"),
    "/Game/JakX/MercActors/daxter": ("02_daxter_eye", "02_daxter_eye"),
    "/Game/JakX/MercActors/dax-driver": ("02_daxter_eye", "02_daxter_eye"),
}


def main() -> int:
    eal = unreal.EditorAssetLibrary
    opaque_mat = eal.load_asset("/Game/Sandover/M_JakWorldOpaque")
    masked_mat = eal.load_asset("/Game/Sandover/M_JakWorldMasked")
    eye_mat = eal.load_asset("/Game/Sandover/M_JakEye")
    if not all(isinstance(m, unreal.Material) for m in (opaque_mat, masked_mat, eye_mat)):
        raise RuntimeError("Missing master materials under /Game/Sandover/")
    for m in (opaque_mat, masked_mat, eye_mat):
        hri.ensure_root_material_flags(m)

    eye_tex_map = hri.import_eye_textures()

    import os
    daxter_only = os.environ.get("JAK_IMPORT_DAXTER_ONLY", "0").strip() == "1"
    items = DAXTER_SKIN_IMPORTS if daxter_only else (NEW_SKIN_IMPORTS + DAXTER_SKIN_IMPORTS)

    ok = 0
    for game, src_glb, dest_dir, eye_l, eye_r in items:
        if hri.import_and_wire_one(
            game, src_glb.name, dest_dir, eye_l, eye_r,
            opaque_mat, masked_mat, eye_mat, eye_tex_map,
            src_glb_override=src_glb,
        ):
            ok += 1

    wired = 0 if daxter_only else hri.apply_existing_eye_fixups(ALL_HERO_EYE_FIXUPS, eye_mat, eye_tex_map)
    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
    hri.log(f"=== SKIN SELECTOR ASSETS COMPLETE: {ok}/{len(items)} imported, {wired} eye MIs wired (daxter_only={daxter_only}) ===")
    return 0 if ok == len(items) else 1


if __name__ == "__main__":
    rc = 0
    try:
        rc = main()
    except Exception:
        traceback.print_exc()
        rc = 1
    unreal.SystemLibrary.quit_editor()
    if rc != 0:
        raise SystemExit(rc)
