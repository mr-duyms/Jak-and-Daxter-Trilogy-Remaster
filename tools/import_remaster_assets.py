"""Turnkey path-portable UE5.9 / 5.8 importer for remastered meshes & AI-upscaled/HD textures.

Imports all repository-bundled remaster assets under JakHybridUE/RawAssets/ after
import_from_opengoal.py builds the base levels and MercActors from the user's ISO:
  1. Shared PBR / detail / effects / water textures -> /Game/Sandover/Textures/
  2. Custom eye textures -> /Game/Sandover/Textures/Eyes/
  3. HD HUD icons -> /Game/UI/OGHud/
  4. HDRep replacement textures -> /Game/Sandover/Textures/HDRep/ (+ wire onto matching MIs)
  5. Custom Collectables & FoliageKit GLBs -> /Game/Collectables/ & /Game/FoliageKit/
  6. Daxter fur strand noise + M_Daxter_Undercoat & M_Daxter_FurShell master materials
  7. Custom & morph-enabled Characters (Jak, Daxter, Babak V2) & NPCs -> /Game/Characters/ & /Game/NPCs/
  8. Character, Daxter fur, Eye Atlas, Warpgate, LightBeam, DarkEco & Sprite shader passes
  9. AI-upscaled Hero 10 + User Batch 1 PBR texture sets

Usage via UnrealEditor-Cmd.exe (synchronous, no infinite watcher):
  UnrealEditor-Cmd.exe JakHybridUE/JakHybridUE.uproject /Engine/Maps/Entry ^
    -run=pythonscript "-script=.../tools/import_remaster_assets.py" -unattended -nop4 -nosplash
"""
from __future__ import annotations

import os
import sys
from pathlib import Path

import unreal

REPO_ROOT = Path(__file__).resolve().parents[1]
TOOLS_DIR = REPO_ROOT / "tools"
RAW_DIR = REPO_ROOT / "JakHybridUE" / "RawAssets"

if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

eal = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary
asset_tools = unreal.AssetToolsHelpers.get_asset_tools()


def log(msg: str) -> None:
    print(f"[RemasterImport] {msg}", flush=True)


def _import_png(
    src_path: Path,
    dest_dir: str,
    dest_name: str,
    *,
    is_normal: bool = False,
    is_srgb: bool = True,
    is_grayscale: bool = False,
    wrap: bool = False,
    is_ui: bool = False,
    force: bool = False,
) -> unreal.Texture2D | None:
    if not src_path.is_file():
        return None
    asset_path = f"{dest_dir}/{dest_name}"
    if not force and eal.does_asset_exist(asset_path):
        existing = eal.load_asset(asset_path)
        if isinstance(existing, unreal.Texture2D):
            return existing

    if not eal.does_directory_exist(dest_dir):
        eal.make_directory(dest_dir)

    t = unreal.AssetImportTask()
    t.filename = str(src_path)
    t.destination_path = dest_dir
    t.destination_name = dest_name
    t.automated = True
    t.replace_existing = True
    t.replace_existing_settings = True
    t.save = False
    asset_tools.import_asset_tasks([t])

    tex = eal.load_asset(asset_path)
    if not isinstance(tex, unreal.Texture2D):
        log(f"WARN: failed to import texture {src_path.name} -> {asset_path}")
        return None

    if is_normal:
        tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_NORMALMAP)
        tex.set_editor_property("srgb", False)
    elif is_grayscale:
        tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_GRAYSCALE)
        tex.set_editor_property("srgb", False)
    else:
        tex.set_editor_property("srgb", is_srgb)

    if is_ui and hasattr(unreal, "TextureGroup"):
        try:
            tex.set_editor_property("lod_group", unreal.TextureGroup.TEXTUREGROUP_UI)
        except Exception:
            pass

    if wrap and hasattr(unreal, "TextureAddress"):
        tex.set_editor_property("address_x", unreal.TextureAddress.TA_WRAP)
        tex.set_editor_property("address_y", unreal.TextureAddress.TA_WRAP)

    eal.save_loaded_asset(tex)
    return tex


