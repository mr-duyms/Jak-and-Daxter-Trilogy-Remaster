"""Re-bind Jak 1/2/3 cutscene *-highres GLBs onto gameplay skeletons for zero-twist runtime playback.

This script reads Naughty Dog's cutscene high-res GLBs from the user's local
OpenGOAL decompiler output (`opengoal/decompiler_out/`) and produces clean,
animation-stripped, morph-stripped, rest-pose-aligned GLBs under
`JakHybridUE/RawAssets/HighResTrilogy/<game>/<target>.glb` so UE 5.9's
`AJakBridgeActorVisual` (which writes live OpenGOAL world bone matrices directly
into `DirectCompSpaceTransforms`) renders them with zero limb twist.

It also writes `tools/highres_bone_overrides_generated.json` and merges the
locked secondary-bone entries cleanly into `tools/character_bone_overrides.json`.

Usage:
  blender.exe --background --python-exit-code 1 --python tools/rebind_highres_trilogy_characters.py
  blender.exe --background --python-exit-code 1 --python tools/rebind_highres_trilogy_characters.py -- --only jak1/jakone_highres_jak1,jak2/jakb
"""
from __future__ import annotations

import argparse
import json
import math
import struct
import sys
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

import bpy
from mathutils import Matrix, Vector

REPO_ROOT = Path(__file__).resolve().parents[1]
DECOMP_ROOT = REPO_ROOT / "opengoal" / "decompiler_out"
RAW_DIR = REPO_ROOT / "JakHybridUE" / "RawAssets"
OUT_ROOT = RAW_DIR / "HighResTrilogy"
BONE_OVERRIDES_PATH = REPO_ROOT / "tools" / "character_bone_overrides.json"

# glTF Y-up <-> Blender Z-up basis change: (x, y, z)_gltf -> (x, -z, y)_blender
C_GLTF_TO_BL = Matrix(
    (
        (1.0, 0.0, 0.0, 0.0),
        (0.0, 0.0, -1.0, 0.0),
        (0.0, 1.0, 0.0, 0.0),
        (0.0, 0.0, 0.0, 1.0),
    )
)
C_BL_TO_GLTF = C_GLTF_TO_BL.inverted()


@dataclass(frozen=True)
class RebindJob:
    game: str
    target_key: str
    src_rel: str
    tgt_rel: str
    override_match: str = ""
    uniform_scale: float = 1.0
    scale_pivot_gltf: tuple[float, float, float] = (0.0, 0.0, 0.0)
    hide_mats: tuple[str, ...] = ()
    hide_bones: tuple[str, ...] = ()
    hide_mat_bone_islands: tuple[tuple[str, tuple[str, ...]], ...] = ()
    rename_bones: tuple[tuple[str, str], ...] = ()
    fold_bones: tuple[tuple[str, str], ...] = ()
    lock_pos_threshold: float = 0.08
    force_lock_bones: tuple[str, ...] = ()
    force_align_bones: tuple[str, ...] = ()
    bake_arm_pose_match: bool = False
    audit_pose: bool = False


def _smallest_decomp_glb(game: str, stem: str) -> str:
    lvl_dir = DECOMP_ROOT / game / "levels"
    hits = sorted(lvl_dir.glob(f"*/{stem}-lod0.glb"), key=lambda p: (p.stat().st_size, p.parent.name))
    if not hits:
        return f"opengoal/decompiler_out/{game}/levels/common/{stem}-lod0.glb"
    return hits[0].relative_to(REPO_ROOT).as_posix()


