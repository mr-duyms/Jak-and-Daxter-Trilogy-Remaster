"""Extract Jak II's authentic live bike (Stance 0) and race-bike/car (Stance 1)
pilot bone poses + exact Naughty Dog :seat-array[0] coordinates from Jak 2 gk.exe SHM,
for retargeting onto Jak 1 (eichar / Jak1_JakOneHighRes / all Jak 1 skins).

Outputs:
  JakHybridUE/RawAssets/ZoomerSkins/jak2_pilot_poses.json

Usage:
  python tools/capture_jak2_pilot_poses.py
"""
from __future__ import annotations

import ctypes
import json
import math
import os
import re
import struct
import subprocess
import time
from pathlib import Path
from typing import Any

import numpy as np

REPO_ROOT = Path(__file__).resolve().parents[1]
GK_EXE = REPO_ROOT / "opengoal" / "out" / "build" / "Release" / "bin" / "gk.exe"
def _resolve_jak2_proj() -> Path:
    cands: list[Path] = []
    env_root = os.environ.get("JAK_DATA_ROOT", "").strip()
    if env_root:
        cands.append(Path(env_root) / "jak2" / "data")
        cands.append(Path(env_root))
    appdata = os.environ.get("APPDATA", "")
    if appdata:
        settings = Path(appdata) / "OpenGOAL-Launcher" / "settings.json"
        if settings.exists():
            try:
                inst = json.loads(settings.read_text(encoding="utf-8")).get("installationDir", "")
                if inst:
                    cands.append(Path(inst) / "active" / "jak2" / "data")
            except Exception:
                pass
        cands.append(Path(appdata) / "OpenGOAL-Launcher" / "active" / "jak2" / "data")
    cands.append(Path.home() / "Documents" / "active" / "jak2" / "data")
    cands.append(REPO_ROOT / "gamedata" / "jak2" / "data")
    for c in cands:
        if c.exists():
            return c
    return cands[-1]


JAK2_PROJ = _resolve_jak2_proj()
CFG_DIR = REPO_ROOT / "opengoal_config"
SHADER_DIR = REPO_ROOT / "opengoal" / "game" / "graphics" / "opengl_renderer" / "shaders"
JOINT_NODES_GC = REPO_ROOT / "opengoal" / "goal_src" / "jak2" / "engine" / "data" / "joint-nodes.gc"
JAKB_GLB = REPO_ROOT / "opengoal" / "decompiler_out" / "jak2" / "levels" / "common" / "jakb-lod0.glb"
MANIFEST_JSON = REPO_ROOT / "JakHybridUE" / "RawAssets" / "ZoomerSkins" / "zoomer_vfx_manifest.json"
OUT_JSON = REPO_ROOT / "JakHybridUE" / "RawAssets" / "ZoomerSkins" / "jak2_pilot_poses.json"

GOAL_TO_UE_CM = 100.0 / 4096.0
P_SWAP = np.array([[1.0, 0.0, 0.0], [0.0, 0.0, 1.0], [0.0, 1.0, 0.0]], dtype=np.float64)

JAK_BTN_TRIANGLE = 1 << 12
JAK_BTN_CIRCLE = 1 << 13
JAK_BTN_CROSS = 1 << 14
JAK_BTN_SQUARE = 1 << 15

# Exact Naughty Dog :seat-array coordinates (OpenGOAL meters, Y-up, +Z forward)
# Source: opengoal/goal_src/jak2/levels/city/traffic/vehicle/bike.gc & car.gc & errol-chal.gc & racebike.gc
BIKE_SEATS_OG_M: dict[str, list[tuple[float, float, float]]] = {
    "bikea-lod0": [(0.0, 0.0, 0.0)],
    "bikeb-lod0": [(0.0, 757.76 / 4096.0, 1175.552 / 4096.0)],
    "bikec-lod0": [(0.0, 802.816 / 4096.0, 1318.912 / 4096.0)],
    "crimson-bike-lod0": [(0.0, 0.0, 0.0)],
}
CAR_SEATS_OG_M: dict[str, list[tuple[float, float, float]]] = {
    "cara-lod0": [
        (4079.616 / 4096.0, 819.2 / 4096.0, -311.296 / 4096.0),
        (-4079.616 / 4096.0, 819.2 / 4096.0, -311.296 / 4096.0),
    ],
    "carb-lod0": [
        (4218.88 / 4096.0, 999.424 / 4096.0, -172.032 / 4096.0),
        (-3891.2 / 4096.0, 999.424 / 4096.0, -172.032 / 4096.0),
    ],
    "carc-lod0": [
        (0.0, 761.856 / 4096.0, 1368.064 / 4096.0),
    ],
    "hellcat-lod0": [
        (5120.0 / 4096.0, 819.2 / 4096.0, 2457.6 / 4096.0),
        (-5120.0 / 4096.0, 819.2 / 4096.0, 2457.6 / 4096.0),
    ],
}

