"""Dual Nano Banana texture upgrade & 3-way comparison pipeline for active Remastered Jak.

Targets ONLY:
  JakHybridUE/RawAssets/Characters/eichar_upgraded_ue.glb
  (Live in UE5 at /Game/Characters/Jak/eichar_upgraded_ue)

Preserves:
  - All 83 bones & 14 blerc morph targets (target_0..target_13)
  - COLOR_0 vertex color attribute ('Color') & original UV0 ('UVMap')
  - Live eye material slots: programmer_eye_left-envmap / programmer_eye_right-envmap

Does NOT touch jak_v3_ue.glb, eichar_og_morphs_ue.glb, or live UE5 assets.

Stages:
  1. swatch-sheet   (System Python + PIL): Extract 9 patterned swatches -> 3x3 grid 01_swatch_grid_input.png
  2. slice-swatches (System Python + PIL): Slice 01_swatch_grid_nano.png -> OkLab tone-match + seamless edge blend + PBR maps (Method 1)
  3. ortho-input    (Blender 5.3 Cycles):   Render 4 ortho views (2x2 grid 02_ortho_turnaround_input.png) + 32-bit float Z-depth EXRs + masks
  4. project-hybrid (Blender 5.3 Cycles):   Affine-align Nano quadrants -> smart UV_Atlas -> depth-tested 4-view projection + OkLab crevice fill -> PBR maps + preview GLB (Method 2)
  5. render-compare (Blender 5.3 Cycles):   Render 3x3 comparison sheet (OG vs Method 1 vs Method 2)
  6. verify-glb     (System Python):         Verify joints, morphs, materials, COLOR_0, and UVs on eichar_upgraded_hybrid_preview.glb
"""
from __future__ import annotations

import argparse
import io
import json
import math
import shutil
import struct
import sys
from pathlib import Path

import numpy as np

REPO_ROOT = Path(__file__).resolve().parents[1]
TOOLS_DIR = REPO_ROOT / "tools"
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

SRC_GLB = REPO_ROOT / "JakHybridUE" / "RawAssets" / "Characters" / "eichar_upgraded_ue.glb"
JAK_EYE_TEX = REPO_ROOT / "JakHybridUE" / "RawAssets" / "Textures" / "Eyes" / "01_jak_eye.png"
from texture_pack_paths import JAK1_OUTFIT_TOOL_DIR

TOOL_DIR = JAK1_OUTFIT_TOOL_DIR
PIPE_DIR = TOOL_DIR / "05_Nano_Pipeline"
EDIT_DIR = TOOL_DIR / "04_Put_Reimagined_Textures_Here"
ORIG_SWATCH_DIR = PIPE_DIR / "orig_swatches"
M1_DIR = PIPE_DIR / "method1_swatches"
M2_DIR = PIPE_DIR / "method2_hybrid"
ORTHO_DIR = PIPE_DIR / "ortho_views"

# Exact 9 patterned non-white, non-eye textures in eichar_upgraded_ue.glb (3x3 row-major order)
SWATCH_SPECS = [
    ("bam-coat-wrinkles", (1024, 1024), True, 0.80, 2.4),
    ("bam-cotton-pants", (1024, 1024), True, 0.80, 2.4),
    ("bam-cotton-wrap", (1024, 1024), True, 0.80, 2.4),
    ("bam-leather-belt", (1024, 1024), True, 0.50, 2.6),
    ("bam-armor", (1024, 1024), True, 0.36, 2.4),
    ("bam-streak-hair-128x64", (1024, 512), False, 0.58, 1.8),
    ("bam-bignail", (256, 1024), False, 0.56, 1.4),
    ("bam-multinail", (256, 1024), False, 0.56, 1.4),
    ("bam-target-16x16", (1024, 1024), False, 0.18, 1.6),
]

SWATCH_NAMES = [s[0] for s in SWATCH_SPECS]
EYE_MAT_SUBSTR = "programmer_eye"
FLAT_WHITE_MATS = {"bam-dullwhite", "e-white"}


# ---------------------------------------------------------------------------
# Color space & PBR math (NumPy-only so both System Python & Blender 5.3 run)
# ---------------------------------------------------------------------------

def srgb_to_linear(rgb: np.ndarray) -> np.ndarray:
    c = np.clip(rgb.astype(np.float32), 0.0, 1.0)
    return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)


def linear_to_srgb(lin: np.ndarray) -> np.ndarray:
    c = np.clip(lin.astype(np.float32), 0.0, 1.0)
    return np.where(c <= 0.0031308, c * 12.92, 1.055 * (c ** (1.0 / 2.4)) - 0.055)


def linear_rgb_to_oklab(lin: np.ndarray) -> np.ndarray:
    r, g, b = lin[..., 0], lin[..., 1], lin[..., 2]
    l = 0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b
    m = 0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b
    s = 0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b
    l_ = np.cbrt(np.maximum(l, 0.0))
    m_ = np.cbrt(np.maximum(m, 0.0))
    s_ = np.cbrt(np.maximum(s, 0.0))
    L = 0.2104542553 * l_ + 0.7936177850 * m_ - 0.0040720468 * s_
    A = 1.9779984951 * l_ - 2.4285922050 * m_ + 0.4505937099 * s_
    B = 0.0259040371 * l_ + 0.7827717662 * m_ - 0.8086757660 * s_
    return np.stack([L, A, B], axis=-1)


def oklab_to_linear_rgb(lab: np.ndarray) -> np.ndarray:
    L, A, B = lab[..., 0], lab[..., 1], lab[..., 2]
    l_ = L + 0.3963377774 * A + 0.2158037573 * B
    m_ = L - 0.1055613458 * A - 0.0638541728 * B
    s_ = L - 0.0894841775 * A - 1.2914855480 * B
    l = l_ * l_ * l_
    m = m_ * m_ * m_
    s = s_ * s_ * s_
    r = +4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s
    g = -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s
    b = -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s
    return np.stack([r, g, b], axis=-1)


def oklab_match_arrays(
    src_srgb01: np.ndarray,
    ref_srgb01: np.ndarray,
    src_mask: np.ndarray | None = None,
    ref_mask: np.ndarray | None = None,
    strength: float = 0.70,
    keep_src_luma_frac: float = 0.45,
) -> np.ndarray:
    """Match src sRGB [0..1] color statistics to ref sRGB [0..1] in CIE-OkLab."""
    src_lab = linear_rgb_to_oklab(srgb_to_linear(src_srgb01))
    ref_lab = linear_rgb_to_oklab(srgb_to_linear(ref_srgb01))
    s_pts = src_lab[src_mask] if (src_mask is not None and np.any(src_mask)) else src_lab.reshape(-1, 3)
    r_pts = ref_lab[ref_mask] if (ref_mask is not None and np.any(ref_mask)) else ref_lab.reshape(-1, 3)
    if len(s_pts) < 16 or len(r_pts) < 16:
        return src_srgb01
    s_mean = s_pts.mean(axis=0)
    s_std = np.maximum(s_pts.std(axis=0), 1e-4)
    r_mean = r_pts.mean(axis=0)
    r_std = np.maximum(r_pts.std(axis=0), 1e-4)
    matched = (src_lab - s_mean) * (r_std / s_std) + r_mean
    matched[..., 0] = (1.0 - keep_src_luma_frac) * matched[..., 0] + keep_src_luma_frac * src_lab[..., 0]
    blended = (1.0 - strength) * src_lab + strength * matched
    return linear_to_srgb(oklab_to_linear_rgb(blended))


def _box_blur_separable(arr: np.ndarray, radius: int) -> np.ndarray:
    if radius <= 0:
        return arr
    k = 2 * radius + 1
    # Horizontal pass with edge padding
    pad_x = np.pad(arr, ((0, 0), (radius, radius)), mode="edge")
    cs_x = np.cumsum(np.pad(pad_x, ((0, 0), (1, 0)), mode="constant"), axis=1, dtype=np.float64)
    blur_x = ((cs_x[:, k:] - cs_x[:, :-k]) / float(k)).astype(np.float32)
    # Vertical pass with edge padding
    pad_y = np.pad(blur_x, ((radius, radius), (0, 0)), mode="edge")
    cs_y = np.cumsum(np.pad(pad_y, ((1, 0), (0, 0)), mode="constant"), axis=0, dtype=np.float64)
    return ((cs_y[k:, :] - cs_y[:-k, :]) / float(k)).astype(np.float32)


def _gaussian_approx(arr: np.ndarray, radius: int = 3) -> np.ndarray:
    out = arr.astype(np.float32)
    for _ in range(3):
        out = _box_blur_separable(out, radius)
    return out


def bake_pbr_maps_numpy(
    albedo_srgb01: np.ndarray,
    bump_map: np.ndarray | float = 2.2,
    base_rough_map: np.ndarray | float = 0.65,
    valid_mask: np.ndarray | None = None,
) -> tuple[np.ndarray, np.ndarray]:
    """Generate tangent-space Normal (RGB 0..1) and Roughness (0..1) from sRGB albedo."""
    lum = (
        0.2126 * albedo_srgb01[..., 0]
        + 0.7152 * albedo_srgb01[..., 1]
        + 0.0722 * albedo_srgb01[..., 2]
    ).astype(np.float32)
    coarse = _gaussian_approx(lum, radius=3)
    h = 0.65 * lum + 0.35 * coarse
    dx = (np.roll(h, -1, axis=1) - np.roll(h, 1, axis=1)) * 0.5 * bump_map
    dy = (np.roll(h, -1, axis=0) - np.roll(h, 1, axis=0)) * 0.5 * bump_map
    if valid_mask is not None:
        # Suppress normal spikes across UV island boundaries
        eroded = (
            valid_mask
            & np.roll(valid_mask, 1, axis=0)
            & np.roll(valid_mask, -1, axis=0)
            & np.roll(valid_mask, 1, axis=1)
            & np.roll(valid_mask, -1, axis=1)
        )
        dx = np.where(eroded, dx, 0.0)
        dy = np.where(eroded, dy, 0.0)
    nz = np.ones_like(h)
    nx = -dx
    ny = -dy
    inv_len = 1.0 / np.sqrt(nx * nx + ny * ny + nz * nz + 1e-8)
    n_rgb = np.stack(
        [
            nx * inv_len * 0.5 + 0.5,
            ny * inv_len * 0.5 + 0.5,
            nz * inv_len * 0.5 + 0.5,
        ],
        axis=-1,
    )
    detail = lum - coarse
    rough = np.clip(base_rough_map - detail * 0.40, 0.20, 0.96)
    return np.clip(n_rgb, 0.0, 1.0), rough


