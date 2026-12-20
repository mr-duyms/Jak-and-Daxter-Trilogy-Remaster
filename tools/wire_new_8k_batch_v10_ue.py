"""Cleanly re-import & wire all 18 v0.1.10-alpha 4K PBR character targets using
their EXACT per-mesh `hybrid*` texture directories under `TextureUpgradePack/`.

Always deletes `ue_dest` BEFORE importing so Interchange never reuses an old
UV0-only SkeletalMesh, and always imports textures AFTER `import_glb` so each
mesh gets its exact matching UV_Atlas layout (zero black meshes, zero UV stripes).

Run via active-RHI UnrealEditor.exe (NO -unattended):
  UnrealEditor.exe JakHybridUE/JakHybridUE.uproject /Engine/Maps/Entry `
    -ExecCmds="py <repo>/tools/wire_new_8k_batch_v10_ue.py" -nop4 -nosplash
"""
from __future__ import annotations

import os
import sys
import traceback
from pathlib import Path

import unreal

REPO_ROOT = Path(__file__).resolve().parents[1]
TOOLS_DIR = REPO_ROOT / "tools"
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

import apply_playtest_fixes_ue as pf  # noqa: E402
import import_highres_trilogy_skins_ue as hri  # noqa: E402
import wire_hybrid_character_pbr_ue as wh  # noqa: E402
import wire_trilogy_highres_extras_ue as we  # noqa: E402

RAW_DIR = REPO_ROOT / "JakHybridUE" / "RawAssets"
HR_DIR = RAW_DIR / "HighResTrilogy"
TUP = REPO_ROOT / "TextureUpgradePack"

eal = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary


def _import_pbr(tex_dir: Path, ue_tex_dir: str, stem: str) -> dict[str, unreal.Texture2D]:
    for ch in ("BC", "N", "R", "M"):
        p = tex_dir / f"{stem}_{ch}.png"
        if not p.is_file():
            raise FileNotFoundError(f"Missing PBR texture: {p}")
    return {
        "bc": wh._import_pbr_tex(tex_dir / f"{stem}_BC.png", ue_tex_dir, f"{stem}_BC", "bc"),
        "n": wh._import_pbr_tex(tex_dir / f"{stem}_N.png", ue_tex_dir, f"{stem}_N", "n"),
        "r": wh._import_pbr_tex(tex_dir / f"{stem}_R.png", ue_tex_dir, f"{stem}_R", "r"),
        "m": wh._import_pbr_tex(tex_dir / f"{stem}_M.png", ue_tex_dir, f"{stem}_M", "m"),
    }


def _clean_import_and_wire(
    tag: str,
    glb_path: Path,
    ue_dest: str,
    tex_dir: Path,
    stem: str,
    parent_mat,
    eye_mat,
    eye_tex,
) -> bool:
    if not glb_path.is_file():
        pf.log(f"[V10Wire:{tag}] SKIP missing GLB {glb_path}")
        return False
    if not tex_dir.is_dir():
        pf.log(f"[V10Wire:{tag}] SKIP missing tex dir {tex_dir}")
        return False

    # Always clean ue_dest FIRST so we never reuse an old UV0-only mesh!
    scan_root, skels = pf.import_glb(
        glb_path,
        ue_dest,
        delete_subdir=None,
        force_clean_dir=True,
        expect_morphs=False,
    )
    if not skels:
        pf.log(f"[V10Wire:{tag}] WARN no skel imported from {glb_path}")
        return False

    # Import this mesh's EXACT matching UV_Atlas textures AFTER the clean wipe!
    ue_tex_dir = f"{ue_dest}/Textures/HybridPBR"
    texs = _import_pbr(tex_dir, ue_tex_dir, stem)
    we._wire_pbr_and_eye_mis(scan_root, tag, parent_mat, texs, eye_mat, eye_tex)
    return True


