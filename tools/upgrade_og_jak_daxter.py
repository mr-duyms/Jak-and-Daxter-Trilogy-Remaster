"""Upgrade original PS2 Jak & Daxter meshes in Blender 5.3 + export morph-preserving OG cast.

Produces:
  1. Pure morph-preserving OG meshes (with all glTF morph targets intact for OpenGOAL blerc):
     - JakHybridUE/RawAssets/Characters/eichar_og_morphs_ue.glb       (14 morphs)
     - JakHybridUE/RawAssets/Characters/sidekick_og_morphs_ue.glb     (30 morphs)
     - JakHybridUE/RawAssets/NPCs/{sage,assistant,mayor,sculptor,explorer,farmer,fisher}_morphs_ue.glb
  2. Upgraded smooth OG Jak (Subsurf L1 + gentle relax, 14 morphs + exact 83-bone rig + eye UVs):
     - JakHybridUE/RawAssets/Characters/eichar_upgraded_ue.glb
  3. Upgraded Furry Ottsel Daxter (Subsurf L1 + 5 fur shell layers on fur mats only, 30 morphs, UV1.x=shell height):
     - JakHybridUE/RawAssets/Characters/sidekick_upgraded_ue.glb
  4. Staged clean New Lurker GLB (strips loose Icosphere):
     - JakHybridUE/RawAssets/Characters/babak_v2_ue.glb

NEVER touches sidekick-human.
"""
from __future__ import annotations

import json
import shutil
from pathlib import Path

import bmesh  # type: ignore
import bpy  # type: ignore
import numpy as np
from mathutils import Vector  # type: ignore

REPO_ROOT = Path(__file__).resolve().parents[1]
CHARS_DIR = REPO_ROOT / "JakHybridUE" / "RawAssets" / "Characters"
NPCS_DIR = REPO_ROOT / "JakHybridUE" / "RawAssets" / "NPCs"
BABAK_V2_SRC = CHARS_DIR / "babak_v2_ue.glb"


def _resolve_dec_levels() -> Path:
    candidates: list[Path] = []
    ss_path = REPO_ROOT / "setup_settings.json"
    if ss_path.is_file():
        try:
            cfg = json.loads(ss_path.read_text(encoding="utf-8"))
            val = cfg.get("jak1_data_root", "")
            if val:
                candidates.append(Path(val) / "decompiler_out" / "jak1" / "levels")
        except Exception:
            pass
    import os
    env_root = os.environ.get("JAK_DATA_ROOT", "")
    if env_root:
        candidates.append(Path(env_root) / "jak1" / "data" / "decompiler_out" / "jak1" / "levels")
        candidates.append(Path(env_root) / "decompiler_out" / "jak1" / "levels")
    appdata = os.environ.get("APPDATA", "")
    if appdata:
        og_cfg = Path(appdata) / "OpenGOAL-Launcher" / "settings.json"
        if og_cfg.is_file():
            try:
                cfg = json.loads(og_cfg.read_text(encoding="utf-8"))
                inst = cfg.get("installationDir", "")
                if inst:
                    candidates.append(Path(inst) / "active" / "jak1" / "data" / "decompiler_out" / "jak1" / "levels")
            except Exception:
                pass
    candidates.extend([
        REPO_ROOT / "gamedata" / "jak1" / "data" / "decompiler_out" / "jak1" / "levels",
        REPO_ROOT / "opengoal" / "decompiler_out" / "jak1" / "levels",
    ])
    for c in candidates:
        if c.is_dir():
            return c
    return candidates[0]


DEC_LEVELS = _resolve_dec_levels()

DAXTER_FUR_MATS = {
    "sk-solidorangefur",
    "sk-orange2yellowfur",
    "sk-yellowfurnew",
    "sk-bodyfur",
    "sk-armfur",
    "sk-ear",
}


def _clean_scene_keep_rig() -> tuple[bpy.types.Object, list[bpy.types.Object]]:
    arm = next(o for o in bpy.data.objects if o.type == "ARMATURE")
    meshes = [o for o in bpy.data.objects if o.type == "MESH" and o.parent == arm and len(o.data.vertices) > 20]
    keep = {arm, *meshes}
    for o in list(bpy.data.objects):
        if o not in keep:
            bpy.data.objects.remove(o, do_unlink=True)
    return arm, meshes


