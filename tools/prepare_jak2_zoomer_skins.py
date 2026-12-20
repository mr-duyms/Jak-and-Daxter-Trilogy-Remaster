"""Lossless glTF calibrator + VFX manifest generator + Blender visual audit for
Jak II single-seat zoomer skins ported onto Jak 1's native `racer` actor.

Outputs:
  - JakHybridUE/RawAssets/ZoomerSkins/jak2_<key>.glb (7 clean GLBs, identity main_/main bone at origin)
  - JakHybridUE/RawAssets/ZoomerSkins/zoomer_vfx_manifest.json (calibrated UE5 cm VFX sockets)
  - logs/zoomer_skins_blender_audit.png (side + 3/4 visual audit overlaid with Jak 1 racer ghost)

Run:
  python tools/prepare_jak2_zoomer_skins.py
  python tools/prepare_jak2_zoomer_skins.py --skip-render
"""
from __future__ import annotations

import argparse
import json
import math
import os
import struct
import subprocess
import sys
from pathlib import Path
from typing import Any

REPO_ROOT = Path(__file__).resolve().parents[1]
DECOMP_JAK2 = REPO_ROOT / "opengoal" / "decompiler_out" / "jak2" / "levels"
RACER_GLB = REPO_ROOT / "JakHybridUE" / "RawAssets" / "MercActors" / "racer.glb"
OUT_DIR = REPO_ROOT / "JakHybridUE" / "RawAssets" / "ZoomerSkins"
AUDIT_PNG = REPO_ROOT / "logs" / "zoomer_skins_blender_audit.png"
BLENDER_AUDIT_PY = REPO_ROOT / "logs" / "_zoomer_audit_render.py"

# Jak 1 racer bone-3 ("racer") rest position in racer.glb glTF coords (m, Y-up, +Z forward)
RACER_BONE3_GLTF = (0.0, 1.500, 1.1215483)
# Target seat position relative to racer bone 3 (so Jak's hips land on the Jak II saddle)
# racer-seat center in racer.glb is (0, 1.79, 0.41) -> relative to bone 3: (0, +0.29, -0.71)
# Shift slightly down so Jak sits snug into the saddle rather than floating above it.
TARGET_SEAT_REL_GLTF = (0.0, 0.14, -0.68)
# Exact OpenGOAL Jak 1 riding hitbox (target-collide-set! 'racer):
# 3 vertically stacked spheres, radius=1.60m, centered at (X=0, Z=0) on target->control.trans.
# Relative to racer bone 3 at (0, +1.500, +1.1215483), hitbox center is Z_rel = -1.1215483m.
RACER_HITBOX_CENTER_REL_GLTF = (0.0, -1.500, -1.1215483)
RACER_HITBOX_RADIUS_M = 1.60
# Center hull midpoint between OpenGOAL hitbox center (-1.122m) and Jak 1 mesh center (-1.259m).
TARGET_MID_Z_REL = -1.18

