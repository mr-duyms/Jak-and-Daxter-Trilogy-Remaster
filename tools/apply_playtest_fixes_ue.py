"""Playtest Fixes UE5 Import & Material Pass (Active-RHI UnrealEditor.exe).

1. Imports morph-enabled OG Jak/Daxter, Upgraded OG Jak & Furry Ottsel Daxter,
   Babak V2, 7 morph-enabled NPCs, and checks sidekick-human/evilbro/evilsis morphs.
2. Wires M_Daxter_Undercoat & M_Daxter_FurShell ONLY onto sidekick_upgraded_ue.
3. Rebuilds /Game/Sandover/M_JakEye with EyeUVRect (live 8x5 OpenGOAL EyeAtlas support)
   and parents all programmer_eye_* MIs across characters and NPCs to M_JakEye.
4. Fixes L_training / L_village1 warpgate rim materials (opaque + TwoSided + HD ring tex),
   builds M_JakSoftLightBeam and hides L_misty's sky-overlapping e-white mesh,
   verifies M_JakDarkEcoAnim on Misty Dark Eco pool, and rebuilds M_JakSpriteAlpha
   (DepthFade=32cm, boost=0.85) & M_JakSpriteAdditive (DepthFade=25cm, boost=1.20).
5. Waits for GPU shader compilation via slate post-tick watcher and exits cleanly.
"""
from __future__ import annotations

import os
import sys
import time
from pathlib import Path

import unreal

REPO_ROOT = Path(__file__).resolve().parents[1]
RAW_DIR = REPO_ROOT / "JakHybridUE" / "RawAssets"
LOG_PATH = REPO_ROOT / "JakHybridUE" / "Saved" / "Logs" / "apply_playtest_fixes_ue.log"
LOG_PATH.parent.mkdir(parents=True, exist_ok=True)
_LOG_FH = LOG_PATH.open("w", encoding="utf-8")

eal = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary
asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
actor_sub = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
level_sub = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)


def log(msg: str) -> None:
    line = f"[PlaytestFixesUE] {msg}"
    print(line, flush=True)
    _LOG_FH.write(line + "\n")
    _LOG_FH.flush()


# ---------------------------------------------------------------------------
# Material graph helpers (self-contained, repo-relative)
# ---------------------------------------------------------------------------
def _link(src, dst, dst_in: str = "", src_out: str = "") -> None:
    if not mel.connect_material_expressions(src, src_out, dst, dst_in):
        raise RuntimeError(f"Material connect failed: {src}({src_out}) -> {dst}({dst_in})")


def _prop(expr, mprop, src_out: str = "") -> None:
    if not mel.connect_material_property(expr, src_out, mprop):
        raise RuntimeError(f"Material property connect failed: {mprop}")


def _scalar(mat, val: float, x: int, y: int):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionConstant, x, y)
    e.set_editor_property("r", float(val))
    return e


def _const2(mat, x_val: float, y_val: float, px: int, py: int):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionConstant2Vector, px, py)
    e.set_editor_property("r", float(x_val))
    e.set_editor_property("g", float(y_val))
    return e


def _const3(mat, rgb: tuple[float, float, float], x: int, y: int):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector, x, y)
    e.set_editor_property("constant", unreal.LinearColor(float(rgb[0]), float(rgb[1]), float(rgb[2]), 1.0))
    return e


def _scalar_param(mat, name: str, val: float, x: int, y: int):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionScalarParameter, x, y)
    e.set_editor_property("parameter_name", name)
    e.set_editor_property("default_value", float(val))
    return e


def _vec_param(mat, name: str, rgba: tuple[float, float, float, float], x: int, y: int):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionVectorParameter, x, y)
    e.set_editor_property("parameter_name", name)
    e.set_editor_property("default_value", unreal.LinearColor(*[float(c) for c in rgba]))
    return e


def _mask(mat, src, ch: str, x: int, y: int):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionComponentMask, x, y)
    e.set_editor_property("r", "r" in ch)
    e.set_editor_property("g", "g" in ch)
    e.set_editor_property("b", "b" in ch)
    e.set_editor_property("a", "a" in ch)
    _link(src, e, "")
    return e


def _mul(mat, a, b, x: int, y: int, a_out: str = "", b_out: str = ""):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, x, y)
    _link(a, e, "A", src_out=a_out)
    _link(b, e, "B", src_out=b_out)
    return e


def _add(mat, a, b, x: int, y: int, a_out: str = "", b_out: str = ""):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionAdd, x, y)
    _link(a, e, "A", src_out=a_out)
    _link(b, e, "B", src_out=b_out)
    return e


def _div(mat, a, b, x: int, y: int):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionDivide, x, y)
    _link(a, e, "A")
    _link(b, e, "B")
    return e


def _app2(mat, a, b, x: int, y: int, a_out: str = "", b_out: str = ""):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionAppendVector, x, y)
    _link(a, e, "A", src_out=a_out)
    _link(b, e, "B", src_out=b_out)
    return e


def _app3(mat, r, g, b, x: int, y: int):
    return _app2(mat, _app2(mat, r, g, x - 140, y - 40), b, x, y)


def _lerp(mat, a, b, alpha, x: int, y: int):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionLinearInterpolate, x, y)
    _link(a, e, "A")
    _link(b, e, "B")
    _link(alpha, e, "Alpha")
    return e


def _clamp(mat, src, mn: float, mx: float, x: int, y: int, src_out: str = ""):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionClamp, x, y)
    e.set_editor_property("min_default", float(mn))
    e.set_editor_property("max_default", float(mx))
    _link(src, e, "", src_out=src_out)
    return e


def _pow(mat, src, exp: float, x: int, y: int, src_out: str = ""):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionPower, x, y)
    _link(src, e, "Base", src_out=src_out)
    _link(_scalar(mat, exp, x - 160, y + 60), e, "Exp")
    return e