def _export_glb(out_path: Path) -> None:
    out_path.parent.mkdir(parents=True, exist_ok=True)
    bpy.ops.object.select_all(action="SELECT")
    bpy.ops.export_scene.gltf(
        filepath=str(out_path),
        export_format="GLB",
        use_selection=True,
        export_apply=False,
        export_skins=True,
        export_all_influences=False,
        export_morph=True,
        export_morph_normal=True,
        export_morph_tangent=False,
        export_materials="EXPORT",
        export_texcoords=True,
        export_normals=True,
        export_attributes=True,
        export_animations=False,
        export_yup=True,
    )
    print(f"[upgrade_og] Exported {out_path}", flush=True)


def export_pure_og_morphs(src_glb: Path, out_glb: Path) -> None:
    if not src_glb.exists():
        print(f"[WARN] Missing source GLB: {src_glb}", flush=True)
        return
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=str(src_glb))
    _arm, _meshes = _clean_scene_keep_rig()
    _export_glb(out_glb)


def weld_mesh_preserving_uvs_and_shape_keys(
    mesh_obj: bpy.types.Object,
    quant: float = 1e-4,
) -> None:
    """Weld PS2 triangle-strip / UV-seam duplicate vertices so Subsurf & FurShells never tear."""
    mesh = mesh_obj.data
    n_verts = len(mesh.vertices)
    if n_verts == 0:
        return

    # Snapshot all shape keys (or Basis vertex coords) BEFORE editing topology
    key_blocks: list[tuple[str, np.ndarray]] = []
    if mesh.shape_keys is not None and len(mesh.shape_keys.key_blocks) > 0:
        for kb in mesh.shape_keys.key_blocks:
            arr = np.empty(n_verts * 3, dtype=np.float32)
            kb.data.foreach_get("co", arr)
            key_blocks.append((kb.name, arr.reshape(n_verts, 3)))
    else:
        arr = np.empty(n_verts * 3, dtype=np.float32)
        mesh.vertices.foreach_get("co", arr)
        key_blocks.append(("Basis", arr.reshape(n_verts, 3)))

    basis_co = key_blocks[0][1]

    # Collect per-vertex bone weights & dominant bone index
    vert_weights: list[list[tuple[int, float]]] = []
    dom_bones: list[int] = []
    for v in mesh.vertices:
        pairs = [(g.group, float(g.weight)) for g in v.groups if g.weight > 1e-4]
        vert_weights.append(pairs)
        dom_bones.append(max(pairs, key=lambda x: x[1])[0] if pairs else -1)

    # Map duplicate vertices sharing quantized XYZ + dominant bone to canonical vertex
    key_to_canon: dict[tuple[int, int, int, int], int] = {}
    orig_to_canon = np.empty(n_verts, dtype=np.int32)
    members: list[list[int]] = []
    inv_q = 1.0 / quant
    for vi in range(n_verts):
        x, y, z = basis_co[vi]
        hkey = (
            int(round(float(x) * inv_q)),
            int(round(float(y) * inv_q)),
            int(round(float(z) * inv_q)),
            dom_bones[vi],
        )
        ci = key_to_canon.get(hkey)
        if ci is None:
            ci = len(members)
            key_to_canon[hkey] = ci
            members.append([vi])
        else:
            members[ci].append(vi)
        orig_to_canon[vi] = ci

    m_verts = len(members)

    # Snapshot polygons + per-loop UVs + vertex colors (COLOR_0 tints Jak's cyan tunic, hair, Daxter fur!) + materials
    uv_name = mesh.uv_layers[0].name if len(mesh.uv_layers) > 0 else "UVMap"
    uv_layer = mesh.uv_layers[uv_name] if uv_name in mesh.uv_layers else None
    col_attr = mesh.color_attributes.active_color or (mesh.color_attributes[0] if len(mesh.color_attributes) > 0 else None)
    col_name = col_attr.name if col_attr is not None else "COLOR_0"
    col_domain = col_attr.domain if col_attr is not None else None
    poly_specs: list[tuple[list[int], int, list[tuple[float, float]], list[tuple[float, float, float, float]]]] = []
    for p in mesh.polygons:
        c_verts = [int(orig_to_canon[vi]) for vi in p.vertices]
        if len(set(c_verts)) < 3:
            continue
        # Remove consecutive duplicates if a quad had a collapsed edge
        dedup: list[int] = []
        dedup_uvs: list[tuple[float, float]] = []
        dedup_cols: list[tuple[float, float, float, float]] = []
        for idx_in_p, cv in enumerate(c_verts):
            loop_i = p.loop_indices[idx_in_p]
            uv_val = tuple(uv_layer.data[loop_i].uv) if uv_layer is not None else (0.0, 0.0)
            if col_attr is not None:
                c_raw = col_attr.data[loop_i].color if col_domain == "CORNER" else col_attr.data[p.vertices[idx_in_p]].color
                col_val = (float(c_raw[0]), float(c_raw[1]), float(c_raw[2]), float(c_raw[3]))
            else:
                col_val = (1.0, 1.0, 1.0, 1.0)
            if not dedup or dedup[-1] != cv:
                dedup.append(cv)
                dedup_uvs.append(uv_val)
                dedup_cols.append(col_val)
        if len(dedup) >= 2 and dedup[0] == dedup[-1]:
            dedup.pop()
            dedup_uvs.pop()
            dedup_cols.pop()
        if len(dedup) < 3 or len(set(dedup)) < 3:
            continue
        poly_specs.append((dedup, int(p.material_index), dedup_uvs, dedup_cols))

    # Clear shape keys, rebuild watertight mesh with bmesh (preserving UV0, COLOR_0 & bone weights)
    if mesh.shape_keys is not None:
        mesh_obj.shape_key_clear()

    bm = bmesh.new()
    bm_uv0 = bm.loops.layers.uv.new(uv_name)
    bm_col = bm.loops.layers.color.new(col_name) if col_attr is not None else None
    dvert_layer = bm.verts.layers.deform.verify()

    canon_basis = np.array([basis_co[m_list].mean(axis=0) for m_list in members], dtype=np.float32)
    bm_verts = []
    for ci in range(m_verts):
        x, y, z = canon_basis[ci]
        nv = bm.verts.new((float(x), float(y), float(z)))
        dv = nv[dvert_layer]
        # Average bone weights across merged coincident verts
        w_acc: dict[int, float] = {}
        for ov in members[ci]:
            for gi, gw in vert_weights[ov]:
                w_acc[gi] = w_acc.get(gi, 0.0) + gw
        inv_m = 1.0 / float(len(members[ci]))
        for gi, gw_sum in w_acc.items():
            dv[gi] = gw_sum * inv_m
        bm_verts.append(nv)

    bm.verts.ensure_lookup_table()
    for cvs, mat_idx, uvs, cols in poly_specs:
        try:
            nf = bm.faces.new([bm_verts[c] for c in cvs])
        except ValueError:
            continue
        nf.material_index = mat_idx
        nf.smooth = True
        for loop, uv_val, col_val in zip(nf.loops, uvs, cols):
            loop[bm_uv0].uv = uv_val
            if bm_col is not None:
                loop[bm_col] = col_val

    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    bm.normal_update()
    bm.to_mesh(mesh)
    bm.free()
    mesh.update()

    # Restore Basis + all morph target shape keys mapped identically to canonical verts
    if len(key_blocks) > 1:
        for kname, kcoords in key_blocks:
            new_co = np.array([kcoords[m_list].mean(axis=0) for m_list in members], dtype=np.float32)
            kb_new = mesh_obj.shape_key_add(name=kname, from_mix=False)
            kb_new.data.foreach_set("co", new_co.ravel())

    print(
        f"[weld] {mesh_obj.name}: {n_verts} -> {len(mesh.vertices)} verts, polys={len(mesh.polygons)}, shape_keys={len(key_blocks)}",
        flush=True,
    )