# Note: bike.gc / errol-chal.gc / racebike.gc store local coords in OpenGOAL units (4096 = 1 m).
# In raw glTF, Y-up +Z forward matches OpenGOAL local coords directly!
ZOOMER_SPECS: list[dict[str, Any]] = [
    {
        "skin_idx": 1,
        "key": "bikea",
        "ue_dir": "Jak2_BikeA",
        "label": "Jak II Civilian (Bike A)",
        "src_glb": DECOMP_JAK2 / "lwidea" / "bikea-lod0.glb",
        "root_bone": "main_",
        "scale": 1.0,
        "mid_z_bias": 0.0,
        "seat_src": (0.0, 0.05, -0.05),
        "thrusters_src": [(0.30, -0.05, -2.52), (-0.30, -0.05, -2.52)],
        "flame_width_m": 0.42,
        "flame_length_m": 1.65,
        "thruster_core": [1.0, 0.92, 0.55, 1.0],
        "thruster_outer": [1.0, 0.38, 0.06, 1.0],
        "exhausts_src": [(0.52, -0.05, -1.65), (-0.52, -0.05, -1.65)],
        "headlight_src": (0.0, -0.18, 2.66),
        "headlight_color": [1.0, 0.92, 0.72, 1.0],
        "taillight_src": (0.0, 0.38, -2.52),
        "taillight_color": [1.0, 0.12, 0.06, 1.0],
        "hover_color": [0.25, 0.68, 1.0, 1.0],
    },
    {
        "skin_idx": 2,
        "key": "bikeb",
        "ue_dir": "Jak2_BikeB",
        "label": "Jak II Twin-Seat (Bike B)",
        "src_glb": DECOMP_JAK2 / "lwidea" / "bikeb-lod0.glb",
        "root_bone": "main_",
        "scale": 1.0,
        "mid_z_bias": 0.0,
        "seat_src": (0.0, 0.08, 0.0),
        "thrusters_src": [(0.32, 0.0, -2.42), (-0.32, 0.0, -2.42)],
        "flame_width_m": 0.42,
        "flame_length_m": 1.70,
        "thruster_core": [1.0, 0.90, 0.50, 1.0],
        "thruster_outer": [1.0, 0.35, 0.05, 1.0],
        "exhausts_src": [(0.58, -0.05, -1.25), (-0.58, -0.05, -1.25)],
        "headlight_src": (0.0, -0.04, 2.82),
        "headlight_color": [1.0, 0.90, 0.68, 1.0],
        "taillight_src": (0.0, 0.42, -2.44),
        "taillight_color": [1.0, 0.10, 0.05, 1.0],
        "hover_color": [0.25, 0.68, 1.0, 1.0],
    },
    {
        "skin_idx": 3,
        "key": "bikec",
        "ue_dir": "Jak2_BikeC",
        "label": "Jak II Sport (Bike C)",
        "src_glb": DECOMP_JAK2 / "lwidea" / "bikec-lod0.glb",
        "root_bone": "main_",
        "scale": 1.0,
        "mid_z_bias": 0.0,
        "seat_src": (0.0, -0.05, 0.10),
        "rider_y_extra_m": 0.18,
        "thrusters_src": [(0.30, -0.05, -2.28), (-0.30, -0.05, -2.28)],
        "flame_width_m": 0.44,
        "flame_length_m": 1.95,
        "thruster_core": [0.95, 0.95, 1.0, 1.0],
        "thruster_outer": [1.0, 0.48, 0.08, 1.0],
        "exhausts_src": [(0.62, 0.25, 1.45), (-0.62, 0.25, 1.45)],
        "headlight_src": (0.0, -0.14, 3.35),
        "headlight_color": [0.92, 0.96, 1.0, 1.0],
        "taillight_src": (0.0, 0.22, -2.35),
        "taillight_color": [1.0, 0.12, 0.06, 1.0],
        "hover_color": [0.30, 0.78, 1.0, 1.0],
    },
    {
        "skin_idx": 4,
        "key": "crimson_bike",
        "ue_dir": "Jak2_CrimsonBike",
        "label": "Jak II Krimzon Guard",
        "src_glb": DECOMP_JAK2 / "lwidea" / "crimson-bike-lod0.glb",
        "root_bone": "main_",
        "scale": 1.0,
        "mid_z_bias": 0.20,
        "seat_src": (0.0, 0.42, -0.17),
        "rider_y_extra_m": -0.18,
        "rider_z_extra_m": 0.12,
        "thrusters_src": [(0.28, -0.10, -3.15), (-0.28, -0.10, -3.15)],
        "flame_width_m": 0.48,
        "flame_length_m": 2.10,
        "thruster_core": [1.0, 0.72, 0.45, 1.0],
        "thruster_outer": [1.0, 0.08, 0.04, 1.0],
        "exhausts_src": [(0.65, 0.15, -1.60), (-0.65, 0.15, -1.60)],
        "headlight_src": (0.0, 0.15, 4.10),
        "headlight_color": [1.0, 0.26, 0.16, 1.0],
        "taillight_src": (0.0, 0.72, -3.10),
        "taillight_color": [1.0, 0.06, 0.04, 1.0],
        "hover_color": [1.0, 0.20, 0.10, 1.0],
    },
    {
        "skin_idx": 5,
        "key": "race_bike_a",
        "ue_dir": "Jak2_RaceBikeA",
        "label": "Jak II Class 3 Racer",
        "src_glb": DECOMP_JAK2 / "stadiumb" / "race-bike-a-lod0.glb",
        "root_bone": "main",
        "scale": 1.0,
        "mid_z_bias": 0.0,
        "seat_src": (0.0, 0.18, -1.55),
        "rider_y_extra_m": -0.16,
        "rider_z_extra_m": -0.10,
        "thrusters_src": [(0.0, -0.10, -2.96)],
        "flame_width_m": 0.46,
        "flame_length_m": 2.25,
        "thruster_core": [0.85, 0.98, 1.0, 1.0],
        "thruster_outer": [0.12, 0.55, 1.0, 1.0],
        "exhausts_src": [(0.26, -0.15, -2.05), (-0.26, -0.15, -2.05)],
        "headlight_src": (0.0, -0.05, 2.95),
        "headlight_color": [0.78, 0.92, 1.0, 1.0],
        "taillight_src": (0.0, 0.22, -2.92),
        "taillight_color": [1.0, 0.14, 0.08, 1.0],
        "hover_color": [0.18, 0.75, 1.0, 1.0],
    },
    {
        "skin_idx": 6,
        "key": "race_bike_b",
        "ue_dir": "Jak2_RaceBikeB",
        "label": "Jak II Class 2 Racer",
        "src_glb": DECOMP_JAK2 / "stadiumb" / "race-bike-b-lod0.glb",
        "root_bone": "main",
        "scale": 1.0,
        "mid_z_bias": 0.0,
        "seat_src": (0.0, 0.02, -1.55),
        "rider_y_extra_m": -0.18,
        "thrusters_src": [(0.0, -0.12, -3.25)],
        "flame_width_m": 0.48,
        "flame_length_m": 2.40,
        "thruster_core": [0.90, 1.0, 0.95, 1.0],
        "thruster_outer": [0.08, 0.72, 1.0, 1.0],
        "exhausts_src": [(0.32, -0.25, -2.35), (-0.32, -0.25, -2.35)],
        "headlight_src": (0.0, -0.05, 2.50),
        "headlight_color": [0.80, 0.95, 1.0, 1.0],
        "taillight_src": (0.0, 0.20, -3.28),
        "taillight_color": [1.0, 0.14, 0.08, 1.0],
        "hover_color": [0.12, 0.82, 1.0, 1.0],
    },
    {
        "skin_idx": 7,
        "key": "race_bike_c",
        "ue_dir": "Jak2_RaceBikeC",
        "label": "Jak II Class 1 Racer",
        "src_glb": DECOMP_JAK2 / "stadiumb" / "race-bike-c-lod0.glb",
        "root_bone": "main",
        "scale": 1.0,
        "mid_z_bias": 0.0,
        "seat_src": (0.0, -0.08, -1.52),
        "rider_y_extra_m": -0.18,
        "rider_z_extra_m": 0.04,
        "thrusters_src": [(0.0, -0.50, -3.40)],
        "flame_width_m": 0.52,
        "flame_length_m": 2.60,
        "thruster_core": [0.92, 0.98, 1.0, 1.0],
        "thruster_outer": [0.22, 0.48, 1.0, 1.0],
        "exhausts_src": [(0.48, -0.52, -2.85), (-0.48, -0.52, -2.85)],
        "headlight_src": (0.0, -0.15, 2.90),
        "headlight_color": [0.86, 0.96, 1.0, 1.0],
        "taillight_src": (0.0, 0.15, -3.42),
        "taillight_color": [1.0, 0.16, 0.08, 1.0],
        "hover_color": [0.28, 0.65, 1.0, 1.0],
    },
]