def _depth_fade(mat, opacity_expr, fade_cm: float, x: int, y: int, src_out: str = ""):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionDepthFade, x, y)
    e.set_editor_property("fade_distance_default", float(fade_cm))
    _link(opacity_expr, e, "Opacity", src_out=src_out)
    return e


def _cust(mat, idx: int, default_val: float, x: int, y: int):
    n = mel.create_material_expression(mat, unreal.MaterialExpressionPerInstanceCustomData, x, y)
    n.set_editor_property("data_index", idx)
    n.set_editor_property("const_default_value", float(default_val))
    return n


def _recreate_material(pkg_path: str, mat_name: str):
    full_path = f"{pkg_path}/{mat_name}"
    if eal.does_asset_exist(full_path):
        mat = eal.load_asset(full_path)
        if isinstance(mat, unreal.Material):
            mel.delete_all_material_expressions(mat)
            return mat
        eal.delete_asset(full_path)
    eal.make_directory(pkg_path)
    factory = unreal.MaterialFactoryNew()
    return asset_tools.create_asset(mat_name, pkg_path, unreal.Material, factory)


def _extract_mi_diffuse(mi: unreal.MaterialInstanceConstant):
    for pname in ("BaseColorTex", "BaseColorTexture", "BaseColor", "Albedo", "Diffuse"):
        try:
            tex = mel.get_material_instance_texture_parameter_value(mi, pname)
        except Exception:
            tex = None
        if tex is not None:
            tn = tex.get_name().lower()
            if "pal-environment" not in tn and "envmap-strength" not in tn:
                return tex
    for pname in list(mel.get_texture_parameter_names(mi) or []):
        tex = mel.get_material_instance_texture_parameter_value(mi, pname)
        if tex is not None:
            tn = tex.get_name().lower()
            if "pal-environment" not in tn and "envmap-strength" not in tn and "normal" not in str(pname).lower():
                return tex
    return None


def _disable_nanite_under(root_dir: str) -> None:
    for ap in list(eal.list_assets(root_dir, recursive=True, include_folder=False) or []):
        obj = eal.load_asset(ap.split(".")[0])
        if isinstance(obj, (unreal.StaticMesh, unreal.SkeletalMesh)):
            try:
                ns = obj.get_editor_property("nanite_settings")
                if ns.get_editor_property("enabled"):
                    ns.set_editor_property("enabled", False)
                    obj.set_editor_property("nanite_settings", ns)
                    eal.save_loaded_asset(obj)
            except Exception:
                pass


# ---------------------------------------------------------------------------
# Step 6.1: GLB Import with Morph Targets & Non-Nanite
# ---------------------------------------------------------------------------
def _make_interchange_morph_pipeline():
    try:
        pipe = unreal.InterchangeGenericAssetsPipeline()
        mp = pipe.get_editor_property("mesh_pipeline")
        for prop_name in ("import_morph_targets", "b_import_morph_targets"):
            if hasattr(mp, "set_editor_property"):
                try:
                    mp.set_editor_property(prop_name, True)
                except Exception:
                    pass
        try:
            mp.set_editor_property("combine_skeletal_meshes", True)
        except Exception:
            pass
        return pipe
    except Exception as exc:
        log(f"InterchangeGenericAssetsPipeline note: {exc}")
        return None


def import_glb(glb_path: Path, dest_dir: str, delete_subdir: str | None = None, force_clean_dir: bool = False, expect_morphs: bool = True):
    if not glb_path.exists():
        raise FileNotFoundError(f"Missing GLB: {glb_path}")
    sub_root = f"{dest_dir}/{glb_path.stem}"
    scan_root_existing = sub_root if eal.does_directory_exist(sub_root) else dest_dir
    # Check Babak path (it is at /Game/Characters/Babak/babak_v2_ue)
    if not force_clean_dir and (delete_subdir is None or not eal.does_directory_exist(delete_subdir)) and eal.does_directory_exist(scan_root_existing):
        existing_skels = []
        for ap in list(eal.list_assets(scan_root_existing, recursive=True, include_folder=False) or []):
            obj = eal.load_asset(ap.split(".")[0])
            if isinstance(obj, unreal.SkeletalMesh):
                existing_skels.append(obj)
        if existing_skels and (not expect_morphs or all(len(list(sk.get_editor_property("morph_targets") or [])) > 0 for sk in existing_skels)):
            _disable_nanite_under(scan_root_existing)
            for sk in existing_skels:
                mts = list(sk.get_editor_property("morph_targets") or [])
                log(f"Reusing SKEL {sk.get_path_name()}: morphs={len(mts)}")
            return scan_root_existing, existing_skels

    if force_clean_dir and eal.does_directory_exist(dest_dir):
        eal.delete_directory(dest_dir)
    if delete_subdir and eal.does_directory_exist(delete_subdir):
        eal.delete_directory(delete_subdir)
    eal.make_directory(dest_dir)

    # Try standard AssetImportTask first
    task = unreal.AssetImportTask()
    task.filename = str(glb_path)
    task.destination_path = dest_dir
    task.automated = True
    task.replace_existing = True
    task.replace_existing_settings = True
    task.save = True
    asset_tools.import_asset_tasks([task])

    sub_root = f"{dest_dir}/{glb_path.stem}"
    scan_root = sub_root if eal.does_directory_exist(sub_root) else dest_dir
    assets = list(eal.list_assets(scan_root, recursive=True, include_folder=False) or [])
    skels = []
    for ap in assets:
        obj = eal.load_asset(ap.split(".")[0])
        if isinstance(obj, unreal.SkeletalMesh):
            skels.append(obj)

    # If skeletal mesh has 0 morph targets (and morphs are expected), retry explicitly via InterchangeManager with morph pipeline
    if expect_morphs and skels and all(len(list(sk.get_editor_property("morph_targets") or [])) == 0 for sk in skels):
        pipe = _make_interchange_morph_pipeline()
        if pipe is not None and hasattr(unreal, "InterchangeManager"):
            try:
                mgr = unreal.InterchangeManager.get_interchange_manager_scripted()
                src_data = unreal.InterchangeManager.create_source_data(str(glb_path))
                params = unreal.ImportAssetParameters()
                params.is_automated = True
                params.replace_existing = True
                params.override_pipelines = [unreal.SoftObjectPath(pipe.get_path_name())]
                if eal.does_directory_exist(sub_root):
                    eal.delete_directory(sub_root)
                mgr.import_asset(dest_dir, src_data, params)
                assets = list(eal.list_assets(scan_root, recursive=True, include_folder=False) or [])
                skels = [
                    eal.load_asset(ap.split(".")[0])
                    for ap in assets
                    if isinstance(eal.load_asset(ap.split(".")[0]), unreal.SkeletalMesh)
                ]
            except Exception as exc:
                log(f"Interchange override retry warning for {glb_path.name}: {exc}")

    _disable_nanite_under(scan_root)
    for sk in skels:
        mts = list(sk.get_editor_property("morph_targets") or [])
        mt_names = [m.get_name() for m in mts[:4]]
        log(f"Imported SKEL {sk.get_path_name()}: morphs={len(mts)} sample={mt_names}")
    return scan_root, skels


