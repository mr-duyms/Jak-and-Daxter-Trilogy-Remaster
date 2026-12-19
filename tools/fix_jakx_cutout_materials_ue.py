"""Reparent Jak X opaque foliage/grass/twig/banner cutout MaterialInstances to M_JakWorldMasked.

Reads each imported Jak X level's ripped `*-background.glb`, checks embedded PNG alpha channels
for true cutouts (min_a <= 32, max_a >= 80, >= 1.0% pixels transparent, excluding envmap/windows),
and reparents matching MaterialInstanceConstant assets under `/Game/JakX/Authentic/<lvl>/` from
`M_JakWorldOpaque` to `/Game/Sandover/M_JakWorldMasked` while preserving `BaseColorTex`.

Usage:
  UnrealEditor-Cmd.exe JakHybridUE.uproject -run=pythonscript -script=.../tools/fix_jakx_cutout_materials_ue.py -unattended -nop4 -nosplash -NullRHI
"""
from __future__ import annotations

import argparse
import base64
import io
import json
import os
import re
import struct
from pathlib import Path

ROOT_DIR = Path(__file__).resolve().parents[1]
LEVELS_GLB_DIR = ROOT_DIR / "opengoal" / "decompiler_out" / "jakx" / "levels"


def _detect_cutout_material_names(glb_path: Path) -> set[str]:
    import numpy as np
    from PIL import Image

    data = glb_path.read_bytes()
    if len(data) < 20 or data[:4] != b"glTF":
        return set()
    jlen = struct.unpack_from("<I", data, 12)[0]
    gltf = json.loads(data[20 : 20 + jlen].decode("utf-8"))
    bin_off = 20 + jlen + 8
    bvs = gltf.get("bufferViews", [])
    imgs = gltf.get("images", [])
    texs = gltf.get("textures", [])

    cutouts: set[str] = set()
    for m in gltf.get("materials", []):
        name = (m.get("name") or "").strip().lower()
        if not name:
            continue
        if any(skip in name for skip in ("envmap", "litwindows", "window", "col-driving", "col-regular", "common-transparent")):
            continue
        ti = m.get("pbrMetallicRoughness", {}).get("baseColorTexture", {}).get("index")
        if ti is None:
            continue
        img = imgs[texs[ti]["source"]]
        raw = None
        if "bufferView" in img:
            bv = bvs[img["bufferView"]]
            start = bin_off + bv.get("byteOffset", 0)
            raw = data[start : start + bv["byteLength"]]
        elif "uri" in img and img["uri"].startswith("data:"):
            raw = base64.b64decode(img["uri"].split(",", 1)[1])
        if raw is None:
            continue
        arr = np.asarray(Image.open(io.BytesIO(raw)).convert("RGBA"))
        a = arr[:, :, 3]
        mn = int(a.min())
        mx = int(a.max())
        trans_frac = float((a <= 32).mean())
        if mn <= 32 and mx >= 80 and trans_frac >= 0.01:
            cutouts.add(name)
    return cutouts


def scan_all_cutouts(out_json: Path) -> None:
    result: dict[str, list[str]] = {}
    for glb_path in sorted(LEVELS_GLB_DIR.glob("*/*-background.glb")):
        if glb_path.stat().st_size < 1000:
            continue
        cutouts = sorted(_detect_cutout_material_names(glb_path))
        if cutouts:
            result[glb_path.parent.name] = cutouts
    out_json.write_text(json.dumps(result, indent=2), encoding="utf-8")
    print(f"Scanned {len(result)} level(s) with alpha-cutout materials -> {out_json}")


def run_ue_fix(cutout_json: Path | None) -> None:
    import unreal

    eal = unreal.EditorAssetLibrary
    mel = unreal.MaterialEditingLibrary

    def _extract_base_tex(mi):
        tex_names = list(mel.get_texture_parameter_names(mi) or [])
        for pref in ("BaseColorTex", "BaseColorTexture", "BaseColor", "Albedo", "Diffuse"):
            for tn in tex_names:
                if str(tn).lower() == pref.lower():
                    tex = mel.get_material_instance_texture_parameter_value(mi, tn)
                    if tex is not None:
                        return tex
        for tn in tex_names:
            tex = mel.get_material_instance_texture_parameter_value(mi, tn)
            if tex is not None:
                return tex
        return None

    opaque_mat = eal.load_asset("/Game/Sandover/M_JakWorldOpaque")
    masked_mat = eal.load_asset("/Game/Sandover/M_JakWorldMasked")
    if not isinstance(opaque_mat, unreal.Material) or not isinstance(masked_mat, unreal.Material):
        raise RuntimeError("Missing /Game/Sandover/M_JakWorldOpaque or M_JakWorldMasked")

    cutout_map: dict[str, list[str]] = {}
    if cutout_json and cutout_json.is_file():
        cutout_map = json.loads(cutout_json.read_text(encoding="utf-8"))
    else:
        for glb_path in sorted(LEVELS_GLB_DIR.glob("*/*-background.glb")):
            if glb_path.stat().st_size < 1000:
                continue
            cs = sorted(_detect_cutout_material_names(glb_path))
            if cs:
                cutout_map[glb_path.parent.name] = cs

    total_reparented = 0
    levels_touched = 0

    for lvl, cutout_list in sorted(cutout_map.items()):
        ue_dir = f"/Game/JakX/Authentic/{lvl}"
        if not eal.does_directory_exist(ue_dir):
            continue
        cutouts = set(cutout_list)
        lvl_count = 0
        for ap in list(eal.list_assets(ue_dir, recursive=True, include_folder=False) or []):
            pkg = ap.split(".")[0]
            obj = eal.load_asset(pkg)
            if not isinstance(obj, unreal.MaterialInstanceConstant):
                continue
            parent = obj.get_editor_property("parent")
            if parent != opaque_mat:
                continue
            low = obj.get_name().lower()
            stripped = re.sub(r"\d+$", "", low)
            if low in cutouts or stripped in cutouts:
                tex = _extract_base_tex(obj)
                if tex is None:
                    continue
                obj.set_editor_property("parent", masked_mat)
                mel.set_material_instance_texture_parameter_value(obj, "BaseColorTex", tex)
                try:
                    obj.modify()
                except Exception:
                    pass
                lvl_count += 1
        if lvl_count > 0:
            levels_touched += 1
            total_reparented += lvl_count
            print(f"  [fix_jakx_cutouts] {lvl}: reparented {lvl_count} MI(s) -> M_JakWorldMasked")

    if total_reparented > 0:
        unreal.EditorLoadingAndSavingUtils.save_dirty_packages(True, True)
    print(f"=== [fix_jakx_cutouts] DONE: total_reparented={total_reparented} across {levels_touched} level(s) ===")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--scan-out", type=Path, default=None, help="System Python mode: write cutout JSON")
    args, _ = parser.parse_known_args()
    if args.scan_out is not None:
        scan_all_cutouts(args.scan_out)
        return
    env_json = os.environ.get("JAK_CUTOUT_JSON", "")
    run_ue_fix(Path(env_json) if env_json else None)


if __name__ == "__main__":
    main()
