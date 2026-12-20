"""Upgrade Fire Canyon rock POM relief and M_JakLavaAnim 4K cracked-floor normals in UE 5.9.

1. Upgrades /Game/Sandover/M_JakLavaAnim IN-PLACE (keeps asset identity & all MI links):
   - Enables used_with_nanite = True.
   - Preserves opposing-pan molten magma flow, pulsing crack-masked emissive, roughness/spec/metal,
     and world-space Rock_NormalDX relief (0.65).
   - Adds NormalTex (default DefaultNormal, sampled on pan1 UVs) and NormalStrength (default 0.0)
     so non-crackedfloor lava stays unchanged while cracked-floor MIs get crisp 4K normal depth.
2. Scans /Game/Authentic/firecanyon MaterialInstanceConstants:
   - Updates rock/cliff MIs (M_JakWorldOpaque) to POMHeightRatio = 0.055.
   - Wires matching 4K /Game/Sandover/Textures/Area1Surfaces/{pref}_N onto fcn-crackedfloor* MIs
     with NormalStrength = 1.45.
   - Audits ORM texture parameters across uv_orm_tex / DetailORMTex / ORMTex.

Run via Active-RHI UnrealEditor.exe (never -NullRHI, never -unattended):
  UnrealEditor.exe JakHybridUE/JakHybridUE.uproject /Engine/Maps/Entry \
    -ExecutePythonScript=<repo>/tools/boost_firecanyon_rock_relief_ue.py \
    -nop4 -nosplash -abslog=<repo>/logs/boost_firecanyon_pom.log
"""
from __future__ import annotations

import unreal

ROCK_PREFIXES = (
    "T_JakArea1_fcn_rockwall",
    "T_JakArea1_fcn_rockwall_bttm",
    "T_JakArea1_fcn_rockwall_cliffside",
    "T_JakArea1_fcn_rockblockin",
    "T_JakArea1_fcn_rockblockin_bottom",
    "T_JakArea1_fcn_spikerock",
)
FLOOR_PREFIXES = (
    "T_JakArea1_fcn_crackedfloor",
    "T_JakArea1_fcn_crackedfloor_bottom",
    "T_JakArea1_fcn_crackedfloor_side",
)


def _safe_tex(mi: unreal.MaterialInstanceConstant, name: str):
    try:
        return unreal.MaterialEditingLibrary.get_material_instance_texture_parameter_value(mi, name)
    except Exception:
        return None


def _safe_scalar(mi: unreal.MaterialInstanceConstant, name: str) -> float | None:
    try:
        return float(unreal.MaterialEditingLibrary.get_material_instance_scalar_parameter_value(mi, name))
    except Exception:
        return None


def _expr(mat, cls, x: int, y: int):
    return unreal.MaterialEditingLibrary.create_material_expression(mat, cls, x, y)


def _conn(src, src_out: str, dst, dst_in: str):
    unreal.MaterialEditingLibrary.connect_material_expressions(src, src_out, dst, dst_in)


def _prop(src, src_out: str, prop):
    unreal.MaterialEditingLibrary.connect_material_property(src, src_out, prop)


def _scalar(mat, val: float, x: int, y: int):
    e = _expr(mat, unreal.MaterialExpressionConstant, x, y)
    e.set_editor_property("r", float(val))
    return e


def _const3(mat, rgb: tuple[float, float, float], x: int, y: int):
    e = _expr(mat, unreal.MaterialExpressionConstant3Vector, x, y)
    e.set_editor_property("constant", unreal.LinearColor(rgb[0], rgb[1], rgb[2], 1.0))
    return e


def _add(mat, a, b, x: int, y: int, a_out: str = "", b_out: str = ""):
    e = _expr(mat, unreal.MaterialExpressionAdd, x, y)
    _conn(a, a_out, e, "A")
    _conn(b, b_out, e, "B")
    return e


def _mul(mat, a, b, x: int, y: int, a_out: str = "", b_out: str = ""):
    e = _expr(mat, unreal.MaterialExpressionMultiply, x, y)
    _conn(a, a_out, e, "A")
    _conn(b, b_out, e, "B")
    return e


