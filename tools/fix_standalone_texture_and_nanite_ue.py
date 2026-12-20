"""Fix Nanite usage flags and remove cross-game Jak 2 default texture refs.

Fixes confirmed in standalone cooked build logs:
  1. Enables used_with_nanite on /Game/Sandover/M_JakWorldOpaque and
     /Game/Sandover/M_JakWorldMasked (fixes MI_AzielRock_* falling back to
     Default Material on Nanite rocks).
  2. Disables Nanite on /Game/Sandover/OceanGrid/SM_SandoverOceanGrid (uses
     MSM_SINGLE_LAYER_WATER, unsupported on Nanite) and any /Game/ StaticMesh
     with Nanite enabled that uses /InterchangeAssets/gltf/M_Default,
     TRANSLUCENT, or SINGLE_LAYER_WATER materials.
  3. Replaces /Game/Jak2/MercActors/jakb/Textures/HybridPBR/T_Jakb_Hybrid_*
     defaults on shared master materials (M_Daxter_Undercoat_Hybrid,
     M_Daxter_FurShell_Hybrid, M_Daxter_Undercoat, M_JakCharacter_HybridPBR_UV2)
     with Engine default textures so Jak 1 never loads 299 MB of Jak 2 textures
     or falls back to Jak 2 albedo/normal maps.
  4. Verifies every MI under /Game/Characters/Daxter/sidekick_upgraded_ue/Materials/
     (excluding programmer_eye_*) explicitly overrides its HybridPBR texture params.
"""

from __future__ import annotations

import unreal

eal = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary
ar = unreal.AssetRegistryHelpers.get_asset_registry()


def _log(msg: str) -> None:
    unreal.log(f"[FixTexNanite] {msg}")


def _find_engine_linear_tex(fallback_tex: unreal.Texture2D) -> unreal.Texture2D:
    for path in (
        "/Engine/EngineMaterials/DefaultDiffuse",
        "/Engine/EngineResources/DefaultTexture",
        "/Engine/EngineResources/WhiteSquareTexture",
        "/Engine/EngineResources/Black",
    ):
        t = eal.load_asset(path)
        if isinstance(t, unreal.Texture2D) and not t.get_editor_property("srgb"):
            _log(f"Selected linear engine fallback texture: {path}")
            return t
    return fallback_tex


def _is_jak2_jakb_tex(tex_obj) -> bool:
    if tex_obj is None:
        return False
    p = tex_obj.get_path_name()
    return "/Game/Jak2/MercActors/jakb/Textures/HybridPBR/T_Jakb_Hybrid_" in p


def _iter_mat_expressions(mat: unreal.Material) -> list:
    if hasattr(mel, "get_material_expressions"):
        return list(mel.get_material_expressions(mat) or [])
    if hasattr(mat, "get_editor_property"):
        try:
            return list(mat.get_editor_property("expressions") or [])
        except Exception:
            pass
    return []


def _check_mat_stats(mat: unreal.Material, label: str) -> int:
    try:
        st = mel.get_statistics(mat)
        ps = int(getattr(st, "num_pixel_shader_instructions", 0))
        vs = int(getattr(st, "num_vertex_shader_instructions", 0))
        _log(f"[STATS] {label}: ps_instr={ps} vs_instr={vs}")
        return ps
    except Exception as e:
        _log(f"[STATS] {label}: unavailable ({e})")
        return -1


