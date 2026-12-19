"""Manifest-driven Unreal 5.8 asset & level builder for the Jak Trilogy (Hub + Jak 2 + Jak 3).

NEVER touches Jak 1 maps/assets and NEVER authors/saves master UMaterial assets under -NullRHI:
strictly reuses already-compiled /Game/Sandover/{M_JakWorldOpaque,M_JakWorldMasked,M_JakEye,M_SandoverOcean}.

Usage via UnrealEditor-Cmd.exe:
  UnrealEditor-Cmd.exe JakHybridUE.uproject -run=pythonscript "-script=.../build_game_levels.py" -unattended -nop4 -nosplash -NullRHI -- --launcher-only
  UnrealEditor-Cmd.exe JakHybridUE.uproject -run=pythonscript "-script=.../build_game_levels.py" -unattended -nop4 -nosplash -NullRHI -- --game jak2 --persistent-only
  UnrealEditor-Cmd.exe JakHybridUE.uproject -run=pythonscript "-script=.../build_game_levels.py" -unattended -nop4 -nosplash -NullRHI -- --game jak2 --ui-only
  UnrealEditor-Cmd.exe JakHybridUE.uproject -run=pythonscript "-script=.../build_game_levels.py" -unattended -nop4 -nosplash -NullRHI -- --game jak2 --levels prison,forexita,ctywide,ctyport
  UnrealEditor-Cmd.exe JakHybridUE.uproject -run=pythonscript "-script=.../build_game_levels.py" -unattended -nop4 -nosplash -NullRHI -- --game jak2 --merc-only --merc-keys jakb,daxter
  UnrealEditor-Cmd.exe JakHybridUE.uproject -run=pythonscript "-script=.../build_game_levels.py" -unattended -nop4 -nosplash -NullRHI -- --game jak3 --all --batch-index 0 --batch-size 15
"""
from __future__ import annotations

import json
import os
import shutil
import struct
import sys
from pathlib import Path
import unreal

MAX_BG_MESH_NODES = 350

ROOT_DIR = Path(__file__).resolve().parents[1]


def _resolve_decomp_out() -> Path:
    ss_path = ROOT_DIR / "setup_settings.json"
    if ss_path.is_file():
        try:
            cfg = json.loads(ss_path.read_text(encoding="utf-8"))
            j1_root = cfg.get("jak1_data_root", "")
            if j1_root:
                cand = Path(j1_root) / "decompiler_out"
                if cand.is_dir():
                    return cand
        except Exception:
            pass
    gd = ROOT_DIR / "gamedata" / "jak1" / "data" / "decompiler_out"
    if gd.is_dir():
        return gd
    return ROOT_DIR / "opengoal" / "decompiler_out"


DECOMP_OUT = _resolve_decomp_out()
RAW_DIR = ROOT_DIR / "JakHybridUE" / "RawAssets"

GAME_CONFIG = {
    "jak2": {
        "ue_ns": "Jak2",
        "persistent_map": "/Game/Jak2/Maps/L_Jak2World_Hybrid",
        "sun_intensity": 5.5,
        "sun_color": (1.0, 0.94, 0.84, 1.0),
        "fog_density": 0.00055,
        "exposure_bias": 0.25,
        "bloom_intensity": 0.28,
    },
    "jak3": {
        "ue_ns": "Jak3",
        "persistent_map": "/Game/Jak3/Maps/L_Jak3World_Hybrid",
        "sun_intensity": 6.5,
        "sun_color": (1.0, 0.95, 0.85, 1.0),
        "fog_density": 0.00045,
        "exposure_bias": 0.22,
        "bloom_intensity": 0.26,
    },
    "jakx": {
        "ue_ns": "JakX",
        "persistent_map": "/Game/JakX/Maps/L_JakXWorld_Hybrid",
        "sun_intensity": 6.0,
        "sun_color": (1.0, 0.90, 0.80, 1.0),
        "fog_density": 0.00050,
        "exposure_bias": 0.24,
        "bloom_intensity": 0.30,
    },
}