def build_character_material() -> unreal.Material:
    mat = _recreate_material("/Game/Sandover", "M_JakCharacter")
    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_OPAQUE)
    mat.set_editor_property("two_sided", True)
    mat.set_editor_property("used_with_skeletal_mesh", True)
    mat.set_editor_property("used_with_morph_targets", True)
    mat.set_editor_property("used_with_instanced_static_meshes", True)

    tex_c = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D, -900, -260)
    tex_c.set_editor_property("parameter_name", "BaseColorTex")
    tint_c = _vec_param(mat, "Tint", (1.0, 1.0, 1.0, 1.0), -900, -40)
    bc_tex = _mul(mat, tex_c, tint_c, -620, -180, a_out="RGB", b_out="")

    vcol = mel.create_material_expression(mat, unreal.MaterialExpressionVertexColor, -900, 160)
    vcol_lift = _mul(mat, vcol, _scalar(mat, 2.2, -720, 220), -540, 160)
    vcol_c = _clamp(mat, vcol_lift, 0.04, 1.55, -360, 160)
    bc_final = _mul(mat, bc_tex, vcol_c, -140, -60)
    _prop(bc_final, unreal.MaterialProperty.MP_BASE_COLOR)
    _prop(_scalar_param(mat, "Roughness", 0.70, -140, 120), unreal.MaterialProperty.MP_ROUGHNESS)
    _prop(_scalar_param(mat, "Specular", 0.36, -140, 200), unreal.MaterialProperty.MP_SPECULAR)
    _prop(_scalar(mat, 0.0, -140, 280), unreal.MaterialProperty.MP_METALLIC)
    mel.recompile_material(mat)
    eal.save_loaded_asset(mat)
    log("Built /Game/Sandover/M_JakCharacter (full PS2 VertexColor richness)")
    return mat


def reparent_non_eye_mis_opaque(root_dir: str, target_mat: unreal.MaterialInterface, skip_prefixes: tuple[str, ...] = ()) -> int:
    count = 0
    if not eal.does_directory_exist(root_dir):
        return 0
    for ap in list(eal.list_assets(root_dir, recursive=True, include_folder=False) or []):
        mi = eal.load_asset(ap.split(".")[0])
        if not isinstance(mi, unreal.MaterialInstanceConstant):
            continue
        low = mi.get_name().lower()
        if "programmer_eye" in low or any(low.startswith(p) for p in skip_prefixes):
            continue
        if "fur_shell" in low or "daxter_furshell" in low:
            continue
        tex = _extract_mi_diffuse(mi)
        if mi.get_editor_property("parent") != target_mat:
            mi.set_editor_property("parent", target_mat)
        if tex is not None:
            mel.set_material_instance_texture_parameter_value(mi, "BaseColorTex", tex)
        mel.update_material_instance(mi)
        eal.save_loaded_asset(mi)
        count += 1
    return count


