"""Rebuild /Game/Sandover/M_SandoverOcean using UE5 SingleLayerWater (MSM_SINGLE_LAYER_WATER).

Replaces the opaque Eikonal cosine-stripe ocean material with physically-based
SingleLayerWater:
  - True per-pixel optical depth (SceneDepthWithoutWater - PixelDepth)
  - Physical scattering & absorption coefficients for tropical Sandover turquoise
    into deep cerulean ocean
  - Depth-gated shoreline foam (0..145 cm) using T_JakOceanFoam (no bay-wide stripes)
  - 3-octave multi-directional scrolling normal waves using T_JakWaterNormal with
    distance flattening to avoid horizon shimmer
  - Gentle 3-octave multi-directional WPO ocean swell (pure analytic VS math)

Run via Active RHI (NO -NullRHI so SingleLayerWater shaders compile into DDC):
  UnrealEditor-Cmd.exe JakHybridUE/JakHybridUE.uproject /Engine/Maps/Entry ^
    -run=pythonscript "-script=.../tools/rebuild_water_single_layer.py" -unattended -nop4 -nosplash
"""
from __future__ import annotations

from pathlib import Path
import unreal

REPO_ROOT = Path(__file__).resolve().parents[1]

eal = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary
asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
actor_sub = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
level_sub = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)


def _link(src, dst, dst_in: str = "", src_out: str = "") -> None:
    if not mel.connect_material_expressions(src, src_out, dst, dst_in):
        raise RuntimeError(f"Material connect failed: {src} ({src_out}) -> {dst} [{dst_in}]")


def _prop(expr, mprop, src_out: str = "") -> None:
    if not mel.connect_material_property(expr, src_out, mprop):
        raise RuntimeError(f"Material property connect failed: {mprop}")


def _recreate_material(pkg_path: str, mat_name: str) -> unreal.Material:
    full_path = f"{pkg_path}/{mat_name}"
    if eal.does_asset_exist(full_path):
        mat = eal.load_asset(full_path)
        if isinstance(mat, unreal.Material):
            mel.delete_all_material_expressions(mat)
            return mat
        eal.delete_asset(full_path)
    factory = unreal.MaterialFactoryNew()
    return asset_tools.create_asset(mat_name, pkg_path, unreal.Material, factory)


def _scalar(mat, val: float, x: int, y: int):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionConstant, x, y)
    e.set_editor_property("r", float(val))
    return e


def _const2(mat, x_val: float, y_val: float, x: int, y: int):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionConstant2Vector, x, y)
    e.set_editor_property("r", float(x_val))
    e.set_editor_property("g", float(y_val))
    return e


def _const3(mat, rgb: tuple[float, float, float], x: int, y: int):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector, x, y)
    e.set_editor_property(
        "constant",
        unreal.LinearColor(float(rgb[0]), float(rgb[1]), float(rgb[2]), 1.0),
    )
    return e


def _mask(mat, src, ch: str, x: int, y: int):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionComponentMask, x, y)
    e.set_editor_property("r", "r" in ch)
    e.set_editor_property("g", "g" in ch)
    e.set_editor_property("b", "b" in ch)
    e.set_editor_property("a", "a" in ch)
    _link(src, e, "")
    return e


def _add(mat, a, b, x: int, y: int):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionAdd, x, y)
    _link(a, e, "A")
    _link(b, e, "B")
    return e


def _sub(mat, a, b, x: int, y: int):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionSubtract, x, y)
    _link(a, e, "A")
    _link(b, e, "B")
    return e


def _mul(mat, a, b, x: int, y: int, a_out: str = "", b_out: str = ""):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, x, y)
    _link(a, e, "A", src_out=a_out)
    _link(b, e, "B", src_out=b_out)
    return e


def _div(mat, a, b, x: int, y: int):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionDivide, x, y)
    _link(a, e, "A")
    _link(b, e, "B")
    return e


def _lerp(mat, a, b, alpha, x: int, y: int):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionLinearInterpolate, x, y)
    _link(a, e, "A")
    _link(b, e, "B")
    _link(alpha, e, "Alpha")
    return e


def _sat(mat, a, x: int, y: int, src_out: str = ""):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionSaturate, x, y)
    _link(a, e, "", src_out=src_out)
    return e


def _clamp(mat, a, lo: float, hi: float, x: int, y: int):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionClamp, x, y)
    e.set_editor_property("min_default", float(lo))
    e.set_editor_property("max_default", float(hi))
    _link(a, e, "")
    return e


