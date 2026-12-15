"""Fast NumPy-accelerated binary GLB JOINTS_0 sanitizer for OpenGOAL-ripped meshes.

Clamps out-of-range skin joint indices to 0 (and zeroes the corresponding WEIGHTS_0 component)
so UE 5.8 InterchangeImport.dll never crashes with array-index-out-of-bounds.
"""
from __future__ import annotations

import argparse
import json
import struct
from pathlib import Path

import numpy as np

GLB_MAGIC = 0x46546C67
CHUNK_JSON = 0x4E4F534A
CHUNK_BIN = 0x004E4942

COMP_FORMATS = {
    5120: ("b", 1, np.int8),
    5121: ("B", 1, np.uint8),
    5122: ("h", 2, np.int16),
    5123: ("H", 2, np.uint16),
    5125: ("I", 4, np.uint32),
    5126: ("f", 4, np.float32),
}
TYPE_COUNTS = {
    "SCALAR": 1,
    "VEC2": 2,
    "VEC3": 3,
    "VEC4": 4,
    "MAT2": 4,
    "MAT3": 9,
    "MAT4": 16,
}


def _accessor_layout(gltf: dict, acc_idx: int):
    acc = gltf["accessors"][acc_idx]
    bv = gltf["bufferViews"][acc["bufferView"]]
    fmt_char, comp_bytes, np_dtype = COMP_FORMATS[acc["componentType"]]
    n_comp = TYPE_COUNTS[acc["type"]]
    elem_bytes = comp_bytes * n_comp
    stride = bv.get("byteStride") or elem_bytes
    base_off = bv.get("byteOffset", 0) + acc.get("byteOffset", 0)
    return acc, base_off, stride, n_comp, fmt_char, elem_bytes, np_dtype


def _fix_skeleton_hierarchy(gltf: dict) -> bool:
    """Wrap unlinked OpenGOAL skeleton roots (align, prejoint) under an Armature node and strip skin.skeleton."""
    skins = gltf.get("skins") or []
    nodes = gltf.get("nodes") or []
    scenes = gltf.get("scenes") or []
    if not skins or not nodes or not scenes:
        return False

    modified = False
    for sk in skins:
        if "skeleton" in sk:
            del sk["skeleton"]
            modified = True

    root_nodes = list(scenes[0].get("nodes") or [])
    skin_joints = set(skins[0].get("joints") or [])
    need_wrap = len(root_nodes) > 1 or (
        len(root_nodes) == 1
        and 0 <= root_nodes[0] < len(nodes)
        and nodes[root_nodes[0]].get("name") != "Armature"
        and root_nodes[0] in skin_joints
    )
    if need_wrap:
        armature_idx = len(nodes)
        nodes.append({"name": "Armature", "children": root_nodes})
        scenes[0]["nodes"] = [armature_idx]
        modified = True

    return modified