def wire_upgraded_daxter_fur(scan_root: str, opaque_mat: unreal.MaterialInterface) -> None:
    undercoat_mat = eal.load_asset("/Game/Characters/Daxter/Materials/M_Daxter_Undercoat")
    fur_shell_mat = eal.load_asset("/Game/Characters/Daxter/Materials/M_Daxter_FurShell")
    noise_tex = eal.load_asset("/Game/Characters/Daxter/Textures/T_JakFur_StrandNoise")
    if not isinstance(undercoat_mat, unreal.MaterialInterface) or not isinstance(fur_shell_mat, unreal.MaterialInterface):
        raise RuntimeError("Missing /Game/Characters/Daxter/Materials/M_Daxter_Undercoat or M_Daxter_FurShell!")

    # Pass 1: collect all base diffuse textures by material asset name
    base_tex_map: dict[str, unreal.Texture2D] = {}
    mis: list[unreal.MaterialInstanceConstant] = []
    for ap in list(eal.list_assets(scan_root, recursive=True, include_folder=False) or []):
        mi = eal.load_asset(ap.split(".")[0])
        if isinstance(mi, unreal.MaterialInstanceConstant):
            mis.append(mi)
            tex = _extract_mi_diffuse(mi)
            if tex is not None:
                base_tex_map[mi.get_name().lower()] = tex

    # Pass 2: assign M_Daxter_FurShell / M_Daxter_Undercoat / M_JakWorldOpaque
    fur_keys = (
        "sk-bodyfur",
        "sk-armfur",
        "sk-ear",
        "sk-finger",
        "sk-orange2yellowfur",
        "sk-solidorangefur",
        "sk-yellowfurnew",
    )
    shells = under = other = 0
    for mi in mis:
        name = mi.get_name()
        low = name.lower()
        if "programmer_eye" in low:
            continue
        tex = _extract_mi_diffuse(mi)
        if "daxter_furshell__" in low:
            base_stem = low.split("daxter_furshell__", 1)[1]
            # Remove trailing UE duplicate suffix if present
            if tex is None:
                tex = base_tex_map.get(base_stem)
                if tex is None:
                    for k, v in base_tex_map.items():
                        if base_stem.startswith(k) or k.startswith(base_stem):
                            tex = v
                            break
            mi.set_editor_property("parent", fur_shell_mat)
            if tex is not None:
                mel.set_material_instance_texture_parameter_value(mi, "BaseColorTex", tex)
            if isinstance(noise_tex, unreal.Texture2D):
                mel.set_material_instance_texture_parameter_value(mi, "StrandNoiseTex", noise_tex)
            mel.update_material_instance(mi)
            eal.save_loaded_asset(mi)
            shells += 1
        elif any(fk in low for fk in fur_keys):
            mi.set_editor_property("parent", undercoat_mat)
            if tex is not None:
                mel.set_material_instance_texture_parameter_value(mi, "BaseColorTex", tex)
            mel.update_material_instance(mi)
            eal.save_loaded_asset(mi)
            under += 1
        else:
            mi.set_editor_property("parent", opaque_mat)
            if tex is not None:
                mel.set_material_instance_texture_parameter_value(mi, "BaseColorTex", tex)
            mel.update_material_instance(mi)
            eal.save_loaded_asset(mi)
            other += 1
    log(f"Upgraded Ottsel Daxter fur wired ({scan_root}): shells={shells}, undercoat={under}, opaque={other}")


# ---------------------------------------------------------------------------
# Step 6.3: M_JakEye with EyeUVRect (live 8x5 OpenGOAL EyeAtlas)
# ---------------------------------------------------------------------------
def build_eye_material_with_uv_rect() -> unreal.Material:
    mat = _recreate_material("/Game/Sandover", "M_JakEye")
    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_OPAQUE)
    mat.set_editor_property("two_sided", False)
    mat.set_editor_property("used_with_skeletal_mesh", True)
    mat.set_editor_property("used_with_morph_targets", True)

    uv0 = mel.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate, -1080, -240)
    uv_rect = _vec_param(mat, "EyeUVRect", (0.0, 0.0, 1.0, 1.0), -1080, -40)
    rect_off = _app2(mat, uv_rect, uv_rect, -860, -80, a_out="R", b_out="G")
    rect_scale = _app2(mat, uv_rect, uv_rect, -860, 40, a_out="B", b_out="A")
    atlas_uv = _add(mat, _mul(mat, uv0, rect_scale, -680, -160), rect_off, -520, -160)

    tex_e = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D, -340, -180)
    tex_e.set_editor_property("parameter_name", "BaseColorTex")
    if hasattr(unreal, "SamplerSourceMode"):
        tex_e.set_editor_property("sampler_source", unreal.SamplerSourceMode.SSM_CLAMP_WORLD_GROUP_SETTINGS)
    _link(atlas_uv, tex_e, "UVs")

    tint_e = _vec_param(mat, "Tint", (1.0, 1.0, 1.0, 1.0), -340, 40)
    bc_e = _mul(mat, tex_e, tint_e, -120, -100, a_out="RGB", b_out="")
    _prop(bc_e, unreal.MaterialProperty.MP_BASE_COLOR)
    _prop(_scalar(mat, 0.14, -120, 100), unreal.MaterialProperty.MP_ROUGHNESS)
    _prop(_scalar(mat, 0.65, -120, 180), unreal.MaterialProperty.MP_SPECULAR)
    _prop(_scalar(mat, 0.0, -120, 260), unreal.MaterialProperty.MP_METALLIC)
    _prop(_mul(mat, bc_e, _scalar(mat, 0.10, -260, 320), -60, 320), unreal.MaterialProperty.MP_EMISSIVE_COLOR)

    mel.recompile_material(mat)
    eal.save_loaded_asset(mat)
    log("Rebuilt /Game/Sandover/M_JakEye with EyeUVRect + SSM_CLAMP")
    return mat


def reparent_all_programmer_eyes(eye_mat: unreal.Material) -> int:
    root_to_eye = {
        "/Game/Characters/AuthenticJak": "01_jak_eye",
        "/Game/Characters/Jak": "01_jak_eye",
        "/Game/Characters/AuthenticDaxter": "02_daxter_eye",
        "/Game/Characters/Daxter": "02_daxter_eye",
        "/Game/NPCs/sage": "03_samos_eye",
        "/Game/NPCs/assistant": "04_keira_eye",
        "/Game/NPCs/mayor": "mayor_eye",
        "/Game/NPCs/sculptor": "sculptor_eye",
        "/Game/NPCs/fisher": "fisherman_eye",
        "/Game/NPCs/explorer": "farmer_eye",
        "/Game/NPCs/farmer": "farmer_eye",
        "/Game/MercActors/sidekick-human": "02_daxter_eye",
        "/Game/MercActors/evilbro": "evilbro_eye",
        "/Game/MercActors/evilsis": "04_keira_eye",
    }
    fixed = 0
    for root, tex_name in root_to_eye.items():
        if not eal.does_directory_exist(root):
            continue
        eye_tex = eal.load_asset(f"/Game/Sandover/Textures/Eyes/{tex_name}")
        if not isinstance(eye_tex, unreal.Texture2D):
            eye_tex = eal.load_asset("/Game/Sandover/Textures/Eyes/01_jak_eye")
        for ap in list(eal.list_assets(root, recursive=True, include_folder=False) or []):
            mi = eal.load_asset(ap.split(".")[0])
            if not isinstance(mi, unreal.MaterialInstanceConstant):
                continue
            if "programmer_eye" not in mi.get_name().lower():
                continue
            if mi.get_editor_property("parent") != eye_mat:
                mi.set_editor_property("parent", eye_mat)
            if isinstance(eye_tex, unreal.Texture2D):
                mel.set_material_instance_texture_parameter_value(mi, "BaseColorTex", eye_tex)
            mel.set_material_instance_vector_parameter_value(mi, "EyeUVRect", unreal.LinearColor(0.0, 0.0, 1.0, 1.0))
            mel.update_material_instance(mi)
            eal.save_loaded_asset(mi)
            fixed += 1
    log(f"Reparented {fixed} programmer_eye_* MIs to M_JakEye")
    return fixed