def _make_seamless_border_blend(arr: np.ndarray, border_frac: float = 0.06) -> np.ndarray:
    """Blend a narrow border band with its wrapped opposite edge for seamless tiling."""
    h, w, _ = arr.shape
    mx = max(4, int(round(w * border_frac)))
    my = max(4, int(round(h * border_frac)))
    out = arr.astype(np.float32).copy()

    # Horizontal wrap blend
    wx = np.linspace(0.0, 1.0, mx, dtype=np.float32)[None, :, None]
    wx = 0.5 - 0.5 * np.cos(wx * math.pi)
    left = out[:, :mx, :]
    right = out[:, w - mx :, :]
    avg_x = 0.5 * (left + right[:, ::-1, :])
    # Smoothly blend opposite strips using symmetric wrap offset
    wrap_x = 0.5 * (left + right)
    # Cross-fade each side toward their midpoint at the outer edge
    out[:, :mx, :] = (1.0 - wx) * wrap_x + wx * left
    out[:, w - mx :, :] = wx * wrap_x + (1.0 - wx) * right

    # Vertical wrap blend
    wy = np.linspace(0.0, 1.0, my, dtype=np.float32)[:, None, None]
    wy = 0.5 - 0.5 * np.cos(wy * math.pi)
    top = out[:my, :, :]
    bot = out[h - my :, :, :]
    wrap_y = 0.5 * (top + bot)
    out[:my, :, :] = (1.0 - wy) * wrap_y + wy * top
    out[h - my :, :, :] = wy * wrap_y + (1.0 - wy) * bot
    return np.clip(out, 0.0, 255.0).astype(np.uint8)


# ---------------------------------------------------------------------------
# GLB helpers
# ---------------------------------------------------------------------------

def _read_glb(path: Path) -> tuple[dict, bytes]:
    data = path.read_bytes()
    jlen, _ = struct.unpack_from("<II", data, 12)
    gltf = json.loads(data[20 : 20 + jlen].decode("utf-8"))
    bin_off = 20 + jlen + 8
    return gltf, data[bin_off:]


# ---------------------------------------------------------------------------
# Stage 1: swatch-sheet (System Python + PIL)
# ---------------------------------------------------------------------------

def stage_swatch_sheet() -> None:
    from PIL import Image

    PIPE_DIR.mkdir(parents=True, exist_ok=True)
    ORIG_SWATCH_DIR.mkdir(parents=True, exist_ok=True)

    gltf, bin_data = _read_glb(SRC_GLB)
    bvs = gltf["bufferViews"]
    img_by_name = {im.get("name", ""): im for im in gltf.get("images", []) if im.get("name")}

    cell_size = 512
    border = 8
    inner = cell_size - 2 * border  # 496
    grid_size = cell_size * 3       # 1536
    canvas = Image.new("RGB", (grid_size, grid_size), (0, 0, 0))
    meta_cells = []

    for idx, (name, target_size, tileable, rough, bump) in enumerate(SWATCH_SPECS):
        im_def = img_by_name.get(name)
        if im_def is None:
            raise RuntimeError(f"Missing expected image '{name}' in {SRC_GLB}")
        bv = bvs[im_def["bufferView"]]
        off = bv.get("byteOffset", 0)
        raw = bin_data[off : off + bv["byteLength"]]
        pil = Image.open(io.BytesIO(raw)).convert("RGB")
        orig_sz = pil.size
        pil.save(ORIG_SWATCH_DIR / f"{name}_orig.png")
        pil.resize(target_size, Image.Resampling.LANCZOS).save(ORIG_SWATCH_DIR / f"{name}.png")

        row, col = divmod(idx, 3)
        x0 = col * cell_size + border
        y0 = row * cell_size + border
        tile = pil.resize((inner, inner), Image.Resampling.BICUBIC)
        canvas.paste(tile, (x0, y0))
        meta_cells.append(
            {
                "index": idx,
                "name": name,
                "row": row,
                "col": col,
                "cell_box": [col * cell_size, row * cell_size, (col + 1) * cell_size, (row + 1) * cell_size],
                "content_box": [x0, y0, x0 + inner, y0 + inner],
                "orig_size": list(orig_sz),
                "target_size": list(target_size),
                "tileable": tileable,
                "roughness": rough,
                "bump": bump,
            }
        )

    out_grid = PIPE_DIR / "01_swatch_grid_input.png"
    canvas.save(out_grid)
    meta = {
        "source_glb": str(SRC_GLB),
        "grid_size": [grid_size, grid_size],
        "cell_size": cell_size,
        "border": border,
        "cells": meta_cells,
    }
    (PIPE_DIR / "swatch_grid_meta.json").write_text(json.dumps(meta, indent=2), encoding="utf-8")
    print(f"[swatch-sheet] Wrote {out_grid} ({grid_size}x{grid_size}) with {len(meta_cells)} swatches.", flush=True)


# ---------------------------------------------------------------------------
# Stage 2: slice-swatches (System Python + PIL)
# ---------------------------------------------------------------------------

def stage_slice_swatches(nano_grid_path: Path, nano_grid_wrap_path: Path | None = None) -> None:
    from PIL import Image
    from tone_match_and_bake_pbr import bake_normal_and_roughness, tone_match_oklab

    if not nano_grid_path.is_file():
        raise FileNotFoundError(f"Missing Nano swatch output: {nano_grid_path}")
    meta = json.loads((PIPE_DIR / "swatch_grid_meta.json").read_text(encoding="utf-8"))
    gw, gh = meta["grid_size"]

    nano_main = Image.open(nano_grid_path).convert("RGB")
    nano_wrap = (
        Image.open(nano_grid_wrap_path).convert("RGB")
        if (nano_grid_wrap_path is not None and nano_grid_wrap_path.is_file())
        else nano_main
    )

    M1_DIR.mkdir(parents=True, exist_ok=True)
    EDIT_DIR.mkdir(parents=True, exist_ok=True)

    # Composite preview of the 9 chosen tiles at 1536x1536
    best_canvas = Image.new("RGB", (gw, gh), (0, 0, 0))

    for cell in meta["cells"]:
        name = cell["name"]
        src_img = nano_wrap if (name == "bam-cotton-wrap" and nano_wrap is not nano_main) else nano_main
        sx = src_img.width / float(gw)
        sy = src_img.height / float(gh)

        x0, y0, x1, y1 = cell["content_box"]
        rx0, ry0, rx1, ry1 = x0 * sx, y0 * sy, x1 * sx, y1 * sy
        cw, ch = rx1 - rx0, ry1 - ry0
        trim_x = max(8.0, cw * 0.04)
        trim_y = max(8.0, ch * 0.04)
        crop = src_img.crop(
            (
                int(round(rx0 + trim_x)),
                int(round(ry0 + trim_y)),
                int(round(rx1 - trim_x)),
                int(round(ry1 - trim_y)),
            )
        )

        # Paste raw chosen tile into best-of composite before aspect resize
        best_canvas.paste(crop.resize((x1 - x0, y1 - y0), Image.Resampling.LANCZOS), (x0, y0))

        tw, th = cell["target_size"]
        resized = crop.resize((tw, th), Image.Resampling.LANCZOS)

        orig_ref = Image.open(ORIG_SWATCH_DIR / f"{name}_orig.png").convert("RGBA")
        tm_strength = 0.35 if name == "bam-target-16x16" else 0.68
        matched = tone_match_oklab(resized, orig_ref, strength=tm_strength).convert("RGB")

        if cell["tileable"]:
            arr = _make_seamless_border_blend(np.array(matched), border_frac=0.06)
            matched = Image.fromarray(arr, mode="RGB")

        nrm_img, rough_img = bake_normal_and_roughness(
            matched, bump_strength=float(cell["bump"]), base_rough=float(cell["roughness"])
        )

        bc_p = M1_DIR / f"{name}.png"
        n_p = M1_DIR / f"{name}_N.png"
        r_p = M1_DIR / f"{name}_R.png"
        matched.save(bc_p)
        nrm_img.save(n_p)
        rough_img.save(r_p)

        # Stage ready-to-apply Method 1 swatches in 04_Put_Reimagined_Textures_Here (leaving bam-dullwhite & e-white untouched)
        shutil.copy2(bc_p, EDIT_DIR / f"{name}.png")

    best_canvas.save(PIPE_DIR / "01_swatch_grid_nano_best.png")
    print(
        f"[slice-swatches] Sliced & tone-matched {len(meta['cells'])} swatches (native res {nano_main.size}; wrap from {nano_grid_wrap_path.name if nano_wrap is not nano_main else nano_grid_path.name}) into {M1_DIR} and {EDIT_DIR}.",
        flush=True,
    )