def sanitize_glb(path: Path, dry_run: bool = False) -> tuple[bool, int, bool]:
    with path.open("rb") as f:
        hdr = f.read(12)
        if len(hdr) < 12:
            return False, 0, False
        magic, version, _ = struct.unpack_from("<III", hdr, 0)
        if magic != GLB_MAGIC or version != 2:
            return False, 0, False
        c0_hdr = f.read(8)
        if len(c0_hdr) < 8:
            return False, 0, False
        c0_len, c0_type = struct.unpack_from("<II", c0_hdr, 0)
        if c0_type != CHUNK_JSON:
            return False, 0, False
        json_bytes = f.read(c0_len)

    gltf = json.loads(json_bytes.decode("utf-8"))
    nodes = gltf.get("nodes", [])
    meshes = gltf.get("meshes", [])
    skins = gltf.get("skins", [])
    if not meshes or not skins:
        return False, 0, False

    skeleton_fixed = _fix_skeleton_hierarchy(gltf)

    mesh_max_joints: dict[int, int] = {}
    for node in nodes:
        if "mesh" in node and "skin" in node:
            sk = skins[node["skin"]]
            jc = len(sk.get("joints", []))
            if jc > 0:
                mi = node["mesh"]
                mesh_max_joints[mi] = min(mesh_max_joints.get(mi, jc), jc)
    default_max_joints = min((len(s.get("joints", [])) for s in skins if s.get("joints")), default=0)

    seen_pairs: set[tuple[int, int | None, int]] = set()
    work_items: list[tuple[int, int | None, int]] = []
    for mi, mesh in enumerate(meshes):
        max_joints = mesh_max_joints.get(mi, default_max_joints)
        if max_joints <= 0:
            continue
        for prim in mesh.get("primitives", []):
            attrs = prim.get("attributes", {})
            if "JOINTS_0" not in attrs:
                continue
            key = (attrs["JOINTS_0"], attrs.get("WEIGHTS_0"), max_joints)
            if key not in seen_pairs:
                seen_pairs.add(key)
                work_items.append(key)

    if not work_items and not skeleton_fixed:
        return False, 0, False

    raw = path.read_bytes()
    pos = 12 + 8 + c0_len
    bin_bytes = None
    while pos + 8 <= len(raw):
        clen, ctype = struct.unpack_from("<II", raw, pos)
        pos += 8
        cdata = raw[pos : pos + clen]
        pos += clen
        if ctype == CHUNK_BIN:
            bin_bytes = bytearray(cdata)
            break

    fixed_count = 0
    if work_items and bin_bytes is not None:
        mv = memoryview(bin_bytes)
        for j_idx, w_idx, max_joints in work_items:
            j_acc, j_base, j_stride, j_n, j_fmt, j_eb, j_dt = _accessor_layout(gltf, j_idx)
            count = j_acc.get("count", 0)
            if count <= 0:
                continue
            w_info = _accessor_layout(gltf, w_idx) if w_idx is not None else None

            if j_stride == j_eb and (w_info is None or w_info[2] == w_info[5]):
                j_arr = np.frombuffer(mv, dtype=j_dt, count=count * j_n, offset=j_base).reshape(count, j_n)
                bad = (j_arr < 0) | (j_arr >= max_joints)
                n_bad = int(bad.sum())
                if n_bad > 0:
                    fixed_count += n_bad
                    if not dry_run:
                        j_arr[bad] = 0
                        if w_info is not None:
                            w_acc, w_base, _, w_n, _, _, w_dt = w_info
                            w_cnt = min(count, w_acc.get("count", 0))
                            if w_cnt > 0 and w_n == j_n:
                                w_arr = np.frombuffer(mv, dtype=w_dt, count=w_cnt * w_n, offset=w_base).reshape(w_cnt, w_n)
                                w_arr[bad[:w_cnt]] = 0
            else:
                pack_j = "<" + j_fmt * j_n
                pack_w = ("<" + w_info[4] * w_info[3]) if w_info else ""
                for v in range(count):
                    jo = j_base + v * j_stride
                    vals = list(struct.unpack_from(pack_j, bin_bytes, jo))
                    bad_lanes = [lane for lane, jv in enumerate(vals) if jv < 0 or jv >= max_joints]
                    if bad_lanes:
                        fixed_count += len(bad_lanes)
                        if not dry_run:
                            for lane in bad_lanes:
                                vals[lane] = 0
                            struct.pack_into(pack_j, bin_bytes, jo, *vals)
                            if w_info and v < w_info[0].get("count", 0):
                                wo = w_info[1] + v * w_info[2]
                                wvals = list(struct.unpack_from(pack_w, bin_bytes, wo))
                                for lane in bad_lanes:
                                    if lane < len(wvals):
                                        wvals[lane] = 0
                                struct.pack_into(pack_w, bin_bytes, wo, *wvals)
        mv.release()

    if (fixed_count > 0 or skeleton_fixed) and not dry_run:
        if skeleton_fixed:
            json_bytes = json.dumps(gltf, separators=(",", ":")).encode("utf-8")
        while len(json_bytes) % 4 != 0:
            json_bytes += b" "
        if bin_bytes is not None:
            while len(bin_bytes) % 4 != 0:
                bin_bytes += b"\x00"
            out_len = 12 + 8 + len(json_bytes) + 8 + len(bin_bytes)
        else:
            out_len = 12 + 8 + len(json_bytes)
        out = bytearray(out_len)
        struct.pack_into("<III", out, 0, GLB_MAGIC, 2, out_len)
        struct.pack_into("<II", out, 12, len(json_bytes), CHUNK_JSON)
        out[20 : 20 + len(json_bytes)] = json_bytes
        if bin_bytes is not None:
            b_hdr = 20 + len(json_bytes)
            struct.pack_into("<II", out, b_hdr, len(bin_bytes), CHUNK_BIN)
            out[b_hdr + 8 : b_hdr + 8 + len(bin_bytes)] = bin_bytes
        path.write_bytes(bytes(out))

    return (fixed_count > 0 or skeleton_fixed), fixed_count, skeleton_fixed


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--dir", required=True, help="Directory to recursively scan for .glb files")
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()

    root = Path(args.dir)
    if not root.exists():
        print(f"Missing directory: {root}")
        return 1

    glbs = sorted(root.rglob("*.glb"))
    touched_files = 0
    total_fixed = 0
    skel_fixed_files = 0
    for i, p in enumerate(glbs, 1):
        modified, n, sk_fixed = sanitize_glb(p, dry_run=args.dry_run)
        if modified:
            touched_files += 1
            total_fixed += n
            if sk_fixed:
                skel_fixed_files += 1
        if i % 500 == 0:
            print(f"[sanitize_gltf_joints] {i}/{len(glbs)}...", flush=True)
    print(f"[sanitize_gltf_joints] scanned={len(glbs)} modified={touched_files} skeleton_fixed={skel_fixed_files} clamped_indices={total_fixed} dry_run={args.dry_run}", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
