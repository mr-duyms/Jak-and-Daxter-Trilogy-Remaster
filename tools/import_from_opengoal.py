"""Turnkey path-portable UE5.9 / 5.8 importer for a fresh clone after Setup.ps1 extracts an ISO.

Discovers decompiler_out/<game>/levels/ from setup_settings.json -> gamedata/<game>/data -> opengoal/,
authors shared world materials under Active RHI (never use -NullRHI), imports level geometry and
unique Merc2 character/prop GLBs, and generates playable persistent maps + streaming sublevels:
  - /Game/Maps/L_JakTrilogy_Launcher
  - /Game/Maps/L_JakWorld_Hybrid + /Game/Maps/Levels/L_<lvl>   (jak1)
  - /Game/Jak2/Maps/L_Jak2World_Hybrid + /Game/Jak2/Maps/Levels/L_<lvl>
  - /Game/Jak3/Maps/L_Jak3World_Hybrid + /Game/Jak3/Maps/Levels/L_<lvl>

Usage via UnrealEditor-Cmd.exe (Active RHI, omit -NullRHI):
  UnrealEditor-Cmd.exe JakHybridUE/JakHybridUE.uproject /Engine/Maps/Entry ^
    -run=pythonscript "-script=.../tools/import_from_opengoal.py" -unattended -nop4 -nosplash
"""
from __future__ import annotations

import json
import os
import sys
from pathlib import Path
import unreal

REPO_ROOT = Path(__file__).resolve().parents[1]

MASKED_KEYWORDS = (
    "grassclump", "beachgrass", "palmbush", "palm-leaf", "palmtree-beard",
    "strawroof-trim", "leafyground", "haybale-tuft", "spanmoss", "pebble-all",
    "woodsplinters", "fishingpolering", "fishnet", "nucage", "rosebed",
    "rug-edge", "treeside2", "vil2-canvas", "sharktooth", "leaf", "bush",
    "plant", "vine", "flower", "cattail", "fern", "kelp", "coral", "frond",
    "leaves", "foliage", "shrub", "grate", "fence", "chain", "wire", "mesh",
)

JAK1_STARTER_LEVELS = (
    "intro", "training", "village1", "beach", "jungle", "jungleb", "misty", "firecanyon",
)

GAME_SPECS = {
    "jak1": {
        "persistent": "/Game/Maps/L_JakWorld_Hybrid",
        "levels_prefix": "/Game/Maps/Levels",
        "authentic_prefix": "/Game/Authentic",
        "merc_prefix": "/Game/MercActors",
        "sun_intensity": 6.5,
        "sun_color": (1.0, 0.95, 0.86, 1.0),
        "fog_density": 0.00055,
        "ocean_z": -10.0,
    },
    "jak2": {
        "persistent": "/Game/Jak2/Maps/L_Jak2World_Hybrid",
        "levels_prefix": "/Game/Jak2/Maps/Levels",
        "authentic_prefix": "/Game/Jak2/Authentic",
        "merc_prefix": "/Game/Jak2/MercActors",
        "sun_intensity": 5.5,
        "sun_color": (1.0, 0.94, 0.84, 1.0),
        "fog_density": 0.00055,
        "ocean_z": -500.0,
    },
    "jak3": {
        "persistent": "/Game/Jak3/Maps/L_Jak3World_Hybrid",
        "levels_prefix": "/Game/Jak3/Maps/Levels",
        "authentic_prefix": "/Game/Jak3/Authentic",
        "merc_prefix": "/Game/Jak3/MercActors",
        "sun_intensity": 6.5,
        "sun_color": (1.0, 0.95, 0.85, 1.0),
        "fog_density": 0.00045,
        "ocean_z": -500.0,
    },
}

eal = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary
asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
actor_sub = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
level_sub = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)


def resolve_decomp_dir(game: str) -> Path | None:
    ss_path = REPO_ROOT / "setup_settings.json"
    candidates: list[Path] = []
    if ss_path.is_file():
        try:
            cfg = json.loads(ss_path.read_text(encoding="utf-8"))
            for key in (f"{game}_data_root", "jak1_data_root"):
                val = cfg.get(key, "")
                if val:
                    candidates.append(Path(val) / "decompiler_out" / game)
        except Exception:
            pass
    candidates.extend([
        REPO_ROOT / "gamedata" / game / "data" / "decompiler_out" / game,
        REPO_ROOT / "gamedata" / "jak1" / "data" / "decompiler_out" / game,
        REPO_ROOT / "opengoal" / "decompiler_out" / game,
    ])
    for c in candidates:
        if (c / "levels").is_dir():
            return c
    return None


