"""Playtest Fixes V2 UE5 Pass (Active-RHI UnrealEditor.exe).

1. Force-reimports newly welded eichar_upgraded_ue.glb & sidekick_upgraded_ue.glb
   and re-wires M_JakCharacter, M_Daxter_Undercoat/FurShell, and M_JakEye.
2. Upgrades M_JakDarkEcoAnim with bright swirling purple Dark Eco plasma, wires
   both water-anim-misty-dark-eco-pool AND L_misty's darkeco-pool_mb, and verifies
   L_misty actor bounds/visibility inside the Dark Eco silo.
3. Rebuilds M_JakSpriteAlpha (boost=1.65, DepthFade=48cm, alpha_pow=1.35) so
   chimney/torch smoke puffs never form solid black blotches.
4. Waits for GPU shader compilation cleanly via slate post-tick watcher.
"""
from __future__ import annotations

import os
import sys
import traceback
from pathlib import Path

import unreal

TOOLS_DIR = Path(__file__).resolve().parent
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

import apply_playtest_fixes_ue as pf  # noqa: E402

eal = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary
actor_sub = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
level_sub = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)


def upgrade_dark_eco_and_inspect_misty() -> unreal.Material:
    env_tex = eal.load_asset(
        "/Game/MercActors/water-anim-misty-dark-eco-pool/water-anim-misty-dark-eco-pool/Textures/environment-darkeco"
    )
    pool_tex = eal.load_asset(
        "/Game/MercActors/water-anim-misty-dark-eco-pool/water-anim-misty-dark-eco-pool/Textures/mis-darkecowater"
    )

    d_mat = pf._recreate_material("/Game/Sandover", "M_JakDarkEcoAnim")
    d_mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_OPAQUE)
    d_mat.set_editor_property("two_sided", True)
    d_mat.set_editor_property("used_with_skeletal_mesh", True)
    d_mat.set_editor_property("used_with_morph_targets", True)
    d_mat.set_editor_property("used_with_instanced_static_meshes", True)

    uv0 = mel.create_material_expression(d_mat, unreal.MaterialExpressionTextureCoordinate, -1100, -160)
    tm = mel.create_material_expression(d_mat, unreal.MaterialExpressionTime, -1100, 120)

    # Layer 1: base dark eco ripple surface
    uv_base = pf._add(d_mat, uv0, pf._mul(d_mat, tm, pf._const2(d_mat, 0.03, -0.04, -920, 40), -760, 40), -580, -140)
    tex_base = mel.create_material_expression(d_mat, unreal.MaterialExpressionTextureSampleParameter2D, -380, -180)
    tex_base.set_editor_property("parameter_name", "BaseColorTex")
    if isinstance(pool_tex, unreal.Texture2D):
        tex_base.set_editor_property("texture", pool_tex)
    pf._link(uv_base, tex_base, "UVs")

    # Layer 2: counter-scrolling swirling purple energy plasma
    uv_env = pf._add(
        d_mat,
        pf._mul(d_mat, uv0, pf._const2(d_mat, 1.35, 1.35, -920, 200), -760, 160),
        pf._mul(d_mat, tm, pf._const2(d_mat, -0.025, 0.035, -920, 290), -760, 260),
        -580,
        200,
    )
    tex_env = mel.create_material_expression(d_mat, unreal.MaterialExpressionTextureSampleParameter2D, -380, 160)
    tex_env.set_editor_property("parameter_name", "SwirlTex")
    if isinstance(env_tex, unreal.Texture2D):
        tex_env.set_editor_property("texture", env_tex)
    pf._link(uv_env, tex_env, "UVs")

    tint = pf._vec_param(d_mat, "Tint", (0.95, 0.30, 1.0, 1.0), -380, -360)
    base_col = pf._mul(d_mat, tex_base, tint, -140, -160, a_out="RGB", b_out="")
    swirl_glow = pf._mul(d_mat, tex_env, pf._const3(d_mat, (0.95, 0.28, 1.35), -180, 320), -80, 180, a_out="RGB", b_out="")
    combined = pf._add(d_mat, base_col, pf._mul(d_mat, swirl_glow, pf._scalar(d_mat, 0.75, -180, 40), -40, 60), 120, -40)

    pf._prop(combined, unreal.MaterialProperty.MP_BASE_COLOR)
    pf._prop(pf._mul(d_mat, combined, pf._scalar(d_mat, 1.45, 120, 140), 280, 80), unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    pf._prop(pf._scalar_param(d_mat, "Roughness", 0.22, 120, 240), unreal.MaterialProperty.MP_ROUGHNESS)

    mel.recompile_material(d_mat)
    eal.save_loaded_asset(d_mat)
    pf.log("Upgraded /Game/Sandover/M_JakDarkEcoAnim (bright glowing swirling plasma)")

    def _wire_darkeco_mi(mi: unreal.MaterialInstanceConstant, label: str) -> None:
        mi.set_editor_property("parent", d_mat)
        if isinstance(pool_tex, unreal.Texture2D):
            mel.set_material_instance_texture_parameter_value(mi, "BaseColorTex", pool_tex)
        if isinstance(env_tex, unreal.Texture2D):
            mel.set_material_instance_texture_parameter_value(mi, "SwirlTex", env_tex)
        mel.set_material_instance_vector_parameter_value(mi, "Tint", unreal.LinearColor(0.95, 0.30, 1.0, 1.0))
        mel.update_material_instance(mi)
        eal.save_loaded_asset(mi)
        pf.log(f"Wired DarkEco MI ({label}) -> M_JakDarkEcoAnim")

    pool_mi = eal.load_asset(
        "/Game/MercActors/water-anim-misty-dark-eco-pool/water-anim-misty-dark-eco-pool/Materials/mis-darkecowater-envmap"
    )
    if isinstance(pool_mi, unreal.MaterialInstanceConstant):
        _wire_darkeco_mi(pool_mi, "MercActor mis-darkecowater-envmap")

    # Inspect darkeco-pool_mb static mesh and ensure only water materials use M_JakDarkEcoAnim (never precursor metal walls!)
    dark_sm = eal.load_asset("/Game/Authentic/misty/misty_visual/StaticMeshes/darkeco-pool_mb")
    if isinstance(dark_sm, unreal.StaticMesh):
        b = dark_sm.get_bounds()
        pf.log(f"darkeco-pool_mb bounds origin={b.origin} box_ext={b.box_extent}")
        for idx, sm_slot in enumerate(list(dark_sm.get_editor_property("static_materials") or [])):
            mi = sm_slot.get_editor_property("material_interface")
            pf.log(f"darkeco-pool_mb slot[{idx}]: {mi.get_path_name() if mi else 'None'}")
            if isinstance(mi, unreal.MaterialInstanceConstant) and "darkeco" in mi.get_name().lower():
                _wire_darkeco_mi(mi, f"darkeco-pool_mb slot[{idx}]")

    # Inspect L_misty actors around darkeco / water / ocean
    misty_map = "/Game/Maps/Levels/L_misty"
    if eal.does_asset_exist(misty_map):
        level_sub.load_level(misty_map)
        changed = False
        for act in list(actor_sub.get_all_level_actors() or []):
            sm_comp = act.get_component_by_class(unreal.StaticMeshComponent)
            if not sm_comp:
                continue
            sm = sm_comp.get_editor_property("static_mesh")
            if not sm:
                continue
            nm = sm.get_name().lower()
            if "darkeco" in nm or "silo" in nm or "ocean" in nm or "water" in nm:
                loc = act.get_actor_location()
                origin, ext = act.get_actor_bounds(False)
                pf.log(f"L_misty actor '{act.get_actor_label()}' mesh={nm} hidden={act.is_hidden_ed()} loc={loc} bounds_orig={origin} bounds_ext={ext}")
                if "darkeco-pool" in nm:
                    act.set_actor_hidden_in_game(False)
                    sm_comp.set_visibility(True, True)
                    changed = True
        if changed:
            level_sub.save_current_level()
        level_sub.load_level("/Engine/Maps/Entry")
    return d_mat


def rebuild_sprite_alpha_material() -> list[unreal.Material]:
    atlas_tex = eal.load_asset("/Game/Sandover/Textures/T_JakEffectsAtlas")
    if not isinstance(atlas_tex, unreal.Texture2D):
        raise RuntimeError("Missing /Game/Sandover/Textures/T_JakEffectsAtlas")

    def _build_sprite(name: str, blend_mode, boost: float, fade_cm: float, alpha_pow: float | None) -> unreal.Material:
        mat = pf._recreate_material("/Game/Sandover", name)
        mat.set_editor_property("blend_mode", blend_mode)
        mat.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
        mat.set_editor_property("two_sided", True)
        mat.set_editor_property("used_with_instanced_static_meshes", True)

        c_r = pf._cust(mat, 0, 1.0, -1100, -320)
        c_g = pf._cust(mat, 1, 1.0, -1100, -240)
        c_b = pf._cust(mat, 2, 1.0, -1100, -160)
        c_a = pf._cust(mat, 3, 1.0, -1100, -80)
        c_cell = pf._cust(mat, 4, 0.0, -1100, 100)
        tint_rgb = pf._app3(mat, c_r, c_g, c_b, -780, -240)

        cell_safe = pf._add(mat, c_cell, pf._scalar(mat, 0.05, -1100, 180), -940, 120)
        fmod_n = mel.create_material_expression(mat, unreal.MaterialExpressionFmod, -780, 40)
        pf._link(cell_safe, fmod_n, "A")
        pf._link(pf._scalar(mat, 8.0, -940, 20), fmod_n, "B")
        col = mel.create_material_expression(mat, unreal.MaterialExpressionFloor, -620, 40)
        pf._link(fmod_n, col, "")
        div_row = pf._div(mat, cell_safe, pf._scalar(mat, 8.0, -940, 260), -780, 180)
        row = mel.create_material_expression(mat, unreal.MaterialExpressionFloor, -620, 180)
        pf._link(div_row, row, "")
        col_row = pf._app2(mat, col, row, -460, 110)

        uv_raw = mel.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate, -940, 360)
        uv_inset = pf._lerp(mat, pf._const2(mat, 0.025, 0.025, -940, 450), pf._const2(mat, 0.975, 0.975, -940, 530), uv_raw, -680, 400)
        atlas_uv = pf._mul(mat, pf._add(mat, col_row, uv_inset, -320, 240), pf._const2(mat, 1.0 / 8.0, 1.0 / 6.0, -460, 340), -160, 240)

        tex_n = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSample, 40, 80)
        tex_n.set_editor_property("texture", atlas_tex)
        if hasattr(unreal, "SamplerSourceMode"):
            tex_n.set_editor_property("sampler_source", unreal.SamplerSourceMode.SSM_CLAMP_WORLD_GROUP_SETTINGS)
        pf._link(atlas_uv, tex_n, "UVs")

        colored_rgb = pf._mul(mat, pf._mul(mat, tex_n, pf._scalar(mat, boost, -120, -100), 260, -60, a_out="RGB", b_out=""), tint_rgb, 460, -140)
        alpha_mul = pf._mul(mat, tex_n, c_a, 260, 160, a_out="A", b_out="")
        if alpha_pow is not None:
            alpha_clamped = pf._clamp(mat, alpha_mul, 0.0, 1.0, 400, 160)
            alpha_shaped = pf._pow(mat, alpha_clamped, alpha_pow, 520, 160)
            soft_a = pf._depth_fade(mat, alpha_shaped, fade_cm, 680, 160)
            pf._prop(colored_rgb, unreal.MaterialProperty.MP_EMISSIVE_COLOR)
            pf._prop(soft_a, unreal.MaterialProperty.MP_OPACITY)
        else:
            soft_a = pf._depth_fade(mat, alpha_mul, fade_cm, 460, 160)
            final_em = pf._mul(mat, colored_rgb, soft_a, 660, 20)
            pf._prop(final_em, unreal.MaterialProperty.MP_EMISSIVE_COLOR)
        mel.recompile_material(mat)
        eal.save_loaded_asset(mat)
        return mat

    m_alp = _build_sprite("M_JakSpriteAlpha", unreal.BlendMode.BLEND_TRANSLUCENT, boost=1.65, fade_cm=48.0, alpha_pow=1.35)
    m_add = _build_sprite("M_JakSpriteAdditive", unreal.BlendMode.BLEND_ADDITIVE, boost=1.20, fade_cm=25.0, alpha_pow=None)
    pf.log("Rebuilt M_JakSpriteAlpha (boost=1.65, DepthFade=48cm, alpha_pow=1.35) & M_JakSpriteAdditive")
    return [m_alp, m_add]