def build_jobs() -> list[RebindJob]:
    s_daxter_hr = _smallest_decomp_glb("jak3", "daxter-highres")
    s_samos_hr = _smallest_decomp_glb("jak3", "samos-highres")
    s_jakone_hr = _smallest_decomp_glb("jak2", "jakone-highres")
    s_jak2_hr = _smallest_decomp_glb("jak2", "jak-highres")
    s_jak3_hr = _smallest_decomp_glb("jak3", "jak-highres")
    s_jakc_hr = _smallest_decomp_glb("jak3", "jakc-highres")

    s_j2_ashelin_hr = _smallest_decomp_glb("jak2", "ashelin-highres")
    s_j2_baron_hr = _smallest_decomp_glb("jak2", "baron-highres")
    s_j2_brutter_hr = _smallest_decomp_glb("jak2", "brutter-highres")
    s_j2_cg_hr = _smallest_decomp_glb("jak2", "crimson-guard-highres")
    s_j2_keira_hr = _smallest_decomp_glb("jak2", "keira-highres")
    s_j2_kid_hr = _smallest_decomp_glb("jak2", "kid-highres")
    s_j2_kor_hr = _smallest_decomp_glb("jak2", "kor-highres")
    s_j2_krew_hr = _smallest_decomp_glb("jak2", "krew-highres")
    s_j2_sig_hr = _smallest_decomp_glb("jak2", "sig-highres")

    s_j3_ashelin_hr = _smallest_decomp_glb("jak3", "ashelin-highres")
    s_j3_cg_hr = _smallest_decomp_glb("jak3", "crimson-guard-highres")

    s_jx_jakd_hr = _smallest_decomp_glb("jakx", "jakd-hr-cred")
    s_jx_dax_hr = _smallest_decomp_glb("jakx", "dax-hr-cred")
    s_jx_dax_pants = _smallest_decomp_glb("jakx", "daxter-highres")
    s_j2_darkjak_hr = _smallest_decomp_glb("jak2", "darkjak-highres")
    s_j3_darkjak_hr = _smallest_decomp_glb("jak3", "darkjak-highres")
    s_jx_kei_hr = _smallest_decomp_glb("jakx", "kei-hr-cred")
    s_jx_ash_hr = _smallest_decomp_glb("jakx", "ash-hr-cred")
    s_jx_kle_hr = _smallest_decomp_glb("jakx", "kle-hr-cred")
    s_jx_gtb_hr = _smallest_decomp_glb("jakx", "gtb-hr-cred")
    s_jx_ray_hr = _smallest_decomp_glb("jakx", "ray-hr-cred")
    s_jx_raz_hr = _smallest_decomp_glb("jakx", "raz-hr-cred")
    s_jx_sig_hr = _smallest_decomp_glb("jakx", "sig-hr-cred")
    s_jx_tor_hr = _smallest_decomp_glb("jakx", "tor-hr-cred")
    s_jx_pec_hr = _smallest_decomp_glb("jakx", "pec-hr-cred")
    s_jx_tha_hr = _smallest_decomp_glb("jakx", "tha-hr-cred")
    s_jx_thb_hr = _smallest_decomp_glb("jakx", "thb-hr-cred")
    s_jx_thc_hr = _smallest_decomp_glb("jakx", "thc-hr-cred")
    s_jx_ur8_hr = _smallest_decomp_glb("jakx", "ur8-hr-cred")

    return [
        # ---------------- JAK 1 ----------------
        RebindJob(
            game="jak1",
            target_key="jakone_highres_jak1",
            src_rel=s_jakone_hr,
            tgt_rel="JakHybridUE/RawAssets/Characters/eichar_og_morphs_ue.glb",
            override_match="jakone_highres_jak1",
            hide_mats=("charhold", "horn"),
            audit_pose=True,
        ),
        RebindJob(
            game="jak1",
            target_key="darkjak_highres_jak1",
            src_rel=s_j2_darkjak_hr,
            tgt_rel="JakHybridUE/RawAssets/Characters/eichar_og_morphs_ue.glb",
            override_match="jak1_darkjakhighres",
            audit_pose=True,
        ),
        RebindJob(
            game="jak1",
            target_key="sidekick",
            src_rel=s_daxter_hr,
            tgt_rel="JakHybridUE/RawAssets/Characters/sidekick_og_morphs_ue.glb",
            override_match="highres_daxter",
            fold_bones=(("tailFirst", "tailBase"),),
            force_align_bones=("tailBase", "tailMid", "tailEnd"),
            audit_pose=True,
        ),
        RebindJob(
            game="jak1",
            target_key="daxter_jakx_pants",
            src_rel=s_jx_dax_pants,
            tgt_rel="JakHybridUE/RawAssets/Characters/sidekick_og_morphs_ue.glb",
            override_match="jak1_daxterjakxpants",
            rename_bones=(
                ("Tail1", "tailBase"), ("Tail3", "tailMid"), ("Tail5", "tailEnd"),
                ("flapL_A", "flapBaseL"), ("flapL_B", "flapMidL"),
                ("flapR_A", "flapBaseR"), ("flapR_B", "flapMidR"),
            ),
            fold_bones=(("Tail2", "tailBase"), ("Tail4", "tailMid")),
            force_align_bones=("tailBase", "tailMid", "tailEnd", "flapBaseL", "flapMidL", "flapBaseR", "flapMidR"),
            audit_pose=True,
        ),
        RebindJob(
            game="jak1",
            target_key="sage",
            src_rel=s_samos_hr,
            tgt_rel="JakHybridUE/RawAssets/NPCs/sage_morphs_ue.glb",
            override_match="highres_samos",
            force_lock_bones=("beard_lip", "belly", "beard", "ponytailBASE"),
            audit_pose=True,
        ),
        # ---------------- JAK 2 ----------------
        RebindJob(
            game="jak2",
            target_key="jakb",
            src_rel=s_jak2_hr,
            tgt_rel="opengoal/decompiler_out/jak2/levels/common/jakb-lod0.glb",
            override_match="jak2/mercactors/jakb",
            hide_mats=("horn",),
            audit_pose=True,
        ),
        RebindJob(
            game="jak2",
            target_key="jak2_prison_highres",
            src_rel=_smallest_decomp_glb("jak2", "jak-highres-prison"),
            tgt_rel="opengoal/decompiler_out/jak2/levels/common/jakb-lod0.glb",
            override_match="jak2_prisonhighres",
            hide_mats=("horn",),
            audit_pose=True,
        ),
        RebindJob(
            game="jak2",
            target_key="jak2_jakone_highres",
            src_rel=s_jakone_hr,
            tgt_rel="opengoal/decompiler_out/jak2/levels/common/jakb-lod0.glb",
            override_match="jak2_jakonehighres",
            hide_mats=("charhold", "horn"),
            audit_pose=True,
        ),
        RebindJob(
            game="jak2",
            target_key="darkjak_highres_jak2",
            src_rel=s_j2_darkjak_hr,
            tgt_rel="opengoal/decompiler_out/jak2/levels/common/jakb-lod0.glb",
            override_match="jak2_darkjakhighres",
            audit_pose=True,
        ),
        RebindJob(
            game="jak2",
            target_key="daxter",
            src_rel=s_daxter_hr,
            tgt_rel="opengoal/decompiler_out/jak2/levels/common/daxter-lod0.glb",
            override_match="jak2/mercactors/daxter",
            fold_bones=(("tailFirst", "tailBase"),),
            force_align_bones=("tailBase", "tailMid", "tailEnd"),
        ),
        RebindJob(
            game="jak2",
            target_key="daxter_jakx_pants",
            src_rel=s_jx_dax_pants,
            tgt_rel="opengoal/decompiler_out/jak2/levels/common/daxter-lod0.glb",
            override_match="jak2_daxterjakxpants",
            rename_bones=(
                ("Tail1", "tailBase"), ("Tail3", "tailMid"), ("Tail5", "tailEnd"),
                ("flapL_A", "flapBaseL"), ("flapL_B", "flapMidL"),
                ("flapR_A", "flapBaseR"), ("flapR_B", "flapMidR"),
            ),
            fold_bones=(("Tail2", "tailBase"), ("Tail4", "tailMid")),
            force_align_bones=("tailBase", "tailMid", "tailEnd", "flapBaseL", "flapMidL", "flapBaseR", "flapMidR"),
            audit_pose=True,
        ),
        RebindJob(
            game="jak2",
            target_key="samos",
            src_rel=s_samos_hr,
            tgt_rel="opengoal/decompiler_out/jak2/levels/stadblmp/samos-lod0.glb",
            override_match="jak2/mercactors/samos",
            force_lock_bones=("beard_lip", "belly", "beard", "ponytailBASE"),
        ),
        RebindJob(
            game="jak2",
            target_key="ashelin",
            src_rel=s_j2_ashelin_hr,
            tgt_rel=_smallest_decomp_glb("jak2", "ashelin"),
            override_match="jak2/mercactors/ashelin",
            audit_pose=True,
        ),
        RebindJob(
            game="jak2",
            target_key="baron",
            src_rel=s_j2_baron_hr,
            tgt_rel=_smallest_decomp_glb("jak2", "baron"),
            override_match="jak2/mercactors/baron",
            audit_pose=True,
        ),
        RebindJob(
            game="jak2",
            target_key="brutter-low",
            src_rel=s_j2_brutter_hr,
            tgt_rel=_smallest_decomp_glb("jak2", "brutter-low"),
            override_match="jak2/mercactors/brutter-low",
            hide_mats=("charhold",),
        ),
        RebindJob(
            game="jak2",
            target_key="crimson-guard",
            src_rel=s_j2_cg_hr,
            tgt_rel=_smallest_decomp_glb("jak2", "crimson-guard"),
            override_match="jak2/mercactors/crimson-guard/",
            force_lock_bones=("Larmplate", "Rarmplate"),
            audit_pose=True,
        ),
        RebindJob(
            game="jak2",
            target_key="crimson-guard-lowres",
            src_rel=s_j2_cg_hr,
            tgt_rel=_smallest_decomp_glb("jak2", "crimson-guard-lowres"),
            override_match="jak2/mercactors/crimson-guard-lowres",
            force_lock_bones=("Larmplate", "Rarmplate"),
        ),
        RebindJob(
            game="jak2",
            target_key="keira",
            src_rel=s_j2_keira_hr,
            tgt_rel=_smallest_decomp_glb("jak2", "keira"),
            override_match="jak2/mercactors/keira",
            hide_mats=("torch", "keira-mask", "keira-maskbolt"),
            hide_mat_bone_islands=(
                (
                    "keira-blackstrap",
                    (
                        "ltopstrap",
                        "ltopstrap2",
                        "rtopstrap",
                        "rtopstrap2",
                        "lbotstrap",
                        "lbotstrap2",
                        "rbotstrap",
                        "rbotstrap2",
                    ),
                ),
            ),
            force_align_bones=(
                "LmiddleB", "RmiddleB", "LmiddleC", "RmiddleC",
                "LindexB", "RindexB", "LindexC", "RindexC",
                "LringB", "RringB", "LringC", "RringC",
                "LpinkyB", "RpinkyB", "LpinkyC", "RpinkyC",
            ),
            audit_pose=True,
        ),
        RebindJob(
            game="jak2",
            target_key="kid",
            src_rel=s_j2_kid_hr,
            tgt_rel=_smallest_decomp_glb("jak2", "kid"),
            override_match="jak2/mercactors/kid",
        ),
        RebindJob(
            game="jak2",
            target_key="kor",
            src_rel=s_j2_kor_hr,
            tgt_rel=_smallest_decomp_glb("jak2", "kor"),
            override_match="jak2/mercactors/kor",
            force_lock_bones=("bagB",),
        ),
        RebindJob(
            game="jak2",
            target_key="krew-lowres",
            src_rel=s_j2_krew_hr,
            tgt_rel=_smallest_decomp_glb("jak2", "krew-lowres"),
            override_match="jak2/mercactors/krew-lowres",
        ),
        RebindJob(
            game="jak2",
            target_key="sig",
            src_rel=s_j2_sig_hr,
            tgt_rel=_smallest_decomp_glb("jak2", "sig"),
            override_match="jak2/mercactors/sig",
            hide_mats=("charhold",),
            audit_pose=True,
        ),
        # ---------------- JAK 3 ----------------
        RebindJob(
            game="jak3",
            target_key="jakb-c",
            src_rel=s_jakc_hr,
            tgt_rel="opengoal/decompiler_out/jak3/levels/common/jakb-c-lod0.glb",
            override_match="jak3/mercactors/jakb-c",
            hide_mats=("horn",),
            audit_pose=True,
        ),
        RebindJob(
            game="jak3",
            target_key="jakb-normal",
            src_rel=s_jak3_hr,
            tgt_rel="opengoal/decompiler_out/jak3/levels/common/jakb-normal-lod0.glb",
            override_match="jak3/mercactors/jakb-normal",
            hide_mats=("horn",),
        ),
        RebindJob(
            game="jak3",
            target_key="jakb-old",
            src_rel=s_jak3_hr,
            tgt_rel="opengoal/decompiler_out/jak3/levels/common/jakb-old-lod0.glb",
            override_match="jak3/mercactors/jakb-old",
            hide_mats=("horn",),
        ),
        RebindJob(
            game="jak3",
            target_key="jak3_jakone_highres",
            src_rel=s_jakone_hr,
            tgt_rel="opengoal/decompiler_out/jak3/levels/common/jakb-c-lod0.glb",
            override_match="jak3_jakonehighres",
            hide_mats=("charhold", "horn"),
            audit_pose=True,
        ),
        RebindJob(
            game="jak3",
            target_key="darkjak_highres_jak3",
            src_rel=s_j3_darkjak_hr,
            tgt_rel="opengoal/decompiler_out/jak3/levels/common/jakb-c-lod0.glb",
            override_match="jak3_darkjakhighres",
            audit_pose=True,
        ),
        RebindJob(
            game="jak3",
            target_key="daxter",
            src_rel=s_daxter_hr,
            tgt_rel="opengoal/decompiler_out/jak3/levels/common/daxter-lod0.glb",
            override_match="jak3/mercactors/daxter",
            fold_bones=(("tailFirst", "tailBase"),),
            force_align_bones=("tailBase", "tailMid", "tailEnd"),
        ),
        RebindJob(
            game="jak3",
            target_key="daxter_jakx_pants",
            src_rel=s_jx_dax_pants,
            tgt_rel="opengoal/decompiler_out/jak3/levels/common/daxter-lod0.glb",
            override_match="jak3_daxterjakxpants",
            rename_bones=(
                ("Tail1", "tailBase"), ("Tail3", "tailMid"), ("Tail5", "tailEnd"),
                ("flapL_A", "flapBaseL"), ("flapL_B", "flapMidL"),
                ("flapR_A", "flapBaseR"), ("flapR_B", "flapMidR"),
            ),
            fold_bones=(("Tail2", "tailBase"), ("Tail4", "tailMid")),
            force_align_bones=("tailBase", "tailMid", "tailEnd", "flapBaseL", "flapMidL", "flapBaseR", "flapMidR"),
            audit_pose=True,
        ),
        RebindJob(
            game="jak3",
            target_key="ashelin",
            src_rel=s_j3_ashelin_hr,
            tgt_rel=_smallest_decomp_glb("jak3", "ashelin"),
            override_match="jak3/mercactors/ashelin",
        ),
        RebindJob(
            game="jak3",
            target_key="crimson-guard",
            src_rel=s_j3_cg_hr,
            tgt_rel=_smallest_decomp_glb("jak3", "crimson-guard"),
            override_match="jak3/mercactors/crimson-guard",
            force_lock_bones=("Larmplate", "Rarmplate"),
        ),
        # NOTE: jak3/jinx excluded — gameplay jinx has incompatible A-pose & leg proportions (1.65m arm / 0.30m knee diff vs jinx-highres).
        # ---------------- JAK X (19 driver swaps) ----------------
        RebindJob(
            game="jakx",
            target_key="jakd",
            src_rel=s_jx_jakd_hr,
            tgt_rel=_smallest_decomp_glb("jakx", "jakd"),
            override_match="jakx/mercactors/jakd/",
            audit_pose=True,
        ),
        RebindJob(
            game="jakx",
            target_key="dax-driver",
            src_rel=s_jx_dax_hr,
            tgt_rel=_smallest_decomp_glb("jakx", "dax-driver"),
            override_match="jakx/mercactors/dax-driver",
        ),
        RebindJob(
            game="jakx",
            target_key="daxter",
            src_rel=s_jx_dax_hr,
            tgt_rel=_smallest_decomp_glb("jakx", "daxter"),
            override_match="jakx/mercactors/daxter",
        ),
        RebindJob(
            game="jakx",
            target_key="daxter_classic_highres",
            src_rel=s_daxter_hr,
            tgt_rel=_smallest_decomp_glb("jakx", "daxter"),
            override_match="jakx_daxterclassichighres",
            fold_bones=(("tailFirst", "tailBase"),),
            force_align_bones=("tailBase", "tailMid", "tailEnd"),
            audit_pose=True,
        ),
        RebindJob(
            game="jakx",
            target_key="dax_driver_classic_highres",
            src_rel=s_daxter_hr,
            tgt_rel=_smallest_decomp_glb("jakx", "dax-driver"),
            override_match="jakx_daxdriverclassichighres",
            fold_bones=(("tailFirst", "tailBase"),),
            force_align_bones=("tailBase", "tailMid", "tailEnd"),
            audit_pose=True,
        ),
        RebindJob(
            game="jakx",
            target_key="keira",
            src_rel=s_jx_kei_hr,
            tgt_rel=_smallest_decomp_glb("jakx", "keira"),
            override_match="jakx/mercactors/keira",
            hide_mats=("torch", "keira-mask", "keira-maskbolt"),
            hide_mat_bone_islands=(
                (
                    "keira-blackstrap",
                    (
                        "ltopstrap", "ltopstrap2", "rtopstrap", "rtopstrap2",
                        "lbotstrap", "lbotstrap2", "rbotstrap", "rbotstrap2",
                    ),
                ),
            ),
            force_lock_bones=("neck", "stomach"),
        ),
        RebindJob(
            game="jakx",
            target_key="ashelin",
            src_rel=s_jx_ash_hr,
            tgt_rel=_smallest_decomp_glb("jakx", "ashelin"),
            override_match="jakx/mercactors/ashelin",
            hide_mats=("gunbarrel",),
            hide_bones=("gun",),
        ),
        RebindJob(
            game="jakx",
            target_key="klever",
            src_rel=s_jx_kle_hr,
            tgt_rel=_smallest_decomp_glb("jakx", "klever"),
            override_match="jakx/mercactors/klever",
            hide_mats=("klever-gunmetal",),
            hide_bones=("gun",),
        ),
        RebindJob(
            game="jakx",
            target_key="raceblitz",
            src_rel=s_jx_gtb_hr,
            tgt_rel=_smallest_decomp_glb("jakx", "raceblitz"),
            override_match="jakx/mercactors/raceblitz",
        ),
        RebindJob(
            game="jakx",
            target_key="racerayn",
            src_rel=s_jx_ray_hr,
            tgt_rel=_smallest_decomp_glb("jakx", "racerayn"),
            override_match="jakx/mercactors/racerayn",
        ),
        RebindJob(
            game="jakx",
            target_key="razer",
            src_rel=s_jx_raz_hr,
            tgt_rel=_smallest_decomp_glb("jakx", "razer"),
            override_match="jakx/mercactors/razer",
        ),
        RebindJob(
            game="jakx",
            target_key="racesig",
            src_rel=s_jx_sig_hr,
            tgt_rel=_smallest_decomp_glb("jakx", "racesig"),
            override_match="jakx/mercactors/racesig",
        ),
        RebindJob(
            game="jakx",
            target_key="racetorn",
            src_rel=s_jx_tor_hr,
            tgt_rel=_smallest_decomp_glb("jakx", "racetorn"),
            override_match="jakx/mercactors/racetorn",
            hide_mats=("gunbarrel", "charhold"),
        ),
        RebindJob(
            game="jakx",
            target_key="pecker-driver",
            src_rel=s_jx_pec_hr,
            tgt_rel=_smallest_decomp_glb("jakx", "pecker-driver"),
            override_match="jakx/mercactors/pecker-driver",
        ),
        RebindJob(
            game="jakx",
            target_key="thuga-low",
            src_rel=s_jx_tha_hr,
            tgt_rel=_smallest_decomp_glb("jakx", "thuga-low"),
            override_match="jakx/mercactors/thuga-low",
        ),
        RebindJob(
            game="jakx",
            target_key="thugb-low",
            src_rel=s_jx_thb_hr,
            tgt_rel=_smallest_decomp_glb("jakx", "thugb-low"),
            override_match="jakx/mercactors/thugb-low",
        ),
        RebindJob(
            game="jakx",
            target_key="thugc-low",
            src_rel=s_jx_thc_hr,
            tgt_rel=_smallest_decomp_glb("jakx", "thugc-low"),
            override_match="jakx/mercactors/thugc-low",
        ),
        RebindJob(
            game="jakx",
            target_key="ur-86-low",
            src_rel=s_jx_ur8_hr,
            tgt_rel=_smallest_decomp_glb("jakx", "ur-86-low"),
            override_match="jakx/mercactors/ur-86-low",
            force_lock_bones=("neck",),
        ),
        # Classic unlockable Jak 1/2/3 driver skins in Jak X (Jak X stores 1.4x baked into mesh & bones!)
        RebindJob(
            game="jakx",
            target_key="jak",
            src_rel=s_jakone_hr,
            tgt_rel=_smallest_decomp_glb("jakx", "jak"),
            override_match="jakx/mercactors/jak/",
            uniform_scale=1.4,
            scale_pivot_gltf=(0.0, 1.442, 0.0),
            hide_mats=("charhold", "horn"),
        ),
        RebindJob(
            game="jakx",
            target_key="jakb",
            src_rel=s_jak2_hr,
            tgt_rel=_smallest_decomp_glb("jakx", "jakb"),
            override_match="jakx/mercactors/jakb/",
            uniform_scale=1.4,
            scale_pivot_gltf=(0.0, 1.442, 0.0),
            hide_mats=("horn",),
        ),
        RebindJob(
            game="jakx",
            target_key="jakc",
            src_rel=s_jakc_hr,
            tgt_rel=_smallest_decomp_glb("jakx", "jakc"),
            override_match="jakx/mercactors/jakc/",
            uniform_scale=1.4,
            scale_pivot_gltf=(0.0, 1.442, 0.0),
            hide_mats=("horn",),
        ),
    ]