MASKED_KEYWORDS = (
    "grassclump",
    "beachgrass",
    "palmbush",
    "palm-leaf",
    "palmtree-beard",
    "strawroof-trim",
    "leafyground",
    "haybale-tuft",
    "spanmoss",
    "pebble-all",
    "woodsplinters",
    "fishingpolering",
    "fishnet",
    "nucage",
    "rosebed",
    "rug-edge",
    "treeside2",
    "vil2-canvas",
    "sharktooth",
    "leaf",
    "bush",
    "plant",
    "vine",
    "flower",
    "cattail",
    "fern",
    "kelp",
    "coral",
    "frond",
    "leaves",
    "foliage",
    "shrub",
    "grate",
    "fence",
    "chain",
    "wire",
    "mesh",
    "grass",
    "twig",
    "weed",
    "canopy",
    "treetop",
    "banner",
    "grill",
    "lilly",
    "fray",
    "palm",
)

asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
eal = unreal.EditorAssetLibrary
actor_sub = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
level_sub = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
mel = unreal.MaterialEditingLibrary


def load_compiled_shared_materials():
    opaque = eal.load_asset("/Game/Sandover/M_JakWorldOpaque")
    masked = eal.load_asset("/Game/Sandover/M_JakWorldMasked")
    eye = eal.load_asset("/Game/Sandover/M_JakEye")
    ocean = eal.load_asset("/Game/Sandover/M_SandoverOcean")
    if not isinstance(opaque, unreal.Material) or not isinstance(masked, unreal.Material):
        raise RuntimeError(
            "Missing compiled /Game/Sandover/M_JakWorldOpaque or M_JakWorldMasked! "
            "Never author master materials under -NullRHI."
        )
    return opaque, masked, eye if isinstance(eye, unreal.Material) else None, ocean if isinstance(ocean, unreal.Material) else None


def reset_or_create_level(map_path: str):
    if eal.does_asset_exist(map_path):
        level_sub.load_level(map_path)
        for existing in list(actor_sub.get_all_level_actors() or []):
            actor_sub.destroy_actor(existing)
    else:
        level_sub.new_level(map_path)


def save_current_level_and_dirty():
    level_sub.save_current_level()
    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)


def import_glb_if_missing(glb_path: Path, dest_dir: str, force: bool = False) -> list[str]:
    if not glb_path.exists() or glb_path.stat().st_size == 0:
        print(f"[WARN] Missing/empty GLB: {glb_path}")
        return []
    if force and eal.does_directory_exist(dest_dir):
        eal.delete_directory(dest_dir)
    if eal.does_directory_exist(dest_dir):
        existing = list(eal.list_assets(dest_dir, recursive=True, include_folder=False) or [])
        if any(
            isinstance(eal.load_asset(p.split(".")[0]), (unreal.StaticMesh, unreal.SkeletalMesh))
            for p in existing
        ):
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
    def _valid_diffuse(tex):
        if tex is None:
            return None
        tn = tex.get_name().lower()
        if "pal-environment" in tn or "envmap-strength" in tn:
            return None
        return tex

    tex_names = list(mel.get_texture_parameter_names(mi) or [])
    for pref in ("BaseColorTex", "BaseColorTexture", "BaseColor", "Albedo", "Diffuse"):
        for tn in tex_names:
            if str(tn).lower() == pref.lower():
                tex = _valid_diffuse(mel.get_material_instance_texture_parameter_value(mi, tn))
                if tex is not None:
                    return tex
    for tn in tex_names:
        low = str(tn).lower()
        if "base" in low or "color" in low or "albedo" in low or "diff" in low:
            tex = _valid_diffuse(mel.get_material_instance_texture_parameter_value(mi, tn))
            if tex is not None:
                return tex
    for tn in tex_names:
        tex = _valid_diffuse(mel.get_material_instance_texture_parameter_value(mi, tn))
        if tex is not None:
            return tex
    return None