def _link(src, dst, dst_in: str = "", src_out: str = "") -> None:
    if not mel.connect_material_expressions(src, src_out, dst, dst_in):
        raise RuntimeError(f"Material connect failed: {src} -> {dst}[{dst_in}]")


def _prop(expr, mprop, src_out: str = "") -> None:
    if not mel.connect_material_property(expr, src_out, mprop):
        raise RuntimeError(f"Material property connect failed: {mprop}")


def _build_world_material(pkg_dir: str, mat_name: str, masked: bool = False, emissive_eye: bool = False) -> unreal.Material:
    full = f"{pkg_dir}/{mat_name}"
    if eal.does_asset_exist(full):
        loaded = eal.load_asset(full)
        if isinstance(loaded, unreal.Material):
            return loaded
    if not eal.does_directory_exist(pkg_dir):
        eal.make_directory(pkg_dir)

    factory = unreal.MaterialFactoryNew()
    mat = asset_tools.create_asset(mat_name, pkg_dir, unreal.Material, factory)
    mat.set_editor_property("two_sided", True)
    if masked:
        mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_MASKED)

    tex_node = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D, -380, -80)
    tex_node.set_editor_property("parameter_name", "BaseColorTex")

    if emissive_eye:
        _prop(tex_node, unreal.MaterialProperty.MP_BASE_COLOR, "RGB")
        glow = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, -140, 80)
        glow_scale = mel.create_material_expression(mat, unreal.MaterialExpressionConstant, -360, 140)
        glow_scale.set_editor_property("r", 0.35)
        _link(tex_node, glow, "A", "RGB")
        _link(glow_scale, glow, "B")
        _prop(glow, unreal.MaterialProperty.MP_EMISSIVE_COLOR)
        rough = mel.create_material_expression(mat, unreal.MaterialExpressionConstant, -220, 220)
        rough.set_editor_property("r", 0.25)
        _prop(rough, unreal.MaterialProperty.MP_ROUGHNESS)
    else:
        _prop(tex_node, unreal.MaterialProperty.MP_BASE_COLOR, "RGB")
        rough = mel.create_material_expression(mat, unreal.MaterialExpressionScalarParameter, -220, 160)
        rough.set_editor_property("parameter_name", "Roughness")
        rough.set_editor_property("default_value", 0.78)
        _prop(rough, unreal.MaterialProperty.MP_ROUGHNESS)
        if masked:
            _prop(tex_node, unreal.MaterialProperty.MP_OPACITY_MASK, "A")

    mel.recompile_material(mat)
    eal.save_loaded_asset(mat)
    return mat


def ensure_shared_materials():
    opaque = _build_world_material("/Game/Sandover", "M_JakWorldOpaque", masked=False, emissive_eye=False)
    masked = _build_world_material("/Game/Sandover", "M_JakWorldMasked", masked=True, emissive_eye=False)
    eye = _build_world_material("/Game/Sandover", "M_JakEye", masked=False, emissive_eye=True)
    ocean = eal.load_asset("/Game/Sandover/M_SandoverOcean")
    return opaque, masked, eye, (ocean if isinstance(ocean, unreal.Material) else None)


def import_glb_if_missing(glb_path: Path, dest_dir: str, force: bool = False) -> list[str]:
    if not glb_path.is_file() or glb_path.stat().st_size < 256:
        return []
    if force and eal.does_directory_exist(dest_dir):
        eal.delete_directory(dest_dir)
    if eal.does_directory_exist(dest_dir):
        existing = list(eal.list_assets(dest_dir, recursive=True, include_folder=False) or [])
        if any(isinstance(eal.load_asset(p.split(".")[0]), (unreal.StaticMesh, unreal.SkeletalMesh)) for p in existing):
            return existing
    task = unreal.AssetImportTask()
    task.filename = str(glb_path)
    task.destination_path = dest_dir
    task.automated = True
    task.replace_existing = True
    task.replace_existing_settings = True
    task.save = True
    asset_tools.import_asset_tasks([task])
    return list(eal.list_assets(dest_dir, recursive=True, include_folder=False) or [])


def _extract_mi_base_texture(mi: unreal.MaterialInstanceConstant):
    for tn in list(mel.get_texture_parameter_names(mi) or []):
        tex = mel.get_material_instance_texture_parameter_value(mi, tn)
        if tex is not None and "pal-environment" not in tex.get_name().lower():
            return tex
    return None


