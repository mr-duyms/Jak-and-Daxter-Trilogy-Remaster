"""Generate missing Jak 1 OpenGOAL joint_dumps JSONs from ripped *-lod0.glb files.

Writes only missing JSONs into tools/joint_dumps/<stem>.json, preserving all existing files.
Also scans RawAssets/MercActors/*.glb for any additional skinned models.
"""
from __future__ import annotations

import json
import struct
from pathlib import Path

ROOT_DIR = Path(__file__).resolve().parents[1]
OUT_DIR = ROOT_DIR / "tools" / "joint_dumps"
RAW_MERC_DIR = ROOT_DIR / "JakHybridUE" / "RawAssets" / "MercActors"

def _candidate_level_dirs() -> list[Path]:
    dirs: list[Path] = []
    ss_path = ROOT_DIR / "setup_settings.json"
    if ss_path.is_file():
        try:
            cfg = json.loads(ss_path.read_text(encoding="utf-8"))
            val = cfg.get("jak1_data_root", "")
            if val:
                dirs.append(Path(val) / "decompiler_out" / "jak1" / "levels")
        except Exception:
            pass
    dirs.extend([
        ROOT_DIR / "gamedata" / "jak1" / "data" / "decompiler_out" / "jak1" / "levels",
        ROOT_DIR / "opengoal" / "decompiler_out" / "jak1" / "levels",
    ])
    return dirs


CANDIDATE_LEVEL_DIRS = _candidate_level_dirs()


def read_glb_json(path: Path) -> dict | None:
    try:
        data = path.read_bytes()
    except OSError:
        return None
    if len(data) < 20:
        return None
    magic, _, _ = struct.unpack_from("<III", data, 0)
    if magic != 0x46546C67:
        return None
    off = 12
    while off + 8 <= len(data):
        clen, ctype = struct.unpack_from("<II", data, off)
        off += 8
        chunk = data[off : off + clen]
        off += clen
        if ctype == 0x4E4F534A:
            return json.loads(chunk.decode("utf-8"))
    return None


def extract_joint_dump(glb_path: Path, stem_override: str | None = None) -> dict | None:
    gltf = read_glb_json(glb_path)
    if not gltf:
        return None
    skins = gltf.get("skins") or []
    if not skins:
        return None
    skin = skins[0]
    joint_nodes = skin.get("joints") or []
    if not joint_nodes:
        return None

    nodes = gltf.get("nodes") or []
    node_to_joint_idx = {node_idx: j_idx for j_idx, node_idx in enumerate(joint_nodes)}

    parent_joint_by_joint: dict[int, int] = {}
    for j_idx, node_idx in enumerate(joint_nodes):
        if not (0 <= node_idx < len(nodes)):
            continue
        for child_node in nodes[node_idx].get("children") or []:
            c_j = node_to_joint_idx.get(child_node)
            if c_j is not None:
                parent_joint_by_joint[c_j] = j_idx

    joints_list = []
    for j_idx, node_idx in enumerate(joint_nodes):
        node_name = nodes[node_idx].get("name", f"bone_{j_idx}") if 0 <= node_idx < len(nodes) else f"bone_{j_idx}"
        parent_j = parent_joint_by_joint.get(j_idx, -1)
        joints_list.append(
            {
                "bone_index": j_idx + 1,
                "joint_index": j_idx,
                "number": j_idx,
                "parent_bone_index": (parent_j + 1) if parent_j >= 0 else -1,
                "name": node_name,
            }
        )

    model_name = (stem_override or glb_path.stem).lower()
    return {
        "model": model_name,
        "num_bones": len(joint_nodes) + 1,
        "joints": joints_list,
    }


def main() -> None:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    chosen: dict[str, Path] = {}

    for lvl_root in CANDIDATE_LEVEL_DIRS:
        if not lvl_root.is_dir():
            continue
        all_files = sorted(lvl_root.rglob("*-lod0.glb"))
        for p in all_files:
            if p.parent.name.lower() == "common":
                continue
            stem = p.stem.lower()
            if stem not in chosen and p.stat().st_size > 0:
                chosen[stem] = p
        common_dir = lvl_root / "common"
        if common_dir.is_dir():
            for p in sorted(common_dir.glob("*-lod0.glb")):
                if p.stat().st_size > 0:
                    chosen[p.stem.lower()] = p
        break

    if RAW_MERC_DIR.is_dir():
        for p in sorted(RAW_MERC_DIR.glob("*.glb")):
            if p.stat().st_size == 0:
                continue
            stem = p.stem.lower()
            cand_stem = stem if stem.endswith("-lod0") or stem.endswith("-geo") else f"{stem}-lod0"
            if cand_stem not in chosen and stem not in chosen:
                chosen[cand_stem] = p

    written = 0
    skipped = 0
    for stem, glb_path in sorted(chosen.items()):
        out_path = OUT_DIR / f"{stem}.json"
        if out_path.exists():
            skipped += 1
            continue
        dump = extract_joint_dump(glb_path, stem_override=stem)
        if dump is None:
            continue
        out_path.write_text(json.dumps(dump, indent=2), encoding="utf-8")
        written += 1

    print(f"[generate_jak1_joint_dumps] existing_skipped={skipped}, newly_written={written}, total_json={len(list(OUT_DIR.glob('*.json')))}")
    for req in ["sidekick-human-lod0.json", "evilbro-lod0.json", "evilsis-lod0.json", "water-anim-misty-dark-eco-pool-lod0.json", "warpgate-lod0.json"]:
        rp = OUT_DIR / req
        if rp.exists():
            d = json.loads(rp.read_text(encoding="utf-8"))
            print(f"  VERIFIED {req}: num_bones={d['num_bones']}, joints={len(d['joints'])}")
        else:
            print(f"  MISSING {req}")


if __name__ == "__main__":
    main()