def gltf_to_ue_cm(pt: tuple[float, float, float]) -> list[float]:
    # Matches FJakCoordMath::GoalPosToUE: UE.X = OG.X, UE.Y = OG.Z, UE.Z = OG.Y
    return [round(pt[0] * 100.0, 2), round(pt[2] * 100.0, 2), round(pt[1] * 100.0, 2)]


def read_glb(path: Path) -> tuple[dict[str, Any], bytearray]:
    raw = path.read_bytes()
    magic, version, total_len = struct.unpack_from("<4sII", raw, 0)
    if magic != b"glTF" or version != 2:
        raise ValueError(f"Not a glTF 2.0 GLB: {path}")
    json_len, json_type = struct.unpack_from("<I4s", raw, 12)
    assert json_type == b"JSON"
    gltf = json.loads(raw[20 : 20 + json_len].decode("utf-8"))
    bin_off = 20 + json_len
    bin_data = bytearray()
    if bin_off + 8 <= total_len:
        bin_len, bin_type = struct.unpack_from("<I4s", raw, bin_off)
        assert bin_type == b"BIN\x00"
        bin_data = bytearray(raw[bin_off + 8 : bin_off + 8 + bin_len])
    return gltf, bin_data


def write_glb(path: Path, gltf: dict[str, Any], bin_data: bytes | bytearray) -> None:
    json_bytes = json.dumps(gltf, separators=(",", ":")).encode("utf-8")
    json_pad = (4 - (len(json_bytes) % 4)) % 4
    json_bytes += b" " * json_pad
    bin_bytes = bytes(bin_data)
    bin_pad = (4 - (len(bin_bytes) % 4)) % 4
    bin_bytes += b"\x00" * bin_pad
    total_len = 12 + 8 + len(json_bytes) + 8 + len(bin_bytes)
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, total_len))
        f.write(struct.pack("<I4s", len(json_bytes), b"JSON"))
        f.write(json_bytes)
        f.write(struct.pack("<I4s", len(bin_bytes), b"BIN\x00"))
        f.write(bin_bytes)


def mat_mul(a: list[float], b: list[float]) -> list[float]:
    out = [0.0] * 16
    for c in range(4):
        for r in range(4):
            out[c * 4 + r] = (
                a[r] * b[c * 4]
                + a[4 + r] * b[c * 4 + 1]
                + a[8 + r] * b[c * 4 + 2]
                + a[12 + r] * b[c * 4 + 3]
            )
    return out


def mat_inv_rigid(m: list[float]) -> list[float]:
    # Assumes orthonormal 3x3 upper-left
    r00, r10, r20 = m[0], m[1], m[2]
    r01, r11, r21 = m[4], m[5], m[6]
    r02, r12, r22 = m[8], m[9], m[10]
    tx, ty, tz = m[12], m[13], m[14]
    itx = -(r00 * tx + r10 * ty + r20 * tz)
    ity = -(r01 * tx + r11 * ty + r21 * tz)
    itz = -(r02 * tx + r12 * ty + r22 * tz)
    return [
        r00, r01, r02, 0.0,
        r10, r11, r12, 0.0,
        r20, r21, r22, 0.0,
        itx, ity, itz, 1.0,
    ]