# ---------------------------------------------------------------------------
# Blender 5.3 helpers
# ---------------------------------------------------------------------------

def _import_clean_jak(glb_path: Path = SRC_GLB):
    import bpy

    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=str(glb_path))
    arm = next(o for o in bpy.data.objects if o.type == "ARMATURE")
    jak = next(o for o in bpy.data.objects if o.type == "MESH" and o.parent == arm and len(o.data.vertices) > 100)
    keep = {arm, jak}
    for o in list(bpy.data.objects):
        if o not in keep:
            bpy.data.objects.remove(o, do_unlink=True)
    if jak.data.shape_keys is not None:
        for kb in jak.data.shape_keys.key_blocks[1:]:
            kb.value = 0.0
    bpy.context.view_layer.update()
    return arm, jak


def _detect_jak_forward_and_bbox(jak):
    from mathutils import Vector

    mesh = jak.data
    wbb = [jak.matrix_world @ Vector(b) for b in jak.bound_box]
    bmin = Vector((min(v.x for v in wbb), min(v.y for v in wbb), min(v.z for v in wbb)))
    bmax = Vector((max(v.x for v in wbb), max(v.y for v in wbb), max(v.z for v in wbb)))
    center = (bmin + bmax) * 0.5
    span = bmax - bmin

    eye_pts = []
    for p in mesh.polygons:
        mn = mesh.materials[p.material_index].name if p.material_index < len(mesh.materials) else ""
        if EYE_MAT_SUBSTR in mn.lower():
            eye_pts.append(jak.matrix_world @ p.center)
    if not eye_pts:
        raise RuntimeError("Could not detect eye polygons to determine Jak's forward axis!")
    eye_center = sum(eye_pts, Vector()) / float(len(eye_pts))
    diff = eye_center - center
    if abs(diff.y) >= abs(diff.x):
        fwd = Vector((0.0, 1.0 if diff.y > 0 else -1.0, 0.0))
    else:
        fwd = Vector((1.0 if diff.x > 0 else -1.0, 0.0, 0.0))
    return fwd, center, bmin, bmax, span


def _mat_base_tex_name(mat_name: str) -> str:
    return mat_name[:-7] if mat_name.endswith("-envmap") else mat_name


def _build_m_jak_emission_shader(mat, tex_img, use_neutral_eye: bool = False):
    """Replicate UE5 M_JakCharacter: BaseColorTex * clamp(Color * 2.2, 0.04, 1.55) as flat Emission."""
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    em = nt.nodes.new("ShaderNodeEmission")
    em.inputs["Strength"].default_value = 1.0
    nt.links.new(em.outputs["Emission"], out.inputs["Surface"])

    if use_neutral_eye:
        if JAK_EYE_TEX.is_file():
            tex = nt.nodes.new("ShaderNodeTexImage")
            tex.image = _load_blender_image(JAK_EYE_TEX, "sRGB")
            tex.extension = "EXTEND"
            uv0_n = nt.nodes.new("ShaderNodeUVMap")
            uv0_n.uv_map = "UVMap"
            nt.links.new(uv0_n.outputs["UV"], tex.inputs["Vector"])
            nt.links.new(tex.outputs["Color"], em.inputs["Color"])
        else:
            em.inputs["Color"].default_value = (0.72, 0.72, 0.72, 1.0)
        return

    tex = nt.nodes.new("ShaderNodeTexImage")
    if tex_img is not None:
        tex.image = tex_img
    else:
        tex.hide = True

    attr = nt.nodes.new("ShaderNodeAttribute")
    attr.attribute_name = "Color"

    sep = nt.nodes.new("ShaderNodeSeparateColor")
    nt.links.new(attr.outputs["Color"], sep.inputs["Color"])

    comb = nt.nodes.new("ShaderNodeCombineColor")
    for ch in ("Red", "Green", "Blue"):
        mul = nt.nodes.new("ShaderNodeMath")
        mul.operation = "MULTIPLY"
        mul.inputs[1].default_value = 2.2
        clmp = nt.nodes.new("ShaderNodeClamp")
        clmp.inputs["Min"].default_value = 0.04
        clmp.inputs["Max"].default_value = 1.55
        nt.links.new(sep.outputs[ch], mul.inputs[0])
        nt.links.new(mul.outputs["Value"], clmp.inputs["Value"])
        nt.links.new(clmp.outputs["Result"], comb.inputs[ch])

    if tex_img is not None:
        mix = nt.nodes.new("ShaderNodeMix")
        mix.data_type = "RGBA"
        mix.blend_type = "MULTIPLY"
        mix.inputs["Factor"].default_value = 1.0
        nt.links.new(tex.outputs["Color"], mix.inputs[6])
        nt.links.new(comb.outputs["Color"], mix.inputs[7])
        nt.links.new(mix.outputs[2], em.inputs["Color"])
    else:
        nt.links.new(comb.outputs["Color"], em.inputs["Color"])


def _load_blender_image(path: Path, colorspace: str = "sRGB"):
    import bpy

    img = bpy.data.images.load(str(path), check_existing=False)
    img.colorspace_settings.name = colorspace
    return img


def _save_numpy_as_png_blender(arr_top_down_u8: np.ndarray, out_path: Path, is_rgba: bool = False) -> None:
    import bpy

    h, w = arr_top_down_u8.shape[:2]
    # Flip top-down -> Blender bottom-up
    flipped = np.flipud(arr_top_down_u8).astype(np.float32) / 255.0
    if flipped.ndim == 2:
        flipped = np.stack([flipped, flipped, flipped, np.ones_like(flipped)], axis=-1)
    elif flipped.shape[2] == 3:
        flipped = np.concatenate([flipped, np.ones((h, w, 1), dtype=np.float32)], axis=-1)
    img = bpy.data.images.new(out_path.stem, width=w, height=h, alpha=is_rgba, float_buffer=False)
    img.colorspace_settings.name = "sRGB"
    img.pixels.foreach_set(flipped.ravel())
    img.filepath_raw = str(out_path)
    img.file_format = "PNG"
    img.save()
    bpy.data.images.remove(img)


def _read_blender_image_top_down(path: Path, as_float: bool = True) -> np.ndarray:
    import bpy

    img = bpy.data.images.load(str(path), check_existing=False)
    w, h = img.size
    arr = np.empty(w * h * 4, dtype=np.float32)
    img.pixels.foreach_get(arr)
    bpy.data.images.remove(img)
    arr = arr.reshape(h, w, 4)
    arr = np.flipud(arr)
    if not as_float:
        return np.clip(np.round(arr * 255.0), 0, 255).astype(np.uint8)
    return arr


def _make_ortho_camera(scene, name: str, cam_pos, cam_fwd, cam_up, ortho_scale: float):
    import bpy
    from mathutils import Matrix

    cam_right = cam_fwd.cross(cam_up).normalized()
    true_up = cam_right.cross(cam_fwd).normalized()
    cam_data = bpy.data.cameras.new(name)
    cam_data.type = "ORTHO"
    cam_data.ortho_scale = ortho_scale
    cam_data.clip_start = 0.05
    cam_data.clip_end = 50.0
    cam = bpy.data.objects.new(name, cam_data)
    scene.collection.objects.link(cam)
    # Blender camera looks along local -Z, +X is right, +Y is up
    rot = Matrix((cam_right, true_up, -cam_fwd)).transposed().to_4x4()
    cam.matrix_world = Matrix.Translation(cam_pos) @ rot
    return cam, cam_right, true_up


def _setup_cycles(scene, samples: int = 8, res_x: int = 1024, res_y: int = 1024):
    scene.render.engine = "CYCLES"
    scene.cycles.device = "CPU"
    scene.cycles.samples = samples
    scene.cycles.use_adaptive_sampling = False
    scene.cycles.use_denoising = False
    scene.cycles.max_bounces = 2
    scene.render.resolution_x = res_x
    scene.render.resolution_y = res_y
    scene.render.resolution_percentage = 100
    scene.view_settings.view_transform = "Standard"
    scene.view_settings.look = "None"
    scene.view_settings.exposure = 0.0


# ---------------------------------------------------------------------------
# Stage 3: ortho-input (Blender 5.3)
# ---------------------------------------------------------------------------

