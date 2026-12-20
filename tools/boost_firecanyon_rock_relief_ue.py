"""Inspect and boost Fire Canyon rock/cliff height-map POM relief in UE 5.9.

Scans /Game/Authentic/firecanyon MaterialInstanceConstants, reports each MI's
parent material, BaseColorTex, ORMTex (height map packed in B channel), and
current POMHeightRatio, then updates Fire Canyon rock/cliff MIs to 0.055 and
cracked floor MIs to 0.028.

Run via Active-RHI UnrealEditor.exe (never -NullRHI):
  UnrealEditor.exe JakHybridUE/JakHybridUE.uproject /Engine/Maps/Entry \
    -ExecutePythonScript=<repo>/tools/boost_firecanyon_rock_relief_ue.py \
    -nop4 -nosplash -abslog=<repo>/logs/boost_firecanyon_pom.log
"""
from __future__ import annotations

import os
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


def main() -> None:
    eal = unreal.EditorAssetLibrary
    mel = unreal.MaterialEditingLibrary
    scan_dir = "/Game/Authentic/firecanyon"
    if not eal.does_directory_exist(scan_dir):
        unreal.log_error(f"[FireCanyonPOM] Missing directory: {scan_dir}")
        return

    updated = 0
    total_mi = 0
    missing_orm = []
    non_pom_rocks = []
    for ap in sorted(eal.list_assets(scan_dir, recursive=True, include_folder=False) or []):
        pkg = ap.split(".")[0]
        obj = eal.load_asset(pkg)
        if not isinstance(obj, unreal.MaterialInstanceConstant):
            continue
        total_mi += 1
        parent = obj.get_editor_property("parent")
        parent_name = parent.get_name() if parent else "None"
        bc = _safe_tex(obj, "BaseColorTex") or _safe_tex(obj, "DiffuseTex")
        orm = _safe_tex(obj, "ORMTex") or _safe_tex(obj, "ORMObj")
        old_pom = _safe_scalar(obj, "POMHeightRatio")
        bc_name = bc.get_name() if bc else "None"
        orm_name = orm.get_name() if orm else "None"
        mi_name = obj.get_name()

        target_pom = None
        pref = bc_name[:-3] if bc_name.endswith("_BC") else bc_name
        if pref in ROCK_PREFIXES or ("rock" in mi_name.lower() or "cliff" in mi_name.lower()):
            if pref in ROCK_PREFIXES:
                target_pom = 0.055
            elif "fcn_" in pref.lower():
                target_pom = 0.055
        if pref in FLOOR_PREFIXES:
            target_pom = 0.028

        if target_pom is not None:
            has_pom_parent = "opaque" in parent_name.lower() or "pbr" in parent_name.lower()
            unreal.log(
                f"[FireCanyonPOM] MI={mi_name} parent={parent_name} BC={bc_name} ORM={orm_name} "
                f"oldPOM={old_pom} -> newPOM={target_pom}"
            )
            if orm is None:
                missing_orm.append(f"{mi_name} (BC={bc_name}, parent={parent_name})")
            if not has_pom_parent:
                non_pom_rocks.append(f"{mi_name} (parent={parent_name})")
            mel.set_material_instance_scalar_parameter_value(obj, "POMHeightRatio", target_pom)
            mel.update_material_instance(obj)
            eal.save_loaded_asset(obj)
            updated += 1
        elif "rock" in mi_name.lower() or "cliff" in mi_name.lower():
            unreal.log_warning(
                f"[FireCanyonPOM] SKIP rock MI={mi_name} parent={parent_name} BC={bc_name} ORM={orm_name} oldPOM={old_pom}"
            )

    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(False, True)
    unreal.log(
        f"[FireCanyonPOM] SUMMARY total_mi={total_mi} updated={updated} "
        f"missing_orm={len(missing_orm)} non_pom_rocks={len(non_pom_rocks)}"
    )
    for m in missing_orm:
        unreal.log_warning(f"[FireCanyonPOM] MISSING_ORM: {m}")
    for m in non_pom_rocks:
        unreal.log_warning(f"[FireCanyonPOM] NON_POM_PARENT: {m}")
    unreal.SystemLibrary.quit_editor()


if __name__ == "__main__":
    main()
