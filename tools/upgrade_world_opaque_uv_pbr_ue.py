"""Upgrade /Game/Sandover/M_JakWorldOpaque to true UV0-aligned 3D PBR + wire all batches & audit live levels.

Must be run via active-RHI UnrealEditor.exe (NEVER -NullRHI when rebuilding a master UMaterial):
  UnrealEditor.exe JakHybridUE.uproject /Engine/Maps/Entry -ExecCmds="py .../upgrade_world_opaque_uv_pbr_ue.py" -nop4 -nosplash
"""
from __future__ import annotations

import math
import os
import sys
import time
from pathlib import Path

import unreal

REPO_ROOT = Path(__file__).resolve().parents[1]
PROOF_SHOT_PATH = REPO_ROOT / "logs" / "pom_proof_cliff.png"

TOOLS_DIR = Path(__file__).resolve().parent
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

import apply_playtest_fixes_ue as pf  # noqa: E402
import wire_upscaled_hero_textures  # noqa: E402
import wire_user_upscaled_batch  # noqa: E402
import wire_area1_surfaces  # noqa: E402

eal = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary

OPAQUE_MAT_PATH = "/Game/Sandover/M_JakWorldOpaque"
LIVE_LEVELS = (
    "/Game/Maps/Levels/L_village1",
    "/Game/Maps/Levels/L_beach",
    "/Game/Maps/Levels/L_training",
    "/Game/Maps/Levels/L_jungle",
)


def _abs(mat, src, x: int, y: int):
    n = mel.create_material_expression(mat, unreal.MaterialExpressionAbs, x, y)
    pf._link(src, n, "")
    return n


def _clamp(mat, src, mn: float, mx: float, x: int, y: int, src_out: str = ""):
    n = mel.create_material_expression(mat, unreal.MaterialExpressionClamp, x, y)
    n.set_editor_property("min_default", float(mn))
    n.set_editor_property("max_default", float(mx))
    pf._link(src, n, "", src_out=src_out)
    return n


def _pow(mat, base, exp_val: float, x: int, y: int, base_out: str = ""):
    n = mel.create_material_expression(mat, unreal.MaterialExpressionPower, x, y)
    n.set_editor_property("const_exponent", float(exp_val))
    pf._link(base, n, "Base", src_out=base_out)
    return n


def _sub(mat, a, b, x: int, y: int, a_out: str = "", b_out: str = ""):
    n = mel.create_material_expression(mat, unreal.MaterialExpressionSubtract, x, y)
    pf._link(a, n, "A", src_out=a_out)
    pf._link(b, n, "B", src_out=b_out)
    return n


def _normalize(mat, src, x: int, y: int):
    n = mel.create_material_expression(mat, unreal.MaterialExpressionNormalize, x, y)
    pf._link(src, n, "")
    return n


def _tex_param(
    mat,
    name: str,
    default_tex: unreal.Texture2D | None,
    uv_expr,
    x: int,
    y: int,
    sampler_type,
):
    n = mel.create_material_expression(
        mat, unreal.MaterialExpressionTextureSampleParameter2D, x, y
    )
    n.set_editor_property("parameter_name", name)
    if default_tex is not None:
        n.set_editor_property("texture", default_tex)
    n.set_editor_property("sampler_type", sampler_type)
    if hasattr(unreal, "SamplerSourceMode"):
        n.set_editor_property(
            "sampler_source", unreal.SamplerSourceMode.SSM_WRAP_WORLD_GROUP_SETTINGS
        )
    if uv_expr is not None:
        pf._link(uv_expr, n, "UVs")
    return n


def _load_tex_fallback(*paths: str) -> unreal.Texture2D | None:
    for p in paths:
        if eal.does_asset_exist(p):
            obj = eal.load_asset(p)
            if isinstance(obj, unreal.Texture2D):
                return obj
    return None


