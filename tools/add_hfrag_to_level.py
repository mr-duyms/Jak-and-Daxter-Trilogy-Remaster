"""Attach an HFRAG heightfield GLB onto an existing UE5 streaming sublevel (e.g. L_wasintro, L_desert).

Reuses compiled shared materials and helpers from tools/build_game_levels.py.
Never authors master UMaterial assets under -NullRHI.

Usage via UnrealEditor-Cmd.exe:
  UnrealEditor-Cmd.exe JakHybridUE.uproject -run=pythonscript "-script=.../add_hfrag_to_level.py" -unattended -nop4 -nosplash -NullRHI -- --game jak3 --level wasintro --glb .../wasintro-hfrag.glb
"""
from __future__ import annotations

import os
import sys
from pathlib import Path
import unreal

TOOLS_DIR = Path(__file__).resolve().parent
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

import build_game_levels as bgl  # noqa: E402


def _get_arg(args: list[str], flag: str, default: str = "") -> str:
    for i, a in enumerate(args):
        if a == flag and (i + 1) < len(args):
            return args[i + 1]
    return default


def main():
    args = os.environ.get("JAK_PY_ARGS", "").split() + sys.argv[1:]
    game = _get_arg(args, "--game", "jak3").lower()
    lvl = _get_arg(args, "--level", "").lower()
    glb_str = _get_arg(args, "--glb", "")
    if not lvl or not glb_str:
        print("[ERROR] Missing --level or --glb")
        return

    glb_path = Path(glb_str)
    if not glb_path.is_file():
        print(f"[ERROR] HFRAG GLB not found: {glb_path}")
        return

    ue_ns = bgl.GAME_CONFIG[game]["ue_ns"]
    sub_path = f"/Game/{ue_ns}/Maps/Levels/L_{lvl}"
    if not bgl.eal.does_asset_exist(sub_path):
        print(f"[ERROR] Target sublevel does not exist: {sub_path}")
        return

    opaque_mat, masked_mat = bgl.load_compiled_shared_materials()[:2]
    dest_dir = f"/Game/{ue_ns}/Authentic/{lvl}_hfrag"

    print(f"=== [add_hfrag] Importing {glb_path.name} -> {dest_dir} ===")
    imported = bgl.import_glb_if_missing(glb_path, dest_dir, force=True)
    meshes = bgl.disable_nanite_on_static_meshes(imported)
    op, mk, sk = bgl.reparent_directory_materials(dest_dir, opaque_mat, masked_mat, None)
    for ap in list(bgl.eal.list_assets(dest_dir, recursive=True, include_folder=False) or []):
        mi = bgl.eal.load_asset(ap.split(".")[0])
        if isinstance(mi, unreal.MaterialInstanceConstant):
            bgl.mel.set_material_instance_scalar_parameter_value(mi, "Roughness", 0.92)
            bgl.mel.update_material_instance(mi)
    print(f"  [add_hfrag] Reparented materials: opaque={op}, masked={mk}, skipped={sk}, meshes={len(meshes)}")

    bgl.level_sub.load_level(sub_path)
    tag_prefix = f"{lvl}_hfrag_"
    for act in list(bgl.actor_sub.get_all_level_actors() or []):
        if act and act.get_actor_label().startswith(tag_prefix):
            bgl.actor_sub.destroy_actor(act)

    placed = 0
    for sm in meshes:
        act = bgl.actor_sub.spawn_actor_from_class(
            unreal.StaticMeshActor, unreal.Vector(0.0, 0.0, 0.0), unreal.Rotator(0.0, 0.0, 0.0)
        )
        if act:
            comp = act.static_mesh_component
            comp.set_static_mesh(sm)
            comp.set_mobility(unreal.ComponentMobility.STATIC)
            comp.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
            act.set_actor_label(f"{tag_prefix}{sm.get_name()}")
            act.set_folder_path(f"{ue_ns}/Authentic/{lvl}_hfrag")
            placed += 1

    bgl.save_current_level_and_dirty()
    print(f"=== [add_hfrag] Updated {sub_path} (hfrag placed={placed}) ===")


if __name__ == "__main__":
    main()
