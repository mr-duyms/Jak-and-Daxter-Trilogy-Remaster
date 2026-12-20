"""Import & wire all staged CharacterHybrid 4-view projected PBR textures into UE 5.9.

Scans `JakHybridUE/RawAssets/Textures/CharacterHybrid/<char_id>/` for ANY registered
character, NPC, Human Daxter, boss, or mob in `character_nano_pipeline.CHARACTER_REGISTRY`
with staged `T_<Name>_Hybrid_{BC,N,R,M}.png` sets, reimports each GLB cleanly preserving
morph targets + UV0/UV1/UV2, builds SM6-clean `/Game/Sandover/M_JakCharacter_HybridPBR`
(UV1) and `M_JakCharacter_HybridPBR_UV2` (UV2), wires all non-eye material instances,
and preserves live `/Game/Sandover/M_JakEye` (8x5 EyeAtlas).

Run standalone via active-RHI UnrealEditor.exe (NO -unattended):
  UnrealEditor.exe JakHybridUE/JakHybridUE.uproject /Engine/Maps/Entry -ExecCmds="py .../tools/wire_hybrid_character_pbr_ue.py" -nop4 -nosplash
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
import character_nano_pipeline as cnp  # noqa: E402
import trilogy_character_pipeline as tcp  # noqa: E402

RAW_DIR = REPO_ROOT / "JakHybridUE" / "RawAssets"
HYBRID_TEX_ROOT = RAW_DIR / "Textures" / "CharacterHybrid"

eal = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary
asset_tools = unreal.AssetToolsHelpers.get_asset_tools()

_DAXTER_SKIP_SUBSTRS = (
    "programmer_eye",
    "daxter_furshell__",
    "sk-solidorangefur",
    "sk-orange2yellowfur",
    "sk-yellowfurnew",
    "sk-ear",
    "sk-bodyfur",
    "sk-armfur",
    "sk-finger",
)


def _import_pbr_tex(png_path: Path, dest_dir: str, dest_name: str, kind: str) -> unreal.Texture2D:
    if not png_path.is_file():
        raise FileNotFoundError(f"Missing hybrid PBR texture: {png_path}")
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
    if not isinstance(tex, unreal.Texture2D):
        raise RuntimeError(f"Failed to import Texture2D: {dest_dir}/{dest_name}")

    if kind == "n":
        tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_NORMALMAP)
        tex.set_editor_property("srgb", False)
        tex.set_editor_property("flip_green_channel", True)
    elif kind in ("r", "m"):
        tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_GRAYSCALE)
        tex.set_editor_property("srgb", False)
    else:
        tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_DEFAULT)
        tex.set_editor_property("srgb", True)

    tex.set_editor_property("never_stream", True)
    eal.save_loaded_asset(tex)
    return tex


def _build_jak_v15_hair_material(
    hair_bc_tex: unreal.Texture2D,
    hair_n_tex: unreal.Texture2D,
    hair_r_tex: unreal.Texture2D,
) -> unreal.Material:
    """Build SM6-clean /Game/Characters/Jak/Materials/M_JakV15_Hair (UV0 base * VertexColor + strand N/R)."""
    pkg = "/Game/Characters/Jak/Materials"
    eal.make_directory(pkg)
    mat_name = "M_JakV15_Hair"
    mat_path = f"{pkg}/{mat_name}"
    mat = (
        eal.load_asset(mat_path)
        if eal.does_asset_exist(mat_path)
        else asset_tools.create_asset(mat_name, pkg, unreal.Material, unreal.MaterialFactoryNew())
    )
    mel.delete_all_material_expressions(mat)
    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_OPAQUE)
    mat.set_editor_property("two_sided", True)
    mat.set_editor_property("used_with_skeletal_mesh", True)
    mat.set_editor_property("used_with_morph_targets", True)

    uv0 = mel.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate, -1100, -120)
    uv0.set_editor_property("coordinate_index", 0)

    t_bc = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D, -760, -280)
    t_bc.set_editor_property("parameter_name", "BaseColorTex")
    t_bc.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
    t_bc.set_editor_property("texture", hair_bc_tex)
    pf._link(uv0, t_bc, "UVs")

    vcol = mel.create_material_expression(mat, unreal.MaterialExpressionVertexColor, -760, -80)
    bc_vcol = pf._mul(mat, t_bc, vcol, -480, -200, a_out="", b_out="")
    tint = pf._vec_param(mat, "Tint", (1.12, 1.06, 0.96, 1.0), -760, -480)
    bc_out = pf._mul(mat, bc_vcol, tint, -240, -240, a_out="", b_out="")

    eco_tint = pf._vec_param(mat, "EcoEmissiveTint", (0.0, 0.0, 0.0, 1.0), -760, -680)
    eco_str = pf._scalar_param(mat, "EcoEmissiveStrength", 0.0, -760, -560)
    eco_em = pf._mul(mat, eco_tint, eco_str, -340, -620)

    t_n = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D, -760, 140)
    t_n.set_editor_property("parameter_name", "NormalTex")
    t_n.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)
    t_n.set_editor_property("texture", hair_n_tex)
    pf._link(uv0, t_n, "UVs")

    t_r = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D, -760, 380)
    t_r.set_editor_property("parameter_name", "RoughnessTex")
    t_r.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_GRAYSCALE)
    t_r.set_editor_property("texture", hair_r_tex)
    pf._link(uv0, t_r, "UVs")
    r_out = pf._lerp(mat, pf._scalar(mat, 0.50, -520, 320), pf._scalar(mat, 0.76, -520, 420), t_r, -300, 380)

    pf._prop(bc_out, unreal.MaterialProperty.MP_BASE_COLOR)
    pf._prop(eco_em, unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    pf._prop(t_n, unreal.MaterialProperty.MP_NORMAL)
    pf._prop(r_out, unreal.MaterialProperty.MP_ROUGHNESS)
    pf._prop(pf._scalar(mat, 0.45, -240, 500), unreal.MaterialProperty.MP_SPECULAR)
    pf._prop(pf._scalar(mat, 0.0, -240, 580), unreal.MaterialProperty.MP_METALLIC)

    mel.recompile_material(mat)
    eal.save_loaded_asset(mat)
    pf.log(f"Built {mat_path} (UV0 hair * VertexColor + strand N/R)")
    return mat


def _build_hybrid_master_material(
    mat_name: str,
    uv_index: int,
    default_textures: dict[str, unreal.Texture2D] | None = None,
) -> unreal.Material:
    mat = pf._recreate_material("/Game/Sandover", mat_name)
    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_OPAQUE)
    mat.set_editor_property("two_sided", True)
    mat.set_editor_property("used_with_skeletal_mesh", True)
    mat.set_editor_property("used_with_morph_targets", True)
    mat.set_editor_property("used_with_instanced_static_meshes", True)

    uv = mel.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate, -1100, 0)
    uv.set_editor_property("coordinate_index", int(uv_index))

    def _tex_param(param_name: str, sampler_type, y: int, key: str):
        node = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D, -720, y)
        node.set_editor_property("parameter_name", param_name)
        node.set_editor_property("sampler_type", sampler_type)
        if default_textures and key in default_textures:
            node.set_editor_property("texture", default_textures[key])
        pf._link(uv, node, "UVs")
        return node

    t_bc = _tex_param("BaseColorTex", unreal.MaterialSamplerType.SAMPLERTYPE_COLOR, -320, "bc")
    t_dark = _tex_param("DarkBaseColorTex", unreal.MaterialSamplerType.SAMPLERTYPE_COLOR, -180, "bc")
    dark_alpha = pf._clamp(mat, pf._scalar_param(mat, "DarkMorphAlpha", 0.0, -720, -40), 0.0, 1.0, -520, -40)
    bc_dark = pf._lerp(mat, t_bc, t_dark, dark_alpha, -460, -240)

    t_light = _tex_param("LightBaseColorTex", unreal.MaterialSamplerType.SAMPLERTYPE_COLOR, 40, "bc")
    light_alpha = pf._clamp(mat, pf._scalar_param(mat, "LightMorphAlpha", 0.0, -720, 160), 0.0, 1.0, -520, 160)
    bc_eco = pf._lerp(mat, bc_dark, t_light, light_alpha, -360, -140)

    tint = pf._vec_param(mat, "Tint", (1.0, 1.0, 1.0, 1.0), -720, -520)
    bc_out = pf._mul(mat, bc_eco, tint, -200, -300, a_out="", b_out="")

    eco_tint = pf._vec_param(mat, "EcoEmissiveTint", (0.0, 0.0, 0.0, 1.0), -720, -700)
    eco_str = pf._scalar_param(mat, "EcoEmissiveStrength", 0.0, -720, -580)
    eco_em = pf._mul(mat, eco_tint, eco_str, -320, -640)

    t_n = _tex_param("NormalTex", unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL, 280, "n")
    t_r = _tex_param("RoughnessTex", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_GRAYSCALE, 480, "r")
    t_m = _tex_param("MetallicTex", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_GRAYSCALE, 680, "m")

    pf._prop(bc_out, unreal.MaterialProperty.MP_BASE_COLOR)
    pf._prop(eco_em, unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    pf._prop(t_n, unreal.MaterialProperty.MP_NORMAL)
    pf._prop(t_r, unreal.MaterialProperty.MP_ROUGHNESS, src_out="R")
    pf._prop(t_m, unreal.MaterialProperty.MP_METALLIC, src_out="R")
    pf._prop(pf._scalar(mat, 0.45, -380, 760), unreal.MaterialProperty.MP_SPECULAR)

    mel.recompile_material(mat)
    eal.save_loaded_asset(mat)
    pf.log(f"Built /Game/Sandover/{mat_name} (UV{uv_index} Hybrid PBR)")
    return mat


def _build_daxter_undercoat_material(
    mat_name: str,
    uv_index: int,
    default_textures: dict[str, unreal.Texture2D],
    include_roughness: bool = False,
) -> unreal.Material:
    """Build SM6-clean Daxter undercoat (fixes NULL NormalTex default in legacy M_Daxter_Undercoat)."""
    pkg = "/Game/Characters/Daxter/Materials"
    eal.make_directory(pkg)
    mat_path = f"{pkg}/{mat_name}"
    mat = (
        eal.load_asset(mat_path)
        if eal.does_asset_exist(mat_path)
        else asset_tools.create_asset(mat_name, pkg, unreal.Material, unreal.MaterialFactoryNew())
    )
    mel.delete_all_material_expressions(mat)
    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_OPAQUE)
    mat.set_editor_property("two_sided", False)
    mat.set_editor_property("used_with_skeletal_mesh", True)
    mat.set_editor_property("used_with_morph_targets", True)

    uv = mel.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate, -1100, -160)
    uv.set_editor_property("coordinate_index", int(uv_index))

    bc = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D, -820, -240)
    bc.set_editor_property("parameter_name", "BaseColorTex")
    bc.set_editor_property("group", "JakFur")
    bc.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
    bc.set_editor_property("texture", default_textures["bc"])
    pf._link(uv, bc, "UVs")

    rim_col = pf._mul(mat, bc, pf._const3(mat, (1.26, 1.05, 0.80), -700, -60), -460, -140)
    fres = mel.create_material_expression(mat, unreal.MaterialExpressionFresnel, -780, -400)
    fres.set_editor_property("exponent", 3.0)
    fres.set_editor_property("base_reflect_fraction", 0.04)
    rim_alpha = pf._mul(mat, fres, pf._scalar(mat, 0.28, -640, -320), -460, -340)
    col_final = pf._lerp(mat, bc, rim_col, rim_alpha, -220, -220)

    nrm = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D, -820, 120)
    nrm.set_editor_property("parameter_name", "NormalTex")
    nrm.set_editor_property("group", "JakFur")
    nrm.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)
    nrm.set_editor_property("texture", default_textures["n"])
    pf._link(uv, nrm, "UVs")

    pf._prop(col_final, unreal.MaterialProperty.MP_BASE_COLOR)
    pf._prop(nrm, unreal.MaterialProperty.MP_NORMAL)
    if include_roughness:
        rgh = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D, -820, 360)
        rgh.set_editor_property("parameter_name", "RoughnessTex")
        rgh.set_editor_property("group", "JakFur")
        rgh.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_GRAYSCALE)
        rgh.set_editor_property("texture", default_textures["r"])
        pf._link(uv, rgh, "UVs")
        pf._prop(rgh, unreal.MaterialProperty.MP_ROUGHNESS, src_out="R")
    else:
        pf._prop(pf._scalar(mat, 0.88, -220, 180), unreal.MaterialProperty.MP_ROUGHNESS)
    pf._prop(pf._scalar(mat, 0.14, -220, 260), unreal.MaterialProperty.MP_SPECULAR)
    pf._prop(pf._scalar(mat, 0.0, -220, 340), unreal.MaterialProperty.MP_METALLIC)

    mel.recompile_material(mat)
    eal.save_loaded_asset(mat)
    pf.log(f"Built {mat_path} (UV{uv_index} Daxter Undercoat)")
    return mat


def _build_daxter_furshell_hybrid_material(default_textures: dict[str, unreal.Texture2D]) -> unreal.Material:
    """Build M_Daxter_FurShell_Hybrid: UV2 BaseColor + UV1.r shell height + UV0 StrandNoiseTex + wind sway."""
    pkg = "/Game/Characters/Daxter/Materials"
    eal.make_directory(pkg)
    mat_name = "M_Daxter_FurShell_Hybrid"
    mat_path = f"{pkg}/{mat_name}"
    mat = (
        eal.load_asset(mat_path)
        if eal.does_asset_exist(mat_path)
        else asset_tools.create_asset(mat_name, pkg, unreal.Material, unreal.MaterialFactoryNew())
    )
    mel.delete_all_material_expressions(mat)
    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_MASKED)
    mat.set_editor_property("two_sided", False)
    mat.set_editor_property("opacity_mask_clip_value", 0.08)
    mat.set_editor_property("used_with_skeletal_mesh", True)
    mat.set_editor_property("used_with_morph_targets", True)

    noise_tex = eal.load_asset("/Game/Characters/Daxter/Textures/T_JakFur_StrandNoise")
    if not isinstance(noise_tex, unreal.Texture2D):
        noise_tex = default_textures["r"]

    uv0 = mel.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate, -1380, -120)
    uv0.set_editor_property("coordinate_index", 0)
    uv1 = mel.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate, -1380, 260)
    uv1.set_editor_property("coordinate_index", 1)
    uv2 = mel.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate, -1380, -340)
    uv2.set_editor_property("coordinate_index", 2)

    h_raw = pf._mask(mat, uv1, "r", -1180, 260)
    h_clamp = mel.create_material_expression(mat, unreal.MaterialExpressionSaturate, -1000, 260)
    pf._link(h_raw, h_clamp, "")

    bc = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D, -960, -280)
    bc.set_editor_property("parameter_name", "BaseColorTex")
    bc.set_editor_property("group", "JakFur")
    bc.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
    bc.set_editor_property("texture", default_textures["bc"])
    pf._link(uv2, bc, "UVs")

    uv_fine = pf._mul(mat, uv0, pf._scalar(mat, 92.0, -1220, 40), -1100, -40)
    uv_med = pf._mul(mat, uv0, pf._scalar(mat, 38.0, -1220, 120), -1100, 120)

    n_fine = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D, -880, -40)
    n_fine.set_editor_property("parameter_name", "StrandNoiseTex")
    n_fine.set_editor_property("group", "JakFur")
    n_fine.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_GRAYSCALE)
    n_fine.set_editor_property("texture", noise_tex)
    pf._link(uv_fine, n_fine, "UVs")

    n_med = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D, -880, 140)
    n_med.set_editor_property("parameter_name", "StrandNoiseTex")
    n_med.set_editor_property("group", "JakFur")
    n_med.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_GRAYSCALE)
    n_med.set_editor_property("texture", noise_tex)
    pf._link(uv_med, n_med, "UVs")

    noise_mix = pf._add(
        mat,
        pf._mul(mat, n_fine, pf._scalar(mat, 0.75, -680, 20), -560, -40, a_out="R"),
        pf._mul(mat, n_med, pf._scalar(mat, 0.25, -680, 160), -560, 120, a_out="R"),
        -400, 40,
    )
    thresh = pf._mul(mat, h_clamp, pf._scalar(mat, 0.68, -840, 320), -620, 300)
    op_mask = mel.create_material_expression(mat, unreal.MaterialExpressionSubtract, -240, 120)
    pf._link(noise_mix, op_mask, "A")
    pf._link(thresh, op_mask, "B")

    root_shade = pf._lerp(mat, pf._scalar(mat, 0.62, -820, -420), pf._scalar(mat, 1.24, -820, -340), h_clamp, -580, -360)
    fur_lit = pf._mul(mat, bc, root_shade, -400, -260)

    fres = mel.create_material_expression(mat, unreal.MaterialExpressionFresnel, -780, -560)
    fres.set_editor_property("exponent", 3.0)
    rim_tint = pf._mul(
        mat,
        bc,
        pf._mul(mat, fres, pf._mul(mat, h_clamp, pf._scalar(mat, 0.42, -620, -480), -480, -520), -400, -520),
        -240, -440,
    )
    col_final = pf._add(mat, fur_lit, rim_tint, -120, -280)

    time_node = mel.create_material_expression(mat, unreal.MaterialExpressionTime, -1200, 500)
    wpos = mel.create_material_expression(mat, unreal.MaterialExpressionWorldPosition, -1200, 620)
    w_x = pf._mul(mat, pf._mask(mat, wpos, "r", -1020, 580), pf._scalar(mat, 0.025, -1020, 660), -880, 600)
    w_y = pf._mul(mat, pf._mask(mat, wpos, "g", -1020, 720), pf._scalar(mat, 0.022, -1020, 800), -880, 740)
    phase = pf._add(mat, pf._mul(mat, time_node, pf._scalar(mat, 0.65, -1020, 500), -880, 500), pf._add(mat, w_x, w_y, -740, 660), -620, 560)
    sine_wave = mel.create_material_expression(mat, unreal.MaterialExpressionSine, -480, 560)
    pf._link(phase, sine_wave, "")
    h_sq = pf._mul(mat, h_clamp, h_clamp, -820, 400)
    wpo_vec = pf._mul(
        mat,
        pf._mul(mat, sine_wave, h_sq, -340, 520),
        pf._const3(mat, (0.18, 0.18, 0.08), -340, 660),
        -180, 540,
    )

    pf._prop(col_final, unreal.MaterialProperty.MP_BASE_COLOR)
    pf._prop(op_mask, unreal.MaterialProperty.MP_OPACITY_MASK)
    pf._prop(pf._scalar(mat, 0.86, -180, 220), unreal.MaterialProperty.MP_ROUGHNESS)
    pf._prop(pf._scalar(mat, 0.16, -180, 290), unreal.MaterialProperty.MP_SPECULAR)
    pf._prop(pf._scalar(mat, 0.0, -180, 360), unreal.MaterialProperty.MP_METALLIC)
    pf._prop(wpo_vec, unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)

    mel.recompile_material(mat)
    eal.save_loaded_asset(mat)
    pf.log(f"Built {mat_path} (UV2 color + UV1 height + UV0 noise)")
    return mat


def _build_runtime_specs() -> list[dict]:
    specs = []
    for sp in cnp.CHARACTER_REGISTRY.values():
        specs.append(
            {
                "game": "jak1",
                "uid": sp.char_id,
                "char_id": sp.char_id,
                "glb_path": RAW_DIR / sp.glb_rel,
                "tex_dir": HYBRID_TEX_ROOT / sp.char_id,
                "ue_dest": cnp.char_ue_dest(sp),
                "mesh_subdir": cnp.char_mesh_subdir(sp),
                "tex_stem": cnp.char_tex_stem(sp),
                "eye_tex": sp.eye_tex,
                "eye_tex_right": "",
                "uv_idx": sp.uv_atlas_idx,
                "expected_morphs": sp.expected_morphs,
                "skip_substrs": _DAXTER_SKIP_SUBSTRS if sp.char_id == "daxter" else ("programmer_eye",),
                "eco_variant": "normal",
                "base_model_uid": "",
            }
        )
    for game in ("jak2", "jak3"):
        t_specs, t_extras = tcp.build_registry(game)
        t_tex_root = tcp.GAME_CFG[game]["hybrid_raw"]
        for cid, sp in t_specs.items():
            ex = t_extras[cid]
            stem_base = Path(sp.glb_rel).stem
            base_uid = f"{game}:{ex.model_key}" if ex.eco_variant in ("dark", "light") and ex.model_key in t_specs else ""
            specs.append(
                {
                    "game": game,
                    "uid": f"{game}:{cid}",
                    "char_id": cid,
                    "glb_path": RAW_DIR / sp.glb_rel,
                    "tex_dir": t_tex_root / cid,
                    "ue_dest": sp.ue_dest,
                    "mesh_subdir": f"{sp.ue_dest}/{stem_base}",
                    "tex_stem": sp.tex_stem,
                    "eye_tex": sp.eye_tex,
                    "eye_tex_right": ex.eye_tex_right,
                    "uv_idx": sp.uv_atlas_idx,
                    "expected_morphs": sp.expected_morphs,
                    "skip_substrs": ("programmer_eye",),
                    "eco_variant": ex.eco_variant,
                    "base_model_uid": base_uid,
                }
            )
    return specs


def _find_staged_specs() -> list[dict]:
    only_env = os.environ.get("JAK_HYBRID_CHARS", "").strip()
    only_set = {x.strip().lower() for x in only_env.split(",") if x.strip()} if only_env else None
    active = []
    for sp in _build_runtime_specs():
        if only_set is not None and sp["char_id"].lower() not in only_set and sp["uid"].lower() not in only_set:
            continue
        tdir = sp["tex_dir"]
        stem = sp["tex_stem"]
        req = [tdir / f"{stem}_{ch}.png" for ch in ("BC", "N", "R", "M")]
        if all(p.is_file() for p in req) and (sp["glb_path"].is_file() or sp["base_model_uid"]):
            active.append(sp)
    return active


def main(standalone: bool = True) -> list[unreal.Material]:
    active_specs = _find_staged_specs()
    if not active_specs:
        pf.log("[HybridWire] No staged CharacterHybrid texture sets found; skipping.")
        return []

    pf.log(f"[HybridWire] Found {len(active_specs)} staged Hybrid characters: {[s['uid'] for s in active_specs]}")

    # 1. Import textures first so master materials use properly typed default textures (no SM6 mismatch)
    imported_by_uid: dict[str, dict[str, unreal.Texture2D]] = {}
    eco_bc_by_base_uid: dict[str, dict[str, unreal.Texture2D]] = {}
    default_texs: dict[str, unreal.Texture2D] | None = None
    for sp in active_specs:
        uid = sp["uid"]
        stem = sp["tex_stem"]
        tdir = sp["tex_dir"]
        ue_tex_dir = f"{sp['ue_dest']}/Textures/HybridPBR"
        if sp["base_model_uid"] and sp["eco_variant"] in ("dark", "light"):
            bc_eco = _import_pbr_tex(tdir / f"{stem}_BC.png", ue_tex_dir, f"{stem}_BC", "bc")
            eco_bc_by_base_uid.setdefault(sp["base_model_uid"], {})[sp["eco_variant"]] = bc_eco
            continue
        texs = {
            "bc": _import_pbr_tex(tdir / f"{stem}_BC.png", ue_tex_dir, f"{stem}_BC", "bc"),
            "n": _import_pbr_tex(tdir / f"{stem}_N.png", ue_tex_dir, f"{stem}_N", "n"),
            "r": _import_pbr_tex(tdir / f"{stem}_R.png", ue_tex_dir, f"{stem}_R", "r"),
            "m": _import_pbr_tex(tdir / f"{stem}_M.png", ue_tex_dir, f"{stem}_M", "m"),
        }
        imported_by_uid[uid] = texs
        if default_texs is None:
            default_texs = texs

    # Fallback default_texs if someone only passed an eco variant without base
    if default_texs is None:
        any_bc = eal.load_asset("/Game/Characters/Jak/Textures/HybridPBR/T_Jak_Hybrid_BC")
        any_n = eal.load_asset("/Game/Characters/Jak/Textures/HybridPBR/T_Jak_Hybrid_N")
        any_r = eal.load_asset("/Game/Characters/Jak/Textures/HybridPBR/T_Jak_Hybrid_R")
        any_m = eal.load_asset("/Game/Characters/Jak/Textures/HybridPBR/T_Jak_Hybrid_M")
        if isinstance(any_bc, unreal.Texture2D):
            default_texs = {"bc": any_bc, "n": any_n, "r": any_r, "m": any_m}

    # 2. Build SM6-clean Hybrid PBR master materials + fix legacy M_Daxter_Undercoat NULL NormalTex
    m_uv1 = _build_hybrid_master_material("M_JakCharacter_HybridPBR", 1, default_texs)
    m_uv2 = _build_hybrid_master_material("M_JakCharacter_HybridPBR_UV2", 2, default_texs)
    m_dax_under_legacy = _build_daxter_undercoat_material("M_Daxter_Undercoat", 0, default_texs, include_roughness=False)
    m_dax_under_hyb = _build_daxter_undercoat_material("M_Daxter_Undercoat_Hybrid", 2, default_texs, include_roughness=True)
    m_dax_shell_hyb = _build_daxter_furshell_hybrid_material(default_texs)
    watch_mats = [m_uv1, m_uv2, m_dax_under_legacy, m_dax_under_hyb, m_dax_shell_hyb]
    noise_tex = eal.load_asset("/Game/Characters/Daxter/Textures/T_JakFur_StrandNoise")

    # 3. Reimport each staged character GLB cleanly (preserving UV1/UV2 + morph targets) and wire MIs
    scan_roots_by_uid: dict[str, tuple[dict, str]] = {}
    for sp in active_specs:
        if sp["base_model_uid"] and sp["eco_variant"] in ("dark", "light"):
            continue
        uid = sp["uid"]
        cid = sp["char_id"]
        texs = imported_by_uid[uid]
        if sp["expected_morphs"] == 0 and eal.does_directory_exist(sp["ue_dest"]):
            for stray in list(eal.list_assets(sp["ue_dest"], recursive=False, include_folder=False) or []):
                eal.delete_asset(stray.split(".")[0])
        scan_root, skels = pf.import_glb(
            sp["glb_path"],
            sp["ue_dest"],
            delete_subdir=sp["mesh_subdir"],
            force_clean_dir=False,
            expect_morphs=(sp["expected_morphs"] > 0),
        )
        scan_roots_by_uid[uid] = (sp, scan_root)
        ue_tex_dir = f"{sp['ue_dest']}/Textures/HybridPBR"
        if not eal.does_asset_exist(f"{ue_tex_dir}/{sp['tex_stem']}_BC"):
            tdir = sp["tex_dir"]
            stem = sp["tex_stem"]
            texs = {
                "bc": _import_pbr_tex(tdir / f"{stem}_BC.png", ue_tex_dir, f"{stem}_BC", "bc"),
                "n": _import_pbr_tex(tdir / f"{stem}_N.png", ue_tex_dir, f"{stem}_N", "n"),
                "r": _import_pbr_tex(tdir / f"{stem}_R.png", ue_tex_dir, f"{stem}_R", "r"),
                "m": _import_pbr_tex(tdir / f"{stem}_M.png", ue_tex_dir, f"{stem}_M", "m"),
            }

        for sk in skels:
            mts = list(sk.get_editor_property("morph_targets") or [])
            pf.log(f"[HybridWire:{cid}] SkeletalMesh {sk.get_path_name()} morph_targets={len(mts)}")
            if sp["expected_morphs"] > 0:
                if cid in ("jak", "daxter", "keira"):
                    if len(mts) != sp["expected_morphs"]:
                        raise RuntimeError(
                            f"[HybridWire:{cid}] Expected {sp['expected_morphs']} morph targets on {sk.get_name()}, got {len(mts)}"
                        )
                elif len(mts) == 0:
                    raise RuntimeError(
                        f"[HybridWire:{cid}] Expected >0 morph targets on {sk.get_name()} (glTF={sp['expected_morphs']}), got 0"
                    )

        parent_mat = m_uv2 if sp["uv_idx"] == 2 else m_uv1
        wired = 0
        wired_fur = 0
        wired_hw = 0
        wired_hair = 0
        hair_n_tex = None
        hair_r_tex = None
        m_jak_hair = None
        if cid == "jak":
            hp_n = sp["tex_dir"] / "T_V15_HairStrands_N.png"
            hp_r = sp["tex_dir"] / "T_V15_HairStrands_R.png"
            if hp_n.is_file() and hp_r.is_file():
                hair_n_tex = _import_pbr_tex(hp_n, ue_tex_dir, "T_V15_HairStrands_N", "n")
                hair_r_tex = _import_pbr_tex(hp_r, ue_tex_dir, "T_V15_HairStrands_R", "r")
        dax_fur_keys = (
            "sk-solidorangefur",
            "sk-orange2yellowfur",
            "sk-yellowfurnew",
            "sk-ear",
            "sk-bodyfur",
            "sk-armfur",
            "sk-finger",
        )
        for ap in list(eal.list_assets(scan_root, recursive=True, include_folder=False) or []):
            mi = eal.load_asset(ap.split(".")[0])
            if not isinstance(mi, unreal.MaterialInstanceConstant):
                continue
            low = mi.get_name().lower()
            if "programmer_eye" in low:
                continue
            if cid == "jak" and "m_v15_" in low:
                cur = mi.get_editor_property("parent")
                for _ in range(8):
                    if isinstance(cur, unreal.Material):
                        cur.set_editor_property("used_with_skeletal_mesh", True)
                        cur.set_editor_property("used_with_morph_targets", True)
                        mel.recompile_material(cur)
                        eal.save_loaded_asset(cur)
                        break
                    if isinstance(cur, unreal.MaterialInstance):
                        cur = cur.get_editor_property("parent")
                    else:
                        break
                mel.update_material_instance(mi)
                eal.save_loaded_asset(mi)
                wired_hw += 1
                pf.log(f"[HybridWire:jak] Preserved glTF hardware MI: {mi.get_name()}")
                continue
            if cid == "jak" and "streak-hair" in low and hair_n_tex is not None and hair_r_tex is not None:
                hair_bc_tex = None
                for tp in list(eal.list_assets(scan_root, recursive=True, include_folder=False) or []):
                    tlow = tp.lower()
                    if "streak-hair" in tlow and "strength" not in tlow:
                        cand = eal.load_asset(tp.split(".")[0])
                        if isinstance(cand, unreal.Texture2D):
                            hair_bc_tex = cand
                            break
                if hair_bc_tex is None:
                    hair_bc_tex = texs["bc"]
                if m_jak_hair is None:
                    m_jak_hair = _build_jak_v15_hair_material(hair_bc_tex, hair_n_tex, hair_r_tex)
                    watch_mats.append(m_jak_hair)
                mi.set_editor_property("parent", m_jak_hair)
                mel.set_material_instance_texture_parameter_value(mi, "BaseColorTex", hair_bc_tex)
                mel.set_material_instance_texture_parameter_value(mi, "NormalTex", hair_n_tex)
                mel.set_material_instance_texture_parameter_value(mi, "RoughnessTex", hair_r_tex)
                mel.set_material_instance_vector_parameter_value(mi, "Tint", unreal.LinearColor(1.12, 1.06, 0.96, 1.0))
                mel.set_material_instance_scalar_parameter_value(mi, "EcoEmissiveStrength", 0.0)
                mel.set_material_instance_vector_parameter_value(mi, "EcoEmissiveTint", unreal.LinearColor(0.0, 0.0, 0.0, 1.0))
                mel.update_material_instance(mi)
                eal.save_loaded_asset(mi)
                wired_hair += 1
                pf.log(f"[HybridWire:jak] Wired V15 hair MI '{mi.get_name()}' -> M_JakV15_Hair (bc={hair_bc_tex.get_name()})")
                continue
            if cid == "daxter":
                if "daxter_furshell__" in low:
                    mi.set_editor_property("parent", m_dax_shell_hyb)
                    mel.set_material_instance_texture_parameter_value(mi, "BaseColorTex", texs["bc"])
                    if isinstance(noise_tex, unreal.Texture2D):
                        mel.set_material_instance_texture_parameter_value(mi, "StrandNoiseTex", noise_tex)
                    mel.update_material_instance(mi)
                    eal.save_loaded_asset(mi)
                    wired_fur += 1
                    continue
                if any(fk in low for fk in dax_fur_keys):
                    mi.set_editor_property("parent", m_dax_under_hyb)
                    mel.set_material_instance_texture_parameter_value(mi, "BaseColorTex", texs["bc"])
                    mel.set_material_instance_texture_parameter_value(mi, "NormalTex", texs["n"])
                    mel.set_material_instance_texture_parameter_value(mi, "RoughnessTex", texs["r"])
                    mel.update_material_instance(mi)
                    eal.save_loaded_asset(mi)
                    wired_fur += 1
                    continue
            elif any(s in low for s in sp["skip_substrs"]):
                continue
            mi.set_editor_property("parent", parent_mat)
            mel.set_material_instance_texture_parameter_value(mi, "BaseColorTex", texs["bc"])
            eco_map = eco_bc_by_base_uid.get(uid, {})
            mel.set_material_instance_texture_parameter_value(mi, "DarkBaseColorTex", eco_map.get("dark", texs["bc"]))
            mel.set_material_instance_texture_parameter_value(mi, "LightBaseColorTex", eco_map.get("light", texs["bc"]))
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
            wired += 1
        pf.log(f"[HybridWire:{cid}] Wired {wired} PBR MIs + {wired_fur} fur MIs + {wired_hair} hair MIs + {wired_hw} hw MIs under {scan_root}")
        if wired + wired_fur + wired_hair + wired_hw == 0:
            raise RuntimeError(f"[HybridWire:{cid}] Expected >=1 MaterialInstanceConstant under {scan_root}, wired 0")

    # 4. Preserve live 8x5 EyeAtlas on all programmer_eye slots (legacy + all staged CharacterRegistry chars)
    eye_mat = eal.load_asset("/Game/Sandover/M_JakEye")
    if not isinstance(eye_mat, unreal.MaterialInterface):
        eye_mat = pf.build_eye_material_with_uv_rect()
    eye_count = pf.reparent_all_programmer_eyes(eye_mat)
    extra_eye_count = 0
    for uid, (sp, scan_root) in scan_roots_by_uid.items():
        def _load_or_import_eye(tex_fname: str):
            if not tex_fname:
                return None
            eye_stem = Path(tex_fname).stem
            ue_eye_path = f"/Game/Sandover/Textures/Eyes/{eye_stem}"
            tex_asset = eal.load_asset(ue_eye_path)
            if not isinstance(tex_asset, unreal.Texture2D):
                raw_eye = RAW_DIR / "Textures" / "Eyes" / tex_fname
                if raw_eye.is_file():
                    tex_asset = _import_pbr_tex(raw_eye, "/Game/Sandover/Textures/Eyes", eye_stem, "bc")
            return tex_asset if isinstance(tex_asset, unreal.Texture2D) else None

        eye_tex = _load_or_import_eye(sp.get("eye_tex", ""))
        if not isinstance(eye_tex, unreal.Texture2D):
            eye_tex = eal.load_asset("/Game/Sandover/Textures/Eyes/01_jak_eye")
        eye_tex_right = _load_or_import_eye(sp.get("eye_tex_right", ""))
        for ap in list(eal.list_assets(scan_root, recursive=True, include_folder=False) or []):
            mi = eal.load_asset(ap.split(".")[0])
            if not isinstance(mi, unreal.MaterialInstanceConstant):
                continue
            low_mi = mi.get_name().lower()
            if "programmer_eye" not in low_mi:
                continue
            if mi.get_editor_property("parent") != eye_mat:
                mi.set_editor_property("parent", eye_mat)
            chosen_eye = eye_tex_right if (isinstance(eye_tex_right, unreal.Texture2D) and "right" in low_mi) else eye_tex
            if isinstance(chosen_eye, unreal.Texture2D):
                mel.set_material_instance_texture_parameter_value(mi, "BaseColorTex", chosen_eye)
            mel.set_material_instance_vector_parameter_value(mi, "EyeUVRect", unreal.LinearColor(0.0, 0.0, 1.0, 1.0))
            mel.update_material_instance(mi)
            eal.save_loaded_asset(mi)
            extra_eye_count += 1
    pf.log(f"[HybridWire] Verified {eye_count} legacy + {extra_eye_count} active-staged programmer_eye MIs on M_JakEye")

    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
    if standalone:
        pf.log("[HybridWire] Saved assets; awaiting SM6 shader compilation...")
        pf._start_shader_compile_watcher(watch_mats, timeout_sec=150.0)
    return watch_mats


if __name__ == "__main__":
    try:
        main(standalone=True)
    except Exception:
        pf.log("FATAL EXCEPTION:\n" + traceback.format_exc())
        if os.environ.get("JAK_QUIT_EDITOR", "1") != "0":
            unreal.SystemLibrary.quit_editor()
        raise
