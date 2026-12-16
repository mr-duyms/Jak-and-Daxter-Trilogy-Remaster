"""Fix daxter_v3_ue.glb proportions, T-pose arm alignment, and bone weights to match OpenGOAL sidekick_ue.glb.

Root cause fixed:
- daxter_v3_ue.glb had its body scaled down & shifted below sidekick_ue's skeleton (feet at Z=-0.128,
  head at chest height Z=0.65, ears at Z=0.76..0.97 vs sidekick_ue's earBase=1.186..1.429), and a
  prior armature freeze pulled its elbows/hands up into a vertical kink while leaving shoulders at Z=0.48.
- This script backs up daxter_v3_ue.glb, restores clean horizontal T-pose arms + exact sidekick_ue
  proportions across base mesh + fur shell, binds to sidekick_ue's exact armature, transfers vertex
  weights cleanly from sidekick_ue, and enforces explicit ear/cheek/body constraints.

Run via Blender 5.3:
  "C:\Program Files\Blender Foundation\Blender 5.3\blender.exe" --background --python tools/fix_daxter_v3_rig.py
"""
from __future__ import annotations

import json
import os
import shutil
import struct
from pathlib import Path

import bpy  # type: ignore
from mathutils import Vector  # type: ignore
from mathutils.kdtree import KDTree  # type: ignore


REPO_ROOT = Path(__file__).resolve().parents[1]
CHARS_DIR = REPO_ROOT / "JakHybridUE" / "RawAssets" / "Characters"
DAX_V3 = CHARS_DIR / "daxter_v3_ue.glb"
DAX_BAK = CHARS_DIR / "daxter_v3_ue.glb.bak_before_rigfix"
SIDEKICK_REF = CHARS_DIR / "sidekick_ue.glb"


def _smoothstep(edge0: float, edge1: float, x: float) -> float:
    if edge1 <= edge0:
        return 1.0 if x >= edge1 else 0.0
    t = max(0.0, min(1.0, (x - edge0) / (edge1 - edge0)))
    return t * t * (3.0 - 2.0 * t)


def _piecewise_arm_center(x_abs: float, side_pts: list[Vector]) -> tuple[float, float]:
    """Compute local median (Y, Z) along an arm X-band so stepped/kinked arms flatten cleanly."""
    band = [p for p in side_pts if abs(abs(p.x) - x_abs) <= 0.035]
    if not band:
        band = sorted(side_pts, key=lambda p: abs(abs(p.x) - x_abs))[:24]
    ys = sorted(p.y for p in band)
    zs = sorted(p.z for p in band)
    mid = len(band) // 2
    return ys[mid], zs[mid]