def upgrade_world_opaque_material() -> unreal.Material:
    opaque = eal.load_asset(OPAQUE_MAT_PATH)
    if not isinstance(opaque, unreal.Material):
        raise RuntimeError(f"Missing material: {OPAQUE_MAT_PATH}")

    existing_sp = {
        str(n): float(mel.get_material_default_scalar_parameter_value(opaque, n))
        for n in mel.get_scalar_parameter_names(opaque)
    }
    existing_vp = {
        str(n): mel.get_material_default_vector_parameter_value(opaque, n)
        for n in mel.get_vector_parameter_names(opaque)
    }
    existing_tp = {
        str(n): mel.get_material_default_texture_parameter_value(opaque, n)
        for n in mel.get_texture_parameter_names(opaque)
    }
    pf.log(f"[WorldOpaqueUpgrade] Existing SP: {existing_sp}")
    existing_tp_paths = {
        k: (v.get_path_name() if v else None) for k, v in existing_tp.items()
    }
    pf.log(f"[WorldOpaqueUpgrade] Existing TP: {existing_tp_paths}")

    default_bc = existing_tp.get("BaseColorTex")
    if default_bc is None or "DefaultTexture" in default_bc.get_path_name():
        default_bc = _load_tex_fallback(
            "/Game/Sandover/Textures/UpscaledHero/T_JakUp_09_beach_rock_BC"
        )
    default_detail_nrm = _load_tex_fallback(
        "/Game/AzielArts_Material/Textures/Rock/Rock_NormalDX",
        "/Game/Sandover/Textures/UpscaledHero/T_JakUp_09_beach_rock_N",
    )
    default_detail_orm = _load_tex_fallback(
        "/Game/AzielArts_Material/Textures/Rock/Rock_ORM",
        "/Game/Sandover/Textures/UpscaledHero/T_JakUp_09_beach_rock_ORM",
    )
    if default_detail_nrm is None or default_detail_orm is None:
        raise RuntimeError(
            f"Missing default PBR textures: nrm={default_detail_nrm}, orm={default_detail_orm}"
        )

    orm_changed = False
    if (
        default_detail_orm.get_editor_property("compression_settings")
        != unreal.TextureCompressionSettings.TC_MASKS
    ):
        default_detail_orm.set_editor_property(
            "compression_settings", unreal.TextureCompressionSettings.TC_MASKS
        )
        orm_changed = True
    if bool(default_detail_orm.get_editor_property("srgb")):
        default_detail_orm.set_editor_property("srgb", False)
        orm_changed = True
    if orm_changed:
        eal.save_loaded_asset(default_detail_orm)

    # Restore exact pre-upgrade PS2 / AzielArts M_JakWorldOpaque defaults
    default_tint = (1.0, 1.0, 1.0, 1.0)
    default_vcol_str = 0.30
    default_detail_tiling = 0.0055
    default_detail_nrm_str = 0.42
    default_detail_ao_str = 0.0
    default_detail_rough_str = 0.0
    default_roughness = 0.78
    default_specular = 0.34
    default_metallic = 0.0

    mel.delete_all_material_expressions(opaque)

    opaque.set_editor_property("blend_mode", unreal.BlendMode.BLEND_OPAQUE)
    opaque.set_editor_property(
        "shading_model", unreal.MaterialShadingModel.MSM_DEFAULT_LIT
    )
    opaque.set_editor_property("two_sided", True)
    opaque.set_editor_property("used_with_skeletal_mesh", True)
    opaque.set_editor_property("used_with_instanced_static_meshes", True)

    uv0 = mel.create_material_expression(
        opaque, unreal.MaterialExpressionTextureCoordinate, -2100, -300
    )
    uv0.set_editor_property("coordinate_index", 0)
    uv_tiling = pf._scalar_param(opaque, "UVTilingScale", 1.0, -2100, -400)
    uv0_tiled = pf._mul(opaque, uv0, uv_tiling, -1900, -300)

    # ------------------------------------------------------------------
    # 0. Real HLSL Parallax Occlusion Mapping (POM) + Self-Shadowing on ORM.B
    # ------------------------------------------------------------------
    wpos = mel.create_material_expression(
        opaque, unreal.MaterialExpressionWorldPosition, -2100, 520
    )
    cpos = mel.create_material_expression(
        opaque, unreal.MaterialExpressionCameraPositionWS, -2100, 260
    )
    cam_dist = mel.create_material_expression(
        opaque, unreal.MaterialExpressionDistance, -1860, 320
    )
    pf._link(wpos, cam_dist, "A")
    pf._link(cpos, cam_dist, "B")

    cvec = mel.create_material_expression(
        opaque, unreal.MaterialExpressionCameraVectorWS, -2100, 120
    )
    view_ts = mel.create_material_expression(
        opaque, unreal.MaterialExpressionTransform, -1860, 120
    )
    view_ts.set_editor_property(
        "transform_source_type",
        unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD,
    )
    view_ts.set_editor_property(
        "transform_type",
        unreal.MaterialVectorCoordTransform.TRANSFORM_TANGENT,
    )
    pf._link(cvec, view_ts, "")

    uv_orm_obj = mel.create_material_expression(
        opaque, unreal.MaterialExpressionTextureObjectParameter, -2100, -60
    )
    uv_orm_obj.set_editor_property("parameter_name", "UVORMTex")
    uv_orm_obj.set_editor_property("texture", default_detail_orm)
    uv_orm_obj.set_editor_property(
        "sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_MASKS
    )

    pom_ratio = pf._scalar_param(opaque, "POMHeightRatio", 0.0, -2100, -180)
    pom_node = mel.create_material_expression(
        opaque, unreal.MaterialExpressionCustom, -1640, -140
    )
    pom_node.set_editor_property("description", "UV0 POM + Crevice Shadow")
    pom_node.set_editor_property(
        "output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3
    )
    pom_inputs = []
    for inp_name in ("UV", "ORMObj", "ViewTS", "HeightRatio", "CamDist"):
        ci = unreal.CustomInput()
        ci.set_editor_property("input_name", inp_name)
        pom_inputs.append(ci)
    pom_node.set_editor_property("inputs", pom_inputs)
    pom_node.set_editor_property(
        "code",
        """if (HeightRatio <= 0.0001f || CamDist > 4500.0f)
{
    return float3(UV.x, UV.y, 1.0f);
}
float2 ddxUV = ddx(UV);
float2 ddyUV = ddy(UV);
float vDotN = abs(ViewTS.z);
float angleFade = smoothstep(0.18f, 0.52f, vDotN);
float distFade = 1.0f - smoothstep(1800.0f, 4500.0f, CamDist);
float effHeight = HeightRatio * angleFade * distFade;
if (effHeight <= 0.0001f)
{
    return float3(UV.x, UV.y, 1.0f);
}
int numSteps = (int)lerp(32.0f, 10.0f, saturate(vDotN * 0.65f + CamDist / 4500.0f));
float layerDepth = 1.0f / (float)numSteps;
float2 maxOffset = -(ViewTS.xy / max(vDotN, 0.30f)) * effHeight;
float2 deltaUV = maxOffset * layerDepth;

float2 curUV = UV;
float curLayerDepth = 0.0f;
float curMapDepth = 1.0f - ORMObj.SampleGrad(ORMObjSampler, curUV, ddxUV, ddyUV).b;

[loop]
for (int i = 0; i < 32; ++i)
{
    if (i >= numSteps || curLayerDepth >= curMapDepth)
    {
        break;
    }
    curUV += deltaUV;
    curLayerDepth += layerDepth;
    curMapDepth = 1.0f - ORMObj.SampleGrad(ORMObjSampler, curUV, ddxUV, ddyUV).b;
}

float2 loUV = curUV - deltaUV;
float loDepth = max(0.0f, curLayerDepth - layerDepth);
float2 hiUV = curUV;
float hiDepth = curLayerDepth;

// 5 binary search refinements -> smooth solid relief without layer slicing
[unroll]
for (int b = 0; b < 5; ++b)
{
    float2 midUV = 0.5f * (loUV + hiUV);
    float midDepth = 0.5f * (loDepth + hiDepth);
    float midMap = 1.0f - ORMObj.SampleGrad(ORMObjSampler, midUV, ddxUV, ddyUV).b;
    if (midDepth < midMap)
    {
        loUV = midUV;
        loDepth = midDepth;
    }
    else
    {
        hiUV = midUV;
        hiDepth = midDepth;
    }
}

float2 finalUV = 0.5f * (loUV + hiUV);
float hitH = ORMObj.SampleGrad(ORMObjSampler, finalUV, ddxUV, ddyUV).b;
float2 shadowDir = normalize(float2(0.55f, -0.45f)) * (effHeight * 0.55f);
float occ = 0.0f;
[unroll]
for (int s = 1; s <= 4; ++s)
{
    float t = (float)s * 0.25f;
    float sh = ORMObj.SampleGrad(ORMObjSampler, finalUV + shadowDir * t, ddxUV, ddyUV).b;
    occ = max(occ, saturate((sh - hitH - t * 0.14f) * 2.4f));
}
float selfShadow = lerp(1.0f, 1.0f - occ * 0.36f, angleFade * distFade);
return float3(finalUV.x, finalUV.y, selfShadow);""",
    )
    pf._link(uv0_tiled, pom_node, "UV")
    pf._link(uv_orm_obj, pom_node, "ORMObj")
    pf._link(view_ts, pom_node, "ViewTS")
    pf._link(pom_ratio, pom_node, "HeightRatio")
    pf._link(cam_dist, pom_node, "CamDist")

    pom_uv = pf._mask(opaque, pom_node, "rg", -1420, -180)
    pom_shadow = pf._mask(opaque, pom_node, "b", -1420, -40)

    # ------------------------------------------------------------------
    # 1. BaseColorTex(POM UV) * Tint * clamped VertexColor * POM Shadow
    # ------------------------------------------------------------------
    bc_tex = _tex_param(
        opaque,
        "BaseColorTex",
        default_bc,
        pom_uv,
        -1180,
        -420,
        unreal.MaterialSamplerType.SAMPLERTYPE_COLOR,
    )
    tint_p = pf._vec_param(opaque, "Tint", default_tint, -1180, -200)
    bc_tinted = pf._mul(opaque, bc_tex, tint_p, -880, -320, a_out="RGB", b_out="")

    vcol = mel.create_material_expression(
        opaque, unreal.MaterialExpressionVertexColor, -1380, 20
    )
    vcol_rgb = pf._mask(opaque, vcol, "rgb", -1200, 20)
    vcol_lift = pf._mul(
        opaque, vcol_rgb, pf._scalar(opaque, 2.2, -1200, 110), -1040, 20
    )
    vcol_clamped = _clamp(opaque, vcol_lift, 0.60, 1.16, -880, 20)
    vcol_str = pf._scalar_param(
        opaque, "VertexColorStrength", default_vcol_str, -880, 120
    )
    vcol_mod = pf._lerp(
        opaque,
        pf._const3(opaque, (1.0, 1.0, 1.0), -880, -100),
        vcol_clamped,
        vcol_str,
        -680,
        20,
    )
    bc_final = pf._mul(opaque, bc_tinted, vcol_mod, -480, -180)
    bc_shadowed = pf._mul(opaque, bc_final, pom_shadow, -280, -180)
    pf._prop(bc_shadowed, unreal.MaterialProperty.MP_BASE_COLOR)

    # ------------------------------------------------------------------
    # 2. Legacy World-Space Triplanar Detail (backwards compatible)
    # ------------------------------------------------------------------
    detail_tiling = pf._scalar_param(
        opaque, "DetailTiling", default_detail_tiling, -2100, 660
    )
    w_scaled = pf._mul(opaque, wpos, detail_tiling, -1880, 560)
    uv_xy = pf._mask(opaque, w_scaled, "rg", -1660, 440)
    uv_xz = pf._mask(opaque, w_scaled, "rb", -1660, 580)
    uv_yz = pf._mask(opaque, w_scaled, "gb", -1660, 720)

    wnrm = mel.create_material_expression(
        opaque, unreal.MaterialExpressionVertexNormalWS, -2100, 900
    )
    wnrm_pow = _pow(opaque, _abs(opaque, wnrm, -1900, 900), 4.0, -1720, 900)
    wx = pf._mask(opaque, wnrm_pow, "r", -1540, 840)
    wy = pf._mask(opaque, wnrm_pow, "g", -1540, 920)
    wz = pf._mask(opaque, wnrm_pow, "b", -1540, 1000)
    wsum = pf._add(
        opaque,
        pf._add(opaque, pf._add(opaque, wx, wy, -1380, 880), wz, -1240, 920),
        pf._scalar(opaque, 1e-4, -1380, 1020),
        -1120,
        940,
    )
    bx = pf._div(opaque, wx, wsum, -960, 840)
    by = pf._div(opaque, wy, wsum, -960, 920)
    bz = pf._div(opaque, wz, wsum, -960, 1000)

    dn_z = _tex_param(
        opaque,
        "DetailNormalTex",
        default_detail_nrm,
        uv_xy,
        -1360,
        360,
        unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL,
    )
    dn_y = _tex_param(
        opaque,
        "DetailNormalTex",
        default_detail_nrm,
        uv_xz,
        -1360,
        520,
        unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL,
    )
    dn_x = _tex_param(
        opaque,
        "DetailNormalTex",
        default_detail_nrm,
        uv_yz,
        -1360,
        680,
        unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL,
    )
    tri_n_raw = pf._add(
        opaque,
        pf._add(
            opaque,
            pf._mul(opaque, dn_x, bx, -720, 440, a_out="RGB", b_out=""),
            pf._mul(opaque, dn_y, by, -720, 560, a_out="RGB", b_out=""),
            -520,
            500,
        ),
        pf._mul(opaque, dn_z, bz, -720, 680, a_out="RGB", b_out=""),
        -360,
        560,
    )
    tri_n_str = pf._scalar_param(
        opaque, "DetailNormalStrength", default_detail_nrm_str, -520, 740
    )
    tri_n = pf._lerp(
        opaque,
        pf._const3(opaque, (0.0, 0.0, 1.0), -360, 420),
        tri_n_raw,
        tri_n_str,
        -160,
        560,
    )

    dorm_z = _tex_param(
        opaque,
        "DetailORMTex",
        default_detail_orm,
        uv_xy,
        -1360,
        1160,
        unreal.MaterialSamplerType.SAMPLERTYPE_MASKS,
    )
    dorm_y = _tex_param(
        opaque,
        "DetailORMTex",
        default_detail_orm,
        uv_xz,
        -1360,
        1320,
        unreal.MaterialSamplerType.SAMPLERTYPE_MASKS,
    )
    dorm_x = _tex_param(
        opaque,
        "DetailORMTex",
        default_detail_orm,
        uv_yz,
        -1360,
        1480,
        unreal.MaterialSamplerType.SAMPLERTYPE_MASKS,
    )
    tri_orm_raw = pf._add(
        opaque,
        pf._add(
            opaque,
            pf._mul(opaque, dorm_x, bx, -720, 1180, a_out="RGB", b_out=""),
            pf._mul(opaque, dorm_y, by, -720, 1300, a_out="RGB", b_out=""),
            -520,
            1240,
        ),
        pf._mul(opaque, dorm_z, bz, -720, 1420, a_out="RGB", b_out=""),
        -360,
        1300,
    )

    # ------------------------------------------------------------------
    # 3. True UV0-Aligned PBR (POM-shifted Normal + ORM AO/Roughness)
    # ------------------------------------------------------------------
    uv_n_tex = _tex_param(
        opaque,
        "UVNormalTex",
        default_detail_nrm,
        pom_uv,
        -800,
        220,
        unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL,
    )
    uv_n_str = pf._scalar_param(opaque, "UVNormalStrength", 0.0, -560, 320)
    uv_n_rgb = pf._mask(opaque, uv_n_tex, "rgb", -560, 220)
    uv_n = pf._lerp(
        opaque,
        pf._const3(opaque, (0.0, 0.0, 1.0), -560, 140),
        uv_n_rgb,
        uv_n_str,
        -240,
        240,
    )

    n_combined = _sub(
        opaque,
        pf._add(opaque, tri_n, uv_n, 40, 360),
        pf._const3(opaque, (0.0, 0.0, 1.0), 40, 500),
        220,
        380,
    )
    n_final = _normalize(opaque, n_combined, 400, 380)
    pf._prop(n_final, unreal.MaterialProperty.MP_NORMAL)

    uv_orm_tex = mel.create_material_expression(
        opaque, unreal.MaterialExpressionTextureSample, -800, 1680
    )
    uv_orm_tex.set_editor_property(
        "sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_MASKS
    )
    if hasattr(unreal, "SamplerSourceMode"):
        uv_orm_tex.set_editor_property(
            "sampler_source", unreal.SamplerSourceMode.SSM_WRAP_WORLD_GROUP_SETTINGS
        )
    pf._link(uv_orm_obj, uv_orm_tex, "Tex")
    pf._link(pom_uv, uv_orm_tex, "UVs")
    uv_ao_str = pf._scalar_param(opaque, "UVAOStrength", 0.0, -480, 1740)
    uv_rough_str = pf._scalar_param(opaque, "UVRoughStrength", 0.0, -480, 1840)

    # Ambient Occlusion = Triplanar AO * UV0 Cavity AO
    tri_ao_str = pf._scalar_param(
        opaque, "DetailAOStrength", default_detail_ao_str, -360, 1140
    )
    tri_ao = pf._lerp(
        opaque,
        pf._scalar(opaque, 1.0, -360, 1060),
        pf._mask(opaque, tri_orm_raw, "r", -200, 1220),
        tri_ao_str,
        -20,
        1180,
    )
    uv_ao = pf._lerp(
        opaque,
        pf._scalar(opaque, 1.0, -280, 1620),
        pf._mask(opaque, uv_orm_tex, "r", -280, 1680),
        uv_ao_str,
        -20,
        1660,
    )
    ao_final = pf._mul(opaque, tri_ao, uv_ao, 240, 1400)
    pf._prop(ao_final, unreal.MaterialProperty.MP_AMBIENT_OCCLUSION)

    # Roughness = Roughness scalar -> optional Triplanar Roughness -> UV0 ORM.G
    r_param = pf._scalar_param(opaque, "Roughness", default_roughness, -360, 1960)
    tri_rough_str = pf._scalar_param(
        opaque, "DetailRoughStrength", default_detail_rough_str, -360, 1480
    )
    tri_r_clamped = _clamp(
        opaque, pf._mask(opaque, tri_orm_raw, "g", -200, 1360), 0.20, 1.0, -60, 1360
    )
    r_after_tri = pf._lerp(opaque, r_param, tri_r_clamped, tri_rough_str, 120, 1600)
    uv_r_clamped = _clamp(
        opaque, pf._mask(opaque, uv_orm_tex, "g", -280, 1820), 0.20, 1.0, -80, 1820
    )
    r_final = pf._lerp(opaque, r_after_tri, uv_r_clamped, uv_rough_str, 320, 1740)
    pf._prop(r_final, unreal.MaterialProperty.MP_ROUGHNESS)

    pf._prop(
        pf._scalar_param(opaque, "Specular", default_specular, 320, 1920),
        unreal.MaterialProperty.MP_SPECULAR,
    )
    pf._prop(
        pf._scalar_param(opaque, "Metallic", default_metallic, 320, 2020),
        unreal.MaterialProperty.MP_METALLIC,
    )

    mel.recompile_material(opaque)
    eal.save_loaded_asset(opaque)
    pf.log("[WorldOpaqueUpgrade] Rebuilt & saved /Game/Sandover/M_JakWorldOpaque with UV0 PBR")
    return opaque


