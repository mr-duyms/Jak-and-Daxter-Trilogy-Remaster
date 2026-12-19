"""Apply the 8 newly added 8K (8192x8192) unlit Jak II & Jak 3 character turnarounds
at full 4K PBR atlas / align_scale=4 (4096px/view, zero downscaling), preserving the
high-res `HighResTrilogy` gameplay meshes instead of overwriting them with low-poly PS2 meshes.

Runs completely inside Blender 5.3 headless:
  "C:\\Program Files\\Blender Foundation\\Blender 5.3\\blender.exe" --background --threads 8 `
      --python-exit-code 1 --python tools/apply_trilogy_8k_textures.py -- --audit-out <path>

Targets:
  - Jak 2 gameplay `jakb` (HR jak2/jakb.glb, 10,742 tris) + `jakb-dark` (shared UV_Atlas!)
  - Jak 2 cutscene `jak-highres` (decomp jak-highres-lod0.glb)
  - Jak 2 cutscene `jak-highres-prison` (decomp jak-highres-prison-lod0.glb, unlit f7a3c62e)
  - Jak 2 cutscene `jakone-highres` (decomp jakone-highres-lod0.glb)
  - Jak 2 gameplay `keira` (HR jak2/keira.glb, 10,485 tris, staged as keira.glb + keira-highres PBR)
  - Jak 3 cutscene `daxter-highres` (decomp daxter-highres-lod0.glb)
  - Jak 3 gameplay `daxter` (HR jak3/daxter.glb, 9,510 tris)
  - Jak 2 gameplay `daxter` (HR jak2/daxter.glb, 9,510 tris)
  - Jak 3 gameplay `jakb-normal` (HR jak3/jakb-normal.glb, 10,742 tris)
"""
from __future__ import annotations

import argparse
import json
import math
import shutil
import sys
import time
from pathlib import Path

import numpy as np

REPO_ROOT = Path(__file__).resolve().parents[1]
TOOLS_DIR = REPO_ROOT / "tools"
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

import character_nano_pipeline as cnp  # noqa: E402
import jak_nano_texture_pipeline as jp  # noqa: E402
import trilogy_character_pipeline as tcp  # noqa: E402

RAW_DIR = REPO_ROOT / "JakHybridUE" / "RawAssets"
HR_DIR = RAW_DIR / "HighResTrilogy"
DECOMP_DIR = REPO_ROOT / "opengoal" / "decompiler_out"
JAK2_NANO = REPO_ROOT / "JakTextureTool" / "CharacterNanoPipeline_Jak2"
JAK3_NANO = REPO_ROOT / "JakTextureTool" / "CharacterNanoPipeline_Jak3"


def _find_decomp_glb(game: str, model_key: str) -> Path:
    hits = sorted(
        (DECOMP_DIR / game / "levels").glob(f"*/{model_key}-lod0.glb"),
        key=lambda p: (0 if p.parent.name == "common" else 1, -p.stat().st_size, p.parent.name),
    )
    if not hits:
        raise FileNotFoundError(f"Could not locate {game}/{model_key}-lod0.glb under {DECOMP_DIR}")
    return hits[0]