# Exact Jak II :seat-array[0] + :rider-stance for all 7 ported zoomers (skin_idx 1..7)
PORTED_BIKES: list[dict[str, Any]] = [
    {"skin_idx": 1, "key": "bikea", "stance": "bike", "og_seat_m": [0.0, 0.0, 0.0], "grip_l_ue": [56.0, 115.0, 12.0]},
    {"skin_idx": 2, "key": "bikeb", "stance": "bike", "og_seat_m": [0.0, 757.76 / 4096.0, 1175.552 / 4096.0], "grip_l_ue": [52.0, 116.0, 14.0]},
    {"skin_idx": 3, "key": "bikec", "stance": "bike", "og_seat_m": [0.0, 802.816 / 4096.0, 1318.912 / 4096.0], "grip_l_ue": [50.0, 110.0, 12.0]},
    {"skin_idx": 4, "key": "crimson_bike", "stance": "bike", "og_seat_m": [0.0, 0.0, 0.0], "grip_l_ue": [54.0, 108.0, 13.0]},
    {"skin_idx": 5, "key": "race_bike_a", "stance": "race_bike", "og_seat_m": [0.0, -409.6 / 4096.0, -4505.6 / 4096.0]},
    {"skin_idx": 6, "key": "race_bike_b", "stance": "race_bike", "og_seat_m": [0.0, -409.6 / 4096.0, -4505.6 / 4096.0]},
    {"skin_idx": 7, "key": "race_bike_c", "stance": "race_bike", "og_seat_m": [0.0, -409.6 / 4096.0, -4505.6 / 4096.0]},
]

# Dynamic Jak 1 bones that keep live animation (never overwritten by static Jak II pose)
KEEP_LIVE_BONES = {
    "browL", "browR", "eyeL", "eyeR", "mouth",
    "MhairA", "MhairB", "Learbase", "Learmid", "Rearbase", "Rearmid",
}


class MBI(ctypes.Structure):
    _fields_ = [
        ("BaseAddress", ctypes.c_void_p), ("AllocationBase", ctypes.c_void_p),
        ("AllocationProtect", ctypes.c_uint32), ("PartitionId", ctypes.c_uint16),
        ("_pad1", ctypes.c_uint16), ("RegionSize", ctypes.c_size_t),
        ("State", ctypes.c_uint32), ("Protect", ctypes.c_uint32), ("Type", ctypes.c_uint32),
    ]


def orthonormalize_cols(R: np.ndarray) -> np.ndarray:
    """Gram-Schmidt orthonormalize columns and guarantee det = +1."""
    x = R[:, 0].astype(np.float64)
    nx = np.linalg.norm(x)
    x = x / nx if nx > 1e-8 else np.array([1.0, 0.0, 0.0])
    y = R[:, 1] - np.dot(R[:, 1], x) * x
    ny = np.linalg.norm(y)
    y = y / ny if ny > 1e-8 else np.cross(np.array([0.0, 0.0, 1.0]), x)
    y /= np.linalg.norm(y)
    z = np.cross(x, y)
    nz = np.linalg.norm(z)
    z = z / nz if nz > 1e-8 else np.array([0.0, 0.0, 1.0])
    return np.column_stack((x, y, z))


def mat3_to_quat_xyzw(R: np.ndarray) -> np.ndarray:
    """Convert a proper 3x3 column-vector rotation matrix (det=+1) to Hamilton [qx, qy, qz, qw]."""
    tr = R[0, 0] + R[1, 1] + R[2, 2]
    if tr > 0.0:
        s = math.sqrt(tr + 1.0) * 2.0
        w = 0.25 * s
        x = (R[2, 1] - R[1, 2]) / s
        y = (R[0, 2] - R[2, 0]) / s
        z = (R[1, 0] - R[0, 1]) / s
    elif R[0, 0] > R[1, 1] and R[0, 0] > R[2, 2]:
        s = math.sqrt(1.0 + R[0, 0] - R[1, 1] - R[2, 2]) * 2.0
        w = (R[2, 1] - R[1, 2]) / s
        x = 0.25 * s
        y = (R[0, 1] + R[1, 0]) / s
        z = (R[0, 2] + R[2, 0]) / s
    elif R[1, 1] > R[2, 2]:
        s = math.sqrt(1.0 + R[1, 1] - R[0, 0] - R[2, 2]) * 2.0
        w = (R[0, 2] - R[2, 0]) / s
        x = (R[0, 1] + R[1, 0]) / s
        y = 0.25 * s
        z = (R[1, 2] + R[2, 1]) / s
    else:
        s = math.sqrt(1.0 + R[2, 2] - R[0, 0] - R[1, 1]) * 2.0
        w = (R[1, 0] - R[0, 1]) / s
        x = (R[0, 2] + R[2, 0]) / s
        y = (R[1, 2] + R[2, 1]) / s
        z = 0.25 * s
    q = np.array([x, y, z, w], dtype=np.float64)
    q /= np.linalg.norm(q)
    return q