def _mat4_from_colmajor(vals: tuple[float, ...] | list[float]) -> Matrix:
    return Matrix(
        (
            (vals[0], vals[4], vals[8], vals[12]),
            (vals[1], vals[5], vals[9], vals[13]),
            (vals[2], vals[6], vals[10], vals[14]),
            (vals[3], vals[7], vals[11], vals[15]),
        )
    )


def parse_glb_bone_world_mats(glb_path: Path) -> tuple[dict[str, Matrix], dict[str, str | None]]:
    """Return ({bone_name: glTF_Y_up_world_bind_matrix}, {bone_name: parent_name}) from a GLB."""
    with glb_path.open("rb") as f:
        magic, _ver, _length = struct.unpack("<III", f.read(12))
        if magic != 0x46546C67:
            raise ValueError(f"Not a valid GLB: {glb_path}")
        clen, _ctype = struct.unpack("<II", f.read(8))
        gltf = json.loads(f.read(clen).decode("utf-8"))
        blen, _btype = struct.unpack("<II", f.read(8))
        bin_data = f.read(blen)

    nodes = gltf.get("nodes", [])
    skins = gltf.get("skins", [])
    if not skins:
        return {}, {}

    skin = skins[0]
    joints = skin["joints"]
    joint_set = set(joints)

    parent_idx: dict[int, int] = {}
    for ni, n in enumerate(nodes):
        for ch in n.get("children", []):
            parent_idx[ch] = ni

    ibm_acc = gltf["accessors"][skin["inverseBindMatrices"]]
    bv = gltf["bufferViews"][ibm_acc["bufferView"]]
    off = bv.get("byteOffset", 0) + ibm_acc.get("byteOffset", 0)
    raw = struct.unpack_from(f"<{ibm_acc['count'] * 16}f", bin_data, off)

    mats: dict[str, Matrix] = {}
    parents: dict[str, str | None] = {}
    for i, ji in enumerate(joints):
        nm = nodes[ji].get("name", f"joint_{i}")
        ibm = _mat4_from_colmajor(raw[i * 16 : (i + 1) * 16])
        mats[nm] = ibm.inverted()
        pi = parent_idx.get(ji)
        parents[nm] = nodes[pi].get("name") if (pi is not None and pi in joint_set) else None
    return mats, parents