def _lerp(mat, a, b, alpha, x: int, y: int, a_out: str = "", b_out: str = "", alpha_out: str = ""):
    e = _expr(mat, unreal.MaterialExpressionLinearInterpolate, x, y)
    _conn(a, a_out, e, "A")
    _conn(b, b_out, e, "B")
    _conn(alpha, alpha_out, e, "Alpha")
    return e


def _mask(mat, src, ch: str, x: int, y: int, src_out: str = ""):
    e = _expr(mat, unreal.MaterialExpressionComponentMask, x, y)
    e.set_editor_property("r", "r" in ch.lower())
    e.set_editor_property("g", "g" in ch.lower())
    e.set_editor_property("b", "b" in ch.lower())
    e.set_editor_property("a", "a" in ch.lower())
    _conn(src, src_out, e, "")
    return e


def upgrade_lava_anim_material() -> unreal.Material | None:
    eal = unreal.EditorAssetLibrary
    mel = unreal.MaterialEditingLibrary
    lmat = eal.load_asset("/Game/Sandover/M_JakLavaAnim")
    if not isinstance(lmat, unreal.Material):
        unreal.log_error("[LavaAnim] Failed to load /Game/Sandover/M_JakLavaAnim")
        return None

    rock_nrm = eal.load_asset("/Game/AzielArts_Material/Textures/Rock/Rock_NormalDX")
    def_nrm = eal.load_asset("/Engine/EngineMaterials/DefaultNormal")
    if not isinstance(def_nrm, unreal.Texture2D):
        unreal.log_error("[LavaAnim] Failed to load /Engine/EngineMaterials/DefaultNormal")
        return None
    if not isinstance(rock_nrm, unreal.Texture2D):
        unreal.log_warning("[LavaAnim] Rock_NormalDX missing; using DefaultNormal as base rock relief")
        rock_nrm = def_nrm

    # Rebuild graph IN-PLACE so asset GUID and all MI references remain intact.
    mel.delete_all_material_expressions(lmat)
    lmat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_OPAQUE)
    lmat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_DEFAULT_LIT)
    lmat.set_editor_property("two_sided", True)
    lmat.set_editor_property("used_with_skeletal_mesh", True)
    lmat.set_editor_property("used_with_instanced_static_meshes", True)
    lmat.set_editor_property("used_with_nanite", True)

    uv = _expr(lmat, unreal.MaterialExpressionTextureCoordinate, -1340, -180)
    pan1 = _expr(lmat, unreal.MaterialExpressionPanner, -1100, -260)
    pan1.set_editor_property("speed_x", 0.014)
    pan1.set_editor_property("speed_y", 0.009)
    _conn(uv, "", pan1, "Coordinate")

    pan2 = _expr(lmat, unreal.MaterialExpressionPanner, -1100, -80)
    pan2.set_editor_property("speed_x", -0.007)
    pan2.set_editor_property("speed_y", 0.013)
    _conn(uv, "", pan2, "Coordinate")

    t1 = _expr(lmat, unreal.MaterialExpressionTextureSampleParameter2D, -840, -260)
    t1.set_editor_property("parameter_name", "BaseColorTex")
    _conn(pan1, "", t1, "UVs")

    t2 = _expr(lmat, unreal.MaterialExpressionTextureSampleParameter2D, -840, -60)
    t2.set_editor_property("parameter_name", "BaseColorTex")
    _conn(pan2, "", t2, "UVs")

    tint = _expr(lmat, unreal.MaterialExpressionVectorParameter, -840, 140)
    tint.set_editor_property("parameter_name", "Tint")
    tint.set_editor_property("default_value", unreal.LinearColor(1.0, 1.0, 1.0, 1.0))

    bc_mix = _lerp(lmat, t1, t2, _scalar(lmat, 0.35, -840, 260), -520, -160, a_out="RGB", b_out="RGB")
    bc = _mul(lmat, bc_mix, tint, -360, -140, b_out="RGB")
    _prop(bc, "", unreal.MaterialProperty.MP_BASE_COLOR)

    # Molten glow mask driven by warm magma luminance: r*0.68 + g*0.28 + b*0.04
    r_w = _mul(lmat, _mask(lmat, bc, "r", -180, 40), _scalar(lmat, 0.68, -180, 100), -20, 40)
    g_w = _mul(lmat, _mask(lmat, bc, "g", -180, 160), _scalar(lmat, 0.28, -180, 220), -20, 160)
    b_w = _mul(lmat, _mask(lmat, bc, "b", -180, 280), _scalar(lmat, 0.04, -180, 340), -20, 280)
    mag_lum = _add(lmat, _add(lmat, r_w, g_w, 120, 100), b_w, 260, 180)
    mag_sat = _expr(lmat, unreal.MaterialExpressionSaturate, 540, 180)
    _conn(_mul(lmat, mag_lum, _scalar(lmat, 1.35, 260, 280), 400, 180), "", mag_sat, "")
    magma_mask = _expr(lmat, unreal.MaterialExpressionPower, 680, 180)
    _conn(mag_sat, "", magma_mask, "Base")
    _conn(_scalar(lmat, 1.65, 540, 260), "", magma_mask, "Exp")

    wpos = _expr(lmat, unreal.MaterialExpressionWorldPosition, -1100, 520)
    tm = _expr(lmat, unreal.MaterialExpressionTime, -1100, 640)
    wx_wy = _add(lmat, _mask(lmat, wpos, "r", -900, 500), _mask(lmat, wpos, "g", -900, 580), -740, 520)
    ph = _add(
        lmat,
        _mul(lmat, tm, _scalar(lmat, 0.16, -900, 680), -720, 640),
        _mul(lmat, wx_wy, _scalar(lmat, 0.0008, -740, 580), -580, 520),
        -420,
        580,
    )
    sin_ph = _expr(lmat, unreal.MaterialExpressionSine, -240, 580)
    _conn(ph, "", sin_ph, "")
    pulse = _add(
        lmat,
        _scalar(lmat, 0.80, -240, 500),
        _mul(lmat, sin_ph, _scalar(lmat, 0.20, -240, 660), -80, 580),
        100,
        540,
    )
    em_col = _mul(lmat, _mul(lmat, magma_mask, pulse, 840, 340), _const3(lmat, (4.2, 1.28, 0.18), 840, 480), 1020, 360)
    _prop(em_col, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)

    rough = _lerp(lmat, _scalar(lmat, 0.88, 680, 20), _scalar(lmat, 0.22, 680, 80), magma_mask, 860, 40)
    _prop(rough, "", unreal.MaterialProperty.MP_ROUGHNESS)
    _prop(_scalar(lmat, 0.45, 860, -40), "", unreal.MaterialProperty.MP_SPECULAR)
    _prop(_scalar(lmat, 0.0, 860, -100), "", unreal.MaterialProperty.MP_METALLIC)

    # Base world-space rock normal relief (0.65)
    uv_rock = _mul(lmat, _mask(lmat, wpos, "rg", -900, 820), _scalar(lmat, 0.0040, -900, 900), -700, 820)
    rn = _expr(lmat, unreal.MaterialExpressionTextureSample, -480, 820)
    rn.set_editor_property("texture", rock_nrm)
    rn.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)
    _conn(uv_rock, "", rn, "UVs")
    n_base = _lerp(lmat, _const3(lmat, (0.0, 0.0, 1.0), -260, 740), rn, _scalar(lmat, 0.65, -260, 900), -40, 820, b_out="RGB")

    # Optional per-MI 4K normal map on pan1 UVs (NormalStrength default 0.0 keeps other lava MIs unchanged)
    n_tex = _expr(lmat, unreal.MaterialExpressionTextureSampleParameter2D, -480, 1080)
    n_tex.set_editor_property("parameter_name", "NormalTex")
    n_tex.set_editor_property("texture", def_nrm)
    n_tex.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)
    _conn(pan1, "", n_tex, "UVs")

    n_str = _expr(lmat, unreal.MaterialExpressionScalarParameter, -480, 1300)
    n_str.set_editor_property("parameter_name", "NormalStrength")
    n_str.set_editor_property("default_value", 0.0)

    n_xy = _mul(lmat, _mask(lmat, n_tex, "rg", -240, 1080, src_out="RGB"), n_str, -60, 1080)
    n_delta = _expr(lmat, unreal.MaterialExpressionAppendVector, 120, 1080)
    _conn(n_xy, "", n_delta, "A")
    _conn(_scalar(lmat, 0.0, -60, 1180), "", n_delta, "B")

    n_sum = _add(lmat, n_base, n_delta, 300, 920)
    n_norm = _expr(lmat, unreal.MaterialExpressionNormalize, 480, 920)
    _conn(n_sum, "", n_norm, "VectorInput")
    _prop(n_norm, "", unreal.MaterialProperty.MP_NORMAL)

    mel.recompile_material(lmat)
    eal.save_loaded_asset(lmat)
    unreal.log("[LavaAnim] Upgraded /Game/Sandover/M_JakLavaAnim in-place (Nanite=True, NormalTex+NormalStrength added)")
    return lmat


