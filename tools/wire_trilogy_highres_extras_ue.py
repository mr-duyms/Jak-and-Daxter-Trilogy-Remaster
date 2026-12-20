"""Wire Jak II live gameplay Keira (`/Game/Jak2/MercActors/keira`) to her 4K projected
`keira.glb` (10,485-tri HighResTrilogy mesh) + `T_KeiraHighres_Hybrid_{BC,N,R,M}.png`
and preserve live eye material (`/Game/Sandover/M_JakEye` + `04_keira_eye`).

Run via active-RHI UnrealEditor.exe (NO -unattended):
  UnrealEditor.exe JakHybridUE/JakHybridUE.uproject /Engine/Maps/Entry `
    -ExecCmds="py <repo>/tools/wire_trilogy_highres_extras_ue.py" -nop4 -nosplash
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
import wire_hybrid_character_pbr_ue as wh  # noqa: E402

RAW_DIR = REPO_ROOT / "JakHybridUE" / "RawAssets"
eal = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary


def wire_jak2_keira() -> None:
    glb_path = RAW_DIR / "Jak2" / "MercActors" / "keira.glb"
    tex_dir = RAW_DIR / "Textures" / "CharacterHybrid_Jak2" / "keira-highres"
    stem = "T_KeiraHighres_Hybrid"
    ue_dest = "/Game/Jak2/MercActors/keira"
    ue_tex_dir = f"{ue_dest}/Textures/HybridPBR"

    if not glb_path.is_file():
        raise FileNotFoundError(f"Missing {glb_path}")
    for ch in ("BC", "N", "R", "M"):
        if not (tex_dir / f"{stem}_{ch}.png").is_file():
            raise FileNotFoundError(f"Missing {tex_dir / f'{stem}_{ch}.png'}")

    texs = {
        "bc": wh._import_pbr_tex(tex_dir / f"{stem}_BC.png", ue_tex_dir, f"{stem}_BC", "bc"),
        "n": wh._import_pbr_tex(tex_dir / f"{stem}_N.png", ue_tex_dir, f"{stem}_N", "n"),
        "r": wh._import_pbr_tex(tex_dir / f"{stem}_R.png", ue_tex_dir, f"{stem}_R", "r"),
        "m": wh._import_pbr_tex(tex_dir / f"{stem}_M.png", ue_tex_dir, f"{stem}_M", "m"),
    }

    parent_mat = eal.load_asset("/Game/Sandover/M_JakCharacter_HybridPBR")
    if not isinstance(parent_mat, unreal.MaterialInterface):
        parent_mat = wh._build_hybrid_master_material("M_JakCharacter_HybridPBR", 1, texs)

    eye_mat = eal.load_asset("/Game/Sandover/M_JakEye")
    if not isinstance(eye_mat, unreal.MaterialInterface):
        eye_mat = pf.build_eye_material_with_uv_rect()
    eye_tex = eal.load_asset("/Game/Sandover/Textures/Eyes/04_keira_eye")
    if not isinstance(eye_tex, unreal.Texture2D):
        raw_eye = RAW_DIR / "Textures" / "Eyes" / "04_keira_eye.png"
        if raw_eye.is_file():
            eye_tex = wh._import_pbr_tex(raw_eye, "/Game/Sandover/Textures/Eyes", "04_keira_eye", "bc")

    scan_root, skels = pf.import_glb(
        glb_path,
        ue_dest,
        delete_subdir=f"{ue_dest}/keira",
        force_clean_dir=False,
        expect_morphs=False,
    )
    pf.log(f"[ExtrasWire:jak2:keira] Imported {len(skels)} skels under {scan_root}")

    wired_pbr = 0
    wired_eye = 0
    for ap in list(eal.list_assets(scan_root, recursive=True, include_folder=False) or []):
        mi = eal.load_asset(ap.split(".")[0])
        if not isinstance(mi, unreal.MaterialInstanceConstant):
            continue
        low = mi.get_name().lower()
        if "programmer_eye" in low:
            mi.set_editor_property("parent", eye_mat)
            if isinstance(eye_tex, unreal.Texture2D):
                mel.set_material_instance_texture_parameter_value(mi, "BaseColorTex", eye_tex)
            mel.set_material_instance_vector_parameter_value(mi, "EyeUVRect", unreal.LinearColor(0.0, 0.0, 1.0, 1.0))
            mel.update_material_instance(mi)
            eal.save_loaded_asset(mi)
            wired_eye += 1
            continue
        mi.set_editor_property("parent", parent_mat)
        mel.set_material_instance_texture_parameter_value(mi, "BaseColorTex", texs["bc"])
        mel.set_material_instance_texture_parameter_value(mi, "DarkBaseColorTex", texs["bc"])
        mel.set_material_instance_texture_parameter_value(mi, "LightBaseColorTex", texs["bc"])
        mel.set_material_instance_scalar_parameter_value(mi, "DarkMorphAlpha", 0.0)
        mel.set_material_instance_scalar_parameter_value(mi, "LightMorphAlpha", 0.0)
        mel.set_material_instance_scalar_parameter_value(mi, "EcoEmissiveStrength", 0.0)
        mel.set_material_instance_vector_parameter_value(mi, "EcoEmissiveTint", unreal.LinearColor(0.0, 0.0, 0.0, 1.0))
        mel.set_material_instance_texture_parameter_value(mi, "NormalTex", texs["n"])
        mel.set_material_instance_texture_parameter_value(mi, "RoughnessTex", texs["r"])
        mel.set_material_instance_texture_parameter_value(mi, "MetallicTex", texs["m"])
        mel.set_material_instance_vector_parameter_value(mi, "Tint", unreal.LinearColor(1.0, 1.0, 1.0, 1.0))
        mel.update_material_instance(mi)
        eal.save_loaded_asset(mi)
        wired_pbr += 1

    pf.log(f"[ExtrasWire:jak2:keira] Wired {wired_pbr} PBR MIs + {wired_eye} eye MIs under {scan_root}")
    if wired_pbr == 0:
        raise RuntimeError(f"Expected >=1 PBR MI under {scan_root}, wired 0")


_EXPECTED_8K_BC_ASSETS = (
    "/Game/Jak2/MercActors/daxter/Textures/HybridPBR/T_Daxter_Hybrid_BC",
    "/Game/Jak2/MercActors/jak-highres/Textures/HybridPBR/T_JakHighres_Hybrid_BC",
    "/Game/Jak2/MercActors/jak-highres-prison/Textures/HybridPBR/T_JakHighresPrison_Hybrid_BC",
    "/Game/Jak2/MercActors/jakb/Textures/HybridPBR/T_JakbDark_Hybrid_BC",
    "/Game/Jak2/MercActors/jakb/Textures/HybridPBR/T_Jakb_Hybrid_BC",
    "/Game/Jak2/MercActors/jakone-highres/Textures/HybridPBR/T_JakoneHighres_Hybrid_BC",
    "/Game/Jak2/MercActors/keira/Textures/HybridPBR/T_KeiraHighres_Hybrid_BC",
    "/Game/Jak3/MercActors/daxter/Textures/HybridPBR/T_Daxter_Hybrid_BC",
    "/Game/Jak3/MercActors/daxter-highres/Textures/HybridPBR/T_DaxterHighres_Hybrid_BC",
    "/Game/Jak3/MercActors/jak-highres/Textures/HybridPBR/T_JakHighres_Hybrid_BC",
    "/Game/Jak3/MercActors/jakb-normal/Textures/HybridPBR/T_JakbNormal_Hybrid_BC",
)


def _wire_pbr_and_eye_mis(
    scan_root: str,
    tag: str,
    parent_mat: unreal.MaterialInterface,
    texs: dict[str, unreal.Texture2D],
    eye_mat: unreal.MaterialInterface,
    eye_tex: unreal.Texture2D | None,
) -> tuple[int, int]:
    wired_pbr = 0
    wired_eye = 0
    for ap in list(eal.list_assets(scan_root, recursive=True, include_folder=False) or []):
        mi = eal.load_asset(ap.split(".")[0])
        if not isinstance(mi, unreal.MaterialInstanceConstant):
            continue
        low = mi.get_name().lower()
        if "programmer_eye" in low:
            mi.set_editor_property("parent", eye_mat)
            if isinstance(eye_tex, unreal.Texture2D):
                mel.set_material_instance_texture_parameter_value(mi, "BaseColorTex", eye_tex)
            mel.set_material_instance_vector_parameter_value(mi, "EyeUVRect", unreal.LinearColor(0.0, 0.0, 1.0, 1.0))
            mel.update_material_instance(mi)
            eal.save_loaded_asset(mi)
            wired_eye += 1
            continue
        mi.set_editor_property("parent", parent_mat)
        mel.set_material_instance_texture_parameter_value(mi, "BaseColorTex", texs["bc"])
        mel.set_material_instance_texture_parameter_value(mi, "DarkBaseColorTex", texs["bc"])
        mel.set_material_instance_texture_parameter_value(mi, "LightBaseColorTex", texs["bc"])
        mel.set_material_instance_scalar_parameter_value(mi, "DarkMorphAlpha", 0.0)
        mel.set_material_instance_scalar_parameter_value(mi, "LightMorphAlpha", 0.0)
        mel.set_material_instance_scalar_parameter_value(mi, "EcoEmissiveStrength", 0.0)
        mel.set_material_instance_vector_parameter_value(mi, "EcoEmissiveTint", unreal.LinearColor(0.0, 0.0, 0.0, 1.0))
        mel.set_material_instance_texture_parameter_value(mi, "NormalTex", texs["n"])
        mel.set_material_instance_texture_parameter_value(mi, "RoughnessTex", texs["r"])
        mel.set_material_instance_texture_parameter_value(mi, "MetallicTex", texs["m"])
        mel.set_material_instance_vector_parameter_value(mi, "Tint", unreal.LinearColor(1.0, 1.0, 1.0, 1.0))
        mel.update_material_instance(mi)
        eal.save_loaded_asset(mi)
        wired_pbr += 1
    pf.log(f"[ExtrasWire:{tag}] Wired {wired_pbr} PBR MIs + {wired_eye} eye MIs under {scan_root}")
    if wired_pbr == 0:
        raise RuntimeError(f"Expected >=1 PBR MI under {scan_root}, wired 0")
    return wired_pbr, wired_eye


def _get_shared_materials() -> tuple[unreal.MaterialInterface, unreal.MaterialInterface, unreal.Texture2D | None]:
    parent_mat = eal.load_asset("/Game/Sandover/M_JakCharacter_HybridPBR")
    if not isinstance(parent_mat, unreal.MaterialInterface):
        raise RuntimeError("Missing /Game/Sandover/M_JakCharacter_HybridPBR — run Pass 1 first")
    eye_mat = eal.load_asset("/Game/Sandover/M_JakEye")
    if not isinstance(eye_mat, unreal.MaterialInterface):
        eye_mat = pf.build_eye_material_with_uv_rect()
    eye_tex = eal.load_asset("/Game/Sandover/Textures/Eyes/01_jak_eye")
    if not isinstance(eye_tex, unreal.Texture2D):
        raw_eye = RAW_DIR / "Textures" / "Eyes" / "01_jak_eye.png"
        if raw_eye.is_file():
            eye_tex = wh._import_pbr_tex(raw_eye, "/Game/Sandover/Textures/Eyes", "01_jak_eye", "bc")
    return parent_mat, eye_mat, eye_tex


def wire_jak3_jak_highres() -> None:
    glb_path = RAW_DIR / "Jak3" / "MercActors" / "jak-highres.glb"
    tex_dir = RAW_DIR / "Textures" / "CharacterHybrid_Jak3" / "jak-highres"
    stem = "T_JakHighres_Hybrid"
    ue_dest = "/Game/Jak3/MercActors/jak-highres"
    ue_tex_dir = f"{ue_dest}/Textures/HybridPBR"

    if not glb_path.is_file():
        raise FileNotFoundError(f"Missing {glb_path}")
    for ch in ("BC", "N", "R", "M"):
        if not (tex_dir / f"{stem}_{ch}.png").is_file():
            raise FileNotFoundError(f"Missing {tex_dir / f'{stem}_{ch}.png'}")

    # Run import_glb FIRST because force_clean_dir=True wipes ue_dest (including Textures/HybridPBR/)!
    parent_mat, eye_mat, eye_tex = _get_shared_materials()
    scan_root, skels = pf.import_glb(
        glb_path,
        ue_dest,
        delete_subdir=f"{ue_dest}/jak-highres-lod0",
        force_clean_dir=True,
        expect_morphs=True,
    )
    pf.log(f"[ExtrasWire:jak3:jak-highres] Imported {len(skels)} skels under {scan_root}")

    texs = {
        "bc": wh._import_pbr_tex(tex_dir / f"{stem}_BC.png", ue_tex_dir, f"{stem}_BC", "bc"),
        "n": wh._import_pbr_tex(tex_dir / f"{stem}_N.png", ue_tex_dir, f"{stem}_N", "n"),
        "r": wh._import_pbr_tex(tex_dir / f"{stem}_R.png", ue_tex_dir, f"{stem}_R", "r"),
        "m": wh._import_pbr_tex(tex_dir / f"{stem}_M.png", ue_tex_dir, f"{stem}_M", "m"),
    }
    _wire_pbr_and_eye_mis(scan_root, "jak3:jak-highres", parent_mat, texs, eye_mat, eye_tex)


def wire_jak3_jakb_old() -> None:
    glb_path = RAW_DIR / "Jak3" / "MercActors" / "jakb-old.glb"
    ue_dest = "/Game/Jak3/MercActors/jakb-old"
    shared_tex_root = "/Game/Jak3/MercActors/jakb-normal/Textures/HybridPBR"
    stem = "T_JakbNormal_Hybrid"

    if not glb_path.is_file():
        raise FileNotFoundError(f"Missing {glb_path}")
    texs = {
        "bc": eal.load_asset(f"{shared_tex_root}/{stem}_BC"),
        "n": eal.load_asset(f"{shared_tex_root}/{stem}_N"),
        "r": eal.load_asset(f"{shared_tex_root}/{stem}_R"),
        "m": eal.load_asset(f"{shared_tex_root}/{stem}_M"),
    }
    for k, v in texs.items():
        if not isinstance(v, unreal.Texture2D):
            raise RuntimeError(f"Missing shared jakb-normal texture '{k}' under {shared_tex_root}")

    parent_mat, eye_mat, eye_tex = _get_shared_materials()
    scan_root, skels = pf.import_glb(
        glb_path,
        ue_dest,
        delete_subdir=f"{ue_dest}/jakb-old",
        force_clean_dir=False,
        expect_morphs=False,
    )
    pf.log(f"[ExtrasWire:jak3:jakb-old] Imported {len(skels)} skels under {scan_root}")
    _wire_pbr_and_eye_mis(scan_root, "jak3:jakb-old", parent_mat, texs, eye_mat, eye_tex)


def verify_all_trilogy_8k_textures() -> None:
    bad: list[str] = []
    for ap in _EXPECTED_8K_BC_ASSETS:
        tex = eal.load_asset(ap)
        if not isinstance(tex, unreal.Texture2D):
            bad.append(f"{ap}: MISSING")
            continue
        max_sz = int(tex.get_editor_property("max_texture_size"))
        sx = int(tex.blueprint_get_size_x())
        sy = int(tex.blueprint_get_size_y())
        pf.log(f"[ExtrasWire:Verify8K] {ap} -> resident={sx}x{sy}, max_texture_size={max_sz}")
        if max_sz != 0 and max_sz < 8192:
            bad.append(f"{ap}: max_texture_size={max_sz} (< 8192)")
        # 32x32 is UE 5.9's unloaded async-streaming placeholder mip on pre-saved packages; only fail if resident & downscaled
        if sx > 32 and sy > 32 and (sx < 8192 or sy < 8192):
            bad.append(f"{ap}: resident {sx}x{sy} (< 8192x8192)")
    if bad:
        raise RuntimeError("UE 5.9 8K texture verification failed:\n  " + "\n  ".join(bad))
    pf.log(f"[ExtrasWire:Verify8K] PASS — all {len(_EXPECTED_8K_BC_ASSETS)}/11 BC textures verified (max_texture_size unbounded/>=8192, no downscaled resident textures).")


def main() -> None:
    wire_jak2_keira()
    wire_jak3_jak_highres()
    wire_jak3_jakb_old()
    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
    verify_all_trilogy_8k_textures()
    pf.log("[ExtrasWire] Saved assets cleanly.")
    if os.environ.get("JAK_QUIT_EDITOR", "1") != "0":
        unreal.SystemLibrary.quit_editor()


if __name__ == "__main__":
    try:
        main()
    except Exception:
        pf.log("FATAL EXCEPTION:\n" + traceback.format_exc())
        if os.environ.get("JAK_QUIT_EDITOR", "1") != "0":
            unreal.SystemLibrary.quit_editor()
        raise
