"""Render all 71 Jak 1 characters from their ACTUAL upgraded 3D GLBs & baked textures
and composite contact sheets matching `_ALL_JAK1_CONTACT_SHEET.png` (9 cols x 8 rows).

Outputs:
  - TextureUpgradePack/Jak1/Characters_And_Mobs/<char_id>/ortho_views/view_front_upgraded.png (512x512)
  - TextureUpgradePack/Jak1/Characters_And_Mobs/_ALL_JAK1_UPGRADED_CONTACT_SHEET.png (4608x4352)
  - TextureUpgradePack/Jak1/Characters_And_Mobs/_ALL_JAK1_UPGRADED_CONTACT_SHEET_2K.png (2160x2144)
  - TextureUpgradePack/Jak1/Characters_And_Mobs/_UPGRADED_SHEET_METRICS.json

Usage:
  "C:\\Program Files\\Blender Foundation\\Blender 5.3\\blender.exe" --background --python-exit-code 1 --python tools/render_upgraded_contact_sheet.py
  python tools/render_upgraded_contact_sheet.py --composite-only
"""
from __future__ import annotations

import argparse
import json
import math
import sys
import time
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]
TOOLS_DIR = REPO_ROOT / "tools"
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

import numpy as np  # noqa: E402
import character_nano_pipeline as cnp  # noqa: E402

try:
    import jak_nano_texture_pipeline as jp  # noqa: E402
except ImportError:
    jp = None  # type: ignore[assignment]

OUT_ROOT = cnp.OUT_ROOT
RAW_DIR = cnp.RAW_DIR
SHEET_HI = OUT_ROOT / "_ALL_JAK1_UPGRADED_CONTACT_SHEET.png"
SHEET_2K = OUT_ROOT / "_ALL_JAK1_UPGRADED_CONTACT_SHEET_2K.png"
METRICS_JSON = OUT_ROOT / "_UPGRADED_SHEET_METRICS.json"

JAK_V15_GLB = RAW_DIR / "Characters" / "eichar_upgraded_ue.glb"
JAK_V15_BC = RAW_DIR / "Textures" / "CharacterHybrid" / "jak" / "T_Jak_Hybrid_BC.png"

COLS = 9
TILE_RES = 512


def _resolve_upgraded_paths(cid: str, spec: cnp.CharacterSpec) -> tuple[Path | None, Path | None]:
    if cid == "jak" and JAK_V15_GLB.is_file() and JAK_V15_BC.is_file():
        return JAK_V15_GLB, JAK_V15_BC
    dirs = cnp._char_dirs(spec)
    stem = cnp.char_tex_stem(spec)
    prev_glb = dirs["preview_glb"]
    bc_path = dirs["hybrid"] / f"{stem}_BC.png"
    if prev_glb.is_file() and bc_path.is_file():
        return prev_glb, bc_path
    return None, None


def _compute_uv_atlas_area(mesh, spec: cnp.CharacterSpec) -> float:
    """Compute summed 2D triangle area on UV_Atlas for solid non-eye, non-shell faces."""
    if "UV_Atlas" not in mesh.uv_layers:
        return 0.0
    uv_data = mesh.uv_layers["UV_Atlas"].data
    mat_names = [(m.name if m else "") for m in mesh.materials]
    area = 0.0
    for poly in mesh.polygons:
        mname = mat_names[poly.material_index] if 0 <= poly.material_index < len(mat_names) else ""
        if cnp._is_eye_mat(mname) or cnp._is_shell_mat(mname, spec):
            continue
        li = poly.loop_indices
        if len(li) < 3:
            continue
        u0, v0 = uv_data[li[0]].uv
        for k in range(1, len(li) - 1):
            u1, v1 = uv_data[li[k]].uv
            u2, v2 = uv_data[li[k + 1]].uv
            area += 0.5 * abs((u1 - u0) * (v2 - v0) - (u2 - u0) * (v1 - v0))
    return float(area)


def _extract_bsdf_base_color(mat) -> tuple[float, float, float, float]:
    if not mat.use_nodes or mat.node_tree is None:
        return tuple(mat.diffuse_color) if hasattr(mat, "diffuse_color") else (0.5, 0.5, 0.5, 1.0)
    for node in mat.node_tree.nodes:
        if node.type == "BSDF_PRINCIPLED":
            c = node.inputs["Base Color"].default_value
            return (float(c[0]), float(c[1]), float(c[2]), float(c[3]))
    return (0.5, 0.5, 0.5, 1.0)