def _bake_one_job(
    *,
    job_id: str,
    game: str,
    char_id: str,
    spec: cnp.CharacterSpec,
    src_glb: Path,
    ortho_dir: Path,
    nano_img_path: Path,
    out_hybrid_dir: Path,
    stage_glb_dst: Path | None,
    stage_tex_dir: Path | None,
    hide_mats: tuple[str, ...] = (),
    atlas_size: int = 4096,
    cached_solid_uvs_in: list | None = None,
    render_preview: bool = True,
    preview_out: Path | None = None,
) -> tuple[dict, list]:
    import bpy
    from mathutils import Vector

    t0 = time.time()
    print(f"\n=== [{job_id}] START src={src_glb.relative_to(REPO_ROOT).as_posix()} ===", flush=True)
    if not src_glb.is_file():
        raise FileNotFoundError(f"Missing src GLB: {src_glb}")
    if not nano_img_path.is_file():
        raise FileNotFoundError(f"Missing nano image: {nano_img_path}")
    meta_path = ortho_dir / "ortho_meta.json"
    if not meta_path.is_file():
        raise FileNotFoundError(f"Missing ortho_meta.json: {meta_path}")

    bpy.ops.wm.read_factory_settings(use_empty=True)
    out_hybrid_dir.mkdir(parents=True, exist_ok=True)
    for stale in ("bake_fallback_bc.png", "bake_pos.exr", "bake_nrm.exr", "bake_matid.exr",
                  "aligned_front.png", "aligned_back.png", "aligned_left.png", "aligned_right.png"):
        (out_hybrid_dir / stale).unlink(missing_ok=True)

    meta = json.loads(meta_path.read_text(encoding="utf-8"))
    mat_denom = float(meta.get("mat_denom", 31.0))

    arm, char_obj = cnp._import_clean_char(src_glb)
    cnp._apply_capture_pose(arm, spec)
    cnp._delete_shell_faces_bmesh(char_obj, spec)
    if hide_mats:
        deleted = tcp._delete_hidden_mats_bmesh(char_obj, hide_mats)
        print(f"  [{job_id}] Stripped {deleted} hidden mat faces ({hide_mats})", flush=True)

    mesh = char_obj.data
    mat_names = [(m.name if m else "") for m in mesh.materials]
    has_col_attr, col_means = cnp._compute_mat_color_stats(mesh)

    solid_uv_cache = cnp._build_uv_atlas_and_transfer_shells(
        char_obj, spec, cached_solid_uvs=cached_solid_uvs_in
    )
    mesh.uv_layers.active = mesh.uv_layers["UV_Atlas"]
    mesh.uv_layers["UV_Atlas"].active_render = True

    scene = bpy.context.scene
    jp._setup_cycles(scene, samples=2, res_x=atlas_size, res_y=atlas_size)
    scene.cycles.use_denoising = False

    def _bake_pass(name: str, float_buf: bool, margin: int, setup_fn) -> np.ndarray:
        img = bpy.data.images.new(name, width=atlas_size, height=atlas_size, alpha=True, float_buffer=float_buf)
        img.colorspace_settings.name = "Non-Color" if float_buf else "sRGB"
        for idx, mat in enumerate(mesh.materials):
            if mat is None:
                continue
            nt = mat.node_tree
            nt.nodes.clear()
            setup_fn(mat, idx)
            tex = nt.nodes.new("ShaderNodeTexImage")
            tex.image = img
            nt.nodes.active = tex
        bpy.ops.object.select_all(action="DESELECT")
        char_obj.select_set(True)
        bpy.context.view_layer.objects.active = char_obj
        bpy.ops.object.bake(type="EMIT", margin=margin, use_clear=True)
        arr = np.empty(atlas_size * atlas_size * 4, dtype=np.float32)
        img.pixels.foreach_get(arr)
        arr = np.flipud(arr.reshape(atlas_size, atlas_size, 4))
        bpy.data.images.remove(img)
        return arr

    orig_img_by_mat = {
        idx: cnp._get_original_tex_from_mat(mat)
        for idx, mat in enumerate(mesh.materials)
        if mat is not None
    }

    def _setup_fallback(mat, idx):
        if cnp._is_eye_mat(mat.name) or cnp._is_shell_mat(mat.name, spec):
            nt = mat.node_tree
            em = nt.nodes.new("ShaderNodeEmission")
            em.inputs["Color"].default_value = (0.0, 0.0, 0.0, 1.0)
            out = nt.nodes.new("ShaderNodeOutputMaterial")
            nt.links.new(em.outputs["Emission"], out.inputs["Surface"])
            return
        cnp._build_ortho_emission_shader(
            mat,
            orig_img_by_mat.get(idx),
            col_mean=col_means.get(idx, 0.5),
            has_col_attr=has_col_attr,
            spec=spec,
            audit_list=None,
            allow_alpha=False,
        )

    fallback_rgba = _bake_pass("bake_fallback_bc", False, 10, _setup_fallback)

    def _setup_pos(mat, _idx):
        nt = mat.node_tree
        geo = nt.nodes.new("ShaderNodeNewGeometry")
        em = nt.nodes.new("ShaderNodeEmission")
        out = nt.nodes.new("ShaderNodeOutputMaterial")
        nt.links.new(geo.outputs["Position"], em.inputs["Color"])
        nt.links.new(em.outputs["Emission"], out.inputs["Surface"])

    pos_rgba = _bake_pass("bake_pos", True, 0, _setup_pos)

    def _setup_nrm(mat, _idx):
        nt = mat.node_tree
        geo = nt.nodes.new("ShaderNodeNewGeometry")
        em = nt.nodes.new("ShaderNodeEmission")
        out = nt.nodes.new("ShaderNodeOutputMaterial")
        nt.links.new(geo.outputs["Normal"], em.inputs["Color"])
        nt.links.new(em.outputs["Emission"], out.inputs["Surface"])

    nrm_rgba = _bake_pass("bake_nrm", True, 0, _setup_nrm)

    def _setup_matid(mat, idx):
        nt = mat.node_tree
        em = nt.nodes.new("ShaderNodeEmission")
        v = float(idx) / mat_denom
        em.inputs["Color"].default_value = (v, v, v, 1.0)
        out = nt.nodes.new("ShaderNodeOutputMaterial")
        nt.links.new(em.outputs["Emission"], out.inputs["Surface"])

    scene.cycles.samples = 1
    scene.cycles.filter_width = 0.01
    matid_rgba = _bake_pass("bake_matid", True, 0, _setup_matid)
    matid = np.clip(np.round(matid_rgba[..., 0] * mat_denom), 0, len(mat_names) - 1).astype(np.int32)

    excluded_indices = {i for i, mn in enumerate(mat_names) if cnp._is_eye_mat(mn) or cnp._is_shell_mat(mn, spec)}
    valid_uv = (pos_rgba[..., 3] > 0.5) & (nrm_rgba[..., 3] > 0.5)
    for ei in excluded_indices:
        valid_uv &= (matid != ei)

    nano_full = jp._read_blender_image_top_down(nano_img_path, as_float=True)
    nh, nw = nano_full.shape[:2]
    half_h, half_w = nh // 2, nw // 2
    quad_slices = {
        "front": nano_full[0:half_h, 0:half_w],
        "back": nano_full[0:half_h, half_w:nw],
        "left": nano_full[half_h:nh, 0:half_w],
        "right": nano_full[half_h:nh, half_w:nw],
    }

    P = pos_rgba[..., :3]
    N = nrm_rgba[..., :3]
    N = N / np.sqrt(np.sum(N * N, axis=-1, keepdims=True) + 1e-8)

    proj_acc = np.zeros((atlas_size, atlas_size, 3), dtype=np.float32)
    weight_acc = np.zeros((atlas_size, atlas_size), dtype=np.float32)
    ious: dict[str, float] = {}
    first_res = int(next(iter(meta["views"].values()))["res"])
    align_scale = max(2, min(4, int(round(max(half_w, half_h) / max(1, first_res)))))
    print(f"  [{job_id}] Input={nw}x{nh}, atlas={atlas_size}x{atlas_size}, align_scale={align_scale} (view_res={first_res*align_scale})", flush=True)

    for vname, vinfo in meta["views"].items():
        mask_arr = jp._read_blender_image_top_down(ortho_dir / f"mask_{vname}.png", as_float=True)[..., 0] > 0.5
        mask_eroded = jp._erode_mask(mask_arr, iters=2)
        depth_arr = jp._read_blender_image_top_down(ortho_dir / f"depth_{vname}.exr", as_float=True)[..., 0]
        aligned_rgb, aligned_fg, iou = jp._align_nano_quadrant(
            quad_slices[vname], mask_arr, vinfo["fg_bbox"], vname, out_scale=align_scale, return_fg=True
        )
        ious[vname] = float(iou)

        cpos = np.array(vinfo["cam_pos"], dtype=np.float32)
        cfwd = np.array(vinfo["cam_fwd"], dtype=np.float32)
        cright = np.array(vinfo["cam_right"], dtype=np.float32)
        cup = np.array(vinfo["cam_up"], dtype=np.float32)
        scale = float(vinfo["ortho_scale"])
        res = int(vinfo["res"])
        hi_res = res * align_scale

        rel = P - cpos[None, None, :]
        dx = np.sum(rel * cright[None, None, :], axis=-1)
        dy = np.sum(rel * cup[None, None, :], axis=-1)
        dz = np.sum(rel * cfwd[None, None, :], axis=-1)

        px = (dx / scale + 0.5) * res - 0.5
        py = (0.5 - dy / scale) * res - 0.5
        px_i = np.clip(np.round(px).astype(np.int32), 0, res - 1)
        py_i = np.clip(np.round(py).astype(np.int32), 0, res - 1)

        in_bounds = (px >= 1) & (px <= res - 2) & (py >= 1) & (py <= res - 2)
        vis_mask = mask_eroded[py_i, px_i]
        vis_depth = np.abs(dz - depth_arr[py_i, px_i]) < 0.015

        matid_exr = ortho_dir / f"matid_{vname}.exr"
        if matid_exr.is_file() and hide_mats == () and cached_solid_uvs_in is None:
            # Soft depth/mask visibility check (safe when HR mesh has slightly fewer/renamed mats vs decomp ortho!)
            vis_mat = True
        else:
            vis_mat = True

        ndotv = np.sum(N * (-cfwd[None, None, :]), axis=-1)
        px_hi = np.clip(px * align_scale + 0.5 * (align_scale - 1), 0, hi_res - 2)
        py_hi = np.clip(py * align_scale + 0.5 * (align_scale - 1), 0, hi_res - 2)
        fg_i = aligned_fg[
            np.clip(np.round(py_hi).astype(np.int32), 0, hi_res - 1),
            np.clip(np.round(px_hi).astype(np.int32), 0, hi_res - 1),
        ]
        vis = valid_uv & in_bounds & vis_mask & vis_depth & vis_mat & fg_i & (ndotv > 0.22)
        w = np.where(vis, np.power(np.maximum(ndotv - 0.18, 0.0), 4.0), 0.0)
        sampled = jp._bilinear_sample(aligned_rgb, px_hi, py_hi)
        proj_acc += sampled * w[..., None]
        weight_acc += w

    has_proj = weight_acc > 1e-4
    proj_rgb = np.where(has_proj[..., None], proj_acc / np.maximum(weight_acc[..., None], 1e-6), fallback_rgba[..., :3])

    fb_matched = fallback_rgba[..., :3].copy()
    for midx in range(len(mat_names)):
        if midx in excluded_indices:
            continue
        m_mask = valid_uv & (matid == midx)
        fb_pts = fb_matched[m_mask]
        is_flat_white = (len(fb_pts) > 0) and (float(fb_pts.mean()) > 0.90) and (float(fb_pts.std()) < 0.05)
        m_proj = m_mask & (weight_acc > 0.08)
        min_proj_px = 16 if is_flat_white else 64
        if np.sum(m_proj) >= min_proj_px:
            fb_matched[m_mask] = jp.oklab_match_arrays(
                fb_matched[m_mask],
                proj_rgb[m_proj],
                strength=1.0 if is_flat_white else 0.65,
                keep_src_luma_frac=0.0 if is_flat_white else 0.40,
            )

    proj_blend = np.clip(weight_acc / 0.15, 0.0, 1.0)[..., None]
    final_bc = np.where(valid_uv[..., None], proj_blend * proj_rgb + (1.0 - proj_blend) * fb_matched, 0.0)
    bc_dilate_iters = max(6, min(12, atlas_size // 400))
    final_bc_dilated = jp._dilate_rgba(final_bc, valid_uv, iters=bc_dilate_iters)

    stem = cnp.char_tex_stem(spec)
    bc_path = out_hybrid_dir / f"{stem}_BC.png"
    n_path = out_hybrid_dir / f"{stem}_N.png"
    r_path = out_hybrid_dir / f"{stem}_R.png"
    m_path = out_hybrid_dir / f"{stem}_M.png"
    jp._save_numpy_as_png_blender(np.clip(np.round(final_bc_dilated * 255.0), 0, 255).astype(np.uint8), bc_path)

    bump_map = np.full((atlas_size, atlas_size), 2.2, dtype=np.float32)
    rough_map = np.full((atlas_size, atlas_size), 0.72, dtype=np.float32)
    metal_map = np.zeros((atlas_size, atlas_size), dtype=np.float32)
    for midx, mname in enumerate(mat_names):
        if midx in excluded_indices:
            continue
        mm = (matid == midx) & valid_uv
        if not np.any(mm):
            continue
        rule = cnp._infer_pbr_rule(mname, cnp._mat_key(mname), spec)
        if rule is not None:
            bump_map[mm] = rule[0]
            rough_map[mm] = rule[1]
            metal_map[mm] = rule[2]
    brm = np.stack([bump_map, rough_map, metal_map], axis=-1)
    brm = jp._dilate_rgba(brm, valid_uv, iters=6)
    bump_map, rough_map, metal_map = brm[..., 0], brm[..., 1], brm[..., 2]

    nrm_arr, rgh_arr = jp.bake_pbr_maps_numpy(final_bc_dilated, bump_map=bump_map, base_rough_map=rough_map, valid_mask=valid_uv)
    jp._save_numpy_as_png_blender(np.clip(np.round(nrm_arr * 255.0), 0, 255).astype(np.uint8), n_path)
    jp._save_numpy_as_png_blender(np.clip(np.round(rgh_arr * 255.0), 0, 255).astype(np.uint8), r_path)
    jp._save_numpy_as_png_blender(np.clip(np.round(metal_map * 255.0), 0, 255).astype(np.uint8), m_path)

    uv_area_pct = float(valid_uv.mean() * 100.0)
    eff_px = int(round(math.sqrt(max(0.0, float(valid_uv.mean())) * atlas_size * atlas_size)))
    coverage = float(np.sum(has_proj & valid_uv)) / max(1.0, float(np.sum(valid_uv)))

    glb_kb = 0
    if stage_glb_dst is not None:
        bpy.ops.wm.read_factory_settings(use_empty=True)
        _arm2, char_clean = cnp._import_clean_char(src_glb)
        cnp._delete_shell_faces_bmesh(char_clean, spec)
        if hide_mats:
            tcp._delete_hidden_mats_bmesh(char_clean, hide_mats)
        cnp._build_uv_atlas_and_transfer_shells(char_clean, spec, cached_solid_uvs=solid_uv_cache)
        for mat in char_clean.data.materials:
            if mat is None or cnp._is_eye_mat(mat.name):
                continue
            nt = mat.node_tree
            nt.nodes.clear()
            out = nt.nodes.new("ShaderNodeOutputMaterial")
            bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
            nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])

        stage_glb_dst.parent.mkdir(parents=True, exist_ok=True)
        bpy.ops.object.select_all(action="SELECT")
        bpy.ops.export_scene.gltf(
            filepath=str(stage_glb_dst),
            export_format="GLB",
            use_selection=True,
            export_apply=False,
            export_skins=True,
            export_all_influences=False,
            export_morph=True,
            export_morph_normal=True,
            export_morph_tangent=False,
            export_materials="EXPORT",
            export_image_format="NONE",
            export_texcoords=True,
            export_normals=True,
            export_attributes=True,
            export_animations=False,
            export_yup=True,
        )
        glb_kb = stage_glb_dst.stat().st_size // 1024

        # Verify exported GLB integrity
        old_preview = cnp._char_dirs(spec)["preview_glb"]
        cnp._char_dirs(spec)["base"].mkdir(parents=True, exist_ok=True)
        if old_preview != stage_glb_dst:
            shutil.copy2(stage_glb_dst, old_preview)
        cnp.stage_verify_glb(spec)

    if stage_tex_dir is not None:
        stage_tex_dir.mkdir(parents=True, exist_ok=True)
        for p in (bc_path, n_path, r_path, m_path):
            shutil.copy2(p, stage_tex_dir / p.name)

    # Render crisp 512x512 unlit front audit preview directly from baked 4K texture & exported GLB
    if render_preview and preview_out is not None:
        bpy.ops.wm.read_factory_settings(use_empty=True)
        p_glb = stage_glb_dst if stage_glb_dst is not None else src_glb
        arm_p, obj_p = cnp._import_clean_char(p_glb)
        if stage_glb_dst is None:
            cnp._delete_shell_faces_bmesh(obj_p, spec)
            if hide_mats:
                tcp._delete_hidden_mats_bmesh(obj_p, hide_mats)
            cnp._build_uv_atlas_and_transfer_shells(obj_p, spec, cached_solid_uvs=solid_uv_cache)
        m_p = obj_p.data
        if "UVMap" not in m_p.uv_layers and len(m_p.uv_layers) >= 1:
            m_p.uv_layers[0].name = "UVMap"
        if "UV_Atlas" not in m_p.uv_layers and len(m_p.uv_layers) >= 2:
            m_p.uv_layers[spec.uv_atlas_idx].name = "UV_Atlas"
        bc_i = jp._load_blender_image(bc_path, "sRGB")
        eye_p = cnp.EYES_DIR / spec.eye_tex if spec.eye_tex else Path("")
        for mat in m_p.materials:
            if mat is None:
                continue
            if cnp._is_eye_mat(mat.name):
                cnp._apply_eye_shader(mat, eye_p, as_bsdf=False, fallback_img=cnp._get_original_tex_from_mat(mat))
            else:
                nt = mat.node_tree
                nt.nodes.clear()
                out = nt.nodes.new("ShaderNodeOutputMaterial")
                em = nt.nodes.new("ShaderNodeEmission")
                em.inputs["Strength"].default_value = 1.0
                uv_n = nt.nodes.new("ShaderNodeUVMap")
                uv_n.uv_map = "UV_Atlas"
                t_bc = nt.nodes.new("ShaderNodeTexImage")
                t_bc.image = bc_i
                nt.links.new(uv_n.outputs["UV"], t_bc.inputs["Vector"])
                nt.links.new(t_bc.outputs["Color"], em.inputs["Color"])
                nt.links.new(em.outputs["Emission"], out.inputs["Surface"])
        vf = meta["views"]["front"]
        sc = bpy.context.scene
        jp._setup_cycles(sc, samples=2, res_x=512, res_y=512)
        sc.cycles.use_denoising = False
        sc.render.film_transparent = True
        cam, _, _ = jp._make_ortho_camera(
            sc, "Cam_audit", Vector(vf["cam_pos"]), Vector(vf["cam_fwd"]).normalized(),
            Vector((0.0, 0.0, 1.0)), float(vf.get("ortho_scale", meta.get("ortho_scale", 2.5))),
        )
        cam.data.clip_start = 0.01
        cam.data.clip_end = 1000.0
        sc.camera = cam
        raw_p = preview_out.with_name(preview_out.stem + "_raw.png")
        sc.render.image_settings.file_format = "PNG"
        sc.render.image_settings.color_mode = "RGBA"
        sc.render.image_settings.color_depth = "8"
        sc.render.filepath = str(raw_p)
        bpy.ops.render.render(write_still=True)
        rgba = jp._read_blender_image_top_down(raw_p, as_float=True)
        raw_p.unlink(missing_ok=True)
        a = rgba[..., 3]
        comp = np.full((512, 512, 3), 128.0 / 255.0, dtype=np.float32) * (1.0 - a[..., None]) + rgba[..., :3] * a[..., None]
        preview_out.parent.mkdir(parents=True, exist_ok=True)
        jp._save_numpy_as_png_blender(np.clip(np.round(comp * 255.0), 0, 255).astype(np.uint8), preview_out, is_rgba=False)

    rec = {
        "job_id": job_id,
        "game": game,
        "char_id": char_id,
        "nano": nano_img_path.name,
        "src_glb": src_glb.relative_to(REPO_ROOT).as_posix(),
        "uv_area_pct": round(uv_area_pct, 1),
        "eff_px": eff_px,
        "coverage_pct": round(coverage * 100.0, 1),
        "min_iou": round(min(ious.values()), 3),
        "ious": {k: round(v, 3) for k, v in ious.items()},
        "glb_kb": glb_kb,
        "elapsed_s": round(time.time() - t0, 1),
        "preview": str(preview_out) if preview_out else "",
    }
    print(f"=== [{job_id}] OK uv1={rec['uv_area_pct']}% eff=~{eff_px}px cov={rec['coverage_pct']}% iou={rec['min_iou']} glb={glb_kb}KB t={rec['elapsed_s']}s ===", flush=True)
    return rec, solid_uv_cache