def quat_rotate(q: np.ndarray, v: np.ndarray) -> np.ndarray:
    qv = q[:3]
    qw = q[3]
    t = 2.0 * np.cross(qv, v)
    return v + qw * t + np.cross(qv, t)


def load_jakb_bone_map_and_bind() -> tuple[dict[int, str], dict[str, np.ndarray]]:
    # 1. Exact OpenGOAL bone index -> name from joint-nodes.gc
    idx_to_name: dict[int, str] = {}
    pat = re.compile(r'\(def-joint-node\s+jakb-lod0-jg\s+"([^"]+)"\s+(\d+)\)')
    for line in JOINT_NODES_GC.read_text(encoding="utf-8").splitlines():
        m = pat.search(line)
        if m:
            idx_to_name[int(m.group(2))] = m.group(1)
    # Also ensure index 3 = main (or check)
    idx_to_name.setdefault(1, "align")
    idx_to_name.setdefault(2, "prejoint")
    idx_to_name.setdefault(3, "main")
    print(f"Loaded {len(idx_to_name)} jakb-lod0-jg joint names from joint-nodes.gc")

    # 2. Exact rest-pose bind rotation in UE5 column-vector convention from jakb-lod0.glb
    raw = JAKB_GLB.read_bytes()
    jlen = struct.unpack_from("<I", raw, 12)[0]
    g = json.loads(raw[20 : 20 + jlen])
    boff = 20 + jlen
    blen = struct.unpack_from("<I", raw, boff)[0]
    bdata = raw[boff + 8 : boff + 8 + blen]
    nodes = g["nodes"]
    skin = g["skins"][0]
    acc = g["accessors"][skin["inverseBindMatrices"]]
    bv = g["bufferViews"][acc["bufferView"]]
    off = bv.get("byteOffset", 0) + acc.get("byteOffset", 0)

    bind_r_ue: dict[str, np.ndarray] = {}
    for i, ni in enumerate(skin["joints"]):
        name = nodes[ni].get("name", "")
        ibm = np.array(struct.unpack_from("<16f", bdata, off + i * 64), dtype=np.float64).reshape(4, 4).T
        wb = np.linalg.inv(ibm)
        r_og_col = orthonormalize_cols(wb[:3, :3])
        r_ue_col = orthonormalize_cols(P_SWAP @ r_og_col @ P_SWAP)
        bind_r_ue[name] = r_ue_col

    # Sanity check: main is identity, hips is proper orthonormal rotation (det=+1)
    main_err = float(np.max(np.abs(bind_r_ue["main"] - np.eye(3))))
    hips_det = float(np.linalg.det(bind_r_ue["hips"]))
    print(f"  Bind check main: max|R - I| = {main_err:.6f} | hips det={hips_det:+.6f}")
    assert main_err < 1e-3, "main bind rotation not identity!"
    assert abs(hips_det - 1.0) < 1e-4, "hips bind rotation not proper!"
    return idx_to_name, bind_r_ue


def og_mat4_to_ue_col(m_floats: tuple[float, ...]) -> tuple[np.ndarray, np.ndarray]:
    """Convert OpenGOAL row-major 4x4 (16 floats) to UE5 (R_col_3x3, pos_ue_cm).
    Matches FJakCoordMath::GoalMat4ToUEMatrix exactly:
      AxisX = GoalDirToUE(row0)
      AxisY = GoalDirToUE(row2)
      AxisZ = GoalDirToUE(row1)
      Origin = GoalPosToUE(row3)
    """
    ax = np.array([m_floats[0], m_floats[2], m_floats[1]], dtype=np.float64)
    ay = np.array([m_floats[8], m_floats[10], m_floats[9]], dtype=np.float64)
    az = np.array([m_floats[4], m_floats[6], m_floats[5]], dtype=np.float64)
    pos = np.array([m_floats[12], m_floats[14], m_floats[13]], dtype=np.float64) * GOAL_TO_UE_CM
    R_col = orthonormalize_cols(np.column_stack((ax, ay, az)))
    return R_col, pos


