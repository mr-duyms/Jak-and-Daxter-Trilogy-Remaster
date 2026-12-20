"""Extract authentic PS2 iris textures from Jak II & Jak 3 FR3 archives and composite
clean 512x512 HD eye PNGs under `JakHybridUE/RawAssets/Textures/Eyes/`.

Matches the UV framing and visual polish of the existing Jak 1 eye assets
(`01_jak_eye.png`, `02_daxter_eye.png`, `04_keira_eye.png`) so `programmer_eye_left/right`
slots frame the iris cleanly on every Jak II and Jak 3 character turnaround and UE5 mesh.

Read-only with respect to `opengoal/out/jak{2,3}/fr3/*.fr3`.

Usage:
  python tools/extract_trilogy_eyes.py
  python tools/extract_trilogy_eyes.py --qa-sheet path/to/verify_trilogy_eyes_sheet.png
"""
from __future__ import annotations

import argparse
import struct
from pathlib import Path

import numpy as np
import zstandard as zstd
from PIL import Image, ImageDraw, ImageFilter

REPO_ROOT = Path(__file__).resolve().parents[1]
FR3_ROOT = REPO_ROOT / "opengoal" / "out"
OUT_DIR = REPO_ROOT / "JakHybridUE" / "RawAssets" / "Textures" / "Eyes"
SIZE = 512


# Each entry: (out_filename, game, fr3_file, tex_name, mode, iris_frac, pupil_frac)
# mode: "standard" | "lurker" | "cloudy" | "blind" | "synth"
FR3_EYE_SPECS: list[tuple[str, str, str, str, str, float, float]] = [
    ("ashelin_eye.png", "jak2", "atollext.fr3", "ashelin-eye", "standard", 0.56, 0.22),
    ("torn_eye.png", "jak2", "lthrnout.fr3", "torn-eye", "standard", 0.56, 0.22),
    ("kor_eye.png", "jak2", "consiteb.fr3", "kor-eye", "standard", 0.56, 0.22),
    ("krew_eye_left.png", "jak2", "casboss.fr3", "krew-lfteye", "standard", 0.56, 0.22),
    ("krew_eye_right.png", "jak2", "casboss.fr3", "krew-rteye", "cloudy", 0.56, 0.18),
    ("baron_eye.png", "jak2", "consite.fr3", "baron-eye", "standard", 0.56, 0.22),
    ("errol_eye.png", "jak2", "introcst.fr3", "errol-eye", "standard", 0.56, 0.22),
    ("sig_eye.png", "jak2", "atollext.fr3", "sig-eye", "standard", 0.56, 0.22),
    ("tess_eye.png", "jak2", "lerltess.fr3", "tess-eye", "standard", 0.56, 0.22),
    ("brutter_eye.png", "jak2", "lsmysbrt.fr3", "brut-eye", "lurker", 0.58, 0.23),
    ("onin_eye.png", "jak2", "onintent.fr3", "onin-eye", "blind", 0.50, 0.0),
    ("kid_eye.png", "jak2", "ctykora.fr3", "kid-eye", "standard", 0.56, 0.22),
    ("crocadog_eye.png", "jak2", "lhipout.fr3", "crocadog-eye", "standard", 0.58, 0.24),
    ("king_eye.png", "jak3", "arenacst.fr3", "king-iris", "standard", 0.56, 0.22),
    ("kleever_eye.png", "jak3", "desliz.fr3", "klever-eye", "standard", 0.56, 0.22),
    ("seem_eye.png", "jak3", "arenacst.fr3", "seem-eye", "standard", 0.56, 0.22),
    ("veger_eye.png", "jak3", "freecast.fr3", "veger-iris", "standard", 0.56, 0.22),
    ("jinx_eye.png", "jak3", "gridcst.fr3", "jinx-iris", "standard", 0.56, 0.22),
]

SYNTH_EYE_SPECS: dict[str, dict] = {
    "pecker_eye.png": {
        "sclera_rgb": (244, 240, 230),
        "iris_inner": (252, 211, 77),
        "iris_outer": (217, 119, 6),
        "limbal_rgb": (58, 28, 6),
        "iris_frac": 0.54,
        "pupil_frac": 0.22,
        "pupil_rgb": (8, 8, 10),
        "pupil_alpha": 1.0,
    },
    "darkjak_eye.png": {
        "sclera_rgb": (20, 13, 30),
        "iris_inner": (233, 213, 255),
        "iris_outer": (147, 51, 234),
        "limbal_rgb": (40, 10, 68),
        "iris_frac": 0.56,
        "pupil_frac": 0.22,
        "pupil_rgb": (10, 4, 18),
        "pupil_alpha": 0.96,
    },
    "lightjak_eye.png": {
        "sclera_rgb": (240, 249, 255),
        "iris_inner": (224, 247, 255),
        "iris_outer": (96, 195, 248),
        "limbal_rgb": (42, 118, 168),
        "iris_frac": 0.56,
        "pupil_frac": 0.16,
        "pupil_rgb": (205, 242, 255),
        "pupil_alpha": 0.65,
    },
}


