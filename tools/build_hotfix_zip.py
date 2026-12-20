"""Build a lightweight code & binaries hotfix zip (zero Content/.uasset files)."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import sys
import zipfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]
DEFAULT_OUT = REPO_ROOT / "logs" / "00_Hotfix_Code_Binaries.zip"
DEFAULT_STANDALONE_OUT = REPO_ROOT / "logs" / "00_Hotfix_Standalone_Exe.zip"

ROOT_FILES = [
    "Play.cmd",
    "Play_JakX_UE5.cmd",
    "Play_JakTrilogy_DevMode.cmd",
    "Setup.cmd",
    "Setup.ps1",
    "Update.cmd",
    "Update.ps1",
    "version.json",
    "README.md",
    "LICENSE",
    "CONTRIBUTING.md",
    "CONTRIBUTOR_AGREEMENT.md",
    "JakHybridUE/JakHybridUE.uproject",
    "JakHybridUE/Plugins/JakBridge/JakBridge.uplugin",
    "docs/PLAYTEST_FEEDBACK_LOG.md",
    "JakHybridUE/RawAssets/ZoomerSkins/zoomer_vfx_manifest.json",
    "JakHybridUE/RawAssets/ZoomerSkins/jak2_pilot_poses.json",
]

# (rel_dir, exclude_dirs, exclude_exts, exclude_prefixes)
INCLUDE_DIRS = [
    ("JakHybridUE/Config", set(), set(), ()),
    ("JakHybridUE/Source", set(), set(), ()),
    ("JakHybridUE/Binaries/Win64", set(), {".pdb", ".exe"}, (".patch_",)),
    ("JakHybridUE/Plugins/JakBridge/Source", set(), set(), ()),
    ("JakHybridUE/Plugins/JakBridge/Binaries/Win64", set(), {".pdb"}, (".patch_",)),
    ("opengoal/out/build/Release/bin", {"joint_dumps", "out"}, {".pdb", ".lib", ".exp"}, ()),
    ("opengoal/game/graphics/opengl_renderer/shaders", set(), set(), ()),
    ("Shared", set(), set(), ()),
    ("patches", set(), set(), ()),
    ("tools", {"__pycache__", "joint_dumps"}, {".log", ".png", ".exe", ".obj"}, ()),
]

STANDALONE_ROOT_FILES = [
    ("Setup.cmd", "Setup.cmd"),
    ("Setup.ps1", "Setup.ps1"),
    ("Update.cmd", "Update.cmd"),
    ("Update.ps1", "Update.ps1"),
    ("version.json", "version.json"),
    ("README.md", "README.md"),
    ("JakHybridUE/Binaries/Win64/JakHybridUE.exe", "JakHybridUE/Binaries/Win64/JakHybridUE.exe"),
    ("tools/character_bone_overrides.json", "tools/character_bone_overrides.json"),
    (
        "JakHybridUE/RawAssets/ZoomerSkins/zoomer_vfx_manifest.json",
        "JakHybridUE/RawAssets/ZoomerSkins/zoomer_vfx_manifest.json",
    ),
    (
        "JakHybridUE/RawAssets/ZoomerSkins/jak2_pilot_poses.json",
        "JakHybridUE/RawAssets/ZoomerSkins/jak2_pilot_poses.json",
    ),
]

STANDALONE_INCLUDE_DIRS = [
    ("opengoal/out/build/Release/bin", {"joint_dumps", "out"}, {".pdb", ".lib", ".exp"}, ()),
    ("opengoal/game/graphics/opengl_renderer/shaders", set(), set(), ()),
]

FORBIDDEN_EXTS = {".uasset", ".umap", ".iso", ".pak", ".ucas", ".utoc", ".wav", ".mp3", ".bnk"}
FORBIDDEN_PREFIXES = (
    "JakHybridUE/Content/",
    "gamedata/",
    "opengoal_config/",
    "setup_settings.json",
    "bug_report_config.json",
    "bug_report_webhook.local.json",
    "RawAssets/",
    "decompiler_out/",
    "iso_data/",
)


def assert_allowed_entry(arcname: str) -> None:
    norm = arcname.replace("\\", "/")
    base = os.path.basename(norm).lower()
    ext = os.path.splitext(norm)[1].lower()
    if ext in FORBIDDEN_EXTS:
        raise AssertionError(f"Forbidden extension in hotfix zip: {norm}")
    if base.endswith(".local.json") or base in ("bug_report_config.json", "bug_report_webhook.local.json"):
        raise AssertionError(f"Forbidden secret/local config in hotfix zip: {norm}")
    for pref in FORBIDDEN_PREFIXES:
        if norm.startswith(pref) or f"/{pref}" in norm:
            if pref == "RawAssets/" and norm in (
                "JakHybridUE/RawAssets/ZoomerSkins/zoomer_vfx_manifest.json",
                "JakHybridUE/RawAssets/ZoomerSkins/jak2_pilot_poses.json",
            ):
                continue
            raise AssertionError(f"Forbidden path prefix in hotfix zip: {norm}")
    if norm.endswith(".patch_") or ".patch_" in os.path.basename(norm):
        raise AssertionError(f"Forbidden patch artifact in hotfix zip: {norm}")


def build_zip(out_path: Path, mode: str = "editor") -> dict:
    out_path.parent.mkdir(parents=True, exist_ok=True)
    total_files = 0
    total_raw = 0

    with zipfile.ZipFile(out_path, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=6) as zf:
        if mode == "standalone":
            for src_rel, arc_rel in STANDALONE_ROOT_FILES:
                fp = REPO_ROOT / src_rel
                if not fp.is_file():
                    continue
                assert_allowed_entry(arc_rel)
                zf.write(fp, arc_rel)
                total_files += 1
                total_raw += fp.stat().st_size
            dir_specs = STANDALONE_INCLUDE_DIRS
        else:
            for rf in ROOT_FILES:
                fp = REPO_ROOT / rf
                if not fp.is_file():
                    continue
                assert_allowed_entry(rf)
                zf.write(fp, rf)
                total_files += 1
                total_raw += fp.stat().st_size
            dir_specs = INCLUDE_DIRS

        for rel_dir, ex_dirs, ex_exts, ex_prefixes in dir_specs:
            base = REPO_ROOT / rel_dir
            if not base.is_dir():
                continue
            for root, dirs, files in os.walk(base):
                dirs[:] = sorted([d for d in dirs if d not in ex_dirs])
                for fn in sorted(files):
                    ext = os.path.splitext(fn)[1].lower()
                    if ext in ex_exts:
                        continue
                    if fn.lower().endswith(".local.json"):
                        continue
                    if any(fn.startswith(p) or p in fn for p in ex_prefixes):
                        continue
                    fp = Path(root) / fn
                    arcname = fp.relative_to(REPO_ROOT).as_posix()
                    assert_allowed_entry(arcname)
                    zf.write(fp, arcname)
                    total_files += 1
                    total_raw += fp.stat().st_size

    h = hashlib.sha256()
    with out_path.open("rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    zip_bytes = out_path.stat().st_size
    return {
        "path": str(out_path),
        "files": total_files,
        "raw_mb": round(total_raw / (1024 * 1024), 2),
        "size_bytes": zip_bytes,
        "size_mb": round(zip_bytes / (1024 * 1024), 2),
        "sha256": h.hexdigest().lower(),
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--mode",
        choices=("editor", "standalone"),
        default="editor",
        help="Hotfix package mode (editor ~17 MB vs standalone exe).",
    )
    parser.add_argument("--out", type=Path, default=None, help="Output zip path")
    parser.add_argument("--json-meta", action="store_true", help="Print JSON metadata only")
    args = parser.parse_args()

    out_path = args.out if args.out is not None else (
        DEFAULT_STANDALONE_OUT if args.mode == "standalone" else DEFAULT_OUT
    )
    meta = build_zip(out_path.resolve(), mode=args.mode)
    if args.json_meta:
        print(json.dumps(meta))
    else:
        print(
            f"Built {meta['path']}: {meta['files']} files, "
            f"raw={meta['raw_mb']} MB, zip={meta['size_mb']} MB, sha256={meta['sha256']}"
        )
    return 0


if __name__ == "__main__":
    sys.exit(main())