def og_pos_to_ue_cm(p: tuple[float, float, float]) -> np.ndarray:
    return np.array([p[0] * 100.0, p[2] * 100.0, p[1] * 100.0], dtype=np.float64)


class Jak2Shm:
    def __init__(self) -> None:
        self.k32 = ctypes.windll.kernel32
        self.k32.OpenFileMappingW.restype = ctypes.c_void_p
        self.k32.MapViewOfFile.restype = ctypes.c_void_p
        self.k32.MapViewOfFile.argtypes = [ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_size_t]
        self.k32.UnmapViewOfFile.argtypes = [ctypes.c_void_p]
        self.k32.CloseHandle.argtypes = [ctypes.c_void_p]
        self.k32.VirtualQuery.argtypes = [ctypes.c_void_p, ctypes.POINTER(MBI), ctypes.c_size_t]
        self.proc: subprocess.Popen | None = None
        self.hmap = None
        self.ptr = None
        self.buf = None
        self.shm_size = 0
        self.slots_off = 192
        self.slot_size = 668608
        self.actors_off = 928
        self.bone_pool_off = 928 + 256 * 272 + 1536 * 48
        self.cmd_seq = 0

    def start(self) -> None:
        env = os.environ.copy()
        env["JAK_SHADER_DIR"] = str(SHADER_DIR)
        self.proc = subprocess.Popen(
            [str(GK_EXE), "--ue-bridge", "-g", "jak2", "--proj-path", str(JAK2_PROJ), "--config-path", str(CFG_DIR), "--", "-boot", "-fakeiso", "-debug"],
            cwd=str(GK_EXE.parent), env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        )
        for _ in range(120):
            time.sleep(0.15)
            if self.proc.poll() is not None:
                raise RuntimeError(f"gk.exe exited early with {self.proc.returncode}")
            h = self.k32.OpenFileMappingW(0xF001F, False, "Local\\JakPoC_HybridUE5_SHM_v1")
            if h:
                p = self.k32.MapViewOfFile(h, 0xF001F, 0, 0, 0)
                if p:
                    mbi = MBI()
                    self.k32.VirtualQuery(p, ctypes.byref(mbi), ctypes.sizeof(mbi))
                    hdr = (ctypes.c_uint32 * 8).from_address(p)
                    if hdr[0] == 0x4A414B35 and hdr[3] == 1:
                        self.hmap, self.ptr, self.shm_size = h, p, mbi.RegionSize
                        self.buf = (ctypes.c_char * self.shm_size).from_address(p)
                        print(f"Connected Jak 2 SHM: size={self.shm_size} ver={hdr[1]} pid={hdr[2]} game={hdr[6]}")
                        break
                    self.k32.UnmapViewOfFile(p)
                self.k32.CloseHandle(h)
        if not self.ptr:
            raise RuntimeError("Failed to connect to Jak 2 SHM")
        self.calibrate_offsets()

    def calibrate_offsets(self) -> None:
        # Wait until frame_seq >= 150
        for _ in range(150):
            pub = struct.unpack_from("<I", self.buf, 16)[0]
            base = self.slots_off + pub * self.slot_size
            fseq = struct.unpack_from("<Q", self.buf, base)[0]
            if 150 <= fseq < 1_000_000:
                break
            time.sleep(0.1)
        # Verify slot_size using published_slot transitions
        # Compute theoretical slot size: 192 hdr+input -> align64(16+128+768+16 + 256*272 + 1536*48 + 4096*64 + 4096*64)
        # Verify actors_off = 928 or scan around 928 for aligned actor struct!
        pub = struct.unpack_from("<I", self.buf, 16)[0]
        base = self.slots_off + pub * self.slot_size
        acnt, bused = struct.unpack_from("<II", self.buf, base + 912)
        print(f"Calibrated base={base} (pub={pub}): actor_count={acnt}, bone_pool_used={bused} at +912")
        if not (0 <= acnt <= 256 and 0 <= bused <= 4096):
            # Scan nearby 16-byte aligned offsets for (acnt, bused, scnt, pad)
            s = bytes(self.buf[base : base + 2000])
            for off in range(700, 1200, 16):
                a, b, c = struct.unpack_from("<III", s, off)
                if 1 <= a <= 256 and 1 <= b <= 4096 and c <= 1536:
                    # Check if actors[0].model_name looks like ascii
                    nm = s[off + 16 + 192 : off + 16 + 240].split(b"\x00")[0]
                    if len(nm) >= 3 and all(32 <= ch < 127 for ch in nm):
                        self.actors_off = off + 16
                        self.bone_pool_off = self.actors_off + 256 * 272 + 1536 * 48
                        print(f"Auto-detected actors_off={self.actors_off}, bone_pool_off={self.bone_pool_off} (first={nm.decode()})")
                        break

    def set_input(self, btns: int = 0, lx: int = 127, ly: int = 127, rx: int = 127, ry: int = 127, warp: str | None = None) -> None:
        self.cmd_seq += 1
        flags = 1  # JAK_INPUT_UE_CONNECTED
        struct.pack_into("<QIIHBBBB", self.buf, 64, self.cmd_seq, os.getpid(), flags, btns, lx, ly, rx, ry)
        if warp is not None:
            struct.pack_into("<II64s", self.buf, 64 + 36, self.cmd_seq, 5, warp.encode("ascii"))

    def read_frame(self) -> tuple[int, np.ndarray, np.ndarray, np.ndarray, dict[str, list[dict[str, Any]]], bytes]:
        pub = struct.unpack_from("<I", self.buf, 16)[0]
        base = self.slots_off + pub * self.slot_size
        sbytes = bytes(self.buf[base : base + self.slot_size])
        fseq = struct.unpack_from("<Q", sbytes, 0)[0]
        cam_pos = np.array(struct.unpack_from("<3f", sbytes, 16), dtype=np.float64)
        cam_rot = np.array(struct.unpack_from("<16f", sbytes, 32), dtype=np.float64).reshape(4, 4)
        # Camera forward in OpenGOAL: row 2 of inv_camera_rot -> convert to UE
        cam_fwd_og = cam_rot[2, :3]
        cam_fwd_ue = np.array([cam_fwd_og[0], cam_fwd_og[2], cam_fwd_og[1]], dtype=np.float64)
        cam_fwd_ue[2] = 0.0
        n = np.linalg.norm(cam_fwd_ue)
        cam_fwd_ue = cam_fwd_ue / n if n > 1e-6 else np.array([0.0, 1.0, 0.0])
        cam_pos_ue = np.array([cam_pos[0], cam_pos[2], cam_pos[1]], dtype=np.float64) * GOAL_TO_UE_CM

        acnt, bused = struct.unpack_from("<II", sbytes, self.actors_off - 16)
        acnt = min(acnt, 256)
        by_name: dict[str, list[dict[str, Any]]] = {}
        for i in range(acnt):
            aoff = self.actors_off + i * 272
            aid, mhash, flags, boff, bcnt = struct.unpack_from("<IIIHH", sbytes, aoff)
            if not (flags & 1) or bcnt <= 3 or boff + bcnt > 4096:
                continue
            name = sbytes[aoff + 192 : aoff + 240].split(b"\x00")[0].decode("ascii", errors="ignore")
            b_start = self.bone_pool_off + boff * 64
            mats = [struct.unpack_from("<16f", sbytes, b_start + k * 64) for k in range(bcnt)]
            r3, p3 = og_mat4_to_ue_col(mats[3])
            by_name.setdefault(name, []).append({"id": aid, "bcnt": bcnt, "mats": mats, "r3": r3, "p3": p3})
        return fseq, cam_pos_ue, cam_fwd_ue, by_name, sbytes

    def close(self) -> None:
        if self.ptr:
            self.k32.UnmapViewOfFile(self.ptr)
            self.ptr = None
        if self.hmap:
            self.k32.CloseHandle(self.hmap)
            self.hmap = None
        if self.proc:
            self.proc.terminate()
            try:
                self.proc.wait(timeout=4)
            except Exception:
                self.proc.kill()
            self.proc = None