def _build_hardware_emission_shader(mat, base_rgba: tuple[float, float, float, float], cam_fwd) -> None:
    """Flat-ish unlit emission with subtle view-normal shading so 3D metal/lens hardware reads cleanly."""
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    em = nt.nodes.new("ShaderNodeEmission")
    em.inputs["Strength"].default_value = 1.0

    geo = nt.nodes.new("ShaderNodeNewGeometry")
    dot = nt.nodes.new("ShaderNodeVectorMath")
    dot.operation = "DOT_PRODUCT"
    dot.inputs[1].default_value = (float(-cam_fwd.x), float(-cam_fwd.y), float(-cam_fwd.z))
    nt.links.new(geo.outputs["Normal"], dot.inputs[0])

    clmp = nt.nodes.new("ShaderNodeClamp")
    clmp.inputs["Min"].default_value = 0.2
    clmp.inputs["Max"].default_value = 1.0
    nt.links.new(dot.outputs["Value"], clmp.inputs["Value"])

    # factor = 0.65 + 0.35 * max(0.2, dot(N, -cam_fwd))
    mul_f = nt.nodes.new("ShaderNodeMath")
    mul_f.operation = "MULTIPLY"
    mul_f.inputs[1].default_value = 0.35
    nt.links.new(clmp.outputs["Result"], mul_f.inputs[0])

    add_f = nt.nodes.new("ShaderNodeMath")
    add_f.operation = "ADD"
    add_f.inputs[1].default_value = 0.65
    nt.links.new(mul_f.outputs["Value"], add_f.inputs[0])

    col_n = nt.nodes.new("ShaderNodeRGB")
    col_n.outputs["Color"].default_value = base_rgba

    mix = nt.nodes.new("ShaderNodeMix")
    mix.data_type = "RGBA"
    mix.blend_type = "MULTIPLY"
    mix.inputs["Factor"].default_value = 1.0
    nt.links.new(col_n.outputs["Color"], mix.inputs[6])

    comb = nt.nodes.new("ShaderNodeCombineColor")
    for ch in ("Red", "Green", "Blue"):
        nt.links.new(add_f.outputs["Value"], comb.inputs[ch])
    nt.links.new(comb.outputs["Color"], mix.inputs[7])
    nt.links.new(mix.outputs[2], em.inputs["Color"])
    nt.links.new(em.outputs["Emission"], out.inputs["Surface"])


def _build_uv0_hair_emission_shader(mat, orig_img, has_col_attr: bool) -> None:
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    em = nt.nodes.new("ShaderNodeEmission")
    em.inputs["Strength"].default_value = 1.0

    tex_node = None
    if orig_img is not None:
        tex_node = nt.nodes.new("ShaderNodeTexImage")
        tex_node.image = orig_img
        uv0_n = nt.nodes.new("ShaderNodeUVMap")
        uv0_n.uv_map = "UVMap"
        nt.links.new(uv0_n.outputs["UV"], tex_node.inputs["Vector"])

    if has_col_attr and tex_node is not None:
        attr = nt.nodes.new("ShaderNodeAttribute")
        attr.attribute_name = "Color"
        mix = nt.nodes.new("ShaderNodeMix")
        mix.data_type = "RGBA"
        mix.blend_type = "MULTIPLY"
        mix.inputs["Factor"].default_value = 1.0
        nt.links.new(tex_node.outputs["Color"], mix.inputs[6])
        nt.links.new(attr.outputs["Color"], mix.inputs[7])
        nt.links.new(mix.outputs[2], em.inputs["Color"])
    elif tex_node is not None:
        nt.links.new(tex_node.outputs["Color"], em.inputs["Color"])
    else:
        em.inputs["Color"].default_value = (0.72, 0.72, 0.30, 1.0)

    nt.links.new(em.outputs["Emission"], out.inputs["Surface"])


def _purge_unused_images() -> None:
    import bpy

    for img in list(bpy.data.images):
        if img.users == 0:
            bpy.data.images.remove(img)