def _rot_diff_deg(ma: Matrix, mb: Matrix) -> float:
    qa = ma.to_3x3().normalized().to_quaternion()
    qb = mb.to_3x3().normalized().to_quaternion()
    dot = min(1.0, abs(qa.dot(qb)))
    return math.degrees(2.0 * math.acos(dot))


def _clear_scene() -> None:
    bpy.ops.wm.read_factory_settings(use_empty=True)


def _strip_shape_keys(mesh_obj: bpy.types.Object) -> None:
    if not mesh_obj.data.shape_keys:
        return
    kb = mesh_obj.data.shape_keys.key_blocks
    if len(kb) > 0:
        basis_coords = [0.0] * (len(mesh_obj.data.vertices) * 3)
        kb[0].data.foreach_get("co", basis_coords)
        mesh_obj.shape_key_clear()
        mesh_obj.data.vertices.foreach_set("co", basis_coords)
        mesh_obj.data.update()


def _delete_unwanted_faces(
    mesh_obj: bpy.types.Object,
    hide_mats: tuple[str, ...],
    hide_mat_bone_islands: tuple[tuple[str, tuple[str, ...]], ...],
    hide_bones: tuple[str, ...] = (),
) -> int:
    if not hide_mats and not hide_mat_bone_islands and not hide_bones:
        return 0
    import bmesh

    hide_lower = tuple(h.lower() for h in hide_mats)
    hide_bones_lower = {b.lower() for b in hide_bones}
    vg_names = {vg.index: vg.name.lower() for vg in mesh_obj.vertex_groups}

    bm = bmesh.new()
    bm.from_mesh(mesh_obj.data)
    bm.faces.ensure_lookup_table()
    dlayer = bm.verts.layers.deform.verify()

    to_del = []
    for f in bm.faces:
        mat = mesh_obj.data.materials[f.material_index] if f.material_index < len(mesh_obj.data.materials) else None
        mname = (mat.name if mat else "").lower()
        if any(h in mname for h in hide_lower):
            to_del.append(f)
            continue
        if hide_bones_lower:
            w_hit = 0.0
            w_tot = 0.0
            for v in f.verts:
                for vg_i, w in v[dlayer].items():
                    w_tot += w
                    if vg_names.get(vg_i, "") in hide_bones_lower:
                        w_hit += w
            if w_tot > 0.0 and (w_hit / w_tot) > 0.5:
                to_del.append(f)
                continue
        if hide_mat_bone_islands:
            matched_rule = False
            for m_sub, bone_subs in hide_mat_bone_islands:
                if m_sub.lower() in mname:
                    b_low = tuple(b.lower() for b in bone_subs)
                    w_hit = 0.0
                    w_tot = 0.0
                    for v in f.verts:
                        for vg_i, w in v[dlayer].items():
                            w_tot += w
                            gn = vg_names.get(vg_i, "")
                            if any(gn == bs for bs in b_low):
                                w_hit += w
                    if w_tot > 0.0 and (w_hit / w_tot) > 0.5:
                        matched_rule = True
                        break
            if matched_rule:
                to_del.append(f)

    del_cnt = len(to_del)
    if to_del:
        bmesh.ops.delete(bm, geom=to_del, context="FACES")
        bm.to_mesh(mesh_obj.data)
        mesh_obj.data.update()
    bm.free()
    return del_cnt