def steer_toward(cam_fwd_ue: np.ndarray, jak_pos_ue: np.ndarray, target_pos_ue: np.ndarray) -> tuple[int, int]:
    to_t = target_pos_ue - jak_pos_ue
    to_t[2] = 0.0
    n = np.linalg.norm(to_t)
    if n < 1e-4:
        return 127, 127
    to_t /= n
    # UE5 left-handed: Up x Fwd = Right (cross((0,0,1), (fx,fy,0)) = (-fy, fx, 0))
    cam_right = np.array([-cam_fwd_ue[1], cam_fwd_ue[0], 0.0], dtype=np.float64)
    fwd_amt = float(np.dot(to_t, cam_fwd_ue))
    right_amt = float(np.dot(to_t, cam_right))
    lx = int(max(0, min(255, round(127.0 + right_amt * 120.0))))
    ly = int(max(0, min(255, round(127.0 - fwd_amt * 120.0))))
    return lx, ly


def snapshot_pose(
    jakb: dict[str, Any],
    veh: dict[str, Any],
    seat_og_m: tuple[float, float, float],
    idx_to_name: dict[int, str],
    bind_r_ue: dict[str, np.ndarray],
) -> dict[str, Any]:
    r_veh, p_veh = veh["r3"], veh["p3"]
    # Verify vehicle uprightness
    up_dot = float(r_veh[2, 2])
    r_seat = r_veh
    p_seat = p_veh + r_veh @ og_pos_to_ue_cm(seat_og_m)

    # Extract jakb hips & all named bones
    hips_idx = 26
    r_hips_w, p_hips_w = og_mat4_to_ue_col(jakb["mats"][hips_idx])
    hips_pos_seat = (r_seat.T @ (p_hips_w - p_seat)).tolist()

    bones_out: dict[str, list[float]] = {}
    for bi in range(1, min(64, jakb["bcnt"])):
        name = idx_to_name.get(bi)
        if not name or name not in bind_r_ue:
            continue
        r_b_w, _ = og_mat4_to_ue_col(jakb["mats"][bi])
        r_pose_rel = r_seat.T @ r_b_w
        r_anim_rel = orthonormalize_cols(r_pose_rel @ bind_r_ue[name].T)
        q = mat3_to_quat_xyzw(r_anim_rel)
        # Strict math assertion: quat rotates basis vectors onto R_anim_rel columns
        for col in range(3):
            e = np.zeros(3)
            e[col] = 1.0
            err = float(np.linalg.norm(quat_rotate(q, e) - r_anim_rel[:, col]))
            assert err < 1e-4, f"Quat mismatch on {name} col {col}: {err}"
        bones_out[name] = [round(float(v), 6) for v in q]

    # Diagnostics: hands & knees relative to seat
    _, p_lh = og_mat4_to_ue_col(jakb["mats"][17])
    _, p_rh = og_mat4_to_ue_col(jakb["mats"][21])
    _, p_lt = og_mat4_to_ue_col(jakb["mats"][27])
    _, p_lk = og_mat4_to_ue_col(jakb["mats"][28])
    _, p_la = og_mat4_to_ue_col(jakb["mats"][29])
    v1 = p_lt - p_lk
    v2 = p_la - p_lk
    knee_deg = math.degrees(math.acos(max(-1.0, min(1.0, float(np.dot(v1, v2) / (np.linalg.norm(v1) * np.linalg.norm(v2)))))))
    return {
        "hips_pos_ue": [round(float(v), 3) for v in hips_pos_seat],
        "bones": bones_out,
        "_diag": {
            "veh_up_dot": round(up_dot, 3),
            "lhand_seat_cm": [round(float(v), 1) for v in (r_seat.T @ (p_lh - p_seat))],
            "rhand_seat_cm": [round(float(v), 1) for v in (r_seat.T @ (p_rh - p_seat))],
            "lthigh_ankle_cm": round(float(np.linalg.norm(p_lt - p_la)), 1),
            "knee_angle_deg": round(knee_deg, 1),
        },
    }


