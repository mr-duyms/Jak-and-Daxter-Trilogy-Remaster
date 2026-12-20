"""Build JakTextureTool/ in repo root for reimagining Upgraded OG Jak textures.

Reads eichar_upgraded_ue.glb / eichar-lod0.glb (exact UV layout & 11 non-eye textures) and
jak_v3_ue.glb (user's high-poly V3 Jak model as visual reference).

Outputs:
  JakTextureTool/01_Original_Jak_Textures/*.png + manifest.json
  JakTextureTool/02_UV_Guides/*_UV.png
  JakTextureTool/03_Reference_Jak_V3/jak_v3_basecolor.png + jak_v3_turnaround_sheet.png
  JakTextureTool/04_Put_Reimagined_Textures_Here/*.png
  JakTextureTool/Apply_Jak_Textures.cmd
  JakTextureTool/README_Jak_Texture_Tool.txt
"""
from __future__ import annotations

import argparse
import io
import json
import math
import os
import shutil
import struct
import subprocess
import sys
from pathlib import Path

try:
    import bpy  # type: ignore
except ImportError:
    bpy = None

try:
    from PIL import Image, ImageDraw
except ImportError:
    Image = None
    ImageDraw = None

BLENDER_EXE = Path(r"C:\Program Files\Blender Foundation\Blender 5.3\blender.exe")

import sys
REPO_ROOT = Path(__file__).resolve().parents[1]
TOOLS_DIR = REPO_ROOT / "tools"
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))
from texture_pack_paths import JAK1_OUTFIT_TOOL_DIR

TOOL_DIR = JAK1_OUTFIT_TOOL_DIR
EICHAR_UPGRADED = REPO_ROOT / "JakHybridUE" / "RawAssets" / "Characters" / "eichar_upgraded_ue.glb"
def _resolve_eichar_dec() -> Path:
    candidates: list[Path] = []
    ss_path = REPO_ROOT / "setup_settings.json"
    if ss_path.is_file():
        try:
            cfg = json.loads(ss_path.read_text(encoding="utf-8"))
            val = cfg.get("jak1_data_root", "")
            if val:
                candidates.append(Path(val) / "decompiler_out" / "jak1" / "levels" / "common" / "eichar-lod0.glb")
        except Exception:
            pass
    candidates.extend([
        REPO_ROOT / "gamedata" / "jak1" / "data" / "decompiler_out" / "jak1" / "levels" / "common" / "eichar-lod0.glb",
        REPO_ROOT / "opengoal" / "decompiler_out" / "jak1" / "levels" / "common" / "eichar-lod0.glb",
    ])
    for c in candidates:
        if c.is_file():
            return c
    return candidates[0]


EICHAR_DEC = _resolve_eichar_dec()
JAK_V3 = REPO_ROOT / "JakHybridUE" / "RawAssets" / "Characters" / "jak_v3_ue.glb"

TEX_SIZE = 1024

MAT_DESCRIPTIONS = {
    "bam-dullwhite": "Skin / face / hands / neck (pale cream skin base + vertex color shading)",
    "bam-leather-belt": "Leather belts, boots, gloves, straps, goggles rim",
    "e-white": "Teeth / inner mouth / bright highlights",
    "bam-cotton-pants": "Trousers / lower tunic fabric",
    "bam-coat-wrinkles": "Blue/teal tunic / vest & coat fabric folds",
    "bam-cotton-wrap": "Orange-tan neck scarf & arm/ankle wraps",
    "bam-bignail": "Metal rivet / large buckle stud",
    "bam-multinail": "Small metal studs / strap rivets",
    "bam-target-16x16": "Baggy/goggle badge / tunic accent detail",
    "bam-armor": "Shoulder pauldrons, bracers & metallic trim",
    "bam-streak-hair-128x64": "Spiky blonde-green hair strands",
}

SKIP_TEXTURES = {
    "programmer_eye_left",
    "programmer_eye_right",
    "pal-environment-front",
    "bam-eyelight",
    "bam-hairhilite",
}


def _read_glb(path: Path) -> tuple[dict, bytes]:
    data = path.read_bytes()
    clen, _ = struct.unpack_from("<II", data, 12)
    gltf = json.loads(data[20 : 20 + clen])
    bin_off = 20 + clen + 8
    return gltf, data[bin_off:]