def _max(mat, a, b, x: int, y: int):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionMax, x, y)
    _link(a, e, "A")
    _link(b, e, "B")
    return e


def _one_minus(mat, a, x: int, y: int):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionOneMinus, x, y)
    _link(a, e, "")
    return e


def _pow(mat, a, exp_val: float, x: int, y: int):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionPower, x, y)
    _link(a, e, "Base")
    _link(_scalar(mat, exp_val, x - 140, y + 60), e, "Exp")
    return e


def _sin(mat, a, x: int, y: int):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionSine, x, y)
    _link(a, e, "")
    return e


def _app3(mat, r, g, b, x: int, y: int):
    ab = mel.create_material_expression(mat, unreal.MaterialExpressionAppendVector, x, y)
    _link(r, ab, "A")
    _link(g, ab, "B")
    abc = mel.create_material_expression(mat, unreal.MaterialExpressionAppendVector, x + 160, y + 20)
    _link(ab, abc, "A")
    _link(b, abc, "B")
    return abc


def _tex_sample(mat, tex, uv_node, x: int, y: int, is_normal: bool = False, is_linear: bool = False):
    node = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSample, x, y)
    node.set_editor_property("texture", tex)
    if hasattr(unreal, "SamplerSourceMode"):
        node.set_editor_property("sampler_source", unreal.SamplerSourceMode.SSM_WRAP_WORLD_GROUP_SETTINGS)
    if is_normal:
        node.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)
    elif is_linear:
        node.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    if uv_node is not None:
        _link(uv_node, node, "UVs")
    return node