def reparent_directory_materials(root_dir: str, opaque_mat, masked_mat, eye_mat=None):
    if not eal.does_directory_exist(root_dir):
        return 0, 0, 0
    op_cnt, mk_cnt, sk_cnt = 0, 0, 0
    for ap in list(eal.list_assets(root_dir, recursive=True, include_folder=False) or []):
        obj = eal.load_asset(ap.split(".")[0])
        if not isinstance(obj, unreal.MaterialInstanceConstant):
            continue
        low = obj.get_name().lower()
        base_tex = _extract_mi_base_texture(obj)
        if "programmer_eye" in low and eye_mat is not None:
            target_parent = eye_mat
        else:
            if base_tex is None:
                sk_cnt += 1
                continue
            is_masked = ("envmap" not in low) and any(kw in low for kw in MASKED_KEYWORDS)
            target_parent = masked_mat if is_masked else opaque_mat
        if obj.get_editor_property("parent") != target_parent:
            obj.set_editor_property("parent", target_parent)
        if base_tex is not None:
            mel.set_material_instance_texture_parameter_value(obj, "BaseColorTex", base_tex)
        if target_parent == eye_mat:
            mel.set_material_instance_vector_parameter_value(
                obj, "EyeUVRect", unreal.LinearColor(0.0, 0.0, 1.0, 1.0)
            )
        else:
            rough_val = 0.85 if any(k in low for k in ("sand", "ground", "dirt", "grass", "rock", "snow", "desert", "stone")) else 0.70
            mel.set_material_instance_scalar_parameter_value(obj, "Roughness", rough_val)
        if "/authentic/" in root_dir.lower() and isinstance(base_tex, unreal.Texture2D):
            if (base_tex.get_editor_property("address_x") != unreal.TextureAddress.TA_WRAP or
                    base_tex.get_editor_property("address_y") != unreal.TextureAddress.TA_WRAP):
                base_tex.set_editor_property("address_x", unreal.TextureAddress.TA_WRAP)
                base_tex.set_editor_property("address_y", unreal.TextureAddress.TA_WRAP)
        mel.update_material_instance(obj)
        if target_parent == masked_mat:
            mk_cnt += 1
        else:
            op_cnt += 1
    return op_cnt, mk_cnt, sk_cnt


def disable_nanite_on_static_meshes(asset_paths: list[str]) -> list[unreal.StaticMesh]:
    meshes: list[unreal.StaticMesh] = []
    for ap in asset_paths:
        obj = eal.load_asset(ap.split(".")[0])
        if not isinstance(obj, unreal.StaticMesh):
            continue
        try:
            ns = obj.get_editor_property("nanite_settings")
            if ns and ns.get_editor_property("enabled"):
                ns.set_editor_property("enabled", False)
                obj.set_editor_property("nanite_settings", ns)
        except Exception:
            pass
        meshes.append(obj)
    return meshes