def fix_nanite_materials_and_meshes() -> int:
    # 1. Enable used_with_nanite on M_JakWorldOpaque & M_JakWorldMasked
    for mp in ("/Game/Sandover/M_JakWorldOpaque", "/Game/Sandover/M_JakWorldMasked"):
        mat = eal.load_asset(mp)
        if not isinstance(mat, unreal.Material):
            raise RuntimeError(f"Missing required material: {mp}")
        was = bool(mat.get_editor_property("used_with_nanite"))
        if not was:
            mat.set_editor_property("used_with_nanite", True)
            mel.recompile_material(mat)
            eal.save_loaded_asset(mat)
            _log(f"Enabled used_with_nanite=True, recompiled & saved {mp}")
        else:
            _log(f"{mp} already has used_with_nanite=True")
        _check_mat_stats(mat, mp)

    # 2. Explicitly disable Nanite on SM_SandoverOceanGrid (SingleLayerWater)
    ocean_sm_path = "/Game/Sandover/OceanGrid/SM_SandoverOceanGrid/StaticMeshes/SM_SandoverOceanGrid"
    ocean_sm = eal.load_asset(ocean_sm_path)
    if isinstance(ocean_sm, unreal.StaticMesh):
        ns = ocean_sm.get_editor_property("nanite_settings")
        if ns.get_editor_property("enabled"):
            ns.set_editor_property("enabled", False)
            ocean_sm.set_editor_property("nanite_settings", ns)
            eal.save_loaded_asset(ocean_sm)
            _log(f"Disabled Nanite on {ocean_sm_path}")
        else:
            _log(f"Nanite already disabled on {ocean_sm_path}")
    else:
        _log(f"[WARN] Could not load {ocean_sm_path}")

    # 3. Scan all /Game/ StaticMeshes with Nanite enabled and disable on incompatible materials
    sm_assets = ar.get_assets_by_class(
        unreal.TopLevelAssetPath("/Script/Engine", "StaticMesh"), True
    )
    disabled_count = 0
    for ad in sm_assets:
        pkg = str(ad.package_name)
        if not pkg.startswith("/Game/"):
            continue
        sm = eal.load_asset(pkg)
        if not isinstance(sm, unreal.StaticMesh):
            continue
        ns = sm.get_editor_property("nanite_settings")
        if not ns or not ns.get_editor_property("enabled"):
            continue
        needs_disable = False
        reasons = []
        for smat in list(sm.get_editor_property("static_materials") or []):
            mi = smat.material_interface
            if not mi:
                continue
            base_mat = mi.get_base_material() if hasattr(mi, "get_base_material") else mi
            if not isinstance(base_mat, unreal.Material):
                continue
            bpath = base_mat.get_path_name().split(".")[0]
            bm = str(base_mat.get_editor_property("blend_mode"))
            sm_model = str(base_mat.get_editor_property("shading_model"))
            used_nanite = bool(base_mat.get_editor_property("used_with_nanite"))
            if (
                bpath == "/InterchangeAssets/gltf/M_Default"
                or "TRANSLUCENT" in bm
                or "SINGLE_LAYER_WATER" in sm_model
                or not used_nanite
            ):
                needs_disable = True
                reasons.append(f"{bpath}(nanite={used_nanite},blend={bm},shading={sm_model})")
        if needs_disable:
            ns.set_editor_property("enabled", False)
            sm.set_editor_property("nanite_settings", ns)
            eal.save_loaded_asset(sm)
            disabled_count += 1
            _log(f"Disabled Nanite on {pkg} due to: {', '.join(sorted(set(reasons)))}")
    _log(f"Disabled Nanite on {disabled_count} additional incompatible StaticMesh(es)")
    return disabled_count