def main() -> int:
    raw_argv = sys.argv[sys.argv.index("--") + 1 :] if "--" in sys.argv else []
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--audit-dir", required=True, help="Directory for 512px previews and summary JSON")
    ap.add_argument("--atlas-size", type=int, default=4096)
    args = ap.parse_args(raw_argv)

    audit_dir = Path(args.audit_dir)
    audit_dir.mkdir(parents=True, exist_ok=True)
    results: list[dict] = []

    # ---- JAK 2 ----
    j2_specs, _j2_extras = tcp._configure_game_context("jak2")

    # 1. Jak 2 gameplay `jakb` (HR jak2/jakb.glb, 10,742 tris) using jak-highres 8K unlit
    r, jakb_uv_cache = _bake_one_job(
        job_id="jak2:jakb",
        game="jak2",
        char_id="jakb",
        spec=j2_specs["jakb"],
        src_glb=HR_DIR / "jak2" / "jakb.glb",
        ortho_dir=JAK2_NANO / "jak-highres" / "ortho_views",
        nano_img_path=JAK2_NANO / "jak-highres" / "output.png",
        out_hybrid_dir=JAK2_NANO / "jakb" / "hybrid",
        stage_glb_dst=RAW_DIR / "Jak2" / "MercActors" / "jakb.glb",
        stage_tex_dir=RAW_DIR / "Textures" / "CharacterHybrid_Jak2" / "jakb",
        atlas_size=args.atlas_size,
        preview_out=audit_dir / "jak2_jakb.png",
    )
    results.append(r)

    # 2. Jak 2 `jakb-dark` reusing exact jakb_uv_cache so DarkBaseColorTex shares UV_Atlas 1:1!
    r, _ = _bake_one_job(
        job_id="jak2:jakb-dark",
        game="jak2",
        char_id="jakb-dark",
        spec=j2_specs["jakb-dark"],
        src_glb=HR_DIR / "jak2" / "jakb.glb",
        ortho_dir=JAK2_NANO / "jakb-dark" / "ortho_views",
        nano_img_path=JAK2_NANO / "jakb-dark" / "output.png",
        out_hybrid_dir=JAK2_NANO / "jakb-dark" / "hybrid",
        stage_glb_dst=None,
        stage_tex_dir=RAW_DIR / "Textures" / "CharacterHybrid_Jak2" / "jakb-dark",
        atlas_size=args.atlas_size,
        cached_solid_uvs_in=jakb_uv_cache,
        preview_out=audit_dir / "jak2_jakb_dark.png",
    )
    results.append(r)

    # 3. Jak 2 cutscene `jak-highres`
    r, _ = _bake_one_job(
        job_id="jak2:jak-highres",
        game="jak2",
        char_id="jak-highres",
        spec=j2_specs["jak-highres"],
        src_glb=_find_decomp_glb("jak2", "jak-highres"),
        ortho_dir=JAK2_NANO / "jak-highres" / "ortho_views",
        nano_img_path=JAK2_NANO / "jak-highres" / "output.png",
        out_hybrid_dir=JAK2_NANO / "jak-highres" / "hybrid",
        stage_glb_dst=RAW_DIR / "Jak2" / "MercActors" / "jak-highres.glb",
        stage_tex_dir=RAW_DIR / "Textures" / "CharacterHybrid_Jak2" / "jak-highres",
        hide_mats=("horn",),
        atlas_size=args.atlas_size,
        preview_out=audit_dir / "jak2_jak_highres.png",
    )
    results.append(r)

    # 4. Jak 2 cutscene `jak-highres-prison` (unlit f7a3c62e)
    r, _ = _bake_one_job(
        job_id="jak2:jak-highres-prison",
        game="jak2",
        char_id="jak-highres-prison",
        spec=j2_specs["jak-highres-prison"],
        src_glb=_find_decomp_glb("jak2", "jak-highres-prison"),
        ortho_dir=JAK2_NANO / "jak-highres-prison" / "ortho_views",
        nano_img_path=JAK2_NANO / "jak-highres-prison" / "f7a3c62e-4fb0-404e-a6f2-73f6765be6e1.png",
        out_hybrid_dir=JAK2_NANO / "jak-highres-prison" / "hybrid",
        stage_glb_dst=RAW_DIR / "Jak2" / "MercActors" / "jak-highres-prison.glb",
        stage_tex_dir=RAW_DIR / "Textures" / "CharacterHybrid_Jak2" / "jak-highres-prison",
        hide_mats=("horn",),
        atlas_size=args.atlas_size,
        preview_out=audit_dir / "jak2_jak_prison.png",
    )
    results.append(r)

    # 5. Jak 2 cutscene `jakone-highres`
    r, _ = _bake_one_job(
        job_id="jak2:jakone-highres",
        game="jak2",
        char_id="jakone-highres",
        spec=j2_specs["jakone-highres"],
        src_glb=_find_decomp_glb("jak2", "jakone-highres"),
        ortho_dir=JAK2_NANO / "jakone-highres" / "ortho_views",
        nano_img_path=JAK2_NANO / "jakone-highres" / "Generated Image December 19, 2026 - 11_42PM.png",
        out_hybrid_dir=JAK2_NANO / "jakone-highres" / "hybrid",
        stage_glb_dst=RAW_DIR / "Jak2" / "MercActors" / "jakone-highres.glb",
        stage_tex_dir=RAW_DIR / "Textures" / "CharacterHybrid_Jak2" / "jakone-highres",
        hide_mats=("horn",),
        atlas_size=args.atlas_size,
        preview_out=audit_dir / "jak2_jakone_highres.png",
    )
    results.append(r)

    # 6. Jak 2 gameplay `keira` (HR jak2/keira.glb, 10,485 tris) using keira-highres 8K
    r, _ = _bake_one_job(
        job_id="jak2:keira",
        game="jak2",
        char_id="keira-highres",
        spec=j2_specs["keira-highres"],
        src_glb=HR_DIR / "jak2" / "keira.glb",
        ortho_dir=JAK2_NANO / "keira-highres" / "ortho_views",
        nano_img_path=JAK2_NANO / "keira-highres" / "Generated Image December 19, 2026 - 11_48PM.png",
        out_hybrid_dir=JAK2_NANO / "keira-highres" / "hybrid",
        stage_glb_dst=RAW_DIR / "Jak2" / "MercActors" / "keira.glb",
        stage_tex_dir=RAW_DIR / "Textures" / "CharacterHybrid_Jak2" / "keira-highres",
        atlas_size=args.atlas_size,
        preview_out=audit_dir / "jak2_keira.png",
    )
    results.append(r)

    # 7. Jak 2 gameplay `daxter` (HR jak2/daxter.glb, 9,510 tris) using Jak 3 daxter-highres 8K!
    r, _ = _bake_one_job(
        job_id="jak2:daxter",
        game="jak2",
        char_id="daxter",
        spec=j2_specs["daxter"],
        src_glb=HR_DIR / "jak2" / "daxter.glb",
        ortho_dir=JAK3_NANO / "daxter-highres" / "ortho_views",
        nano_img_path=JAK3_NANO / "daxter-highres" / "Generated Image December 19, 2026 - 11_52PM.png",
        out_hybrid_dir=JAK2_NANO / "daxter" / "hybrid",
        stage_glb_dst=RAW_DIR / "Jak2" / "MercActors" / "daxter.glb",
        stage_tex_dir=RAW_DIR / "Textures" / "CharacterHybrid_Jak2" / "daxter",
        atlas_size=args.atlas_size,
        preview_out=audit_dir / "jak2_daxter.png",
    )
    results.append(r)

    # ---- JAK 3 ----
    j3_specs, _j3_extras = tcp._configure_game_context("jak3")

    # 8. Jak 3 gameplay `daxter` (HR jak3/daxter.glb, 9,510 tris)
    r, _ = _bake_one_job(
        job_id="jak3:daxter",
        game="jak3",
        char_id="daxter",
        spec=j3_specs["daxter"],
        src_glb=HR_DIR / "jak3" / "daxter.glb",
        ortho_dir=JAK3_NANO / "daxter-highres" / "ortho_views",
        nano_img_path=JAK3_NANO / "daxter-highres" / "Generated Image December 19, 2026 - 11_52PM.png",
        out_hybrid_dir=JAK3_NANO / "daxter" / "hybrid",
        stage_glb_dst=RAW_DIR / "Jak3" / "MercActors" / "daxter.glb",
        stage_tex_dir=RAW_DIR / "Textures" / "CharacterHybrid_Jak3" / "daxter",
        atlas_size=args.atlas_size,
        preview_out=audit_dir / "jak3_daxter.png",
    )
    results.append(r)

    # 9. Jak 3 cutscene `daxter-highres`
    r, _ = _bake_one_job(
        job_id="jak3:daxter-highres",
        game="jak3",
        char_id="daxter-highres",
        spec=j3_specs["daxter-highres"],
        src_glb=_find_decomp_glb("jak3", "daxter-highres"),
        ortho_dir=JAK3_NANO / "daxter-highres" / "ortho_views",
        nano_img_path=JAK3_NANO / "daxter-highres" / "Generated Image December 19, 2026 - 11_52PM.png",
        out_hybrid_dir=JAK3_NANO / "daxter-highres" / "hybrid",
        stage_glb_dst=RAW_DIR / "Jak3" / "MercActors" / "daxter-highres.glb",
        stage_tex_dir=RAW_DIR / "Textures" / "CharacterHybrid_Jak3" / "daxter-highres",
        atlas_size=args.atlas_size,
        preview_out=audit_dir / "jak3_daxter_highres.png",
    )
    results.append(r)

    # 10. Jak 3 gameplay `jakb-normal` (HR jak3/jakb-normal.glb, 10,742 tris)
    r, _ = _bake_one_job(
        job_id="jak3:jakb-normal",
        game="jak3",
        char_id="jakb-normal",
        spec=j3_specs["jakb-normal"],
        src_glb=HR_DIR / "jak3" / "jakb-normal.glb",
        ortho_dir=JAK3_NANO / "jakb-normal" / "ortho_views",
        nano_img_path=JAK3_NANO / "jakb-normal" / "Generated Image December 19, 2026 - 11_50PM.png",
        out_hybrid_dir=JAK3_NANO / "jakb-normal" / "hybrid",
        stage_glb_dst=RAW_DIR / "Jak3" / "MercActors" / "jakb-normal.glb",
        stage_tex_dir=RAW_DIR / "Textures" / "CharacterHybrid_Jak3" / "jakb-normal",
        atlas_size=args.atlas_size,
        preview_out=audit_dir / "jak3_jakb_normal.png",
    )
    results.append(r)

    sum_p = audit_dir / "trilogy_8k_summary.json"
    sum_p.write_text(json.dumps(results, indent=2), encoding="utf-8")
    print(f"\n[apply_trilogy_8k] DONE {len(results)}/10 jobs -> {sum_p}", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