def _fold_vertex_group(mesh_obj: bpy.types.Object, src_name: str, dst_name: str) -> int:
    src_vg = mesh_obj.vertex_groups.get(src_name)
    if src_vg is None:
        return 0
    dst_vg = mesh_obj.vertex_groups.get(dst_name)
    if dst_vg is None:
        dst_vg = mesh_obj.vertex_groups.new(name=dst_name)
    moved = 0
    for v in mesh_obj.data.vertices:
        sw = 0.0
        dw = 0.0
        for g in v.groups:
            if g.group == src_vg.index:
                sw = g.weight
            elif g.group == dst_vg.index:
                dw = g.weight
        if sw > 0.0:
            dst_vg.add([v.index], min(1.0, dw + sw), "REPLACE")
            src_vg.remove([v.index])
            moved += 1
    return moved


def _uniform_scale_around_pivot(
    arm_obj: bpy.types.Object,
    mesh_objs: list[bpy.types.Object],
    scale: float,
    pivot_bl: Vector,
) -> None:
    if abs(scale - 1.0) < 1e-6:
        return
    # Apply existing object transforms first
    bpy.ops.object.select_all(action="DESELECT")
    arm_obj.select_set(True)
    for m in mesh_objs:
        m.select_set(True)
    bpy.context.view_layer.objects.active = arm_obj
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)

    # Scale mesh vertices around pivot
    for m in mesh_objs:
        co = [0.0] * (len(m.data.vertices) * 3)
        m.data.vertices.foreach_get("co", co)
        px, py, pz = pivot_bl.x, pivot_bl.y, pivot_bl.z
        for i in range(0, len(co), 3):
            co[i] = px + (co[i] - px) * scale
            co[i + 1] = py + (co[i + 1] - py) * scale
            co[i + 2] = pz + (co[i + 2] - pz) * scale
        m.data.vertices.foreach_set("co", co)
        m.data.update()

    # Scale armature edit bones uniformly around pivot (pure position scale, preserving axes!)
    bpy.ops.object.select_all(action="DESELECT")
    arm_obj.select_set(True)
    bpy.context.view_layer.objects.active = arm_obj
    bpy.ops.object.mode_set(mode="EDIT")
    for eb in arm_obj.data.edit_bones:
        eb.use_connect = False
    for eb in arm_obj.data.edit_bones:
        eb.head = pivot_bl + (eb.head - pivot_bl) * scale
        eb.tail = pivot_bl + (eb.tail - pivot_bl) * scale
    bpy.ops.object.mode_set(mode="OBJECT")