def spawn_pass16_environment(
    ocean_mat,
    sun_intensity: float,
    sun_color: tuple[float, float, float, float],
    sun_rot: tuple[float, float, float],
    fog_density: float,
    exposure_bias: float,
    bloom_intensity: float,
    film_slope: float = 0.82,
    film_toe: float = 0.50,
    ocean_z: float = -500.0,
    fog_inscatter_color: tuple[float, float, float, float] | None = None,
):
    sun = actor_sub.spawn_actor_from_class(
        unreal.DirectionalLight,
        unreal.Vector(0.0, 0.0, 2000.0),
        unreal.Rotator(roll=float(sun_rot[2]), pitch=float(sun_rot[0]), yaw=float(sun_rot[1])),
    )
    if sun:
        sun.set_actor_label("Sun_DirectionalLight")
        sun.set_folder_path("Lighting")
        lc = sun.get_component_by_class(unreal.DirectionalLightComponent)
        if lc:
            lc.set_mobility(unreal.ComponentMobility.MOVABLE)
            lc.set_intensity(float(sun_intensity))
            lc.set_light_color(unreal.LinearColor(*sun_color))
            lc.set_cast_shadows(True)
            lc.set_atmosphere_sun_light(True)
            lc.set_enable_light_shaft_bloom(True)
            lc.set_bloom_scale(0.22)
            lc.set_bloom_threshold(1.15)
            lc.set_bloom_tint(unreal.Color(255, 228, 178, 255))
            lc.set_light_source_angle(1.8)

    moon = actor_sub.spawn_actor_from_class(
        unreal.DirectionalLight,
        unreal.Vector(0.0, 0.0, 600.0),
        unreal.Rotator(roll=0.0, pitch=-25.0, yaw=45.0),
    )
    if moon:
        moon.set_actor_label("Jak_MoonLight")
        moon.set_folder_path("Lighting")
        mc = moon.get_component_by_class(unreal.DirectionalLightComponent)
        if mc:
            mc.set_mobility(unreal.ComponentMobility.MOVABLE)
            mc.set_light_color(unreal.LinearColor(0.45, 0.62, 1.0, 1.0))
            mc.set_intensity(0.0)
            mc.set_cast_shadows(True)
            mc.set_atmosphere_sun_light(False)
            mc.set_forward_shading_priority(0)

    sky_atmo = actor_sub.spawn_actor_from_class(
        unreal.SkyAtmosphere, unreal.Vector(0.0, 0.0, 0.0), unreal.Rotator(roll=0.0, pitch=0.0, yaw=0.0)
    )
    if sky_atmo:
        sky_atmo.set_actor_label("SkyAtmosphere")
        sky_atmo.set_folder_path("Lighting")
        sac = sky_atmo.get_component_by_class(unreal.SkyAtmosphereComponent)
        if sac:
            sac.set_rayleigh_scattering_scale(0.036)
            sac.set_mie_scattering_scale(0.0055)
            sac.set_mie_anisotropy(0.82)

    cloud_mat = unreal.load_asset("/Engine/EngineSky/VolumetricClouds/m_SimpleVolumetricCloud_Inst")
    if not cloud_mat:
        cloud_mat = unreal.load_asset("/Engine/EngineSky/VolumetricClouds/m_SimpleVolumetricCloud")
    vc = actor_sub.spawn_actor_from_class(
        unreal.VolumetricCloud, unreal.Vector(0.0, 0.0, 0.0), unreal.Rotator(roll=0.0, pitch=0.0, yaw=0.0)
    )
    if vc:
        vc.set_actor_label("Jak_VolumetricCloud")
        vc.set_folder_path("Lighting")
        vcc = vc.get_component_by_class(unreal.VolumetricCloudComponent)
        if vcc:
            if cloud_mat:
                vcc.set_material(cloud_mat)
            vcc.set_layer_bottom_altitude(2.2)
            vcc.set_layer_height(4.8)
            vcc.set_tracing_start_max_distance(350.0)
            vcc.set_tracing_max_distance(50.0)

    sky_light = actor_sub.spawn_actor_from_class(
        unreal.SkyLight, unreal.Vector(0.0, 0.0, 1000.0), unreal.Rotator(roll=0.0, pitch=0.0, yaw=0.0)
    )
    if sky_light:
        sky_light.set_actor_label("SkyLight")
        sky_light.set_folder_path("Lighting")
        slc = sky_light.get_component_by_class(unreal.SkyLightComponent)
        if slc:
            slc.set_mobility(unreal.ComponentMobility.MOVABLE)
            slc.set_editor_property("real_time_capture", True)
            slc.set_intensity(1.65)
            slc.set_lower_hemisphere_color(unreal.LinearColor(0.14, 0.20, 0.24, 1.0))

    fog = actor_sub.spawn_actor_from_class(
        unreal.ExponentialHeightFog, unreal.Vector(0.0, 0.0, 200.0), unreal.Rotator(roll=0.0, pitch=0.0, yaw=0.0)
    )
    if fog:
        fog.set_actor_label("ExponentialHeightFog")
        fog.set_folder_path("Lighting")
        fc = fog.get_component_by_class(unreal.ExponentialHeightFogComponent)
        if fc:
            fc.set_fog_density(float(fog_density))
            fc.set_fog_height_falloff(0.14)
            fc.set_start_distance(4200.0)
            fc.set_editor_property("enable_volumetric_fog", False)
            if fog_inscatter_color is not None and hasattr(fc, "set_fog_inscattering_color"):
                fc.set_fog_inscattering_color(unreal.LinearColor(*fog_inscatter_color))

    pp = actor_sub.spawn_actor_from_class(
        unreal.PostProcessVolume, unreal.Vector(0.0, 0.0, 0.0), unreal.Rotator(roll=0.0, pitch=0.0, yaw=0.0)
    )
    if pp:
        pp.set_actor_label("Lumen_PostProcessVolume")
        pp.set_folder_path("Lighting")
        pp.set_editor_property("unbound", True)
        pps = pp.get_editor_property("settings")
        pps.set_editor_property("override_dynamic_global_illumination_method", True)
        pps.set_editor_property("dynamic_global_illumination_method", unreal.DynamicGlobalIlluminationMethod.LUMEN)
        pps.set_editor_property("override_reflection_method", True)
        pps.set_editor_property("reflection_method", unreal.ReflectionMethod.LUMEN)
        pps.set_editor_property("override_auto_exposure_bias", True)
        pps.set_editor_property("auto_exposure_bias", float(exposure_bias))
        pps.set_editor_property("override_auto_exposure_min_brightness", True)
        pps.set_editor_property("auto_exposure_min_brightness", -1.0)
        pps.set_editor_property("override_auto_exposure_max_brightness", True)
        pps.set_editor_property("auto_exposure_max_brightness", 2.0)
        pps.set_editor_property("override_bloom_intensity", True)
        pps.set_editor_property("bloom_intensity", float(bloom_intensity))
        pps.set_editor_property("override_bloom_threshold", True)
        pps.set_editor_property("bloom_threshold", 1.18)
        pps.set_editor_property("override_film_slope", True)
        pps.set_editor_property("film_slope", float(film_slope))
        pps.set_editor_property("override_film_toe", True)
        pps.set_editor_property("film_toe", float(film_toe))
        pps.set_editor_property("override_film_shoulder", True)
        pps.set_editor_property("film_shoulder", 0.22)
        pps.set_editor_property("override_color_saturation", True)
        pps.set_editor_property("color_saturation", unreal.Vector4(1.08, 1.08, 1.08, 1.0))
        pps.set_editor_property("override_indirect_lighting_intensity", True)
        pps.set_editor_property("indirect_lighting_intensity", 1.35)
        pps.set_editor_property("override_vignette_intensity", True)
        pps.set_editor_property("vignette_intensity", 0.16)
        pp.set_editor_property("settings", pps)

    ocean_mesh = eal.load_asset("/Game/Sandover/OceanGrid/SM_SandoverOceanGrid/StaticMeshes/SM_SandoverOceanGrid")
    ocean_scale = unreal.Vector(1.0, 1.0, 1.0)
    if not isinstance(ocean_mesh, unreal.StaticMesh):
        ocean_mesh = eal.load_asset("/Engine/BasicShapes/Plane")
        ocean_scale = unreal.Vector(6000.0, 6000.0, 1.0)
    if isinstance(ocean_mesh, unreal.StaticMesh):
        ocean = actor_sub.spawn_actor_from_class(
            unreal.StaticMeshActor, unreal.Vector(0.0, 0.0, float(ocean_z)), unreal.Rotator(0.0, 0.0, 0.0)
        )
        if ocean:
            ocean.set_actor_label("Global_OceanGrid")
            ocean.set_folder_path("Water")
            ocean.set_actor_scale3d(ocean_scale)
            oc = ocean.static_mesh_component
            oc.set_mobility(unreal.ComponentMobility.MOVABLE)
            oc.set_static_mesh(ocean_mesh)
            oc.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
            oc.set_cast_shadow(False)
            oc.set_editor_property("affect_distance_field_lighting", False)
            if ocean_mat:
                oc.set_material(0, ocean_mat)


