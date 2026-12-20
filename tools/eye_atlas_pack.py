#!/usr/bin/env python3
"""
Pack all 52 character eye PNGs into one single square 8x8 atlas for Nano Banana Pro 3
upscaling, and slice the returned upscaled sheet cleanly back into individual eye PNGs
(with optional UE 5.9 re-import).

Usage:
  python tools/eye_atlas_pack.py --pack
  python tools/eye_atlas_pack.py --slice <upscaled.png> [--out-size 1024] [--inset 0] [--import-ue] [--dry-run <dir>]
"""

from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

REPO_ROOT = Path(__file__).resolve().parent.parent
TOOLS_DIR = REPO_ROOT / "tools"
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))
from texture_pack_paths import EYES_PACK_DIR

EYES_DIR = REPO_ROOT / "JakHybridUE" / "RawAssets" / "Textures" / "Eyes"
PACK_DIR = EYES_PACK_DIR
BACKUP_DIR = EYES_DIR / "_backup_pre_nano"

ATLAS_PATH = PACK_DIR / "ALL_EYES_FOR_NANO_BANANA.png"
LEGEND_PATH = PACK_DIR / "ALL_EYES_LABELED_REFERENCE.png"
MANIFEST_PATH = PACK_DIR / "ALL_EYES_GRID_MANIFEST.json"
PROMPTS_PATH = PACK_DIR / "PROMPTS_ALL_EYES.md"
PREVIEW_PATH = PACK_DIR / "ALL_EYES_SLICE_PREVIEW.png"

GRID_COLS = 8
GRID_ROWS = 8
CELL_SIZE = 512
PAD_COLOR = (128, 128, 128)


def _load_font(size: int) -> ImageFont.ImageFont:
    for cand in (
        r"C:\Windows\Fonts\consolab.ttf",
        r"C:\Windows\Fonts\arialbd.ttf",
        r"C:\Windows\Fonts\seguisb.ttf",
    ):
        if os.path.exists(cand):
            try:
                return ImageFont.truetype(cand, size=size)
            except OSError:
                pass
    return ImageFont.load_default()