def stage_ortho_input() -> None:
    import bpy
    from mathutils import Vector

    ORTHO_DIR.mkdir(parents=True, exist_ok=True)
    _arm, jak = _import_clean_jak()
    fwd, center, _bmin, _bmax, span = _detect_jak_forward_and_bbox(jak)
    print(f"[ortho-input] Detected Jak forward={tuple(fwd)}, bbox_center={tuple(round(x,4) for x in center)}, span={tuple(round(x,4) for x in span)}", flush=True)

    # Apply Method 1 swatches onto matching material slots
    for mat in jak.data.materials:
        if mat is None:
            continue
        tname = _mat_base_tex_name(mat.name)
        if EYE_MAT_SUBSTR in mat.name.lower():
            _build_m_jak_emission_shader(mat, None, use_neutral_eye=True)
            continue
        sw_p = M1_DIR / f"{tname}.png"
        if tname in FLAT_WHITE_MATS or not sw_p.is_file():
            # Keep neutral white base so COLOR_0 paints skin/teeth cleanly
            img = bpy.data.images.new(f"white_{tname}", 8, 8)
            img.pixels.foreach_set([1.0] * (8 * 8 * 4))
            _build_m_jak_emission_shader(mat, img)
        else:
            img = _load_blender_image(sw_p, colorspace="sRGB")
            _build_m_jak_emission_shader(mat, img)

    scene = bpy.context.scene
    res = 1024
    _setup_cycles(scene, samples=8, res_x=res, res_y=res)
    scene.render.film_transparent = True
    ortho_scale = float(max(span.x, span.y, span.z) * 1.12)
    dist = 5.0
    world_up = Vector((0.0, 0.0, 1.0))
    # Character's anatomical right = fwd.cross(up)
    char_right = fwd.cross(world_up).normalized()
    char_left = -char_right

    # View directions: camera looks toward `center` along `cam_fwd`
    view_defs = [
        ("front", center + fwd * dist, -fwd),
        ("back", center - fwd * dist, fwd),
        ("left", center + char_left * dist, -char_left),
        ("right", center + char_right * dist, -char_right),
    ]

    meta_views = {}
    quad_imgs = {}
    for vname, cpos, cfwd in view_defs:
        cam, cright, cup = _make_ortho_camera(scene, f"Cam_{vname}", cpos, cfwd, world_up, ortho_scale)
        scene.camera = cam

        raw_rgba_p = ORTHO_DIR / f"_raw_{vname}.png"
        scene.render.image_settings.file_format = "PNG"
        scene.render.image_settings.color_mode = "RGBA"
        scene.render.image_settings.color_depth = "8"
        scene.render.filepath = str(raw_rgba_p)
        bpy.ops.render.render(write_still=True)

        rgba = _read_blender_image_top_down(raw_rgba_p, as_float=True)
        raw_rgba_p.unlink(missing_ok=True)
        alpha = rgba[..., 3]
        fg = alpha > 0.5
        ys, xs = np.where(fg)
        fg_bbox = [int(xs.min()), int(ys.min()), int(xs.max()) + 1, int(ys.max()) + 1] if len(xs) else [0, 0, res, res]

        # Composite onto exact neutral #808080 grey background
        bg = np.full((res, res, 3), 128.0 / 255.0, dtype=np.float32)
        comp = bg * (1.0 - alpha[..., None]) + rgba[..., :3] * alpha[..., None]
        comp_u8 = np.clip(np.round(comp * 255.0), 0, 255).astype(np.uint8)
        quad_imgs[vname] = comp_u8

        mask_u8 = (fg.astype(np.uint8) * 255)
        _save_numpy_as_png_blender(mask_u8, ORTHO_DIR / f"mask_{vname}.png", is_rgba=False)
        _save_numpy_as_png_blender(comp_u8, ORTHO_DIR / f"view_{vname}.png", is_rgba=False)

        meta_views[vname] = {
            "cam_pos": [float(cpos.x), float(cpos.y), float(cpos.z)],
            "cam_fwd": [float(cfwd.x), float(cfwd.y), float(cfwd.z)],
            "cam_right": [float(cright.x), float(cright.y), float(cright.z)],
            "cam_up": [float(cup.x), float(cup.y), float(cup.z)],
            "ortho_scale": ortho_scale,
            "res": res,
            "fg_bbox": fg_bbox,
        }

    # Now render 32-bit float Z-depth EXRs using a single shared Geometry depth shader
    depth_mat = bpy.data.materials.new("DepthShader")
    depth_mat.use_nodes = True
    jak.data.materials.clear()
    jak.data.materials.append(depth_mat)

    scene.cycles.samples = 1
    scene.cycles.filter_width = 0.01  # No anti-aliased depth mixing at silhouette edges!
    scene.render.image_settings.file_format = "OPEN_EXR"
    scene.render.image_settings.color_mode = "RGBA"
    scene.render.image_settings.color_depth = "32"

    for vname, cpos, cfwd in view_defs:
        nt = depth_mat.node_tree
        nt.nodes.clear()
        geo = nt.nodes.new("ShaderNodeNewGeometry")
        sub = nt.nodes.new("ShaderNodeVectorMath")
        sub.operation = "SUBTRACT"
        sub.inputs[1].default_value = (float(cpos.x), float(cpos.y), float(cpos.z))
        dot = nt.nodes.new("ShaderNodeVectorMath")
        dot.operation = "DOT_PRODUCT"
        dot.inputs[1].default_value = (float(cfwd.x), float(cfwd.y), float(cfwd.z))
        comb = nt.nodes.new("ShaderNodeCombineColor")
        em = nt.nodes.new("ShaderNodeEmission")
        out = nt.nodes.new("ShaderNodeOutputMaterial")
        nt.links.new(geo.outputs["Position"], sub.inputs[0])
        nt.links.new(sub.outputs["Vector"], dot.inputs[0])
        nt.links.new(dot.outputs["Value"], comb.inputs["Red"])
        nt.links.new(dot.outputs["Value"], comb.inputs["Green"])
        nt.links.new(dot.outputs["Value"], comb.inputs["Blue"])
        nt.links.new(comb.outputs["Color"], em.inputs["Color"])
        nt.links.new(em.outputs["Emission"], out.inputs["Surface"])

        scene.camera = bpy.data.objects[f"Cam_{vname}"]
        exr_p = ORTHO_DIR / f"depth_{vname}.exr"
        scene.render.filepath = str(exr_p)
        bpy.ops.render.render(write_still=True)

    # Assemble 2048x2048 2x2 grid: TL=front, TR=back, BL=left, BR=right
    grid = np.zeros((res * 2, res * 2, 3), dtype=np.uint8)
    grid[0:res, 0:res] = quad_imgs["front"]
    grid[0:res, res : 2 * res] = quad_imgs["back"]
    grid[res : 2 * res, 0:res] = quad_imgs["left"]
    grid[res : 2 * res, res : 2 * res] = quad_imgs["right"]
    out_sheet = PIPE_DIR / "02_ortho_turnaround_input.png"
    _save_numpy_as_png_blender(grid, out_sheet, is_rgba=False)

    meta = {
        "jak_forward": [float(fwd.x), float(fwd.y), float(fwd.z)],
        "bbox_center": [float(center.x), float(center.y), float(center.z)],
        "ortho_scale": ortho_scale,
        "quadrant_order": {"front": [0, 0], "back": [0, 1], "left": [1, 0], "right": [1, 1]},
        "views": meta_views,
    }
    (ORTHO_DIR / "ortho_meta.json").write_text(json.dumps(meta, indent=2), encoding="utf-8")
    print(f"[ortho-input] Wrote {out_sheet} + 4 depth EXRs & masks.", flush=True)


# ---------------------------------------------------------------------------
# Stage 4: project-hybrid (Blender 5.3)
# ---------------------------------------------------------------------------

def _erode_mask(mask: np.ndarray, iters: int = 2) -> np.ndarray:
    m = mask.copy()
    for _ in range(iters):
        m = (
            m
            & np.roll(m, 1, axis=0)
            & np.roll(m, -1, axis=0)
            & np.roll(m, 1, axis=1)
            & np.roll(m, -1, axis=1)
        )
    return m


def _dilate_rgba(rgb: np.ndarray, valid: np.ndarray, iters: int = 16) -> np.ndarray:
    """Fast frontier-only 4-neighbor dilation (zero np.roll full-image copies)."""
    out = rgb.copy()
    cur = valid.copy()
    h, w = cur.shape
    for _ in range(iters):
        n_up = np.zeros((h, w), dtype=bool)
        n_up[1:, :] = cur[:-1, :]
        n_dn = np.zeros((h, w), dtype=bool)
        n_dn[:-1, :] = cur[1:, :]
        n_lt = np.zeros((h, w), dtype=bool)
        n_lt[:, 1:] = cur[:, :-1]
        n_rt = np.zeros((h, w), dtype=bool)
        n_rt[:, :-1] = cur[:, 1:]
        frontier = (~cur) & (n_up | n_dn | n_lt | n_rt)
        ys, xs = np.nonzero(frontier)
        if len(ys) == 0:
            break
        acc = np.zeros((len(ys), out.shape[2]), dtype=np.float32)
        cnt = np.zeros(len(ys), dtype=np.float32)
        m = n_up[ys, xs]
        if np.any(m):
            acc[m] += out[ys[m] - 1, xs[m]]
            cnt[m] += 1.0
        m = n_dn[ys, xs]
        if np.any(m):
            acc[m] += out[ys[m] + 1, xs[m]]
            cnt[m] += 1.0
        m = n_lt[ys, xs]
        if np.any(m):
            acc[m] += out[ys[m], xs[m] - 1]
            cnt[m] += 1.0
        m = n_rt[ys, xs]
        if np.any(m):
            acc[m] += out[ys[m], xs[m] + 1]
            cnt[m] += 1.0
        out[ys, xs] = acc / cnt[:, None]
        cur[ys, xs] = True
    return out


def _bilinear_sample(img: np.ndarray, px: np.ndarray, py: np.ndarray) -> np.ndarray:
    """Sample HxWxC float array at fractional (px, py) top-down pixel coords."""
    h, w = img.shape[:2]
    x0 = np.clip(np.floor(px).astype(np.int32), 0, w - 2)
    y0 = np.clip(np.floor(py).astype(np.int32), 0, h - 2)
    fx = np.clip(px - x0, 0.0, 1.0)[..., None]
    fy = np.clip(py - y0, 0.0, 1.0)[..., None]
    v00 = img[y0, x0]
    v10 = img[y0, x0 + 1]
    v01 = img[y0 + 1, x0]
    v11 = img[y0 + 1, x0 + 1]
    return (v00 * (1.0 - fx) + v10 * fx) * (1.0 - fy) + (v01 * (1.0 - fx) + v11 * fx) * fy