def build_trilogy_launcher_map(ocean_mat=None):
    map_path = "/Game/Maps/L_JakTrilogy_Launcher"
    print(f"=== [build_game_levels] Building Ambient Live 3D Trilogy Hub Map {map_path} ===")
    reset_or_create_level(map_path)
    if ocean_mat is None:
        ocean_mat = eal.load_asset("/Game/Sandover/M_SandoverOcean")
    spawn_pass16_environment(
        ocean_mat=ocean_mat,
        sun_intensity=8.5,
        sun_color=(1.0, 0.96, 0.88, 1.0),
        sun_rot=(-38.0, -135.0, 0.0),
        fog_density=0.0008,
        exposure_bias=0.15,
        bloom_intensity=0.25,
        film_slope=0.88,
        film_toe=0.55,
        ocean_z=-45.0,
        fog_inscatter_color=(0.55, 0.78, 0.98, 1.0),
    )
    save_current_level_and_dirty()
    print(f"=== Saved {map_path} cleanly ===")


def build_persistent_master(game: str, ocean_mat):
    cfg = GAME_CONFIG[game]
    map_path = cfg["persistent_map"]
    print(f"=== [build_game_levels] Building Persistent Master Map {map_path} ({game}) ===")
    reset_or_create_level(map_path)
    spawn_pass16_environment(
        ocean_mat=ocean_mat,
        sun_intensity=float(cfg["sun_intensity"]),
        sun_color=cfg["sun_color"],
        sun_rot=(-40.0, -28.0, 0.0),
        fog_density=float(cfg["fog_density"]),
        exposure_bias=float(cfg["exposure_bias"]),
        bloom_intensity=float(cfg["bloom_intensity"]),
        film_slope=0.82,
        film_toe=0.50,
        ocean_z=-500.0,
    )
    save_current_level_and_dirty()
    print(f"=== Saved {map_path} cleanly ===")


def _sanitize_ue_asset_name(name: str) -> str:
    return "".join(c if (c.isalnum() or c in "_-") else "_" for c in name)