def _disable_nanite_under(root_dir: str) -> None:
    if not eal.does_directory_exist(root_dir):
        return
    for ap in list(eal.list_assets(root_dir, recursive=True, include_folder=False) or []):
        obj = eal.load_asset(ap.split(".")[0])
        if isinstance(obj, (unreal.StaticMesh, unreal.SkeletalMesh)):
            try:
                ns = obj.get_editor_property("nanite_settings")
                if ns and ns.get_editor_property("enabled"):
                    ns.set_editor_property("enabled", False)
                    obj.set_editor_property("nanite_settings", ns)
                    eal.save_loaded_asset(obj)
            except Exception:
                pass


def _import_static_glb(glb_path: Path, dest_dir: str, force: bool = False) -> list[str]:
    if not glb_path.is_file():
        return []
    sub_root = f"{dest_dir}/{glb_path.stem}"
    if not force and (eal.does_directory_exist(sub_root) or eal.does_directory_exist(dest_dir)):
        check_root = sub_root if eal.does_directory_exist(sub_root) else dest_dir
        existing = list(eal.list_assets(check_root, recursive=True, include_folder=False) or [])
        if any(isinstance(eal.load_asset(ap.split(".")[0]), unreal.StaticMesh) for ap in existing):
            _disable_nanite_under(check_root)
            return existing

    if not eal.does_directory_exist(dest_dir):
        eal.make_directory(dest_dir)
    t = unreal.AssetImportTask()
    t.filename = str(glb_path)
    t.destination_path = dest_dir
    t.automated = True
    t.replace_existing = True
    t.replace_existing_settings = True
    t.save = True
    asset_tools.import_asset_tasks([t])

    scan_root = sub_root if eal.does_directory_exist(sub_root) else dest_dir
    _disable_nanite_under(scan_root)
    return list(eal.list_assets(scan_root, recursive=True, include_folder=False) or [])


def _link(src, dst, dst_in: str = "", src_out: str = "") -> None:
    if not mel.connect_material_expressions(src, src_out, dst, dst_in):
        raise RuntimeError(f"Material connect failed: {src} -> {dst}[{dst_in}]")


def _prop(expr, mprop, src_out: str = "") -> None:
    if not mel.connect_material_property(expr, src_out, mprop):
        raise RuntimeError(f"Material property connect failed: {mprop}")


def _scalar(mat, val: float, x: int, y: int):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionConstant, x, y)
    e.set_editor_property("r", float(val))
    return e


def _const3(mat, rgb: tuple[float, float, float], x: int, y: int):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector, x, y)
    e.set_editor_property("constant", unreal.LinearColor(float(rgb[0]), float(rgb[1]), float(rgb[2]), 1.0))
    return e


def _mul(mat, a, b, x: int, y: int, a_out: str = "", b_out: str = ""):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionMultiply, x, y)
    _link(a, e, "A", src_out=a_out)
    _link(b, e, "B", src_out=b_out)
    return e


def _add(mat, a, b, x: int, y: int, a_out: str = "", b_out: str = ""):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionAdd, x, y)
    _link(a, e, "A", src_out=a_out)
    _link(b, e, "B", src_out=b_out)
    return e


def _sub(mat, a, b, x: int, y: int, a_out: str = "", b_out: str = ""):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionSubtract, x, y)
    _link(a, e, "A", src_out=a_out)
    _link(b, e, "B", src_out=b_out)
    return e


def _lerp(mat, a, b, alpha, x: int, y: int):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionLinearInterpolate, x, y)
    _link(a, e, "A")
    _link(b, e, "B")
    _link(alpha, e, "Alpha")
    return e


def _mask(mat, src, ch: str, x: int, y: int):
    e = mel.create_material_expression(mat, unreal.MaterialExpressionComponentMask, x, y)
    e.set_editor_property("r", "r" in ch)
    e.set_editor_property("g", "g" in ch)
    e.set_editor_property("b", "b" in ch)
    e.set_editor_property("a", "a" in ch)
    _link(src, e, "")
    return e


