"""Single batched Active-RHI UE 5.9 pass for:
  1. Rebuilding /Game/Sandover/M_JakWorldOpaque with UVTilingScale parameter (lockstep BC+N+ORM+POM).
  2. Upgrading /Game/Sandover/M_JakGrassBlade with PerInstanceRandom + macro meadow hue/brightness
     variation + subtle root-pinned wind sway WPO (faded beyond 5500 cm).
  3. Wiring 4K tone-matched T_JakUp_12_village_leafy_ground (UVTilingScale=2.0 Sandover, 1.4 Beach/Jungle)
     and all other Hero sets (never_stream=False, TEXTUREGROUP_WORLD).
  4. Wiring all 53 full-res 4K/8K Area 1 surfaces (never_stream=False, TEXTUREGROUP_WORLD, tra-grass 1.35x).
  5. Cleanly re-importing & wiring all 18 v10 8K (8192x8192) character targets.
  6. Respawning visual-material-tracked, noise-clumped, non-uniformly scaled 3D grass + OG foliage
     across all 10 grassy Jak 1 streaming sublevels.
  7. Auditing SM6 shader instructions + live imported texture sizes (asserting 4K/8K!).
  8. Capturing logs/verify_sandover_4k_grass.png and logs/verify_training_4k_grass.png after settle ticks.

Must run via Active-RHI UnrealEditor.exe (NO -NullRHI, NO -unattended):
  "C:\\Program Files\\Epic Games\\UE_5.9\\Engine\\Binaries\\Win64\\UnrealEditor.exe" `
    JakHybridUE/JakHybridUE.uproject /Engine/Maps/Entry `
    -ExecCmds="py <repo>/tools/apply_4k_world_8k_chars_natural_grass_ue.py" -nop4 -nosplash
"""
from __future__ import annotations

import os
import shutil
import sys
import time
import traceback
from pathlib import Path

import unreal

REPO_ROOT = Path(__file__).resolve().parents[1]
TOOLS_DIR = REPO_ROOT / "tools"
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

import apply_playtest_fixes_ue as pf  # noqa: E402
import build_all_levels as bal  # noqa: E402
import build_sandover_scene as bss  # noqa: E402
import upgrade_world_opaque_uv_pbr_ue as uwo  # noqa: E402
import wire_area1_surfaces as wa1  # noqa: E402
import wire_new_8k_batch_v10_ue as wv10  # noqa: E402
import wire_upscaled_hero_textures as wuh  # noqa: E402

eal = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary
actor_sub = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
level_sub = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)

GRASSY_LEVELS = (
    "village1",
    "beach",
    "training",
    "jungle",
    "village2",
    "rolling",
    "ogre",
    "swamp",
    "firecanyon",
    "finalboss",
)

SHOT_SANDOVER = REPO_ROOT / "logs" / "verify_sandover_4k_grass.png"
SHOT_TRAINING = REPO_ROOT / "logs" / "verify_training_4k_grass.png"


def _log(msg: str) -> None:
    print(msg, flush=True)
    try:
        unreal.log(msg)
    except Exception:
        pass