def read_fr3_textures(fr3_path: Path, wanted: set[str]) -> dict[str, np.ndarray]:
    raw = fr3_path.read_bytes()
    dsize = struct.unpack_from("<Q", raw, 0)[0]
    buf = zstd.ZstdDecompressor().decompress(raw[8:], max_output_size=dsize)
    off = 2  # u16 version
    slen = struct.unpack_from("<Q", buf, off)[0]
    off += 8 + slen
    ntex = struct.unpack_from("<Q", buf, off)[0]
    off += 8
    out: dict[str, np.ndarray] = {}
    for _ in range(ntex):
        w, h, _combo_id = struct.unpack_from("<HHI", buf, off)
        off += 8
        dlen = struct.unpack_from("<Q", buf, off)[0]
        off += 8
        data_off = off
        off += dlen * 4
        nlen = struct.unpack_from("<Q", buf, off)[0]
        off += 8
        dname = buf[off : off + nlen].decode("utf-8", "ignore")
        off += nlen
        tlen = struct.unpack_from("<Q", buf, off)[0]
        off += 8
        off += tlen + 1  # tpage_name + bool load_to_pool
        if dname in wanted and dname not in out:
            arr = np.frombuffer(buf, dtype=np.uint8, count=dlen * 4, offset=data_off).reshape((h, w, 4))
            out[dname] = arr.copy()
    return out


def _radial_coords(size: int) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    yy, xx = np.mgrid[0:size, 0:size].astype(np.float32)
    cx = (size - 1) * 0.5
    cy = (size - 1) * 0.5
    dx = xx - cx
    dy = yy - cy
    rr = np.sqrt(dx * dx + dy * dy)
    ang = np.arctan2(dy, dx)
    return rr, ang, np.stack([dx, dy], axis=-1)