def render_all_upgraded() -> list[dict]:
    import bpy
    from mathutils import Vector

    t0 = time.time()
    metrics: list[dict] = []
    registry_items = list(cnp.CHARACTER_REGISTRY.items())
    total = len(registry_items)
    rendered_cnt = 0
    skipped_cnt = 0
    failed_cnt = 0

    for idx, (cid, spec) in enumerate(registry_items, 1):
        dirs = cnp._char_dirs(spec)
        out_png = dirs["ortho"] / "view_front_upgraded.png"
        fallback_png = dirs["ortho"] / "view_front.png"
        meta_path = dirs["ortho"] / "ortho_meta.json"

        glb_path, bc_path = _resolve_upgraded_paths(cid, spec)
        if glb_path is None or bc_path is None:
            skipped_cnt += 1
            metrics.append({
                "index": idx,
                "char_id": cid,
                "display_name": spec.display_name,
                "category": spec.category,
                "upgraded": False,
                "glb": "",
                "bc_path": "",
                "bc_res": [0, 0],
                "uv_area_pct": 0.0,
                "eff_px": 0,
                "img_path": str(fallback_png) if fallback_png.is_file() else "",
                "error": "",
            })
            print(f"[{idx:2d}/{total}] SKIP (NOT UPGRADED): {cid}", flush=True)
            continue

        try:
            arm, char_obj = cnp._import_clean_char(glb_path)
            cnp._apply_capture_pose(arm, spec)
            cnp._delete_shell_faces_bmesh(char_obj, spec)
            mesh = char_obj.data

            # Normalize UV layer names cleanly
            uvs = mesh.uv_layers
            if "UVMap" not in uvs and len(uvs) >= 1:
                uvs[0].name = "UVMap"
            if "UV_Atlas" not in uvs:
                if len(uvs) > spec.uv_atlas_idx:
                    uvs[spec.uv_atlas_idx].name = "UV_Atlas"
                elif len(uvs) >= 2:
                    uvs[-1].name = "UV_Atlas"

            uv_area = _compute_uv_atlas_area(mesh, spec)
            bc_img = jp._load_blender_image(bc_path, "sRGB")
            bc_w, bc_h = int(bc_img.size[0]), int(bc_img.size[1])
            eff_px = int(round(math.sqrt(max(0.0, uv_area) * bc_w * bc_h))) if uv_area > 0 else 0

            # Read saved ortho camera (fallback to auto-detect if missing)
            if meta_path.is_file():
                meta = json.loads(meta_path.read_text(encoding="utf-8"))
                vf = meta.get("views", {}).get("front", {})
                cam_pos = Vector(vf["cam_pos"])
                cam_fwd = Vector(vf["cam_fwd"]).normalized()
                ortho_scale = float(vf.get("ortho_scale", meta.get("ortho_scale", 2.0)))
            else:
                fwd, center, _bmin, _bmax, span = cnp._detect_char_forward_and_bbox(char_obj)
                max_span = max(float(span.x), float(span.y), float(span.z), 0.1)
                ortho_scale = max_span * 1.12
                dist = max(5.0, max_span * 2.5)
                cam_pos = center + fwd * dist
                cam_fwd = (-fwd).normalized()

            eye_tex_path = cnp.EYES_DIR / spec.eye_tex if spec.eye_tex else Path("")
            has_col_attr = "Color" in mesh.color_attributes or (
                hasattr(mesh, "vertex_colors") and "Color" in mesh.vertex_colors
            )

            for mat in mesh.materials:
                if mat is None:
                    continue
                low = mat.name.lower()
                if cnp._is_eye_mat(mat.name):
                    cnp._apply_eye_shader(
                        mat,
                        eye_tex_path,
                        as_bsdf=False,
                        fallback_img=cnp._get_original_tex_from_mat(mat),
                    )
                elif cid == "jak" and "m_v15_" in low:
                    base_rgba = _extract_bsdf_base_color(mat)
                    _build_hardware_emission_shader(mat, base_rgba, cam_fwd)
                elif cid == "jak" and "streak-hair" in low:
                    orig_img = cnp._get_original_tex_from_mat(mat)
                    _build_uv0_hair_emission_shader(mat, orig_img, has_col_attr)
                else:
                    nt = mat.node_tree
                    nt.nodes.clear()
                    out = nt.nodes.new("ShaderNodeOutputMaterial")
                    em = nt.nodes.new("ShaderNodeEmission")
                    em.inputs["Strength"].default_value = 1.0
                    uv_n = nt.nodes.new("ShaderNodeUVMap")
                    uv_n.uv_map = "UV_Atlas"
                    t_bc = nt.nodes.new("ShaderNodeTexImage")
                    t_bc.image = bc_img
                    nt.links.new(uv_n.outputs["UV"], t_bc.inputs["Vector"])
                    nt.links.new(t_bc.outputs["Color"], em.inputs["Color"])
                    nt.links.new(em.outputs["Emission"], out.inputs["Surface"])

            scene = bpy.context.scene
            jp._setup_cycles(scene, samples=2, res_x=TILE_RES, res_y=TILE_RES)
            scene.cycles.use_denoising = False
            scene.render.film_transparent = True
            cam, _cr, _cu = jp._make_ortho_camera(
                scene, "Cam_front_upg", cam_pos, cam_fwd, Vector((0.0, 0.0, 1.0)), ortho_scale
            )
            cam.data.clip_start = 0.01
            cam.data.clip_end = 1000.0
            scene.camera = cam

            dirs["ortho"].mkdir(parents=True, exist_ok=True)
            raw_rgba_p = dirs["ortho"] / "_raw_front_upgraded.png"
            scene.render.image_settings.file_format = "PNG"
            scene.render.image_settings.color_mode = "RGBA"
            scene.render.image_settings.color_depth = "8"
            scene.render.filepath = str(raw_rgba_p)
            bpy.ops.render.render(write_still=True)

            rgba = jp._read_blender_image_top_down(raw_rgba_p, as_float=True)
            raw_rgba_p.unlink(missing_ok=True)
            alpha = rgba[..., 3]
            bg = np.full((TILE_RES, TILE_RES, 3), 128.0 / 255.0, dtype=np.float32)
            comp = bg * (1.0 - alpha[..., None]) + rgba[..., :3] * alpha[..., None]
            comp_u8 = np.clip(np.round(comp * 255.0), 0, 255).astype(np.uint8)
            jp._save_numpy_as_png_blender(comp_u8, out_png, is_rgba=False)

            rendered_cnt += 1
            metrics.append({
                "index": idx,
                "char_id": cid,
                "display_name": spec.display_name,
                "category": spec.category,
                "upgraded": True,
                "glb": glb_path.relative_to(REPO_ROOT).as_posix(),
                "bc_path": bc_path.relative_to(REPO_ROOT).as_posix(),
                "bc_res": [bc_w, bc_h],
                "uv_area_pct": round(uv_area * 100.0, 2),
                "eff_px": eff_px,
                "img_path": str(out_png),
                "error": "",
            })
            print(
                f"[{idx:2d}/{total}] RENDERED {cid:24s} bc={bc_w}x{bc_h} uv1={uv_area*100:5.1f}% eff=~{eff_px:4d}px",
                flush=True,
            )
            _purge_unused_images()
        except Exception as exc:
            failed_cnt += 1
            metrics.append({
                "index": idx,
                "char_id": cid,
                "display_name": spec.display_name,
                "category": spec.category,
                "upgraded": False,
                "glb": str(glb_path),
                "bc_path": str(bc_path),
                "bc_res": [0, 0],
                "uv_area_pct": 0.0,
                "eff_px": 0,
                "img_path": str(fallback_png) if fallback_png.is_file() else "",
                "error": str(exc),
            })
            print(f"[{idx:2d}/{total}] FAILED {cid}: {exc}", flush=True)

    METRICS_JSON.write_text(json.dumps(metrics, indent=2), encoding="utf-8")
    elapsed = time.time() - t0
    print(
        f"\n[render_upgraded] DONE rendered={rendered_cnt} skipped={skipped_cnt} failed={failed_cnt} elapsed={elapsed:.1f}s",
        flush=True,
    )

    upg = [m for m in metrics if m["upgraded"]]
    print("\n--- WORST 12 EFFECTIVE RESOLUTIONS ---")
    for m in sorted(upg, key=lambda x: x["uv_area_pct"])[:12]:
        print(f"  {m['index']:2d}. {m['char_id']:24s} uv1={m['uv_area_pct']:5.1f}% eff=~{m['eff_px']:4d}px ({m['bc_res'][0]}x{m['bc_res'][1]})")
    print("\n--- BEST 8 EFFECTIVE RESOLUTIONS ---")
    for m in sorted(upg, key=lambda x: -x["uv_area_pct"])[:8]:
        print(f"  {m['index']:2d}. {m['char_id']:24s} uv1={m['uv_area_pct']:5.1f}% eff=~{m['eff_px']:4d}px ({m['bc_res'][0]}x{m['bc_res'][1]})")
    return metrics