def _safe_scalar(mi: unreal.MaterialInstanceConstant, name: str):
    try:
        return mel.get_material_instance_scalar_parameter_value(mi, name)
    except Exception:
        return None


def _safe_tex(mi: unreal.MaterialInstanceConstant, name: str):
    try:
        return mel.get_material_instance_texture_parameter_value(mi, name)
    except Exception:
        return None


def audit_live_levels() -> None:
    opaque_mat = eal.load_asset(OPAQUE_MAT_PATH)
    for lvl in LIVE_LEVELS:
        if not eal.does_asset_exist(lvl):
            pf.log(f"[LiveAudit] Missing map: {lvl}")
            continue
        unreal.EditorLoadingAndSavingUtils.load_map(lvl)
        world = unreal.EditorLevelLibrary.get_editor_world()
        actors = unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor)

        comp_count = 0
        slot_count = 0
        opaque_mi_count = 0
        uv_pbr_mi_count = 0
        samples: dict[str, str] = {}

        for actor in actors:
            comps = actor.get_components_by_class(unreal.StaticMeshComponent)
            for comp in comps:
                comp_count += 1
                num_mats = comp.get_num_materials()
                for slot in range(num_mats):
                    slot_count += 1
                    mat = comp.get_material(slot)
                    if not isinstance(mat, unreal.MaterialInstanceConstant):
                        continue
                    if mat.get_editor_property("parent") != opaque_mat:
                        continue
                    opaque_mi_count += 1
                    uv_n = _safe_tex(mat, "UVNormalTex")
                    uv_orm = _safe_tex(mat, "UVORMTex")
                    uv_n_str = _safe_scalar(mat, "UVNormalStrength")
                    pom_str = _safe_scalar(mat, "POMHeightRatio")
                    bc = _safe_tex(mat, "BaseColorTex") or _safe_tex(mat, "DiffuseTex")
                    if uv_n is not None and uv_orm is not None and (uv_n_str or 0.0) > 0.0:
                        uv_pbr_mi_count += 1
                        bc_name = bc.get_name() if bc else "None"
                        if bc_name not in samples and (
                            bc_name.startswith("T_JakUp_")
                            or bc_name.startswith("T_JakUser_")
                            or bc_name.startswith("T_JakArea1_")
                        ):
                            sx = bc.blueprint_get_size_x() if bc else 0
                            sy = bc.blueprint_get_size_y() if bc else 0
                            ns = bool(bc.get_editor_property("never_stream")) if bc else False
                            det_str = _safe_scalar(mat, "DetailNormalStrength")
                            samples[bc_name] = (
                                f"actor={actor.get_name()} mi={mat.get_name()} "
                                f"bc={bc_name}({sx}x{sy},never_stream={ns}) "
                                f"uvN={uv_n.get_name()}({uv_n_str:.2f}) pom={pom_str:.3f} "
                                f"uvORM={uv_orm.get_name()} detN={det_str}"
                            )

        pf.log(
            f"[LiveAudit] {lvl}: actors={len(actors)} sm_comps={comp_count} "
            f"slots={slot_count} opaque_mi_slots={opaque_mi_count} uv_pbr_slots={uv_pbr_mi_count}"
        )
        for k in sorted(samples.keys())[:12]:
            pf.log(f"  [LiveSample] {samples[k]}")

    if eal.does_asset_exist("/Engine/Maps/Entry"):
        unreal.EditorLoadingAndSavingUtils.load_map("/Engine/Maps/Entry")