def build_single_layer_ocean() -> unreal.MaterialInterface:
    water_normal_tex = eal.load_asset("/Game/Sandover/Textures/T_JakWaterNormal")
    foam_tex = eal.load_asset("/Game/Sandover/Textures/T_JakOceanFoam")
    if water_normal_tex is None or foam_tex is None:
        raise RuntimeError(
            f"Missing required water textures: normal={water_normal_tex}, foam={foam_tex}"
        )

    mat = _recreate_material("/Game/Sandover", "M_SandoverOcean")
    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_OPAQUE)
    mat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_SINGLE_LAYER_WATER)
    mat.set_editor_property("two_sided", False)

    wpos = mel.create_material_expression(mat, unreal.MaterialExpressionWorldPosition, -2400, 0)
    cam_pos = mel.create_material_expression(mat, unreal.MaterialExpressionCameraPositionWS, -2400, 520)
    tm = mel.create_material_expression(mat, unreal.MaterialExpressionTime, -2400, 260)
    w_xy = _mask(mat, wpos, "rg", -2160, 0)

    # 1. SingleLayerWater volume scattering + absorption (tropical turquoise -> deep cerulean)
    slw_out = mel.create_material_expression(
        mat, unreal.MaterialExpressionSingleLayerWaterMaterialOutput, 400, -480
    )
    scatter = _const3(mat, (0.0008, 0.0048, 0.0062), 60, -560)
    absorb = _const3(mat, (0.0042, 0.0011, 0.0005), 60, -460)
    phase_g = _scalar(mat, 0.25, 60, -360)
    behind_scale = _scalar(mat, 1.0, 60, -280)
    _link(scatter, slw_out, "ScatteringCoefficients")
    _link(absorb, slw_out, "AbsorptionCoefficients")
    _link(phase_g, slw_out, "PhaseG")
    _link(behind_scale, slw_out, "ColorScaleBehindWater")

    # 2. Pixel-accurate water depth for shoreline-only foam (NO bay-wide stripes)
    scene_depth_nw = mel.create_material_expression(
        mat, unreal.MaterialExpressionSceneDepthWithoutWater, -2160, -420
    )
    pixel_depth = mel.create_material_expression(
        mat, unreal.MaterialExpressionPixelDepth, -2160, -280
    )
    optical_depth = _max(
        mat,
        _sub(mat, scene_depth_nw, pixel_depth, -1920, -360),
        _scalar(mat, 0.0, -1920, -260),
        -1740,
        -340,
    )
    # Shoreline band: 1.0 right at beach/rock edge, smoothly falling to 0.0 by 145 cm depth
    shore_prox = _sat(
        mat,
        _one_minus(mat, _div(mat, optical_depth, _scalar(mat, 145.0, -1560, -260), -1420, -340), -1260, -340),
        -1100,
        -340,
    )

    # Scrolling foam lace texture (two cross-drifting octaves so it looks organic, never tiled)
    uv_foam_a = _add(
        mat,
        _mul(mat, w_xy, _scalar(mat, 0.0011, -1920, 600), -1740, 600),
        _mul(mat, tm, _const2(mat, 0.011, 0.008, -1920, 680), -1740, 680),
        -1560,
        620,
    )
    uv_foam_b = _add(
        mat,
        _mul(mat, w_xy, _scalar(mat, 0.0023, -1920, 800), -1740, 800),
        _mul(mat, tm, _const2(mat, -0.009, 0.013, -1920, 880), -1740, 880),
        -1560,
        820,
    )
    foam_a = _mask(mat, _tex_sample(mat, foam_tex, uv_foam_a, -1340, 620, is_linear=True), "r", -1100, 620)
    foam_b = _mask(mat, _tex_sample(mat, foam_tex, uv_foam_b, -1340, 820, is_linear=True), "g", -1100, 820)
    foam_tex_mix = _sat(mat, _mul(mat, _add(mat, foam_a, foam_b, -900, 700), _scalar(mat, 0.65, -900, 780), -740, 720), -580, 720)

    # Very subtle shallow shoreline lap strictly gated by shore_prox (zero effect in open bay)
    lap_phase = _sub(
        mat,
        _mul(mat, optical_depth, _scalar(mat, 0.045, -1340, -180), -1180, -180),
        _mul(mat, tm, _scalar(mat, 1.15, -1340, -100), -1180, -100),
        -1000,
        -140,
    )
    lap_pulse = _add(
        mat,
        _scalar(mat, 0.72, -820, -200),
        _mul(mat, _sin(mat, lap_phase, -820, -120), _scalar(mat, 0.28, -820, -40), -660, -120),
        -500,
        -140,
    )
    shore_foam = _sat(
        mat,
        _mul(
            mat,
            _pow(mat, shore_prox, 1.35, -720, -340),
            _mul(mat, foam_tex_mix, lap_pulse, -340, -60),
            -140,
            -200,
        ),
        40,
        -200,
    )

    # 3. Camera distance fade (30 m .. 450 m) to suppress horizon specular aliasing
    dist = mel.create_material_expression(mat, unreal.MaterialExpressionDistance, -2140, 520)
    _link(wpos, dist, "A")
    _link(cam_pos, dist, "B")
    dist_fade = _clamp(
        mat,
        _div(mat, _sub(mat, dist, _scalar(mat, 3000.0, -1960, 580), -1800, 520), _scalar(mat, 42000.0, -1800, 600), -1620, 520),
        0.0,
        1.0,
        -1440,
        520,
    )

    # 4. Three-octave multi-directional scrolling surface normals
    def _norm_oct(scale: float, vx: float, vy: float, py: int):
        uv = _add(
            mat,
            _mul(mat, w_xy, _scalar(mat, scale, -1920, py), -1740, py),
            _mul(mat, tm, _const2(mat, vx, vy, -1920, py + 80), -1740, py + 80),
            -1560,
            py + 20,
        )
        return _tex_sample(mat, water_normal_tex, uv, -1340, py + 20, is_normal=True)

    n1 = _norm_oct(0.00032, 0.0095, 0.0055, -20)
    n2 = _norm_oct(0.00090, -0.0080, 0.0115, 200)
    n3 = _norm_oct(0.00210, 0.0065, -0.0090, 400)
    n_blend = _mul(
        mat,
        _add(mat, _add(mat, n1, n2, -1080, 100), _mul(mat, n3, _scalar(mat, 0.55, -1080, 380), -940, 320), -800, 180),
        _scalar(mat, 0.39, -800, 280),
        -620,
        200,
    )
    # Softly flatten normals with distance so horizon stays silky smooth
    flat_alpha = _lerp(mat, _scalar(mat, 0.12, -800, 480), _scalar(mat, 0.55, -800, 560), dist_fade, -620, 520)
    n_final = _lerp(mat, n_blend, _const3(mat, (0.0, 0.0, 1.0), -620, 360), flat_alpha, -360, 280)
    _prop(n_final, unreal.MaterialProperty.MP_NORMAL)

    # 5. BaseColor, Roughness, Specular, Metallic
    deep_tint = _const3(mat, (0.006, 0.032, 0.068), -140, -420)
    foam_col = _const3(mat, (0.88, 0.94, 0.96), -140, -320)
    base_col = _lerp(mat, deep_tint, foam_col, shore_foam, 180, -320)
    _prop(base_col, unreal.MaterialProperty.MP_BASE_COLOR)

    rough_water = _lerp(mat, _scalar(mat, 0.035, 0, 80), _scalar(mat, 0.095, 0, 140), dist_fade, 160, 100)
    rough_final = _lerp(mat, rough_water, _scalar(mat, 0.55, 160, 200), shore_foam, 340, 120)
    _prop(rough_final, unreal.MaterialProperty.MP_ROUGHNESS)
    _prop(_scalar(mat, 0.45, 340, 240), unreal.MaterialProperty.MP_SPECULAR)
    _prop(_scalar(mat, 0.0, 340, 320), unreal.MaterialProperty.MP_METALLIC)

    # 6. Gentle 3-octave multi-directional WPO swell (pure analytic VS math, <= 7.2 cm max amplitude)
    wx = _mask(mat, wpos, "r", -1800, 1080)
    wy = _mask(mat, wpos, "g", -1800, 1180)

    def _wpo_oct(kx: float, ky: float, kt: float, amp: float, py: int):
        ph = _sub(
            mat,
            _add(
                mat,
                _mul(mat, wx, _scalar(mat, kx, -1580, py), -1400, py),
                _mul(mat, wy, _scalar(mat, ky, -1580, py + 60), -1400, py + 60),
                -1220,
                py + 20,
            ),
            _mul(mat, tm, _scalar(mat, kt, -1580, py + 120), -1400, py + 120),
            -1040,
            py + 40,
        )
        return _mul(mat, _sin(mat, ph, -860, py + 40), _scalar(mat, amp, -860, py + 120), -680, py + 60)

    w1 = _wpo_oct(0.00038, 0.00022, 0.65, 4.0, 1060)
    w2 = _wpo_oct(-0.00028, 0.00046, 0.85, 2.2, 1260)
    w3 = _wpo_oct(0.00072, -0.00054, -1.05, 1.0, 1460)
    w_sum = _add(mat, _add(mat, w1, w2, -460, 1160), w3, -280, 1260)

    wpo_fade = _one_minus(
        mat,
        _clamp(
            mat,
            _div(mat, _sub(mat, dist, _scalar(mat, 8000.0, -680, 940), -520, 900), _scalar(mat, 32000.0, -520, 980), -360, 900),
            0.0,
            1.0,
            -200,
            900,
        ),
        -40,
        900,
    )
    wpo_z = _mul(mat, w_sum, wpo_fade, 140, 1160)
    _prop(_app3(mat, _scalar(mat, 0.0, 140, 980), _scalar(mat, 0.0, 140, 1040), wpo_z, 340, 1080), unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)

    mel.recompile_material(mat)
    eal.save_loaded_asset(mat)
    print("[Water] Rebuilt /Game/Sandover/M_SandoverOcean with SingleLayerWater.")
    return mat