def import_game_ui(game: str):
    ue_ns = GAME_CONFIG[game]["ue_ns"]
    src_ui = RAW_DIR / ue_ns / "UI"
    if not src_ui.is_dir():
        print(f"[WARN] No UI PNG dir for {game}: {src_ui}")
        return
    dest_dir = f"/Game/{ue_ns}/UI/OGHud"

    def _ui_priority(p: Path) -> int:
        s = str(p).lower()
        if "level-default-minimap" in s:
            return 0
        if "ctywide-minimap" in s:
            return 1
        if "gamefont" in s:
            return 2
        if "progress-minimap" in s:
            return 3
        return 4

    by_stem: dict[str, Path] = {}
    for png in sorted(src_ui.rglob("*.png"), key=lambda p: (_ui_priority(p), str(p))):
        stem = _sanitize_ue_asset_name(png.stem)
        by_stem.setdefault(stem, png)

    tasks = []
    for stem, png in sorted(by_stem.items()):
        if eal.does_asset_exist(f"{dest_dir}/{stem}"):
            continue
        t = unreal.AssetImportTask()
        t.filename = str(png)
        t.destination_path = dest_dir
        t.destination_name = stem
        t.automated = True
        t.replace_existing = True
        t.save = True
        tasks.append(t)
    if tasks:
        asset_tools.import_asset_tasks(tasks)

    updated = 0
    for stem in sorted(by_stem.keys()):
        tex = eal.load_asset(f"{dest_dir}/{stem}")
        if not isinstance(tex, unreal.Texture2D):
            continue
        changed = False
        if tex.get_editor_property("lod_group") != unreal.TextureGroup.TEXTUREGROUP_UI:
            tex.set_editor_property("lod_group", unreal.TextureGroup.TEXTUREGROUP_UI)
            changed = True
        if not tex.get_editor_property("srgb"):
            tex.set_editor_property("srgb", True)
            changed = True
        if changed:
            eal.save_loaded_asset(tex)
            updated += 1
    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
    print(f"[{game}] Imported/verified {len(by_stem)} unique UI PNGs -> {dest_dir} (updated settings: {updated})")


def import_hub_cards():
    tools_dir = ROOT_DIR / "tools"
    dest_dir = "/Game/UI/TrilogyHub"
    mapping = {
        "T_Card_Jak1": tools_dir / "verify_trilogy_jak1.png",
        "T_Card_Jak2": tools_dir / "verify_trilogy_jak2.png",
        "T_Card_Jak3": tools_dir / "verify_trilogy_jak3.png",
    }
    tasks = []
    for asset_name, png_path in mapping.items():
        if not png_path.exists():
            print(f"[WARN] Missing hub card source PNG: {png_path}")
            continue
        t = unreal.AssetImportTask()
        t.filename = str(png_path)
        t.destination_path = dest_dir
        t.destination_name = asset_name
        t.automated = True
        t.replace_existing = True
        t.save = True
        tasks.append(t)
    if tasks:
        asset_tools.import_asset_tasks(tasks)
    for asset_name in mapping:
        tex = eal.load_asset(f"{dest_dir}/{asset_name}")
        if isinstance(tex, unreal.Texture2D):
            tex.set_editor_property("lod_group", unreal.TextureGroup.TEXTUREGROUP_UI)
            tex.set_editor_property("srgb", True)
            eal.save_loaded_asset(tex)
    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
    print(f"[Hub] Imported/updated hub card textures -> {dest_dir}")


def _resolve_game_levels_root(game: str) -> Path:
    repo_local = ROOT_DIR / "opengoal" / "decompiler_out" / game / "levels"
    if repo_local.is_dir():
        return repo_local
    return DECOMP_OUT / game / "levels"


def discover_background_levels(game: str) -> dict[str, Path]:
    levels_root = _resolve_game_levels_root(game)
    found: dict[str, Path] = {}
    for p in sorted(levels_root.rglob("*-background.glb")):
        if p.stat().st_size >= 512:
            found[p.parent.name.lower()] = p
    return found