def reparent_directory_materials(root_dir: str, opaque_mat, masked_mat, eye_mat=None):
    if not eal.does_directory_exist(root_dir):
        return 0
    count = 0
    for ap in list(eal.list_assets(root_dir, recursive=True, include_folder=False) or []):
        obj = eal.load_asset(ap.split(".")[0])
        if not isinstance(obj, unreal.MaterialInstanceConstant):
            continue
        low = obj.get_name().lower()
        tex = _extract_mi_base_texture(obj)
        if tex is None:
            continue
        if "programmer_eye" in low and eye_mat is not None:
            parent = eye_mat
        else:
            parent = masked_mat if ("envmap" not in low and any(k in low for k in MASKED_KEYWORDS)) else opaque_mat
        if obj.get_editor_property("parent") != parent:
            obj.set_editor_property("parent", parent)
        mel.set_material_instance_texture_parameter_value(obj, "BaseColorTex", tex)
        if parent != eye_mat:
            mel.set_material_instance_scalar_parameter_value(obj, "Roughness", 0.85 if any(k in low for k in ("sand", "ground", "dirt", "grass", "rock")) else 0.72)
        mel.update_material_instance(obj)
        count += 1
    return count


def spawn_environment_map(map_path: str, spec: dict, ocean_mat, ocean_z: float, force: bool = False):
    if eal.does_asset_exist(map_path):
        if not force:
            print(f"[import_from_opengoal] Keeping existing map {map_path}")
            return
        level_sub.load_level(map_path)
        for a in list(actor_sub.get_all_level_actors() or []):
            actor_sub.destroy_actor(a)
    else:
        level_sub.new_level(map_path)

    sun = actor_sub.spawn_actor_from_class(unreal.DirectionalLight, unreal.Vector(0, 0, 2000), unreal.Rotator(-40.0, -35.0, 0.0))
    if sun:
        sun.set_actor_label("Sun_DirectionalLight")
        lc = sun.get_component_by_class(unreal.DirectionalLightComponent)
        if lc:
            lc.set_mobility(unreal.ComponentMobility.MOVABLE)
            lc.set_intensity(float(spec["sun_intensity"]))
            lc.set_light_color(unreal.LinearColor(*spec["sun_color"]))
            lc.set_atmosphere_sun_light(True)

    sky_atmo = actor_sub.spawn_actor_from_class(unreal.SkyAtmosphere, unreal.Vector(0, 0, 0), unreal.Rotator(0, 0, 0))
    if sky_atmo:
        sky_atmo.set_actor_label("SkyAtmosphere")

    sky_light = actor_sub.spawn_actor_from_class(unreal.SkyLight, unreal.Vector(0, 0, 1000), unreal.Rotator(0, 0, 0))
    if sky_light:
        sky_light.set_actor_label("SkyLight")
        slc = sky_light.get_component_by_class(unreal.SkyLightComponent)
        if slc:
            slc.set_mobility(unreal.ComponentMobility.MOVABLE)
            slc.set_editor_property("real_time_capture", True)
            slc.set_intensity(1.55)

    fog = actor_sub.spawn_actor_from_class(unreal.ExponentialHeightFog, unreal.Vector(0, 0, 200), unreal.Rotator(0, 0, 0))
    if fog:
        fog.set_actor_label("ExponentialHeightFog")
        fc = fog.get_component_by_class(unreal.ExponentialHeightFogComponent)
        if fc:
            fc.set_fog_density(float(spec["fog_density"]))

    pp = actor_sub.spawn_actor_from_class(unreal.PostProcessVolume, unreal.Vector(0, 0, 0), unreal.Rotator(0, 0, 0))
    if pp:
        pp.set_actor_label("Lumen_PostProcessVolume")
        pp.set_editor_property("unbound", True)
        pps = pp.get_editor_property("settings")
        pps.set_editor_property("override_dynamic_global_illumination_method", True)
        pps.set_editor_property("dynamic_global_illumination_method", unreal.DynamicGlobalIlluminationMethod.LUMEN)
        pps.set_editor_property("override_reflection_method", True)
        pps.set_editor_property("reflection_method", unreal.ReflectionMethod.LUMEN)
        pp.set_editor_property("settings", pps)

    ocean_mesh = eal.load_asset("/Engine/BasicShapes/Plane")
    if isinstance(ocean_mesh, unreal.StaticMesh):
        ocean = actor_sub.spawn_actor_from_class(unreal.StaticMeshActor, unreal.Vector(0.0, 0.0, float(ocean_z)), unreal.Rotator(0, 0, 0))
        if ocean:
            ocean.set_actor_label("Global_OceanGrid")
            ocean.set_actor_scale3d(unreal.Vector(6000.0, 6000.0, 1.0))
            oc = ocean.static_mesh_component
            oc.set_mobility(unreal.ComponentMobility.MOVABLE)
            oc.set_static_mesh(ocean_mesh)
            oc.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
            oc.set_cast_shadow(False)
            if ocean_mat:
                oc.set_material(0, ocean_mat)

    level_sub.save_current_level()
    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
    print(f"[import_from_opengoal] Saved persistent map {map_path}")