# ---------------------------------------------------------------------------
# Step 6.4: Warpgate outer edges, Light beams, Misty e-white, Dark Eco & Sprites
# ---------------------------------------------------------------------------
def fix_warpgate_outer_edges(opaque_mat: unreal.MaterialInterface) -> None:
    ring_tex = eal.load_asset("/Game/Sandover/Textures/HDRep/vil1-warpgate-ring")
    fixed_mis = 0

    wg_mesh = eal.load_asset("/Game/Authentic/training/training_visual/StaticMeshes/warpgate-geo_mb")
    if isinstance(wg_mesh, unreal.StaticMesh):
        mats = list(wg_mesh.get_editor_property("static_materials") or [])
        log(f"L_training warpgate-geo_mb has {len(mats)} material slots: {[str(m.material_slot_name) for m in mats]}")
        for sm in mats:
            mi = sm.material_interface
            if isinstance(mi, unreal.MaterialInstanceConstant):
                slot_low = str(sm.material_slot_name).lower()
                mi_low = mi.get_name().lower()
                tex = _extract_mi_diffuse(mi)
                if "warpgate-ring" in slot_low or "warpgate-ring" in mi_low:
                    if isinstance(ring_tex, unreal.Texture2D):
                        tex = ring_tex
                mi.set_editor_property("parent", opaque_mat)
                if tex is not None:
                    mel.set_material_instance_texture_parameter_value(mi, "BaseColorTex", tex)
                mel.set_material_instance_scalar_parameter_value(mi, "Roughness", 0.55)
                mel.update_material_instance(mi)
                eal.save_loaded_asset(mi)
                fixed_mis += 1

    # Also sweep any vil1-warpgate-ring or warpgate rim MIs across training_visual and village1_visual
    for dir_path in ("/Game/Authentic/training/training_visual", "/Game/Authentic/village1/village1_visual"):
        if not eal.does_directory_exist(dir_path):
            continue
        for ap in list(eal.list_assets(dir_path, recursive=True, include_folder=False) or []):
            low = ap.lower()
            if "warpgate-ring" not in low and "stonehenge" not in low:
                continue
            mi = eal.load_asset(ap.split(".")[0])
            if not isinstance(mi, unreal.MaterialInstanceConstant):
                continue
            tex = _extract_mi_diffuse(mi)
            if "warpgate-ring" in low and isinstance(ring_tex, unreal.Texture2D):
                tex = ring_tex
            mi.set_editor_property("parent", opaque_mat)
            if tex is not None:
                mel.set_material_instance_texture_parameter_value(mi, "BaseColorTex", tex)
            mel.update_material_instance(mi)
            eal.save_loaded_asset(mi)
            fixed_mis += 1
    log(f"Fixed {fixed_mis} warpgate/ring MIs -> opaque TwoSided M_JakWorldOpaque")