def _align_nano_quadrant(
    quad_img: np.ndarray,
    target_mask: np.ndarray,
    target_bbox: list[int],
    view_name: str,
    out_scale: int = 2,
    return_fg: bool = False,
) -> tuple[np.ndarray, float] | tuple[np.ndarray, np.ndarray, float]:
    """Detect Nano foreground silhouette bbox at native quadrant res and affine-align to target_bbox * out_scale."""
    h, w = target_mask.shape
    oh, ow = h * out_scale, w * out_scale
    qh, qw = quad_img.shape[:2]
    quad_rgb = quad_img[..., :3].copy()

    # Estimate background from outer border directly at full Nano resolution (supports transparent RGBA PNG cutouts)
    bpx = max(10, min(20, min(qh, qw) // 40))
    use_alpha = False
    if quad_img.ndim == 3 and quad_img.shape[2] >= 4:
        border_a = np.concatenate(
            [
                quad_img[:bpx, :, 3].reshape(-1),
                quad_img[-bpx:, :, 3].reshape(-1),
                quad_img[:, :bpx, 3].reshape(-1),
                quad_img[:, -bpx:, 3].reshape(-1),
            ]
        )
        use_alpha = float(np.median(border_a)) < 0.5

    if use_alpha:
        fg = quad_img[..., 3] > 0.5
        fg_clean = _erode_mask(fg, 1)
        quad_rgb = _dilate_rgba(quad_rgb, fg, iters=6)
    else:
        border_pts = np.concatenate(
            [
                quad_rgb[:bpx, :, :].reshape(-1, 3),
                quad_rgb[-bpx:, :, :].reshape(-1, 3),
                quad_rgb[:, :bpx, :].reshape(-1, 3),
                quad_rgb[:, -bpx:, :].reshape(-1, 3),
            ],
            axis=0,
        )
        bg_rgb = np.median(border_pts, axis=0)
        dist = np.sqrt(np.sum((quad_rgb - bg_rgb[None, None, :]) ** 2, axis=-1))
        fg = dist > (15.0 / 255.0)
        fg_clean = _erode_mask(fg, 1)
    ys, xs = np.where(fg_clean)
    if len(xs) < 200:
        raise RuntimeError(f"Nano quadrant '{view_name}' foreground detection failed (<200 px)!")
    nx0, ny0, nx1, ny1 = int(xs.min()), int(ys.min()), int(xs.max()) + 1, int(ys.max()) + 1
    tx0, ty0, tx1, ty1 = [c * out_scale for c in target_bbox]

    # Inverse warp into high-res (oh x ow) aligned quadrant
    gy, gx = np.mgrid[0:oh, 0:ow].astype(np.float32)
    u_t = (gx - tx0) / max(1.0, float(tx1 - tx0))
    v_t = (gy - ty0) / max(1.0, float(ty1 - ty0))
    sx = nx0 + u_t * float(nx1 - nx0)
    sy = ny0 + v_t * float(ny1 - ny0)
    aligned = _bilinear_sample(quad_rgb, sx, sy)
    aligned_fg = _bilinear_sample(fg_clean.astype(np.float32)[..., None], sx, sy)[..., 0] > 0.5
    tgt_up = np.repeat(np.repeat(target_mask, out_scale, axis=0), out_scale, axis=1)
    inter = np.logical_and(aligned_fg, tgt_up).sum()
    union = np.logical_or(aligned_fg, tgt_up).sum()
    iou = float(inter) / max(1.0, float(union))

    # Also test direct 1:1 unwarped quadrant mapping (handles sheets where optional detached props were omitted)
    sx_d = (gx / max(1.0, float(ow))) * float(qw)
    sy_d = (gy / max(1.0, float(oh))) * float(qh)
    aligned_fg_d = _bilinear_sample(fg_clean.astype(np.float32)[..., None], sx_d, sy_d)[..., 0] > 0.5
    inter_d = np.logical_and(aligned_fg_d, tgt_up).sum()
    union_d = np.logical_or(aligned_fg_d, tgt_up).sum()
    direct_iou = float(inter_d) / max(1.0, float(union_d))
    mode_tag = ""
    if direct_iou > iou:
        aligned = _bilinear_sample(quad_rgb, sx_d, sy_d)
        aligned_fg = aligned_fg_d
        iou = direct_iou
        mode_tag = " [direct-1:1]"

    print(
        f"[project-hybrid] Align '{view_name}' ({qw}x{qh}->{ow}x{oh}){mode_tag}: nano_bbox={[nx0,ny0,nx1,ny1]} -> target_bbox={target_bbox}, IoU={iou:.3f}",
        flush=True,
    )
    if return_fg:
        return aligned, aligned_fg, iou
    return aligned, iou


def stage_project_hybrid(nano_turn_path: Path) -> None:
    import bpy
    import bmesh

    if not nano_turn_path.is_file():
        raise FileNotFoundError(f"Missing Nano turnaround output: {nano_turn_path}")

    M2_DIR.mkdir(parents=True, exist_ok=True)
    meta = json.loads((ORTHO_DIR / "ortho_meta.json").read_text(encoding="utf-8"))

    _arm, jak = _import_clean_jak()
    mesh = jak.data
    mat_names = [(m.name if m else "") for m in mesh.materials]

    # 1. Keep UV0 ('UVMap') untouched; create non-overlapping UV_Atlas on non-eye faces
    if "UV_Atlas" in mesh.uv_layers:
        mesh.uv_layers.remove(mesh.uv_layers["UV_Atlas"])
    uv_atlas = mesh.uv_layers.new(name="UV_Atlas")
    mesh.uv_layers.active = uv_atlas
    uv_atlas.active_render = True

    bpy.context.view_layer.objects.active = jak
    bpy.ops.object.mode_set(mode="EDIT")
    bm = bmesh.from_edit_mesh(mesh)
    bm.faces.ensure_lookup_table()
    uv_lay = bm.loops.layers.uv["UV_Atlas"]
    for f in bm.faces:
        mname = mat_names[f.material_index] if 0 <= f.material_index < len(mat_names) else ""
        is_eye = EYE_MAT_SUBSTR in mname.lower()
        f.select_set(not is_eye)
        if is_eye:
            for l in f.loops:
                l[uv_lay].uv = (0.002, 0.002)
    bmesh.update_edit_mesh(mesh)
    bpy.ops.uv.smart_project(angle_limit=math.radians(66.0), island_margin=0.015, area_weight=0.0, correct_aspect=True, scale_to_bounds=True)
    bpy.ops.object.mode_set(mode="OBJECT")

    # Save a temporary copy of the mesh with UV_Atlas intact before overwriting materials for bake
    atlas_size = 2048
    scene = bpy.context.scene
    _setup_cycles(scene, samples=4, res_x=atlas_size, res_y=atlas_size)

    # Helper to bake a 2048x2048 map across all non-eye materials using UV_Atlas
    def _bake_pass(name: str, float_buf: bool, margin: int, setup_fn, img_path: Path) -> np.ndarray:
        img = bpy.data.images.new(name, width=atlas_size, height=atlas_size, alpha=True, float_buffer=float_buf)
        if not float_buf:
            img.colorspace_settings.name = "sRGB"
        else:
            img.colorspace_settings.name = "Non-Color"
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
        jak.select_set(True)
        bpy.context.view_layer.objects.active = jak
        bpy.ops.object.bake(type="EMIT", margin=margin, use_clear=True)
        arr = np.empty(atlas_size * atlas_size * 4, dtype=np.float32)
        img.pixels.foreach_get(arr)
        arr = np.flipud(arr.reshape(atlas_size, atlas_size, 4))
        if float_buf:
            img.file_format = "OPEN_EXR"
        else:
            img.file_format = "PNG"
        img.filepath_raw = str(img_path)
        img.save()
        bpy.data.images.remove(img)
        return arr

    # Bake 1: Seamless Method-1 Fallback BaseColor
    def _setup_fallback(mat, _idx):
        tname = _mat_base_tex_name(mat.name)
        if EYE_MAT_SUBSTR in mat.name.lower():
            nt = mat.node_tree
            em = nt.nodes.new("ShaderNodeEmission")
            em.inputs["Color"].default_value = (0.0, 0.0, 0.0, 1.0)
            out = nt.nodes.new("ShaderNodeOutputMaterial")
            nt.links.new(em.outputs["Emission"], out.inputs["Surface"])
            return
        sw_p = M1_DIR / f"{tname}.png"
        if tname in FLAT_WHITE_MATS or not sw_p.is_file():
            wimg = bpy.data.images.new(f"_fb_w_{tname}", 8, 8)
            wimg.pixels.foreach_set([1.0] * (8 * 8 * 4))
            _build_m_jak_emission_shader(mat, wimg)
        else:
            _build_m_jak_emission_shader(mat, _load_blender_image(sw_p, "sRGB"))
        # Force UV0 ('UVMap') on texture sample node when UV_Atlas is active for baking!
        nt = mat.node_tree
        uv0_node = nt.nodes.new("ShaderNodeUVMap")
        uv0_node.uv_map = "UVMap"
        for n in nt.nodes:
            if n.type == "TEX_IMAGE":
                nt.links.new(uv0_node.outputs["UV"], n.inputs["Vector"])

    fallback_rgba = _bake_pass("bake_fallback_bc", False, 16, _setup_fallback, M2_DIR / "bake_fallback_bc.png")

    # Bake 2: World/Object Position
    def _setup_pos(mat, _idx):
        nt = mat.node_tree
        geo = nt.nodes.new("ShaderNodeNewGeometry")
        em = nt.nodes.new("ShaderNodeEmission")
        out = nt.nodes.new("ShaderNodeOutputMaterial")
        nt.links.new(geo.outputs["Position"], em.inputs["Color"])
        nt.links.new(em.outputs["Emission"], out.inputs["Surface"])

    pos_rgba = _bake_pass("bake_pos", True, 0, _setup_pos, M2_DIR / "bake_pos.exr")

    # Bake 3: World/Object Normal
    def _setup_nrm(mat, _idx):
        nt = mat.node_tree
        geo = nt.nodes.new("ShaderNodeNewGeometry")
        em = nt.nodes.new("ShaderNodeEmission")
        out = nt.nodes.new("ShaderNodeOutputMaterial")
        nt.links.new(geo.outputs["Normal"], em.inputs["Color"])
        nt.links.new(em.outputs["Emission"], out.inputs["Surface"])

    nrm_rgba = _bake_pass("bake_nrm", True, 0, _setup_nrm, M2_DIR / "bake_nrm.exr")

    # Bake 4: Material Slot ID (exact un-dilated index in R)
    def _setup_matid(mat, idx):
        nt = mat.node_tree
        em = nt.nodes.new("ShaderNodeEmission")
        v = float(idx) / 31.0
        em.inputs["Color"].default_value = (v, v, v, 1.0)
        out = nt.nodes.new("ShaderNodeOutputMaterial")
        nt.links.new(em.outputs["Emission"], out.inputs["Surface"])

    scene.cycles.samples = 1
    scene.cycles.filter_width = 0.01
    matid_rgba = _bake_pass("bake_matid", True, 0, _setup_matid, M2_DIR / "bake_matid.exr")
    matid = np.clip(np.round(matid_rgba[..., 0] * 31.0), 0, len(mat_names) - 1).astype(np.int32)

    # Identify valid body UV texels (exclude eyes slots 8/9 and empty gutter)
    eye_indices = {i for i, mn in enumerate(mat_names) if EYE_MAT_SUBSTR in mn.lower()}
    valid_uv = (pos_rgba[..., 3] > 0.5) & (nrm_rgba[..., 3] > 0.5)
    for ei in eye_indices:
        valid_uv &= (matid != ei)

    # Split Nano turnaround & align each quadrant
    nano_full = _read_blender_image_top_down(nano_turn_path, as_float=True)[..., :3]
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
    n_len = np.sqrt(np.sum(N * N, axis=-1, keepdims=True) + 1e-8)
    N = N / n_len

    proj_acc = np.zeros((atlas_size, atlas_size, 3), dtype=np.float32)
    weight_acc = np.zeros((atlas_size, atlas_size), dtype=np.float32)
    ious = {}

    align_scale = 2
    for vname, vinfo in meta["views"].items():
        mask_arr = _read_blender_image_top_down(ORTHO_DIR / f"mask_{vname}.png", as_float=True)[..., 0] > 0.5
        mask_eroded = _erode_mask(mask_arr, iters=2)
        depth_arr = _read_blender_image_top_down(ORTHO_DIR / f"depth_{vname}.exr", as_float=True)[..., 0]
        aligned_rgb, iou = _align_nano_quadrant(quad_slices[vname], mask_arr, vinfo["fg_bbox"], vname, out_scale=align_scale)
        ious[vname] = iou
        _save_numpy_as_png_blender(np.clip(np.round(aligned_rgb * 255.0), 0, 255).astype(np.uint8), M2_DIR / f"aligned_{vname}.png")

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
        vis_depth = np.abs(dz - depth_arr[py_i, px_i]) < 0.025
        ndotv = np.sum(N * (-cfwd[None, None, :]), axis=-1)
        vis = valid_uv & in_bounds & vis_mask & vis_depth & (ndotv > 0.22)

        w = np.where(vis, np.power(np.maximum(ndotv - 0.18, 0.0), 4.0), 0.0)
        px_hi = np.clip(px * align_scale + 0.5 * (align_scale - 1), 0, hi_res - 2)
        py_hi = np.clip(py * align_scale + 0.5 * (align_scale - 1), 0, hi_res - 2)
        sampled = _bilinear_sample(aligned_rgb, px_hi, py_hi)
        proj_acc += sampled * w[..., None]
        weight_acc += w

    # Normalize projected pixels
    has_proj = weight_acc > 1e-4
    proj_rgb = np.where(has_proj[..., None], proj_acc / np.maximum(weight_acc[..., None], 1e-6), fallback_rgba[..., :3])

    # OkLab color-match fallback per material slot onto Nano projected regions so crevices blend seamlessly
    fb_matched = fallback_rgba[..., :3].copy()
    for midx in range(len(mat_names)):
        if midx in eye_indices:
            continue
        m_mask = valid_uv & (matid == midx)
        m_proj = m_mask & (weight_acc > 0.08)
        if np.sum(m_proj) >= 64:
            matched_slot = oklab_match_arrays(
                fb_matched,
                proj_rgb,
                src_mask=m_mask,
                ref_mask=m_proj,
                strength=0.65,
                keep_src_luma_frac=0.40,
            )
            fb_matched[m_mask] = matched_slot[m_mask]

    proj_blend = np.clip(weight_acc / 0.15, 0.0, 1.0)[..., None]
    final_bc = np.where(valid_uv[..., None], proj_blend * proj_rgb + (1.0 - proj_blend) * fb_matched, 0.0)

    # Dilate valid UV island borders by 16px so mipmaps never bleed black seams
    final_bc_dilated = _dilate_rgba(final_bc, valid_uv, iters=16)
    bc_u8 = np.clip(np.round(final_bc_dilated * 255.0), 0, 255).astype(np.uint8)
    bc_path = M2_DIR / "T_Jak_Hybrid_BC.png"
    _save_numpy_as_png_blender(bc_u8, bc_path)

    # Build per-material PBR bump, roughness, and metallic maps across UV_Atlas
    bump_map = np.full((atlas_size, atlas_size), 2.4, dtype=np.float32)
    rough_map = np.full((atlas_size, atlas_size), 0.78, dtype=np.float32)
    metal_map = np.zeros((atlas_size, atlas_size), dtype=np.float32)

    for midx, mname in enumerate(mat_names):
        tname = _mat_base_tex_name(mname)
        mm = (matid == midx) & valid_uv
        if not np.any(mm):
            continue
        if tname == "bam-dullwhite":
            bump_map[mm] = 1.2
            rough_map[mm] = 0.62
        elif tname == "e-white":
            bump_map[mm] = 0.8
            rough_map[mm] = 0.45
        elif tname == "bam-armor":
            bump_map[mm] = 2.4
            rough_map[mm] = 0.32
            metal_map[mm] = 0.80
        elif tname == "bam-target-16x16":
            bump_map[mm] = 1.6
            rough_map[mm] = 0.18
            metal_map[mm] = 0.15
        elif tname in ("bam-bignail", "bam-multinail"):
            bump_map[mm] = 1.4
            rough_map[mm] = 0.56
            metal_map[mm] = 0.0
        elif tname == "bam-leather-belt":
            bump_map[mm] = 2.6
            rough_map[mm] = 0.48
        elif tname == "bam-streak-hair-128x64":
            bump_map[mm] = 1.8
            rough_map[mm] = 0.56
        else:
            bump_map[mm] = 2.5
            rough_map[mm] = 0.82

    # Dilate parameter maps before computing normals/roughness so island borders are smooth
    bump_map = _dilate_rgba(bump_map[..., None], valid_uv, iters=8)[..., 0]
    rough_map = _dilate_rgba(rough_map[..., None], valid_uv, iters=8)[..., 0]
    metal_map = _dilate_rgba(metal_map[..., None], valid_uv, iters=8)[..., 0]

    nrm_arr, rgh_arr = bake_pbr_maps_numpy(final_bc_dilated, bump_map=bump_map, base_rough_map=rough_map, valid_mask=valid_uv)
    n_path = M2_DIR / "T_Jak_Hybrid_N.png"
    r_path = M2_DIR / "T_Jak_Hybrid_R.png"
    m_path = M2_DIR / "T_Jak_Hybrid_M.png"
    _save_numpy_as_png_blender(np.clip(np.round(nrm_arr * 255.0), 0, 255).astype(np.uint8), n_path)
    _save_numpy_as_png_blender(np.clip(np.round(rgh_arr * 255.0), 0, 255).astype(np.uint8), r_path)
    _save_numpy_as_png_blender(np.clip(np.round(metal_map * 255.0), 0, 255).astype(np.uint8), m_path)

    coverage = float(np.sum(has_proj & valid_uv)) / max(1.0, float(np.sum(valid_uv)))
    print(f"[project-hybrid] Projected UV coverage={coverage*100:.1f}%, alignment IoUs={ious}", flush=True)

    # Export non-destructive preview GLB preserving 83 bones, 14 morphs, UV0 + UV_Atlas, COLOR_0, and 13 material slots
    arm, jak_clean = _import_clean_jak()
    m_clean = jak_clean.data
    # Transfer UV_Atlas coordinates cleanly into fresh imported mesh (by matching loop order, since topology is identical!)
    # Better: generate the exact same UV_Atlas on jak_clean directly in Edit Mode
    if "UV_Atlas" in m_clean.uv_layers:
        m_clean.uv_layers.remove(m_clean.uv_layers["UV_Atlas"])
    uv_clean = m_clean.uv_layers.new(name="UV_Atlas")
    m_clean.uv_layers.active = uv_clean
    bpy.context.view_layer.objects.active = jak_clean
    bpy.ops.object.mode_set(mode="EDIT")
    bm2 = bmesh.from_edit_mesh(m_clean)
    bm2.faces.ensure_lookup_table()
    uv2_lay = bm2.loops.layers.uv["UV_Atlas"]
    c_mats = [(m.name if m else "") for m in m_clean.materials]
    for f in bm2.faces:
        mname = c_mats[f.material_index] if 0 <= f.material_index < len(c_mats) else ""
        is_eye = EYE_MAT_SUBSTR in mname.lower()
        f.select_set(not is_eye)
        if is_eye:
            for l in f.loops:
                l[uv2_lay].uv = (0.002, 0.002)
    bmesh.update_edit_mesh(m_clean)
    bpy.ops.uv.smart_project(angle_limit=math.radians(66.0), island_margin=0.015, area_weight=0.0, correct_aspect=True, scale_to_bounds=True)
    bpy.ops.object.mode_set(mode="OBJECT")
    m_clean.uv_layers.active = m_clean.uv_layers["UVMap"]

    bc_img = _load_blender_image(bc_path, "sRGB")
    n_img = _load_blender_image(n_path, "Non-Color")
    r_img = _load_blender_image(r_path, "Non-Color")
    m_img = _load_blender_image(m_path, "Non-Color")

    for mat in m_clean.materials:
        if mat is None or EYE_MAT_SUBSTR in mat.name.lower():
            continue
        nt = mat.node_tree
        nt.nodes.clear()
        out = nt.nodes.new("ShaderNodeOutputMaterial")
        bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
        nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])

        uv_n = nt.nodes.new("ShaderNodeUVMap")
        uv_n.uv_map = "UV_Atlas"

        t_bc = nt.nodes.new("ShaderNodeTexImage"); t_bc.image = bc_img
        t_n = nt.nodes.new("ShaderNodeTexImage"); t_n.image = n_img
        t_r = nt.nodes.new("ShaderNodeTexImage"); t_r.image = r_img
        t_m = nt.nodes.new("ShaderNodeTexImage"); t_m.image = m_img
        for tn in (t_bc, t_n, t_r, t_m):
            nt.links.new(uv_n.outputs["UV"], tn.inputs["Vector"])

        nmap = nt.nodes.new("ShaderNodeNormalMap")
        nmap.inputs["Strength"].default_value = 0.85
        nt.links.new(t_n.outputs["Color"], nmap.inputs["Color"])
        nt.links.new(nmap.outputs["Normal"], bsdf.inputs["Normal"])

        nt.links.new(t_bc.outputs["Color"], bsdf.inputs["Base Color"])
        nt.links.new(t_r.outputs["Color"], bsdf.inputs["Roughness"])
        nt.links.new(t_m.outputs["Color"], bsdf.inputs["Metallic"])

    out_glb = PIPE_DIR / "eichar_upgraded_hybrid_preview.glb"
    bpy.ops.object.select_all(action="SELECT")
    bpy.ops.export_scene.gltf(
        filepath=str(out_glb),
        export_format="GLB",
        use_selection=True,
        export_apply=False,
        export_skins=True,
        export_all_influences=False,
        export_morph=True,
        export_morph_normal=True,
        export_morph_tangent=False,
        export_materials="EXPORT",
        export_texcoords=True,
        export_normals=True,
        export_attributes=True,
        export_animations=False,
        export_yup=True,
    )
    print(f"[project-hybrid] Exported preview GLB: {out_glb}", flush=True)