def extract_glb_textures(glb_path: Path, out_dir: Path, keep_names: set[str] | None = None) -> dict[str, Path]:
    out_dir.mkdir(parents=True, exist_ok=True)
    gltf, bin_data = _read_glb(glb_path)
    bvs = gltf.get("bufferViews", [])
    written: dict[str, Path] = {}
    for im in gltf.get("images", []):
        nm = im.get("name", "")
        if not nm:
            continue
        if nm in SKIP_TEXTURES or nm.endswith("-envmap-strength"):
            continue
        if keep_names is not None and nm not in keep_names:
            continue
        bv_idx = im.get("bufferView")
        if bv_idx is None:
            continue
        bv = bvs[bv_idx]
        off = bv.get("byteOffset", 0)
        ln = bv["byteLength"]
        img_bytes = bin_data[off : off + ln]
        pil = Image.open(io.BytesIO(img_bytes)).convert("RGBA")
        up = pil.resize((TEX_SIZE, TEX_SIZE), Image.Resampling.LANCZOS)
        out_p = out_dir / f"{nm}.png"
        up.save(out_p)
        written[nm] = out_p
    return written


def extract_uv_polys_blender(glb_path: Path, uv_json_path: Path) -> None:
    uv_json_path.parent.mkdir(parents=True, exist_ok=True)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=str(glb_path))

    mesh_objs = [o for o in bpy.data.objects if o.type == "MESH" and len(o.data.vertices) > 100]
    if not mesh_objs:
        uv_json_path.write_text("{}", encoding="utf-8")
        return
    obj = mesh_objs[0]
    mesh = obj.data
    uv_layer = mesh.uv_layers[0].data
    mat_names = [(m.name if m else "") for m in mesh.materials]

    polys_by_tex: dict[str, list] = {}
    for poly in mesh.polygons:
        mname = mat_names[poly.material_index] if 0 <= poly.material_index < len(mat_names) else ""
        tkey = mname[:-7] if mname.endswith("-envmap") else mname
        if tkey in MAT_DESCRIPTIONS:
            pts = []
            for li in poly.loop_indices:
                u, v = uv_layer[li].uv
                pts.append([round(float(u), 5), round(float(v), 5)])
            polys_by_tex.setdefault(tkey, []).append(pts)
    uv_json_path.write_text(json.dumps(polys_by_tex), encoding="utf-8")


def render_uv_guides_pil(uv_json_path: Path, tex_dir: Path, uv_dir: Path) -> None:
    uv_dir.mkdir(parents=True, exist_ok=True)
    if not uv_json_path.exists():
        return
    polys_by_tex = json.loads(uv_json_path.read_text(encoding="utf-8"))
    for tkey, polys in polys_by_tex.items():
        base_png = tex_dir / f"{tkey}.png"
        if base_png.exists():
            canvas = Image.open(base_png).convert("RGBA")
        else:
            canvas = Image.new("RGBA", (TEX_SIZE, TEX_SIZE), (24, 24, 28, 255))
        overlay = Image.new("RGBA", (TEX_SIZE, TEX_SIZE), (0, 0, 0, 0))
        draw = ImageDraw.Draw(overlay)
        for poly_pts in polys:
            pts = []
            for u, v in poly_pts:
                px = (u % 1.0) * (TEX_SIZE - 1) if abs(u) > 1.001 else max(0.0, min(1.0, u)) * (TEX_SIZE - 1)
                py = (1.0 - ((v % 1.0) if abs(v) > 1.001 else max(0.0, min(1.0, v)))) * (TEX_SIZE - 1)
                pts.append((px, py))
            if len(pts) >= 3:
                for i in range(len(pts)):
                    a = pts[i]
                    b = pts[(i + 1) % len(pts)]
                    if math.hypot(b[0] - a[0], b[1] - a[1]) < TEX_SIZE * 0.45:
                        draw.line([a, b], fill=(0, 255, 220, 175), width=2)
        combined = Image.alpha_composite(canvas, overlay)
        combined.save(uv_dir / f"{tkey}_UV.png")
    uv_json_path.unlink(missing_ok=True)


def render_v3_views_blender(v3_glb: Path, out_dir: Path) -> None:
    out_dir.mkdir(parents=True, exist_ok=True)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=str(v3_glb))
    scene = bpy.context.scene
    scene.render.engine = "BLENDER_WORKBENCH"
    scene.render.resolution_x = 640
    scene.render.resolution_y = 900
    scene.display.shading.light = "STUDIO"
    scene.display.shading.color_type = "TEXTURE"

    cam_data = bpy.data.cameras.new("RefCam")
    cam = bpy.data.objects.new("RefCam", cam_data)
    scene.collection.objects.link(cam)
    scene.camera = cam

    views = [
        ("front", (0.0, -3.2, 1.48), (math.radians(90), 0.0, 0.0)),
        ("side", (3.2, 0.0, 1.48), (math.radians(90), 0.0, math.radians(90))),
        ("back", (0.0, 3.2, 1.48), (math.radians(90), 0.0, math.radians(180))),
    ]
    for tag, loc, rot in views:
        cam.location = loc
        cam.rotation_euler = rot
        tmp = out_dir / f"_tmp_{tag}.png"
        scene.render.filepath = str(tmp)
        bpy.ops.render.render(write_still=True)