def build_soft_light_beam_and_fix_misty() -> unreal.Material:
    beam_mat = _recreate_material("/Game/Sandover", "M_JakSoftLightBeam")
    beam_mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_ADDITIVE)
    beam_mat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    beam_mat.set_editor_property("two_sided", True)

    tex_b = mel.create_material_expression(beam_mat, unreal.MaterialExpressionTextureSampleParameter2D, -700, -140)
    tex_b.set_editor_property("parameter_name", "BaseColorTex")
    tint_b = _vec_param(beam_mat, "Tint", (0.70, 0.80, 0.95, 1.0), -700, 80)
    alpha_sc = _scalar_param(beam_mat, "BeamAlpha", 0.14, -500, 220)
    soft_alpha = _depth_fade(beam_mat, _mul(beam_mat, tex_b, alpha_sc, -320, 220, a_out="A", b_out=""), 80.0, -140, 220)
    em = _mul(beam_mat, _mul(beam_mat, tex_b, tint_b, -420, -60, a_out="RGB", b_out=""), soft_alpha, -20, 0)
    _prop(em, unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    mel.recompile_material(beam_mat)
    eal.save_loaded_asset(beam_mat)

    reparented = 0
    for ap in list(eal.list_assets("/Game/Authentic", recursive=True, include_folder=False) or []):
        low = ap.lower()
        if not any(k in low for k in ("junb-white", "cit-white", "cit-pinkbeam")):
            continue
        mi = eal.load_asset(ap.split(".")[0])
        if not isinstance(mi, unreal.MaterialInstanceConstant):
            continue
        tex = _extract_mi_diffuse(mi)
        mi.set_editor_property("parent", beam_mat)
        if tex is not None:
            mel.set_material_instance_texture_parameter_value(mi, "BaseColorTex", tex)
        mel.set_material_instance_scalar_parameter_value(mi, "BeamAlpha", 0.12)
        mel.update_material_instance(mi)
        eal.save_loaded_asset(mi)
        reparented += 1

    # Also disable sky-overlapping e-white mesh in /Game/Maps/Levels/L_misty
    misty_map = "/Game/Maps/Levels/L_misty"
    hidden_ewhite = 0
    if eal.does_asset_exist(misty_map):
        level_sub.load_level(misty_map)
        for act in list(actor_sub.get_all_level_actors() or []):
            sm_comp = act.get_component_by_class(unreal.StaticMeshComponent)
            if not sm_comp:
                continue
            sm = sm_comp.get_editor_property("static_mesh")
            if not sm:
                continue
            spath = sm.get_path_name().lower()
            if "/misty_visual/staticmeshes/e-white" in spath or sm.get_name().lower() == "e-white":
                act.set_actor_hidden_in_game(True)
                sm_comp.set_cast_shadow(False)
                sm_comp.set_editor_property("affect_distance_field_lighting", False)
                hidden_ewhite += 1
                log(f"Hid L_misty e-white sky-beam actor: {act.get_actor_label()}")
            elif "darkeco-pool" in spath:
                act.set_actor_hidden_in_game(False)
                sm_comp.set_visibility(True, True)
                log(f"Verified L_misty darkeco-pool actor visible: {act.get_actor_label()}")
        if hidden_ewhite > 0:
            level_sub.save_current_level()
        # Reload neutral Entry map so level changes are flushed cleanly
        level_sub.load_level("/Engine/Maps/Entry")
    log(f"M_JakSoftLightBeam built, reparented={reparented}, hidden_misty_ewhite={hidden_ewhite}")
    return beam_mat


def fix_dark_eco_pool_and_sprites() -> list[unreal.Material]:
    # 1. Verify / rebuild M_JakDarkEcoAnim cleanly
    d_mat = _recreate_material("/Game/Sandover", "M_JakDarkEcoAnim")
    d_mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_OPAQUE)
    d_mat.set_editor_property("two_sided", True)
    d_mat.set_editor_property("used_with_skeletal_mesh", True)
    d_mat.set_editor_property("used_with_instanced_static_meshes", True)
    uv_d = mel.create_material_expression(d_mat, unreal.MaterialExpressionTextureCoordinate, -940, -120)
    tm_d = mel.create_material_expression(d_mat, unreal.MaterialExpressionTime, -940, 60)
    uv_d1 = _add(d_mat, uv_d, _mul(d_mat, tm_d, _const2(d_mat, 0.03, -0.04, -800, 120), -640, 60), -480, -80)
    tex_d = mel.create_material_expression(d_mat, unreal.MaterialExpressionTextureSampleParameter2D, -320, -120)
    tex_d.set_editor_property("parameter_name", "BaseColorTex")
    _link(uv_d1, tex_d, "UVs")
    bc_d = _mul(d_mat, tex_d, _vec_param(d_mat, "Tint", (0.75, 0.22, 1.0, 1.0), -320, -280), -100, -140, a_out="RGB", b_out="")
    _prop(bc_d, unreal.MaterialProperty.MP_BASE_COLOR)
    _prop(_mul(d_mat, bc_d, _const3(d_mat, (0.65, 0.28, 0.95), -320, 160), -100, 140), unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    _prop(_scalar_param(d_mat, "Roughness", 0.28, -100, 260), unreal.MaterialProperty.MP_ROUGHNESS)
    mel.recompile_material(d_mat)
    eal.save_loaded_asset(d_mat)

    pool_mi = eal.load_asset("/Game/MercActors/water-anim-misty-dark-eco-pool/water-anim-misty-dark-eco-pool/Materials/mis-darkecowater-envmap")
    pool_tex = eal.load_asset("/Game/MercActors/water-anim-misty-dark-eco-pool/water-anim-misty-dark-eco-pool/Textures/mis-darkecowater")
    if isinstance(pool_mi, unreal.MaterialInstanceConstant):
        pool_mi.set_editor_property("parent", d_mat)
        if isinstance(pool_tex, unreal.Texture2D):
            mel.set_material_instance_texture_parameter_value(pool_mi, "BaseColorTex", pool_tex)
        mel.set_material_instance_vector_parameter_value(pool_mi, "Tint", unreal.LinearColor(0.75, 0.22, 1.0, 1.0))
        mel.update_material_instance(pool_mi)
        eal.save_loaded_asset(pool_mi)
        log("Wired Misty Dark Eco pool MI -> M_JakDarkEcoAnim")

    # 2. Rebuild M_JakSpriteAlpha (DepthFade=32cm, boost=0.85) & M_JakSpriteAdditive (DepthFade=25cm, boost=1.20)
    atlas_tex = eal.load_asset("/Game/Sandover/Textures/T_JakEffectsAtlas")
    if not isinstance(atlas_tex, unreal.Texture2D):
        raise RuntimeError("Missing /Game/Sandover/Textures/T_JakEffectsAtlas")

    def _build_sprite(name: str, blend_mode, boost: float, fade_cm: float, alpha_pow: float | None) -> unreal.Material:
        mat = _recreate_material("/Game/Sandover", name)
        mat.set_editor_property("blend_mode", blend_mode)
        mat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
        mat.set_editor_property("two_sided", True)
        mat.set_editor_property("used_with_instanced_static_meshes", True)

        c_r = _cust(mat, 0, 1.0, -1100, -320)
        c_g = _cust(mat, 1, 1.0, -1100, -240)
        c_b = _cust(mat, 2, 1.0, -1100, -160)
        c_a = _cust(mat, 3, 1.0, -1100, -80)
        c_cell = _cust(mat, 4, 0.0, -1100, 100)
        tint_rgb = _app3(mat, c_r, c_g, c_b, -780, -240)

        cell_safe = _add(mat, c_cell, _scalar(mat, 0.05, -1100, 180), -940, 120)
        fmod_n = mel.create_material_expression(mat, unreal.MaterialExpressionFmod, -780, 40)
        _link(cell_safe, fmod_n, "A")
        _link(_scalar(mat, 8.0, -940, 20), fmod_n, "B")
        col = mel.create_material_expression(mat, unreal.MaterialExpressionFloor, -620, 40)
        _link(fmod_n, col, "")
        div_row = _div(mat, cell_safe, _scalar(mat, 8.0, -940, 260), -780, 180)
        row = mel.create_material_expression(mat, unreal.MaterialExpressionFloor, -620, 180)
        _link(div_row, row, "")
        col_row = _app2(mat, col, row, -460, 110)

        uv_raw = mel.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate, -940, 360)
        uv_inset = _lerp(mat, _const2(mat, 0.025, 0.025, -940, 450), _const2(mat, 0.975, 0.975, -940, 530), uv_raw, -680, 400)
        atlas_uv = _mul(mat, _add(mat, col_row, uv_inset, -320, 240), _const2(mat, 1.0 / 8.0, 1.0 / 6.0, -460, 340), -160, 240)

        tex_n = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSample, 40, 80)
        tex_n.set_editor_property("texture", atlas_tex)
        if hasattr(unreal, "SamplerSourceMode"):
            tex_n.set_editor_property("sampler_source", unreal.SamplerSourceMode.SSM_CLAMP_WORLD_GROUP_SETTINGS)
        _link(atlas_uv, tex_n, "UVs")

        colored_rgb = _mul(mat, _mul(mat, tex_n, _scalar(mat, boost, -120, -100), 260, -60, a_out="RGB", b_out=""), tint_rgb, 460, -140)
        alpha_mul = _mul(mat, tex_n, c_a, 260, 160, a_out="A", b_out="")
        if alpha_pow is not None:
            alpha_clamped = _clamp(mat, alpha_mul, 0.0, 1.0, 400, 160)
            alpha_shaped = _pow(mat, alpha_clamped, alpha_pow, 520, 160)
            soft_a = _depth_fade(mat, alpha_shaped, fade_cm, 680, 160)
            _prop(colored_rgb, unreal.MaterialProperty.MP_EMISSIVE_COLOR)
            _prop(soft_a, unreal.MaterialProperty.MP_OPACITY)
        else:
            # Additive blends via color intensity * scalar DepthFade(alpha)
            soft_a = _depth_fade(mat, alpha_mul, fade_cm, 460, 160)
            final_em = _mul(mat, colored_rgb, soft_a, 660, 20)
            _prop(final_em, unreal.MaterialProperty.MP_EMISSIVE_COLOR)
        mel.recompile_material(mat)
        eal.save_loaded_asset(mat)
        return mat

    m_alp = _build_sprite("M_JakSpriteAlpha", unreal.BlendMode.BLEND_TRANSLUCENT, boost=0.85, fade_cm=32.0, alpha_pow=1.15)
    m_add = _build_sprite("M_JakSpriteAdditive", unreal.BlendMode.BLEND_ADDITIVE, boost=1.20, fade_cm=25.0, alpha_pow=None)
    log("Rebuilt M_JakSpriteAlpha (DepthFade=32cm, boost=0.85) & M_JakSpriteAdditive (DepthFade=25cm, boost=1.20)")
    return [d_mat, m_alp, m_add]