def capture_vehicle_stance(
    shm: Jak2Shm,
    warps: list[str],
    seat_table: dict[str, list[tuple[float, float, float]]],
    stance_label: str,
    idx_to_name: dict[int, str],
    bind_r_ue: dict[str, np.ndarray],
) -> dict[str, Any]:
    for warp in warps:
        print(f"\n[{stance_label}] Warping to '{warp}'...")
        shm.set_input(warp=warp)
        time.sleep(3.5)

        mounted_veh_name = None
        mounted_veh_id = None
        mounted_seat = None
        t_start = time.time()
        tick = 0
        stable_frames = 0
        prev_hips_local = None
        while time.time() - t_start < 28.0:
            tick += 1
            fseq, cam_p, cam_f, by_name, _ = shm.read_frame()
            jakbs = by_name.get("jakb-lod0", [])
            if not jakbs:
                shm.set_input()
                time.sleep(0.10)
                continue
            jakb = jakbs[0]
            j_pos = jakb["p3"]
            _, p_hips = og_mat4_to_ue_col(jakb["mats"][26])
            _, p_lt = og_mat4_to_ue_col(jakb["mats"][27])
            _, p_lk = og_mat4_to_ue_col(jakb["mats"][28])
            _, p_la = og_mat4_to_ue_col(jakb["mats"][29])
            thigh_ankle = float(np.linalg.norm(p_lt - p_la))
            v1, v2 = p_lt - p_lk, p_la - p_lk
            knee_deg = math.degrees(math.acos(max(-1.0, min(1.0, float(np.dot(v1, v2) / (np.linalg.norm(v1) * np.linalg.norm(v2)))))))

            # Collect candidate vehicles
            cands = []
            for vname, seats in seat_table.items():
                for v in by_name.get(vname, []):
                    d = float(np.linalg.norm((v["p3"] - j_pos)[:2]))
                    fwd_dot = float(np.dot(v["r3"][:2, 1], jakb["r3"][:2, 1]))
                    cands.append((d, fwd_dot, vname, v, seats))
            cands.sort(key=lambda t: t[0])

            if tick % 12 == 1:
                extra = ""
                if cands:
                    _d, _fd, _vn, _v, _seats = cands[0]
                    _bs = min(_seats, key=lambda s: float(np.linalg.norm((_v["p3"] + _v["r3"] @ og_pos_to_ue_cm(s)) - p_hips)))
                    _sd = float(np.linalg.norm((_v["p3"] + _v["r3"] @ og_pos_to_ue_cm(_bs)) - p_hips))
                    extra = f" sd={_sd:.0f} jup={jakb['r3'][2,2]:.2f} vup={_v['r3'][2,2]:.2f}"
                summary = [(c[2], round(c[0], 0), round(c[1], 2)) for c in cands[:3]]
                print(f"  tick={tick} seq={fseq} ta={thigh_ankle:.1f} knee={knee_deg:.0f} stable={stable_frames}{extra} nearest={summary}")

            if cands:
                d, fwd_dot, vname, v, seats = cands[0]
                best_seat = min(seats, key=lambda s: float(np.linalg.norm((v["p3"] + v["r3"] @ og_pos_to_ue_cm(s)) - p_hips)))
                p_seat = v["p3"] + v["r3"] @ og_pos_to_ue_cm(best_seat)
                hips_local = v["r3"].T @ (p_hips - p_seat)
                seat_dist = float(np.linalg.norm(hips_local))
                veh_up = float(v["r3"][2, 2])
                jak_up = float(jakb["r3"][2, 2])

                # Strict seated check: upright vehicle, close to seat, knees bent, AND stable!
                # Note: in Stance 1 (car / race-bike), jakb's bone-3 `main` pitches ~57 deg back -> jak_up & fwd_dot ~ 0.54!
                is_seated = (
                    veh_up > 0.85 and jak_up > 0.35 and
                    fwd_dot > 0.35 and d < 160.0 and seat_dist < 160.0 and
                    knee_deg < 135.0
                )
                if is_seated:
                    if prev_hips_local is not None and float(np.linalg.norm(hips_local - prev_hips_local)) < 8.0:
                        stable_frames += 1
                    else:
                        stable_frames = 1
                    prev_hips_local = hips_local
                    # Stop pressing buttons while settling into target-pilot-stance!
                    shm.set_input(btns=0, lx=127, ly=127)
                    if stable_frames >= 10:
                        print(f"  CONFIRMED SEATED on {vname} (id={v['id']})! seat_dist={seat_dist:.1f}cm dot={fwd_dot:.2f} jup={jak_up:.2f} knee={knee_deg:.1f}deg hips_local={np.round(hips_local,1)}")
                        mounted_veh_name = vname
                        mounted_veh_id = v["id"]
                        mounted_seat = best_seat
                        break
                    time.sleep(0.08)
                    continue
                else:
                    stable_frames = 0
                    prev_hips_local = None

                lx, ly = steer_toward(cam_f, j_pos, v["p3"])
                # Only pulse TRIANGLE when close and NOT already inside seat_dist < 140
                btn = JAK_BTN_TRIANGLE if (d < 550.0 and seat_dist >= 140.0 and (tick % 5) == 0) else 0
                shm.set_input(btns=btn, lx=lx, ly=ly)
            else:
                stable_frames = 0
                prev_hips_local = None
                shm.set_input()
            time.sleep(0.09)

        if mounted_veh_name is None:
            print(f"  Could not confirm seated on '{warp}', trying next warp...")
            continue

        # Capture center, left, right poses; assert hips stays seated on the EXACT vehicle!
        out: dict[str, Any] = {"source_vehicle": mounted_veh_name, "source_seat_og_m": list(mounted_seat)}
        ok = True
        for pose_name, lx, settle_s in [("center", 127, 0.35), ("left", 0, 0.50), ("right", 255, 0.55)]:
            t0 = time.time()
            while time.time() - t0 < settle_s:
                shm.set_input(btns=0, lx=lx, ly=127)
                time.sleep(0.05)
            _, _, _, by_name, _ = shm.read_frame()
            jakb = by_name["jakb-lod0"][0]
            veh = next((v for v in by_name.get(mounted_veh_name, []) if v["id"] == mounted_veh_id), None)
            if veh is None:
                print(f"  LOST vehicle {mounted_veh_name} during {pose_name}!")
                ok = False
                break
            snap = snapshot_pose(jakb, veh, mounted_seat, idx_to_name, bind_r_ue)
            hips_dist = float(np.linalg.norm(np.array(snap["hips_pos_ue"])))
            diag = snap["_diag"]
            print(f"  Captured {stance_label}.{pose_name}: hips={snap['hips_pos_ue']} (dist={hips_dist:.1f}cm) diag={diag}")
            if hips_dist > 140.0:
                print(f"  REJECTED {stance_label}.{pose_name}: rider left seat (dist={hips_dist:.1f}cm)!")
                ok = False
                break
            if pose_name == "center":
                lh, rh = diag["lhand_seat_cm"], diag["rhand_seat_cm"]
                if abs(lh[0] + rh[0]) > 22.0 or abs(lh[1] - rh[1]) > 22.0 or abs(lh[2] - rh[2]) > 22.0:
                    print(f"  REJECTED {stance_label}.center: asymmetric hands lh={lh} rh={rh}!")
                    ok = False
                    break
            snap.pop("_diag", None)
            out[pose_name] = snap
        if not ok:
            print(f"  Retrying stance '{stance_label}' on next warp...")
            continue
        # Dismount cleanly before next stance capture
        shm.set_input(btns=JAK_BTN_TRIANGLE)
        time.sleep(0.3)
        shm.set_input()
        time.sleep(1.0)
        return out

    raise RuntimeError(f"Failed to capture stance '{stance_label}' across warps={warps}")