def fix_daxter_and_uv2_master_defaults() -> None:
    def_color = eal.load_asset("/Engine/EngineResources/DefaultTexture")
    def_normal = eal.load_asset("/Engine/EngineMaterials/DefaultNormal")
    if not isinstance(def_color, unreal.Texture2D) or not isinstance(def_normal, unreal.Texture2D):
        raise RuntimeError("Could not load Engine DefaultTexture / DefaultNormal")
    def_linear = _find_engine_linear_tex(def_color)

    # Check what M_JakCharacter_HybridPBR already uses for grayscale params
    ref_mat = eal.load_asset("/Game/Sandover/M_JakCharacter_HybridPBR")
    if isinstance(ref_mat, unreal.Material):
        for expr in _iter_mat_expressions(ref_mat):
            if isinstance(expr, unreal.MaterialExpressionTextureSampleParameter2D):
                pname = str(expr.get_editor_property("parameter_name"))
                tex = expr.get_editor_property("texture")
                stype = str(expr.get_editor_property("sampler_type"))
                _log(f"[REF M_JakCharacter_HybridPBR] {pname} ({stype}) -> {tex.get_path_name() if tex else None}")

    master_paths = (
        "/Game/Characters/Daxter/Materials/M_Daxter_Undercoat_Hybrid",
        "/Game/Characters/Daxter/Materials/M_Daxter_FurShell_Hybrid",
        "/Game/Characters/Daxter/Materials/M_Daxter_Undercoat",
        "/Game/Sandover/M_JakCharacter_HybridPBR_UV2",
    )

    for mp in master_paths:
        mat = eal.load_asset(mp)
        if not isinstance(mat, unreal.Material):
            raise RuntimeError(f"Missing master material: {mp}")
        changed = 0
        for expr in _iter_mat_expressions(mat):
            if isinstance(
                expr,
                (
                    unreal.MaterialExpressionTextureSampleParameter2D,
                    unreal.MaterialExpressionTextureObjectParameter,
                    unreal.MaterialExpressionTextureSample,
                    unreal.MaterialExpressionTextureObject,
                ),
            ):
                try:
                    tex = expr.get_editor_property("texture")
                except Exception:
                    continue
                if not _is_jak2_jakb_tex(tex):
                    continue
                tex_name = tex.get_path_name()
                pname = ""
                stype = ""
                try:
                    pname = str(expr.get_editor_property("parameter_name"))
                except Exception:
                    pass
                try:
                    stype = str(expr.get_editor_property("sampler_type"))
                except Exception:
                    pass

                if "NORMAL" in stype.upper() or "normal" in pname.lower() or tex_name.endswith("_N"):
                    replacement = def_normal
                elif "LINEAR_GRAYSCALE" in stype.upper() or "MASKS" in stype.upper() or "rough" in pname.lower() or "metal" in pname.lower():
                    replacement = def_linear
                    # Only switch sampler_type if linear fallback is actually sRGB
                    if replacement.get_editor_property("srgb") and isinstance(
                        expr, unreal.MaterialExpressionTextureSampleParameter2D
                    ):
                        expr.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
                        _log(f"  Adjusted sampler_type->COLOR on {mp}:{pname} for DefaultTexture compatibility")
                else:
                    replacement = def_color

                expr.set_editor_property("texture", replacement)
                changed += 1
                _log(f"  Replaced {mp}:{pname or type(expr).__name__} ({tex_name}) -> {replacement.get_path_name()}")

        if changed > 0:
            mel.recompile_material(mat)
            eal.save_loaded_asset(mat)
            _log(f"Recompiled & saved {mp} ({changed} expression(s) updated)")
        else:
            _log(f"No Jak 2 jakb texture refs found in {mp}")
        _check_mat_stats(mat, mp)


def verify_sidekick_upgraded_mis() -> None:
    dax_dir = "/Game/Characters/Daxter/sidekick_upgraded_ue/Materials"
    bc_tex = eal.load_asset("/Game/Characters/Daxter/Textures/HybridPBR/T_Daxter_Hybrid_BC")
    n_tex = eal.load_asset("/Game/Characters/Daxter/Textures/HybridPBR/T_Daxter_Hybrid_N")
    r_tex = eal.load_asset("/Game/Characters/Daxter/Textures/HybridPBR/T_Daxter_Hybrid_R")
    m_tex = eal.load_asset("/Game/Characters/Daxter/Textures/HybridPBR/T_Daxter_Hybrid_M")
    expected = {
        "BaseColorTex": bc_tex,
        "BaseColorTexture": bc_tex,
        "NormalTex": n_tex,
        "RoughnessTex": r_tex,
        "MetallicTex": m_tex,
    }
    checked = 0
    fixed = 0
    for ap in sorted(list(eal.list_assets(dax_dir, recursive=True, include_folder=False) or [])):
        mi = eal.load_asset(ap.split(".")[0])
        if not isinstance(mi, unreal.MaterialInstanceConstant):
            continue
        low = mi.get_name().lower()
        if "programmer_eye" in low:
            continue
        checked += 1
        parent = mi.get_editor_property("parent")
        parent_name = parent.get_name() if parent else ""
        # Check existing TextureParameterValues
        existing = {}
        for tpv in list(mi.get_editor_property("texture_parameter_values") or []):
            pinfo = tpv.get_editor_property("parameter_info")
            pname = str(pinfo.get_editor_property("name"))
            existing[pname] = tpv.get_editor_property("parameter_value")

        parent_mat = mi.get_base_material() if hasattr(mi, "get_base_material") else None
        parent_tex_params = set()
        if isinstance(parent_mat, unreal.Material):
            for expr in _iter_mat_expressions(parent_mat):
                if isinstance(expr, unreal.MaterialExpressionTextureSampleParameter2D):
                    parent_tex_params.add(str(expr.get_editor_property("parameter_name")))

        dirty = False
        for pname in sorted(parent_tex_params):
            val = existing.get(pname)
            if val is None or _is_jak2_jakb_tex(val):
                rep = expected.get(pname)
                if rep is not None and isinstance(rep, unreal.Texture2D):
                    mel.set_material_instance_texture_parameter_value(mi, pname, rep)
                    dirty = True
                    _log(f"  [MI FIX] {mi.get_name()} ({parent_name}) set {pname} -> {rep.get_path_name()}")
        if dirty:
            mel.update_material_instance(mi)
            eal.save_loaded_asset(mi)
            fixed += 1
        else:
            bc_val = existing.get("BaseColorTex") or existing.get("BaseColorTexture")
            _log(f"  [MI OK] {mi.get_name()} ({parent_name}) bc={bc_val.get_path_name() if bc_val else 'NONE'}")
    _log(f"Verified {checked} sidekick_upgraded_ue MIs (fixed={fixed})")