def _bake_arm_pose_to_target(
    arm_obj: bpy.types.Object,
    mesh_objs: list[bpy.types.Object],
    tgt_bl_mats: dict[str, Matrix],
) -> None:
    """Rotate T-pose shoulder/upper-arm chains into gameplay A-pose and bake mesh verts."""
    bpy.ops.object.select_all(action="DESELECT")
    arm_obj.select_set(True)
    bpy.context.view_layer.objects.active = arm_obj
    bpy.ops.object.mode_set(mode="POSE")

    # Reset pose
    for pb in arm_obj.pose.bones:
        pb.matrix_basis = Matrix.Identity(4)
    bpy.context.view_layer.update()

    # Determine bone chains to align by direction from bone -> child bone
    def _align_dir(bone_name: str, child_name: str) -> None:
        pb = arm_obj.pose.bones.get(bone_name)
        ch = arm_obj.pose.bones.get(child_name)
        if pb is None or ch is None:
            return
        if bone_name not in tgt_bl_mats or child_name not in tgt_bl_mats:
            return
        bpy.context.view_layer.update()
        cur_p = arm_obj.matrix_world @ pb.head
        cur_c = arm_obj.matrix_world @ ch.head
        tgt_p = tgt_bl_mats[bone_name].to_translation()
        tgt_c = tgt_bl_mats[child_name].to_translation()
        cur_v = (cur_c - cur_p)
        tgt_v = (tgt_c - tgt_p)
        if cur_v.length < 1e-4 or tgt_v.length < 1e-4:
            return
        q_delta = cur_v.normalized().rotation_difference(tgt_v.normalized())
        cur_m = (arm_obj.matrix_world @ pb.matrix).copy()
        new_rot = q_delta.to_matrix().to_4x4() @ cur_m.to_3x3().to_4x4()
        new_m = Matrix.Translation(cur_m.to_translation()) @ new_rot
        pb.matrix = arm_obj.matrix_world.inverted() @ new_m
        bpy.context.view_layer.update()

    # Align left and right shoulder -> elbow -> hand -> middle finger
    for side in ("L", "R"):
        for a, b in (
            (f"{side}shoulder", f"{side}elbow"),
            (f"{side}arm", f"{side}elbow"),
            (f"{side}arm", f"{side}forarm"),
            (f"{side}elbow", f"{side}hand"),
            (f"{side}forarm", f"sk_{side.lower()}hand"),
            (f"{side}hand", f"{side}middleA"),
            (f"{side}middleA", f"{side}middleB"),
        ):
            _align_dir(a, b)

    bpy.ops.object.mode_set(mode="OBJECT")

    # Bake posed mesh deformations cleanly and keep armature modifier intact
    for m in mesh_objs:
        bpy.ops.object.select_all(action="DESELECT")
        m.select_set(True)
        bpy.context.view_layer.objects.active = m
        arm_mods = [mod for mod in m.modifiers if mod.type == "ARMATURE"]
        for mod in arm_mods:
            mod_name = mod.name
            mod_obj = mod.object
            bpy.ops.object.modifier_apply(modifier=mod_name)
            new_mod = m.modifiers.new(name=mod_name, type="ARMATURE")
            new_mod.object = mod_obj

    # Bake pose into rest pose so bones match the posed mesh positions
    bpy.ops.object.select_all(action="DESELECT")
    arm_obj.select_set(True)
    bpy.context.view_layer.objects.active = arm_obj
    bpy.ops.object.mode_set(mode="POSE")
    bpy.ops.pose.armature_apply(selected=False)
    bpy.ops.object.mode_set(mode="OBJECT")


def _set_edit_bone_matrix(eb: bpy.types.EditBone, target_world_mat: Matrix, arm_world_inv: Matrix, length: float = 0.05) -> None:
    """Assign exact EditBone local matrix matching target_world_mat without degenerate zero length."""
    local_m = arm_world_inv @ target_world_mat
    rot3 = local_m.to_3x3().normalized()
    pos = local_m.to_translation()
    # Blender EditBone.matrix expects orthonormal basis where column 1 (+Y) is bone direction (tail - head)
    eb.use_connect = False
    eb.head = pos
    eb.tail = pos + rot3.col[1] * max(length, 0.02)
    eb.align_roll(rot3.col[2])


def _normalize_weights_and_check(mesh_objs: list[bpy.types.Object]) -> tuple[int, int]:
    unweighted = 0
    total_verts = 0
    for m in mesh_objs:
        bpy.ops.object.select_all(action="DESELECT")
        m.select_set(True)
        bpy.context.view_layer.objects.active = m
        if m.vertex_groups:
            bpy.ops.object.vertex_group_limit_total(group_select_mode="ALL", limit=4)
            bpy.ops.object.vertex_group_normalize_all(group_select_mode="ALL", lock_active=False)
        for v in m.data.vertices:
            total_verts += 1
            if sum(g.weight for g in v.groups) < 1e-5:
                unweighted += 1
    return total_verts, unweighted