def assign_ocean_to_maps(ocean_mat: unreal.MaterialInterface) -> None:
    target_maps = (
        "/Game/Maps/L_JakWorld_Hybrid",
        "/Game/Maps/L_JakTrilogy_Launcher",
        "/Game/Maps/L_Sandover_Hybrid",
        "/Game/Jak2/Maps/L_Jak2World_Hybrid",
        "/Game/Jak3/Maps/L_Jak3World_Hybrid",
    )
    for map_path in target_maps:
        if not eal.does_asset_exist(map_path):
            print(f"[Water] Map not present, skipping: {map_path}")
            continue
        level_sub.load_level(map_path)
        assigned = 0
        for actor in list(actor_sub.get_all_level_actors() or []):
            lbl = actor.get_actor_label()
            if ("OceanGrid" in lbl or "Sandover_Ocean" in lbl) and isinstance(actor, unreal.StaticMeshActor):
                smc = actor.static_mesh_component
                smc.set_material(0, ocean_mat)
                smc.set_editor_property("affect_distance_field_lighting", False)
                assigned += 1
        level_sub.save_current_level()
        unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
        print(f"[Water] Updated {assigned} ocean actor(s) and saved {map_path}")


def main() -> None:
    ocean_mat = build_single_layer_ocean()
    assign_ocean_to_maps(ocean_mat)
    print("[Water] SingleLayerWater rebuild complete.")


if __name__ == "__main__":
    main()