def run_final_verification() -> None:
    # 1. Re-scan all /Game/ StaticMeshes with Nanite enabled
    sm_assets = ar.get_assets_by_class(
        unreal.TopLevelAssetPath("/Script/Engine", "StaticMesh"), True
    )
    bad_nanite = 0
    nanite_total = 0
    for ad in sm_assets:
        pkg = str(ad.package_name)
        if not pkg.startswith("/Game/"):
            continue
        sm = eal.load_asset(pkg)
        if not isinstance(sm, unreal.StaticMesh):
            continue
        ns = sm.get_editor_property("nanite_settings")
        if not ns or not ns.get_editor_property("enabled"):
            continue
        nanite_total += 1
        for smat in list(sm.get_editor_property("static_materials") or []):
            mi = smat.material_interface
            if not mi:
                continue
            base_mat = mi.get_base_material() if hasattr(mi, "get_base_material") else mi
            if not isinstance(base_mat, unreal.Material):
                continue
            bpath = base_mat.get_path_name().split(".")[0]
            bm = str(base_mat.get_editor_property("blend_mode"))
            sm_model = str(base_mat.get_editor_property("shading_model"))
            used_nanite = bool(base_mat.get_editor_property("used_with_nanite"))
            if (
                not used_nanite
                or bpath == "/InterchangeAssets/gltf/M_Default"
                or "TRANSLUCENT" in bm
                or "SINGLE_LAYER_WATER" in sm_model
            ):
                bad_nanite += 1
                _log(f"[VERIFY FAIL] Nanite SM={pkg} MAT={bpath} used_nanite={used_nanite} blend={bm} shading={sm_model}")

    # 2. Verify zero /Game/Jak2/ refs in the 4 shared master materials
    jak2_refs = 0
    for mp in (
        "/Game/Characters/Daxter/Materials/M_Daxter_Undercoat_Hybrid",
        "/Game/Characters/Daxter/Materials/M_Daxter_FurShell_Hybrid",
        "/Game/Characters/Daxter/Materials/M_Daxter_Undercoat",
        "/Game/Sandover/M_JakCharacter_HybridPBR_UV2",
    ):
        mat = eal.load_asset(mp)
        for expr in _iter_mat_expressions(mat):
            try:
                tex = expr.get_editor_property("texture")
            except Exception:
                continue
            if tex and "/Game/Jak2/" in tex.get_path_name():
                jak2_refs += 1
                _log(f"[VERIFY FAIL] {mp} still references {tex.get_path_name()}")

    _log(f"[VERIFY] nanite_meshes={nanite_total} bad_nanite_mats={bad_nanite} jak2_refs_in_daxter_masters={jak2_refs}")
    if bad_nanite != 0 or jak2_refs != 0:
        raise RuntimeError(f"Verification failed: bad_nanite_mats={bad_nanite}, jak2_refs_in_daxter_masters={jak2_refs}")


def main() -> None:
    _log("=== STARTING ===")
    fix_nanite_materials_and_meshes()
    fix_daxter_and_uv2_master_defaults()
    verify_sidekick_upgraded_mis()
    run_final_verification()
    _log("=== DONE ===")


if __name__ == "__main__":
    main()