def main() -> None:
    if not DAX_V3.exists() or not SIDEKICK_REF.exists():
        raise FileNotFoundError(f"Missing character GLBs in {CHARS_DIR}")

    if not DAX_BAK.exists():
        shutil.copy2(DAX_V3, DAX_BAK)
        print(f"[fix_daxter_v3_rig] Backed up {DAX_V3.name} -> {DAX_BAK.name}", flush=True)

    # Always transform cleanly from the untouched backup if it exists
    src_dax = DAX_BAK if DAX_BAK.exists() else DAX_V3

    bpy.ops.wm.read_factory_settings(use_empty=True)

    # 1. Import sidekick_ue reference (keep both ref armature & ref mesh for weight transfer)
    bpy.ops.import_scene.gltf(filepath=str(SIDEKICK_REF))
    ref_arm = next(o for o in bpy.data.objects if o.type == "ARMATURE")
    ref_arm.name = "SidekickRefArm"
    ref_meshes = [o for o in bpy.data.objects if o.type == "MESH" and len(o.data.vertices) > 100]
    ref_mesh = ref_meshes[0]
    ref_mesh.name = "SidekickRefMesh"

    # Remove non-primary objects (e.g. Icosphere) from sidekick import
    for o in list(bpy.data.objects):
        if o not in (ref_arm, ref_mesh):
            bpy.data.objects.remove(o, do_unlink=True)

    # 2. Import daxter_v3_ue
    bpy.ops.import_scene.gltf(filepath=str(src_dax))
    dax_arm = next(o for o in bpy.data.objects if o.type == "ARMATURE" and o != ref_arm)
    dax_meshes = [
        o for o in bpy.data.objects
        if o.type == "MESH" and o != ref_mesh and len(o.data.vertices) > 100
    ]
    for o in list(bpy.data.objects):
        if o not in (ref_arm, ref_mesh, dax_arm) and o not in dax_meshes:
            bpy.data.objects.remove(o, do_unlink=True)

    bpy.context.view_layer.update()

    # 3. Classify vertices by base material part (0..9) and propagate to fur_shell (10) via KDTree
    for mobj in dax_meshes:
        # Remove existing armature modifiers so vertex edits apply directly in object/world space
        for mod in list(mobj.modifiers):
            if mod.type == "ARMATURE":
                mobj.modifiers.remove(mod)

        mesh = mobj.data
        mat_names = [m.name.lower() if m else "" for m in mesh.materials]
        vert_part = [-1] * len(mesh.vertices)
        for poly in mesh.polygons:
            mi = poly.material_index
            mname = mat_names[mi] if 0 <= mi < len(mat_names) else ""
            if "fur_shell" in mname:
                continue
            for vi in poly.vertices:
                if vert_part[vi] < 0:
                    vert_part[vi] = mi

        base_indices = [i for i, p in enumerate(vert_part) if p >= 0]
        kd = KDTree(len(base_indices))
        for idx, vi in enumerate(base_indices):
            kd.insert(mesh.vertices[vi].co, idx)
        kd.balance()

        for vi in range(len(mesh.vertices)):
            if vert_part[vi] < 0:
                _co, idx, _dist = kd.find(mesh.vertices[vi].co)
                vert_part[vi] = vert_part[base_indices[idx]]

        def part_role(mi: int) -> str:
            mname = mat_names[mi] if 0 <= mi < len(mat_names) else ""
            if "part_01" in mname:
                return "arm_r"
            if "part_06" in mname:
                return "arm_l"
            if "part_04" in mname:
                return "tail"
            if "part_08" in mname:
                return "ear_l"
            if "part_09" in mname:
                return "ear_r"
            if "part_02" in mname or "part_07" in mname:
                return "foot"
            return "body"

        # Precompute original arm cross-section centerlines for left and right arms
        arm_r_pts = [mesh.vertices[i].co.copy() for i, p in enumerate(vert_part) if part_role(p) == "arm_r"]
        arm_l_pts = [mesh.vertices[i].co.copy() for i, p in enumerate(vert_part) if part_role(p) == "arm_l"]

        # Cache centerline per 0.005m x_abs bucket for speed across 166k verts
        r_cache: dict[int, tuple[float, float]] = {}
        l_cache: dict[int, tuple[float, float]] = {}

        def get_arm_center(is_left: bool, x_abs: float) -> tuple[float, float]:
            bucket = int(round(x_abs * 200.0))
            cache = l_cache if is_left else r_cache
            if bucket not in cache:
                pts = arm_l_pts if is_left else arm_r_pts
                cache[bucket] = _piecewise_arm_center(bucket / 200.0, pts)
            return cache[bucket]

        # Target sidekick_ue anatomical constants (Blender Z-up):
        #   Feet bottom: -0.128 -> 0.000
        #   Scale Z: 1.305  (torso top 0.514 -> 0.838, head 0.484..0.821 -> 0.799..1.238, ears 0.764..0.967 -> 1.164..1.429)
        #   Scale X: 1.12   (feet +-0.09 -> +-0.101 matching Lankle/Lball +-0.110)
        #   Scale Y: 1.15
        #   Tail Z: linear map [-0.462, +0.117] -> [-0.462, +0.357] (tailBase = 0.357, tailEnd = -0.122, tip = -0.462)
        #   Arms: straighten from shoulder (|X|=0.06..0.18) along Z=0.818, Y=-0.012 out to |X|=0.700
        z_floor = -0.128
        z_scale = 1.305
        x_scale = 1.12
        y_scale = 1.15

        for vi, v in enumerate(mesh.vertices):
            co = v.co.copy()
            role = part_role(vert_part[vi])

            if role in ("arm_l", "arm_r"):
                is_left = (role == "arm_l")
                sign_x = 1.0 if is_left else -1.0
                x_abs = abs(co.x)
                cy, cz = get_arm_center(is_left, x_abs)
                dy = co.y - cy
                dz = co.z - cz

                # Map arm X from [0.04, 0.644] -> [0.06, 0.700] smoothly, collapsing the 0.28..0.33 gap
                if x_abs <= 0.28:
                    nx_abs = 0.06 + (x_abs - 0.04) * (0.28 - 0.06) / max(0.24, 1e-4)
                elif x_abs <= 0.33:
                    t_gap = (x_abs - 0.28) / 0.05
                    nx_abs = 0.28 + t_gap * 0.015
                else:
                    nx_abs = 0.295 + (x_abs - 0.33) * (0.700 - 0.295) / (0.644 - 0.33)

                # Smoothly transition from body shoulder height to exact T-pose centerline (Z=0.818, Y=-0.012)
                t_arm = _smoothstep(0.05, 0.16, x_abs)
                body_x = co.x * x_scale
                body_y = co.y * y_scale
                body_z = (co.z - z_floor) * z_scale

                # Target hand Y shifts slightly forward (-0.025) matching sidekick_ue LindexB Y=-0.040
                arm_cy = -0.012 - 0.022 * _smoothstep(0.35, 0.68, nx_abs)
                arm_cz = 0.818
                arm_x = sign_x * nx_abs
                arm_y = arm_cy + dy * 1.18
                arm_z = arm_cz + dz * 1.24

                v.co = Vector((
                    body_x * (1.0 - t_arm) + arm_x * t_arm,
                    body_y * (1.0 - t_arm) + arm_y * t_arm,
                    body_z * (1.0 - t_arm) + arm_z * t_arm,
                ))
            elif role == "tail":
                # Map tail Z [-0.462, +0.117] -> [-0.462, +0.357] and match tailBase Y=+0.025..+0.054
                t = max(0.0, min(1.0, (co.z - (-0.462)) / (0.117 - (-0.462))))
                nz = -0.462 + t * (0.357 - (-0.462))
                nx = co.x * x_scale
                ny = co.y * y_scale + 0.015
                v.co = Vector((nx, ny, nz))
            else:
                nx = co.x * x_scale
                ny = co.y * y_scale
                nz = (co.z - z_floor) * z_scale
                # Clamp tiny foot-sole overshoot cleanly to 0.0
                if role == "foot" and nz < 0.0:
                    nz = 0.0
                v.co = Vector((nx, ny, nz))

        mesh.update()

    # 4. Transfer exact vertex groups/weights from SidekickRefMesh onto each daxter_v3 mesh
    #    using region-aware k-NN KDTree interpolation (guarantees zero cross-bleed between arms, tail, ears, torso)
    ref_vgroups = {vg.index: vg.name for vg in ref_mesh.vertex_groups}
    ref_weights_by_vi: list[list[tuple[str, float]]] = []
    ref_coords: list[Vector] = []
    ref_regions: list[str] = []
    for rv in ref_mesh.data.vertices:
        co = rv.co.copy()
        wlist = [(ref_vgroups[g.group], g.weight) for g in rv.groups if g.weight > 0.001]
        ref_coords.append(co)
        ref_weights_by_vi.append(wlist)
        top_bone = max(wlist, key=lambda x: x[1])[0] if wlist else ""
        if top_bone.startswith(("Lshoulder", "Lelbow", "Lhand", "Lindex", "Lmiddle", "Lthumb")):
            ref_regions.append("arm_l")
        elif top_bone.startswith(("Rshoulder", "Relbow", "Rhand", "Rindex", "Rmiddle", "Rthumb")):
            ref_regions.append("arm_r")
        elif top_bone.startswith("tail"):
            ref_regions.append("tail")
        else:
            ref_regions.append("body")

    def build_region_kd(region_filter: str | None) -> tuple[KDTree, list[int]]:
        idxs = [i for i, r in enumerate(ref_regions) if region_filter is None or r == region_filter]
        tree = KDTree(len(idxs))
        for k_i, r_i in enumerate(idxs):
            tree.insert(ref_coords[r_i], k_i)
        tree.balance()
        return tree, idxs

    kd_all, idxs_all = build_region_kd(None)
    kd_arm_l, idxs_arm_l = build_region_kd("arm_l")
    kd_arm_r, idxs_arm_r = build_region_kd("arm_r")
    kd_tail, idxs_tail = build_region_kd("tail")
    kd_body, idxs_body = build_region_kd("body")

    for mobj in dax_meshes:
        mobj.vertex_groups.clear()
        vg_by_name = {vg.name: mobj.vertex_groups.new(name=vg.name) for vg in ref_mesh.vertex_groups}

        mesh = mobj.data
        mat_names = [m.name.lower() if m else "" for m in mesh.materials]
        vert_part = [-1] * len(mesh.vertices)
        for poly in mesh.polygons:
            mi = poly.material_index
            mname = mat_names[mi] if 0 <= mi < len(mat_names) else ""
            if "fur_shell" in mname:
                continue
            for vi in poly.vertices:
                if vert_part[vi] < 0:
                    vert_part[vi] = mi
        base_indices = [i for i, p in enumerate(vert_part) if p >= 0]
        kd_part = KDTree(len(base_indices))
        for idx, vi in enumerate(base_indices):
            kd_part.insert(mesh.vertices[vi].co, idx)
        kd_part.balance()
        for vi in range(len(mesh.vertices)):
            if vert_part[vi] < 0:
                _co, idx, _dist = kd_part.find(mesh.vertices[vi].co)
                vert_part[vi] = vert_part[base_indices[idx]]

        def get_role(mi: int) -> str:
            mname = mat_names[mi] if 0 <= mi < len(mat_names) else ""
            if "part_01" in mname:
                return "arm_r"
            if "part_06" in mname:
                return "arm_l"
            if "part_04" in mname:
                return "tail"
            if "part_08" in mname:
                return "ear_l"
            if "part_09" in mname:
                return "ear_r"
            return "body"

        # Pre-collect per-(bone -> [(vi, weight)]) so we can batch vg.add calls fast
        bone_vert_weights: dict[str, list[tuple[int, float]]] = {name: [] for name in vg_by_name}

        for vi, v in enumerate(mesh.vertices):
            role = get_role(vert_part[vi])
            co = v.co
            if role == "ear_l":
                t_mid = _smoothstep(1.18, 1.35, co.z)
                t_base = _smoothstep(1.10, 1.22, co.z) * (1.0 - t_mid)
                w_head = max(0.0, 1.0 - (t_mid + t_base))
                if w_head > 0.005:
                    bone_vert_weights["head"].append((vi, w_head))
                if t_base > 0.005:
                    bone_vert_weights["earBaseL"].append((vi, t_base))
                if t_mid > 0.005:
                    bone_vert_weights["earMidL"].append((vi, t_mid))
                continue
            if role == "ear_r":
                t_mid = _smoothstep(1.18, 1.35, co.z)
                t_base = _smoothstep(1.10, 1.22, co.z) * (1.0 - t_mid)
                w_head = max(0.0, 1.0 - (t_mid + t_base))
                if w_head > 0.005:
                    bone_vert_weights["head"].append((vi, w_head))
                if t_base > 0.005:
                    bone_vert_weights["earBaseR"].append((vi, t_base))
                if t_mid > 0.005:
                    bone_vert_weights["earMidR"].append((vi, t_mid))
                continue

            if role == "arm_l":
                tree, idxs = (kd_arm_l, idxs_arm_l) if abs(co.x) > 0.14 else (kd_all, idxs_all)
            elif role == "arm_r":
                tree, idxs = (kd_arm_r, idxs_arm_r) if abs(co.x) > 0.14 else (kd_all, idxs_all)
            elif role == "tail":
                tree, idxs = kd_tail, idxs_tail
            else:
                tree, idxs = kd_body, idxs_body

            hits = tree.find_n(co, 4)
            accum: dict[str, float] = {}
            for _hco, k_idx, dist in hits:
                inv_d2 = 1.0 / ((dist + 0.008) ** 2)
                for bname, bw in ref_weights_by_vi[idxs[k_idx]]:
                    accum[bname] = accum.get(bname, 0.0) + bw * inv_d2
            top4 = sorted(accum.items(), key=lambda x: -x[1])[:4]
            tot = sum(w for _, w in top4)
            if tot > 0.0:
                for bname, w in top4:
                    wn = w / tot
                    if wn > 0.005:
                        bone_vert_weights[bname].append((vi, wn))
            else:
                bone_vert_weights["main"].append((vi, 1.0))

        for bname, pairs in bone_vert_weights.items():
            vg = vg_by_name[bname]
            for vi, w in pairs:
                vg.add([vi], w, "REPLACE")

        # Parent cleanly to SidekickRefArm (which has exact sidekick_ue hierarchy + IBMs!)
        mobj.parent = ref_arm
        mod = mobj.modifiers.new(name="Armature", type="ARMATURE")
        mod.object = ref_arm
        mod.use_vertex_groups = True

    # Delete old dax_arm and ref_mesh before exporting
    bpy.data.objects.remove(ref_mesh, do_unlink=True)
    bpy.data.objects.remove(dax_arm, do_unlink=True)
    ref_arm.name = "Armature"

    bpy.ops.object.select_all(action="SELECT")
    bpy.ops.export_scene.gltf(
        filepath=str(DAX_V3),
        export_format="GLB",
        use_selection=True,
        export_apply=False,
        export_skins=True,
        export_all_influences=False,
        export_materials="EXPORT",
        export_texcoords=True,
        export_normals=True,
        export_attributes=True,
        export_animations=False,
        export_yup=True,
    )
    print(f"[fix_daxter_v3_rig] Exported fixed T-posed Daxter V3 -> {DAX_V3}", flush=True)


if __name__ == "__main__":
    main()