def render_v3_reference_pil(v3_glb: Path, out_dir: Path) -> None:
    out_dir.mkdir(parents=True, exist_ok=True)
    gltf, bin_data = _read_glb(v3_glb)
    bvs = gltf.get("bufferViews", [])
    for im in gltf.get("images", []):
        nm = (im.get("name") or "").lower()
        bv_idx = im.get("bufferView")
        if bv_idx is None:
            continue
        bv = bvs[bv_idx]
        raw = bin_data[bv.get("byteOffset", 0) : bv.get("byteOffset", 0) + bv["byteLength"]]
        if "basecolor" in nm:
            Image.open(io.BytesIO(raw)).convert("RGBA").save(out_dir / "jak_v3_basecolor.png")
        elif "normal" in nm:
            Image.open(io.BytesIO(raw)).convert("RGB").save(out_dir / "jak_v3_normal.png")
        elif "rm" in nm:
            Image.open(io.BytesIO(raw)).convert("RGB").save(out_dir / "jak_v3_roughness_metallic.png")

    tiles = []
    for tag in ("front", "side", "back"):
        tmp = out_dir / f"_tmp_{tag}.png"
        if tmp.exists():
            tiles.append(Image.open(tmp).convert("RGBA"))
            tmp.unlink(missing_ok=True)
    if tiles:
        sheet = Image.new("RGBA", (640 * len(tiles), 900), (24, 28, 34, 255))
        for i, t in enumerate(tiles):
            sheet.paste(t, (i * 640, 0))
        sheet.save(out_dir / "jak_v3_turnaround_sheet.png")


def run_blender_phase() -> None:
    d_uv = TOOL_DIR / "02_UV_Guides"
    d_ref = TOOL_DIR / "03_Reference_Jak_V3"
    src_glb = EICHAR_UPGRADED if EICHAR_UPGRADED.exists() else EICHAR_DEC
    extract_uv_polys_blender(src_glb, d_uv / "_uv_polys.json")
    if JAK_V3.exists():
        render_v3_views_blender(JAK_V3, d_ref)


def run_pil_phase() -> None:
    d_orig = TOOL_DIR / "01_Original_Jak_Textures"
    d_uv = TOOL_DIR / "02_UV_Guides"
    d_ref = TOOL_DIR / "03_Reference_Jak_V3"
    d_edit = TOOL_DIR / "04_Put_Reimagined_Textures_Here"

    src_glb = EICHAR_UPGRADED if EICHAR_UPGRADED.exists() else EICHAR_DEC
    keep = set(MAT_DESCRIPTIONS.keys())
    written = extract_glb_textures(src_glb, d_orig, keep_names=keep)

    d_edit.mkdir(parents=True, exist_ok=True)
    for nm, src_p in written.items():
        dst_p = d_edit / src_p.name
        if not dst_p.exists():
            shutil.copy2(src_p, dst_p)

    manifest = {
        "target_skeletal_mesh": "/Game/Characters/Jak/eichar_upgraded_ue/SkeletalMeshes/eichar-lod0",
        "materials_dir": "/Game/Characters/Jak/eichar_upgraded_ue/Materials",
        "textures": {
            nm: {
                "file": f"{nm}.png",
                "material_slot": (f"{nm}-envmap" if nm in ("bam-target-16x16", "bam-armor", "bam-streak-hair-128x64") else nm),
                "description": MAT_DESCRIPTIONS.get(nm, ""),
            }
            for nm in sorted(written.keys())
        },
    }
    (d_orig / "manifest.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")

    render_uv_guides_pil(d_uv / "_uv_polys.json", d_orig, d_uv)
    if JAK_V3.exists():
        render_v3_reference_pil(JAK_V3, d_ref)

    print(f"[build_jak_texture_tool] Built {TOOL_DIR} with {len(written)} Jak textures.", flush=True)


def main() -> None:
    raw_argv = sys.argv[sys.argv.index("--") + 1 :] if "--" in sys.argv else sys.argv[1:]
    ap = argparse.ArgumentParser()
    ap.add_argument("--phase", choices=("all", "blender", "pil"), default="all")
    args = ap.parse_args(raw_argv)

    if args.phase == "blender":
        assert bpy is not None
        run_blender_phase()
        return
    if args.phase == "pil":
        assert Image is not None
        run_pil_phase()
        return

    if bpy is not None:
        run_blender_phase()
        if Image is not None:
            run_pil_phase()
        else:
            subprocess.run(["python", __file__, "--phase", "pil"], check=True)
    else:
        subprocess.run([str(BLENDER_EXE), "--background", "--python", __file__, "--", "--phase", "blender"], check=True)
        run_pil_phase()


if __name__ == "__main__":
    main()