def main() -> None:
    opaque_mat = eal.load_asset("/Game/Sandover/M_JakWorldOpaque")
    char_mat = eal.load_asset("/Game/Sandover/M_JakCharacter")
    eye_mat = eal.load_asset("/Game/Sandover/M_JakEye")
    if not all(isinstance(x, unreal.MaterialInterface) for x in (opaque_mat, char_mat, eye_mat)):
        raise RuntimeError("Missing core Jak materials (M_JakWorldOpaque / M_JakCharacter / M_JakEye)")

    # 1. Force reimport welded eichar_upgraded_ue.glb & sidekick_upgraded_ue.glb cleanly
    # Remove only the SkeletalMesh subdirs (preserve /Game/Characters/Daxter/Materials & Textures!)
    if eal.does_directory_exist("/Game/Characters/Jak/eichar_upgraded_ue"):
        eal.delete_directory("/Game/Characters/Jak/eichar_upgraded_ue")
    jak_up_root, _ = pf.import_glb(
        pf.RAW_DIR / "Characters" / "eichar_upgraded_ue.glb",
        "/Game/Characters/Jak",
        force_clean_dir=False,
        expect_morphs=True,
    )

    if eal.does_directory_exist("/Game/Characters/Daxter/sidekick_upgraded_ue"):
        eal.delete_directory("/Game/Characters/Daxter/sidekick_upgraded_ue")
    dax_up_root, _ = pf.import_glb(
        pf.RAW_DIR / "Characters" / "sidekick_upgraded_ue.glb",
        "/Game/Characters/Daxter",
        force_clean_dir=False,
        expect_morphs=True,
    )

    pf.reparent_non_eye_mis_opaque(jak_up_root, char_mat)
    pf.wire_upgraded_daxter_fur(dax_up_root, opaque_mat)
    pf.reparent_all_programmer_eyes(eye_mat)

    # 2. Dark Eco + Sprites
    d_mat = upgrade_dark_eco_and_inspect_misty()
    sp_mats = rebuild_sprite_alpha_material()

    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
    pf.log("V2 assets saved; awaiting GPU shader compilation...")
    pf._start_shader_compile_watcher([d_mat] + sp_mats, timeout_sec=150.0)


if __name__ == "__main__":
    try:
        main()
    except Exception:
        pf.log("FATAL EXCEPTION:\n" + traceback.format_exc())
        if os.environ.get("JAK_QUIT_EDITOR", "1") != "0":
            unreal.SystemLibrary.quit_editor()
        raise