# ---------------------------------------------------------------------------
# Stage 5: render-compare (Blender 5.3)
# ---------------------------------------------------------------------------

def _apply_eye_bsdf_shader(mat) -> None:
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
    bsdf.inputs["Roughness"].default_value = 0.15
    if "Specular IOR Level" in bsdf.inputs:
        bsdf.inputs["Specular IOR Level"].default_value = 0.6
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])
    if JAK_EYE_TEX.is_file():
        tex = nt.nodes.new("ShaderNodeTexImage")
        tex.image = _load_blender_image(JAK_EYE_TEX, "sRGB")
        tex.extension = "EXTEND"
        uv0_n = nt.nodes.new("ShaderNodeUVMap")
        uv0_n.uv_map = "UVMap"
        nt.links.new(uv0_n.outputs["UV"], tex.inputs["Vector"])
        nt.links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
    else:
        bsdf.inputs["Base Color"].default_value = (0.72, 0.72, 0.72, 1.0)


def _apply_jak_pbr_variant(jak, mode: str) -> None:
    """Configure a Jak mesh object's materials for 'og', 'method1', or 'method2' rendering."""
    import bpy

    if mode == "method2":
        bc_img = _load_blender_image(M2_DIR / "T_Jak_Hybrid_BC.png", "sRGB")
        n_img = _load_blender_image(M2_DIR / "T_Jak_Hybrid_N.png", "Non-Color")
        r_img = _load_blender_image(M2_DIR / "T_Jak_Hybrid_R.png", "Non-Color")
        m_img = _load_blender_image(M2_DIR / "T_Jak_Hybrid_M.png", "Non-Color")
        for mat in jak.data.materials:
            if mat is None:
                continue
            if EYE_MAT_SUBSTR in mat.name.lower():
                _apply_eye_bsdf_shader(mat)
                continue
            nt = mat.node_tree
            nt.nodes.clear()
            out = nt.nodes.new("ShaderNodeOutputMaterial")
            bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
            nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])
            uv_n = nt.nodes.new("ShaderNodeUVMap"); uv_n.uv_map = "UV_Atlas"
            t_bc = nt.nodes.new("ShaderNodeTexImage"); t_bc.image = bc_img
            t_n = nt.nodes.new("ShaderNodeTexImage"); t_n.image = n_img
            t_r = nt.nodes.new("ShaderNodeTexImage"); t_r.image = r_img
            t_m = nt.nodes.new("ShaderNodeTexImage"); t_m.image = m_img
            for tn in (t_bc, t_n, t_r, t_m):
                nt.links.new(uv_n.outputs["UV"], tn.inputs["Vector"])
            nmap = nt.nodes.new("ShaderNodeNormalMap"); nmap.inputs["Strength"].default_value = 0.85
            nt.links.new(t_n.outputs["Color"], nmap.inputs["Color"])
            nt.links.new(nmap.outputs["Normal"], bsdf.inputs["Normal"])
            nt.links.new(t_bc.outputs["Color"], bsdf.inputs["Base Color"])
            nt.links.new(t_r.outputs["Color"], bsdf.inputs["Roughness"])
            nt.links.new(t_m.outputs["Color"], bsdf.inputs["Metallic"])
        return

    # OG or Method 1: both use UV0 * clamp(Color * 2.2, 0.04, 1.55) into Principled BSDF
    for mat in jak.data.materials:
        if mat is None:
            continue
        if EYE_MAT_SUBSTR in mat.name.lower():
            _apply_eye_bsdf_shader(mat)
            continue
        tname = _mat_base_tex_name(mat.name)
        nt = mat.node_tree
        orig_imgs = [n.image for n in nt.nodes if n.type == "TEX_IMAGE" and n.image is not None]
        nt.nodes.clear()
        out = nt.nodes.new("ShaderNodeOutputMaterial")
        bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
        nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])

        attr = nt.nodes.new("ShaderNodeAttribute"); attr.attribute_name = "Color"
        sep = nt.nodes.new("ShaderNodeSeparateColor")
        nt.links.new(attr.outputs["Color"], sep.inputs["Color"])
        comb = nt.nodes.new("ShaderNodeCombineColor")
        for ch in ("Red", "Green", "Blue"):
            mul = nt.nodes.new("ShaderNodeMath"); mul.operation = "MULTIPLY"; mul.inputs[1].default_value = 2.2
            clmp = nt.nodes.new("ShaderNodeClamp"); clmp.inputs["Min"].default_value = 0.04; clmp.inputs["Max"].default_value = 1.55
            nt.links.new(sep.outputs[ch], mul.inputs[0])
            nt.links.new(mul.outputs["Value"], clmp.inputs["Value"])
            nt.links.new(clmp.outputs["Result"], comb.inputs[ch])

        bc_img = None
        if mode == "method1":
            sw_p = M1_DIR / f"{tname}.png"
            if sw_p.is_file():
                bc_img = _load_blender_image(sw_p, "sRGB")
        if bc_img is None and orig_imgs:
            bc_img = orig_imgs[0]

        if bc_img is not None:
            t_bc = nt.nodes.new("ShaderNodeTexImage"); t_bc.image = bc_img
            mix = nt.nodes.new("ShaderNodeMix"); mix.data_type = "RGBA"; mix.blend_type = "MULTIPLY"
            mix.inputs["Factor"].default_value = 1.0
            nt.links.new(t_bc.outputs["Color"], mix.inputs[6])
            nt.links.new(comb.outputs["Color"], mix.inputs[7])
            nt.links.new(mix.outputs[2], bsdf.inputs["Base Color"])
        else:
            nt.links.new(comb.outputs["Color"], bsdf.inputs["Base Color"])

        if mode == "method1" and (M1_DIR / f"{tname}_N.png").is_file():
            t_n = nt.nodes.new("ShaderNodeTexImage"); t_n.image = _load_blender_image(M1_DIR / f"{tname}_N.png", "Non-Color")
            t_r = nt.nodes.new("ShaderNodeTexImage"); t_r.image = _load_blender_image(M1_DIR / f"{tname}_R.png", "Non-Color")
            nmap = nt.nodes.new("ShaderNodeNormalMap"); nmap.inputs["Strength"].default_value = 0.85
            nt.links.new(t_n.outputs["Color"], nmap.inputs["Color"])
            nt.links.new(nmap.outputs["Normal"], bsdf.inputs["Normal"])
            nt.links.new(t_r.outputs["Color"], bsdf.inputs["Roughness"])
            if tname == "bam-armor":
                bsdf.inputs["Metallic"].default_value = 0.80
            elif tname == "bam-target-16x16":
                bsdf.inputs["Metallic"].default_value = 0.15
            else:
                bsdf.inputs["Metallic"].default_value = 0.0
        else:
            bsdf.inputs["Roughness"].default_value = 0.70
            bsdf.inputs["Metallic"].default_value = 0.0