def _ensure_smooth_group(obj: bpy.types.Object) -> str:
    """Create a vertex group excluding eye faces & UV-border verts so subdivision smoothing keeps eyes crisp."""
    vg_name = "__UpgradeSmoothMask"
    if vg_name in obj.vertex_groups:
        obj.vertex_groups.remove(obj.vertex_groups[vg_name])
    vg = obj.vertex_groups.new(name=vg_name)

    mesh = obj.data
    mat_names = [(m.name.lower() if m else "") for m in mesh.materials]
    protected = set()
    for poly in mesh.polygons:
        mname = mat_names[poly.material_index] if 0 <= poly.material_index < len(mat_names) else ""
        if "programmer_eye" in mname or "e-white" in mname or "teeth" in mname:
            for vi in poly.vertices:
                protected.add(vi)

    smooth_verts = [v.index for v in mesh.vertices if v.index not in protected]
    if smooth_verts:
        vg.add(smooth_verts, 0.55, "REPLACE")
    return vg_name


def _build_subdivided_copy_without_keys(
    src_obj: bpy.types.Object,
    vertex_coords_np: np.ndarray | None,
    levels: int,
    smooth_vg: str | None,
    smooth_factor: float,
) -> bpy.types.Object:
    dup_data = src_obj.data.copy()
    dup = bpy.data.objects.new(name=f"{src_obj.name}_subtmp", object_data=dup_data)
    bpy.context.scene.collection.objects.link(dup)
    dup.matrix_world = src_obj.matrix_world.copy()

    # Copy vertex groups so smooth_vg / bone weights survive
    for vg in src_obj.vertex_groups:
        if vg.name not in dup.vertex_groups:
            dup.vertex_groups.new(name=vg.name)

    # Clear shape keys before applying modifiers (RNA API works reliably in background mode)
    if dup.data.shape_keys is not None:
        dup.shape_key_clear()

    if vertex_coords_np is not None:
        dup.data.vertices.foreach_set("co", vertex_coords_np.ravel())
        dup.data.update()

    # Deterministic Catmull-Clark subdivision preserving UV corners & boundaries
    sub = dup.modifiers.new(name="Subsurf", type="SUBSURF")
    sub.subdivision_type = "CATMULL_CLARK"
    sub.levels = levels
    sub.render_levels = levels
    sub.uv_smooth = "PRESERVE_CORNERS"
    sub.boundary_smooth = "PRESERVE_CORNERS"

    if smooth_vg and smooth_factor > 0.0:
        sm = dup.modifiers.new(name="Relax", type="SMOOTH")
        sm.factor = smooth_factor
        sm.iterations = 1
        sm.vertex_group = smooth_vg

    bpy.ops.object.select_all(action="DESELECT")
    dup.select_set(True)
    bpy.context.view_layer.objects.active = dup
    bpy.ops.object.modifier_apply(modifier="Subsurf")
    if smooth_vg and smooth_factor > 0.0:
        bpy.ops.object.modifier_apply(modifier="Relax")

    return dup