def discover_unique_merc_glbs(game: str) -> dict[str, Path]:
    levels_root = _resolve_game_levels_root(game)
    chosen: dict[str, Path] = {}
    for p in sorted(levels_root.rglob("*-lod0.glb")):
        if p.parent.name.lower() == "common" or p.stat().st_size < 512:
            continue
        key = p.stem[:-5].lower()
        chosen.setdefault(key, p)
    common_dir = levels_root / "common"
    if common_dir.is_dir():
        for p in sorted(common_dir.glob("*-lod0.glb")):
            if p.stat().st_size < 512:
                continue
            key = p.stem[:-5].lower()
            chosen[key] = p
    # Prefer pre-bound high-res cutscene swaps (tools/rebind_highres_trilogy_characters.py) when present
    hr_dir = REPO_ROOT / "JakHybridUE" / "RawAssets" / "HighResTrilogy" / game
    if hr_dir.is_dir():
        for p in sorted(hr_dir.glob("*.glb")):
            if p.stat().st_size >= 512:
                chosen[p.stem.lower()] = p
    return chosen


def _count_glb_mesh_nodes(glb_path: Path) -> int:
    try:
        with glb_path.open("rb") as f:
            hdr = f.read(20)
            if len(hdr) < 20:
                return 0
            c0_len, _ = struct.unpack_from("<II", hdr, 12)
            gltf = json.loads(f.read(c0_len).decode("utf-8"))
        return sum(1 for n in gltf.get("nodes", []) if "mesh" in n)
    except Exception:
        return 0


def build_streaming_level(game: str, lvl: str, src_glb: Path, opaque_mat, masked_mat, force: bool = False):
    ue_ns = GAME_CONFIG[game]["ue_ns"]
    sub_path = f"/Game/{ue_ns}/Maps/Levels/L_{lvl}"
    if not force and eal.does_asset_exist(sub_path):
        print(f"=== [build_game_levels:{game}] Skipping existing '{lvl}' ({sub_path}) ===")
        return

    mesh_nodes = _count_glb_mesh_nodes(src_glb)
    if mesh_nodes > MAX_BG_MESH_NODES:
        print(
            f"[WARN] Skipping high-node-count GLB '{lvl}' "
            f"(mesh_nodes={mesh_nodes} > {MAX_BG_MESH_NODES}; combine wind-group nodes first to avoid UE5 VM spike)"
        )
        return

    print(f"=== [build_game_levels:{game}] Processing level '{lvl}' (mesh_nodes={mesh_nodes}) ===")
    dest_dir = f"/Game/{ue_ns}/Authentic/{lvl}"
    imported = import_glb_if_missing(src_glb, dest_dir, force=force)
    meshes = disable_nanite_on_static_meshes(imported)
    op, mk, sk = reparent_directory_materials(dest_dir, opaque_mat, masked_mat, None)
    print(f"  [{game}:{lvl}] Reparented materials: opaque={op}, masked={mk}, skipped={sk}, meshes={len(meshes)}")

    sub_path = f"/Game/{ue_ns}/Maps/Levels/L_{lvl}"
    reset_or_create_level(sub_path)
    placed = 0
    skipped_col = 0
    col_tokens = (
        "col-driving", "col_driving",
        "col-regular", "col_regular",
        "common-transparent", "common_transparent",
        "coli-stand-frame", "coli_stand_frame",
        "anim-slot-", "anim_slot_",
        "kras-sign-h1", "kras_sign_h1",
        "kras-sign-h2", "kras_sign_h2",
        "kras-sign-h3", "kras_sign_h3",
    )
    for sm in meshes:
        sm_name_low = sm.get_name().lower()
        is_col = any(tok in sm_name_low for tok in col_tokens)
        if not is_col:
            sm_mats = [m for m in (sm.static_materials or []) if m and m.material_interface]
            if sm_mats and all(any(tok in m.material_interface.get_name().lower() for tok in col_tokens) for m in sm_mats):
                is_col = True
        if is_col:
            skipped_col += 1
            continue
        act = actor_sub.spawn_actor_from_class(unreal.StaticMeshActor, unreal.Vector(0.0, 0.0, 0.0), unreal.Rotator(0.0, 0.0, 0.0))
        if act:
            comp = act.static_mesh_component
            comp.set_static_mesh(sm)
            comp.set_mobility(unreal.ComponentMobility.STATIC)
            comp.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
            act.set_actor_label(f"{lvl}_{sm.get_name()}")
            act.set_folder_path(f"{ue_ns}/Authentic/{lvl}")
            placed += 1
    save_current_level_and_dirty()
    print(f"=== Saved {sub_path} (placed={placed}, skipped_col={skipped_col}) ===")