def main() -> None:
    eal = unreal.EditorAssetLibrary
    mel = unreal.MaterialEditingLibrary

    upgrade_lava_anim_material()

    scan_dir = "/Game/Authentic/firecanyon"
    if not eal.does_directory_exist(scan_dir):
        unreal.log_error(f"[FireCanyonPOM] Missing directory: {scan_dir}")
        return

    updated_rocks = 0
    updated_floors = 0
    total_mi = 0
    missing_orm = []
    missing_floor_nrm = []
    for ap in sorted(eal.list_assets(scan_dir, recursive=True, include_folder=False) or []):
        pkg = ap.split(".")[0]
        obj = eal.load_asset(pkg)
        if not isinstance(obj, unreal.MaterialInstanceConstant):
            continue
        total_mi += 1
        parent = obj.get_editor_property("parent")
        parent_name = parent.get_name() if parent else "None"
        bc = _safe_tex(obj, "BaseColorTex") or _safe_tex(obj, "DiffuseTex")
        orm = _safe_tex(obj, "uv_orm_tex") or _safe_tex(obj, "DetailORMTex") or _safe_tex(obj, "ORMTex")
        old_pom = _safe_scalar(obj, "POMHeightRatio")
        bc_name = bc.get_name() if bc else "None"
        orm_name = orm.get_name() if orm else "None"
        mi_name = obj.get_name()
        pref = bc_name[:-3] if bc_name.endswith("_BC") else bc_name

        if pref in FLOOR_PREFIXES and "lava" in parent_name.lower():
            nrm_path = f"/Game/Sandover/Textures/Area1Surfaces/{pref}_N"
            nrm_tex = eal.load_asset(nrm_path) if eal.does_asset_exist(nrm_path) else None
            if isinstance(nrm_tex, unreal.Texture2D):
                mel.set_material_instance_texture_parameter_value(obj, "NormalTex", nrm_tex)
                mel.set_material_instance_scalar_parameter_value(obj, "NormalStrength", 1.45)
                mel.update_material_instance(obj)
                eal.save_loaded_asset(obj)
                updated_floors += 1
                unreal.log(f"[FireCanyonPOM] FLOOR MI={mi_name} parent={parent_name} NormalTex={nrm_tex.get_name()} NormalStrength=1.45")
            else:
                missing_floor_nrm.append(f"{mi_name} ({nrm_path})")
            continue

        is_rock = (pref in ROCK_PREFIXES) or (("rock" in mi_name.lower() or "cliff" in mi_name.lower()) and "fcn_" in pref.lower())
        if is_rock:
            unreal.log(
                f"[FireCanyonPOM] ROCK MI={mi_name} parent={parent_name} BC={bc_name} ORM={orm_name} "
                f"oldPOM={old_pom} -> newPOM=0.055"
            )
            if orm is None:
                missing_orm.append(f"{mi_name} (BC={bc_name}, parent={parent_name})")
            mel.set_material_instance_scalar_parameter_value(obj, "POMHeightRatio", 0.055)
            mel.update_material_instance(obj)
            eal.save_loaded_asset(obj)
            updated_rocks += 1

    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(False, True)
    unreal.log(
        f"[FireCanyonPOM] SUMMARY total_mi={total_mi} updated_rocks={updated_rocks} "
        f"updated_floors={updated_floors} missing_orm={len(missing_orm)} missing_floor_nrm={len(missing_floor_nrm)}"
    )
    for m in missing_orm:
        unreal.log_warning(f"[FireCanyonPOM] MISSING_ORM: {m}")
    for m in missing_floor_nrm:
        unreal.log_warning(f"[FireCanyonPOM] MISSING_FLOOR_NRM: {m}")
    unreal.SystemLibrary.quit_editor()


if __name__ == "__main__":
    main()