def _unscale_gltf_mats(mats: dict[str, Matrix]) -> tuple[dict[str, Matrix], float]:
    """Strip uniform scale factor from glTF world bone matrices around 'main' pivot."""
    ref_m = mats.get("main") or mats.get("align") or mats.get("hips") or next(iter(mats.values()), None)
    if ref_m is None:
        return mats, 1.0
    sc = ref_m.to_scale()
    s = (sc.x + sc.y + sc.z) / 3.0
    if abs(s - 1.0) < 1e-3 or s < 1e-4:
        return {nm: Matrix.Translation(m.to_translation()) @ m.to_3x3().normalized().to_4x4() for nm, m in mats.items()}, 1.0
    pivot = ref_m.to_translation()
    out: dict[str, Matrix] = {}
    for nm, m in mats.items():
        pos = pivot + (m.to_translation() - pivot) / s
        rot = m.to_3x3().normalized().to_4x4()
        out[nm] = Matrix.Translation(pos) @ rot
    return out, s


def _verify_exported_glb(
    out_glb: Path,
    tgt_gltf_mats: dict[str, Matrix],
    locked_bones: set[str],
    force_align_bones: set[str],
) -> tuple[int, float, float, str, str]:
    out_mats_raw, _ = parse_glb_bone_world_mats(out_glb)
    out_mats, _ = _unscale_gltf_mats(out_mats_raw)
    tgt_mats, _ = _unscale_gltf_mats(tgt_gltf_mats)
    common = sorted((set(out_mats) & set(tgt_mats)) - locked_bones - {"align", "prejoint"})
    max_pos = 0.0
    max_rot = 0.0
    worst_p = ""
    worst_r = ""
    for nm in common:
        mo = out_mats[nm]
        mt = tgt_mats[nm]
        pd = (mo.to_translation() - mt.to_translation()).length
        rd = _rot_diff_deg(mo, mt)
        if pd > max_pos:
            max_pos = pd
            worst_p = nm
        if rd > max_rot:
            max_rot = rd
            worst_r = nm
    return len(common), max_pos, max_rot, worst_p, worst_r


def run_job(job: RebindJob) -> dict[str, Any]:
    src_path = REPO_ROOT / job.src_rel
    tgt_path = REPO_ROOT / job.tgt_rel
    out_path = OUT_ROOT / job.game / f"{job.target_key}.glb"
    out_path.parent.mkdir(parents=True, exist_ok=True)

    if not src_path.is_file():
        return {"id": f"{job.game}/{job.target_key}", "ok": False, "error": f"Missing src: {src_path}"}
    if not tgt_path.is_file():
        return {"id": f"{job.game}/{job.target_key}", "ok": False, "error": f"Missing tgt: {tgt_path}"}

    tgt_gltf_mats_raw, _tgt_parents = parse_glb_bone_world_mats(tgt_path)
    tgt_gltf_mats, tgt_scale = _unscale_gltf_mats(tgt_gltf_mats_raw)
    # Blender's glTF importer maps glTF world bone matrix M_gltf directly to M_bl = C_GLTF_TO_BL @ M_gltf
    tgt_bl_mats = {nm: (C_GLTF_TO_BL @ m) for nm, m in tgt_gltf_mats.items()}

    _clear_scene()
    bpy.ops.import_scene.gltf(filepath=str(src_path))

    # Remove all cutscene animations
    for act in list(bpy.data.actions):
        bpy.data.actions.remove(act)

    # Remove Blender glTF importer's bone-shape Icosphere objects before collecting meshes
    for o in list(bpy.data.objects):
        if o.type == "MESH" and o.name.startswith("Icosphere"):
            bpy.data.objects.remove(o, do_unlink=True)

    arm_objs = [o for o in bpy.data.objects if o.type == "ARMATURE"]
    mesh_objs = [o for o in bpy.data.objects if o.type == "MESH"]
    if not arm_objs or not mesh_objs:
        return {"id": f"{job.game}/{job.target_key}", "ok": False, "error": "Missing armature or mesh after import"}
    arm_obj = arm_objs[0]

    # Remove any extra empty/camera/light objects
    for o in list(bpy.data.objects):
        if o != arm_obj and o not in mesh_objs:
            bpy.data.objects.remove(o, do_unlink=True)

    # Strip shape keys cleanly
    for m in mesh_objs:
        _strip_shape_keys(m)

    # Delete unwanted cutscene materials/geometry (e.g. Dark Jak horns, charHOLD, Keira mask/torch)
    deleted_faces = 0
    for m in mesh_objs:
        deleted_faces += _delete_unwanted_faces(m, job.hide_mats, job.hide_mat_bone_islands, job.hide_bones)

    # Uniform scale around pivot (Jak 1 jakone-highres -> 1/1.4 around main)
    if abs(job.uniform_scale - 1.0) > 1e-6:
        pivot_bl = (C_GLTF_TO_BL @ Vector(job.scale_pivot_gltf))
        _uniform_scale_around_pivot(arm_obj, mesh_objs, job.uniform_scale, pivot_bl)
    else:
        bpy.ops.object.select_all(action="DESELECT")
        arm_obj.select_set(True)
        for m in mesh_objs:
            m.select_set(True)
        bpy.context.view_layer.objects.active = arm_obj
        bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)

    # Rename mismatched bone names before folding (e.g. Jak X Daxter Tail1/3/5 & flapL_A/B -> tailBase/Mid/End & flapBase/Mid)
    if job.rename_bones:
        for src_b, dst_b in job.rename_bones:
            b = arm_obj.data.bones.get(src_b)
            if b is not None and arm_obj.data.bones.get(dst_b) is None:
                b.name = dst_b
            for m in mesh_objs:
                vg = m.vertex_groups.get(src_b)
                if vg is not None and m.vertex_groups.get(dst_b) is None:
                    vg.name = dst_b

    # Fold extra bridge bones (e.g. Daxter tailFirst -> tailBase)
    folded_verts = 0
    for src_b, dst_b in job.fold_bones:
        for m in mesh_objs:
            folded_verts += _fold_vertex_group(m, src_b, dst_b)

    # Optional A-pose bake (e.g. Jak 3 jinx-highres T-pose -> gameplay A-pose)
    if job.bake_arm_pose_match:
        _bake_arm_pose_to_target(arm_obj, mesh_objs, tgt_bl_mats)

    # Re-bind EditBones to EXACT gameplay target matrices for matched bones
    bpy.ops.object.select_all(action="DESELECT")
    arm_obj.select_set(True)
    bpy.context.view_layer.objects.active = arm_obj
    bpy.ops.object.mode_set(mode="EDIT")

    arm_world_inv = arm_obj.matrix_world.inverted()
    locked_bones: set[str] = set(job.force_lock_bones)
    force_align_set = set(job.force_align_bones)
    aligned_count = 0

    for eb in arm_obj.data.edit_bones:
        eb.use_connect = False

    # Measure raw bone positions BEFORE modifying
    raw_bl_heads = {eb.name: (arm_obj.matrix_world @ eb.head).copy() for eb in arm_obj.data.edit_bones}
    raw_lengths = {eb.name: max(0.02, eb.length) for eb in arm_obj.data.edit_bones}

    for eb in arm_obj.data.edit_bones:
        nm = eb.name
        if nm not in tgt_bl_mats or nm in ("align", "prejoint"):
            continue
        tgt_m = tgt_bl_mats[nm]
        pd = (raw_bl_heads[nm] - tgt_m.to_translation()).length
        if nm in locked_bones:
            continue
        if nm not in force_align_set and pd > job.lock_pos_threshold:
            locked_bones.add(nm)
            continue
        _set_edit_bone_matrix(eb, tgt_m, arm_world_inv, length=raw_lengths[nm])
        aligned_count += 1

    bpy.ops.object.mode_set(mode="OBJECT")

    # Enforce max 4 influences + normalize + check unweighted verts
    total_verts, unweighted = _normalize_weights_and_check(mesh_objs)

    # Select only armature + meshes and export GLB
    bpy.ops.object.select_all(action="DESELECT")
    arm_obj.select_set(True)
    for m in mesh_objs:
        m.select_set(True)
    bpy.context.view_layer.objects.active = arm_obj

    bpy.ops.export_scene.gltf(
        filepath=str(out_path),
        export_format="GLB",
        use_selection=True,
        export_apply=False,
        export_skins=True,
        export_all_influences=False,
        export_morph=False,
        export_materials="EXPORT",
        export_texcoords=True,
        export_normals=True,
        export_attributes=True,
        export_animations=False,
        export_yup=True,
    )

    n_common, max_pos, max_rot, worst_p, worst_r = _verify_exported_glb(
        out_path, tgt_gltf_mats_raw, locked_bones, force_align_set
    )

    tris = sum(len(m.data.polygons) for m in mesh_objs)
    size_mb = out_path.stat().st_size / (1024 * 1024)
    ok = (unweighted == 0) and (max_pos < 0.005) and (max_rot < 1.0)
    res = {
        "id": f"{job.game}/{job.target_key}",
        "ok": ok,
        "out": str(out_path),
        "override_match": job.override_match,
        "tris": tris,
        "size_mb": round(size_mb, 2),
        "verts": total_verts,
        "unweighted": unweighted,
        "deleted_faces": deleted_faces,
        "folded_verts": folded_verts,
        "aligned_bones": aligned_count,
        "common_checked": n_common,
        "locked_bones": sorted(locked_bones),
        "max_pos_diff_m": round(max_pos, 6),
        "worst_pos_bone": worst_p,
        "max_rot_diff_deg": round(max_rot, 3),
        "worst_rot_bone": worst_r,
    }
    status = "PASS" if ok else "WARN"
    print(
        f"[{status}] {res['id']:30s} | {tris:6d}t | {size_mb:5.2f}MB | del={deleted_faces:4d} fold={folded_verts:3d} "
        f"| align={aligned_count:2d} lock={sorted(locked_bones)} | unwt={unweighted} "
        f"| max_pos={max_pos:.5f}m({worst_p}) max_rot={max_rot:.2f}deg({worst_r})",
        flush=True,
    )
    return res