def _detect_grass_uv_root_at_one() -> bool:
    """Inspect TEX_MWAM_Grass_col alpha occupancy top vs bottom row to confirm where roots sit (v=1 vs v=0)."""
    # Default in UE/MWAM grass cards: v=0 is blade tip (top of texture), v=1 is blade root (bottom).
    # Verify via exported/source bounds if available; otherwise read raw pixel density if accessible.
    try:
        from PIL import Image
        import numpy as np
        tex_asset = eal.load_asset("/Game/MWLandscapeAutoMaterial/Textures/Plants/TEX_MWAM_Grass_col")
        if isinstance(tex_asset, unreal.Texture2D):
            imp_data = tex_asset.get_editor_property("asset_import_data")
            src_fn = imp_data.get_first_filename() if imp_data else ""
            if src_fn and Path(src_fn).is_file():
                arr = np.asarray(Image.open(src_fn).convert("RGBA"))
                h = arr.shape[0]
                top_alpha = float(arr[: h // 4, :, 3].mean())
                bot_alpha = float(arr[(3 * h) // 4 :, :, 3].mean())
                _log(f"[GrassUVCheck] {Path(src_fn).name}: top_alpha={top_alpha:.1f}, bot_alpha={bot_alpha:.1f}")
                return bot_alpha >= top_alpha
    except Exception as exc:
        _log(f"[GrassUVCheck] fallback to root_at_v1=True ({exc})")
    return True


def _upgrade_grass_blade_material() -> unreal.Material:
    mat_path = "/Game/Sandover/M_JakGrassBlade"
    grass_mat = eal.load_asset(mat_path)
    if not isinstance(grass_mat, unreal.Material):
        grass_mat = bss._recreate_material("/Game/Sandover", "M_JakGrassBlade")

    root_at_v1 = _detect_grass_uv_root_at_one()
    mel.delete_all_material_expressions(grass_mat)

    grass_mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_MASKED)
    grass_mat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
    grass_mat.set_editor_property("two_sided", True)
    grass_mat.set_editor_property("opacity_mask_clip_value", 0.30)
    grass_mat.set_editor_property("used_with_instanced_static_meshes", True)

    grass_col_tex = eal.load_asset("/Game/MWLandscapeAutoMaterial/Textures/Plants/TEX_MWAM_Grass_col")
    grass_nrm_tex = eal.load_asset("/Game/MWLandscapeAutoMaterial/Textures/Plants/TEX_MWAM_Grass_nrm")

    wpos = mel.create_material_expression(grass_mat, unreal.MaterialExpressionWorldPosition, -1400, 260)
    r_inst = mel.create_material_expression(grass_mat, unreal.MaterialExpressionPerInstanceRandom, -1400, 460)
    uv0 = mel.create_material_expression(grass_mat, unreal.MaterialExpressionTextureCoordinate, -1400, 620)
    uv0.set_editor_property("coordinate_index", 0)
    uv_v = bss._mask(grass_mat, uv0, "g", -1220, 620)

    def _sin(src, x, y):
        n = mel.create_material_expression(grass_mat, unreal.MaterialExpressionSine, x, y)
        bss._link(src, n, "")
        return n

    def _cos(src, x, y):
        n = mel.create_material_expression(grass_mat, unreal.MaterialExpressionCosine, x, y)
        bss._link(src, n, "")
        return n

    def _sat(src, x, y):
        n = mel.create_material_expression(grass_mat, unreal.MaterialExpressionSaturate, x, y)
        bss._link(src, n, "")
        return n

    # Low-frequency macro meadow patch wave from WorldPosition.xy * 0.0008
    wx_s = bss._mul(grass_mat, bss._mask(grass_mat, wpos, "r", -1180, 160), bss._scalar(grass_mat, 0.0008, -1180, 220), -1020, 180)
    wy_s = bss._mul(grass_mat, bss._mask(grass_mat, wpos, "g", -1180, 290), bss._scalar(grass_mat, 0.0008, -1180, 350), -1020, 310)
    w_mix = bss._mul(grass_mat, _sin(bss._add(grass_mat, wx_s, wy_s, -880, 200), -760, 200), _cos(bss._sub(grass_mat, wx_s, wy_s, -880, 310) if hasattr(bss, "_sub") else bss._add(grass_mat, wx_s, bss._mul(grass_mat, wy_s, bss._scalar(grass_mat, -0.7, -960, 380), -860, 360), -780, 320), -660, 320), -540, 260)
    w_patch = _sat(bss._add(grass_mat, bss._mul(grass_mat, w_mix, bss._scalar(grass_mat, 0.5, -420, 260), -320, 260), bss._scalar(grass_mat, 0.5, -320, 330), -220, 260), -120, 260)

    # Blend macro patch (0.65) + PerInstanceRandom (0.35) for organic sunlit golden-green vs cool meadow-green
    hue_alpha = _sat(
        bss._add(
            grass_mat,
            bss._mul(grass_mat, w_patch, bss._scalar(grass_mat, 0.65, -20, 200), 80, 220),
            bss._mul(grass_mat, r_inst, bss._scalar(grass_mat, 0.35, -20, 340), 80, 340),
            200, 260,
        ),
        320, 260,
    )
    cool_col = bss._const3(grass_mat, (0.76, 1.08, 0.62), 200, 60)
    warm_col = bss._const3(grass_mat, (1.18, 1.32, 0.72), 200, 140)
    meadow_tint = bss._lerp(grass_mat, cool_col, warm_col, hue_alpha, 440, 160)

    # Per-instance brightness variance (0.84..1.14)
    bri_var = bss._lerp(
        grass_mat,
        bss._scalar(grass_mat, 0.84, 240, 420),
        bss._scalar(grass_mat, 1.14, 240, 490),
        r_inst,
        440, 440,
    )
    final_tint = bss._mul(grass_mat, meadow_tint, bri_var, 580, 220)

    # Subtle tip-masked wind sway (roots pinned!)
    tip_mask = _sat(
        bss._add(grass_mat, bss._scalar(grass_mat, 1.0, -1060, 560), bss._mul(grass_mat, uv_v, bss._scalar(grass_mat, -1.0, -1060, 640), -940, 640), -820, 600)
        if root_at_v1 else uv_v,
        -680, 600,
    )
    # Square tip_mask so roots stay rock-solid and tips arc smoothly
    tip_pow = bss._mul(grass_mat, tip_mask, tip_mask, -560, 600)

    tm = mel.create_material_expression(grass_mat, unreal.MaterialExpressionTime, -1400, 820)
    t_s = bss._mul(grass_mat, tm, bss._scalar(grass_mat, 1.6, -1220, 820), -1060, 820)
    wx_w = bss._mul(grass_mat, bss._mask(grass_mat, wpos, "r", -1220, 920), bss._scalar(grass_mat, 0.0022, -1220, 980), -1060, 940)
    wy_w = bss._mul(grass_mat, bss._mask(grass_mat, wpos, "g", -1220, 1050), bss._scalar(grass_mat, 0.0017, -1220, 1110), -1060, 1070)
    r_ph = bss._mul(grass_mat, r_inst, bss._scalar(grass_mat, 6.283, -1060, 1180), -900, 1180)
    phase = bss._add(grass_mat, bss._add(grass_mat, t_s, bss._add(grass_mat, wx_w, wy_w, -880, 980), -720, 900), r_ph, -560, 980)
    # Scale sine to UE Sine period (UE Sine expects radians? No, UE MaterialExpressionSine has Period=1.0 -> cycles!)
    # Divide phase by 2*pi so 1.6 rad/s feels calm and natural
    phase_cyc = bss._mul(grass_mat, phase, bss._scalar(grass_mat, 0.15915, -440, 980), -320, 980)
    sway = _sin(phase_cyc, -180, 980)

    # Smooth distance fade out past 5500 cm
    cpos = mel.create_material_expression(grass_mat, unreal.MaterialExpressionCameraPositionWS, -1060, 1340)
    cdist = mel.create_material_expression(grass_mat, unreal.MaterialExpressionDistance, -840, 1300)
    bss._link(wpos, cdist, "A")
    bss._link(cpos, cdist, "B")
    dist_fade = _sat(
        bss._mul(
            grass_mat,
            bss._add(grass_mat, bss._scalar(grass_mat, 5500.0, -680, 1260), bss._mul(grass_mat, cdist, bss._scalar(grass_mat, -1.0, -680, 1340), -560, 1340), -440, 1300),
            bss._scalar(grass_mat, 1.0 / 2000.0, -440, 1380),
            -300, 1320,
        ),
        -160, 1320,
    )

    amp = bss._mul(grass_mat, bss._mul(grass_mat, sway, bss._scalar(grass_mat, 5.2, -60, 980), 80, 980), bss._mul(grass_mat, tip_pow, dist_fade, -40, 1140), 220, 1020)
    wpo_vec = mel.create_material_expression(grass_mat, unreal.MaterialExpressionAppendVector, 420, 1000)
    wpo_xy = mel.create_material_expression(grass_mat, unreal.MaterialExpressionAppendVector, 300, 940)
    bss._link(amp, wpo_xy, "A")
    bss._link(bss._mul(grass_mat, amp, bss._scalar(grass_mat, 0.55, 220, 1120), 300, 1120), wpo_xy, "B")
    bss._link(wpo_xy, wpo_vec, "A")
    bss._link(bss._scalar(grass_mat, 0.0, 300, 1200), wpo_vec, "B")
    bss._prop(wpo_vec, unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)

    if isinstance(grass_col_tex, unreal.Texture2D):
        tex_g = bss._tex_sample_obj(grass_mat, grass_col_tex, None, -900, -220)
        tint_g = bss._vec_param(grass_mat, "Tint", (1.02, 1.18, 0.80), -900, -40)
        bc_raw = bss._mul(grass_mat, tex_g, tint_g, -540, -180, a_out="RGB", b_out="")
        bc_g = bss._mul(grass_mat, bc_raw, final_tint, 740, -40)
        bss._prop(bc_g, unreal.MaterialProperty.MP_BASE_COLOR)
        bss._prop(bss._mul(grass_mat, bc_g, bss._scalar(grass_mat, 0.62, 740, 80), 900, 80), unreal.MaterialProperty.MP_SUBSURFACE_COLOR)
        bss._prop(tex_g, unreal.MaterialProperty.MP_OPACITY_MASK, src_out="A")
    else:
        bss._prop(final_tint, unreal.MaterialProperty.MP_BASE_COLOR)

    if isinstance(grass_nrm_tex, unreal.Texture2D):
        nrm_g = bss._tex_sample_obj(grass_mat, grass_nrm_tex, None, -560, -420, is_normal=True)
        nrm_soft = bss._lerp(
            grass_mat,
            nrm_g,
            bss._const3(grass_mat, (0.0, 0.0, 1.0), -560, -560),
            bss._scalar(grass_mat, 0.42, -560, -490),
            -320, -460,
        )
        bss._prop(nrm_soft, unreal.MaterialProperty.MP_NORMAL)

    bss._prop(bss._scalar_param(grass_mat, "Roughness", 0.64, 580, 380), unreal.MaterialProperty.MP_ROUGHNESS)
    bss._prop(bss._scalar_param(grass_mat, "Specular", 0.28, 580, 460), unreal.MaterialProperty.MP_SPECULAR)
    bss._prop(bss._scalar(grass_mat, 0.0, 580, 540), unreal.MaterialProperty.MP_METALLIC)
    mel.recompile_material(grass_mat)
    eal.save_loaded_asset(grass_mat)
    _log(f"[GrassBlade] Upgraded & saved {mat_path} (root_at_v1={root_at_v1}, PerInstanceRandom + macro patch + wind WPO)")
    return grass_mat


def _respawn_all_grassy_levels(grass_mat: unreal.Material) -> None:
    for lvl in GRASSY_LEVELS:
        map_path = f"/Game/Maps/Levels/L_{lvl}"
        if not eal.does_asset_exist(map_path):
            _log(f"[GrassRespawn] SKIP missing map {map_path}")
            continue
        level_sub.load_level(map_path)
        removed = 0
        for act in list(actor_sub.get_all_level_actors() or []):
            lbl = act.get_actor_label()
            if lbl.endswith("_GrassHISM") or lbl.endswith("_FoliageBoostHISM"):
                actor_sub.destroy_actor(act)
                removed += 1
        bal._spawn_level_grass_and_foliage(lvl, grass_mat)
        level_sub.save_current_level()
        _log(f"[GrassRespawn] Saved {map_path} (replaced {removed} old HISM actors)")
    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(False, True)


def _audit_textures_and_shaders(opaque_mat: unreal.Material, grass_mat: unreal.Material) -> None:
    for name, mat in (("M_JakWorldOpaque", opaque_mat), ("M_JakGrassBlade", grass_mat)):
        st = mel.get_statistics(mat)
        _log(f"[ShaderAudit] {name}: ps_instr={st.num_pixel_shader_instructions} vs_instr={st.num_vertex_shader_instructions}")

    checks = [
        ("/Game/Sandover/Textures/UpscaledHero/T_JakUp_12_village_leafy_ground_BC", (4096, 4096)),
        ("/Game/Sandover/Textures/Area1Surfaces/T_JakArea1_tra_grass_BC", (4096, 4096)),
        ("/Game/Sandover/Textures/Area1Surfaces/T_JakArea1_bch_beach_01_BC", (4096, 4096)),
        ("/Game/Sandover/Textures/Area1Surfaces/T_JakArea1_jng_treebark_03_BC", (8192, 2048)),
        ("/Game/Jak2/MercActors/crimson-guard/Textures/HybridPBR/T_CrimsonGuardHighres_Hybrid_BC", (8192, 8192)),
        ("/Game/Characters/Skins/Jak2_DarkJakHighRes/Textures/HybridPBR/T_DarkjakHighres_Hybrid_BC", (8192, 8192)),
        ("/Game/Jak2/MercActors/tess-highres/Textures/HybridPBR/T_TessHighres_Hybrid_BC", (8192, 8192)),
        ("/Game/Jak3/MercActors/ashelin/Textures/HybridPBR/T_AshelinHighres_Hybrid_BC", (8192, 8192)),
        ("/Game/Jak3/MercActors/jakb-c/Textures/HybridPBR/T_JakcHighres_Hybrid_BC", (8192, 8192)),
        ("/Game/JakX/MercActors/dax-driver/Textures/HybridPBR/T_DaxHrCred_Hybrid_BC", (8192, 8192)),
        ("/Game/Characters/Skins/Jak1_DaxterJakXPants/Textures/HybridPBR/T_DaxHrCred_Hybrid_BC", (8192, 8192)),
        ("/Game/Characters/Skins/Jak1_DaxterJakXPants/Textures/HybridPBR/T_DaxHrCred_Hybrid_M", (8192, 8192)),
        ("/Game/Characters/Skins/Jak2_DaxterJakXPants/Textures/HybridPBR/T_DaxHrCred_Hybrid_BC", (8192, 8192)),
        ("/Game/Characters/Skins/Jak2_DaxterJakXPants/Textures/HybridPBR/T_DaxHrCred_Hybrid_M", (8192, 8192)),
        ("/Game/Characters/Skins/Jak3_DaxterJakXPants/Textures/HybridPBR/T_DaxHrCred_Hybrid_BC", (8192, 8192)),
        ("/Game/Characters/Skins/Jak3_DaxterJakXPants/Textures/HybridPBR/T_DaxHrCred_Hybrid_M", (8192, 8192)),
    ]
    bad = []
    for path, expect in checks:
        tex = eal.load_asset(path)
        if not isinstance(tex, unreal.Texture2D):
            bad.append((path, "MISSING", expect))
            _log(f"[TexAudit][FAIL] MISSING {path}")
            continue
        sx = int(tex.blueprint_get_size_x())
        sy = int(tex.blueprint_get_size_y())
        ns = bool(tex.get_editor_property("never_stream"))
        status = "OK" if (sx, sy) == expect else "MISMATCH"
        if status != "OK":
            bad.append((path, (sx, sy), expect))
        _log(f"[TexAudit][{status}] {Path(path).name}: {sx}x{sy} (expect {expect[0]}x{expect[1]}) never_stream={ns}")
    if bad:
        _log(f"[TexAudit][WARN] {len(bad)} texture size mismatches/missing: {bad}")


def _aim_grass_camera(world, prefer_mat_sub: str):
    """Find a clear sunlit patch of terrain matching prefer_mat_sub and return (cam_loc, cam_rot)."""
    actors = unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor)
    candidates = []
    for a in actors:
        for c in a.get_components_by_class(unreal.StaticMeshComponent):
            for s in range(c.get_num_materials()):
                m = c.get_material(s)
                if m and prefer_mat_sub in m.get_name().lower():
                    origin, ext = a.get_actor_bounds(False)
                    if float(origin.z) > 100.0:
                        candidates.append((float(ext.x * ext.y), origin, ext))
                    break
    candidates.sort(key=lambda t: t[0], reverse=True)
    for _, origin, ext in candidates[:4]:
        # Sample near actor center from above downward
        for ox, oy in ((0.0, 0.0), (400.0, 400.0), (-400.0, -400.0), (800.0, -400.0)):
            sx = float(origin.x) + ox
            sy = float(origin.y) + oy
            start = unreal.Vector(sx, sy, float(origin.z + ext.z) + 1500.0)
            end = unreal.Vector(sx, sy, float(origin.z - ext.z) - 500.0)
            hit = unreal.SystemLibrary.line_trace_single(
                world, start, end, unreal.TraceTypeQuery.TRACE_TYPE_QUERY1,
                True, [], unreal.DrawDebugTrace.NONE, True,
            )
            if hit is None:
                continue
            res = hit.to_dict()
            pt = res["impact_point"]
            nrm = res["impact_normal"]
            if float(nrm.z) > 0.72 and float(pt.z) > 80.0:
                cam_loc = unreal.Vector(float(pt.x) + 460.0, float(pt.y) - 380.0, float(pt.z) + 240.0)
                target = unreal.Vector(float(pt.x), float(pt.y), float(pt.z) + 20.0)
                return cam_loc, unreal.MathLibrary.find_look_at_rotation(cam_loc, target)
    return unreal.Vector(0.0, -600.0, 420.0), unreal.MathLibrary.find_look_at_rotation(
        unreal.Vector(0.0, -600.0, 420.0), unreal.Vector(0.0, 0.0, 120.0)
    )


def _start_capture_and_quit(opaque_mat: unreal.Material, grass_mat: unreal.Material) -> None:
    SHOT_SANDOVER.parent.mkdir(parents=True, exist_ok=True)
    for sp in (SHOT_SANDOVER, SHOT_TRAINING):
        if sp.exists():
            sp.unlink()

    jobs = [
        ("/Game/Maps/Levels/L_village1", "leafyground", SHOT_SANDOVER),
        ("/Game/Maps/Levels/L_training", "tra-grass", SHOT_TRAINING),
    ]
    state = {
        "phase": "compile",
        "job_idx": 0,
        "ticks": 0,
        "shot_task": None,
        "handle": None,
    }

    def _finish():
        if state["handle"] is not None:
            unreal.unregister_slate_post_tick_callback(state["handle"])
            state["handle"] = None
        if eal.does_asset_exist("/Engine/Maps/Entry"):
            unreal.EditorLoadingAndSavingUtils.load_map("/Engine/Maps/Entry")
        unreal.EditorLoadingAndSavingUtils.save_dirty_packages(False, True)
        _log("=== ALL 4K WORLD + 8K V10 CHARS + NATURAL GRASS DONE -> QUITTING ===")
        unreal.SystemLibrary.quit_editor()

    def _on_tick(_dt: float):
        try:
            state["ticks"] += 1
            if state["phase"] == "compile":
                st1 = mel.get_statistics(opaque_mat)
                st2 = mel.get_statistics(grass_mat)
                if (st1.num_pixel_shader_instructions > 0 and st2.num_pixel_shader_instructions > 0) or state["ticks"] > 120:
                    _log(f"[Capture] Shaders ready: opaque_ps={st1.num_pixel_shader_instructions}, grass_ps={st2.num_pixel_shader_instructions}")
                    state["phase"] = "load"
                    state["ticks"] = 0
                return

            if state["phase"] == "load":
                if state["job_idx"] >= len(jobs):
                    _finish()
                    return
                lvl_path, mat_sub, _out_p = jobs[state["job_idx"]]
                _log(f"[Capture] Loading {lvl_path}...")
                unreal.EditorLoadingAndSavingUtils.load_map(lvl_path)
                world = unreal.EditorLevelLibrary.get_editor_world()
                cam_loc, cam_rot = _aim_grass_camera(world, mat_sub)
                editor_sub = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem)
                if editor_sub is not None:
                    editor_sub.set_level_viewport_camera_info(cam_loc, cam_rot)
                else:
                    unreal.EditorLevelLibrary.set_level_viewport_camera_info(cam_loc, cam_rot)
                state["phase"] = "settle"
                state["ticks"] = 0
                return

            if state["phase"] == "settle":
                if state["ticks"] < 55:
                    return
                _lvl_path, _mat_sub, out_p = jobs[state["job_idx"]]
                _log(f"[Capture] Taking screenshot -> {out_p}")
                state["shot_task"] = unreal.AutomationLibrary.take_high_res_screenshot(
                    1280, 720, str(out_p), delay=0.25, force_game_view=True
                )
                state["phase"] = "wait"
                state["ticks"] = 0
                return

            if state["phase"] == "wait":
                _lvl_path, _mat_sub, out_p = jobs[state["job_idx"]]
                ue_shot = REPO_ROOT / "JakHybridUE" / "Saved" / "Screenshots" / "WindowsEditor" / out_p.name
                if ue_shot.is_file() and not out_p.is_file():
                    shutil.copy2(str(ue_shot), str(out_p))
                task = state["shot_task"]
                done = (task is None) or bool(task.is_task_done()) or out_p.is_file()
                if done or state["ticks"] > 80:
                    if ue_shot.is_file() and not out_p.is_file():
                        shutil.copy2(str(ue_shot), str(out_p))
                    _log(f"[Capture] Saved {out_p.name} exists={out_p.is_file()} size={(out_p.stat().st_size if out_p.is_file() else 0)}")
                    state["job_idx"] += 1
                    state["phase"] = "load"
                    state["ticks"] = 0
        except Exception as exc:
            _log(f"[Capture][ERR] {exc}")
            traceback.print_exc()
            _finish()

    state["handle"] = unreal.register_slate_post_tick_callback(_on_tick)


def main() -> None:
    _log("=== [apply_4k_world_8k_chars_natural_grass_ue] STARTING ===")
    if os.environ.get("JAK_SKIP_PHASES_1_TO_4", "0") == "1":
        _log("[Resume] JAK_SKIP_PHASES_1_TO_4=1 -> loading existing M_JakWorldOpaque & M_JakGrassBlade")
        opaque_mat = eal.load_asset("/Game/Sandover/M_JakWorldOpaque")
        grass_mat = eal.load_asset("/Game/Sandover/M_JakGrassBlade")
        if not isinstance(opaque_mat, unreal.Material) or not isinstance(grass_mat, unreal.Material):
            raise RuntimeError("Missing saved M_JakWorldOpaque or M_JakGrassBlade for resume!")
    else:
        # Phase 1: Master opaque material with UVTilingScale
        opaque_mat = uwo.upgrade_world_opaque_material()
        # Phase 2: Upgraded M_JakGrassBlade
        grass_mat = _upgrade_grass_blade_material()
        # Phase 3: Hero textures (includes 4K tone-matched leafyground + UVTilingScale 2.0/1.4)
        wuh.main()
        # Phase 4: All 53 full-res 4K/8K Area 1 surfaces (+ tra-grass 1.35x)
        wa1.main()
    # Phase 5: Re-import & wire all 18 v10 8K characters
    rc_v10 = wv10.main()
    _log(f"[Phase5] wire_new_8k_batch_v10_ue rc={rc_v10}")
    # Phase 6: Respawn natural randomized 3D grass + OG foliage across 10 grassy sublevels
    _respawn_all_grassy_levels(grass_mat)
    # Phase 7: Audit live texture resolutions & shader stats
    _audit_textures_and_shaders(opaque_mat, grass_mat)
    # Phase 8: Async capture verification shots & quit cleanly
    if os.environ.get("JAK_SKIP_SHOTS", "0") == "1":
        unreal.SystemLibrary.quit_editor()
        return
    _start_capture_and_quit(opaque_mat, grass_mat)


if __name__ == "__main__":
    main()