def _load_font(size: int):
    from PIL import ImageFont

    for cand in (
        r"C:\Windows\Fonts\segoeui.ttf",
        r"C:\Windows\Fonts\arial.ttf",
        r"C:\Windows\Fonts\consola.ttf",
    ):
        if Path(cand).is_file():
            try:
                return ImageFont.truetype(cand, size)
            except Exception:
                pass
    return ImageFont.load_default()


def _compose_sheet(
    metrics: list[dict],
    out_path: Path,
    tile_w: int,
    tile_h: int,
    bar_h: int,
    font_size: int,
    pad_x: int,
    pad_y: int,
) -> None:
    from PIL import Image, ImageDraw

    n = len(metrics)
    rows = (n + COLS - 1) // COLS
    canvas_w = COLS * tile_w
    canvas_h = rows * (tile_h + bar_h)
    canvas = Image.new("RGB", (canvas_w, canvas_h), (128, 128, 128))
    draw = ImageDraw.Draw(canvas)
    font = _load_font(font_size)

    for i, m in enumerate(metrics):
        r, c = divmod(i, COLS)
        x0 = c * tile_w
        y0 = r * (tile_h + bar_h)
        img_p = Path(m["img_path"]) if m.get("img_path") else None
        if img_p and img_p.is_file():
            with Image.open(img_p) as im:
                rgb = im.convert("RGB")
                if rgb.size != (tile_w, tile_h):
                    rgb = rgb.resize((tile_w, tile_h), Image.Resampling.LANCZOS)
            canvas.paste(rgb, (x0, y0))
        else:
            draw.rectangle([x0, y0, x0 + tile_w - 1, y0 + tile_h - 1], fill=(90, 40, 40))

        # Subtle tile separator
        draw.rectangle([x0, y0, x0 + tile_w - 1, y0 + tile_h + bar_h - 1], outline=(70, 72, 78))

        # Footer label bar
        by0 = y0 + tile_h
        draw.rectangle([x0, by0, x0 + tile_w - 1, by0 + bar_h - 1], fill=(32, 34, 40))

        if m["upgraded"]:
            eff = m["eff_px"]
            label = f"{m['index']}. {m['char_id']}  [~{eff}px]"
            if eff < 550:
                color = (255, 195, 105)
            else:
                color = (240, 240, 232)
        else:
            tag = "FAILED" if m.get("error") else "NOT UPGRADED"
            label = f"{m['index']}. {m['char_id']}  [{tag}]"
            color = (255, 110, 85)

        draw.text((x0 + pad_x, by0 + pad_y), label, fill=color, font=font)

    canvas.save(out_path)
    print(f"[composite] Wrote {out_path} ({canvas_w}x{canvas_h}, {n} tiles)", flush=True)


