"""Active-RHI UE 5.9 importer for the 7 calibrated Jak II Zoomer skins and the
additive emissive VFX master material (/Game/Vehicles/ZoomerSkins/M_ZoomerVFX_Additive).

Run via active-RHI UnrealEditor.exe (NO -NullRHI, NO -unattended):
  "C:/Program Files/Epic Games/UE_5.9/Engine/Binaries/Win64/UnrealEditor.exe" \
    JakHybridUE/JakHybridUE.uproject /Engine/Maps/Entry \
    -ExecCmds="py <repo>/tools/import_zoomer_skins_ue.py" \
    -nop4 -nosplash
"""
from __future__ import annotations

import json
import sys
import traceback
from pathlib import Path

import unreal

REPO_ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO_ROOT / "tools"))

import import_highres_trilogy_skins_ue as hri  # noqa: E402

ZOOMER_ROOT = REPO_ROOT / "JakHybridUE" / "RawAssets" / "ZoomerSkins"
MANIFEST_PATH = ZOOMER_ROOT / "zoomer_vfx_manifest.json"
UE_BASE_DIR = "/Game/Vehicles/ZoomerSkins"
VFX_MAT_NAME = "M_ZoomerVFX_Additive"


def log(msg: str) -> None:
    print(f"[ZoomerImport] {msg}", flush=True)


def create_zoomer_vfx_material() -> unreal.Material:
    eal = unreal.EditorAssetLibrary
    mel = unreal.MaterialEditingLibrary
    mat_path = f"{UE_BASE_DIR}/{VFX_MAT_NAME}"
    eal.make_directory(UE_BASE_DIR)

    if eal.does_asset_exist(mat_path):
        eal.delete_asset(mat_path)

    asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
    factory = unreal.MaterialFactoryNew()
    mat = asset_tools.create_asset(VFX_MAT_NAME, UE_BASE_DIR, unreal.Material, factory)
    if not isinstance(mat, unreal.Material):
        raise RuntimeError(f"Failed to create {mat_path}")

    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_ADDITIVE)
    mat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    mat.set_editor_property("two_sided", True)

    def _node(cls, x: int, y: int):
        return mel.create_material_expression(mat, cls, x, y)

    # Parameters
    core_col = _node(unreal.MaterialExpressionVectorParameter, -760, -280)
    core_col.set_editor_property("parameter_name", "CoreColor")
    core_col.set_editor_property("default_value", unreal.LinearColor(1.0, 0.94, 0.62, 1.0))

    outer_col = _node(unreal.MaterialExpressionVectorParameter, -760, -80)
    outer_col.set_editor_property("parameter_name", "OuterColor")
    outer_col.set_editor_property("default_value", unreal.LinearColor(1.0, 0.35, 0.06, 1.0))

    intensity = _node(unreal.MaterialExpressionScalarParameter, -760, 120)
    intensity.set_editor_property("parameter_name", "Intensity")
    intensity.set_editor_property("default_value", 8.0)

    pulse_speed = _node(unreal.MaterialExpressionScalarParameter, -960, 300)
    pulse_speed.set_editor_property("parameter_name", "PulseSpeed")
    pulse_speed.set_editor_property("default_value", 22.0)

    pulse_amt = _node(unreal.MaterialExpressionScalarParameter, -760, 440)
    pulse_amt.set_editor_property("parameter_name", "PulseAmount")
    pulse_amt.set_editor_property("default_value", 0.16)

    # Guaranteed A/B-pin soft core-to-edge glow: pow(saturate(abs(dot(CameraVectorWS, VertexNormalWS))), 2)
    cam_vec = _node(unreal.MaterialExpressionCameraVectorWS, -980, -480)
    vtx_nrm = _node(unreal.MaterialExpressionVertexNormalWS, -980, -340)
    dot_n = _node(unreal.MaterialExpressionDotProduct, -760, -420)
    abs_n = _node(unreal.MaterialExpressionAbs, -580, -420)
    sat_n = _node(unreal.MaterialExpressionSaturate, -420, -420)
    edge_sq = _node(unreal.MaterialExpressionMultiply, -260, -420)

    def _conn(a, a_out: str, b, b_in: str) -> None:
        ok = mel.connect_material_expressions(a, a_out, b, b_in)
        if not ok:
            raise RuntimeError(f"Failed connect_material_expressions: {a.get_name()}.{a_out} -> {b.get_name()}.{b_in}")

    _conn(cam_vec, "", dot_n, "A")
    _conn(vtx_nrm, "", dot_n, "B")
    _conn(dot_n, "", abs_n, "")
    _conn(abs_n, "", sat_n, "")
    _conn(sat_n, "", edge_sq, "A")
    _conn(sat_n, "", edge_sq, "B")

    color_lerp = _node(unreal.MaterialExpressionLinearInterpolate, -420, -180)
    _conn(outer_col, "", color_lerp, "A")
    _conn(core_col, "", color_lerp, "B")
    _conn(edge_sq, "", color_lerp, "Alpha")

    # Flicker pulse: 1.0 + PulseAmount * sin(Time * PulseSpeed)
    tm = _node(unreal.MaterialExpressionTime, -960, 220)
    tm_mul = _node(unreal.MaterialExpressionMultiply, -760, 260)
    _conn(tm, "", tm_mul, "A")
    _conn(pulse_speed, "", tm_mul, "B")

    sin_n = _node(unreal.MaterialExpressionSine, -600, 260)
    _conn(tm_mul, "", sin_n, "")

    pulse_mul = _node(unreal.MaterialExpressionMultiply, -440, 320)
    _conn(sin_n, "", pulse_mul, "A")
    _conn(pulse_amt, "", pulse_mul, "B")

    one_c = _node(unreal.MaterialExpressionConstant, -440, 220)
    one_c.set_editor_property("r", 1.0)

    pulse_add = _node(unreal.MaterialExpressionAdd, -280, 260)
    _conn(one_c, "", pulse_add, "A")
    _conn(pulse_mul, "", pulse_add, "B")

    # Combine Intensity * Pulse * EdgeFalloff * ColorLerp -> EmissiveColor
    mul_int = _node(unreal.MaterialExpressionMultiply, -140, 120)
    _conn(intensity, "", mul_int, "A")
    _conn(pulse_add, "", mul_int, "B")

    mul_fall = _node(unreal.MaterialExpressionMultiply, 0, -40)
    _conn(mul_int, "", mul_fall, "A")
    _conn(edge_sq, "", mul_fall, "B")

    final_mul = _node(unreal.MaterialExpressionMultiply, 160, -140)
    _conn(color_lerp, "", final_mul, "A")
    _conn(mul_fall, "", final_mul, "B")

    if not mel.connect_material_property(final_mul, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR):
        raise RuntimeError("Failed connecting final_mul -> MP_EMISSIVE_COLOR")
    mel.recompile_material(mat)
    stats = mel.get_statistics(mat)
    eal.save_loaded_asset(mat)
    log(f"Created & compiled additive VFX master material: {mat_path} | blend={mat.get_editor_property('blend_mode')} shading={mat.get_editor_property('shading_model')} stats={stats}")
    return mat