def main() -> int:
    parent_mat = eal.load_asset("/Game/Sandover/M_JakCharacter_HybridPBR")
    eye_mat = eal.load_asset("/Game/Sandover/M_JakEye")
    if not all(isinstance(m, unreal.Material) for m in (parent_mat, eye_mat)):
        raise RuntimeError("Missing master materials under /Game/Sandover/")
    for m in (parent_mat, eye_mat):
        hri.ensure_root_material_flags(m)

    def _eye(name: str):
        t = eal.load_asset(f"/Game/Sandover/Textures/Eyes/{name}")
        return t if isinstance(t, unreal.Texture2D) else None

    J2 = TUP / "Jak2" / "Characters_And_Mobs"
    J3 = TUP / "Jak3" / "Characters_And_Mobs"
    JX = TUP / "JakX" / "Characters_And_Drivers"

    targets = [
        # Crimson Guard (4 exact per-mesh bakes)
        ("jak2:crimson-guard", HR_DIR / "jak2" / "crimson-guard_pbr.glb", "/Game/Jak2/MercActors/crimson-guard", J2 / "crimson-guard-highres" / "hybrid", "T_CrimsonGuardHighres_Hybrid", None),
        ("jak2:crimson-guard-lowres", HR_DIR / "jak2" / "crimson-guard-lowres_pbr.glb", "/Game/Jak2/MercActors/crimson-guard-lowres", J2 / "crimson-guard-highres" / "hybrid_lowres", "T_CrimsonGuardHighres_Hybrid", None),
        ("jak2:crimson-guard-highres", RAW_DIR / "Jak2" / "MercActors" / "crimson-guard-highres.glb", "/Game/Jak2/MercActors/crimson-guard-highres", J2 / "crimson-guard-highres" / "hybrid_hr", "T_CrimsonGuardHighres_Hybrid", None),
        ("jak3:crimson-guard", HR_DIR / "jak3" / "crimson-guard_pbr.glb", "/Game/Jak3/MercActors/crimson-guard", RAW_DIR / "Textures" / "CharacterHybrid_Jak3" / "crimson-guard-highres", "T_CrimsonGuardHighres_Hybrid", None),
        # Dark Jak horned (3 exact per-mesh bakes; Jak3_DarkJakHighRes already preserved separately!)
        ("jak1:darkjak", HR_DIR / "jak1" / "darkjak_highres_jak1_pbr.glb", "/Game/Characters/Skins/Jak1_DarkJakHighRes", J2 / "darkjak-highres" / "hybrid_j1", "T_DarkjakHighres_Hybrid", _eye("darkjak_eye")),
        ("jak2:darkjak", HR_DIR / "jak2" / "darkjak_highres_jak2_pbr.glb", "/Game/Characters/Skins/Jak2_DarkJakHighRes", J2 / "darkjak-highres" / "hybrid", "T_DarkjakHighres_Hybrid", _eye("darkjak_eye")),
        ("jak2:darkjak-cutscene", RAW_DIR / "Jak2" / "MercActors" / "darkjak-highres.glb", "/Game/Jak2/MercActors/darkjak-highres", J2 / "darkjak-highres" / "hybrid_cut", "T_DarkjakHighres_Hybrid", _eye("darkjak_eye")),
        # Tess
        ("jak2:tess-highres", RAW_DIR / "Jak2" / "MercActors" / "tess-highres.glb", "/Game/Jak2/MercActors/tess-highres", J2 / "tess-highres" / "hybrid", "T_TessHighres_Hybrid", _eye("tess_eye")),
        # Ashelin (3 exact per-mesh bakes)
        ("jak3:ashelin", HR_DIR / "jak3" / "ashelin_pbr.glb", "/Game/Jak3/MercActors/ashelin", J3 / "ashelin-highres" / "hybrid", "T_AshelinHighres_Hybrid", _eye("ashelin_eye")),
        ("jak3:ashelin-highres", RAW_DIR / "Jak3" / "MercActors" / "ashelin-highres.glb", "/Game/Jak3/MercActors/ashelin-highres", J3 / "ashelin-highres" / "hybrid_hr", "T_AshelinHighres_Hybrid", _eye("ashelin_eye")),
        ("jak2:ashelin", HR_DIR / "jak2" / "ashelin_pbr.glb", "/Game/Jak2/MercActors/ashelin", RAW_DIR / "Textures" / "CharacterHybrid_Jak2" / "ashelin-highres", "T_AshelinHighres_Hybrid", _eye("ashelin_eye")),
        # Jak 3 Desert Armor (2 exact per-mesh bakes)
        ("jak3:jakb-c", HR_DIR / "jak3" / "jakb-c_pbr.glb", "/Game/Jak3/MercActors/jakb-c", J3 / "jakc-highres" / "hybrid", "T_JakcHighres_Hybrid", _eye("01_jak_eye")),
        ("jak3:jakc-highres", RAW_DIR / "Jak3" / "MercActors" / "jakc-highres.glb", "/Game/Jak3/MercActors/jakc-highres", J3 / "jakc-highres" / "hybrid_hr", "T_JakcHighres_Hybrid", _eye("01_jak_eye")),
        # Jak X Pants Daxter (5 exact per-mesh bakes!)
        ("jakx:dax-driver", HR_DIR / "jakx" / "dax-driver_pbr.glb", "/Game/JakX/MercActors/dax-driver", JX / "dax-hr-cred" / "hybrid", "T_DaxHrCred_Hybrid", _eye("02_daxter_eye")),
        ("jakx:daxter", HR_DIR / "jakx" / "daxter_pbr.glb", "/Game/JakX/MercActors/daxter", JX / "dax-hr-cred" / "hybrid_daxter", "T_DaxHrCred_Hybrid", _eye("02_daxter_eye")),
        ("jak1:daxter_pants", HR_DIR / "jak1" / "daxter_jakx_pants_pbr.glb", "/Game/Characters/Skins/Jak1_DaxterJakXPants", JX / "dax-hr-cred" / "hybrid_pants_jak1", "T_DaxHrCred_Hybrid", _eye("02_daxter_eye")),
        ("jak2:daxter_pants", HR_DIR / "jak2" / "daxter_jakx_pants_pbr.glb", "/Game/Characters/Skins/Jak2_DaxterJakXPants", JX / "dax-hr-cred" / "hybrid_pants_jak2", "T_DaxHrCred_Hybrid", _eye("02_daxter_eye")),
        ("jak3:daxter_pants", HR_DIR / "jak3" / "daxter_jakx_pants_pbr.glb", "/Game/Characters/Skins/Jak3_DaxterJakXPants", JX / "dax-hr-cred" / "hybrid_pants_jak3", "T_DaxHrCred_Hybrid", _eye("02_daxter_eye")),
    ]

    want_env = os.environ.get("JAK_V10_ONLY", "").strip()
    if want_env:
        want = {x.strip() for x in want_env.split(",") if x.strip()}
        targets = [t for t in targets if t[0] in want]
        pf.log(f"[V10Wire] JAK_V10_ONLY filter active: {[t[0] for t in targets]}")

    ok = 0
    for tag, glb, ue_dest, tex_dir, stem, eye_t in targets:
        if _clean_import_and_wire(tag, glb, ue_dest, tex_dir, stem, parent_mat, eye_mat, eye_t):
            ok += 1

    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
    pf.log(f"=== V10 CLEAN PER-MESH WIRE COMPLETE: {ok}/{len(targets)} ===")
    return 0 if ok == len(targets) else 1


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