def _ensure_daxter_fur_materials(noise_tex: unreal.Texture2D, force: bool = False) -> None:
    under_path = "/Game/Characters/Daxter/Materials/M_Daxter_Undercoat"
    shell_path = "/Game/Characters/Daxter/Materials/M_Daxter_FurShell"
    pkg = "/Game/Characters/Daxter/Materials"
    eal.make_directory(pkg)

    white = eal.load_asset("/Engine/EngineResources/WhiteSquareTexture")
    def_nrm = None
    for cand_n in (
        "/Engine/EngineMaterials/DefaultNormal",
        "/Game/Characters/Jak/Textures/HybridPBR/T_Jak_Hybrid_N",
    ):
        if eal.does_asset_exist(cand_n):
            def_nrm = eal.load_asset(cand_n)
            break
    if def_nrm is None:
        def_nrm = white

    if force or not eal.does_asset_exist(under_path):
        mat = (
            eal.load_asset(under_path)
            if eal.does_asset_exist(under_path)
            else asset_tools.create_asset("M_Daxter_Undercoat", pkg, unreal.Material, unreal.MaterialFactoryNew())
        )
        mel.delete_all_material_expressions(mat)
        mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_OPAQUE)
        mat.set_editor_property("used_with_skeletal_mesh", True)
        mat.set_editor_property("used_with_morph_targets", True)

        uv0 = mel.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate, -1100, -160)
        uv0.set_editor_property("coordinate_index", 0)
        bc = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D, -820, -240)
        bc.set_editor_property("parameter_name", "BaseColorTex")
        bc.set_editor_property("group", "JakFur")
        bc.set_editor_property("texture", white)
        _link(uv0, bc, "UVs")

        rim_col = _mul(mat, bc, _const3(mat, (1.26, 1.05, 0.80), -700, -60), -460, -140)
        fres = mel.create_material_expression(mat, unreal.MaterialExpressionFresnel, -780, -400)
        fres.set_editor_property("exponent", 3.0)
        fres.set_editor_property("base_reflect_fraction", 0.04)
        rim_alpha = _mul(mat, fres, _scalar(mat, 0.28, -640, -320), -460, -340)
        col_final = _lerp(mat, bc, rim_col, rim_alpha, -220, -220)

        nrm = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D, -820, 120)
        nrm.set_editor_property("parameter_name", "NormalTex")
        nrm.set_editor_property("group", "JakFur")
        nrm.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)
        nrm.set_editor_property("texture", def_nrm if def_nrm else white)
        _link(uv0, nrm, "UVs")

        _prop(col_final, unreal.MaterialProperty.MP_BASE_COLOR)
        _prop(nrm, unreal.MaterialProperty.MP_NORMAL)
        _prop(_scalar(mat, 0.88, -220, 180), unreal.MaterialProperty.MP_ROUGHNESS)
        _prop(_scalar(mat, 0.14, -220, 260), unreal.MaterialProperty.MP_SPECULAR)
        _prop(_scalar(mat, 0.0, -220, 340), unreal.MaterialProperty.MP_METALLIC)
        mel.recompile_material(mat)
        eal.save_loaded_asset(mat)
        log("Built /Game/Characters/Daxter/Materials/M_Daxter_Undercoat")

    if force or not eal.does_asset_exist(shell_path):
        mat = (
            eal.load_asset(shell_path)
            if eal.does_asset_exist(shell_path)
            else asset_tools.create_asset("M_Daxter_FurShell", pkg, unreal.Material, unreal.MaterialFactoryNew())
        )
        mel.delete_all_material_expressions(mat)
        mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_MASKED)
        mat.set_editor_property("two_sided", False)
        mat.set_editor_property("opacity_mask_clip_value", 0.08)
        mat.set_editor_property("used_with_skeletal_mesh", True)
        mat.set_editor_property("used_with_morph_targets", True)

        uv0 = mel.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate, -1380, -120)
        uv0.set_editor_property("coordinate_index", 0)
        uv1 = mel.create_material_expression(mat, unreal.MaterialExpressionTextureCoordinate, -1380, 260)
        uv1.set_editor_property("coordinate_index", 1)
        h_raw = _mask(mat, uv1, "r", -1180, 260)
        h_clamp = mel.create_material_expression(mat, unreal.MaterialExpressionSaturate, -1000, 260)
        _link(h_raw, h_clamp, "")

        bc = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D, -960, -260)
        bc.set_editor_property("parameter_name", "BaseColorTex")
        bc.set_editor_property("group", "JakFur")
        bc.set_editor_property("texture", white)
        _link(uv0, bc, "UVs")

        uv_fine = _mul(mat, uv0, _scalar(mat, 92.0, -1220, 40), -1100, -40)
        uv_med = _mul(mat, uv0, _scalar(mat, 38.0, -1220, 120), -1100, 120)

        n_fine = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D, -880, -40)
        n_fine.set_editor_property("parameter_name", "StrandNoiseTex")
        n_fine.set_editor_property("group", "JakFur")
        n_fine.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_GRAYSCALE)
        n_fine.set_editor_property("texture", noise_tex)
        _link(uv_fine, n_fine, "UVs")

        n_med = mel.create_material_expression(mat, unreal.MaterialExpressionTextureSampleParameter2D, -880, 140)
        n_med.set_editor_property("parameter_name", "StrandNoiseTex")
        n_med.set_editor_property("group", "JakFur")
        n_med.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_GRAYSCALE)
        n_med.set_editor_property("texture", noise_tex)
        _link(uv_med, n_med, "UVs")

        noise_mix = _add(
            mat,
            _mul(mat, n_fine, _scalar(mat, 0.75, -680, 20), -560, -40, a_out="R"),
            _mul(mat, n_med, _scalar(mat, 0.25, -680, 160), -560, 120, a_out="R"),
            -400, 40,
        )
        thresh = _mul(mat, h_clamp, _scalar(mat, 0.68, -840, 320), -620, 300)
        op_mask = _sub(mat, noise_mix, thresh, -240, 120)

        root_shade = _lerp(mat, _scalar(mat, 0.62, -820, -420), _scalar(mat, 1.24, -820, -340), h_clamp, -580, -360)
        fur_lit = _mul(mat, bc, root_shade, -400, -260)

        fres = mel.create_material_expression(mat, unreal.MaterialExpressionFresnel, -780, -560)
        fres.set_editor_property("exponent", 3.0)
        rim_tint = _mul(
            mat,
            bc,
            _mul(mat, fres, _mul(mat, h_clamp, _scalar(mat, 0.42, -620, -480), -480, -520), -400, -520),
            -240, -440,
        )
        col_final = _add(mat, fur_lit, rim_tint, -120, -280)

        time_node = mel.create_material_expression(mat, unreal.MaterialExpressionTime, -1200, 500)
        wpos = mel.create_material_expression(mat, unreal.MaterialExpressionWorldPosition, -1200, 620)
        w_x = _mul(mat, _mask(mat, wpos, "r", -1020, 580), _scalar(mat, 0.025, -1020, 660), -880, 600)
        w_y = _mul(mat, _mask(mat, wpos, "g", -1020, 720), _scalar(mat, 0.022, -1020, 800), -880, 740)
        phase = _add(mat, _mul(mat, time_node, _scalar(mat, 0.65, -1020, 500), -880, 500), _add(mat, w_x, w_y, -740, 660), -620, 560)
        sine_wave = mel.create_material_expression(mat, unreal.MaterialExpressionSine, -480, 560)
        _link(phase, sine_wave, "")
        h_sq = _mul(mat, h_clamp, h_clamp, -820, 400)
        wpo_vec = _mul(
            mat,
            _mul(mat, sine_wave, h_sq, -340, 520),
            _const3(mat, (0.18, 0.18, 0.08), -340, 660),
            -180, 540,
        )

        _prop(col_final, unreal.MaterialProperty.MP_BASE_COLOR)
        _prop(op_mask, unreal.MaterialProperty.MP_OPACITY_MASK)
        _prop(_scalar(mat, 0.86, -180, 220), unreal.MaterialProperty.MP_ROUGHNESS)
        _prop(_scalar(mat, 0.16, -180, 290), unreal.MaterialProperty.MP_SPECULAR)
        _prop(_scalar(mat, 0.0, -180, 360), unreal.MaterialProperty.MP_METALLIC)
        _prop(wpo_vec, unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
        mel.recompile_material(mat)
        eal.save_loaded_asset(mat)
        log("Built /Game/Characters/Daxter/Materials/M_Daxter_FurShell")


def _wire_hdrep_textures(hd_textures: dict[str, unreal.Texture2D]) -> int:
    if not hd_textures:
        return 0
    updated = 0
    for root_dir in ("/Game/Authentic", "/Game/MercActors"):
        if not eal.does_directory_exist(root_dir):
            continue
        for ap in list(eal.list_assets(root_dir, recursive=True, include_folder=False) or []):
            mi = eal.load_asset(ap.split(".")[0])
            if not isinstance(mi, unreal.MaterialInstanceConstant):
                continue
            mi_low = mi.get_name().lower()
            stem = mi_low.replace("-envmap", "")
            cand = hd_textures.get(stem) or hd_textures.get(mi_low)
            if cand is None:
                continue
            param_name = None
            for p in ("BaseColorTex", "BaseColorTexture", "BaseColor"):
                try:
                    if mel.get_material_instance_texture_parameter_value(mi, p) is not None:
                        param_name = p
                        break
                except Exception:
                    pass
            if param_name is None:
                param_name = "BaseColorTex"
            mel.set_material_instance_texture_parameter_value(mi, param_name, cand)
            mel.update_material_instance(mi)
            eal.save_loaded_asset(mi)
            updated += 1
    return updated


def main() -> None:
    args = os.environ.get("JAK_PY_ARGS", "").split() + sys.argv[1:]
    force = "--force" in args

    if not RAW_DIR.is_dir():
        log(f"Missing RawAssets directory: {RAW_DIR}")
        return

    # 1. Shared PBR / Effects / Water textures
    tex_dir = RAW_DIR / "Textures"
    shared_count = 0
    if tex_dir.is_dir():
        for png in sorted(tex_dir.glob("*.png")):
            stem = png.stem
            is_norm = stem.endswith("_N") or "Normal" in stem
            is_rough = stem.endswith("_R")
            tex = _import_png(
                png,
                "/Game/Sandover/Textures",
                stem,
                is_normal=is_norm,
                is_srgb=(not is_norm and not is_rough),
                wrap=True,
                force=force,
            )
            if tex:
                shared_count += 1
    log(f"1/9 Shared PBR/Effect textures ready: {shared_count}")

    # 2. Custom Eye textures
    eyes_dir = tex_dir / "Eyes"
    eye_count = 0
    if eyes_dir.is_dir():
        for png in sorted(eyes_dir.glob("*.png")):
            if _import_png(png, "/Game/Sandover/Textures/Eyes", png.stem, is_srgb=True, force=force):
                eye_count += 1
    log(f"2/9 Eye textures ready: {eye_count}")

    # 3. HD HUD icons
    hud_dir = RAW_DIR / "UI" / "OGHud"
    hud_count = 0
    if hud_dir.is_dir():
        for png in sorted(hud_dir.glob("*.png")):
            if _import_png(png, "/Game/UI/OGHud", png.stem, is_srgb=True, is_ui=True, force=force):
                hud_count += 1
    log(f"3/9 HD HUD textures ready: {hud_count}")

    # 4. HDRep replacement textures
    hdrep_dir = tex_dir / "HDRep"
    hd_textures: dict[str, unreal.Texture2D] = {}
    if hdrep_dir.is_dir():
        for png in sorted(hdrep_dir.glob("*.png")):
            tex = _import_png(png, "/Game/Sandover/Textures/HDRep", png.stem, is_srgb=True, wrap=True, force=force)
            if tex:
                hd_textures[png.stem.lower()] = tex
    hd_wired = _wire_hdrep_textures(hd_textures)
    log(f"4/9 HDRep textures ready: {len(hd_textures)} (wired {hd_wired} MIs)")

    # 5. Custom Collectables & FoliageKit GLBs
    col_dir = RAW_DIR / "Collectables"
    col_count = 0
    for name in (
        "SM_JakOrb_Clean.glb",
        "SM_JakCrateWoodV2_Aligned.glb",
        "SM_JakCrateIronV2_Aligned.glb",
        "buzzer-lod0.glb",
        "fuel-cell-lod0.glb",
    ):
        p = col_dir / name
        if p.is_file():
            _import_static_glb(p, f"/Game/Collectables/{p.stem}", force=force)
            col_count += 1

    fol_dir = RAW_DIR / "FoliageKit"
    fol_count = 0
    if fol_dir.is_dir():
        for glb in sorted(fol_dir.glob("*.glb")):
            _import_static_glb(glb, f"/Game/FoliageKit/{glb.stem}", force=force)
            fol_count += 1
    log(f"5/9 Collectables ({col_count}) & FoliageKit ({fol_count}) ready")

    # 6. Daxter fur noise & master materials
    fur_noise_path = RAW_DIR / "Characters" / "T_JakFur_StrandNoise.png"
    noise_tex = _import_png(
        fur_noise_path,
        "/Game/Characters/Daxter/Textures",
        "T_JakFur_StrandNoise",
        is_grayscale=True,
        is_srgb=False,
        wrap=True,
        force=force,
    )
    if isinstance(noise_tex, unreal.Texture2D):
        _ensure_daxter_fur_materials(noise_tex, force=force)
    log("6/9 Daxter fur noise & materials ready")

    # 7 & 8. Characters, NPCs, morphs, fur, EyeAtlas & sprite shaders
    try:
        import apply_playtest_fixes_ue as pfix

        opaque_mat = eal.load_asset("/Game/Sandover/M_JakWorldOpaque")
        if not isinstance(opaque_mat, unreal.Material):
            raise RuntimeError("Missing /Game/Sandover/M_JakWorldOpaque")

        for extra_mat in (
            opaque_mat,
            eal.load_asset("/Game/Characters/Daxter/Materials/M_Daxter_Undercoat"),
            eal.load_asset("/Game/Characters/Daxter/Materials/M_Daxter_FurShell"),
        ):
            if isinstance(extra_mat, unreal.Material):
                changed = False
                if not extra_mat.get_editor_property("used_with_skeletal_mesh"):
                    extra_mat.set_editor_property("used_with_skeletal_mesh", True)
                    changed = True
                if not extra_mat.get_editor_property("used_with_morph_targets"):
                    extra_mat.set_editor_property("used_with_morph_targets", True)
                    changed = True
                if changed:
                    mel.recompile_material(extra_mat)
                    eal.save_loaded_asset(extra_mat)

        chars_dir = RAW_DIR / "Characters"
        jak_og_root = dax_og_root = jak_up_root = dax_up_root = None

        if (chars_dir / "eichar_og_morphs_ue.glb").is_file():
            jak_og_root, _ = pfix.import_glb(chars_dir / "eichar_og_morphs_ue.glb", "/Game/Characters/AuthenticJak", force_clean_dir=force)
        if (chars_dir / "sidekick_og_morphs_ue.glb").is_file():
            dax_og_root, _ = pfix.import_glb(chars_dir / "sidekick_og_morphs_ue.glb", "/Game/Characters/AuthenticDaxter", force_clean_dir=force)
        if (chars_dir / "jak_v3_ue.glb").is_file():
            pfix.import_glb(chars_dir / "jak_v3_ue.glb", "/Game/Characters/Jak", force_clean_dir=False, expect_morphs=False)
        if (chars_dir / "eichar_upgraded_ue.glb").is_file():
            jak_up_root, _ = pfix.import_glb(chars_dir / "eichar_upgraded_ue.glb", "/Game/Characters/Jak", force_clean_dir=False)
        if (chars_dir / "daxter_v3_ue.glb").is_file():
            pfix.import_glb(chars_dir / "daxter_v3_ue.glb", "/Game/Characters/Daxter", force_clean_dir=False, expect_morphs=False)
        if (chars_dir / "daxter_v2_ue.glb").is_file():
            pfix.import_glb(chars_dir / "daxter_v2_ue.glb", "/Game/Characters/Daxter", force_clean_dir=False, expect_morphs=False)
        if (chars_dir / "sidekick_upgraded_ue.glb").is_file():
            dax_up_root, _ = pfix.import_glb(chars_dir / "sidekick_upgraded_ue.glb", "/Game/Characters/Daxter", force_clean_dir=False)
        if (chars_dir / "babak_v2_ue.glb").is_file():
            pfix.import_glb(chars_dir / "babak_v2_ue.glb", "/Game/Characters/Babak", force_clean_dir=force, expect_morphs=False)

        npc_roots = []
        npcs_dir = RAW_DIR / "NPCs"
        if npcs_dir.is_dir():
            for glb in sorted(npcs_dir.glob("*_morphs_ue.glb")):
                npc_name = glb.stem.replace("_morphs_ue", "")
                r, _ = pfix.import_glb(glb, f"/Game/NPCs/{npc_name}", force_clean_dir=force)
                npc_roots.append(r)

        char_mat = pfix.build_character_material()
        if dax_up_root:
            pfix.wire_upgraded_daxter_fur(dax_up_root, opaque_mat)
        for root_to_wire in [jak_og_root, dax_og_root, jak_up_root, *npc_roots]:
            if root_to_wire:
                pfix.reparent_non_eye_mis_opaque(root_to_wire, char_mat)
        for opening_merc in ("/Game/MercActors/sidekick-human", "/Game/MercActors/evilbro", "/Game/MercActors/evilsis"):
            pfix.reparent_non_eye_mis_opaque(opening_merc, char_mat)

        eye_mat = pfix.build_eye_material_with_uv_rect()
        pfix.reparent_all_programmer_eyes(eye_mat)

        for label, fn in (
            ("fix_warpgate_outer_edges", lambda: pfix.fix_warpgate_outer_edges(opaque_mat)),
            ("fix_dark_eco_pool_and_sprites", pfix.fix_dark_eco_pool_and_sprites),
        ):
            try:
                fn()
            except Exception as exc:
                log(f"WARN: {label} skipped/partial: {exc}")

        log("7-8/9 Characters, NPCs, fur, EyeAtlas & sprite shaders ready")
    except Exception as exc:
        log(f"WARN: Character/shader pass encountered an issue: {exc}")

    # 9. AI-upscaled Hero 10 + User Batch 1 PBR textures
    try:
        import wire_upscaled_hero_textures as hero_wire

        hero_wire.main()
        log("9a/9 UpscaledHero textures wired")
    except Exception as exc:
        log(f"WARN: wire_upscaled_hero_textures skipped/partial: {exc}")

    try:
        import wire_user_upscaled_batch as user_wire

        user_wire.main()
        log("9b/9 UserUpscaled textures wired")
    except Exception as exc:
        log(f"WARN: wire_user_upscaled_batch skipped/partial: {exc}")

    try:
        import wire_area1_surfaces as area1_wire

        area1_wire.main()
        log("9c/9 Area1Surfaces PBR textures wired")
    except Exception as exc:
        log(f"WARN: wire_area1_surfaces skipped/partial: {exc}")

    try:
        import wire_hybrid_character_pbr_ue as hybrid_wire

        hybrid_wire.main(standalone=False)
        log("9d/9 CharacterHybrid PBR textures wired")
    except Exception as exc:
        log(f"WARN: wire_hybrid_character_pbr_ue skipped/partial: {exc}")

    unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
    log("Remaster asset import complete.")


if __name__ == "__main__":
    main()