def main() -> None:
    idx_to_name, bind_r_ue = load_jakb_bone_map_and_bind()
    manifest = json.loads(MANIFEST_JSON.read_text(encoding="utf-8"))
    by_skin = {e["skin_idx"]: e for e in manifest["zoomers"]}

    shm = Jak2Shm()
    try:
        shm.start()
        bike_stance = capture_vehicle_stance(
            shm,
            ["ctyport-hiphog", "ctyport-errol-race-retry"],
            BIKE_SEATS_OG_M,
            "bike",
            idx_to_name,
            bind_r_ue,
        )
        race_stance = capture_vehicle_stance(
            shm,
            ["ctyport-errol-race-retry", "ctyport-hiphog", "ctymarka-burning-bush"],
            CAR_SEATS_OG_M,
            "race_bike",
            idx_to_name,
            bind_r_ue,
        )
    finally:
        shm.close()

    # Build per-bike exact Naughty Dog seat calibration table using zoomer_vfx_manifest.json offset_gltf
    bikes_out: dict[str, Any] = {}
    print("\n=== Ported Zoomer Exact Seat Calibration (UE5 cm) ===")
    for b in PORTED_BIKES:
        m = by_skin[b["skin_idx"]]
        off_g = m["offset_gltf"]
        s_og = b["og_seat_m"]
        # glTF coords = og_seat_m + offset_gltf (scale=1.0)
        seat_g = (s_og[0] + off_g[0], s_og[1] + off_g[1], s_og[2] + off_g[2])
        seat_ue = [round(seat_g[0] * 100.0, 2), round(seat_g[2] * 100.0, 2), round(seat_g[1] * 100.0, 2)]
        bikes_out[str(b["skin_idx"])] = {
            "key": b["key"],
            "stance": b["stance"],
            "og_seat_m": [round(v, 4) for v in s_og],
            "seat_cal_ue_cm": seat_ue,
        }
        print(f"  skin {b['skin_idx']} ({b['key']:12s}): stance={b['stance']:9s} seat_cal_ue_cm={seat_ue}")

    result = {
        "version": 1,
        "source": "Jak 2 live OpenGOAL SHM + bike.gc/car.gc/errol-chal.gc/racebike.gc :seat-array[0]",
        "keep_live_bones": sorted(KEEP_LIVE_BONES),
        "stances": {
            "bike": bike_stance,
            "race_bike": race_stance,
        },
        "bikes": bikes_out,
    }
    OUT_JSON.write_text(json.dumps(result, indent=2), encoding="utf-8")
    print(f"\nWrote {OUT_JSON} ({OUT_JSON.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