_WATCH_HANDLE = None


def _start_shader_compile_watcher(mats: list[unreal.Material], timeout_sec: float = 150.0) -> None:
    global _WATCH_HANDLE
    if not hasattr(unreal, "register_slate_post_tick_callback"):
        log("WARNING: register_slate_post_tick_callback unavailable")
        return

    for m in mats:
        stats = mel.get_statistics(m)
        if stats.num_pixel_shader_instructions == 0:
            mel.recompile_material(m)

    state = {"start": time.monotonic(), "last_poll": 0.0, "compiled": set(), "done": False}

    def _on_tick(_dt: float) -> None:
        global _WATCH_HANDLE
        if state["done"]:
            return
        now = time.monotonic()
        if (now - state["last_poll"]) < 1.0:
            return
        state["last_poll"] = now

        for m in mats:
            mname = m.get_name()
            if mname in state["compiled"]:
                continue
            try:
                stats = mel.get_statistics(m)
            except Exception as exc:
                state["compiled"].add(mname)
                log(f"[ShaderCheck] {mname}: note={exc}")
                continue
            if stats.num_pixel_shader_instructions > 0:
                state["compiled"].add(mname)
                log(f"[ShaderCheck] {mname}: vs={stats.num_vertex_shader_instructions} ps={stats.num_pixel_shader_instructions}")

        if len(state["compiled"]) < len(mats) and (now - state["start"]) < timeout_sec:
            return

        state["done"] = True
        if _WATCH_HANDLE is not None and hasattr(unreal, "unregister_slate_post_tick_callback"):
            unreal.unregister_slate_post_tick_callback(_WATCH_HANDLE)
            _WATCH_HANDLE = None

        if len(state["compiled"]) < len(mats):
            for m in mats:
                stats = mel.get_statistics(m)
                log(f"[ShaderCheck] TIMEOUT {m.get_name()}: vs={stats.num_vertex_shader_instructions} ps={stats.num_pixel_shader_instructions}")

        for m in mats:
            eal.save_loaded_asset(m)
        unreal.EditorLoadingAndSavingUtils.save_dirty_packages(False, True)
        log("Playtest fixes UE script complete -> quitting editor cleanly.")
        if os.environ.get("JAK_QUIT_EDITOR", "1") != "0":
            unreal.SystemLibrary.quit_editor()

    _WATCH_HANDLE = unreal.register_slate_post_tick_callback(_on_tick)