def build_streaming_level(game: str, lvl: str, src_glb: Path, opaque_mat, masked_mat, force: bool = False):
    spec = GAME_SPECS[game]
    sub_path = f"{spec['levels_prefix']}/L_{lvl}"
    if not force and eal.does_asset_exist(sub_path):
        return
    dest_dir = f"{spec['authentic_prefix']}/{lvl}"
    imported = import_glb_if_missing(src_glb, dest_dir, force=force)
    reparent_directory_materials(dest_dir, opaque_mat, masked_mat)
    if eal.does_asset_exist(sub_path):
        level_sub.load_level(sub_path)
        for a in list(actor_sub.get_all_level_actors() or []):
            actor_sub.destroy_actor(a)
    else:
        level_sub.new_level(sub_path)
    for ap in imported:
        sm = eal.load_asset(ap.split(".")[0])
        if not isinstance(sm, unreal.StaticMesh):
            continue
        ns = sm.get_editor_property("nanite_settings")
        if ns and ns.get_editor_property("enabled"):
            ns.set_editor_property("enabled", False)
            sm.set_editor_property("nanite_settings", ns)
        act = actor_sub.spawn_actor_from_class(unreal.StaticMeshActor, unreal.Vector(0, 0, 0), unreal.Rotator(0, 0, 0))
        if act:
            act.static_mesh_component.set_static_mesh(sm)
            act.static_mesh_component.set_mobility(unreal.ComponentMobility.STATIC)
            act.static_mesh_component.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
    level_sub.save_current_level()
    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
    print(f"[import_from_opengoal:{game}] Saved streaming sublevel {sub_path}")


def _arg(args: list[str], flag: str, default: str = "") -> str:
    for i, a in enumerate(args):
        if a == flag and i + 1 < len(args):
            return args[i + 1]
        if a.startswith(flag + "="):
            return a.split("=", 1)[1]
    return default


def main():
    args = os.environ.get("JAK_PY_ARGS", "").split() + sys.argv[1:]
    force = "--force" in args
    game = _arg(args, "--game", "jak1").lower()
    if game not in GAME_SPECS:
        raise ValueError(f"Unsupported --game '{game}' (expected jak1|jak2|jak3)")

    opaque_mat, masked_mat, eye_mat, ocean_mat = ensure_shared_materials()
    spec = GAME_SPECS[game]
    spawn_environment_map("/Game/Maps/L_JakTrilogy_Launcher", GAME_SPECS["jak1"], ocean_mat, -45.0, force=force)
    spawn_environment_map(spec["persistent"], spec, ocean_mat, spec["ocean_z"], force=force)

    decomp_dir = resolve_decomp_dir(game)
    if not decomp_dir:
        print(f"[import_from_opengoal:{game}] No decompiler_out/{game}/levels folder found; run Setup.ps1 extract first.")
        return

    levels_root = decomp_dir / "levels"
    bg_map = {p.parent.name.lower(): p for p in sorted(levels_root.rglob("*-background.glb")) if p.stat().st_size >= 256}
    lvls_csv = _arg(args, "--levels", "")
    if lvls_csv:
        wanted = [x.strip().lower() for x in lvls_csv.split(",") if x.strip()]
    elif "--all" in args:
        wanted = sorted(bg_map.keys())
    elif game == "jak1":
        wanted = [lvl for lvl in JAK1_STARTER_LEVELS if lvl in bg_map]
    else:
        wanted = sorted(bg_map.keys())[:8]

    for lvl in wanted:
        if lvl in bg_map:
            build_streaming_level(game, lvl, bg_map[lvl], opaque_mat, masked_mat, force=force)

    # Import core/unique LOD0 actors
    merc_glbs: dict[str, Path] = {}
    for p in sorted(levels_root.rglob("*-lod0.glb")):
        if p.stat().st_size >= 256:
            merc_glbs.setdefault(p.stem[:-5].lower(), p)
    for key, glb in sorted(merc_glbs.items()):
        dest = f"{spec['merc_prefix']}/{key}"
        if import_glb_if_missing(glb, dest, force=force):
            reparent_directory_materials(dest, opaque_mat, masked_mat, eye_mat)

    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
    print(f"[import_from_opengoal:{game}] Complete (levels={len(wanted)}, merc={len(merc_glbs)})")


if __name__ == "__main__":
    main()