def subdivide_mesh_preserving_shape_keys(
    mesh_obj: bpy.types.Object,
    arm_obj: bpy.types.Object,
    levels: int = 1,
    smooth_factor: float = 0.22,
) -> bpy.types.Object:
    """Apply identical Subsurf + gentle Smooth across Basis AND every shape key."""
    # Remove armature modifier temporarily
    for mod in list(mesh_obj.modifiers):
        if mod.type == "ARMATURE":
            mesh_obj.modifiers.remove(mod)

    smooth_vg = _ensure_smooth_group(mesh_obj)

    key_blocks = []
    if mesh_obj.data.shape_keys is not None:
        n_verts = len(mesh_obj.data.vertices)
        for kb in mesh_obj.data.shape_keys.key_blocks:
            arr = np.empty(n_verts * 3, dtype=np.float32)
            kb.data.foreach_get("co", arr)
            key_blocks.append((kb.name, arr.reshape(n_verts, 3)))

    # 1. Subdivide Basis
    base_coords = key_blocks[0][1] if key_blocks else None
    new_obj = _build_subdivided_copy_without_keys(mesh_obj, base_coords, levels, smooth_vg, smooth_factor)
    new_obj.name = mesh_obj.name
    n_new = len(new_obj.data.vertices)

    # 2. Subdivide each shape key identically and attach as shape_key on new_obj
    if key_blocks:
        new_obj.shape_key_add(name=key_blocks[0][0], from_mix=False)
        for sk_name, sk_coords in key_blocks[1:]:
            sk_obj = _build_subdivided_copy_without_keys(mesh_obj, sk_coords, levels, smooth_vg, smooth_factor)
            if len(sk_obj.data.vertices) != n_new:
                raise RuntimeError(
                    f"Shape key '{sk_name}' subsurf vertex mismatch: {len(sk_obj.data.vertices)} vs {n_new}"
                )
            sub_coords = np.empty(n_new * 3, dtype=np.float32)
            sk_obj.data.vertices.foreach_get("co", sub_coords)
            kb_new = new_obj.shape_key_add(name=sk_name, from_mix=False)
            kb_new.data.foreach_set("co", sub_coords)
            bpy.data.objects.remove(sk_obj, do_unlink=True)

    # Remove temporary smooth mask group and limit bone weights to 4/vertex
    if smooth_vg in new_obj.vertex_groups:
        new_obj.vertex_groups.remove(new_obj.vertex_groups[smooth_vg])

    # Limit bone weights to 4 per vertex and normalize cleanly in pure Python
    if len(new_obj.vertex_groups) > 0:
        for v in new_obj.data.vertices:
            pairs = sorted([(g.group, g.weight) for g in v.groups if g.weight > 1e-4], key=lambda x: -x[1])
            for gi, _w in pairs[4:]:
                new_obj.vertex_groups[gi].remove([v.index])
            top4 = pairs[:4]
            tot = sum(w for _, w in top4)
            if tot > 0.0:
                for gi, w in top4:
                    new_obj.vertex_groups[gi].add([v.index], w / tot, "REPLACE")

    # Parent to original Armature
    new_obj.parent = arm_obj
    mod = new_obj.modifiers.new(name="Armature", type="ARMATURE")
    mod.object = arm_obj
    mod.use_vertex_groups = True

    old_name = mesh_obj.name
    bpy.data.objects.remove(mesh_obj, do_unlink=True)
    new_obj.name = old_name
    return new_obj