def update_bone_overrides(results: list[dict[str, Any]]) -> None:
    if BONE_OVERRIDES_PATH.is_file():
        data = json.loads(BONE_OVERRIDES_PATH.read_text(encoding="utf-8"))
    else:
        data = {"overrides": []}

    existing = data.get("overrides", [])
    # Expand logical matches (e.g. highres_samos -> all 3 Jak 1 Samos UE asset paths)
    extra_aliases = {
        "highres_samos": ("sage_morphs_ue", "sage-bluehut", "sage-village3"),
    }
    managed_matches: set[str] = {"jak3/mercactors/jinx"}
    for r in results:
        om = r.get("override_match")
        if om:
            managed_matches.update(extra_aliases.get(om, (om,)))
    kept = [e for e in existing if e.get("match") not in managed_matches]

    for r in results:
        if r.get("locked_bones") and r.get("override_match"):
            om = r["override_match"]
            for m in extra_aliases.get(om, (om,)):
                kept.append(
                    {
                        "match": m,
                        "bones": {b: 0.0 for b in r["locked_bones"]},
                    }
                )

    data["overrides"] = kept
    BONE_OVERRIDES_PATH.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
    print(f"Updated {BONE_OVERRIDES_PATH} ({len(kept)} total override rules).", flush=True)


def parse_args() -> argparse.Namespace:
    argv = sys.argv
    if "--" in argv:
        argv = argv[argv.index("--") + 1 :]
    else:
        argv = []
    p = argparse.ArgumentParser()
    p.add_argument("--only", default="", help="Comma-separated game/target_key filter")
    p.add_argument("--no-overrides-update", action="store_true")
    return p.parse_args(argv)


def main() -> int:
    args = parse_args()
    jobs = build_jobs()
    if args.only:
        want = {x.strip() for x in args.only.split(",") if x.strip()}
        jobs = [j for j in jobs if f"{j.game}/{j.target_key}" in want]
        if not jobs:
            print(f"No matching jobs for --only {args.only}", flush=True)
            return 1

    results = []
    for j in jobs:
        results.append(run_job(j))

    if not args.no_overrides_update:
        update_bone_overrides(results)

    summary_path = OUT_ROOT / "_rebind_summary.json"
    summary_path.parent.mkdir(parents=True, exist_ok=True)
    summary_path.write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")

    passed = sum(1 for r in results if r["ok"])
    failed = len(results) - passed
    print(f"\n=== REBIND SUMMARY: {passed}/{len(results)} PASS, {failed} WARN/FAIL ===", flush=True)
    for r in results:
        if not r["ok"]:
            print(f"  WARN/FAIL: {r}", flush=True)
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