def import_merc_actors(game: str, items: list[tuple[str, Path]], opaque_mat, masked_mat, eye_mat, force: bool = False):
    ue_ns = GAME_CONFIG[game]["ue_ns"]
    imported_cnt = 0
    for idx, (key, src_glb) in enumerate(items):
        dest_dir = f"/Game/{ue_ns}/MercActors/{key}"
        if not force and eal.does_directory_exist(dest_dir):
            existing = list(eal.list_assets(dest_dir, recursive=True, include_folder=False) or [])
            if any(isinstance(eal.load_asset(p.split(".")[0]), (unreal.StaticMesh, unreal.SkeletalMesh)) for p in existing):
                continue
        try:
            assets = import_glb_if_missing(src_glb, dest_dir, force=force)
            disable_nanite_on_static_meshes(assets)
            reparent_directory_materials(dest_dir, opaque_mat, masked_mat, eye_mat)
            imported_cnt += 1
        except Exception as ex:
            print(f"[WARN] [{game}] Merc actor '{key}' import failed: {ex}")
        if (idx + 1) % 20 == 0:
            unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
            print(f"  [{game}] Merc progress {idx + 1}/{len(items)} (imported={imported_cnt})")
    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
    print(f"=== [{game}] Merc batch complete: imported={imported_cnt} / {len(items)} ===")


def _get_arg_val(args: list[str], flag: str, default: str = "") -> str:
    for i, a in enumerate(args):
        if a == flag and i + 1 < len(args):
            return args[i + 1]
        if a.startswith(flag + "="):
            return a.split("=", 1)[1]
    return default


def main():
    args = os.environ.get("JAK_PY_ARGS", "").split() + sys.argv[1:]
    force = "--force" in args
    launcher_only = "--launcher-only" in args
    hub_cards_only = "--hub-cards-only" in args
    persistent_only = "--persistent-only" in args
    ui_only = "--ui-only" in args
    merc_only = "--merc-only" in args
    all_flag = "--all" in args
    game = _get_arg_val(args, "--game", "").lower()

    if launcher_only:
        _, _, _, ocean_mat = load_compiled_shared_materials()
        build_trilogy_launcher_map(ocean_mat)
        if not game and not hub_cards_only:
            return

    if hub_cards_only:
        import_hub_cards()
        if not game:
            return

    if game not in GAME_CONFIG:
        raise ValueError(f"Expected --game jak2|jak3|jakx (got '{game}')")

    opaque_mat, masked_mat, eye_mat, ocean_mat = load_compiled_shared_materials()

    if persistent_only:
        build_persistent_master(game, ocean_mat)
        return

    if ui_only:
        import_game_ui(game)
        return

    if merc_only:
        all_merc = sorted(discover_unique_merc_glbs(game).items())
        keys_csv = _get_arg_val(args, "--merc-keys", "")
        if keys_csv:
            wanted = {k.strip().lower() for k in keys_csv.split(",") if k.strip()}
            selected = [(k, p) for k, p in all_merc if k in wanted]
            missing = wanted - {k for k, _ in selected}
            if missing:
                print(f"[WARN] [{game}] Unmatched merc keys: {sorted(missing)}")
        elif all_flag:
            selected = all_merc
        else:
            b_idx = int(_get_arg_val(args, "--merc-batch-index", "0"))
            b_sz = int(_get_arg_val(args, "--merc-batch-size", "60"))
            selected = all_merc[b_idx * b_sz : (b_idx + 1) * b_sz]
        import_merc_actors(game, selected, opaque_mat, masked_mat, eye_mat, force=force)
        return

    bg_map = discover_background_levels(game)
    lvls_csv = _get_arg_val(args, "--levels", "")
    if lvls_csv:
        wanted = [x.strip().lower() for x in lvls_csv.split(",") if x.strip()]
    elif all_flag:
        wanted = sorted(bg_map.keys())
    else:
        b_idx = int(_get_arg_val(args, "--batch-index", "0"))
        b_sz = int(_get_arg_val(args, "--batch-size", "15"))
        wanted = sorted(bg_map.keys())[b_idx * b_sz : (b_idx + 1) * b_sz]

    for lvl in wanted:
        src_glb = bg_map.get(lvl)
        if not src_glb:
            print(f"[WARN] [{game}] Missing background GLB for '{lvl}'")
            continue
        try:
            build_streaming_level(game, lvl, src_glb, opaque_mat, masked_mat, force=force)
        except Exception as ex:
            print(f"[WARN] [{game}] Level '{lvl}' build failed: {ex}")


if __name__ == "__main__":
    main()