def _smoothstep(edge0: float, edge1: float, x: np.ndarray) -> np.ndarray:
    t = np.clip((x - edge0) / max(edge1 - edge0, 1e-6), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def _fiber_modulation(ang: np.ndarray, rr_norm: np.ndarray) -> np.ndarray:
    # Subtle painterly radial iris striations mimicking 04_keira_eye.png
    f1 = np.sin(ang * 28.0 + 0.4) * 0.45
    f2 = np.sin(ang * 53.0 - 1.1) * 0.35
    f3 = np.sin(ang * 97.0 + 2.3) * 0.20
    # Fade fibers slightly near pupil and outer limbus
    env = _smoothstep(0.30, 0.50, rr_norm) * (1.0 - _smoothstep(0.84, 1.0, rr_norm))
    return 1.0 + 0.13 * (f1 + f2 + f3) * env


def _add_catchlights(img_f: np.ndarray, soft: bool = False) -> np.ndarray:
    canvas = Image.fromarray(np.clip(np.round(img_f), 0, 255).astype(np.uint8), mode="RGB")
    overlay = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
    draw = ImageDraw.Draw(overlay)
    if soft:
        draw.ellipse([190, 186, 232, 228], fill=(255, 255, 255, 165))
        draw.ellipse([278, 282, 298, 302], fill=(240, 246, 255, 110))
        overlay = overlay.filter(ImageFilter.GaussianBlur(radius=3.5))
    else:
        draw.ellipse([186, 182, 234, 230], fill=(252, 252, 255, 250))
        draw.ellipse([278, 282, 298, 302], fill=(235, 240, 248, 215))
        overlay = overlay.filter(ImageFilter.GaussianBlur(radius=0.8))
    return np.array(Image.alpha_composite(canvas.convert("RGBA"), overlay).convert("RGB"), dtype=np.float32)


def _sclera_canvas(base_rgb: np.ndarray, rr: np.ndarray) -> np.ndarray:
    rr_edge = rr / (SIZE * 0.5)
    # Soft ambient spherical vignette matching 01_jak_eye.png / 04_keira_eye.png
    vig = 1.0 - 0.14 * np.clip(rr_edge, 0.0, 1.35) ** 1.7
    return np.clip(base_rgb[None, None, :] * vig[..., None], 0.0, 255.0)


def composite_from_ps2(
    rgba_ps2: np.ndarray,
    mode: str,
    iris_frac: float,
    pupil_frac: float,
) -> Image.Image:
    rgb = rgba_ps2[..., :3].astype(np.float32)
    h, w, _ = rgb.shape
    corners = np.stack([rgb[0, 0], rgb[0, -1], rgb[-1, 0], rgb[-1, -1]], axis=0)
    corner_med = np.median(corners, axis=0)

    rr, ang, _ = _radial_coords(SIZE)
    iris_r = SIZE * iris_frac * 0.5
    pupil_r = SIZE * pupil_frac * 0.5

    if mode == "blind":
        sclera_col = np.array([238.0, 240.0, 246.0], dtype=np.float32)
        out = _sclera_canvas(sclera_col, rr)
        rr_norm = rr / iris_r
        # Soft translucent silver-lavender milky iris ring (canonically blind Onin)
        iris_mask = 1.0 - _smoothstep(0.94, 1.02, rr_norm)
        iris_col = np.zeros_like(out)
        inner_c = np.array([224.0, 228.0, 238.0], dtype=np.float32)
        outer_c = np.array([186.0, 192, 210.0], dtype=np.float32)
        t = np.clip(rr_norm, 0.0, 1.0)[..., None]
        iris_col = inner_c * (1.0 - t) + outer_c * t
        iris_col *= _fiber_modulation(ang, rr_norm)[..., None]
        limbus = np.exp(-((rr_norm - 0.94) / 0.07) ** 2) * 0.25
        iris_col *= (1.0 - limbus[..., None])
        # Faint clouded center where pupil would be
        cloud = (1.0 - _smoothstep(0.28, 0.48, rr_norm)) * 0.14
        iris_col = iris_col * (1.0 - cloud[..., None]) + np.array([242.0, 244.0, 250.0]) * cloud[..., None]
        out = out * (1.0 - iris_mask[..., None]) + iris_col * iris_mask[..., None]
        out = _add_catchlights(out, soft=True)
        return Image.fromarray(np.clip(np.round(out), 0, 255).astype(np.uint8), mode="RGB")

    # Resize PS2 RGB to square SIZE x SIZE so 64x128 textures (veger-iris, jinx-iris) become circular
    sq_img = Image.fromarray(np.clip(np.round(rgb), 0, 255).astype(np.uint8), mode="RGB").resize(
        (SIZE, SIZE), Image.Resampling.LANCZOS
    )
    sq_arr = np.array(sq_img, dtype=np.float32)

    # Detect non-sclera iris region in the squared PS2 texture
    dist = np.linalg.norm(sq_arr - corner_med[None, None, :], axis=-1)
    thresh = 72.0 if mode == "standard" else (42.0 if mode == "lurker" else 24.0)
    ys, xs = np.where(dist > thresh)

    if len(xs) > 16:
        x0, x1 = int(xs.min()), int(xs.max())
        y0, y1 = int(ys.min()), int(ys.max())
        src_cx = (x0 + x1) * 0.5
        src_cy = (y0 + y1) * 0.5
        src_rx = (x1 - x0 + 1) * 0.5
        src_ry = (y1 - y0 + 1) * 0.5
    else:
        src_cx = (SIZE - 1) * 0.5
        src_cy = (SIZE - 1) * 0.5
        src_rx = SIZE * 0.25
        src_ry = SIZE * 0.25

    # Crop & scale iris independently on X and Y (overscanned 1.16x so oval/anti-aliased PS2 irises
    # fill the circular limbal ring edge-to-edge with zero white sclera side wedges)
    half_crop_x = (src_rx / iris_frac) / 1.16
    half_crop_y = (src_ry / iris_frac) / 1.16
    left = src_cx - half_crop_x
    top = src_cy - half_crop_y
    right = src_cx + half_crop_x
    bottom = src_cy + half_crop_y
    # Pad edges with corner median before cropping in case crop extends outside image
    pad = int(max(0, np.ceil(max(-left, -top, right - SIZE, bottom - SIZE)))) + 2
    padded = np.pad(sq_arr, ((pad, pad), (pad, pad), (0, 0)), mode="constant", constant_values=0)
    for ch in range(3):
        mask_pad = np.ones((SIZE + 2 * pad, SIZE + 2 * pad), dtype=bool)
        mask_pad[pad : pad + SIZE, pad : pad + SIZE] = False
        padded[mask_pad, ch] = corner_med[ch]
    scaled_img = Image.fromarray(np.clip(np.round(padded), 0, 255).astype(np.uint8), mode="RGB").crop(
        (int(round(left + pad)), int(round(top + pad)), int(round(right + pad)), int(round(bottom + pad)))
    ).resize((SIZE, SIZE), Image.Resampling.LANCZOS)
    iris_src = np.array(scaled_img, dtype=np.float32)

    # Sclera color: preserve orange for lurker, clean bright white/tint for standard & cloudy
    if mode == "lurker":
        sclera_col = corner_med.copy()
    else:
        # Blend corner slightly toward bright neutral-white so whites stay crisp in UE5 Lumen
        sclera_col = corner_med * 0.35 + np.array([235.0, 236.0, 238.0], dtype=np.float32) * 0.65
    out = _sclera_canvas(sclera_col, rr)

    rr_norm = rr / iris_r
    iris_mask = 1.0 - _smoothstep(0.95, 1.02, rr_norm)

    if mode == "cloudy":
        # Preserve Krew's authentic milky blue cataract eye
        iris_col = iris_src * 0.88 + np.array([200.0, 232.0, 245.0], dtype=np.float32) * 0.12
        limbus_col = np.array([86.0, 128.0, 148.0], dtype=np.float32)
        limbus_w = _smoothstep(0.84, 0.99, rr_norm) * 0.45
        iris_col = iris_col * (1.0 - limbus_w[..., None]) + limbus_col * limbus_w[..., None]
        out = out * (1.0 - iris_mask[..., None]) + iris_col * iris_mask[..., None]
        # Muted cloudy pupil
        p_mask = (1.0 - _smoothstep(pupil_r - 4.0, pupil_r + 6.0, rr)) * 0.48
        p_col = np.array([70.0, 96.0, 114.0], dtype=np.float32)
        out = out * (1.0 - p_mask[..., None]) + p_col * p_mask[..., None]
        out = _add_catchlights(out, soft=True)
        return Image.fromarray(np.clip(np.round(out), 0, 255).astype(np.uint8), mode="RGB")

    # Apply subtle radial iris fibers + bottom bounce + crisp dark limbal ring
    iris_col = iris_src * _fiber_modulation(ang, rr_norm)[..., None]

    # Gentle warm-bright bounce on lower half of iris (matches 04_keira_eye.png)
    yy_norm = np.linspace(-1.0, 1.0, SIZE, dtype=np.float32)[:, None]
    lower_boost = np.clip((yy_norm - 0.05) * 0.28, 0.0, 0.16)
    iris_col = iris_col * (1.0 + lower_boost[..., None])

    # Dark limbal ring around outer edge of iris
    limbus_strength = _smoothstep(0.80, 0.99, rr_norm) * 0.72
    if mode == "lurker":
        limbus_col = np.array([92.0, 24.0, 6.0], dtype=np.float32)
    else:
        limbus_col = np.clip(iris_src.mean(axis=(0, 1)) * 0.16, 4.0, 26.0)
    iris_col = iris_col * (1.0 - limbus_strength[..., None]) + limbus_col * limbus_strength[..., None]

    # Subtle upper-lid ambient shadow inside sclera/iris rim
    upper_shadow = np.clip((-yy_norm - 0.15) * 0.22, 0.0, 0.18)
    iris_col *= (1.0 - upper_shadow[..., None])

    out = out * (1.0 - iris_mask[..., None]) + iris_col * iris_mask[..., None]

    # Crisp centered black pupil with 3px feather
    if pupil_r > 0:
        p_mask = 1.0 - _smoothstep(pupil_r - 3.0, pupil_r + 3.0, rr)
        p_col = np.array([8.0, 8.0, 10.0], dtype=np.float32)
        out = out * (1.0 - p_mask[..., None]) + p_col * p_mask[..., None]

    out = _add_catchlights(out, soft=False)
    return Image.fromarray(np.clip(np.round(out), 0, 255).astype(np.uint8), mode="RGB")


def composite_synth(spec: dict) -> Image.Image:
    rr, ang, _ = _radial_coords(SIZE)
    iris_r = SIZE * spec["iris_frac"] * 0.5
    pupil_r = SIZE * spec["pupil_frac"] * 0.5

    sclera_col = np.array(spec["sclera_rgb"], dtype=np.float32)
    inner_col = np.array(spec["iris_inner"], dtype=np.float32)
    outer_col = np.array(spec["iris_outer"], dtype=np.float32)
    limbal_col = np.array(spec["limbal_rgb"], dtype=np.float32)

    out = _sclera_canvas(sclera_col, rr)
    rr_norm = rr / iris_r
    iris_mask = 1.0 - _smoothstep(0.95, 1.02, rr_norm)

    t = np.clip((rr_norm - 0.30) / 0.65, 0.0, 1.0)[..., None]
    iris_col = inner_col * (1.0 - t) + outer_col * t
    iris_col *= _fiber_modulation(ang, rr_norm)[..., None]

    limbus_w = _smoothstep(0.80, 0.99, rr_norm) * 0.78
    iris_col = iris_col * (1.0 - limbus_w[..., None]) + limbal_col * limbus_w[..., None]

    out = out * (1.0 - iris_mask[..., None]) + iris_col * iris_mask[..., None]

    if pupil_r > 0:
        p_mask = (1.0 - _smoothstep(pupil_r - 3.0, pupil_r + 3.0, rr)) * spec["pupil_alpha"]
        p_col = np.array(spec["pupil_rgb"], dtype=np.float32)
        out = out * (1.0 - p_mask[..., None]) + p_col * p_mask[..., None]

    out = _add_catchlights(out, soft=False)
    return Image.fromarray(np.clip(np.round(out), 0, 255).astype(np.uint8), mode="RGB")


def save_qa_sheet(entries: list[tuple[str, Path]], out_path: Path) -> None:
    cols = 6
    rows = (len(entries) + cols - 1) // cols
    cell = 220
    pad = 26
    canvas = Image.new("RGB", (cols * cell, rows * (cell + pad)), (36, 38, 44))
    draw = ImageDraw.Draw(canvas)
    for i, (label, path) in enumerate(entries):
        r, c = divmod(i, cols)
        x0, y0 = c * cell, r * (cell + pad)
        with Image.open(path) as im:
            thumb = im.convert("RGB").resize((cell - 8, cell - 8), Image.Resampling.LANCZOS)
        canvas.paste(thumb, (x0 + 4, y0 + pad))
        draw.rectangle([x0, y0, x0 + cell - 1, y0 + pad - 1], fill=(24, 26, 30))
        draw.text((x0 + 8, y0 + 7), label, fill=(245, 226, 130))
    out_path.parent.mkdir(parents=True, exist_ok=True)
    canvas.save(out_path)
    print(f"[qa-sheet] Wrote {out_path} ({len(entries)} eyes)")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--qa-sheet", type=Path, default=None)
    args = ap.parse_args()

    OUT_DIR.mkdir(parents=True, exist_ok=True)

    # Batch FR3 reads by (game, fr3_file)
    by_archive: dict[tuple[str, str], set[str]] = {}
    for _out_fn, game, fr3_fn, tex_name, *_rest in FR3_EYE_SPECS:
        by_archive.setdefault((game, fr3_fn), set()).add(tex_name)

    extracted: dict[tuple[str, str, str], np.ndarray] = {}
    for (game, fr3_fn), wanted in sorted(by_archive.items()):
        fr3_path = FR3_ROOT / game / "fr3" / fr3_fn
        if not fr3_path.is_file():
            raise FileNotFoundError(f"Missing FR3 archive: {fr3_path}")
        tex_map = read_fr3_textures(fr3_path, wanted)
        missing = wanted - set(tex_map.keys())
        if missing:
            raise KeyError(f"Missing textures {sorted(missing)} in {fr3_path}")
        for tname, arr in tex_map.items():
            extracted[(game, fr3_fn, tname)] = arr

    written: list[tuple[str, Path]] = []
    for out_fn, game, fr3_fn, tex_name, mode, iris_frac, pupil_frac in FR3_EYE_SPECS:
        rgba = extracted[(game, fr3_fn, tex_name)]
        img = composite_from_ps2(rgba, mode=mode, iris_frac=iris_frac, pupil_frac=pupil_frac)
        out_p = OUT_DIR / out_fn
        img.save(out_p)
        h, w, _ = rgba.shape
        print(f"  [fr3] {out_fn:20s} <- {game}/{fr3_fn}:{tex_name} ({w}x{h}, mode={mode})")
        written.append((Path(out_fn).stem, out_p))

    for out_fn, spec in SYNTH_EYE_SPECS.items():
        img = composite_synth(spec)
        out_p = OUT_DIR / out_fn
        img.save(out_p)
        print(f"  [syn] {out_fn:20s} (synthesized {SIZE}x{SIZE})")
        written.append((Path(out_fn).stem, out_p))

    print(f"[extract_trilogy_eyes] Wrote {len(written)} eye PNGs to {OUT_DIR}")
    if args.qa_sheet is not None:
        save_qa_sheet(written, args.qa_sheet)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
