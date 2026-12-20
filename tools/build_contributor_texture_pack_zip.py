"""Package a lean, contributor-ready zip from ``TextureUpgradePack/``.

Includes active world/vehicle textures needing upgrades, character/mob/driver
ortho turnaround sheets + prompts + contact sheets, the Jak 1 outfit starter
kit, the shared 8x8 Eyes atlas, README, and tracker spreadsheets.

Excludes internal experiment caches (``_Internal/``), raw ``*.exr`` bakes,
``*.glb`` source models, ``_Already_Upscaled_*``, ``_*_Archive*``, and heavy
already-projected 4K/8K output PNGs so the download stays fast and focused.
"""
from __future__ import annotations

import hashlib
import json
import os
import sys
import zipfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]
TOOLS_DIR = REPO_ROOT / "tools"
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

from texture_pack_paths import PACK_ROOT  # noqa: E402

DEFAULT_OUT = REPO_ROOT / "logs" / "JakAndDaxterTrilogyRemaster_TextureUpgradePack_v1.zip"


def _sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest().lower()


def _add_file(zf: zipfile.ZipFile, seen: set[str], src: Path, arc: str) -> int:
    if not src.is_file() or arc in seen:
        return 0
    seen.add(arc)
    zf.write(src, arc)
    return src.stat().st_size


def _add_tree(zf: zipfile.ZipFile, seen: set[str], root_dir: Path, *, skip_dirs: tuple[str, ...] = (), skip_exts: tuple[str, ...] = (".exr", ".glb", ".gltf", ".blend")) -> tuple[int, int]:
    count = 0
    raw = 0
    if not root_dir.is_dir():
        return (0, 0)
    for r, dirs, files in os.walk(root_dir):
        dirs[:] = sorted(
            d for d in dirs
            if not any(d.startswith(p) or d == p for p in skip_dirs)
        )
        for fn in sorted(files):
            if fn.startswith("_tmp_"):
                continue
            ext = os.path.splitext(fn)[1].lower()
            if ext in skip_exts:
                continue
            fp = Path(r) / fn
            arc = fp.relative_to(REPO_ROOT).as_posix()
            sz = _add_file(zf, seen, fp, arc)
            if sz:
                count += 1
                raw += sz
    return count, raw


def build_zip(out_path: Path) -> dict:
    out_path.parent.mkdir(parents=True, exist_ok=True)
    seen: set[str] = set()
    files = 0
    raw_bytes = 0

    with zipfile.ZipFile(out_path, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=6) as zf:
        # Root docs & spreadsheets
        for rf in ("README.md", "ASSET_UPGRADE_TRACKER.csv", "ASSET_UPGRADE_TRACKER.xlsx"):
            fp = PACK_ROOT / rf
            sz = _add_file(zf, seen, fp, fp.relative_to(REPO_ROOT).as_posix())
            if sz:
                files += 1
                raw_bytes += sz

        # Per-game World / Vehicle Textures (active folders only)
        world_skip = ("_Already_Upscaled_", "_Deduplicated_", "_Skipped_", "_Shared_", "05_UE5_Custom_And_Procedural", "06_PS2_Envmap_Shininess_Masks")
        for rel in (
            "Jak1/World_Textures",
            "Jak2/World_Textures",
            "Jak3/World_Textures",
            "JakX/World_And_Vehicle_Textures",
        ):
            c, r = _add_tree(zf, seen, PACK_ROOT / rel, skip_dirs=world_skip)
            files += c
            raw_bytes += r

        # Per-game Character / Mob / Driver Packs (input sheets + prompts + contact sheets only)
        for rel in (
            "Jak1/Characters_And_Mobs",
            "Jak2/Characters_And_Mobs",
            "Jak3/Characters_And_Mobs",
            "JakX/Characters_And_Drivers",
        ):
            cdir = PACK_ROOT / rel
            if not cdir.is_dir():
                continue
            for item in sorted(cdir.iterdir()):
                if item.is_file() and (item.name.startswith("PROMPTS_ALL_") or item.name.startswith("_ALL_")):
                    # Skip huge 4K upgraded showcase contact sheet? Keep _CONTACT_SHEET*.png (small/helpful)
                    if "UPGRADED_CONTACT_SHEET.png" in item.name:
                        continue
                    sz = _add_file(zf, seen, item, item.relative_to(REPO_ROOT).as_posix())
                    if sz:
                        files += 1
                        raw_bytes += sz
                elif item.is_dir():
                    for sheet_name in ("02_ortho_turnaround_input.png", "03_ortho_idle_stance_input.png"):
                        inp = item / sheet_name
                        if inp.is_file():
                            sz = _add_file(zf, seen, inp, inp.relative_to(REPO_ROOT).as_posix())
                            if sz:
                                files += 1
                                raw_bytes += sz

        # Jak 1 Outfit Starter Kit (exclude heavy 05_Nano_Pipeline intermediates)
        outfit_dir = PACK_ROOT / "Jak1" / "Jak1_Outfit_Tool"
        if outfit_dir.is_dir():
            for fn in ("Apply_Jak_Textures.cmd", "README_Jak_Texture_Tool.txt"):
                fp = outfit_dir / fn
                sz = _add_file(zf, seen, fp, fp.relative_to(REPO_ROOT).as_posix())
                if sz:
                    files += 1
                    raw_bytes += sz
            for sub in ("01_Original_Jak_Textures", "02_UV_Guides", "04_Put_Reimagined_Textures_Here"):
                c, r = _add_tree(zf, seen, outfit_dir / sub)
                files += c
                raw_bytes += r

        # Shared 8x8 Eyes Upgrade Pack
        eyes_dir = PACK_ROOT / "Shared" / "EyesUpgradePack"
        if eyes_dir.is_dir():
            for fn in (
                "ALL_EYES_FOR_NANO_BANANA.png",
                "ALL_EYES_LABELED_REFERENCE.png",
                "ALL_EYES_GRID_MANIFEST.json",
                "PROMPTS_ALL_EYES.md",
            ):
                fp = eyes_dir / fn
                sz = _add_file(zf, seen, fp, fp.relative_to(REPO_ROOT).as_posix())
                if sz:
                    files += 1
                    raw_bytes += sz

    zip_bytes = out_path.stat().st_size
    return {
        "path": str(out_path),
        "files": files,
        "raw_mb": round(raw_bytes / (1024 * 1024), 2),
        "zip_mb": round(zip_bytes / (1024 * 1024), 2),
        "sha256": _sha256_file(out_path),
    }


def main() -> int:
    out_path = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else DEFAULT_OUT
    meta = build_zip(out_path)
    print(json.dumps(meta, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