def _get_sun_forward(world) -> unreal.Vector | None:
    dlights = unreal.GameplayStatics.get_all_actors_of_class(
        world, unreal.DirectionalLight
    )
    if dlights:
        return dlights[0].get_actor_forward_vector()
    return None


def _has_beachrock_actors(world) -> bool:
    for a in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
        for c in a.get_components_by_class(unreal.StaticMeshComponent):
            for s in range(c.get_num_materials()):
                m = c.get_material(s)
                if m and "beachrock" in m.get_name().lower():
                    return True
    return False


def _aim_camera_at_cliff(
    world,
) -> tuple[unreal.Vector, unreal.Rotator, unreal.Vector, unreal.Vector, unreal.Vector]:
    actors = unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor)
    candidates = []
    for a in actors:
        for c in a.get_components_by_class(unreal.StaticMeshComponent):
            for s in range(c.get_num_materials()):
                m = c.get_material(s)
                if m and "beachrock" in m.get_name().lower():
                    origin, ext = a.get_actor_bounds(False)
                    if float(origin.z) + float(ext.z) <= 250.0:
                        break
                    # Prefer smaller localized cliff segments first so rays hit external walls reliably
                    vol = float(ext.x) * float(ext.y) * float(ext.z)
                    candidates.append((vol, origin, ext))
                    break

    candidates.sort(key=lambda it: it[0])
    for _vol, origin, ext in candidates[:12]:
        base_z = max(float(origin.z), 450.0)
        for dz in (0.0, 300.0, 600.0, -200.0):
            z_try = base_z + dz
            if z_try <= 280.0:
                continue
            for dx, dy in (
                (max(ext.x, 400.0) + 1200.0, 0.0),
                (-(max(ext.x, 400.0) + 1200.0), 0.0),
                (0.0, max(ext.y, 400.0) + 1200.0),
                (0.0, -(max(ext.y, 400.0) + 1200.0)),
            ):
                start = unreal.Vector(origin.x + dx, origin.y + dy, z_try)
                end = unreal.Vector(origin.x, origin.y, z_try)
                hit = unreal.SystemLibrary.line_trace_single(
                    world,
                    start,
                    end,
                    unreal.TraceTypeQuery.TRACE_TYPE_QUERY1,
                    True,
                    [],
                    unreal.DrawDebugTrace.NONE,
                    True,
                )
                if hit is None:
                    continue
                res = hit.to_dict()
                impact_pt = res["impact_point"]
                impact_nrm = res["impact_normal"]
                hit_comp = res["hit_component"]
                if (
                    float(impact_pt.z) <= 250.0
                    or abs(float(impact_nrm.z)) > 0.55
                    or hit_comp is None
                ):
                    continue
                is_rock = any(
                    (
                        hit_comp.get_material(s) is not None
                        and "beachrock" in hit_comp.get_material(s).get_name().lower()
                    )
                    for s in range(hit_comp.get_num_materials())
                )
                if not is_rock:
                    continue
                up = unreal.Vector(0.0, 0.0, 1.0)
                right = unreal.MathLibrary.cross_vector_vector(up, impact_nrm)
                rlen = math.sqrt(right.x * right.x + right.y * right.y + right.z * right.z)
                if rlen > 1e-3:
                    right = unreal.Vector(right.x / rlen, right.y / rlen, right.z / rlen)
                else:
                    right = unreal.Vector(1.0, 0.0, 0.0)
                cam_loc = unreal.Vector(
                    impact_pt.x + impact_nrm.x * 260.0 + right.x * 210.0,
                    impact_pt.y + impact_nrm.y * 260.0 + right.y * 210.0,
                    impact_pt.z + impact_nrm.z * 260.0 + 35.0,
                )
                # Confirm unobstructed camera line-of-sight to impact_pt
                los = unreal.SystemLibrary.line_trace_single(
                    world,
                    cam_loc,
                    impact_pt,
                    unreal.TraceTypeQuery.TRACE_TYPE_QUERY1,
                    True,
                    [],
                    unreal.DrawDebugTrace.NONE,
                    True,
                )
                if los is not None:
                    los_pt = los.to_dict()["impact_point"]
                    d_err = math.sqrt(
                        (float(los_pt.x) - float(impact_pt.x)) ** 2
                        + (float(los_pt.y) - float(impact_pt.y)) ** 2
                        + (float(los_pt.z) - float(impact_pt.z)) ** 2
                    )
                    if d_err > 40.0:
                        continue
                cam_rot = unreal.MathLibrary.find_look_at_rotation(cam_loc, impact_pt)
                pf.log(
                    f"[ProofShot] Hit clear rock comp={hit_comp.get_name()} "
                    f"impact=({impact_pt.x:.0f},{impact_pt.y:.0f},{impact_pt.z:.0f}) "
                    f"nrm=({impact_nrm.x:.2f},{impact_nrm.y:.2f},{impact_nrm.z:.2f})"
                )
                return cam_loc, cam_rot, impact_pt, impact_nrm, right

    # Fallback on known above-water Sentinel Beach cliff wall coordinates
    cam_loc = unreal.Vector(-14450.0, -48300.0, 620.0)
    target = unreal.Vector(-15000.0, -48600.0, 560.0)
    nrm = unreal.Vector(0.86, 0.50, 0.0)
    right = unreal.Vector(-0.50, 0.86, 0.0)
    return cam_loc, unreal.MathLibrary.find_look_at_rotation(cam_loc, target), target, nrm, right