def cmd_pack() -> int:
    if not EYES_DIR.is_dir():
        print(f"ERROR: Eyes directory not found: {EYES_DIR}", file=sys.stderr)
        return 1

    pngs = sorted(p for p in EYES_DIR.iterdir() if p.is_file() and p.suffix.lower() == ".png")
    capacity = GRID_COLS * GRID_ROWS
    if len(pngs) == 0:
        print(f"ERROR: No PNGs found in {EYES_DIR}", file=sys.stderr)
        return 1
    if len(pngs) > capacity:
        print(f"ERROR: {len(pngs)} PNGs exceed {GRID_COLS}x{GRID_ROWS}={capacity} grid slots", file=sys.stderr)
        return 1

    PACK_DIR.mkdir(parents=True, exist_ok=True)

    atlas_w = GRID_COLS * CELL_SIZE
    atlas_h = GRID_ROWS * CELL_SIZE
    atlas = Image.new("RGB", (atlas_w, atlas_h), PAD_COLOR)

    legend_cell = 256
    legend = Image.new("RGB", (GRID_COLS * legend_cell, GRID_ROWS * legend_cell), (48, 48, 52))
    draw = ImageDraw.Draw(legend)
    font = _load_font(15)
    font_sm = _load_font(12)

    cells = []
    for idx, src in enumerate(pngs):
        row = idx // GRID_COLS
        col = idx % GRID_COLS
        with Image.open(src) as im:
            rgb = im.convert("RGB")
            orig_w, orig_h = rgb.size
            if (orig_w, orig_h) != (CELL_SIZE, CELL_SIZE):
                rgb = rgb.resize((CELL_SIZE, CELL_SIZE), Image.Resampling.LANCZOS)
        x0 = col * CELL_SIZE
        y0 = row * CELL_SIZE
        atlas.paste(rgb, (x0, y0))

        lx0 = col * legend_cell
        ly0 = row * legend_cell
        thumb = rgb.resize((legend_cell, legend_cell), Image.Resampling.LANCZOS)
        legend.paste(thumb, (lx0, ly0))
        draw.rectangle([lx0, ly0, lx0 + legend_cell - 1, ly0 + legend_cell - 1], outline=(230, 190, 80), width=2)
        draw.rectangle([lx0 + 2, ly0 + 2, lx0 + legend_cell - 3, ly0 + 26], fill=(15, 15, 18))
        label = f"{idx:02d} {src.stem}"
        draw.text((lx0 + 7, ly0 + 6), label[:24], fill=(255, 225, 120), font=font)

        cells.append({
            "index": idx,
            "row": row,
            "col": col,
            "filename": src.name,
            "asset_name": src.stem,
            "orig_size": [orig_w, orig_h],
        })

    # Label the padding slots on the legend only (keep the actual atlas pure neutral grey)
    for idx in range(len(pngs), capacity):
        row = idx // GRID_COLS
        col = idx % GRID_COLS
        lx0 = col * legend_cell
        ly0 = row * legend_cell
        draw.rectangle([lx0, ly0, lx0 + legend_cell - 1, ly0 + legend_cell - 1], fill=(128, 128, 128), outline=(90, 90, 94), width=2)
        draw.text((lx0 + 28, ly0 + legend_cell // 2 - 8), f"PAD #{idx:02d} (KEEP GREY)", fill=(230, 230, 230), font=font_sm)

    atlas.save(ATLAS_PATH, format="PNG", compress_level=6)
    legend.save(LEGEND_PATH, format="PNG", compress_level=6)

    manifest = {
        "grid_cols": GRID_COLS,
        "grid_rows": GRID_ROWS,
        "cell_size": CELL_SIZE,
        "atlas_size": [atlas_w, atlas_h],
        "pad_color_rgb": list(PAD_COLOR),
        "filled_count": len(cells),
        "pad_count": capacity - len(cells),
        "source_dir": "JakHybridUE/RawAssets/Textures/Eyes",
        "ue_dest_dir": "/Game/Sandover/Textures/Eyes",
        "atlas_file": ATLAS_PATH.name,
        "legend_file": LEGEND_PATH.name,
        "cells": cells,
    }
    MANIFEST_PATH.write_text(json.dumps(manifest, indent=2), encoding="utf-8")

    # Build a clean, copy-paste prompt file for Nano Banana Pro 3
    name_lines = []
    for r in range(GRID_ROWS):
        row_items = []
        for c in range(GRID_COLS):
            idx = r * GRID_COLS + c
            if idx < len(cells):
                row_items.append(f"{idx:02d}:{cells[idx]['asset_name']}")
            else:
                row_items.append("GREY_PAD")
        name_lines.append(f"- Row {r + 1}: " + " | ".join(row_items))

    prompts_md = f"""# All-Eyes Nano Banana Pro 3 Upscale Pack

## Files
- **Upload this exact file to Nano Banana Pro 3:** `{ATLAS_PATH.name}` (`{atlas_w}x{atlas_h}`, pure 8x8 square grid, zero borders/text)
- **Human reference sheet (do NOT upload):** `{LEGEND_PATH.name}`
- **Grid manifest for slicing:** `{MANIFEST_PATH.name}`
- **Output resolution:** Request **4K (`4096x4096`)** or highest **1:1 square** resolution available.

---

## Copy-Paste Prompt (Nano Banana Pro 3)

```text
High-resolution 1:1 square texture atlas remaster of this exact 8x8 grid containing 52 stylized cartoon 3D video game character iris and eye textures plus 12 solid neutral medium-grey empty padding squares in the bottom-right corner.

STRICT LAYOUT RULES:
- Preserve the EXACT 8 columns by 8 rows grid geometry, exact square cell boundaries, exact eye center position, exact iris radius, and exact aspect ratio of every single cell.
- Do NOT crop, pad, rotate, merge, shift, reorder, zoom in, zoom out, or change the 1:1 square canvas.
- Do NOT add any grid lines, borders, gutters, dividers, frames, drop shadows, text, numbers, labels, or watermarks.
- Keep the last 12 solid medium-grey (#808080) padding squares in the bottom row and right half of row 7 completely flat and untouched.

VISUAL QUALITY UPGRADE (stylized animated feature film / modern 3D game PBR eye texture):
- Faithfully preserve every single character's exact iris hue, ring pattern, pupil shape, sclera tint, and artistic style from the corresponding input cell (do not change blue eyes to green, do not change glowing/dark/stylized eyes into generic human eyes).
- Replace low-resolution blurry pixels and compression artifacts with razor-sharp high-definition painted detail: crisp smooth sclera with very subtle curved shading near the outer edges, finely painted radial iris fibers and layered limbal ring contrast, razor-clean dark pupil edge, and a subtle clean stylized glossy catchlight where appropriate.
- Keep shading clean, centered, and UV-tile friendly (no baked eyelid shadows or perspective distortion) so each square maps cleanly onto a 3D eye sphere.
```

---

## Slot Index (Row-Major, 8x8)
{chr(10).join(name_lines)}

---

## After Nano Banana Finishes — Slice & Re-Import Command
Save the returned 1:1 PNG anywhere (for example `TextureUpgradePack/Shared/EyesUpgradePack/ALL_EYES_NANO_4K.png`) and run:

```powershell
python tools/eye_atlas_pack.py --slice TextureUpgradePack/Shared/EyesUpgradePack/ALL_EYES_NANO_4K.png --out-size 1024 --import-ue
```

Add `--dry-run <folder>` to test slicing without overwriting `RawAssets/Textures/Eyes/`.
Originals are automatically backed up once to `JakHybridUE/RawAssets/Textures/Eyes/_backup_pre_nano/`.
"""
    PROMPTS_PATH.write_text(prompts_md, encoding="utf-8")

    print(f"[PACK] Packed {len(cells)} eyes into 8x8 square atlas: {ATLAS_PATH} ({atlas_w}x{atlas_h})")
    print(f"[PACK] Padding cells (neutral #808080): {capacity - len(cells)}")
    print(f"[PACK] Labeled legend: {LEGEND_PATH}")
    print(f"[PACK] Manifest: {MANIFEST_PATH}")
    print(f"[PACK] Prompt guide: {PROMPTS_PATH}")
    return 0


def _write_ue_import_script(script_path: Path, src_dir: Path, ue_dest_dir: str, filenames: list[str]) -> None:
    payload = json.dumps({"src_dir": str(src_dir), "ue_dest_dir": ue_dest_dir, "filenames": filenames})
    code = f'''import json, os, unreal

cfg = json.loads(r"""{payload}""")
src_dir = cfg["src_dir"]
ue_dest = cfg["ue_dest_dir"]
filenames = cfg["filenames"]

asset_tools = unreal.AssetToolsHelpers.get_asset_tools()
tasks = []
for fn in filenames:
    stem = os.path.splitext(fn)[0]
    t = unreal.AssetImportTask()
    t.filename = os.path.join(src_dir, fn)
    t.destination_path = ue_dest
    t.destination_name = stem
    t.replace_existing = True
    t.replace_existing_settings = True
    t.automated = True
    t.save = True
    tasks.append(t)

asset_tools.import_asset_tasks(tasks)

for fn in filenames:
    stem = os.path.splitext(fn)[0]
    path = f"{{ue_dest}}/{{stem}}.{{stem}}"
    tex = unreal.EditorAssetLibrary.load_asset(path)
    if tex:
        tex.set_editor_property("srgb", True)
        tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_DEFAULT)
        tex.set_editor_property("lod_group", unreal.TextureGroup.TEXTUREGROUP_CHARACTER)
        unreal.EditorAssetLibrary.save_loaded_asset(tex)

print(f"[UE Eye Reimport] Imported and saved {{len(filenames)}} textures to {{ue_dest}}")
unreal.SystemLibrary.quit_editor()
'''
    script_path.write_text(code, encoding="utf-8")


def _build_before_after_preview(orig_dir: Path, new_dir: Path, cells: list[dict], out_path: Path) -> None:
    sample_names = [
        "01_jak_eye.png",
        "02_daxter_eye.png",
        "03_samos_eye.png",
        "04_keira_eye.png",
        "darkjak_eye.png",
        "lightjak_eye.png",
        "ashelin_eye.png",
        "torn_eye.png",
    ]
    available = [c["filename"] for c in cells]
    chosen = [n for n in sample_names if n in available][:8]
    if not chosen:
        chosen = available[:8]

    tile = 256
    pad = 8
    header = 34
    cols = 4
    rows = (len(chosen) + 1) // 2  # 2 columns of (before|after) pairs
    pair_w = tile * 2 + 4
    w = 2 * pair_w + 3 * pad
    h = rows * (tile + header + pad) + pad
    sheet = Image.new("RGB", (w, h), (22, 24, 30))
    draw = ImageDraw.Draw(sheet)
    font = _load_font(16)

    for i, fn in enumerate(chosen):
        pr = i // 2
        pc = i % 2
        x0 = pad + pc * (pair_w + pad)
        y0 = pad + pr * (tile + header + pad)
        draw.text((x0 + 4, y0 + 6), f"{fn}  (LEFT: Before | RIGHT: Sliced)", fill=(240, 210, 120), font=font)
        op = orig_dir / fn
        np_ = new_dir / fn
        if op.exists():
            with Image.open(op) as im:
                sheet.paste(im.convert("RGB").resize((tile, tile), Image.Resampling.LANCZOS), (x0, y0 + header))
        if np_.exists():
            with Image.open(np_) as im:
                sheet.paste(im.convert("RGB").resize((tile, tile), Image.Resampling.LANCZOS), (x0 + tile + 4, y0 + header))

    out_path.parent.mkdir(parents=True, exist_ok=True)
    sheet.save(out_path, format="PNG")
    print(f"[SLICE] Wrote before/after preview: {out_path}")


def cmd_slice(args: argparse.Namespace) -> int:
    src_sheet = Path(args.slice).resolve()
    if not src_sheet.is_file():
        print(f"ERROR: Input upscaled sheet not found: {src_sheet}", file=sys.stderr)
        return 1
    if not MANIFEST_PATH.is_file():
        print(f"ERROR: Manifest not found: {MANIFEST_PATH}. Run --pack first.", file=sys.stderr)
        return 1

    manifest = json.loads(MANIFEST_PATH.read_text(encoding="utf-8"))
    cols = int(manifest["grid_cols"])
    rows = int(manifest["grid_rows"])
    cells = manifest["cells"]
    ue_dest_dir = manifest["ue_dest_dir"]

    with Image.open(src_sheet) as im:
        sheet = im.convert("RGB")
    w, h = sheet.size
    ratio = w / float(h)
    expected_ratio = cols / float(rows)
    if abs(ratio - expected_ratio) > 0.02 * expected_ratio:
        print(
            f"ERROR: Sheet aspect ratio {w}x{h} ({ratio:.4f}) differs from expected {expected_ratio:.4f} by >2%. "
            "Check whether Nano Banana cropped or stretched the image.",
            file=sys.stderr,
        )
        return 2

    dry_run = bool(args.dry_run)
    out_dir = Path(args.dry_run).resolve() if dry_run else EYES_DIR
    out_dir.mkdir(parents=True, exist_ok=True)

    if not dry_run and not BACKUP_DIR.exists():
        BACKUP_DIR.mkdir(parents=True, exist_ok=True)
        for c in cells:
            orig = EYES_DIR / c["filename"]
            if orig.is_file():
                shutil.copy2(orig, BACKUP_DIR / c["filename"])
        print(f"[SLICE] Backed up {len(cells)} originals to {BACKUP_DIR}")

    cell_w_f = w / float(cols)
    cell_h_f = h / float(rows)
    inset = max(0, int(args.inset))

    out_size = int(args.out_size) if args.out_size else (1024 if max(cell_w_f, cell_h_f) >= 512 and w >= 4096 else int(round(cell_w_f)))
    out_size = max(128, out_size)

    filenames = []
    for c in cells:
        r = int(c["row"])
        co = int(c["col"])
        x0 = int(round(co * cell_w_f)) + inset
        y0 = int(round(r * cell_h_f)) + inset
        x1 = int(round((co + 1) * cell_w_f)) - inset
        y1 = int(round((r + 1) * cell_h_f)) - inset
        crop = sheet.crop((x0, y0, x1, y1))
        if crop.size != (out_size, out_size):
            crop = crop.resize((out_size, out_size), Image.Resampling.LANCZOS)
        fn = c["filename"]
        crop.save(out_dir / fn, format="PNG", compress_level=6)
        filenames.append(fn)

    print(f"[SLICE] Sliced {len(filenames)} eyes from {src_sheet.name} ({w}x{h}) -> {out_dir} ({out_size}x{out_size}, inset={inset})")

    orig_compare_dir = BACKUP_DIR if (not dry_run and BACKUP_DIR.exists()) else EYES_DIR
    preview_out = (out_dir / "_slice_preview.png") if dry_run else PREVIEW_PATH
    _build_before_after_preview(orig_compare_dir, out_dir, cells, preview_out)

    if args.import_ue and not dry_run:
        ue_env = os.environ.get("UE5_EDITOR_EXE", "").strip()
        ue_exe = Path(ue_env) if ue_env else Path(shutil.which("UnrealEditor.exe") or "")
        if not ue_exe.is_file():
            for cand in (
                Path(os.environ.get("ProgramFiles", r"C:\Program Files")) / "Epic Games" / "UE_5.9" / "Engine" / "Binaries" / "Win64" / "UnrealEditor.exe",
                Path.home() / "Epic Games" / "UE_5.9" / "Engine" / "Binaries" / "Win64" / "UnrealEditor.exe",
            ):
                if cand.is_file():
                    ue_exe = cand
                    break
        uproject = REPO_ROOT / "JakHybridUE" / "JakHybridUE.uproject"
        if not ue_exe.is_file():
            print("ERROR: UnrealEditor.exe not found (set UE5_EDITOR_EXE env var).", file=sys.stderr)
            return 3
        script_path = PACK_DIR / "_tmp_reimport_eyes_ue.py"
        _write_ue_import_script(script_path, out_dir, ue_dest_dir, filenames)
        print(f"[SLICE] Launching UnrealEditor to re-import {len(filenames)} textures into {ue_dest_dir}...")
        cmd = [str(ue_exe), str(uproject), f"-ExecutePythonScript={script_path}", "-nosplash", "-nop4"]
        res = subprocess.run(cmd, check=False)
        if res.returncode != 0:
            print(f"ERROR: UE import exited with code {res.returncode}", file=sys.stderr)
            return res.returncode
        print("[SLICE] UE 5.9 re-import complete.")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description="Pack/slice all Jak trilogy eye textures for Nano Banana Pro 3.")
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--pack", action="store_true", help="Pack all eye PNGs into one 8x8 square atlas + legend + prompt.")
    mode.add_argument("--slice", metavar="UPSCALED_PNG", help="Slice an upscaled 8x8 sheet back into individual eye PNGs.")
    parser.add_argument("--out-size", type=int, default=0, help="Output pixel size per sliced eye (default: auto 512/1024).")
    parser.add_argument("--inset", type=int, default=0, help="Optional pixels to trim per cell edge to avoid seam bleed.")
    parser.add_argument("--dry-run", metavar="OUT_DIR", help="Write sliced PNGs to OUT_DIR instead of overwriting RawAssets.")
    parser.add_argument("--import-ue", action="store_true", help="Re-import sliced PNGs into UE 5.9 /Game/Sandover/Textures/Eyes.")
    args = parser.parse_args()

    if args.pack:
        return cmd_pack()
    return cmd_slice(args)


if __name__ == "__main__":
    raise SystemExit(main())