def composite_sheets(metrics: list[dict] | None = None) -> None:
    if metrics is None:
        if not METRICS_JSON.is_file():
            raise FileNotFoundError(f"Missing {METRICS_JSON}")
        metrics = json.loads(METRICS_JSON.read_text(encoding="utf-8"))

    # Hi-res zoomable sheet: 9*512=4608 wide, 8*(512+32)=4352 tall
    _compose_sheet(metrics, SHEET_HI, tile_w=512, tile_h=512, bar_h=32, font_size=16, pad_x=10, pad_y=6)
    # 1:1 match to _ALL_JAK1_CONTACT_SHEET.png: 2160x2144 (9*240=2160, 8*(240+28)=2144)
    _compose_sheet(metrics, SHEET_2K, tile_w=240, tile_h=240, bar_h=28, font_size=11, pad_x=6, pad_y=7)


def main() -> int:
    if "--" in sys.argv:
        raw_argv = sys.argv[sys.argv.index("--") + 1 :]
    elif any("blender" in Path(sys.argv[0]).name.lower() for _ in (0,)):
        raw_argv = []
    else:
        raw_argv = sys.argv[1:]
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--composite-only", action="store_true")
    args = ap.parse_args(raw_argv)

    if args.composite_only:
        composite_sheets()
        return 0

    metrics = render_all_upgraded()
    try:
        import PIL  # noqa: F401
        composite_sheets(metrics)
    except ImportError:
        print("[composite] PIL not installed in Blender Python; run --composite-only with system python.", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