def main() -> None:
    opaque_mat = eal.load_asset("/Game/Sandover/M_JakWorldOpaque")
    if not isinstance(opaque_mat, unreal.Material):
        raise RuntimeError("Missing /Game/Sandover/M_JakWorldOpaque")

    # Ensure M_JakWorldOpaque, M_Daxter_Undercoat, and M_Daxter_FurShell support SkeletalMesh + MorphTargets
    mats_to_watch_extra = []
    for extra_mat in (
        opaque_mat,
        eal.load_asset("/Game/Characters/Daxter/Materials/M_Daxter_Undercoat"),
        eal.load_asset("/Game/Characters/Daxter/Materials/M_Daxter_FurShell"),
    ):
        if isinstance(extra_mat, unreal.Material):
            changed = False
            if not extra_mat.get_editor_property("used_with_skeletal_mesh"):
                extra_mat.set_editor_property("used_with_skeletal_mesh", True)
                changed = True
            if not extra_mat.get_editor_property("used_with_morph_targets"):
                extra_mat.set_editor_property("used_with_morph_targets", True)
                changed = True
            if changed:
                mel.recompile_material(extra_mat)
                eal.save_loaded_asset(extra_mat)
                mats_to_watch_extra.append(extra_mat)
                log(f"Enabled used_with_morph_targets on {extra_mat.get_path_name()}")

    # 1. Import morph & character GLBs cleanly
    jak_og_root, _ = import_glb(RAW_DIR / "Characters" / "eichar_og_morphs_ue.glb", "/Game/Characters/AuthenticJak", delete_subdir="/Game/Characters/AuthenticJak/eichar_ue")
    dax_og_root, _ = import_glb(RAW_DIR / "Characters" / "sidekick_og_morphs_ue.glb", "/Game/Characters/AuthenticDaxter", delete_subdir="/Game/Characters/AuthenticDaxter/sidekick_ue")
    jak_up_root, _ = import_glb(RAW_DIR / "Characters" / "eichar_upgraded_ue.glb", "/Game/Characters/Jak", delete_subdir="/Game/Characters/Jak/eichar_upgraded_ue")
    dax_up_root, _ = import_glb(RAW_DIR / "Characters" / "sidekick_upgraded_ue.glb", "/Game/Characters/Daxter", delete_subdir="/Game/Characters/Daxter/sidekick_upgraded_ue")
    babak_root, _ = import_glb(RAW_DIR / "Characters" / "babak_v2_ue.glb", "/Game/Characters/Babak", force_clean_dir=False, expect_morphs=False)

    npc_roots = []
    for npc in ("sage", "assistant", "mayor", "sculptor", "explorer", "farmer", "fisher"):
        r, _ = import_glb(RAW_DIR / "NPCs" / f"{npc}_morphs_ue.glb", f"/Game/NPCs/{npc}", force_clean_dir=False)
        npc_roots.append(r)

    # Check MercActors (sidekick-human, evilbro, evilsis) morph targets & disable Nanite on Misty pool
    for merc in ("sidekick-human", "evilbro", "evilsis"):
        sk_path = f"/Game/MercActors/{merc}/{merc}/SkeletalMeshes/{merc}"
        sk = eal.load_asset(sk_path)
        mts = list(sk.get_editor_property("morph_targets") or []) if isinstance(sk, unreal.SkeletalMesh) else []
        log(f"Existing MercActor {merc}: sk={sk is not None} morphs={len(mts)}")
        if (not isinstance(sk, unreal.SkeletalMesh) or len(mts) == 0) and (RAW_DIR / "MercActors" / f"{merc}.glb").exists():
            import_glb(RAW_DIR / "MercActors" / f"{merc}.glb", f"/Game/MercActors/{merc}", force_clean_dir=True)

    _disable_nanite_under("/Game/MercActors/water-anim-misty-dark-eco-pool")

    # 2. Wire materials (ONLY sidekick_upgraded_ue gets fur shells; characters & NPCs get full PS2 VertexColor shader M_JakCharacter)
    char_mat = build_character_material()
    wire_upgraded_daxter_fur(dax_up_root, opaque_mat)
    reparent_non_eye_mis_opaque(jak_og_root, char_mat)
    reparent_non_eye_mis_opaque(dax_og_root, char_mat)
    reparent_non_eye_mis_opaque(jak_up_root, char_mat)
    for nr in npc_roots:
        reparent_non_eye_mis_opaque(nr, char_mat)
    for opening_merc in ("/Game/MercActors/sidekick-human", "/Game/MercActors/evilbro", "/Game/MercActors/evilsis"):
        reparent_non_eye_mis_opaque(opening_merc, char_mat)
    # Keep babak_v2_ue PBR GLTF materials intact (check its slots if needed) or ensure non-Nanite

    # 3. Eye Atlas shader + programmer_eye_* reparenting
    eye_mat = build_eye_material_with_uv_rect()
    reparent_all_programmer_eyes(eye_mat)

    # 4. Warpgate edges, Misty god-ray beam hide, Dark Eco pool, Sprites
    fix_warpgate_outer_edges(opaque_mat)
    beam_mat = build_soft_light_beam_and_fix_misty()
    other_mats = fix_dark_eco_pool_and_sprites()

    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
    log("Saved dirty packages; awaiting GPU shader compilation...")
    _start_shader_compile_watcher([char_mat, eye_mat, beam_mat] + other_mats + mats_to_watch_extra, timeout_sec=150.0)


if __name__ == "__main__":
    import traceback
    try:
        main()
    except Exception:
        log("FATAL EXCEPTION:\n" + traceback.format_exc())
        if os.environ.get("JAK_QUIT_EDITOR", "1") != "0":
            unreal.SystemLibrary.quit_editor()
        raise
