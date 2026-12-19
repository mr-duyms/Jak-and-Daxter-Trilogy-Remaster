"""Extract authentic PS2 iris textures from Jak X FR3 archives and composite
clean 512x512 HD eye PNGs under `JakHybridUE/RawAssets/Textures/Eyes/`.

Standalone companion to `tools/extract_trilogy_eyes.py` (reuses its FR3 reader and
eye compositor without modifying it). Read-only on `opengoal/out/jakx/fr3/*.fr3`.

Usage:
  python tools/extract_jakx_eyes.py
  python tools/extract_jakx_eyes.py --qa-sheet path/to/jakx_eyes_qa.png
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

REPO_ROOT = Path(__file__).resolve().parents[1]
TOOLS_DIR = REPO_ROOT / "tools"
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

import extract_trilogy_eyes as ete  # noqa: E402

FR3_DIR = REPO_ROOT / "opengoal" / "out" / "jakx" / "fr3"
OUT_DIR = REPO_ROOT / "JakHybridUE" / "RawAssets" / "Textures" / "Eyes"

# (out_filename, fr3_file, tex_name, mode, iris_frac, pupil_frac)
JAKX_EYE_SPECS: list[tuple[str, str, str, str, float, float]] = [
    ("gtblitz_eye.png", "gtbcred.fr3", "gt-blitz-eye", "standard", 0.56, 0.22),
    ("rayn_eye.png", "raycred.fr3", "rayn-eyes", "standard", 0.56, 0.22),
    ("razer_eye.png", "razcred.fr3", "razer-eye", "standard", 0.56, 0.22),
    ("thuga_eye.png", "thacred.fr3", "thug-a-eye", "standard", 0.56, 0.22),
    ("thugc_eye.png", "thccred.fr3", "thug-c-eye", "standard", 0.56, 0.22),
    ("ratchet_eye.png", "ratlev.fr3", "xratchet-lo-eye", "standard", 0.56, 0.22),
    ("osmo_eye.png", "osmlev.fr3", "osmo-lo-eyeiris", "standard", 0.56, 0.22),
    ("taryn_eye.png", "tarlev.fr3", "taryn-lo-eyes-iris", "standard", 0.56, 0.22),
    ("ximon_eye.png", "ximlev.fr3", "Ximon-lo_eyeiris", "standard", 0.56, 0.22),
    ("kaeden_eye.png", "kaelev.fr3", "kaeden-lo-eyemove", "standard", 0.56, 0.22),
]

# Optional alternates to display on QA sheet if present
ALT_CANDIDATES: list[tuple[str, str, str]] = [
    ("kaeden_still", "kaelev.fr3", "kaeden-lo-eyestill"),
    ("ratchet_still", "ratlev.fr3", "xratchet-lo-eye-still"),
    ("osmo_eye", "osmlev.fr3", "osmo-lo-eye"),
    ("ximon_eye", "ximlev.fr3", "Ximon-lo_eye"),
]


def _extract_all() -> tuple[list[tuple[str, np.ndarray, Image.Image]], list[tuple[str, np.ndarray]]]:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    needed_by_fr3: dict[str, set[str]] = {}
    for _out, fr3_name, tex_name, _mode, _ifrac, _pfrac in JAKX_EYE_SPECS:
        needed_by_fr3.setdefault(fr3_name, set()).add(tex_name)
    for _lbl, fr3_name, tex_name in ALT_CANDIDATES:
        needed_by_fr3.setdefault(fr3_name, set()).add(tex_name)

    cache: dict[str, dict[str, np.ndarray]] = {}
    for fr3_name, names in needed_by_fr3.items():
        fr3_path = FR3_DIR / fr3_name
        if not fr3_path.is_file():
            raise FileNotFoundError(f"Missing Jak X FR3: {fr3_path}")
        cache[fr3_name] = ete.read_fr3_textures(fr3_path, names)

    results: list[tuple[str, np.ndarray, Image.Image]] = []
    for out_name, fr3_name, tex_name, mode, iris_frac, pupil_frac in JAKX_EYE_SPECS:
        rgba = cache[fr3_name].get(tex_name)
        if rgba is None:
            raise KeyError(f"Texture {tex_name!r} not found in {fr3_name}")
        hd = ete.composite_from_ps2(rgba, mode, iris_frac, pupil_frac)
        out_path = OUT_DIR / out_name
        hd.save(out_path)
        print(f"[jakx-eyes] Wrote {out_path.name:18s} <- {fr3_name}:{tex_name} ({rgba.shape[1]}x{rgba.shape[0]}, mode={mode})", flush=True)
        results.append((out_name, rgba, hd))

    alts: list[tuple[str, np.ndarray]] = []
    for lbl, fr3_name, tex_name in ALT_CANDIDATES:
        rgba = cache[fr3_name].get(tex_name)
        if rgba is not None:
            alts.append((lbl, rgba))
    return results, alts


def _save_qa_sheet(
    results: list[tuple[str, np.ndarray, Image.Image]],
    alts: list[tuple[str, np.ndarray]],
    qa_path: Path,
) -> None:
    qa_path.parent.mkdir(parents=True, exist_ok=True)
    cell = 160
    pad = 24
    cols = 5
    rows = (len(results) + cols - 1) // cols
    alt_rows = 1 if alts else 0
    sheet = Image.new("RGB", (cols * (cell * 2 + 6), (rows + alt_rows) * (cell + pad)), (28, 30, 36))
    draw = ImageDraw.Draw(sheet)

    for i, (out_name, raw_rgba, hd_img) in enumerate(results):
        r, c = divmod(i, cols)
        x0 = c * (cell * 2 + 6)
        y0 = r * (cell + pad)
        raw_rgb = Image.fromarray(raw_rgba[..., :3], mode="RGB").resize((cell, cell), Image.Resampling.NEAREST)
        hd_thumb = hd_img.resize((cell, cell), Image.Resampling.LANCZOS)
        sheet.paste(raw_rgb, (x0, y0 + pad))
        sheet.paste(hd_thumb, (x0 + cell + 2, y0 + pad))
        draw.text((x0 + 6, y0 + 5), f"{out_name} (raw | 512)", fill=(245, 225, 130))

    if alts:
        y0 = rows * (cell + pad)
        for i, (lbl, raw_rgba) in enumerate(alts[:cols]):
            x0 = i * (cell * 2 + 6)
            raw_rgb = Image.fromarray(raw_rgba[..., :3], mode="RGB").resize((cell, cell), Image.Resampling.NEAREST)
            sheet.paste(raw_rgb, (x0, y0 + pad))
            draw.text((x0 + 6, y0 + 5), f"ALT: {lbl} ({raw_rgba.shape[1]}x{raw_rgba.shape[0]})", fill=(160, 220, 255))

    sheet.save(qa_path)
    print(f"[jakx-eyes] Saved QA sheet: {qa_path} ({sheet.size[0]}x{sheet.size[1]})", flush=True)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--qa-sheet", default=None)
    args = ap.parse_args()
    results, alts = _extract_all()
    if args.qa_sheet:
        _save_qa_sheet(results, alts, Path(args.qa_sheet))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