def _make_fur_material_copy(orig_mat: bpy.types.Material) -> bpy.types.Material:
    mat_name = f"Daxter_FurShell__{orig_mat.name}"
    if mat_name in bpy.data.materials:
        return bpy.data.materials[mat_name]
    m = orig_mat.copy()
    m.name = mat_name
    return m


def add_daxter_fur_shells(
    mesh_obj: bpy.types.Object,
    num_shells: int = 5,
    max_offset_m: float = 0.0125,
) -> None:
    """Append N fur-shell layers ONLY over fur material faces, writing UV1.x = shell_frac & preserving shape keys."""
    mesh = mesh_obj.data

    # Make sure UVMap_Fur (index 1) exists on the base mesh too (default 0, 0)
    if len(mesh.uv_layers) < 1:
        mesh.uv_layers.new(name="UVMap")
    if len(mesh.uv_layers) < 2:
        mesh.uv_layers.new(name="UVMap_Fur")
    uv0_name = mesh.uv_layers[0].name
    uv1_name = mesh.uv_layers[1].name
    mesh.uv_layers[uv1_name].data.foreach_set("uv", [0.0] * (len(mesh.loops) * 2))

    mat_names = [(m.name if m else "") for m in mesh.materials]
    fur_mat_indices = {i for i, nm in enumerate(mat_names) if nm.lower() in DAXTER_FUR_MATS}
    if not fur_mat_indices:
        print("[WARN] No Daxter fur material slots found for fur shells!", flush=True)
        return

    # Map base fur material index -> Daxter_FurShell__* material slot index
    shell_mat_slot: dict[int, int] = {}
    for fi in sorted(fur_mat_indices):
        orig_mat = mesh.materials[fi]
        if orig_mat is None:
            continue
        fmat = _make_fur_material_copy(orig_mat)
        mesh.materials.append(fmat)
        shell_mat_slot[fi] = len(mesh.materials) - 1

    # Capture Basis + shape-key positions BEFORE modifying mesh
    n_base_verts = len(mesh.vertices)
    key_blocks: list[tuple[str, np.ndarray]] = []
    if mesh.shape_keys is not None:
        for kb in mesh.shape_keys.key_blocks:
            arr = np.empty(n_base_verts * 3, dtype=np.float32)
            kb.data.foreach_get("co", arr)
            key_blocks.append((kb.name, arr.reshape(n_base_verts, 3)))
    else:
        arr = np.empty(n_base_verts * 3, dtype=np.float32)
        mesh.vertices.foreach_get("co", arr)
        key_blocks.append(("Basis", arr.reshape(n_base_verts, 3)))

    # Smooth vertex normals across the fur surface using Basis mesh
    mesh.calc_normals_split() if hasattr(mesh, "calc_normals_split") else None
    mesh.update()
    base_normals = np.empty(n_base_verts * 3, dtype=np.float32)
    mesh.vertices.foreach_get("normal", base_normals)
    base_normals = base_normals.reshape(n_base_verts, 3)

    # Identify fur polygons and used fur vertices
    fur_polys = [p for p in mesh.polygons if p.material_index in shell_mat_slot]
    fur_verts_sorted = sorted({vi for p in fur_polys for vi in p.vertices})
    orig_to_local = {vi: idx for idx, vi in enumerate(fur_verts_sorted)}
    n_fur_v = len(fur_verts_sorted)

    # Read UV0 per loop for fur polys
    uv0_layer = mesh.uv_layers[uv0_name]
    poly_uv0s = [[tuple(uv0_layer.data[li].uv) for li in p.loop_indices] for p in fur_polys]
    poly_verts_local = [[orig_to_local[vi] for vi in p.vertices] for p in fur_polys]
    poly_shell_mat_idx = [shell_mat_slot[p.material_index] for p in fur_polys]

    # Collect vertex weights for fur vertices
    vg_weights: list[list[tuple[int, float]]] = []
    for vi in fur_verts_sorted:
        v = mesh.vertices[vi]
        vg_weights.append([(g.group, g.weight) for g in v.groups])

    # Remove shape keys temporarily so bmesh edits clean geometry cleanly, then rebuild all shape keys!
    if mesh.shape_keys is not None:
        mesh_obj.shape_key_clear()

    bm = bmesh.new()
    bm.from_mesh(mesh)
    bm.verts.ensure_lookup_table()
    dvert_layer = bm.verts.layers.deform.verify()
    bm_uv0 = bm.loops.layers.uv[uv0_name]
    bm_uv1 = bm.loops.layers.uv[uv1_name]

    fur_idx_np = np.array(fur_verts_sorted, dtype=np.int32)
    fur_normals = base_normals[fur_idx_np]

    shell_coords_per_key: list[list[np.ndarray]] = [[] for _ in key_blocks]
    for s_idx in range(1, num_shells + 1):
        frac = float(s_idx) / float(num_shells)
        offset_m = frac * max_offset_m
        # Slight upward/backwards lift on torso while preserving isotropic normal shell
        disp = fur_normals * offset_m

        created_bm_verts = []
        base_co_shell = key_blocks[0][1][fur_idx_np] + disp
        for loc_i in range(n_fur_v):
            co = base_co_shell[loc_i]
            nv = bm.verts.new((float(co[0]), float(co[1]), float(co[2])))
            dv = nv[dvert_layer]
            for gi, gw in vg_weights[loc_i]:
                dv[gi] = gw
            created_bm_verts.append(nv)

        for k_idx, (_kname, kcoords) in enumerate(key_blocks):
            shell_coords_per_key[k_idx].append(kcoords[fur_idx_np] + disp)

        for p_idx, lv_indices in enumerate(poly_verts_local):
            try:
                nf = bm.faces.new([created_bm_verts[lvi] for lvi in lv_indices])
            except ValueError:
                continue
            nf.material_index = poly_shell_mat_idx[p_idx]
            nf.smooth = True
            uvs = poly_uv0s[p_idx]
            for loop, uv_val in zip(nf.loops, uvs):
                loop[bm_uv0].uv = uv_val
                loop[bm_uv1].uv = (frac, 0.0)

    bm.normal_update()
    bm.to_mesh(mesh)
    bm.free()
    mesh.update()

    # Rebuild Basis + all morph target shape keys on combined base + fur shells
    if len(key_blocks) > 1:
        for k_idx, (kname, kcoords) in enumerate(key_blocks):
            parts = [kcoords] + shell_coords_per_key[k_idx]
            full_co = np.concatenate(parts, axis=0).astype(np.float32)
            kb_new = mesh_obj.shape_key_add(name=kname, from_mix=False)
            if len(kb_new.data) != full_co.shape[0]:
                raise RuntimeError(f"Fur shape key vertex count mismatch: {len(kb_new.data)} vs {full_co.shape[0]}")
            kb_new.data.foreach_set("co", full_co.ravel())

    print(
        f"[add_daxter_fur_shells] Added {num_shells} fur shells ({len(fur_polys)} polys/shell) -> total verts={len(mesh.vertices)}, morphs={len(key_blocks)-1}",
        flush=True,
    )