def stage_render_compare() -> None:
    import bpy
    import bmesh
    from mathutils import Vector

    # Build scene directly from preview GLB so UV_Atlas is already embedded cleanly
    preview_glb = PIPE_DIR / "eichar_upgraded_hybrid_preview.glb"
    if not preview_glb.is_file():
        raise FileNotFoundError(f"Missing {preview_glb} — run project-hybrid first.")

    _arm, jak = _import_clean_jak(preview_glb)

    # Check if UV_Atlas exists; if glTF didn't name it UV_Atlas, alias second UV layer
    if "UV_Atlas" not in jak.data.uv_layers and len(jak.data.uv_layers) >= 2:
        jak.data.uv_layers[1].name = "UV_Atlas"

    fwd, center, _bmin, bmax, span = _detect_jak_forward_and_bbox(jak)
    scene = bpy.context.scene
    tile_w, tile_h = 640, 640
    _setup_cycles(scene, samples=32, res_x=tile_w, res_y=tile_h)
    scene.cycles.use_denoising = True
    scene.render.film_transparent = False

    # Studio 3-point lighting + neutral backdrop
    world = bpy.data.worlds.new("StudioWorld")
    scene.world = world
    world.use_nodes = True
    bg = world.node_tree.nodes.get("Background")
    if bg:
        bg.inputs["Color"].default_value = (0.08, 0.09, 0.11, 1.0)
        bg.inputs["Strength"].default_value = 0.85

    def _add_area(name, loc, target, energy, size, color=(1.0, 1.0, 1.0)):
        ld = bpy.data.lights.new(name, type="AREA")
        ld.energy = energy
        ld.size = size
        ld.color = color
        lo = bpy.data.objects.new(name, ld)
        scene.collection.objects.link(lo)
        lo.location = loc
        direction = (target - loc).normalized()
        lo.rotation_euler = direction.to_track_quat("-Z", "Y").to_euler()

    char_right = fwd.cross(Vector((0.0, 0.0, 1.0))).normalized()
    _add_area("Key", center + fwd * 3.5 + char_right * 2.2 + Vector((0, 0, 2.0)), center, 420.0, 2.8, (1.0, 0.97, 0.93))
    _add_area("Fill", center + fwd * 3.0 - char_right * 2.8 + Vector((0, 0, 0.8)), center, 160.0, 3.5, (0.85, 0.92, 1.0))
    _add_area("Rim", center - fwd * 3.2 + Vector((0, 0, 2.2)), center, 320.0, 2.5, (0.95, 0.98, 1.0))

    # 3 camera angles: Full Front, 3/4 Back-Side, Close-Up Face & Upper Torso
    cam_data = bpy.data.cameras.new("CompareCam")
    cam = bpy.data.objects.new("CompareCam", cam_data)
    scene.collection.objects.link(cam)
    scene.camera = cam

    head_target = center + Vector((0.0, 0.0, span.z * 0.24))
    cam_shots = [
        ("front", center + fwd * 3.6 + Vector((0, 0, 0.05)), center, 36.0),
        ("back34", center - fwd * 2.7 + char_right * 2.1 + Vector((0, 0, 0.35)), center, 36.0),
        ("closeup", head_target + fwd * 1.35 + char_right * 0.28 + Vector((0, 0, 0.08)), head_target, 48.0),
    ]

    variants = ["og", "method1", "method2"]
    grid = np.zeros((tile_h * len(cam_shots), tile_w * len(variants), 3), dtype=np.uint8)

    for col_idx, mode in enumerate(variants):
        # Reload fresh OG materials cleanly for 'og' and 'method1', or Method 2
        if mode in ("og", "method1"):
            _arm_t, jak_t = _import_clean_jak(SRC_GLB)
        else:
            _arm_t, jak_t = _import_clean_jak(preview_glb)
            if "UV_Atlas" not in jak_t.data.uv_layers and len(jak_t.data.uv_layers) >= 2:
                jak_t.data.uv_layers[1].name = "UV_Atlas"

        _apply_jak_pbr_variant(jak_t, mode)
        sc = bpy.context.scene
        _setup_cycles(sc, samples=32, res_x=tile_w, res_y=tile_h)
        sc.cycles.use_denoising = True
        w = bpy.data.worlds.new("StudioWorld")
        sc.world = w
        w.use_nodes = True
        bg_n = w.node_tree.nodes.get("Background")
        if bg_n:
            bg_n.inputs["Color"].default_value = (0.08, 0.09, 0.11, 1.0)
            bg_n.inputs["Strength"].default_value = 0.85

        for lname, lloc, ltgt, lenergy, lsize, lcol in (
            ("Key", center + fwd * 3.5 + char_right * 2.2 + Vector((0, 0, 2.0)), center, 420.0, 2.8, (1.0, 0.97, 0.93)),
            ("Fill", center + fwd * 3.0 - char_right * 2.8 + Vector((0, 0, 0.8)), center, 160.0, 3.5, (0.85, 0.92, 1.0)),
            ("Rim", center - fwd * 3.2 + Vector((0, 0, 2.2)), center, 320.0, 2.5, (0.95, 0.98, 1.0)),
        ):
            ld = bpy.data.lights.new(lname, type="AREA")
            ld.energy = lenergy; ld.size = lsize; ld.color = lcol
            lo = bpy.data.objects.new(lname, ld)
            sc.collection.objects.link(lo)
            lo.location = lloc
            lo.rotation_euler = (ltgt - lloc).normalized().to_track_quat("-Z", "Y").to_euler()

        cd = bpy.data.cameras.new("CompareCam")
        co = bpy.data.objects.new("CompareCam", cd)
        sc.collection.objects.link(co)
        sc.camera = co

        for row_idx, (shot_name, cloc, ctgt, lens) in enumerate(cam_shots):
            cd.lens = lens
            co.location = cloc
            co.rotation_euler = (ctgt - cloc).normalized().to_track_quat("-Z", "Y").to_euler()
            tmp = PIPE_DIR / f"_cmp_{mode}_{shot_name}.png"
            sc.render.image_settings.file_format = "PNG"
            sc.render.image_settings.color_mode = "RGB"
            sc.render.filepath = str(tmp)
            bpy.ops.render.render(write_still=True)
            tile_arr = _read_blender_image_top_down(tmp, as_float=False)[..., :3]
            tmp.unlink(missing_ok=True)
            grid[row_idx * tile_h : (row_idx + 1) * tile_h, col_idx * tile_w : (col_idx + 1) * tile_w] = tile_arr

    out_cmp = PIPE_DIR / "jak_3way_comparison.png"
    _save_numpy_as_png_blender(grid, out_cmp, is_rgba=False)
    print(f"[render-compare] Wrote {out_cmp} ({grid.shape[1]}x{grid.shape[0]}).", flush=True)