def main() -> int:
    import os
    vfx_only = ("--vfx-only" in sys.argv) or (os.environ.get("JAK_ZOOMER_VFX_ONLY", "0").strip() == "1")
    eal = unreal.EditorAssetLibrary
    mel = unreal.MaterialEditingLibrary

    if vfx_only:
        create_zoomer_vfx_material()
        unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
        log("=== ZOOMER VFX MATERIAL ONLY COMPLETE ===")
        return 0

    if not MANIFEST_PATH.is_file():
        raise FileNotFoundError(f"Missing zoomer manifest: {MANIFEST_PATH}")

    opaque_mat = eal.load_asset("/Game/Sandover/M_JakWorldOpaque")
    masked_mat = eal.load_asset("/Game/Sandover/M_JakWorldMasked")
    if not all(isinstance(m, unreal.Material) for m in (opaque_mat, masked_mat)):
        raise RuntimeError("Missing /Game/Sandover/M_JakWorldOpaque or M_JakWorldMasked")
    hri.ensure_root_material_flags(opaque_mat)
    hri.ensure_root_material_flags(masked_mat)

    manifest = json.loads(MANIFEST_PATH.read_text(encoding="utf-8"))
    zoomers = [z for z in manifest.get("zoomers", []) if int(z.get("skin_idx", 0)) > 0]

    ok = 0
    for z in zoomers:
        src_glb = REPO_ROOT / z["glb"]
        dest_dir = f"{UE_BASE_DIR}/{z['ue_dir']}"
        if hri.import_and_wire_one(
            "jak2",
            src_glb.name,
            dest_dir,
            "",
            "",
            opaque_mat,
            masked_mat,
            None,
            {},
            src_glb_override=src_glb,
        ):
            # Give painted metal vehicle hulls crisp semi-gloss roughness
            for ap in list(eal.list_assets(dest_dir, recursive=True, include_folder=False) or []):
                obj = eal.load_asset(ap.split(".")[0])
                if isinstance(obj, unreal.MaterialInstanceConstant):
                    mel.set_material_instance_scalar_parameter_value(obj, "Roughness", 0.42)
                    mel.update_material_instance(obj)
                    eal.save_loaded_asset(obj)
            ok += 1
            log(f"Imported & tuned roughness: {dest_dir}")
        else:
            log(f"ERROR: Failed importing {src_glb}")

    create_zoomer_vfx_material()
    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
    log(f"=== ZOOMER SKINS IMPORT COMPLETE: {ok}/{len(zoomers)} SkeletalMeshes + {VFX_MAT_NAME} ===")
    return 0 if ok == len(zoomers) else 1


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