def build_upgraded_jak() -> None:
    src = DEC_LEVELS / "common" / "eichar-lod0.glb"
    out = CHARS_DIR / "eichar_upgraded_ue.glb"
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=str(src))
    arm, meshes = _clean_scene_keep_rig()
    for m in meshes:
        weld_mesh_preserving_uvs_and_shape_keys(m)
        subdivide_mesh_preserving_shape_keys(m, arm, levels=1, smooth_factor=0.16)
    _export_glb(out)


def build_upgraded_daxter() -> None:
    src = DEC_LEVELS / "common" / "sidekick-lod0.glb"
    out = CHARS_DIR / "sidekick_upgraded_ue.glb"
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=str(src))
    arm, meshes = _clean_scene_keep_rig()
    for m in meshes:
        weld_mesh_preserving_uvs_and_shape_keys(m)
        subm = subdivide_mesh_preserving_shape_keys(m, arm, levels=1, smooth_factor=0.18)
        add_daxter_fur_shells(subm, num_shells=5, max_offset_m=0.0095)
    _export_glb(out)


def stage_new_lurker() -> None:
    if not BABAK_V2_SRC.exists():
        raise FileNotFoundError(f"Missing babak_v2_ue.glb: {BABAK_V2_SRC}")
    out = CHARS_DIR / "babak_v2_ue.glb"
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=str(BABAK_V2_SRC))
    arm, _meshes = _clean_scene_keep_rig()
    arm.name = "Armature"
    _export_glb(out)