def trs_to_mat(node: dict[str, Any]) -> list[float]:
    if "matrix" in node:
        return list(node["matrix"])
    t = node.get("translation", [0.0, 0.0, 0.0])
    q = node.get("rotation", [0.0, 0.0, 0.0, 1.0])
    s = node.get("scale", [1.0, 1.0, 1.0])
    x, y, z, w = q
    xx, yy, zz = x * x, y * y, z * z
    xy, xz, yz = x * y, x * z, y * z
    wx, wy, wz = w * x, w * y, w * z
    return [
        (1 - 2 * (yy + zz)) * s[0], (2 * (xy + wz)) * s[0], (2 * (xz - wy)) * s[0], 0.0,
        (2 * (xy - wz)) * s[1], (1 - 2 * (xx + zz)) * s[1], (2 * (yz + wx)) * s[1], 0.0,
        (2 * (xz + wy)) * s[2], (2 * (yz - wx)) * s[2], (1 - 2 * (xx + yy)) * s[2], 0.0,
        t[0], t[1], t[2], 1.0,
    ]


def calibrate_bike_glb(spec: dict[str, Any]) -> dict[str, Any]:
    src = spec["src_glb"]
    if not src.exists():
        raise FileNotFoundError(f"Missing source bike GLB: {src}")

    gltf, bin_data = read_glb(src)
    scale = float(spec["scale"])
    sx, sy, sz = spec["seat_src"]
    tx, ty, tz = TARGET_SEAT_REL_GLTF

    # Quick read-only pass over referenced primitive vertices to compute source hull mid-Z
    accessors = gltf["accessors"]
    bvs = gltf["bufferViews"]
    raw_mn_z = 1e9
    raw_mx_z = -1e9
    for mesh in gltf.get("meshes", []):
        for prim in mesh.get("primitives", []):
            attrs = prim.get("attributes", {})
            if "POSITION" not in attrs:
                continue
            acc = accessors[attrs["POSITION"]]
            bv = bvs[acc["bufferView"]]
            stride = bv.get("byteStride", 12)
            base_off = bv.get("byteOffset", 0) + acc.get("byteOffset", 0)
            if "indices" in prim:
                iacc = accessors[prim["indices"]]
                ibv = bvs[iacc["bufferView"]]
                ic = iacc["count"]
                ioff = ibv.get("byteOffset", 0) + iacc.get("byteOffset", 0)
                ifmt = {5121: "B", 5123: "H", 5125: "I"}[iacc["componentType"]]
                isz = struct.calcsize(ifmt)
                ist = ibv.get("byteStride", isz)
                if ist == isz:
                    v_indices = {x[0] for x in struct.iter_unpack("<" + ifmt, bin_data[ioff : ioff + ic * isz])}
                else:
                    st = struct.Struct("<" + ifmt)
                    v_indices = {st.unpack_from(bin_data, ioff + k * ist)[0] for k in range(ic)}
            else:
                v_indices = set(range(acc["count"]))
            for vi in v_indices:
                pz = struct.unpack_from("<f", bin_data, base_off + vi * stride + 8)[0]
                if pz < raw_mn_z: raw_mn_z = pz
                if pz > raw_mx_z: raw_mx_z = pz

    mid_z_src = 0.5 * (raw_mn_z + raw_mx_z)
    target_mid_z = TARGET_MID_Z_REL + float(spec.get("mid_z_bias", 0.0))
    off = (tx - sx * scale, ty - sy * scale, target_mid_z - mid_z_src * scale)

    def xform_pt(p: tuple[float, float, float] | list[float]) -> tuple[float, float, float]:
        return (p[0] * scale + off[0], p[1] * scale + off[1], p[2] * scale + off[2])

    # 1. Transform all unique POSITION accessors in-place (handle shared bufferViews carefully by tracking byte ranges)
    touched_pos_offsets: set[tuple[int, int]] = set()
    used_pos_accs: set[int] = set()
    idx_set_count = 0
    tri_count = 0
    mn = [1e9, 1e9, 1e9]
    mx = [-1e9, -1e9, -1e9]

    for mesh in gltf.get("meshes", []):
        for prim in mesh.get("primitives", []):
            attrs = prim.get("attributes", {})
            if "POSITION" not in attrs:
                continue
            pos_idx = attrs["POSITION"]
            used_pos_accs.add(pos_idx)
            acc = accessors[pos_idx]
            bv = bvs[acc["bufferView"]]
            stride = bv.get("byteStride", 12)
            base_off = bv.get("byteOffset", 0) + acc.get("byteOffset", 0)

            if "indices" in prim:
                iacc = accessors[prim["indices"]]
                ibv = bvs[iacc["bufferView"]]
                ic = iacc["count"]
                tri_count += ic // 3
                ioff = ibv.get("byteOffset", 0) + iacc.get("byteOffset", 0)
                ifmt = {5121: "B", 5123: "H", 5125: "I"}[iacc["componentType"]]
                isz = struct.calcsize(ifmt)
                ist = ibv.get("byteStride", isz)
                if ist == isz:
                    v_indices = {x[0] for x in struct.iter_unpack("<" + ifmt, bin_data[ioff : ioff + ic * isz])}
                else:
                    st = struct.Struct("<" + ifmt)
                    v_indices = {st.unpack_from(bin_data, ioff + k * ist)[0] for k in range(ic)}
            else:
                tri_count += acc["count"] // 3
                v_indices = set(range(acc["count"]))
            idx_set_count += len(v_indices)

            for vi in v_indices:
                byte_pos = base_off + vi * stride
                key = (byte_pos, 12)
                if key not in touched_pos_offsets:
                    touched_pos_offsets.add(key)
                    px, py, pz = struct.unpack_from("<3f", bin_data, byte_pos)
                    nx, ny, nz = xform_pt((px, py, pz))
                    struct.pack_into("<3f", bin_data, byte_pos, nx, ny, nz)
                else:
                    nx, ny, nz = struct.unpack_from("<3f", bin_data, byte_pos)
                if nx < mn[0]: mn[0] = nx
                if ny < mn[1]: mn[1] = ny
                if nz < mn[2]: mn[2] = nz
                if nx > mx[0]: mx[0] = nx
                if ny > mx[1]: mx[1] = ny
                if nz > mx[2]: mx[2] = nz

    # Update min/max metadata on POSITION accessors if present
    for pos_idx in used_pos_accs:
        acc = accessors[pos_idx]
        if "min" in acc and "max" in acc:
            acc.pop("min", None)
            acc.pop("max", None)

    # 2. Transform skeleton joints cleanly:
    #    Keep root_bone ("main_" / "main") at (0,0,0) with exact identity rotation;
    #    Transform every joint's world matrix by T_off * S_scale (translation only scaled+shifted, rotation kept pure),
    #    then rebuild local node matrices & inverseBindMatrices consistently.
    nodes = gltf["nodes"]
    parents: dict[int, int] = {}
    for ni, n in enumerate(nodes):
        for ch in n.get("children", []):
            parents[ch] = ni

    orig_world: dict[int, list[float]] = {}

    def get_orig_world(ni: int) -> list[float]:
        if ni not in orig_world:
            m = trs_to_mat(nodes[ni])
            if ni in parents:
                m = mat_mul(get_orig_world(parents[ni]), m)
            orig_world[ni] = m
        return orig_world[ni]

    skin = gltf["skins"][0]
    joints = skin["joints"]
    joint_set = set(joints)
    new_world: dict[int, list[float]] = {}
    for ji in joints:
        jname = nodes[ji].get("name", "")
        wm = list(get_orig_world(ji))
        if jname == spec["root_bone"]:
            # Pin root bone cleanly at (0, 0, 0) with pure identity orientation
            new_world[ji] = [
                1.0, 0.0, 0.0, 0.0,
                0.0, 1.0, 0.0, 0.0,
                0.0, 0.0, 1.0, 0.0,
                0.0, 0.0, 0.0, 1.0,
            ]
        elif jname in ("align", "prejoint"):
            new_world[ji] = [
                1.0, 0.0, 0.0, 0.0,
                0.0, 1.0, 0.0, 0.0,
                0.0, 0.0, 1.0, 0.0,
                0.0, 0.0, 0.0, 1.0,
            ]
        else:
            nx, ny, nz = xform_pt((wm[12], wm[13], wm[14]))
            wm[12], wm[13], wm[14] = nx, ny, nz
            new_world[ji] = wm

    for ji in joints:
        p = parents.get(ji)
        if p is not None and p in new_world:
            local_m = mat_mul(mat_inv_rigid(new_world[p]), new_world[ji])
        else:
            local_m = list(new_world[ji])
        n = nodes[ji]
        n.pop("translation", None)
        n.pop("rotation", None)
        n.pop("scale", None)
        n["matrix"] = [round(v, 7) if abs(v) > 1e-9 else 0.0 for v in local_m]

    # Rebuild IBMs as inv(new_world[j]) so bind-pose vertices stay EXACTLY at their transformed positions
    ibm_acc = accessors[skin["inverseBindMatrices"]]
    ibm_bv = bvs[ibm_acc["bufferView"]]
    ibm_off = ibm_bv.get("byteOffset", 0) + ibm_acc.get("byteOffset", 0)
    for k, ji in enumerate(joints):
        inv_m = mat_inv_rigid(new_world[ji])
        struct.pack_into("<16f", bin_data, ibm_off + k * 64, *inv_m)

    # Clear any baked animations so the bike stays crisp in UE5
    gltf.pop("animations", None)

    out_glb = OUT_DIR / f"jak2_{spec['key']}.glb"
    write_glb(out_glb, gltf, bin_data)

    cal_seat = xform_pt(spec["seat_src"])
    rider_off_gltf = (
        0.0,
        float(spec.get("rider_y_extra_m", 0.0)),
        (cal_seat[2] - TARGET_SEAT_REL_GLTF[2]) + float(spec.get("rider_z_extra_m", 0.0)),
    )
    rider_off_ue_cm = gltf_to_ue_cm(rider_off_gltf)
    mid_z = 0.5 * (mn[2] + mx[2])
    hitbox_front_z = RACER_HITBOX_CENTER_REL_GLTF[2] + RACER_HITBOX_RADIUS_M
    front_overhang = mx[2] - hitbox_front_z

    size_w, size_h, size_l = mx[0] - mn[0], mx[1] - mn[1], mx[2] - mn[2]
    print(
        f"[{spec['key']:12s}] scale={scale:.2f} off=({off[0]:+.3f},{off[1]:+.3f},{off[2]:+.3f}) | "
        f"W={size_w:.2f}m H={size_h:.2f}m L={size_l:.2f}m | "
        f"Z=[{mn[2]:+.2f},{mx[2]:+.2f}] midZ={mid_z:+.2f} noseOver={front_overhang:+.2f}m | "
        f"seatZ={cal_seat[2]:+.2f} riderOffUE={rider_off_ue_cm[1]:+.1f}cm | "
        f"verts={idx_set_count} tris={tri_count} -> {out_glb.name}"
    )

    # Build VFX manifest entry in calibrated UE5 cm (relative to Bones[3])
    thrusters_ue = [gltf_to_ue_cm(xform_pt(p)) for p in spec["thrusters_src"]]
    exhausts_ue = [gltf_to_ue_cm(xform_pt(p)) for p in spec["exhausts_src"]]
    headlight_ue = gltf_to_ue_cm(xform_pt(spec["headlight_src"]))
    taillight_ue = gltf_to_ue_cm(xform_pt(spec["taillight_src"]))
    hover_pt = (0.0, mn[1] + 0.10, (mn[2] + mx[2]) * 0.5)
    hover_ue = gltf_to_ue_cm(hover_pt)

    return {
        "skin_idx": spec["skin_idx"],
        "key": spec["key"],
        "ue_dir": spec["ue_dir"],
        "label": spec["label"],
        "glb": str(out_glb.relative_to(REPO_ROOT)).replace("\\", "/"),
        "scale": scale,
        "offset_gltf": [round(v, 4) for v in off],
        "seat_cal_gltf": [round(v, 4) for v in cal_seat],
        "rider_offset_ue_cm": rider_off_ue_cm,
        "bounds_gltf": {"min": [round(v, 3) for v in mn], "max": [round(v, 3) for v in mx]},
        "flame_width_cm": round(spec["flame_width_m"] * scale * 100.0, 2),
        "flame_length_cm": round(spec["flame_length_m"] * scale * 100.0, 2),
        "thrusters_ue_cm": thrusters_ue,
        "exhausts_ue_cm": exhausts_ue,
        "headlight_ue_cm": headlight_ue,
        "taillight_ue_cm": taillight_ue,
        "hover_ue_cm": hover_ue,
        "thruster_core": spec["thruster_core"],
        "thruster_outer": spec["thruster_outer"],
        "headlight_color": spec["headlight_color"],
        "taillight_color": spec["taillight_color"],
        "hover_color": spec["hover_color"],
    }


