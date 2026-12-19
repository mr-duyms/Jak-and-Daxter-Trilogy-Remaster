"""Build versioned Content patch & Jak X zips plus content_version.json.

Packages compiled Unreal `.uasset` deltas (excluding `JakX/`) into
``07_Content_Patch_v<version>.zip`` along with ``JakHybridUE/Saved/LobbyScenes/``
and packages ``JakHybridUE/Content/JakX/`` into ``06_Content_JakX.zip`` so
playtesters can receive updated 4K textures, character swaps, and lobby scenes
without re-downloading all 14+ GB of base Drive archives.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import sys
import zipfile
from datetime import datetime, timezone
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]
CONTENT_ROOT = REPO_ROOT / "JakHybridUE" / "Content"
LOBBY_SCENES_ROOT = REPO_ROOT / "JakHybridUE" / "Saved" / "LobbyScenes"
CONTENT_VERSION_PATH = CONTENT_ROOT / "content_version.json"
DEFAULT_OUT_DIR = REPO_ROOT / "logs"
DEFAULT_SINCE = "2026-12-17 18:00:00"


def _sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest().lower()


def _parse_since_timestamp(value: str) -> float:
    for fmt in ("%Y-%m-%d %H:%M:%S", "%Y-%m-%dT%H:%M:%S", "%Y-%m-%d"):
        try:
            dt = datetime.strptime(value.strip(), fmt)
            return dt.timestamp()
        except ValueError:
            continue
    raise ValueError(f"Unsupported --since timestamp format: {value!r}")


def _write_zip(zip_path: Path, entries: list[tuple[Path, str]]) -> dict:
    zip_path.parent.mkdir(parents=True, exist_ok=True)
    raw_bytes = 0
    with zipfile.ZipFile(
        zip_path, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=1
    ) as zf:
        for src, arcname in entries:
            zf.write(src, arcname)
            raw_bytes += src.stat().st_size
    size_bytes = zip_path.stat().st_size
    return {
        "name": zip_path.name,
        "path": str(zip_path),
        "files": len(entries),
        "raw_mb": round(raw_bytes / (1024 * 1024), 2),
        "size_bytes": size_bytes,
        "size_mb": round(size_bytes / (1024 * 1024), 2),
        "sha256": _sha256_file(zip_path),
    }


def collect_patch_entries(since_ts: float) -> list[tuple[Path, str]]:
    """Collect updated non-JakX Content assets + LobbyScenes + content_version.json."""
    entries: list[tuple[Path, str]] = []
    seen_arcs: set[str] = set()

    for root, dirs, files in os.walk(CONTENT_ROOT):
        dirs.sort()
        rel_root = Path(root).relative_to(CONTENT_ROOT)
        if rel_root.parts and rel_root.parts[0].lower() == "jakx":
            dirs[:] = []
            continue
        for fn in sorted(files):
            fp = Path(root) / fn
            arc = fp.relative_to(REPO_ROOT).as_posix()
            if fp == CONTENT_VERSION_PATH or fp.stat().st_mtime > since_ts:
                entries.append((fp, arc))
                seen_arcs.add(arc)

    ver_arc = CONTENT_VERSION_PATH.relative_to(REPO_ROOT).as_posix()
    if CONTENT_VERSION_PATH.is_file() and ver_arc not in seen_arcs:
        entries.append((CONTENT_VERSION_PATH, ver_arc))
        seen_arcs.add(ver_arc)

    if LOBBY_SCENES_ROOT.is_dir():
        for root, dirs, files in os.walk(LOBBY_SCENES_ROOT):
            dirs.sort()
            for fn in sorted(files):
                fp = Path(root) / fn
                arc = fp.relative_to(REPO_ROOT).as_posix()
                if arc not in seen_arcs:
                    entries.append((fp, arc))
                    seen_arcs.add(arc)

    return entries


def collect_jakx_entries() -> list[tuple[Path, str]]:
    """Collect all JakX Content assets + content_version.json."""
    entries: list[tuple[Path, str]] = []
    jakx_dir = CONTENT_ROOT / "JakX"
    if not jakx_dir.is_dir():
        return entries

    for root, dirs, files in os.walk(jakx_dir):
        dirs.sort()
        for fn in sorted(files):
            fp = Path(root) / fn
            entries.append((fp, fp.relative_to(REPO_ROOT).as_posix()))

    if CONTENT_VERSION_PATH.is_file():
        entries.append(
            (CONTENT_VERSION_PATH, CONTENT_VERSION_PATH.relative_to(REPO_ROOT).as_posix())
        )
    return entries


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--version", required=True, help="Content release version, e.g. 0.1.9-alpha"
    )
    parser.add_argument(
        "--since",
        default=DEFAULT_SINCE,
        help="Include non-JakX Content files modified after this local timestamp",
    )
    parser.add_argument(
        "--out-dir",
        type=Path,
        default=DEFAULT_OUT_DIR,
        help="Output directory for generated zip archives",
    )
    parser.add_argument(
        "--notes",
        default=(
            "4K Jak 1 characters/mobs, V15 Jak, high-res Daxter/Samos swaps, "
            "8K-sourced Jak II/3 characters, updated Sandover/Jak2/Jak3 assets, "
            "4-chapter LobbyScenes, and optional Jak X Content pack."
        ),
        help="Summary stored in content_version.json",
    )
    parser.add_argument(
        "--skip-jakx",
        action="store_true",
        help="Skip building 06_Content_JakX.zip",
    )
    args = parser.parse_args()

    clean_ver = args.version.lstrip("v").strip()
    patch_zip_name = f"07_Content_Patch_v{clean_ver}.zip"
    jakx_zip_name = "06_Content_JakX.zip"
    since_ts = _parse_since_timestamp(args.since)

    version_payload = {
        "content_version": clean_ver,
        "built_at": datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "since": args.since,
        "patch_zip": patch_zip_name,
        "jakx_zip": jakx_zip_name,
        "notes": args.notes,
    }
    CONTENT_ROOT.mkdir(parents=True, exist_ok=True)
    CONTENT_VERSION_PATH.write_text(
        json.dumps(version_payload, indent=2) + "\n", encoding="utf-8"
    )

    out_dir = args.out_dir.resolve()
    patch_entries = collect_patch_entries(since_ts)
    result: dict = {
        "content_version": clean_ver,
        "content_version_file": str(CONTENT_VERSION_PATH),
        "patch_zip": _write_zip(out_dir / patch_zip_name, patch_entries),
    }

    if not args.skip_jakx:
        jakx_entries = collect_jakx_entries()
        if jakx_entries:
            result["jakx_zip"] = _write_zip(out_dir / jakx_zip_name, jakx_entries)

    print(json.dumps(result, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