def _start_compile_and_shot_watcher(
    opaque: unreal.Material, timeout_sec: float = 180.0
) -> None:
    if not hasattr(unreal, "register_slate_post_tick_callback"):
        pf.log("WARNING: register_slate_post_tick_callback unavailable")
        return

    stats = mel.get_statistics(opaque)
    if stats.num_pixel_shader_instructions == 0:
        mel.recompile_material(opaque)

    capture_shot = os.environ.get("JAK_CAPTURE_SHOT", "1") == "1"
    PROOF_SHOT_PATH.parent.mkdir(parents=True, exist_ok=True)
    if capture_shot and PROOF_SHOT_PATH.exists():
        PROOF_SHOT_PATH.unlink()

    state = {
        "start": time.monotonic(),
        "phase": "compile",
        "settle_ticks": 0,
        "shot_task": None,
        "temp_lights": [],
        "handle": None,
    }

    def _finish() -> None:
        actor_sub = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
        for tl in state["temp_lights"]:
            try:
                if actor_sub is not None:
                    actor_sub.destroy_actor(tl)
            except Exception:
                pass
        state["temp_lights"] = []
        if state["handle"] is not None:
            unreal.unregister_slate_post_tick_callback(state["handle"])
            state["handle"] = None
        if eal.does_asset_exist("/Engine/Maps/Entry"):
            unreal.EditorLoadingAndSavingUtils.load_map("/Engine/Maps/Entry")
        unreal.EditorLoadingAndSavingUtils.save_dirty_packages(False, True)
        pf.log("WorldOpaque POM upgrade + shader check complete -> quitting editor cleanly.")
        if os.environ.get("JAK_QUIT_EDITOR", "1") != "0":
            unreal.SystemLibrary.quit_editor()

    def _on_tick(_dt: float) -> None:
        try:
            _on_tick_inner(_dt)
        except Exception as exc:
            import traceback

            pf.log(f"[ProofShot][ERR] Tick exception: {exc}")
            traceback.print_exc()
            _finish()

    def _on_tick_inner(_dt: float) -> None:
        now = time.monotonic()
        if (now - state["start"]) > timeout_sec:
            pf.log(f"[ShaderCheck] Timeout after {timeout_sec:.0f}s in phase={state['phase']}")
            _finish()
            return

        if state["phase"] == "compile":
            st = mel.get_statistics(opaque)
            if st.num_pixel_shader_instructions <= 0:
                return
            pf.log(
                f"[ShaderCheck] M_JakWorldOpaque: vs={st.num_vertex_shader_instructions} "
                f"ps={st.num_pixel_shader_instructions}"
            )
            if not capture_shot:
                _finish()
                return

            unreal.EditorLoadingAndSavingUtils.load_map("/Game/Maps/Levels/L_beach")
            world = unreal.EditorLevelLibrary.get_editor_world()
            cam_loc, cam_rot, impact_pt, impact_nrm, right = _aim_camera_at_cliff(world)

            actor_sub = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
            if actor_sub is not None:
                atmo = actor_sub.spawn_actor_from_class(
                    unreal.SkyAtmosphere,
                    unreal.Vector(0.0, 0.0, 0.0),
                    unreal.Rotator(0.0, 0.0, 0.0),
                )
                if atmo is not None:
                    state["temp_lights"].append(atmo)

                sun_from = unreal.Vector(
                    impact_pt.x + impact_nrm.x * 500.0 - right.x * 500.0,
                    impact_pt.y + impact_nrm.y * 500.0 - right.y * 500.0,
                    impact_pt.z + 500.0,
                )
                sun_rot = unreal.MathLibrary.find_look_at_rotation(sun_from, impact_pt)
                sun = actor_sub.spawn_actor_from_class(
                    unreal.DirectionalLight,
                    unreal.Vector(0.0, 0.0, 2000.0),
                    sun_rot,
                )
                if sun is not None:
                    dlc = sun.get_component_by_class(unreal.DirectionalLightComponent)
                    dlc.set_editor_property("mobility", unreal.ComponentMobility.MOVABLE)
                    dlc.set_intensity(7.5)
                    dlc.set_editor_property("atmosphere_sun_light", True)
                    state["temp_lights"].append(sun)

                sky = actor_sub.spawn_actor_from_class(
                    unreal.SkyLight,
                    unreal.Vector(0.0, 0.0, 2000.0),
                    unreal.Rotator(0.0, 0.0, 0.0),
                )
                if sky is not None:
                    slc = sky.get_component_by_class(unreal.SkyLightComponent)
                    slc.set_editor_property("mobility", unreal.ComponentMobility.MOVABLE)
                    slc.set_editor_property("real_time_capture", True)
                    slc.set_intensity(1.0)
                    if hasattr(slc, "recapture_sky"):
                        slc.recapture_sky()
                    state["temp_lights"].append(sky)
                pf.log("[ProofShot] Spawned unsaved Movable SkyAtmosphere + raking DirectionalLight + SkyLight on /Game/Maps/Levels/L_beach")

            editor_sub = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem)
            if editor_sub is not None:
                editor_sub.set_level_viewport_camera_info(cam_loc, cam_rot)
            else:
                unreal.EditorLevelLibrary.set_level_viewport_camera_info(cam_loc, cam_rot)
            state["phase"] = "settle"
            state["settle_ticks"] = 0
            return

        if state["phase"] == "settle":
            state["settle_ticks"] += 1
            if state["settle_ticks"] < 45:
                return
            pf.log(f"[ProofShot] Capturing {PROOF_SHOT_PATH}")
            state["shot_task"] = unreal.AutomationLibrary.take_high_res_screenshot(
                1280,
                720,
                str(PROOF_SHOT_PATH),
                delay=0.25,
                force_game_view=True,
            )
            state["phase"] = "wait_shot"
            state["settle_ticks"] = 0
            return

        if state["phase"] == "wait_shot":
            state["settle_ticks"] += 1
            task = state["shot_task"]
            ue_shot = (
                REPO_ROOT
                / "JakHybridUE"
                / "Saved"
                / "Screenshots"
                / "WindowsEditor"
                / PROOF_SHOT_PATH.name
            )
            if ue_shot.is_file() and not PROOF_SHOT_PATH.is_file():
                import shutil

                shutil.copy2(str(ue_shot), str(PROOF_SHOT_PATH))
            done = (task is None) or bool(task.is_task_done()) or PROOF_SHOT_PATH.is_file()
            if done or state["settle_ticks"] > 60:
                if ue_shot.is_file() and not PROOF_SHOT_PATH.is_file():
                    import shutil

                    shutil.copy2(str(ue_shot), str(PROOF_SHOT_PATH))
                pf.log(
                    f"[ProofShot] Saved exists={PROOF_SHOT_PATH.is_file()} "
                    f"size={(PROOF_SHOT_PATH.stat().st_size if PROOF_SHOT_PATH.is_file() else 0)}"
                )
                _finish()

    state["handle"] = unreal.register_slate_post_tick_callback(_on_tick)