def main() -> None:
    # 1. Pure OG Jak & Daxter with all morph targets preserved
    export_pure_og_morphs(DEC_LEVELS / "common" / "eichar-lod0.glb", CHARS_DIR / "eichar_og_morphs_ue.glb")
    export_pure_og_morphs(DEC_LEVELS / "common" / "sidekick-lod0.glb", CHARS_DIR / "sidekick_og_morphs_ue.glb")

    # 2. Pure morph-preserving talking NPCs
    npc_sources = {
        "sage": DEC_LEVELS / "village1" / "sage-lod0.glb",
        "assistant": DEC_LEVELS / "village1" / "assistant-lod0.glb",
        "mayor": DEC_LEVELS / "beach" / "mayor-lod0.glb",
        "sculptor": DEC_LEVELS / "beach" / "sculptor-lod0.glb",
        "explorer": DEC_LEVELS / "village1" / "explorer-lod0.glb",
        "farmer": DEC_LEVELS / "village1" / "farmer-lod0.glb",
        "fisher": DEC_LEVELS / "jungle" / "fisher-lod0.glb",
    }
    for name, src in npc_sources.items():
        export_pure_og_morphs(src, NPCS_DIR / f"{name}_morphs_ue.glb")

    # 3. Upgraded OG Jak (smooth L1 + 14 morphs)
    build_upgraded_jak()

    # 4. Upgraded Furry Ottsel Daxter (smooth L1 + 5 fur shell layers + 30 morphs)
    build_upgraded_daxter()

    # 5. New Lurker (babak_v2_ue.glb)
    stage_new_lurker()


if __name__ == "__main__":
    main()