# ---------------------------------------------------------------------------
# Stage 6: verify-glb (System Python)
# ---------------------------------------------------------------------------

def stage_verify_glb() -> None:
    p = PIPE_DIR / "eichar_upgraded_hybrid_preview.glb"
    if not p.is_file():
        raise FileNotFoundError(f"Missing {p}")
    gltf, _ = _read_glb(p)
    skins = gltf.get("skins", [])
    joints = len(skins[0]["joints"]) if skins else 0
    mats = [m.get("name") for m in gltf.get("materials", [])]
    prims = gltf["meshes"][0]["primitives"]
    attrs = prims[0].get("attributes", {})
    morphs = len(prims[0].get("targets", []))
    eye_mats = [m for m in mats if EYE_MAT_SUBSTR in (m or "").lower()]
    print(
        f"[verify-glb] materials={len(mats)}, eye_slots={eye_mats}, joints={joints}, morph_targets={morphs}, attributes={list(attrs.keys())}",
        flush=True,
    )
    assert joints == 83, f"Expected 83 joints, got {joints}"
    assert morphs == 14, f"Expected 14 morph targets, got {morphs}"
    assert len(mats) == 13, f"Expected 13 materials, got {len(mats)}"
    assert "COLOR_0" in attrs, "Missing COLOR_0!"
    assert "TEXCOORD_0" in attrs and "TEXCOORD_1" in attrs, f"Expected TEXCOORD_0 + TEXCOORD_1, got {list(attrs.keys())}"
    print("[verify-glb] VERIFY_GLB_OK", flush=True)


def main() -> None:
    raw_argv = sys.argv[sys.argv.index("--") + 1 :] if "--" in sys.argv else sys.argv[1:]
    ap = argparse.ArgumentParser()
    ap.add_argument(
        "--stage",
        required=True,
        choices=("swatch-sheet", "slice-swatches", "ortho-input", "project-hybrid", "render-compare", "verify-glb"),
    )
    ap.add_argument("--nano-grid", default=str(PIPE_DIR / "01_swatch_grid_nano_3.png"))
    ap.add_argument("--nano-grid-wrap", default=str(PIPE_DIR / "01_swatch_grid_nano_2.png"))
    ap.add_argument("--nano-turn", default=str(PIPE_DIR / "02_ortho_turnaround_nano.png"))
    args = ap.parse_args(raw_argv)

    if args.stage == "swatch-sheet":
        stage_swatch_sheet()
    elif args.stage == "slice-swatches":
        stage_slice_swatches(Path(args.nano_grid), Path(args.nano_grid_wrap))
    elif args.stage == "ortho-input":
        stage_ortho_input()
    elif args.stage == "project-hybrid":
        stage_project_hybrid(Path(args.nano_turn))
    elif args.stage == "render-compare":
        stage_render_compare()
    elif args.stage == "verify-glb":
        stage_verify_glb()


if __name__ == "__main__":
    main()