def resync_pom_scalars_only() -> None:
    import json

    tex_root = REPO_ROOT / "JakHybridUE" / "RawAssets" / "Textures"
    prefix_to_pom: dict[str, float] = {}
    for mp, key in (
        (tex_root / "UpscaledHero" / "hero_10_manifest.json", "hero_sets"),
        (tex_root / "UserUpscaled" / "user_batch_manifest.json", "batch_sets"),
        (tex_root / "Area1Surfaces" / "area1_surfaces_manifest.json", "surface_sets"),
    ):
        data = json.loads(mp.read_text(encoding="utf-8"))
        for entry in data[key]:
            prefix_to_pom[entry["ue_prefix"]] = float(entry.get("pom_height_ratio", 0.0))

    opaque_mat = eal.load_asset(OPAQUE_MAT_PATH)
    scan_dirs = (
        "/Game/Authentic",
        "/Game/Jak2/Authentic/village1",
        "/Game/MercActors",
        "/Game/Props",
        "/Game/FoliageKit",
        "/Game/Collectables",
    )
    updated = 0
    for sdir in scan_dirs:
        if not eal.does_directory_exist(sdir):
            continue
        for ap in list(eal.list_assets(sdir, recursive=True, include_folder=False) or []):
            pkg = ap.split(".")[0]
            obj = eal.load_asset(pkg)
            if not isinstance(obj, unreal.MaterialInstanceConstant):
                continue
            if obj.get_editor_property("parent") != opaque_mat:
                continue
            bc = _safe_tex(obj, "BaseColorTex") or _safe_tex(obj, "DiffuseTex")
            if bc is None:
                continue
            bc_name = bc.get_name()
            if not bc_name.endswith("_BC"):
                continue
            pref = bc_name[:-3]
            if pref not in prefix_to_pom:
                continue
            mel.set_material_instance_scalar_parameter_value(
                obj, "POMHeightRatio", prefix_to_pom[pref]
            )
            mel.update_material_instance(obj)
            eal.save_loaded_asset(obj)
            updated += 1
    pf.log(f"[PomResync] Updated POMHeightRatio on {updated} Material Instances")


def main() -> None:
    opaque = upgrade_world_opaque_material()
    if os.environ.get("JAK_SKIP_WIRE", "0") != "1":
        wire_upscaled_hero_textures.main()
        wire_user_upscaled_batch.main()
        wire_area1_surfaces.main()
    elif os.environ.get("JAK_RESYNC_POM", "0") == "1":
        resync_pom_scalars_only()
    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(False, True)
    audit_live_levels()
    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(False, True)
    _start_compile_and_shot_watcher(opaque, timeout_sec=180.0)


if __name__ == "__main__":
    main()