def write_and_run_blender_audit(manifest_entries: list[dict[str, Any]]) -> None:
    blender_exe = Path(r"C:\Program Files\Blender Foundation\Blender 5.3\blender.exe")
    if not blender_exe.exists():
        print("WARNING: Blender 5.3 not found; skipping visual audit sheet.")
        return

    render_script = f'''
import bpy, math, os, sys
from pathlib import Path
from mathutils import Vector

REPO_ROOT = Path(r"{REPO_ROOT}")
RACER_GLB = Path(r"{RACER_GLB}")
AUDIT_PNG = Path(r"{AUDIT_PNG}")
ENTRIES = {json.dumps(manifest_entries)}

def clear_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)

def setup_world_and_light():
    sc = bpy.context.scene
    sc.render.engine = "BLENDER_EEVEE"
    sc.render.resolution_x = 640
    sc.render.resolution_y = 360
    sc.render.image_settings.file_format = "PNG"
    w = bpy.data.worlds.new("AuditWorld")
    sc.world = w
    w.use_nodes = True
    bg = w.node_tree.nodes.get("Background")
    if bg:
        bg.inputs[0].default_value = (0.14, 0.16, 0.20, 1.0)
        bg.inputs[1].default_value = 1.1
    sun_d = bpy.data.lights.new("Sun", "SUN")
    sun_d.energy = 3.0
    sun = bpy.data.objects.new("Sun", sun_d)
    sc.collection.objects.link(sun)
    sun.rotation_euler = (math.radians(52), math.radians(12), math.radians(-35))

    fill_d = bpy.data.lights.new("Fill", "SUN")
    fill_d.energy = 1.2
    fill = bpy.data.objects.new("Fill", fill_d)
    sc.collection.objects.link(fill)
    fill.rotation_euler = (math.radians(65), 0.0, math.radians(145))

def look_at(obj, target):
    d = Vector(target) - obj.location
    obj.rotation_euler = d.to_track_quat("-Z", "Y").to_euler()

def add_racer_ghost():
    bpy.ops.import_scene.gltf(filepath=str(RACER_GLB))
    ghost_mat = bpy.data.materials.new("RacerGhost")
    ghost_mat.use_nodes = True
    bsdf = ghost_mat.node_tree.nodes.get("Principled BSDF")
    if bsdf:
        bsdf.inputs["Base Color"].default_value = (0.15, 0.90, 1.0, 1.0)
        bsdf.inputs["Emission Color"].default_value = (0.10, 0.85, 1.0, 1.0)
        bsdf.inputs["Emission Strength"].default_value = 0.8
    # racer bone 3 in Blender (Z-up, +glTF.Z -> -bl.Y) is (0.0, -1.12155, 1.500)
    for o in list(bpy.context.selected_objects):
        if o.parent is None:
            o.location = (0.0, 1.12155, -1.500)
        if o.type == "MESH":
            o.display_type = "WIRE"
            mod = o.modifiers.new("Wire", "WIREFRAME")
            mod.thickness = 0.018
            o.data.materials.clear()
            o.data.materials.append(ghost_mat)

def add_hitbox_cylinder():
    # Exact OpenGOAL 1.60m-radius vertical collision cylinder centered at target->control.trans
    # In bone-3 Blender space (Y = -glTF.Z, Z = glTF.Y): (0.0, 1.12155, 0.80)
    bpy.ops.mesh.primitive_cylinder_add(vertices=32, radius=1.60, depth=3.00, location=(0.0, 1.12155, 0.80))
    hcyl = bpy.context.active_object
    hcyl.display_type = "WIRE"
    mw = hcyl.modifiers.new("HitboxWire", "WIREFRAME")
    mw.thickness = 0.025
    hm = bpy.data.materials.new("HitboxMarker")
    hm.use_nodes = True
    hb = hm.node_tree.nodes.get("Principled BSDF")
    hb.inputs["Base Color"].default_value = (0.85, 1.0, 0.15, 1.0)
    hb.inputs["Emission Color"].default_value = (0.85, 1.0, 0.15, 1.0)
    hb.inputs["Emission Strength"].default_value = 1.6
    hcyl.data.materials.append(hm)

def add_seat_marker(seat_cal_gltf):
    # Show calibrated Jak seat marker (magenta sphere) in Blender coords: bl = (glTF.X, -glTF.Z, glTF.Y)
    sy = -float(seat_cal_gltf[2])
    sz = float(seat_cal_gltf[1])
    bpy.ops.mesh.primitive_uv_sphere_add(radius=0.14, location=(0.0, sy, sz))
    sph = bpy.context.active_object
    m = bpy.data.materials.new("SeatMarker")
    m.use_nodes = True
    b = m.node_tree.nodes.get("Principled BSDF")
    b.inputs["Base Color"].default_value = (1.0, 0.15, 0.85, 1.0)
    b.inputs["Emission Color"].default_value = (1.0, 0.15, 0.85, 1.0)
    b.inputs["Emission Strength"].default_value = 2.0
    sph.data.materials.append(m)

    # Show bone-3 handlebar origin marker (green cube)
    bpy.ops.mesh.primitive_cube_add(size=0.14, location=(0.0, 0.0, 0.0))
    cb = bpy.context.active_object
    m2 = bpy.data.materials.new("OriginMarker")
    m2.use_nodes = True
    b2 = m2.node_tree.nodes.get("Principled BSDF")
    b2.inputs["Base Color"].default_value = (0.2, 1.0, 0.25, 1.0)
    b2.inputs["Emission Color"].default_value = (0.2, 1.0, 0.25, 1.0)
    b2.inputs["Emission Strength"].default_value = 2.0
    cb.data.materials.append(m2)

    # Seated Jak torso silhouette block (semi-height guide from seat to head)
    bpy.ops.mesh.primitive_cylinder_add(radius=0.22, depth=1.35, location=(0.0, sy, sz + 0.68))
    cyl = bpy.context.active_object
    cyl.display_type = "WIRE"
    mw = cyl.modifiers.new("W", "WIREFRAME")
    mw.thickness = 0.015
    cyl.data.materials.append(m)

tmp_dir = REPO_ROOT / "logs" / "_zoomer_audit_tiles"
tmp_dir.mkdir(parents=True, exist_ok=True)
tiles = []

for entry in ENTRIES:
    clear_scene()
    setup_world_and_light()
    add_racer_ghost()
    add_hitbox_cylinder()
    add_seat_marker(entry["seat_cal_gltf"])
    bpy.ops.import_scene.gltf(filepath=str(REPO_ROOT / entry["glb"]))
    cam_d = bpy.data.cameras.new("Cam")
    cam_d.lens = 36.0
    cam = bpy.data.objects.new("Cam", cam_d)
    bpy.context.scene.collection.objects.link(cam)
    bpy.context.scene.camera = cam

    # View A: Side profile (shows forward alignment, seat height, length vs racer wireframe + 1.60m hitbox)
    cam.location = (8.8, 1.15, 0.45)
    look_at(cam, (0.0, 1.15, 0.15))
    side_p = tmp_dir / f"{{entry['key']}}_side.png"
    bpy.context.scene.render.filepath = str(side_p)
    bpy.ops.render.render(write_still=True)

    # View B: 3/4 Front-Right (forward in Blender is -Y!)
    cam.location = (6.4, -5.6, 2.8)
    look_at(cam, (0.0, 1.05, 0.0))
    q_p = tmp_dir / f"{{entry['key']}}_34.png"
    bpy.context.scene.render.filepath = str(q_p)
    bpy.ops.render.render(write_still=True)
    tiles.append((entry["label"], side_p, q_p))

    print("TILES_SAVED:", tmp_dir)
'''
    BLENDER_AUDIT_PY.parent.mkdir(parents=True, exist_ok=True)
    BLENDER_AUDIT_PY.write_text(render_script, encoding="utf-8")
    proc = subprocess.run(
        [str(blender_exe), "--background", "--python", str(BLENDER_AUDIT_PY)],
        check=False,
    )
    if proc.returncode != 0:
        raise RuntimeError(f"Blender audit render failed with exit {proc.returncode}")

    from PIL import Image, ImageDraw
    tmp_dir = REPO_ROOT / "logs" / "_zoomer_audit_tiles"
    tw, th = 640, 360
    sheet = Image.new("RGBA", (tw * 2, th * len(manifest_entries)), (18, 20, 26, 255))
    draw = ImageDraw.Draw(sheet)
    for r, entry in enumerate(manifest_entries):
        im_s = Image.open(tmp_dir / f"{entry['key']}_side.png").convert("RGBA")
        im_q = Image.open(tmp_dir / f"{entry['key']}_34.png").convert("RGBA")
        sheet.paste(im_s, (0, r * th))
        sheet.paste(im_q, (tw, r * th))
        draw.rectangle((6, r * th + 6, 515, r * th + 30), fill=(0, 0, 0, 195))
        draw.text((14, r * th + 11), f"{entry['label']} | SIDE (CYAN=JAK1, YEL=HITBOX, MAG=SEAT)", fill=(255, 225, 130, 255))
        draw.rectangle((tw + 6, r * th + 6, tw + 280, r * th + 30), fill=(0, 0, 0, 195))
        draw.text((tw + 14, r * th + 11), f"{entry['label']} | 3/4 FRONT", fill=(160, 235, 255, 255))
    AUDIT_PNG.parent.mkdir(parents=True, exist_ok=True)
    sheet.save(AUDIT_PNG)
    print("AUDIT_SHEET_SAVED:", AUDIT_PNG, sheet.size)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--skip-render", action="store_true")
    args = parser.parse_args()

    OUT_DIR.mkdir(parents=True, exist_ok=True)
    entries = []
    # Entry 0: Classic Jak 1 Zoomer reference VFX metadata
    entries_manifest = [
        {
            "skin_idx": 0,
            "key": "classic",
            "ue_dir": "",
            "label": "Classic Jak 1 Zoomer",
            "glb": "JakHybridUE/RawAssets/MercActors/racer.glb",
            "scale": 1.0,
            "offset_gltf": [0.0, 0.0, 0.0],
            "seat_cal_gltf": [0.0, 0.14, -0.68],
            "rider_offset_ue_cm": [0.0, 0.0, 0.0],
            "flame_width_cm": 34.0,
            "flame_length_cm": 115.0,
            "thrusters_ue_cm": [[0.0, -310.0, -25.0]],
            "exhausts_ue_cm": [[35.0, -180.0, -10.0], [-35.0, -180.0, -10.0]],
            "headlight_ue_cm": [0.0, 72.0, 45.0],
            "taillight_ue_cm": [0.0, -295.0, 20.0],
            "hover_ue_cm": [0.0, -110.0, -82.0],
            "thruster_core": [0.85, 0.98, 1.0, 1.0],
            "thruster_outer": [0.10, 0.72, 1.0, 1.0],
            "headlight_color": [1.0, 0.94, 0.78, 1.0],
            "taillight_color": [1.0, 0.35, 0.08, 1.0],
            "hover_color": [0.18, 0.78, 1.0, 1.0],
        }
    ]
    for spec in ZOOMER_SPECS:
        e = calibrate_bike_glb(spec)
        entries.append(e)
        entries_manifest.append(e)

    manifest_path = OUT_DIR / "zoomer_vfx_manifest.json"
    manifest_path.write_text(json.dumps({"zoomers": entries_manifest}, indent=2), encoding="utf-8")
    print(f"WROTE MANIFEST: {manifest_path} ({len(entries_manifest)} entries)")

    if not args.skip_render:
        write_and_run_blender_audit(entries)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
