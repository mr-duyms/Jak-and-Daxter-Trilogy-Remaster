"""Config-driven dual-UV Nano Banana character texture pipeline for Jak 1 heroes, NPCs, bosses & mobs.

Reuses the proven depth-tested 4-view turnaround projection + OkLab crevice fallback
+ material-aware PBR map baker from `jak_nano_texture_pipeline.py` for any rigged
character, NPC, boss, or creature GLB in `JakHybridUE/RawAssets/{Characters,NPCs,MercActors}/`.

Preserves:
  - All skeleton bones & blerc morph targets (zeroing non-Basis morphs on import)
  - COLOR_0 vertex color attribute ('Color') & original UV0 ('UVMap') (+ UV1 fur shell heights on Daxter)
  - Live eye material slots (`programmer_eye_left/right-envmap`)

Usage:
  python tools/character_nano_pipeline.py --list
  python tools/character_nano_pipeline.py --char daxter --stage print-prompt
  blender.exe --background --python-exit-code 1 --python tools/character_nano_pipeline.py -- --char daxter --stage ortho-input
  blender.exe --background --python-exit-code 1 --python tools/character_nano_pipeline.py -- --stage batch-ortho --skip-existing
  python tools/character_nano_pipeline.py --stage export-prompts
  blender.exe --background --python-exit-code 1 --python tools/character_nano_pipeline.py -- --char daxter --stage project-hybrid
  python tools/character_nano_pipeline.py --char daxter --stage verify-glb
  blender.exe --background --python-exit-code 1 --python tools/character_nano_pipeline.py -- --char daxter --stage render-compare
  python tools/character_nano_pipeline.py --char daxter --stage stage-assets
"""
from __future__ import annotations

import argparse
import gc
import json
import math
import re
import shutil
import sys
from dataclasses import dataclass, field
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]
TOOLS_DIR = REPO_ROOT / "tools"
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

try:
    import numpy as np
    import jak_nano_texture_pipeline as jp  # noqa: E402
except ImportError:
    np = None  # type: ignore[assignment]
    jp = None  # type: ignore[assignment]

RAW_DIR = REPO_ROOT / "JakHybridUE" / "RawAssets"
EYES_DIR = RAW_DIR / "Textures" / "Eyes"
HYBRID_RAW_DIR = RAW_DIR / "Textures" / "CharacterHybrid"
from texture_pack_paths import JAK1_CHARS_DIR

OUT_ROOT = JAK1_CHARS_DIR


@dataclass(frozen=True)
class CharacterSpec:
    char_id: str
    display_name: str
    glb_rel: str
    eye_tex: str
    uv_atlas_idx: int = 1
    expected_joints: int = 0
    expected_morphs: int = 0
    expected_mats: int = 0
    category: str = "npc"  # hero | npc | boss | mob
    ue_dest: str = ""
    tex_stem: str = ""
    skip_shell_prefix: str | None = None
    reuse_swatches: dict[str, str] = field(default_factory=dict)
    pbr_rules: dict[str, tuple[float, float, float]] = field(default_factory=dict)
    prompt_materials_desc: str = ""
    closeup_z_frac: float = 0.24
    front_cam_dist: float = 3.6
    capture_pose: dict[str, dict[str, tuple[float, float, float]]] = field(default_factory=dict)


def _source_glb(spec: CharacterSpec) -> Path:
    backup = OUT_ROOT / spec.char_id / f"{spec.char_id}_orig_source.glb"
    return backup if backup.is_file() else (RAW_DIR / spec.glb_rel)


def char_tex_stem(spec: CharacterSpec) -> str:
    if spec.tex_stem:
        return spec.tex_stem
    parts = [p.capitalize() for p in re.split(r"[^a-zA-Z0-9]+", spec.char_id) if p]
    return f"T_{''.join(parts)}_Hybrid"


def char_ue_dest(spec: CharacterSpec) -> str:
    if spec.ue_dest:
        return spec.ue_dest
    rel = Path(spec.glb_rel)
    top = rel.parts[0].lower()
    if top == "mercactors":
        return f"/Game/MercActors/{rel.stem}"
    if top == "npcs":
        npc_key = rel.stem.replace("_morphs_ue", "")
        return f"/Game/NPCs/{npc_key}"
    return f"/Game/Characters/{spec.char_id.capitalize()}"


def char_mesh_subdir(spec: CharacterSpec) -> str:
    return f"{char_ue_dest(spec)}/{Path(spec.glb_rel).stem}"


def _mob(
    char_id: str,
    display_name: str,
    desc: str,
    category: str = "mob",
    eye_tex: str = "",
    capture_pose: dict[str, dict[str, tuple[float, float, float]]] | None = None,
) -> dict[str, CharacterSpec]:
    return {
        char_id: CharacterSpec(
            char_id=char_id,
            display_name=display_name,
            glb_rel=f"MercActors/{char_id}.glb",
            eye_tex=eye_tex,
            uv_atlas_idx=1,
            category=category,
            prompt_materials_desc=desc,
            capture_pose=capture_pose or {},
        )
    }


def _npc_merc(
    char_id: str,
    display_name: str,
    desc: str,
    eye_tex: str = "",
    expected_morphs: int = 0,
    capture_pose: dict[str, dict[str, tuple[float, float, float]]] | None = None,
) -> dict[str, CharacterSpec]:
    return {
        char_id: CharacterSpec(
            char_id=char_id,
            display_name=display_name,
            glb_rel=f"MercActors/{char_id}.glb",
            eye_tex=eye_tex,
            uv_atlas_idx=1,
            expected_morphs=expected_morphs,
            category="npc",
            prompt_materials_desc=desc,
            capture_pose=capture_pose or {},
        )
    }


CHARACTER_REGISTRY: dict[str, CharacterSpec] = {
    # ---------------- Heroes ----------------
    "jak": CharacterSpec(
        char_id="jak",
        display_name="Jak",
        glb_rel="Characters/eichar_upgraded_ue.glb",
        eye_tex="01_jak_eye.png",
        uv_atlas_idx=1,
        expected_joints=83,
        expected_morphs=14,
        expected_mats=13,
        category="hero",
        ue_dest="/Game/Characters/Jak",
        tex_stem="T_Jak_Hybrid",
        pbr_rules={
            "bam-dullwhite": (1.2, 0.62, 0.0),
            "e-white": (0.8, 0.45, 0.0),
            "bam-armor": (2.4, 0.32, 0.80),
            "bam-target-16x16": (1.6, 0.18, 0.15),
            "bam-bignail": (1.4, 0.56, 0.0),
            "bam-multinail": (1.4, 0.56, 0.0),
            "bam-leather-belt": (2.6, 0.48, 0.0),
            "bam-streak-hair-128x64": (1.8, 0.56, 0.0),
        },
        prompt_materials_desc=(
            "stylized skin shading, spiky blonde-to-green hair strands, woven blue tunic fabric, "
            "cream cotton trousers and wraps, worn amber leather belts/boots/gloves, brushed metal "
            "shoulder pauldron/bracer, and glossy red goggle lens"
        ),
    ),
    "daxter": CharacterSpec(
        char_id="daxter",
        display_name="Daxter",
        glb_rel="Characters/sidekick_upgraded_ue.glb",
        eye_tex="02_daxter_eye.png",
        uv_atlas_idx=2,
        expected_joints=49,
        expected_morphs=30,
        expected_mats=20,
        category="hero",
        ue_dest="/Game/Characters/Daxter",
        tex_stem="T_Daxter_Hybrid",
        skip_shell_prefix="daxter_furshell__",
        reuse_swatches={
            "bam-leather-belt": "TextureUpgradePack/Jak1/Jak1_Outfit_Tool/05_Nano_Pipeline/method1_swatches/bam-leather-belt.png",
        },
        pbr_rules={
            "sk-solidorangefur": (2.2, 0.84, 0.0),
            "sk-orange2yellowfur": (2.2, 0.84, 0.0),
            "sk-yellowfurnew": (2.2, 0.84, 0.0),
            "sk-ear": (2.0, 0.82, 0.0),
            "sk-bodyfur": (2.2, 0.84, 0.0),
            "sk-armfur": (2.2, 0.84, 0.0),
            "bam-leather-belt": (2.6, 0.48, 0.0),
            "sk-shinywhite-envmap": (1.6, 0.25, 0.65),
            "sk-shinywhite": (0.8, 0.32, 0.0),
            "e-white-alpha-envmap": (1.2, 0.34, 0.0),
            "e-white-alpha": (1.2, 0.34, 0.0),
            "sk-finger": (1.5, 0.58, 0.0),
            "e-white": (0.8, 0.40, 0.0),
        },
        prompt_materials_desc=(
            "lush painterly fiery orange-to-golden-yellow ottsel fur strands across head, back, arms, "
            "ears, and long tail; alternating golden-yellow and fiery-orange stripes along both arms; "
            "soft cream belly fur; a glossy dark-brown nose on the tip of his snout; crisp brushed "
            "metal and glossy blue/white aviator goggles; stitched worn brown leather belt and "
            "fingerless leather gloves; and expressive stylized face and paw pads"
        ),
        closeup_z_frac=0.22,
        front_cam_dist=2.45,
    ),
    "sidekick-human": CharacterSpec(
        char_id="sidekick-human",
        display_name="Human Daxter",
        glb_rel="MercActors/sidekick-human.glb",
        eye_tex="02_daxter_eye.png",
        uv_atlas_idx=1,
        expected_joints=75,
        expected_morphs=26,
        expected_mats=16,
        category="hero",
        ue_dest="/Game/MercActors/sidekick-human",
        tex_stem="T_SidekickHuman_Hybrid",
        prompt_materials_desc=(
            "stylized skin shading with expressive freckled face and nose, spiky fiery orange hair, "
            "leather aviator cap and brass goggles with tinted lenses, fingerless brown leather gloves "
            "and wrist bracers, patched orange/olive villager tunic, dark leather belt, worn trousers, "
            "and stitched leather boots"
        ),
    ),

    # ---------------- Village 1 / Sandover NPCs ----------------
    "keira": CharacterSpec(
        char_id="keira",
        display_name="Keira",
        glb_rel="NPCs/assistant_morphs_ue.glb",
        eye_tex="04_keira_eye.png",
        uv_atlas_idx=1,
        expected_joints=96,
        expected_morphs=29,
        expected_mats=21,
        category="npc",
        ue_dest="/Game/NPCs/assistant",
        tex_stem="T_Keira_Hybrid",
        pbr_rules={
            "assis-flesh4x4": (1.2, 0.60, 0.0),
            "assis-belly": (1.2, 0.60, 0.0),
            "farmer-teeth": (0.8, 0.40, 0.0),
            "assis-hair": (2.0, 0.52, 0.0),
            "assis-torch-guard-01": (2.2, 0.30, 0.80),
            "assis-torch-nozzle-01": (2.2, 0.30, 0.80),
            "assis-belttabs": (2.2, 0.30, 0.80),
            "assis-glasses": (2.0, 0.28, 0.75),
            "assis-lens": (1.2, 0.14, 0.15),
            "assis-beltandstraps": (2.5, 0.48, 0.0),
            "assis-brownstrapas": (2.5, 0.48, 0.0),
            "assis-glove": (2.4, 0.50, 0.0),
            "assis-choker": (2.2, 0.48, 0.0),
            "assis-shirttrim4x4": (2.4, 0.80, 0.0),
            "assis-shirt4x4": (2.4, 0.80, 0.0),
            "assis-shirtwrinkle": (2.4, 0.80, 0.0),
            "assis-pants": (2.4, 0.80, 0.0),
            "assis-wraps": (2.4, 0.80, 0.0),
            "assis-whitecloth4x4": (2.2, 0.80, 0.0),
        },
        prompt_materials_desc=(
            "expressive stylized skin shading, glossy sculpted teal-green hair with long dark "
            "hanging leather/cloth headband straps down the front, crisp white cropped mechanic "
            "top with subtle cloth folds, rich magenta-purple trousers with fabric seams, dark belt "
            "with brushed metal tabs, reddish-brown leather arm cuffs and sandals, cream woven "
            "wrist/ankle wraps, and brass-and-teal neck goggles with translucent glass lenses"
        ),
        closeup_z_frac=0.25,
        front_cam_dist=3.8,
    ),
    "samos": CharacterSpec(
        char_id="samos",
        display_name="Samos the Sage",
        glb_rel="NPCs/sage_morphs_ue.glb",
        eye_tex="03_samos_eye.png",
        uv_atlas_idx=1,
        expected_joints=74,
        expected_morphs=30,
        expected_mats=27,
        category="npc",
        ue_dest="/Game/NPCs/sage",
        tex_stem="T_Samos_Hybrid",
        prompt_materials_desc=(
            "weathered sage green robes with stitched cloth trim, ornate bark-like shoulder and sash "
            "accents, gnarled carved wood staff, bush-like mossy hair/beard, and stylized weathered skin"
        ),
        capture_pose={
            "belly": {"loc": (0.0, 0.06, -0.615)},
            "beard_lip": {"loc": (0.0, 0.112, -0.741)},
            "beard": {"loc": (0.0, -0.133, 0.359)},
            "staffMAIN": {"loc": (0.55, -1.10, 0.0)},
        },
    ),
    "mayor": CharacterSpec(
        char_id="mayor",
        display_name="Mayor",
        glb_rel="NPCs/mayor_morphs_ue.glb",
        eye_tex="mayor_eye.png",
        uv_atlas_idx=1,
        expected_joints=73,
        expected_morphs=21,
        expected_mats=16,
        category="npc",
        ue_dest="/Game/NPCs/mayor",
        tex_stem="T_Mayor_Hybrid",
        prompt_materials_desc=(
            "ornate mayor sash and metallic vest buttons, woven embroidered vest, tailored sleeves, "
            "leather boots, bushy mustache, and expressive stylized skin"
        ),
    ),
    "sculptor": CharacterSpec(
        char_id="sculptor",
        display_name="Sculptor",
        glb_rel="NPCs/sculptor_morphs_ue.glb",
        eye_tex="sculptor_eye.png",
        uv_atlas_idx=1,
        expected_joints=65,
        expected_morphs=25,
        expected_mats=20,
        category="npc",
        ue_dest="/Game/NPCs/sculptor",
        tex_stem="T_Sculptor_Hybrid",
        prompt_materials_desc=(
            "stone-dusted heavy canvas apron with chiseling tools, worn leather straps and buckles, "
            "dark flat welding visor/shield projecting from his green headband (MUST KEEP intact), "
            "sculpted purple hair, and stylized weathered skin"
        ),
    ),
    "sculptor-muse": CharacterSpec(
        char_id="sculptor-muse",
        display_name="Sculptor's Muse",
        glb_rel="NPCs/sculptor-muse.glb",
        eye_tex="",
        uv_atlas_idx=1,
        category="npc",
        ue_dest="/Game/NPCs/sculptor-muse",
        tex_stem="T_SculptorMuse_Hybrid",
        prompt_materials_desc=(
            "iridescent golden-amber and emerald furry squirrel-like muse coat, feathery tufted tail, "
            "expressive snout and nose, and sparkling stylized eyes"
        ),
    ),
    "explorer": CharacterSpec(
        char_id="explorer",
        display_name="Explorer (Uncle)",
        glb_rel="NPCs/explorer_morphs_ue.glb",
        eye_tex="farmer_eye.png",
        uv_atlas_idx=1,
        expected_joints=58,
        expected_morphs=20,
        expected_mats=17,
        category="npc",
        ue_dest="/Game/NPCs/explorer",
        tex_stem="T_Explorer_Hybrid",
        prompt_materials_desc=(
            "rugged expedition vest, brass-rimmed spectacles, weathered explorer hat, leather pouches "
            "and straps, boots, and stylized weathered skin"
        ),
    ),
    "farmer": CharacterSpec(
        char_id="farmer",
        display_name="Farmer",
        glb_rel="NPCs/farmer_morphs_ue.glb",
        eye_tex="farmer_eye.png",
        uv_atlas_idx=1,
        expected_joints=63,
        expected_morphs=22,
        expected_mats=19,
        category="npc",
        ue_dest="/Game/NPCs/farmer",
        tex_stem="T_Farmer_Hybrid",
        prompt_materials_desc=(
            "woven straw hat, patched rustic work overalls, worn tunic, mud-dusted leather boots, "
            "and stylized skin"
        ),
    ),
    "fisher": CharacterSpec(
        char_id="fisher",
        display_name="Fisherman",
        glb_rel="NPCs/fisher_morphs_ue.glb",
        eye_tex="fisherman_eye.png",
        uv_atlas_idx=1,
        expected_joints=88,
        expected_morphs=19,
        expected_mats=37,
        category="npc",
        ue_dest="/Game/NPCs/fisher",
        tex_stem="T_Fisher_Hybrid",
        prompt_materials_desc=(
            "weathered coastal fisherman tunic, red headband, blue beard, woven fish basket with "
            "colorful catch, rope belt, leather sandals, and expressive weathered skin"
        ),
        capture_pose={
            "fishbasket": {"loc": (1.30, -0.35, 0.0)},
            "hold": {"loc": (3.55, -2.40, 0.0)},
            "mainA": {"loc": (-2.45, 2.95, -0.45)},
            "mainB": {"loc": (-2.45, 2.95, -0.45)},
            "top": {"loc": (5.30, -2.50, 2.00)},
        },
    ),
    **_npc_merc(
        "bird-lady",
        "Birdwatcher",
        "colorful layered shawl and woven village dress, feathered hat, leather sandals, spectacles, and stylized skin",
        eye_tex="bird-lady_eye.png",
        expected_morphs=18,
    ),
    "yakow": CharacterSpec(
        char_id="yakow",
        display_name="Yakow",
        glb_rel="NPCs/yakow.glb",
        eye_tex="",
        uv_atlas_idx=1,
        category="npc",
        ue_dest="/Game/NPCs/yakow",
        tex_stem="T_Yakow_Hybrid",
        prompt_materials_desc=(
            "thick shaggy brown-and-cream coat fur, curved ivory horns, sturdy hooves, soft muzzle and "
            "nose, and expressive stylized eyes"
        ),
    ),
    "sharkey": CharacterSpec(
        char_id="sharkey",
        display_name="Lurker Shark",
        glb_rel="NPCs/sharkey.glb",
        eye_tex="",
        uv_atlas_idx=1,
        category="npc",
        ue_dest="/Game/NPCs/sharkey",
        tex_stem="T_Sharkey_Hybrid",
        prompt_materials_desc=(
            "sleek deep-blue and pale-belly stylized cartoon fish silhouette with dorsal fin ridges, "
            "clean white mouth details, and bright stylized eyes"
        ),
    ),

    # ---------------- Village 2 / Village 3 / Citadel NPCs, Sages & Villains ----------------
    **_npc_merc("warrior", "Warrior", "heavy bronze-and-iron chestplate armor, horned helmet, rugged cape, leather gauntlets, and weathered stylized skin", eye_tex="warrior_eye.png", expected_morphs=24),
    **_npc_merc("geologist", "Geologist", "tan field vest with pockets, magnifying spectacles, leather satchel and straps, boots, and stylized skin", eye_tex="geologist_eye.png", expected_morphs=18),
    **_npc_merc("gambler", "Gambler", "dapper striped waistcoat, brass buttons and pocket watch chain, rolled sleeves, boots, and slick stylized skin/hair", eye_tex="gambler_eye.png", expected_morphs=26),
    **_npc_merc("billy", "Boggy Billy", "tattered swamp overalls, wide-brimmed hillbilly hat, rope belt, blue ceramic jug, boots, and quirky stylized skin", eye_tex="billy_eye.png", expected_morphs=18, capture_pose={"jug": {"loc": (0.45, -1.25, 0.0)}}),
    **_npc_merc("billy-sidekick", "Farthy (Billy's Hippo-Pig)", "leathery mottled swamp-hippo hide, floppy ears, snout, worn harness, and expressive eyes"),
    **_npc_merc("minershort", "Short Miner", "miner helmet with brass headlamp, dusty canvas vest, heavy work gloves and boots, and soot-smudged skin/beard", eye_tex="minershort_eye.png", expected_morphs=23),
    **_npc_merc("minertall", "Tall Miner", "miner helmet with birdcage headlamp, dusty work overalls, leather tool belt, metal shovel, boots, and stylized skin", eye_tex="minertall_eye.png", expected_morphs=25, capture_pose={"shovel1": {"loc": (0.45, -1.20, 0.0)}}),
    **_npc_merc("bluesage", "Blue Sage", "cobalt-blue ornate sage robes with glowing blue luminous trim, wooden staff with glowing crystal, sculpted beard/hair, and stylized skin", eye_tex="bluesage_eye.png", expected_morphs=23, capture_pose={"staff1": {"loc": (-0.45, -1.55, 0.0)}}),
    **_npc_merc("redsage", "Red Sage", "crimson-red ornate sage robes with brass and luminous trim, sculpted hair/beard, and stylized skin", eye_tex="redsage_eye.png", expected_morphs=22),
    **_npc_merc("yellowsage", "Yellow Sage", "ochre-yellow ornate sage robes with woven trim, brass vacuum-cane and canister tank, sculpted beard/hair, and stylized weathered skin", eye_tex="yelsage_eye.png", expected_morphs=25, capture_pose={"cane": {"loc": (-0.25, -0.95, 0.0)}}),
    **_npc_merc("evilbro", "Gol Acheron", "pale fantasy skin shading, flowing blonde/silver hair, ornate dark purple-and-gold sorcerer robes, and metallic clasps", eye_tex="evilbro_eye.png", expected_morphs=25),
    **_npc_merc("evilsis", "Maia Acheron", "pale fantasy skin shading, sleek dark hair, ornate emerald-and-obsidian fantasy armor robes with metallic trim", eye_tex="04_keira_eye.png", expected_morphs=26),
    **_npc_merc("flutflut", "Flut Flut", "soft feathered teal-and-cream ostrich-like bird plumage, saddle harness, expressive beak, and bright stylized eyes", eye_tex="flut_eye.png"),

    # ---------------- Jak 1 Bosses ----------------
    **_mob("plant-boss-main", "Dark Eco Plant Boss", "bioluminescent pale cream-and-olive striped tropical vine stalk, glowing icy-mint/cyan leaf collar, pale lilac-pink outer petals, deep violet spotted inner blossom, and bright yellow stalk accents", category="boss"),
    **_mob("ogreboss", "Klaww", "massive rocky volcanic stone skin with glowing warm magma cracks, carved ivory and weathered bronze shoulder armor, tattered woven cloth, and expressive brow", category="boss", capture_pose={"Lshoulder": {"rot_deg": (0.0, -82.0, 0.0)}, "Rshoulder": {"rot_deg": (0.0, 82.0, 0.0)}}),
    **_mob("robotboss-basic", "Precursor Robot Boss", "ancient weathered bronze and dark-steel plating with glowing cyan, yellow, and ruby conduit tubes, rivets, and metallic panel seams", category="boss", capture_pose={"Lshoulder": {"rot_deg": (0.0, -82.0, 0.0)}, "Rshoulder": {"rot_deg": (0.0, 82.0, 0.0)}}),

    # ---------------- Jak 1 Mobs / Lurkers / Wildlife ----------------
    **_mob("babak", "Babak Lurker", "coarse charcoal-and-slate stylized creature fur, pale underbelly, braided leather shoulder strap and carved ivory charm, expressive snout, and glowing eyes"),
    **_mob("bonelurker", "Bone Lurker", "armored ivory-and-slate plates, dark stylized creature hide, carved mask details, leather straps, and rugged gauntlets"),
    **_mob("aphid-lurker", "Aphid Lurker", "segmented chitinous beetle carapace, dark stylized hide, ornamental collar charm, and stylized antennae"),
    **_mob("balloonlurker", "Balloon Lurker", "stitched patched hot-air balloon canopy, wooden gondola ropes, brass burners, and stylized hull trim"),
    **_mob("balloonlurker-pilot", "Balloon Lurker Pilot", "aviator goggles and cap, dark stylized fur, leather harness, and carved ivory charm"),
    **_mob("bully", "Bully Lurker", "weathered bronze-and-iron ring frame with rivets, rough purple-brown creature hide, leather trim, and expressive brow", capture_pose={"cage": {"loc": (5.05, -3.25, 0.0)}}),
    **_mob("double-lurker", "Double Lurker (Base)", "heavy-set stylized fur and armored hide, leather straps, and carved ivory charm"),
    **_mob("double-lurker-top", "Double Lurker (Rider)", "agile upper stylized fur, carved ivory charm, expressive brow, and bright eyes"),
    **_mob("driller-lurker", "Driller Lurker", "heavy steel mining auger head, riveted mechanical chassis, glowing visor lens, and stylized dark arms"),
    **_mob("flying-lurker", "Flying Lurker", "leathery bat-like wing membranes, purple stylized fur, wooden rotor propeller and pedal frame, glowing flight goggles/lenses, and carved ivory charm", capture_pose={"bodprop": {"loc": (8.40, 1.00, 0.0)}, "pedalarm": {"loc": (-6.00, -1.10, 0.0)}}),
    **_mob("green-eco-lurker", "Green Eco Lurker", "vibrant emerald-green and dark-teal glossy slime hide with sculpted organic muscle shading, ivory horn ridges, and bright stylized eyes"),
    **_mob("lurkercrab", "Lurker Crab", "hardened mottled crustacean shell, articulated crab pincers, leather belt, and bright stylized eyes"),
    **_mob("lurkerpuppy", "Lurker Puppy", "shaggy mottled fantasy fur, playful snout, spotted hide, white mouth details, and bright eyes"),
    **_mob("lurkerworm", "Lurker Worm", "segmented ringed worm scales, armored head crest, white mouth details, and glowing eyes"),
    **_mob("plunger-lurker", "Plunger Lurker", "wooden barrel body with iron hoops, dark stylized fur arms/head, and expressive eyes"),
    **_mob("quicksandlurker", "Quicksand Lurker", "sandy-ochre armored carapace, rocky shell ridges, rugged gauntlets, and glowing eyes"),
    **_mob("baby-spider", "Baby Cave Spider", "fuzzy dark stylized beetle thorax and legs, glowing violet shell markings, and bright cluster eyes"),
    **_mob("mother-spider", "Mother Cave Spider", "chitinous dark-purple fantasy beetle carapace, bristled legs, glowing violet shell markings, and bright cluster eyes"),
    **_mob("gnawer", "Gnawer Centipede", "segmented armored centipede plates, curved feelers, carved charm collar, and glowing eyes"),
    **_mob("hopper", "Hopper Frog Lurker", "spotted amphibious frog hide, muscular hind legs, leather harness charm, and wide smiling mouth"),
    **_mob("ice-cube", "Ice Cube Lurker", "crystalline frosted-ice body with facets, carved ivory charm, and glowing icy eyes"),
    **_mob("jaws", "Lurker Shark (Jaws)", "dark metallic-blue stylized cartoon shark hide, white mouth details, and dorsal fin"),
    **_mob("junglesnake", "Jungle Snake Lurker", "patterned emerald-and-gold scaly serpent hide, hood markings, charm collar, and bright eyes"),
    **_mob("kermit", "Swamp Frog Lurker", "slick mottled swamp-green amphibian hide, bulging eyes, and webbed toes"),
    **_mob("lightning-mole", "Lightning Mole", "glossy dark-furred mole coat, oversized digging paws, twitchy snout/nose, and pale belly"),
    **_mob("pelican", "Pelican", "crisp white-and-slate coastal bird feathers, oversized golden-orange pouch beak, webbed feet, and eyes"),
    **_mob("puffer-main", "Spiky Puffer Lurker", "textured pufferfish hide with radial fins, inflated belly scales, and bright eyes"),
    **_mob("ram", "Mountain Ram", "thick woolly mountain fleece, curled ridged horns, hooves, and expressive snout"),
    **_mob("ram-boss", "Armored Ram Lurker", "heavy iron-banded fantasy armor, curled horns, dark stylized hide, and carved ivory charm"),
    **_mob("robber", "Flying Egg Thief", "tattered stealth cloak, aviator mask/goggles, stylized fur, and leather pouches"),
    **_mob("seagull", "Seagull", "clean white-and-grey seabird plumage, yellow beak, and webbed feet"),
    **_mob("snow-bunny", "Snow Bunny", "fluffy snow-white arctic rabbit fur, rosy inner ears, soft nose, and dark eyes"),
    **_mob("citb-bunny", "Citadel Bunny", "fluffy fur coat, rosy inner ears, soft nose, and dark eyes"),
    **_mob("swamp-bat", "Swamp Bat", "velvety dark bat fur, veined leathery wings, pointed ears, and glowing eyes"),
    **_mob("swamp-rat", "Swamp Rat", "scruffy dark-brown rodent fur, pinkish tail/ears, button nose, and bright eyes"),
    **_mob("yeti", "Snow Yeti Lurker", "thick shaggy snow-white and slate yeti fur, rugged leather straps, carved ivory charm, and expressive brow"),
    **_mob("evilplant", "Evil Dark-Eco Plant", "stylized purple-and-charcoal jungle flower stalks, white petal trim, and glowing foliage leaves"),
    **_mob("happy-plant", "Happy Eco Plant", "vibrant emerald-green leafy petals, sunny golden stamen, and lush organic stems"),
    **_mob("junglefish", "Jungle River Fish", "iridescent scaly river-fish body, translucent-look fins, and bright eyes"),
    **_mob("sunkenfisha-red-yellow", "Sunken City Fish", "vibrant red-and-yellow reef fish scales and delicate fins"),
    **_mob("catch-fisha", "River Catch Fish", "shiny silver-blue scaly river fish with bright belly and fins"),
}


def _char_dirs(spec: CharacterSpec) -> dict[str, Path]:
    base = OUT_ROOT / spec.char_id
    return {
        "base": base,
        "ortho": base / "ortho_views",
        "hybrid": base / "hybrid",
        "input_sheet": base / "02_ortho_turnaround_input.png",
        "nano_sheet": base / "02_ortho_turnaround_nano.png",
        "preview_glb": base / f"{spec.char_id}_hybrid_preview.glb",
        "compare_png": base / f"{spec.char_id}_comparison.png",
    }


def _resolve_nano_in_dir(folder: Path) -> Path | None:
    """Auto-discover the newest upgraded turnaround image in `folder` (no hardcoded filenames).

    Prefers explicit `unlit` files over lit ones, then newest modification timestamp so newly
    dropped UUID / `Generated Image` files always supersede stale older `output.png` files.
    """
    cands: list[Path] = []
    if folder.is_dir():
        for f in folder.iterdir():
            if not f.is_file() or f.suffix.lower() not in (".png", ".jpg", ".jpeg", ".webp"):
                continue
            low = f.name.lower()
            if (
                low.startswith("02_ortho_turnaround_input")
                or low.startswith("03_ortho_idle_stance_input")
                or low.startswith("_cmp_")
                or low.startswith("_")
                or "_comparison" in low
                or "_bad" in low
                or "_prev" in low
                or "reference" in low
            ):
                continue
            cands.append(f)
    if not cands:
        return None
    cands.sort(
        key=lambda p: (
            1 if "unlit" in p.name.lower() else 0,
            p.stat().st_mtime,
        ),
        reverse=True,
    )
    return cands[0]


def _resolve_nano_sheet(spec: CharacterSpec, explicit: str | None = None) -> Path:
    dirs = _char_dirs(spec)
    if explicit:
        cand = Path(explicit)
        return cand.resolve() if cand.is_file() else (REPO_ROOT / cand).resolve()
    found = _resolve_nano_in_dir(dirs["base"])
    return found if found is not None else dirs["nano_sheet"]


def build_turnaround_prompt(spec: CharacterSpec) -> str:
    return (
        f"Upgrade the textures and surface detail of this stylized 3D animated character/creature "
        f"in a 2x2 orthographic turnaround sheet in the style of a modern high-budget stylized animated "
        f"3D adventure game at 4K resolution.\n\n"
        f"STRICT ALIGNMENT RULES:\n"
        f"- Keep the EXACT 2x2 grid layout (Top-Left: Front, Top-Right: Back, Bottom-Left: Left profile, "
        f"Bottom-Right: Right profile) and the EXACT pose, proportions, silhouette, expression, and "
        f"camera framing of every view. Do NOT move, crop, zoom, rotate, change pose, or add text/labels.\n"
        f"- Keep the EXACT flat neutral #808080 grey background with ZERO drop shadows or ground shadows.\n"
        f"- Use flat, even, shadowless ambient lighting (albedo/base-color look — do NOT bake directional "
        f"spotlights or strong cast shadows onto the surfaces).\n"
        f"- Keep all eyes, facial shapes, small details, and surface markings faithfully aligned matching "
        f"the reference (do NOT erase small details; separate eye materials are driven in-engine).\n"
        f"- Sharpen and enrich the {spec.prompt_materials_desc} while staying 100% faithful to the exact "
        f"original colors and design."
    )


def _is_eye_mat(mat_name: str) -> bool:
    return jp.EYE_MAT_SUBSTR in mat_name.lower()


def _is_shell_mat(mat_name: str, spec: CharacterSpec) -> bool:
    return bool(spec.skip_shell_prefix and mat_name.lower().startswith(spec.skip_shell_prefix))


def _mat_key(mat_name: str) -> str:
    return mat_name[:-7] if mat_name.endswith("-envmap") else mat_name


def _get_original_tex_from_mat(mat):
    if not mat or not mat.node_tree:
        return None
    imgs = [n.image for n in mat.node_tree.nodes if n.type == "TEX_IMAGE" and n.image is not None]
    for im in imgs:
        nm = im.name.lower()
        if "envmap-strength" not in nm and "pal-environment" not in nm and "eyelight" not in nm and "hairhilite" not in nm:
            return im
    return imgs[0] if imgs else None


def _import_clean_char(glb_path: Path, keep_actions: bool = False):
    """Import GLB, force clean REST pose, keep primary armature + mesh, and zero non-Basis morphs."""
    import bpy

    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.gltf(filepath=str(glb_path))
    arm = next((o for o in bpy.data.objects if o.type == "ARMATURE"), None)
    meshes = [o for o in bpy.data.objects if o.type == "MESH" and len(o.data.vertices) > 0]
    if not meshes:
        raise RuntimeError(f"No mesh objects found in {glb_path}")
    if arm is not None:
        arm_meshes = [o for o in meshes if o.parent == arm]
        if arm_meshes:
            meshes = arm_meshes
    char_obj = max(meshes, key=lambda o: len(o.data.vertices))
    keep = {o for o in (arm, char_obj) if o is not None}
    for o in list(bpy.data.objects):
        if o not in keep:
            bpy.data.objects.remove(o, do_unlink=True)
    if arm is not None:
        arm.animation_data_clear()
        arm.data.pose_position = "REST"
    char_obj.animation_data_clear()
    if not keep_actions:
        for act in list(bpy.data.actions):
            bpy.data.actions.remove(act)
    if char_obj.data.shape_keys is not None:
        for kb in char_obj.data.shape_keys.key_blocks[1:]:
            kb.value = 0.0
    bpy.context.view_layer.update()
    return arm, char_obj


def _apply_idle_action(arm, action_name: str, frame: int | None = None) -> tuple[str, int]:
    """Pose ``arm`` using an embedded glTF action (supports Blender 5.x action slots)."""
    import bpy

    if arm is None:
        raise RuntimeError(f"Cannot apply action '{action_name}': no armature.")
    act = bpy.data.actions.get(action_name)
    if act is None:
        low = action_name.lower()
        act = next((a for a in bpy.data.actions if a.name.lower() == low), None)
    if act is None:
        raise RuntimeError(f"Action '{action_name}' not found among {len(bpy.data.actions)} actions.")
    arm.data.pose_position = "POSE"
    if not arm.animation_data:
        arm.animation_data_create()
    arm.animation_data.use_nla = False
    arm.animation_data.action = act
    if hasattr(act, "slots") and len(act.slots) > 0:
        slot = next((s for s in act.slots if s.target_id_type == "OBJECT"), act.slots[0])
        arm.animation_data.action_slot = slot
    f = int(round(act.frame_range[0])) if frame is None else int(frame)
    bpy.context.scene.frame_set(f)
    bpy.context.view_layer.update()
    return act.name, f


def _apply_capture_pose(arm, spec: CharacterSpec) -> None:
    """Apply non-destructive world-space bone offsets/rotations for clean 4-view turnaround capture."""
    import bpy
    from mathutils import Euler, Matrix, Vector

    if not spec.capture_pose or arm is None:
        return
    arm.data.pose_position = "POSE"
    for pb in arm.pose.bones:
        pb.matrix_basis = Matrix.Identity(4)
    bpy.context.view_layer.update()

    for bname, cfg in spec.capture_pose.items():
        pb = arm.pose.bones.get(bname)
        if pb is None:
            pb = next((x for x in arm.pose.bones if x.name.lower() == bname.lower()), None)
        if pb is None:
            print(f"[{spec.char_id}:capture-pose] WARNING: bone '{bname}' not found.", flush=True)
            continue
        if "rot_deg" in cfg:
            rx, ry, rz = cfg["rot_deg"]
            M_world = arm.matrix_world @ pb.matrix
            pivot = M_world.translation.copy()
            R_world = (
                Matrix.Translation(pivot)
                @ Euler((math.radians(rx), math.radians(ry), math.radians(rz)), "XYZ").to_matrix().to_4x4()
                @ Matrix.Translation(-pivot)
            )
            pb.matrix_basis = pb.matrix_basis @ (M_world.inverted() @ R_world @ M_world)
            bpy.context.view_layer.update()
        if "loc" in cfg:
            dx, dy, dz = cfg["loc"]
            M_world = arm.matrix_world @ pb.matrix
            T_world = Matrix.Translation(Vector((float(dx), float(dy), float(dz))))
            pb.matrix_basis = pb.matrix_basis @ (M_world.inverted() @ T_world @ M_world)
            bpy.context.view_layer.update()


def _detect_char_forward_and_bbox(char_obj):
    """Detect forward axis via programmer_eye, generic eye slot, or OpenGOAL -Y default on evaluated mesh."""
    import bpy
    from mathutils import Vector

    deps = bpy.context.evaluated_depsgraph_get()
    eval_obj = char_obj.evaluated_get(deps)
    eval_mesh = eval_obj.to_mesh()
    try:
        coords = [char_obj.matrix_world @ v.co for v in eval_mesh.vertices]
        bmin = Vector((min(v.x for v in coords), min(v.y for v in coords), min(v.z for v in coords)))
        bmax = Vector((max(v.x for v in coords), max(v.y for v in coords), max(v.z for v in coords)))
        center = (bmin + bmax) * 0.5
        span = bmax - bmin

        prog_eye_pts = []
        generic_eye_pts = []
        for p in eval_mesh.polygons:
            mn = (eval_mesh.materials[p.material_index].name if p.material_index < len(eval_mesh.materials) and eval_mesh.materials[p.material_index] else "").lower()
            if jp.EYE_MAT_SUBSTR in mn:
                prog_eye_pts.append(char_obj.matrix_world @ p.center)
            elif "eye" in mn and not any(x in mn for x in ("eyebrow", "eyelash", "hateye", "eyestem", "eyelid", "catchfish", "fisheye")):
                generic_eye_pts.append(char_obj.matrix_world @ p.center)
    finally:
        eval_obj.to_mesh_clear()

    pts = prog_eye_pts or generic_eye_pts
    if pts:
        eye_center = sum(pts, Vector()) / float(len(pts))
        diff = eye_center - center
        if abs(diff.y) >= abs(diff.x):
            fwd = Vector((0.0, 1.0 if diff.y > 0 else -1.0, 0.0))
        else:
            fwd = Vector((1.0 if diff.x > 0 else -1.0, 0.0, 0.0))
    else:
        fwd = Vector((0.0, -1.0, 0.0))
    return fwd, center, bmin, bmax, span


def _compute_mat_color_stats(mesh) -> tuple[bool, dict[int, float]]:
    """Return (has_color_attr, {mat_idx: mean_rgb_0_to_1})."""
    if not mesh.color_attributes:
        return False, {}
    cattr = mesh.color_attributes.get("Color") or mesh.color_attributes[0]
    n_loops = len(mesh.loops)
    n_polys = len(mesh.polygons)
    if n_loops == 0 or n_polys == 0:
        return False, {}

    if cattr.domain == "CORNER":
        cols = np.empty(n_loops * 4, dtype=np.float32)
        cattr.data.foreach_get("color", cols)
        cols = cols.reshape(n_loops, 4)[:, :3]
        p_mat = np.empty(n_polys, dtype=np.int32)
        p_lstart = np.empty(n_polys, dtype=np.int32)
        p_ltot = np.empty(n_polys, dtype=np.int32)
        mesh.polygons.foreach_get("material_index", p_mat)
        mesh.polygons.foreach_get("loop_start", p_lstart)
        mesh.polygons.foreach_get("loop_total", p_ltot)
        loop_mat = np.repeat(p_mat, p_ltot)
        if len(loop_mat) != n_loops:
            return True, {}
        means = {}
        for mid in np.unique(loop_mat):
            means[int(mid)] = float(cols[loop_mat == mid].mean())
        return True, means

    # POINT domain fallback
    n_verts = len(mesh.vertices)
    cols = np.empty(n_verts * 4, dtype=np.float32)
    cattr.data.foreach_get("color", cols)
    cols = cols.reshape(n_verts, 4)[:, :3]
    means = {}
    by_mat: dict[int, list[int]] = {}
    for p in mesh.polygons:
        by_mat.setdefault(p.material_index, []).extend(p.vertices)
    for mid, vidxs in by_mat.items():
        if vidxs:
            means[mid] = float(cols[np.unique(vidxs)].mean())
    return True, means


def _image_rgb_alpha_stats(img) -> tuple[float, float, float, float]:
    """Return (rgb_mean, rgb_std, alpha_min, alpha_mean) in [0..1]."""
    if img is None:
        return 1.0, 0.0, 1.0, 1.0
    w, h = img.size
    if w <= 0 or h <= 0:
        return 1.0, 0.0, 1.0, 1.0
    px = np.empty(w * h * 4, dtype=np.float32)
    img.pixels.foreach_get(px)
    px = px.reshape(-1, 4)
    rgb = px[:, :3]
    a = px[:, 3]
    return float(rgb.mean()), float(rgb.std()), float(a.min()), float(a.mean())


def _apply_sculpted_tint_shader(
    nt,
    out,
    tint_rgba: tuple[float, float, float, float],
    lo: float = 0.25,
    hi: float = 0.80,
) -> None:
    """Emit front-lit sculpted shading using Geometry->Normal dot product so monochrome slots retain form."""
    geo = nt.nodes.new("ShaderNodeNewGeometry")
    dot = nt.nodes.new("ShaderNodeVectorMath")
    dot.operation = "DOT_PRODUCT"
    dot.inputs[1].default_value = (0.22, -0.82, 0.52)
    nt.links.new(geo.outputs["Normal"], dot.inputs[0])

    mul_n = nt.nodes.new("ShaderNodeMath")
    mul_n.operation = "MULTIPLY"
    mul_n.inputs[1].default_value = 0.24
    nt.links.new(dot.outputs["Value"], mul_n.inputs[0])

    add_n = nt.nodes.new("ShaderNodeMath")
    add_n.operation = "ADD"
    add_n.inputs[1].default_value = 0.50
    nt.links.new(mul_n.outputs["Value"], add_n.inputs[0])

    clmp_n = nt.nodes.new("ShaderNodeClamp")
    clmp_n.inputs["Min"].default_value = lo
    clmp_n.inputs["Max"].default_value = hi
    nt.links.new(add_n.outputs["Value"], clmp_n.inputs["Value"])

    tint = nt.nodes.new("ShaderNodeMix")
    tint.data_type = "RGBA"
    tint.blend_type = "MULTIPLY"
    tint.inputs["Factor"].default_value = 1.0
    tint.inputs[7].default_value = tint_rgba
    comb = nt.nodes.new("ShaderNodeCombineColor")
    for ch in ("Red", "Green", "Blue"):
        nt.links.new(clmp_n.outputs["Result"], comb.inputs[ch])
    nt.links.new(comb.outputs["Color"], tint.inputs[6])

    em = nt.nodes.new("ShaderNodeEmission")
    em.inputs["Strength"].default_value = 1.0
    nt.links.new(tint.outputs[2], em.inputs["Color"])
    nt.links.new(em.outputs["Emission"], out.inputs["Surface"])


def _build_ortho_emission_shader(
    mat,
    tex_img,
    col_mean: float,
    has_col_attr: bool,
    spec: CharacterSpec,
    audit_list: list[dict] | None = None,
    allow_alpha: bool = True,
) -> None:
    """Anti-missing-nose / anti-blown-out-white emission shader for ortho capture and crevice fallback."""
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")

    # Explicit Daxter nose tint (e-white-alpha-envmap has pure white vertex color + 8x8 white tex)
    if spec.char_id == "daxter" and mat.name.lower() == "e-white-alpha-envmap":
        em = nt.nodes.new("ShaderNodeEmission")
        em.inputs["Color"].default_value = (0.26, 0.14, 0.07, 1.0)
        em.inputs["Strength"].default_value = 1.0
        nt.links.new(em.outputs["Emission"], out.inputs["Surface"])
        if audit_list is not None:
            audit_list.append({"material": mat.name, "action": "daxter_brown_nose"})
        return

    tex_mean, tex_std, alpha_min, alpha_mean = _image_rgb_alpha_stats(tex_img)
    is_flat_white = (tex_img is None or (tex_mean > 0.94 and tex_std < 0.04)) and (not has_col_attr or col_mean > 0.85)
    is_bright_envmap = has_col_attr and col_mean > 0.72

    if is_flat_white:
        # Sculpted front-lit neutral shading so flat-white noses, teeth, buttons & straps stay visible!
        _apply_sculpted_tint_shader(nt, out, (0.76, 0.72, 0.68, 1.0), lo=0.25, hi=0.80)
        if audit_list is not None:
            audit_list.append({
                "material": mat.name,
                "action": "rescued_flat_white_sculpted",
                "tex_mean": round(tex_mean, 3),
                "col_mean": round(col_mean, 3),
            })
        return

    if spec.char_id == "green-eco-lurker" and _mat_key(mat.name).lower() == "blob-skin":
        # OpenGOAL blob-skin uses a near-flat grey 16x16 base + dark-eco green envmap in-engine; sculpt emerald-teal form.
        _apply_sculpted_tint_shader(nt, out, (0.26, 0.72, 0.44, 1.0), lo=0.28, hi=0.88)
        if audit_list is not None:
            audit_list.append({"material": mat.name, "action": "rescued_green_eco_slime_sculpted"})
        return

    em = nt.nodes.new("ShaderNodeEmission")
    em.inputs["Strength"].default_value = 1.0

    tex_node = None
    if tex_img is not None:
        tex_node = nt.nodes.new("ShaderNodeTexImage")
        tex_node.image = tex_img
        uv0_n = nt.nodes.new("ShaderNodeUVMap")
        uv0_n.uv_map = "UVMap"
        nt.links.new(uv0_n.outputs["UV"], tex_node.inputs["Vector"])

    if has_col_attr:
        # Prevent 2.2x blow-out on OpenGOAL *-envmap slots whose COLOR_0 sits near 1.0
        mul_factor = 1.0 if is_bright_envmap else 2.2
        max_clamp = 1.0 if is_bright_envmap else 1.55
        if is_bright_envmap and audit_list is not None:
            audit_list.append({
                "material": mat.name,
                "action": "clamped_bright_col_1x",
                "col_mean": round(col_mean, 3),
            })

        attr = nt.nodes.new("ShaderNodeAttribute")
        attr.attribute_name = "Color"
        sep = nt.nodes.new("ShaderNodeSeparateColor")
        nt.links.new(attr.outputs["Color"], sep.inputs["Color"])

        comb = nt.nodes.new("ShaderNodeCombineColor")
        for ch in ("Red", "Green", "Blue"):
            mul = nt.nodes.new("ShaderNodeMath")
            mul.operation = "MULTIPLY"
            mul.inputs[1].default_value = mul_factor
            clmp = nt.nodes.new("ShaderNodeClamp")
            clmp.inputs["Min"].default_value = 0.04
            clmp.inputs["Max"].default_value = max_clamp
            nt.links.new(sep.outputs[ch], mul.inputs[0])
            nt.links.new(mul.outputs["Value"], clmp.inputs["Value"])
            nt.links.new(clmp.outputs["Result"], comb.inputs[ch])

        if tex_node is not None:
            mix = nt.nodes.new("ShaderNodeMix")
            mix.data_type = "RGBA"
            mix.blend_type = "MULTIPLY"
            mix.inputs["Factor"].default_value = 1.0
            nt.links.new(tex_node.outputs["Color"], mix.inputs[6])
            nt.links.new(comb.outputs["Color"], mix.inputs[7])
            nt.links.new(mix.outputs[2], em.inputs["Color"])
        else:
            nt.links.new(comb.outputs["Color"], em.inputs["Color"])
    elif tex_node is not None:
        nt.links.new(tex_node.outputs["Color"], em.inputs["Color"])
    else:
        em.inputs["Color"].default_value = (0.65, 0.65, 0.65, 1.0)

    # Solid opaque emission only: OpenGOAL Merc2 PNG alpha channels store envmap/blend weights, not opacity.
    nt.links.new(em.outputs["Emission"], out.inputs["Surface"])


def _apply_eye_shader(mat, eye_tex_path: Path, as_bsdf: bool = False, fallback_img=None) -> None:
    nt = mat.node_tree
    nt.nodes.clear()
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    if as_bsdf:
        shader = nt.nodes.new("ShaderNodeBsdfPrincipled")
        shader.inputs["Roughness"].default_value = 0.15
        if "Specular IOR Level" in shader.inputs:
            shader.inputs["Specular IOR Level"].default_value = 0.6
        nt.links.new(shader.outputs["BSDF"], out.inputs["Surface"])
        col_in = shader.inputs["Base Color"]
    else:
        shader = nt.nodes.new("ShaderNodeEmission")
        shader.inputs["Strength"].default_value = 1.0
        nt.links.new(shader.outputs["Emission"], out.inputs["Surface"])
        col_in = shader.inputs["Color"]

    if eye_tex_path.name and eye_tex_path.is_file():
        tex = nt.nodes.new("ShaderNodeTexImage")
        tex.image = jp._load_blender_image(eye_tex_path, "sRGB")
        tex.extension = "EXTEND"
        uv0_n = nt.nodes.new("ShaderNodeUVMap")
        uv0_n.uv_map = "UVMap"
        nt.links.new(uv0_n.outputs["UV"], tex.inputs["Vector"])
        nt.links.new(tex.outputs["Color"], col_in)
    elif fallback_img is not None:
        tex = nt.nodes.new("ShaderNodeTexImage")
        tex.image = fallback_img
        uv0_n = nt.nodes.new("ShaderNodeUVMap")
        uv0_n.uv_map = "UVMap"
        nt.links.new(uv0_n.outputs["UV"], tex.inputs["Vector"])
        nt.links.new(tex.outputs["Color"], col_in)
    else:
        col_in.default_value = (0.72, 0.72, 0.72, 1.0)


def _delete_shell_faces_bmesh(obj, spec: CharacterSpec) -> int:
    import bpy
    import bmesh

    if not spec.skip_shell_prefix:
        return 0
    mesh = obj.data
    mat_names = [(m.name if m else "") for m in mesh.materials]
    bpy.context.view_layer.objects.active = obj
    bpy.ops.object.mode_set(mode="EDIT")
    bm = bmesh.from_edit_mesh(mesh)
    bm.faces.ensure_lookup_table()
    to_del = [
        f for f in bm.faces
        if 0 <= f.material_index < len(mat_names) and _is_shell_mat(mat_names[f.material_index], spec)
    ]
    if to_del:
        bmesh.ops.delete(bm, geom=to_del, context="FACES")
    bmesh.update_edit_mesh(mesh)
    bpy.ops.object.mode_set(mode="OBJECT")
    bpy.context.view_layer.update()
    return len(to_del)


def _find_overlapping_uv_polys(
    mesh,
    uv_layer_name: str = "UV_Atlas",
    grid_n: int = 256,
    ignore_poly_indices: set[int] | None = None,
) -> set[int]:
    """Detect polygons with overlapping triangles in `uv_layer_name` using a spatial hash.

    Each UV triangle is shrunk 10% toward its centroid so shared edges and welded corners
    never trigger false positives.
    """
    uv_lay = mesh.uv_layers.get(uv_layer_name)
    if uv_lay is None:
        return set()
    uv_data = uv_lay.data
    ignore = ignore_poly_indices or set()

    tris: list[tuple[int, float, float, float, float, float, float, float, float, float, float, float, float]] = []
    cells: dict[tuple[int, int], list[int]] = {}
    for p in mesh.polygons:
        pidx = p.index
        if pidx in ignore:
            continue
        loops = p.loop_indices
        nl = len(loops)
        if nl < 3:
            continue
        pts = [(uv_data[li].uv.x, uv_data[li].uv.y) for li in loops]
        ax0, ay0 = pts[0]
        for k in range(1, nl - 1):
            bx, by = pts[k]
            cx, cy = pts[k + 1]
            twice_area = abs((bx - ax0) * (cy - ay0) - (cx - ax0) * (by - ay0))
            if twice_area < 2e-12:
                continue
            mx = (ax0 + bx + cx) / 3.0
            my = (ay0 + by + cy) / 3.0
            a2x = mx + 0.90 * (ax0 - mx)
            a2y = my + 0.90 * (ay0 - my)
            b2x = mx + 0.90 * (bx - mx)
            b2y = my + 0.90 * (by - my)
            c2x = mx + 0.90 * (cx - mx)
            c2y = my + 0.90 * (cy - my)
            mnx = min(a2x, b2x, c2x)
            mxx = max(a2x, b2x, c2x)
            mny = min(a2y, b2y, c2y)
            mxy = max(a2y, b2y, c2y)
            ti = len(tris)
            tris.append((pidx, a2x, a2y, b2x, b2y, c2x, c2y, mx, my, mnx, mxx, mny, mxy))
            gx0 = max(0, min(grid_n - 1, int(math.floor(mnx * grid_n))))
            gx1 = max(0, min(grid_n - 1, int(math.floor(mxx * grid_n))))
            gy0 = max(0, min(grid_n - 1, int(math.floor(mny * grid_n))))
            gy1 = max(0, min(grid_n - 1, int(math.floor(mxy * grid_n))))
            for gx in range(gx0, gx1 + 1):
                for gy in range(gy0, gy1 + 1):
                    key = (gx, gy)
                    bucket = cells.get(key)
                    if bucket is None:
                        cells[key] = [ti]
                    else:
                        bucket.append(ti)

    def _pt_in_tri(px: float, py: float, ax: float, ay: float, bx: float, by: float, cx: float, cy: float) -> bool:
        v0x = cx - ax
        v0y = cy - ay
        v1x = bx - ax
        v1y = by - ay
        v2x = px - ax
        v2y = py - ay
        d00 = v0x * v0x + v0y * v0y
        d01 = v0x * v1x + v0y * v1y
        d02 = v0x * v2x + v0y * v2y
        d11 = v1x * v1x + v1y * v1y
        d12 = v1x * v2x + v1y * v2y
        denom = d00 * d11 - d01 * d01
        if abs(denom) < 1e-14:
            return False
        u = (d11 * d02 - d01 * d12) / denom
        v = (d00 * d12 - d01 * d02) / denom
        return (u >= 0.0) and (v >= 0.0) and (u + v <= 1.0)

    overlapped: set[int] = set()
    checked: set[tuple[int, int]] = set()
    for bucket in cells.values():
        nb = len(bucket)
        if nb < 2:
            continue
        for i in range(nb):
            t1 = tris[bucket[i]]
            p1 = t1[0]
            for j in range(i + 1, nb):
                t2 = tris[bucket[j]]
                p2 = t2[0]
                if p1 == p2:
                    continue
                pair = (p1, p2) if p1 < p2 else (p2, p1)
                if pair in checked:
                    continue
                checked.add(pair)
                if t1[10] < t2[9] or t2[10] < t1[9] or t1[12] < t2[11] or t2[12] < t1[11]:
                    continue
                hit = (
                    _pt_in_tri(t1[7], t1[8], t2[1], t2[2], t2[3], t2[4], t2[5], t2[6])
                    or _pt_in_tri(t2[7], t2[8], t1[1], t1[2], t1[3], t1[4], t1[5], t1[6])
                    or _pt_in_tri(t1[1], t1[2], t2[1], t2[2], t2[3], t2[4], t2[5], t2[6])
                    or _pt_in_tri(t1[3], t1[4], t2[1], t2[2], t2[3], t2[4], t2[5], t2[6])
                    or _pt_in_tri(t1[5], t1[6], t2[1], t2[2], t2[3], t2[4], t2[5], t2[6])
                    or _pt_in_tri(t2[1], t2[2], t1[1], t1[2], t1[3], t1[4], t1[5], t1[6])
                    or _pt_in_tri(t2[3], t2[4], t1[1], t1[2], t1[3], t1[4], t1[5], t1[6])
                    or _pt_in_tri(t2[5], t2[6], t1[1], t1[2], t1[3], t1[4], t1[5], t1[6])
                )
                if hit:
                    overlapped.add(p1)
                    overlapped.add(p2)
    return overlapped


def _resolve_zero_downscale_atlas_size(nano_w: int, nano_h: int, requested_atlas_size: int = 0) -> int:
    """Resolve output PBR atlas resolution dynamically across 1K/2K/4K/8K inputs with zero downscaling."""
    dim = max(int(nano_w), int(nano_h))
    if dim <= 1024:
        target_min = 1024
    elif dim <= 2048:
        target_min = 2048
    elif dim <= 4096:
        target_min = 4096
    else:
        target_min = 8192
    tier = f"{target_min // 1024}K"
    req = int(requested_atlas_size)
    resolved = target_min if req <= 0 else req
    if resolved < target_min:
        print(
            f"[zero-downscale] WARNING: requested atlas_size={resolved} downscales {nano_w}x{nano_h} "
            f"({tier}) input (recommended >= {target_min})",
            flush=True,
        )
    print(f"[res-detect] Input={nano_w}x{nano_h} ({tier}) -> atlas={resolved}x{resolved}", flush=True)
    return resolved


def _build_uv_atlas_and_transfer_shells(
    obj,
    spec: CharacterSpec,
    cached_solid_uvs: list[list[tuple[float, float]]] | None = None,
) -> list[list[tuple[float, float]]]:
    """Create UV_Atlas on solid non-eye polygons via a welded proxy unwrap + tight CONCAVE pack_islands
    (or reuse cached_solid_uvs directly for 2x speedup & exact parity), and copy nearest solid UV_Atlas
    onto any fur-shell loops without altering obj topology/morphs."""
    import bpy
    import bmesh
    from mathutils.bvhtree import BVHTree

    mesh = obj.data
    mat_names = [(m.name if m else "") for m in mesh.materials]

    if "UV_Atlas" in mesh.uv_layers:
        mesh.uv_layers.remove(mesh.uv_layers["UV_Atlas"])
    uv_atlas = mesh.uv_layers.new(name="UV_Atlas")
    mesh.uv_layers.active = uv_atlas

    bpy.ops.object.mode_set(mode="OBJECT")
    bm_orig = bmesh.new()
    bm_orig.from_mesh(mesh)
    bm_orig.faces.ensure_lookup_table()
    orig_uv_lay = bm_orig.loops.layers.uv["UV_Atlas"]

    solid_faces = []
    for f in bm_orig.faces:
        mname = mat_names[f.material_index] if 0 <= f.material_index < len(mat_names) else ""
        is_solid = not _is_eye_mat(mname) and not _is_shell_mat(mname, spec)
        if not is_solid:
            for l in f.loops:
                l[orig_uv_lay].uv = (0.002, 0.002)
            continue
        solid_faces.append(f)

    if cached_solid_uvs is not None and len(cached_solid_uvs) == len(solid_faces):
        for f, loop_uvs in zip(solid_faces, cached_solid_uvs):
            for l, uvt in zip(f.loops, loop_uvs):
                l[orig_uv_lay].uv = uvt
        solid_uv_out = cached_solid_uvs
        print(f"[uv-atlas] Reused cached solid UV_Atlas ({len(solid_faces)} faces)", flush=True)
    else:
        # Build a temporary welded proxy mesh containing only solid non-eye, non-shell faces
        bm_proxy = bmesh.new()
        fidx_lay = bm_proxy.faces.layers.int.new("orig_fidx")
        for f in solid_faces:
            p_verts = [bm_proxy.verts.new(v.co.copy()) for v in f.verts]
            try:
                pf = bm_proxy.faces.new(p_verts)
                pf[fidx_lay] = f.index
            except ValueError:
                pass

        pre_weld_verts = len(bm_proxy.verts)
        if pre_weld_verts > 0:
            bmesh.ops.remove_doubles(bm_proxy, verts=list(bm_proxy.verts), dist=1e-5)
        bm_proxy.verts.ensure_lookup_table()
        bm_proxy.faces.ensure_lookup_table()
        post_weld_verts = len(bm_proxy.verts)

        proxy_mesh = bpy.data.meshes.new("_UVProxyMesh")
        bm_proxy.to_mesh(proxy_mesh)
        bm_proxy.free()

        proxy_obj = bpy.data.objects.new("_UVProxyObj", proxy_mesh)
        bpy.context.collection.objects.link(proxy_obj)
        p_uv_layer = proxy_mesh.uv_layers.new(name="UV_Atlas")
        proxy_mesh.uv_layers.active = p_uv_layer

        prev_active = bpy.context.view_layer.objects.active
        prev_selected = [o for o in bpy.context.view_layer.objects if o.select_get()]
        prev_uv_sync = bpy.context.scene.tool_settings.use_uv_select_sync
        try:
            bpy.ops.object.select_all(action="DESELECT")
            proxy_obj.select_set(True)
            bpy.context.view_layer.objects.active = proxy_obj
            bpy.ops.object.mode_set(mode="EDIT")
            bpy.ops.mesh.select_all(action="SELECT")
            bpy.context.scene.tool_settings.use_uv_select_sync = True
            bpy.ops.uv.smart_project(
                angle_limit=math.radians(66.0),
                island_margin=0.004,
                area_weight=0.0,
                correct_aspect=True,
                scale_to_bounds=False,
            )
            bpy.ops.object.mode_set(mode="OBJECT")

            ov_before = _find_overlapping_uv_polys(proxy_mesh, "UV_Atlas")
            ov = set(ov_before)
            for _repair_it in range(2):
                if not ov:
                    break
                bpy.ops.object.mode_set(mode="EDIT")
                bpy.ops.mesh.select_all(action="DESELECT")
                bpy.ops.object.mode_set(mode="OBJECT")
                for pi in ov:
                    if 0 <= pi < len(proxy_mesh.polygons):
                        proxy_mesh.polygons[pi].select = True
                bpy.ops.object.mode_set(mode="EDIT")
                bpy.context.scene.tool_settings.use_uv_select_sync = True
                bpy.ops.uv.lightmap_pack(
                    PREF_CONTEXT="SEL_FACES",
                    PREF_PACK_IN_ONE=True,
                    PREF_NEW_UVLAYER=False,
                    PREF_BOX_DIV=48,
                    PREF_MARGIN_DIV=0.15,
                )
                bpy.ops.mesh.select_all(action="SELECT")
                bpy.ops.uv.average_islands_scale()
                bpy.ops.uv.pack_islands(
                    udim_source="CLOSEST_UDIM",
                    rotate=True,
                    rotate_method="ANY",
                    scale=True,
                    merge_overlap=False,
                    margin_method="FRACTION",
                    margin=0.002,
                    pin=False,
                    shape_method="CONCAVE",
                )
                bpy.ops.object.mode_set(mode="OBJECT")
                ov = _find_overlapping_uv_polys(proxy_mesh, "UV_Atlas")

            if not ov_before:
                bpy.ops.object.mode_set(mode="EDIT")
                bpy.context.scene.tool_settings.use_uv_select_sync = True
                bpy.ops.mesh.select_all(action="SELECT")
                bpy.ops.uv.average_islands_scale()
                bpy.ops.uv.pack_islands(
                    udim_source="CLOSEST_UDIM",
                    rotate=True,
                    rotate_method="ANY",
                    scale=True,
                    merge_overlap=False,
                    margin_method="FRACTION",
                    margin=0.002,
                    pin=False,
                    shape_method="CONCAVE",
                )
                bpy.ops.object.mode_set(mode="OBJECT")

            ov_after = _find_overlapping_uv_polys(proxy_mesh, "UV_Atlas")
            print(
                f"[uv-atlas] Overlap check: before={len(ov_before)} -> after={len(ov_after)} "
                f"(solid_faces={len(solid_faces)})",
                flush=True,
            )
            if ov_after:
                raise RuntimeError(
                    f"[uv-atlas] {len(ov_after)} overlapping UV_Atlas polygons remain after overlap repair!"
                )

            bm_p = bmesh.new()
            bm_p.from_mesh(proxy_mesh)
            bm_p.faces.ensure_lookup_table()
            p_uv_lay = bm_p.loops.layers.uv["UV_Atlas"]
            p_fidx_lay = bm_p.faces.layers.int["orig_fidx"]
            proxy_uv_by_fidx: dict[int, list[tuple[object, tuple[float, float]]]] = {}
            for pf in bm_p.faces:
                fi = pf[p_fidx_lay]
                proxy_uv_by_fidx[fi] = [
                    (l.vert.co.copy(), (float(l[p_uv_lay].uv.x), float(l[p_uv_lay].uv.y)))
                    for l in pf.loops
                ]
            bm_p.free()
        finally:
            bpy.context.scene.tool_settings.use_uv_select_sync = prev_uv_sync
            if bpy.context.object and bpy.context.object.mode != "OBJECT":
                bpy.ops.object.mode_set(mode="OBJECT")
            bpy.data.objects.remove(proxy_obj, do_unlink=True)
            bpy.data.meshes.remove(proxy_mesh, do_unlink=True)
            bpy.ops.object.select_all(action="DESELECT")
            for o in prev_selected:
                if o.name in bpy.data.objects:
                    o.select_set(True)
            if prev_active and prev_active.name in bpy.data.objects:
                bpy.context.view_layer.objects.active = prev_active
            else:
                bpy.context.view_layer.objects.active = obj

        uv_area = 0.0
        solid_uv_out = []
        for f in solid_faces:
            pts = proxy_uv_by_fidx.get(f.index)
            if not pts:
                for l in f.loops:
                    l[orig_uv_lay].uv = (0.002, 0.002)
                solid_uv_out.append([(0.002, 0.002) for _ in f.loops])
                continue
            f_uvs = []
            for l in f.loops:
                lco = l.vert.co
                best_uv = pts[0][1]
                best_d2 = (lco - pts[0][0]).length_squared
                for pco, puv in pts[1:]:
                    d2 = (lco - pco).length_squared
                    if d2 < best_d2:
                        best_d2 = d2
                        best_uv = puv
                l[orig_uv_lay].uv = best_uv
                f_uvs.append(best_uv)
            solid_uv_out.append(f_uvs)
            ls = list(f.loops)
            u0, v0 = ls[0][orig_uv_lay].uv.x, ls[0][orig_uv_lay].uv.y
            for k in range(1, len(ls) - 1):
                u1, v1 = ls[k][orig_uv_lay].uv.x, ls[k][orig_uv_lay].uv.y
                u2, v2 = ls[k + 1][orig_uv_lay].uv.x, ls[k + 1][orig_uv_lay].uv.y
                uv_area += 0.5 * abs((u1 - u0) * (v2 - v0) - (u2 - u0) * (v1 - v0))

        print(
            f"[uv-atlas] welded verts {pre_weld_verts}->{post_weld_verts}, solid_faces={len(solid_faces)}, uv_area={uv_area*100:.1f}%",
            flush=True,
        )

    bm_orig.to_mesh(mesh)
    bm_orig.free()
    mesh.update()

    if spec.skip_shell_prefix:
        bpy.context.view_layer.objects.active = obj
        bpy.ops.object.mode_set(mode="EDIT")
        bm = bmesh.from_edit_mesh(mesh)
        bm.verts.ensure_lookup_table()
        bm.faces.ensure_lookup_table()
        uv_lay = bm.loops.layers.uv["UV_Atlas"]

        verts_co = [v.co.copy() for v in bm.verts]
        all_tri_indices: list[tuple[int, int, int]] = []
        all_tri_uvs: list[tuple[tuple[float, float], tuple[float, float], tuple[float, float]]] = []
        by_mat_tris: dict[str, list[tuple[int, int, int]]] = {}
        by_mat_uvs: dict[str, list[tuple[tuple[float, float], tuple[float, float], tuple[float, float]]]] = {}
        for f in bm.faces:
            mname = mat_names[f.material_index] if 0 <= f.material_index < len(mat_names) else ""
            if _is_eye_mat(mname) or _is_shell_mat(mname, spec):
                continue
            mkey = mname.lower()
            ls = list(f.loops)
            for k in range(1, len(ls) - 1):
                l0, l1, l2 = ls[0], ls[k], ls[k + 1]
                tri = (l0.vert.index, l1.vert.index, l2.vert.index)
                uvt = (
                    (float(l0[uv_lay].uv.x), float(l0[uv_lay].uv.y)),
                    (float(l1[uv_lay].uv.x), float(l1[uv_lay].uv.y)),
                    (float(l2[uv_lay].uv.x), float(l2[uv_lay].uv.y)),
                )
                all_tri_indices.append(tri)
                all_tri_uvs.append(uvt)
                by_mat_tris.setdefault(mkey, []).append(tri)
                by_mat_uvs.setdefault(mkey, []).append(uvt)

        if all_tri_indices:
            bvh_all = (BVHTree.FromPolygons(verts_co, all_tri_indices, all_triangles=True), all_tri_indices, all_tri_uvs)
            bvh_by_mat = {
                mkey: (BVHTree.FromPolygons(verts_co, t_idx, all_triangles=True), t_idx, by_mat_uvs[mkey])
                for mkey, t_idx in by_mat_tris.items()
                if t_idx
            }
            transferred = 0
            pref_len = len(spec.skip_shell_prefix)
            for f in bm.faces:
                mname = mat_names[f.material_index] if 0 <= f.material_index < len(mat_names) else ""
                if not _is_shell_mat(mname, spec):
                    continue
                base_key = mname.lower()[pref_len:] if mname.lower().startswith(spec.skip_shell_prefix) else mname.lower()
                bvh, tri_indices, tri_uvs = bvh_by_mat.get(base_key, bvh_all)
                # Query ONCE per shell face so all 3 corners stay inside the exact same solid UV island triangle
                _hit_loc, _norm, tri_idx, _dist = bvh.find_nearest(f.calc_center_median())
                if tri_idx is None:
                    continue
                i0, i1, i2 = tri_indices[tri_idx]
                p0, p1, p2 = verts_co[i0], verts_co[i1], verts_co[i2]
                v0 = p1 - p0
                v1 = p2 - p0
                d00 = v0.dot(v0)
                d01 = v0.dot(v1)
                d11 = v1.dot(v1)
                denom = d00 * d11 - d01 * d01
                uv0_t, uv1_t, uv2_t = tri_uvs[tri_idx]
                for l in f.loops:
                    v2 = l.vert.co - p0
                    d20 = v2.dot(v0)
                    d21 = v2.dot(v1)
                    if abs(denom) > 1e-12:
                        vb = (d11 * d20 - d01 * d21) / denom
                        vc = (d00 * d21 - d01 * d20) / denom
                        va = 1.0 - vb - vc
                    else:
                        va, vb, vc = 1.0, 0.0, 0.0
                    va = max(0.0, min(1.0, va))
                    vb = max(0.0, min(1.0, vb))
                    vc = max(0.0, min(1.0, vc))
                    s = va + vb + vc
                    if s > 1e-8:
                        va, vb, vc = va / s, vb / s, vc / s
                    u = va * uv0_t[0] + vb * uv1_t[0] + vc * uv2_t[0]
                    v = va * uv0_t[1] + vb * uv1_t[1] + vc * uv2_t[1]
                    l[uv_lay].uv = (u, v)
                    transferred += 1
            bmesh.update_edit_mesh(mesh)
            print(f"[uv-atlas] Transferred solid UV_Atlas per-face to {transferred} fur-shell loops.", flush=True)

        bpy.ops.object.mode_set(mode="OBJECT")
    if "UVMap" in mesh.uv_layers:
        mesh.uv_layers.active = mesh.uv_layers["UVMap"]
    return solid_uv_out


# ---------------------------------------------------------------------------
# Stage: ortho-input (Blender 5.3)
# ---------------------------------------------------------------------------

def stage_ortho_input(spec: CharacterSpec) -> list[dict]:
    import bpy
    from mathutils import Vector

    dirs = _char_dirs(spec)
    dirs["base"].mkdir(parents=True, exist_ok=True)
    dirs["ortho"].mkdir(parents=True, exist_ok=True)

    src_glb = _source_glb(spec)
    if not src_glb.is_file():
        raise FileNotFoundError(f"Missing GLB: {src_glb}")

    arm, char_obj = _import_clean_char(src_glb)
    # Detect forward axis on the unposed body before capture_pose shifts props/arms
    fwd_unposed, _c0, _bmin0, _bmax0, _span0 = _detect_char_forward_and_bbox(char_obj)
    _apply_capture_pose(arm, spec)
    deleted_shells = _delete_shell_faces_bmesh(char_obj, spec)
    if deleted_shells:
        print(f"[{spec.char_id}:ortho-input] Removed {deleted_shells} temporary fur-shell faces for solid depth/ortho capture.", flush=True)

    _fwd_posed, center, _bmin, _bmax, span = _detect_char_forward_and_bbox(char_obj)
    fwd = Vector((0.0, -1.0, 0.0)) if spec.char_id in ("fisher", "robotboss-basic", "bully") else fwd_unposed
    print(f"[{spec.char_id}:ortho-input] forward={tuple(round(x,3) for x in fwd)}, center={tuple(round(x,4) for x in center)}, span={tuple(round(x,4) for x in span)}", flush=True)

    has_col_attr, col_means = _compute_mat_color_stats(char_obj.data)
    audit_list: list[dict] = []

    eye_tex_path = EYES_DIR / spec.eye_tex if spec.eye_tex else Path("")
    for midx, mat in enumerate(char_obj.data.materials):
        if mat is None:
            continue
        orig_img = _get_original_tex_from_mat(mat)
        if _is_eye_mat(mat.name):
            _apply_eye_shader(mat, eye_tex_path, as_bsdf=False, fallback_img=orig_img)
            continue
        tname = _mat_key(mat.name)
        reuse_rel = spec.reuse_swatches.get(tname)
        if reuse_rel and (REPO_ROOT / reuse_rel).is_file():
            img = jp._load_blender_image(REPO_ROOT / reuse_rel, colorspace="sRGB")
        else:
            img = orig_img
        _build_ortho_emission_shader(
            mat,
            img,
            col_mean=col_means.get(midx, 0.5),
            has_col_attr=has_col_attr,
            spec=spec,
            audit_list=audit_list,
            allow_alpha=True,
        )

    scene = bpy.context.scene
    res = 1024
    jp._setup_cycles(scene, samples=8, res_x=res, res_y=res)
    scene.render.film_transparent = True
    max_span = max(float(span.x), float(span.y), float(span.z), 0.1)
    ortho_scale = max_span * 1.12
    dist = max(5.0, max_span * 2.5)
    world_up = Vector((0.0, 0.0, 1.0))
    char_right = fwd.cross(world_up).normalized()
    char_left = -char_right

    view_defs = [
        ("front", center + fwd * dist, -fwd),
        ("back", center - fwd * dist, fwd),
        ("left", center + char_left * dist, -char_left),
        ("right", center + char_right * dist, -char_right),
    ]

    meta_views = {}
    quad_imgs = {}
    for vname, cpos, cfwd in view_defs:
        cam, cright, cup = jp._make_ortho_camera(scene, f"Cam_{vname}", cpos, cfwd, world_up, ortho_scale)
        cam.data.clip_start = 0.01
        cam.data.clip_end = max(1000.0, dist * 4.0)
        scene.camera = cam

        raw_rgba_p = dirs["ortho"] / f"_raw_{vname}.png"
        scene.render.image_settings.file_format = "PNG"
        scene.render.image_settings.color_mode = "RGBA"
        scene.render.image_settings.color_depth = "8"
        scene.render.filepath = str(raw_rgba_p)
        bpy.ops.render.render(write_still=True)

        rgba = jp._read_blender_image_top_down(raw_rgba_p, as_float=True)
        raw_rgba_p.unlink(missing_ok=True)
        alpha = rgba[..., 3]
        fg = alpha > 0.5
        ys, xs = np.where(fg)
        fg_bbox = [int(xs.min()), int(ys.min()), int(xs.max()) + 1, int(ys.max()) + 1] if len(xs) else [0, 0, res, res]

        bg = np.full((res, res, 3), 128.0 / 255.0, dtype=np.float32)
        comp = bg * (1.0 - alpha[..., None]) + rgba[..., :3] * alpha[..., None]
        comp_u8 = np.clip(np.round(comp * 255.0), 0, 255).astype(np.uint8)
        quad_imgs[vname] = comp_u8

        jp._save_numpy_as_png_blender((fg.astype(np.uint8) * 255), dirs["ortho"] / f"mask_{vname}.png", is_rgba=False)
        jp._save_numpy_as_png_blender(comp_u8, dirs["ortho"] / f"view_{vname}.png", is_rgba=False)

        meta_views[vname] = {
            "cam_pos": [float(cpos.x), float(cpos.y), float(cpos.z)],
            "cam_fwd": [float(cfwd.x), float(cfwd.y), float(cfwd.z)],
            "cam_right": [float(cright.x), float(cright.y), float(cright.z)],
            "cam_up": [float(cup.x), float(cup.y), float(cup.z)],
            "ortho_scale": ortho_scale,
            "res": res,
            "fg_bbox": fg_bbox,
        }

    # Material-ID EXRs (1 sample, zero filter blur) BEFORE clearing materials for depth
    scene.cycles.samples = 1
    scene.cycles.filter_width = 0.01
    scene.render.image_settings.file_format = "OPEN_EXR"
    scene.render.image_settings.color_mode = "RGBA"
    scene.render.image_settings.color_depth = "32"

    mat_denom = float(max(31, len(char_obj.data.materials)))
    for midx, mat in enumerate(char_obj.data.materials):
        if mat is None:
            continue
        nt = mat.node_tree
        nt.nodes.clear()
        em = nt.nodes.new("ShaderNodeEmission")
        v = float(midx) / mat_denom
        em.inputs["Color"].default_value = (v, v, v, 1.0)
        out = nt.nodes.new("ShaderNodeOutputMaterial")
        nt.links.new(em.outputs["Emission"], out.inputs["Surface"])

    for vname, _cpos, _cfwd in view_defs:
        scene.camera = bpy.data.objects[f"Cam_{vname}"]
        scene.render.filepath = str(dirs["ortho"] / f"matid_{vname}.exr")
        bpy.ops.render.render(write_still=True)

    # Depth EXRs
    depth_mat = bpy.data.materials.new("DepthShader")
    depth_mat.use_nodes = True
    char_obj.data.materials.clear()
    char_obj.data.materials.append(depth_mat)

    for vname, cpos, cfwd in view_defs:
        nt = depth_mat.node_tree
        nt.nodes.clear()
        geo = nt.nodes.new("ShaderNodeNewGeometry")
        sub = nt.nodes.new("ShaderNodeVectorMath")
        sub.operation = "SUBTRACT"
        sub.inputs[1].default_value = (float(cpos.x), float(cpos.y), float(cpos.z))
        dot = nt.nodes.new("ShaderNodeVectorMath")
        dot.operation = "DOT_PRODUCT"
        dot.inputs[1].default_value = (float(cfwd.x), float(cfwd.y), float(cfwd.z))
        comb = nt.nodes.new("ShaderNodeCombineColor")
        em = nt.nodes.new("ShaderNodeEmission")
        out = nt.nodes.new("ShaderNodeOutputMaterial")
        nt.links.new(geo.outputs["Position"], sub.inputs[0])
        nt.links.new(sub.outputs["Vector"], dot.inputs[0])
        nt.links.new(dot.outputs["Value"], comb.inputs["Red"])
        nt.links.new(dot.outputs["Value"], comb.inputs["Green"])
        nt.links.new(dot.outputs["Value"], comb.inputs["Blue"])
        nt.links.new(comb.outputs["Color"], em.inputs["Color"])
        nt.links.new(em.outputs["Emission"], out.inputs["Surface"])

        scene.camera = bpy.data.objects[f"Cam_{vname}"]
        scene.render.filepath = str(dirs["ortho"] / f"depth_{vname}.exr")
        bpy.ops.render.render(write_still=True)

    grid = np.zeros((res * 2, res * 2, 3), dtype=np.uint8)
    grid[0:res, 0:res] = quad_imgs["front"]
    grid[0:res, res : 2 * res] = quad_imgs["back"]
    grid[res : 2 * res, 0:res] = quad_imgs["left"]
    grid[res : 2 * res, res : 2 * res] = quad_imgs["right"]
    jp._save_numpy_as_png_blender(grid, dirs["input_sheet"], is_rgba=False)

    meta = {
        "char_id": spec.char_id,
        "forward": [float(fwd.x), float(fwd.y), float(fwd.z)],
        "bbox_center": [float(center.x), float(center.y), float(center.z)],
        "ortho_scale": ortho_scale,
        "mat_denom": mat_denom,
        "views": meta_views,
    }
    (dirs["ortho"] / "ortho_meta.json").write_text(json.dumps(meta, indent=2), encoding="utf-8")
    (dirs["ortho"] / "material_audit.json").write_text(json.dumps(audit_list, indent=2), encoding="utf-8")
    print(f"[{spec.char_id}:ortho-input] Wrote {dirs['input_sheet']} (audit_fixes={len(audit_list)}).", flush=True)
    return audit_list


def _infer_pbr_rule(mname: str, tname: str, spec: CharacterSpec) -> tuple[float, float, float] | None:
    rule = spec.pbr_rules.get(mname) or spec.pbr_rules.get(tname)
    if rule is not None:
        return rule
    for rk, rv in spec.pbr_rules.items():
        if rk in tname:
            return rv
    low = mname.lower()
    if any(k in low for k in ("lens", "glass", "goggle")):
        return (1.2, 0.16, 0.15)
    if any(k in low for k in ("teeth", "tooth", "e-white")):
        return (0.8, 0.32, 0.0)
    if any(k in low for k in ("nose", "e-white-alpha")):
        return (1.2, 0.34, 0.0)
    if low.endswith("-envmap") and not any(k in low for k in ("flesh", "skin", "fur", "nose", "hair", "teeth", "tooth", "cloth", "leaf", "eye")):
        if any(k in low for k in ("metal", "armor", "buckle", "pendant", "button", "gold", "brass", "steel", "blade", "pipe", "drill", "precmetal", "lamp", "gear", "iron")):
            return (2.2, 0.30, 0.75)
    if any(k in low for k in ("flesh", "skin")):
        return (1.2, 0.60, 0.0)
    if any(k in low for k in ("fur", "hair", "beard", "feather")):
        return (2.1, 0.80, 0.0)
    if any(k in low for k in ("leather", "belt", "strap", "boot", "glove")):
        return (2.5, 0.48, 0.0)
    return None


# ---------------------------------------------------------------------------
# Stage: project-hybrid (Blender 5.3)
# ---------------------------------------------------------------------------

def stage_project_hybrid(
    spec: CharacterSpec,
    nano_turn_path: Path,
    atlas_size: int = 0,
    save_debug_aligned: bool = False,
    use_idle_pose: bool = False,
) -> tuple[float, dict[str, float]]:
    import bpy

    if not nano_turn_path.is_file():
        raise FileNotFoundError(f"Missing Nano turnaround output: {nano_turn_path}")

    idle_mode = bool(use_idle_pose or ("idle_stance" in nano_turn_path.name.lower()))
    dirs = _char_dirs(spec)
    ortho_dir = (dirs["base"] / "ortho_views_idle") if idle_mode else dirs["ortho"]
    dirs["hybrid"].mkdir(parents=True, exist_ok=True)
    # Clean legacy temp bake files (and optional aligned debug PNGs) to keep disk usage lean
    stale_list = ["bake_fallback_bc.png", "bake_pos.exr", "bake_nrm.exr", "bake_matid.exr"]
    if not save_debug_aligned:
        stale_list.extend(["aligned_front.png", "aligned_back.png", "aligned_left.png", "aligned_right.png"])
    for stale_name in stale_list:
        (dirs["hybrid"] / stale_name).unlink(missing_ok=True)
    meta = json.loads((ortho_dir / "ortho_meta.json").read_text(encoding="utf-8"))
    mat_denom = float(meta.get("mat_denom", 31.0))
    src_glb = _source_glb(spec)

    # Read turnaround BEFORE allocating Cycles bake buffers so auto atlas_size prevents downscaling
    nano_full = jp._read_blender_image_top_down(nano_turn_path, as_float=True)
    nh, nw = nano_full.shape[:2]
    half_h, half_w = nh // 2, nw // 2
    atlas_size = _resolve_zero_downscale_atlas_size(nw, nh, atlas_size)
    first_res = int(next(iter(meta["views"].values()))["res"])
    align_scale = max(1, int(math.ceil(max(half_w, half_h) / max(1, first_res))))
    mask_erode_iters = 1 if (first_res <= 1024 and align_scale >= 4) else 2
    fb_bake_margin = max(10, atlas_size // 350)
    print(
        f"[{spec.char_id}:project-hybrid] Input={nw}x{nh}, atlas={atlas_size}x{atlas_size}, "
        f"align_scale={align_scale} (view_res={first_res * align_scale}), erode={mask_erode_iters}, "
        f"fb_margin={fb_bake_margin}, idle_mode={idle_mode}",
        flush=True,
    )

    arm, char_obj = _import_clean_char(src_glb, keep_actions=idle_mode)
    if idle_mode and meta.get("idle_action"):
        act_name, fnum = _apply_idle_action(arm, meta["idle_action"], meta.get("idle_frame", 0))
        print(f"[{spec.char_id}:project-hybrid] Applied idle action '{act_name}' @ frame {fnum}", flush=True)
    else:
        _apply_capture_pose(arm, spec)
    mesh = char_obj.data
    mat_names = [(m.name if m else "") for m in mesh.materials]
    has_col_attr, col_means = _compute_mat_color_stats(mesh)

    # World-bbox / center parity warning against ortho_meta.json
    _fwd, eval_center, eval_bmin, eval_bmax, _span = _detect_char_forward_and_bbox(char_obj)
    if "bbox_min" in meta and "bbox_max" in meta:
        m_min = meta["bbox_min"]
        m_max = meta["bbox_max"]
        max_delta = max(
            max(abs(float(eval_bmin[i]) - float(m_min[i])) for i in range(3)),
            max(abs(float(eval_bmax[i]) - float(m_max[i])) for i in range(3)),
        )
        if max_delta > 0.04:
            print(
                f"[{spec.char_id}:project-hybrid] WARNING: mesh/ortho bbox delta={max_delta:.3f}m (> 0.04m) — verify ortho_views matches {src_glb.name}!",
                flush=True,
            )
    elif "bbox_center" in meta:
        m_ctr = meta["bbox_center"]
        max_delta = max(abs(float(eval_center[i]) - float(m_ctr[i])) for i in range(3))
        if max_delta > 0.04:
            print(
                f"[{spec.char_id}:project-hybrid] WARNING: mesh/ortho bbox_center delta={max_delta:.3f}m (> 0.04m) — verify ortho_views matches {src_glb.name}!",
                flush=True,
            )

    _delete_shell_faces_bmesh(char_obj, spec)
    solid_uv_cache = _build_uv_atlas_and_transfer_shells(char_obj, spec)
    mesh.uv_layers.active = mesh.uv_layers["UV_Atlas"]
    mesh.uv_layers["UV_Atlas"].active_render = True
    excluded_indices = {i for i, mn in enumerate(mat_names) if _is_eye_mat(mn) or _is_shell_mat(mn, spec)}
    total_3d_area = sum(
        p.area for p in mesh.polygons if p.material_index not in excluded_indices
    )

    scene = bpy.context.scene
    jp._setup_cycles(scene, samples=2, res_x=atlas_size, res_y=atlas_size)
    scene.cycles.use_denoising = False

    def _bake_pass(name: str, float_buf: bool, margin: int, setup_fn, img_path: Path | None = None) -> np.ndarray:
        img = bpy.data.images.new(name, width=atlas_size, height=atlas_size, alpha=True, float_buffer=float_buf)
        img.colorspace_settings.name = "Non-Color" if float_buf else "sRGB"
        for idx, mat in enumerate(mesh.materials):
            if mat is None:
                continue
            nt = mat.node_tree
            nt.nodes.clear()
            setup_fn(mat, idx)
            tex = nt.nodes.new("ShaderNodeTexImage")
            tex.image = img
            nt.nodes.active = tex
        bpy.ops.object.select_all(action="DESELECT")
        char_obj.select_set(True)
        bpy.context.view_layer.objects.active = char_obj
        bpy.ops.object.bake(type="EMIT", margin=margin, use_clear=True)
        arr = np.empty(atlas_size * atlas_size * 4, dtype=np.float32)
        img.pixels.foreach_get(arr)
        arr = np.flipud(arr.reshape(atlas_size, atlas_size, 4))
        if img_path is not None:
            img.file_format = "OPEN_EXR" if float_buf else "PNG"
            img.filepath_raw = str(img_path)
            img.save()
        bpy.data.images.remove(img)
        return arr

    orig_img_by_mat: dict[int, object] = {}
    for idx, mat in enumerate(mesh.materials):
        if mat is not None:
            orig_img_by_mat[idx] = _get_original_tex_from_mat(mat)

    def _setup_fallback(mat, idx):
        if _is_eye_mat(mat.name) or _is_shell_mat(mat.name, spec):
            nt = mat.node_tree
            em = nt.nodes.new("ShaderNodeEmission")
            em.inputs["Color"].default_value = (0.0, 0.0, 0.0, 1.0)
            out = nt.nodes.new("ShaderNodeOutputMaterial")
            nt.links.new(em.outputs["Emission"], out.inputs["Surface"])
            return
        tname = _mat_key(mat.name)
        reuse_rel = spec.reuse_swatches.get(tname)
        if reuse_rel and (REPO_ROOT / reuse_rel).is_file():
            img = jp._load_blender_image(REPO_ROOT / reuse_rel, "sRGB")
        else:
            img = orig_img_by_mat.get(idx)
        _build_ortho_emission_shader(
            mat,
            img,
            col_mean=col_means.get(idx, 0.5),
            has_col_attr=has_col_attr,
            spec=spec,
            audit_list=None,
            allow_alpha=False,
        )

    fallback_rgba = _bake_pass("bake_fallback_bc", False, fb_bake_margin, _setup_fallback, None)

    def _setup_pos(mat, _idx):
        nt = mat.node_tree
        geo = nt.nodes.new("ShaderNodeNewGeometry")
        em = nt.nodes.new("ShaderNodeEmission")
        out = nt.nodes.new("ShaderNodeOutputMaterial")
        nt.links.new(geo.outputs["Position"], em.inputs["Color"])
        nt.links.new(em.outputs["Emission"], out.inputs["Surface"])

    pos_rgba = _bake_pass("bake_pos", True, 0, _setup_pos, None)

    def _setup_nrm(mat, _idx):
        nt = mat.node_tree
        geo = nt.nodes.new("ShaderNodeNewGeometry")
        em = nt.nodes.new("ShaderNodeEmission")
        out = nt.nodes.new("ShaderNodeOutputMaterial")
        nt.links.new(geo.outputs["Normal"], em.inputs["Color"])
        nt.links.new(em.outputs["Emission"], out.inputs["Surface"])

    nrm_rgba = _bake_pass("bake_nrm", True, 0, _setup_nrm, None)

    def _setup_matid(mat, idx):
        nt = mat.node_tree
        em = nt.nodes.new("ShaderNodeEmission")
        v = float(idx) / mat_denom
        em.inputs["Color"].default_value = (v, v, v, 1.0)
        out = nt.nodes.new("ShaderNodeOutputMaterial")
        nt.links.new(em.outputs["Emission"], out.inputs["Surface"])

    scene.cycles.samples = 1
    scene.cycles.filter_width = 0.01
    matid_rgba = _bake_pass("bake_matid", True, 0, _setup_matid, None)
    matid = np.clip(np.round(matid_rgba[..., 0] * mat_denom), 0, len(mat_names) - 1).astype(np.int32)
    del matid_rgba

    valid_uv = (pos_rgba[..., 3] > 0.5) & (nrm_rgba[..., 3] > 0.5)
    for ei in excluded_indices:
        valid_uv &= (matid != ei)

    quad_slices = {
        "front": nano_full[0:half_h, 0:half_w],
        "back": nano_full[0:half_h, half_w:nw],
        "left": nano_full[half_h:nh, 0:half_w],
        "right": nano_full[half_h:nh, half_w:nw],
    }

    P = pos_rgba[..., :3]
    N = nrm_rgba[..., :3]
    N = N / np.sqrt(np.sum(N * N, axis=-1, keepdims=True) + 1e-8)

    proj_acc = np.zeros((atlas_size, atlas_size, 3), dtype=np.float32)
    weight_acc = np.zeros((atlas_size, atlas_size), dtype=np.float32)
    ious = {}

    for vname, vinfo in meta["views"].items():
        mask_arr = jp._read_blender_image_top_down(ortho_dir / f"mask_{vname}.png", as_float=True)[..., 0] > 0.5
        mask_eroded = jp._erode_mask(mask_arr, iters=mask_erode_iters)
        depth_arr = jp._read_blender_image_top_down(ortho_dir / f"depth_{vname}.exr", as_float=True)[..., 0]
        aligned_rgb, aligned_fg, iou = jp._align_nano_quadrant(
            quad_slices[vname], mask_arr, vinfo["fg_bbox"], vname, out_scale=align_scale, return_fg=True
        )
        ious[vname] = iou
        if save_debug_aligned:
            jp._save_numpy_as_png_blender(
                np.clip(np.round(aligned_rgb * 255.0), 0, 255).astype(np.uint8),
                dirs["hybrid"] / f"aligned_{vname}.png",
            )

        cpos = np.array(vinfo["cam_pos"], dtype=np.float32)
        cfwd = np.array(vinfo["cam_fwd"], dtype=np.float32)
        cright = np.array(vinfo["cam_right"], dtype=np.float32)
        cup = np.array(vinfo["cam_up"], dtype=np.float32)
        scale = float(vinfo["ortho_scale"])
        res = int(vinfo["res"])
        hi_res = res * align_scale

        rel = P - cpos[None, None, :]
        dx = np.sum(rel * cright[None, None, :], axis=-1)
        dy = np.sum(rel * cup[None, None, :], axis=-1)
        dz = np.sum(rel * cfwd[None, None, :], axis=-1)

        px = (dx / scale + 0.5) * res - 0.5
        py = (0.5 - dy / scale) * res - 0.5
        px_i = np.clip(np.round(px).astype(np.int32), 0, res - 1)
        py_i = np.clip(np.round(py).astype(np.int32), 0, res - 1)

        in_bounds = (px >= 1) & (px <= res - 2) & (py >= 1) & (py <= res - 2)
        vis_mask = mask_eroded[py_i, px_i]
        vis_depth = np.abs(dz - depth_arr[py_i, px_i]) < 0.015

        matid_exr = ortho_dir / f"matid_{vname}.exr"
        if matid_exr.is_file():
            m_arr = jp._read_blender_image_top_down(matid_exr, as_float=True)
            cam_fg = m_arr[..., 3] > 0.5
            cam_matid = np.where(cam_fg, np.clip(np.round(m_arr[..., 0] * mat_denom), 0, len(mat_names) - 1).astype(np.int32), -1)
            cam_not_excluded = cam_matid >= 0
            for ei in excluded_indices:
                cam_not_excluded &= (cam_matid != ei)
            ok_nbr = cam_not_excluded.copy()
            for shift_axis, shift_amt in ((0, 1), (0, -1), (1, 1), (1, -1)):
                nbr_m = np.roll(cam_matid, shift_amt, axis=shift_axis)
                nbr_d = np.roll(depth_arr, shift_amt, axis=shift_axis)
                nbr_excl = np.roll(cam_not_excluded, shift_amt, axis=shift_axis)
                ok_nbr &= (nbr_m >= 0) & nbr_excl & ((nbr_m == cam_matid) | (np.abs(depth_arr - nbr_d) < 0.012))
            vis_mat = (
                cam_not_excluded[py_i, px_i]
                & ok_nbr[py_i, px_i]
                & ((cam_matid[py_i, px_i] == matid) | (np.abs(dz - depth_arr[py_i, px_i]) < 0.004))
            )
        else:
            vis_mat = True

        ndotv = np.sum(N * (-cfwd[None, None, :]), axis=-1)
        px_hi = np.clip(px * align_scale + 0.5 * (align_scale - 1), 0, hi_res - 2)
        py_hi = np.clip(py * align_scale + 0.5 * (align_scale - 1), 0, hi_res - 2)
        fg_i = aligned_fg[
            np.clip(np.round(py_hi).astype(np.int32), 0, hi_res - 1),
            np.clip(np.round(px_hi).astype(np.int32), 0, hi_res - 1),
        ]
        vis = valid_uv & in_bounds & vis_mask & vis_depth & vis_mat & fg_i & (ndotv > 0.22)

        w = np.where(vis, np.power(np.maximum(ndotv - 0.18, 0.0), 4.0), 0.0)
        sampled = jp._bilinear_sample(aligned_rgb, px_hi, py_hi)
        proj_acc += sampled * w[..., None]
        weight_acc += w

    del quad_slices, nano_full, pos_rgba, nrm_rgba, P, N

    has_proj = weight_acc > 1e-4
    proj_rgb = np.where(has_proj[..., None], proj_acc / np.maximum(weight_acc[..., None], 1e-6), fallback_rgba[..., :3])
    del proj_acc

    fb_matched = fallback_rgba[..., :3].copy()
    del fallback_rgba
    for midx in range(len(mat_names)):
        if midx in excluded_indices:
            continue
        m_mask = valid_uv & (matid == midx)
        fb_pts = fb_matched[m_mask]
        is_flat_white = (len(fb_pts) > 0) and (float(fb_pts.mean()) > 0.90) and (float(fb_pts.std()) < 0.05)
        m_proj = m_mask & (weight_acc > 0.08)
        min_proj_px = 16 if is_flat_white else 64
        if np.sum(m_proj) >= min_proj_px:
            fb_matched[m_mask] = jp.oklab_match_arrays(
                fb_matched[m_mask],
                proj_rgb[m_proj],
                strength=1.0 if is_flat_white else 0.65,
                keep_src_luma_frac=0.0 if is_flat_white else 0.40,
            )

    proj_blend = np.clip(weight_acc / 0.15, 0.0, 1.0)[..., None]
    del weight_acc
    final_bc = np.where(valid_uv[..., None], proj_blend * proj_rgb + (1.0 - proj_blend) * fb_matched, 0.0)
    del proj_blend, proj_rgb, fb_matched
    bc_dilate_iters = max(6, min(16, atlas_size // 400))
    final_bc_dilated = jp._dilate_rgba(final_bc, valid_uv, iters=bc_dilate_iters)
    del final_bc

    stem = char_tex_stem(spec)
    bc_path = dirs["hybrid"] / f"{stem}_BC.png"
    n_path = dirs["hybrid"] / f"{stem}_N.png"
    r_path = dirs["hybrid"] / f"{stem}_R.png"
    m_path = dirs["hybrid"] / f"{stem}_M.png"
    jp._save_numpy_as_png_blender(np.clip(np.round(final_bc_dilated * 255.0), 0, 255).astype(np.uint8), bc_path)

    bump_map = np.full((atlas_size, atlas_size), 2.2, dtype=np.float32)
    rough_map = np.full((atlas_size, atlas_size), 0.72, dtype=np.float32)
    metal_map = np.zeros((atlas_size, atlas_size), dtype=np.float32)

    for midx, mname in enumerate(mat_names):
        if midx in excluded_indices:
            continue
        tname = _mat_key(mname)
        mm = (matid == midx) & valid_uv
        if not np.any(mm):
            continue
        rule = _infer_pbr_rule(mname, tname, spec)
        if rule is not None:
            bump_map[mm] = rule[0]
            rough_map[mm] = rule[1]
            metal_map[mm] = rule[2]
    del matid

    brm = np.stack([bump_map, rough_map, metal_map], axis=-1)
    del bump_map, rough_map, metal_map
    brm = jp._dilate_rgba(brm, valid_uv, iters=6)
    bump_map, rough_map, metal_map = brm[..., 0], brm[..., 1], brm[..., 2]
    del brm

    nrm_arr, rgh_arr = jp.bake_pbr_maps_numpy(final_bc_dilated, bump_map=bump_map, base_rough_map=rough_map, valid_mask=valid_uv)
    del final_bc_dilated, bump_map, rough_map
    jp._save_numpy_as_png_blender(np.clip(np.round(nrm_arr * 255.0), 0, 255).astype(np.uint8), n_path)
    jp._save_numpy_as_png_blender(np.clip(np.round(rgh_arr * 255.0), 0, 255).astype(np.uint8), r_path)
    jp._save_numpy_as_png_blender(np.clip(np.round(metal_map * 255.0), 0, 255).astype(np.uint8), m_path)
    del nrm_arr, rgh_arr, metal_map

    valid_uv_mean = float(valid_uv.mean())
    coverage = float(np.sum(has_proj & valid_uv)) / max(1.0, float(np.sum(valid_uv)))
    del has_proj, valid_uv
    first_ortho_scale = float(next(iter(meta["views"].values()))["ortho_scale"])
    src_px_per_m = max(half_w, half_h) / max(first_ortho_scale, 1e-6)
    atlas_px_per_m = math.sqrt((valid_uv_mean * atlas_size * atlas_size) / max(total_3d_area, 1e-9))
    texel_parity_pct = (atlas_px_per_m / max(src_px_per_m, 1e-6)) * 100.0
    print(
        f"[{spec.char_id}:project-hybrid] Projected UV coverage={coverage*100:.1f}%, IoUs={ious}, "
        f"texel_parity={texel_parity_pct:.0f}% ({atlas_px_per_m:.0f} vs {src_px_per_m:.0f} px/m)",
        flush=True,
    )
    gc.collect()

    _arm2, char_clean = _import_clean_char(src_glb)
    _build_uv_atlas_and_transfer_shells(char_clean, spec, cached_solid_uvs=solid_uv_cache)

    # Keep lightweight material slots (exact names + eye slots preserved) and skip embedding
    # 18-22 duplicate 4K PNGs inside the GLB — UE5 wires all MIs to the single shared 4K HybridPBR set.
    for mat in char_clean.data.materials:
        if mat is None or _is_eye_mat(mat.name):
            continue
        nt = mat.node_tree
        nt.nodes.clear()
        out = nt.nodes.new("ShaderNodeOutputMaterial")
        bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
        nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])

    bpy.ops.object.select_all(action="SELECT")
    bpy.ops.export_scene.gltf(
        filepath=str(dirs["preview_glb"]),
        export_format="GLB",
        use_selection=True,
        export_apply=False,
        export_skins=True,
        export_all_influences=False,
        export_morph=True,
        export_morph_normal=True,
        export_morph_tangent=False,
        export_materials="EXPORT",
        export_image_format="NONE",
        export_texcoords=True,
        export_normals=True,
        export_attributes=True,
        export_animations=False,
        export_yup=True,
    )
    for img in list(bpy.data.images):
        if img.users == 0:
            bpy.data.images.remove(img)
    print(
        f"[{spec.char_id}:project-hybrid] Exported lightweight GLB: {dirs['preview_glb']} "
        f"({dirs['preview_glb'].stat().st_size // 1024} KB)",
        flush=True,
    )
    return coverage, ious


# ---------------------------------------------------------------------------
# Stage: render-compare (Blender 5.3)
# ---------------------------------------------------------------------------

def stage_render_compare(spec: CharacterSpec) -> None:
    import bpy
    from mathutils import Vector

    dirs = _char_dirs(spec)
    if not dirs["preview_glb"].is_file():
        raise FileNotFoundError(f"Missing {dirs['preview_glb']} — run project-hybrid first.")

    src_glb = _source_glb(spec)
    eye_tex_path = EYES_DIR / spec.eye_tex if spec.eye_tex else Path("")
    stem = char_tex_stem(spec)

    _arm_ref, char_ref = _import_clean_char(src_glb)
    _delete_shell_faces_bmesh(char_ref, spec)
    fwd, center, _bmin, _bmax, span = _detect_char_forward_and_bbox(char_ref)
    char_right = fwd.cross(Vector((0.0, 0.0, 1.0))).normalized()
    max_span = max(float(span.x), float(span.y), float(span.z), 0.5)
    cam_dist = spec.front_cam_dist if spec.char_id in ("jak", "daxter", "keira") else max(2.2, max_span * 1.9)
    head_target = center + Vector((0.0, 0.0, span.z * spec.closeup_z_frac))
    cam_shots = [
        ("front", center + fwd * cam_dist + Vector((0, 0, 0.04)), center, 36.0),
        ("back34", center - fwd * (cam_dist * 0.75) + char_right * (cam_dist * 0.58) + Vector((0, 0, 0.28)), center, 36.0),
        ("closeup", head_target + fwd * (cam_dist * 0.38) + char_right * (cam_dist * 0.08) + Vector((0, 0, 0.05)), head_target, 48.0),
    ]

    tile_w, tile_h = 640, 640
    variants = ["og", "hybrid"]
    grid = np.zeros((tile_h * len(cam_shots), tile_w * len(variants), 3), dtype=np.uint8)

    for col_idx, mode in enumerate(variants):
        if mode == "og":
            _arm_t, char_t = _import_clean_char(src_glb)
        else:
            _arm_t, char_t = _import_clean_char(dirs["preview_glb"])
            if "UV_Atlas" not in char_t.data.uv_layers:
                if len(char_t.data.uv_layers) > spec.uv_atlas_idx:
                    char_t.data.uv_layers[spec.uv_atlas_idx].name = "UV_Atlas"
                elif len(char_t.data.uv_layers) >= 2:
                    char_t.data.uv_layers[-1].name = "UV_Atlas"

        _delete_shell_faces_bmesh(char_t, spec)

        if mode == "hybrid":
            bc_img = jp._load_blender_image(dirs["hybrid"] / f"{stem}_BC.png", "sRGB")
            n_img = jp._load_blender_image(dirs["hybrid"] / f"{stem}_N.png", "Non-Color")
            r_img = jp._load_blender_image(dirs["hybrid"] / f"{stem}_R.png", "Non-Color")
            m_img = jp._load_blender_image(dirs["hybrid"] / f"{stem}_M.png", "Non-Color")
            for mat in char_t.data.materials:
                if mat is None:
                    continue
                if _is_eye_mat(mat.name):
                    _apply_eye_shader(mat, eye_tex_path, as_bsdf=True, fallback_img=_get_original_tex_from_mat(mat))
                    continue
                nt = mat.node_tree
                nt.nodes.clear()
                out = nt.nodes.new("ShaderNodeOutputMaterial")
                bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
                nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])
                uv_n = nt.nodes.new("ShaderNodeUVMap")
                uv_n.uv_map = "UV_Atlas"
                t_bc = nt.nodes.new("ShaderNodeTexImage"); t_bc.image = bc_img
                t_n = nt.nodes.new("ShaderNodeTexImage"); t_n.image = n_img
                t_r = nt.nodes.new("ShaderNodeTexImage"); t_r.image = r_img
                t_m = nt.nodes.new("ShaderNodeTexImage"); t_m.image = m_img
                for tn in (t_bc, t_n, t_r, t_m):
                    nt.links.new(uv_n.outputs["UV"], tn.inputs["Vector"])
                nmap = nt.nodes.new("ShaderNodeNormalMap")
                nmap.inputs["Strength"].default_value = 0.85
                nt.links.new(t_n.outputs["Color"], nmap.inputs["Color"])
                nt.links.new(nmap.outputs["Normal"], bsdf.inputs["Normal"])
                nt.links.new(t_bc.outputs["Color"], bsdf.inputs["Base Color"])
                nt.links.new(t_r.outputs["Color"], bsdf.inputs["Roughness"])
                nt.links.new(t_m.outputs["Color"], bsdf.inputs["Metallic"])
        else:
            has_col_attr, col_means = _compute_mat_color_stats(char_t.data)
            for midx, mat in enumerate(char_t.data.materials):
                if mat is None:
                    continue
                orig_img = _get_original_tex_from_mat(mat)
                if _is_eye_mat(mat.name):
                    _apply_eye_shader(mat, eye_tex_path, as_bsdf=True, fallback_img=orig_img)
                    continue
                nt = mat.node_tree
                nt.nodes.clear()
                out = nt.nodes.new("ShaderNodeOutputMaterial")
                bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
                bsdf.inputs["Roughness"].default_value = 0.70
                bsdf.inputs["Metallic"].default_value = 0.0
                nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])

                if has_col_attr:
                    mul_factor = 1.0 if col_means.get(midx, 0.5) > 0.72 else 2.2
                    max_clamp = 1.0 if col_means.get(midx, 0.5) > 0.72 else 1.55
                    attr = nt.nodes.new("ShaderNodeAttribute"); attr.attribute_name = "Color"
                    sep = nt.nodes.new("ShaderNodeSeparateColor")
                    nt.links.new(attr.outputs["Color"], sep.inputs["Color"])
                    comb = nt.nodes.new("ShaderNodeCombineColor")
                    for ch in ("Red", "Green", "Blue"):
                        mul = nt.nodes.new("ShaderNodeMath"); mul.operation = "MULTIPLY"; mul.inputs[1].default_value = mul_factor
                        clmp = nt.nodes.new("ShaderNodeClamp"); clmp.inputs["Min"].default_value = 0.04; clmp.inputs["Max"].default_value = max_clamp
                        nt.links.new(sep.outputs[ch], mul.inputs[0])
                        nt.links.new(mul.outputs["Value"], clmp.inputs["Value"])
                        nt.links.new(clmp.outputs["Result"], comb.inputs[ch])
                    if orig_img is not None:
                        t_bc = nt.nodes.new("ShaderNodeTexImage"); t_bc.image = orig_img
                        mix = nt.nodes.new("ShaderNodeMix"); mix.data_type = "RGBA"; mix.blend_type = "MULTIPLY"
                        mix.inputs["Factor"].default_value = 1.0
                        nt.links.new(t_bc.outputs["Color"], mix.inputs[6])
                        nt.links.new(comb.outputs["Color"], mix.inputs[7])
                        nt.links.new(mix.outputs[2], bsdf.inputs["Base Color"])
                    else:
                        nt.links.new(comb.outputs["Color"], bsdf.inputs["Base Color"])
                elif orig_img is not None:
                    t_bc = nt.nodes.new("ShaderNodeTexImage"); t_bc.image = orig_img
                    nt.links.new(t_bc.outputs["Color"], bsdf.inputs["Base Color"])

        sc = bpy.context.scene
        jp._setup_cycles(sc, samples=32, res_x=tile_w, res_y=tile_h)
        sc.cycles.use_denoising = True
        sc.render.film_transparent = False
        w = bpy.data.worlds.new("StudioWorld")
        sc.world = w
        w.use_nodes = True
        bg_n = w.node_tree.nodes.get("Background")
        if bg_n:
            bg_n.inputs["Color"].default_value = (0.08, 0.09, 0.11, 1.0)
            bg_n.inputs["Strength"].default_value = 0.85

        for lname, lloc, ltgt, lenergy, lsize, lcol in (
            ("Key", center + fwd * (cam_dist * 1.1) + char_right * (cam_dist * 0.7) + Vector((0, 0, cam_dist * 0.6)), center, 420.0 * (cam_dist / 3.2) ** 2, 2.8, (1.0, 0.97, 0.93)),
            ("Fill", center + fwd * (cam_dist * 0.95) - char_right * (cam_dist * 0.85) + Vector((0, 0, cam_dist * 0.25)), center, 160.0 * (cam_dist / 3.2) ** 2, 3.5, (0.85, 0.92, 1.0)),
            ("Rim", center - fwd * (cam_dist * 1.0) + Vector((0, 0, cam_dist * 0.65)), center, 320.0 * (cam_dist / 3.2) ** 2, 2.5, (0.95, 0.98, 1.0)),
        ):
            ld = bpy.data.lights.new(lname, type="AREA")
            ld.energy = lenergy; ld.size = lsize; ld.color = lcol
            lo = bpy.data.objects.new(lname, ld)
            sc.collection.objects.link(lo)
            lo.location = lloc
            lo.rotation_euler = (ltgt - lloc).normalized().to_track_quat("-Z", "Y").to_euler()

        cd = bpy.data.cameras.new("CompareCam")
        cd.clip_start = 0.01
        cd.clip_end = max(1000.0, cam_dist * 6.0)
        co = bpy.data.objects.new("CompareCam", cd)
        sc.collection.objects.link(co)
        sc.camera = co

        for row_idx, (shot_name, cloc, ctgt, lens) in enumerate(cam_shots):
            cd.lens = lens
            co.location = cloc
            co.rotation_euler = (ctgt - cloc).normalized().to_track_quat("-Z", "Y").to_euler()
            tmp = dirs["base"] / f"_cmp_{mode}_{shot_name}.png"
            sc.render.image_settings.file_format = "PNG"
            sc.render.image_settings.color_mode = "RGB"
            sc.render.filepath = str(tmp)
            bpy.ops.render.render(write_still=True)
            tile_arr = jp._read_blender_image_top_down(tmp, as_float=False)[..., :3]
            tmp.unlink(missing_ok=True)
            grid[row_idx * tile_h : (row_idx + 1) * tile_h, col_idx * tile_w : (col_idx + 1) * tile_w] = tile_arr

    jp._save_numpy_as_png_blender(grid, dirs["compare_png"], is_rgba=False)
    print(f"[{spec.char_id}:render-compare] Wrote {dirs['compare_png']} ({grid.shape[1]}x{grid.shape[0]}).", flush=True)


# ---------------------------------------------------------------------------
# Stage: verify-glb / stage-assets / batch-ortho / export-prompts (System Python / Blender)
# ---------------------------------------------------------------------------

def stage_verify_glb(spec: CharacterSpec) -> None:
    dirs = _char_dirs(spec)
    p = dirs["preview_glb"]
    if not p.is_file():
        raise FileNotFoundError(f"Missing {p}")
    gltf, bin_blob = jp._read_glb(p)
    skins = gltf.get("skins", [])
    joints = len(skins[0]["joints"]) if skins else 0
    mats = [m.get("name") for m in gltf.get("materials", [])]
    prims = gltf["meshes"][0]["primitives"]
    attrs = prims[0].get("attributes", {})
    morphs = len(prims[0].get("targets", []))
    eye_mats = [m for m in mats if _is_eye_mat(m or "")]
    print(
        f"[{spec.char_id}:verify-glb] materials={len(mats)}, eye_slots={eye_mats}, joints={joints}, "
        f"morph_targets={morphs}, attributes={list(attrs.keys())}",
        flush=True,
    )
    if spec.expected_joints > 0:
        assert joints == spec.expected_joints, f"Expected {spec.expected_joints} joints, got {joints}"
    if spec.expected_morphs > 0:
        assert morphs == spec.expected_morphs, f"Expected {spec.expected_morphs} morph targets, got {morphs}"
    if spec.expected_mats > 0:
        assert len(mats) == spec.expected_mats, f"Expected {spec.expected_mats} materials, got {len(mats)}"
    for uv_i in range(spec.uv_atlas_idx + 1):
        assert f"TEXCOORD_{uv_i}" in attrs, f"Missing TEXCOORD_{uv_i} in {list(attrs.keys())}"

    # Verify non-eye primitives do not stretch across UV_Atlas islands
    uv_key = f"TEXCOORD_{spec.uv_atlas_idx}"
    bvs = gltf.get("bufferViews", [])
    accs = gltf.get("accessors", [])
    dtypes = {5121: np.uint8, 5123: np.uint16, 5125: np.uint32, 5126: np.float32}
    nc_map = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}
    for pi, pr in enumerate(prims):
        mname = mats[pr["material"]] if "material" in pr and pr["material"] < len(mats) else ""
        if _is_eye_mat(mname or "") or uv_key not in pr.get("attributes", {}) or "indices" not in pr:
            continue
        ia = accs[pr["indices"]]
        ibv = bvs[ia["bufferView"]]
        ioff = ibv.get("byteOffset", 0) + ia.get("byteOffset", 0)
        tri_idx = np.frombuffer(bin_blob, dtype=dtypes[ia["componentType"]], count=ia["count"], offset=ioff).reshape(-1, 3)

        ua = accs[pr["attributes"][uv_key]]
        ubv = bvs[ua["bufferView"]]
        uoff = ubv.get("byteOffset", 0) + ua.get("byteOffset", 0)
        uv_arr = np.frombuffer(bin_blob, dtype=dtypes[ua["componentType"]], count=ua["count"] * nc_map[ua["type"]], offset=uoff).reshape(-1, 2)

        t = uv_arr[tri_idx]
        max_e = np.maximum(
            np.maximum(np.linalg.norm(t[:, 1] - t[:, 0], axis=1), np.linalg.norm(t[:, 2] - t[:, 1], axis=1)),
            np.linalg.norm(t[:, 0] - t[:, 2], axis=1),
        )
        stretched_pct = float((max_e > 0.35).mean() * 100.0)
        assert stretched_pct <= 2.0, (
            f"Primitive P{pi:02d} ({mname}) has {stretched_pct:.1f}% triangles with {uv_key} edge > 0.35"
        )

    # Verify solid non-eye/non-shell triangles have zero UV_Atlas self-overlaps
    grid_n = 256
    ov_tris: list[tuple[int, int, float, float, float, float, float, float, float, float, float, float, float, float]] = []
    ov_cells: dict[tuple[int, int], list[int]] = {}
    for pi, pr in enumerate(prims):
        mname = mats[pr["material"]] if "material" in pr and pr["material"] < len(mats) else ""
        if _is_eye_mat(mname or "") or _is_shell_mat(mname or "", spec) or uv_key not in pr.get("attributes", {}) or "indices" not in pr:
            continue
        ia = accs[pr["indices"]]
        ibv = bvs[ia["bufferView"]]
        ioff = ibv.get("byteOffset", 0) + ia.get("byteOffset", 0)
        tri_idx = np.frombuffer(bin_blob, dtype=dtypes[ia["componentType"]], count=ia["count"], offset=ioff).reshape(-1, 3)

        ua = accs[pr["attributes"][uv_key]]
        ubv = bvs[ua["bufferView"]]
        uoff = ubv.get("byteOffset", 0) + ua.get("byteOffset", 0)
        uv_arr = np.frombuffer(bin_blob, dtype=dtypes[ua["componentType"]], count=ua["count"] * nc_map[ua["type"]], offset=uoff).reshape(-1, 2)

        t_all = uv_arr[tri_idx]
        for fi, tri in enumerate(t_all):
            ax, ay = float(tri[0, 0]), float(tri[0, 1])
            bx, by = float(tri[1, 0]), float(tri[1, 1])
            cx, cy = float(tri[2, 0]), float(tri[2, 1])
            if abs((bx - ax) * (cy - ay) - (cx - ax) * (by - ay)) < 2e-12:
                continue
            mx = (ax + bx + cx) / 3.0
            my = (ay + by + cy) / 3.0
            a2x, a2y = mx + 0.90 * (ax - mx), my + 0.90 * (ay - my)
            b2x, b2y = mx + 0.90 * (bx - mx), my + 0.90 * (by - my)
            c2x, c2y = mx + 0.90 * (cx - mx), my + 0.90 * (cy - my)
            mnx, mxx = min(a2x, b2x, c2x), max(a2x, b2x, c2x)
            mny, mxy = min(a2y, b2y, c2y), max(a2y, b2y, c2y)
            ti = len(ov_tris)
            ov_tris.append((pi, fi, a2x, a2y, b2x, b2y, c2x, c2y, mx, my, mnx, mxx, mny, mxy))
            gx0 = max(0, min(grid_n - 1, int(math.floor(mnx * grid_n))))
            gx1 = max(0, min(grid_n - 1, int(math.floor(mxx * grid_n))))
            gy0 = max(0, min(grid_n - 1, int(math.floor(mny * grid_n))))
            gy1 = max(0, min(grid_n - 1, int(math.floor(mxy * grid_n))))
            for gx in range(gx0, gx1 + 1):
                for gy in range(gy0, gy1 + 1):
                    ov_cells.setdefault((gx, gy), []).append(ti)

    def _pt_in_tri_glb(px: float, py: float, ax: float, ay: float, bx: float, by: float, cx: float, cy: float) -> bool:
        v0x, v0y = cx - ax, cy - ay
        v1x, v1y = bx - ax, by - ay
        v2x, v2y = px - ax, py - ay
        d00 = v0x * v0x + v0y * v0y
        d01 = v0x * v1x + v0y * v1y
        d02 = v0x * v2x + v0y * v2y
        d11 = v1x * v1x + v1y * v1y
        d12 = v1x * v2x + v1y * v2y
        denom = d00 * d11 - d01 * d01
        if abs(denom) < 1e-14:
            return False
        u = (d11 * d02 - d01 * d12) / denom
        v = (d00 * d12 - d01 * d02) / denom
        return (u >= 0.0) and (v >= 0.0) and (u + v <= 1.0)

    ov_pairs_hit: set[tuple[int, int]] = set()
    ov_checked: set[tuple[int, int]] = set()
    for bucket in ov_cells.values():
        nb = len(bucket)
        if nb < 2:
            continue
        for i in range(nb):
            t1 = ov_tris[bucket[i]]
            k1 = (t1[0], t1[1])
            for j in range(i + 1, nb):
                t2 = ov_tris[bucket[j]]
                k2 = (t2[0], t2[1])
                if k1 == k2:
                    continue
                pair = (bucket[i], bucket[j]) if bucket[i] < bucket[j] else (bucket[j], bucket[i])
                if pair in ov_checked:
                    continue
                ov_checked.add(pair)
                if t1[11] < t2[10] or t2[11] < t1[10] or t1[13] < t2[12] or t2[13] < t1[12]:
                    continue
                if (
                    _pt_in_tri_glb(t1[8], t1[9], t2[2], t2[3], t2[4], t2[5], t2[6], t2[7])
                    or _pt_in_tri_glb(t2[8], t2[9], t1[2], t1[3], t1[4], t1[5], t1[6], t1[7])
                    or _pt_in_tri_glb(t1[2], t1[3], t2[2], t2[3], t2[4], t2[5], t2[6], t2[7])
                    or _pt_in_tri_glb(t1[4], t1[5], t2[2], t2[3], t2[4], t2[5], t2[6], t2[7])
                    or _pt_in_tri_glb(t1[6], t1[7], t2[2], t2[3], t2[4], t2[5], t2[6], t2[7])
                    or _pt_in_tri_glb(t2[2], t2[3], t1[2], t1[3], t1[4], t1[5], t1[6], t1[7])
                    or _pt_in_tri_glb(t2[4], t2[5], t1[2], t1[3], t1[4], t1[5], t1[6], t1[7])
                    or _pt_in_tri_glb(t2[6], t2[7], t1[2], t1[3], t1[4], t1[5], t1[6], t1[7])
                ):
                    ov_pairs_hit.add(k1)
                    ov_pairs_hit.add(k2)
    assert len(ov_pairs_hit) == 0, (
        f"GLB {p.name} has {len(ov_pairs_hit)} overlapping solid {uv_key} triangles!"
    )
    print(f"[{spec.char_id}:verify-glb] UV_Atlas overlap_tris=0", flush=True)
    print(f"[{spec.char_id}:verify-glb] VERIFY_GLB_OK", flush=True)


def stage_stage_assets(spec: CharacterSpec) -> None:
    dirs = _char_dirs(spec)
    if not dirs["preview_glb"].is_file():
        raise FileNotFoundError(f"Missing preview GLB: {dirs['preview_glb']}")
    stem = char_tex_stem(spec)
    src_texs = [dirs["hybrid"] / f"{stem}_{ch}.png" for ch in ("BC", "N", "R", "M")]
    for p in src_texs:
        if not p.is_file():
            raise FileNotFoundError(f"Missing hybrid PBR texture: {p}")

    dst_glb = RAW_DIR / spec.glb_rel
    dst_glb.parent.mkdir(parents=True, exist_ok=True)
    orig_backup = dirs["base"] / f"{spec.char_id}_orig_source.glb"
    if not orig_backup.is_file() and dst_glb.is_file():
        shutil.copy2(dst_glb, orig_backup)
        print(f"[{spec.char_id}:stage-assets] Saved original GLB backup -> {orig_backup}", flush=True)
    shutil.copy2(dirs["preview_glb"], dst_glb)

    dst_tex_dir = HYBRID_RAW_DIR / spec.char_id
    dst_tex_dir.mkdir(parents=True, exist_ok=True)
    for p in src_texs:
        shutil.copy2(p, dst_tex_dir / p.name)

    print(f"[{spec.char_id}:stage-assets] Staged GLB -> {dst_glb}", flush=True)
    print(f"[{spec.char_id}:stage-assets] Staged PBR PNGs -> {dst_tex_dir}", flush=True)
    if Path(spec.glb_rel).parts[0].lower() == "mercactors":
        print(
            f"[{spec.char_id}:stage-assets] NOTE: {spec.glb_rel} lives under MercActors/. "
            f"Before committing to git, allow-list '!JakHybridUE/RawAssets/{spec.glb_rel}' in .gitignore.",
            flush=True,
        )


def stage_batch_ortho(specs: list[CharacterSpec], skip_existing: bool = False) -> None:
    ok = []
    skipped = []
    failed = []
    rescued_total = 0

    for idx, spec in enumerate(specs, 1):
        dirs = _char_dirs(spec)
        if skip_existing and dirs["input_sheet"].is_file() and (dirs["ortho"] / "ortho_meta.json").is_file():
            skipped.append(spec.char_id)
            print(f"[batch-ortho {idx}/{len(specs)}] SKIP {spec.char_id} (already exists)", flush=True)
            continue
        print(f"[batch-ortho {idx}/{len(specs)}] START {spec.char_id} ({spec.glb_rel})", flush=True)
        try:
            audit = stage_ortho_input(spec)
            ok.append(spec.char_id)
            rescued_total += sum(1 for a in audit if a.get("action") == "rescued_flat_white_sculpted")
        except Exception as exc:
            failed.append((spec.char_id, str(exc)))
            print(f"[batch-ortho {idx}/{len(specs)}] FAILED {spec.char_id}: {exc}", flush=True)

    summary = {
        "total": len(specs),
        "succeeded": ok,
        "skipped": skipped,
        "failed": failed,
        "rescued_flat_white_slots": rescued_total,
    }
    OUT_ROOT.mkdir(parents=True, exist_ok=True)
    (OUT_ROOT / "batch_ortho_summary.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")
    print(
        f"[batch-ortho] DONE total={len(specs)}, ok={len(ok)}, skipped={len(skipped)}, "
        f"failed={len(failed)}, rescued_white_slots={rescued_total}",
        flush=True,
    )
    if failed:
        for cid, err in failed:
            print(f"  FAIL: {cid}: {err}", flush=True)


def stage_batch_project(specs: list[CharacterSpec], atlas_size: int = 4096) -> None:
    results = []
    failed = []
    for idx, spec in enumerate(specs, 1):
        nano_p = _resolve_nano_sheet(spec)
        if not nano_p.is_file():
            print(f"[batch-project {idx}/{len(specs)}] SKIP {spec.char_id} (no nano turnaround image)", flush=True)
            continue
        print(f"[batch-project {idx}/{len(specs)}] START {spec.char_id} ({nano_p.name})", flush=True)
        try:
            cov, ious = stage_project_hybrid(spec, nano_p, atlas_size=atlas_size)
            stage_verify_glb(spec)
            stage_render_compare(spec)
            results.append({
                "char_id": spec.char_id,
                "nano_file": nano_p.name,
                "coverage_pct": round(cov * 100.0, 2),
                "ious": {k: round(float(v), 4) for k, v in ious.items()},
                "min_iou": round(min(float(v) for v in ious.values()), 4),
                "verify_ok": True,
            })
        except Exception as exc:
            failed.append({"char_id": spec.char_id, "nano_file": nano_p.name, "error": str(exc)})
            print(f"[batch-project {idx}/{len(specs)}] FAILED {spec.char_id}: {exc}", flush=True)

    summary = {"succeeded": results, "failed": failed}
    OUT_ROOT.mkdir(parents=True, exist_ok=True)
    (OUT_ROOT / "batch_project_summary.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")
    print(f"[batch-project] DONE ok={len(results)}, failed={len(failed)}", flush=True)
    for r in results:
        print(f"  OK {r['char_id']:18s} cov={r['coverage_pct']:5.1f}% min_iou={r['min_iou']:.3f} ious={r['ious']}", flush=True)
    for f in failed:
        print(f"  FAIL {f['char_id']}: {f['error']}", flush=True)


def stage_export_prompts(specs: list[CharacterSpec]) -> None:
    OUT_ROOT.mkdir(parents=True, exist_ok=True)
    out_md = OUT_ROOT / "PROMPTS_ALL_JAK1.md"

    cat_titles = [
        ("hero", "Heroes & Playable Forms (incl. Human Daxter)"),
        ("npc", "Sandover, Village 2, Village 3 & Citadel NPCs"),
        ("boss", "Jak 1 Bosses"),
        ("mob", "Jak 1 Lurkers, Enemies & Wildlife"),
    ]

    lines = [
        "# Jak 1 Complete Nano Banana Pro 3 Turnaround Prompt Pack",
        "",
        f"Total registered characters/NPCs/bosses/mobs: **{len(specs)}**",
        "",
        "## How to Run Any Character in Google AI Studio + Any Fresh Chat",
        "1. Open Google AI Studio -> **Nano Banana Pro 3** (`gemini-3-pro-image`, **4K**, **1:1**).",
        "2. Upload `TextureUpgradePack/Jak1/Characters_And_Mobs/<char_id>/02_ortho_turnaround_input.png`.",
        "3. Paste the character's prompt below and save the 4K result as `TextureUpgradePack/Jak1/Characters_And_Mobs/<char_id>/02_ortho_turnaround_nano.png` (or `.jpg`).",
        "4. Run (or ask any fresh Antigravity chat to run):",
        "   - `blender.exe --background --python-exit-code 1 --python tools/character_nano_pipeline.py -- --char <char_id> --stage project-hybrid`",
        "   - `python tools/character_nano_pipeline.py --char <char_id> --stage verify-glb`",
        "   - `blender.exe --background --python-exit-code 1 --python tools/character_nano_pipeline.py -- --char <char_id> --stage render-compare`",
        "   - Inspect `<char_id>_comparison.png`, then `python tools/character_nano_pipeline.py --char <char_id> --stage stage-assets` + wire in UE 5.9 (`tools/wire_hybrid_character_pbr_ue.py`).",
        "",
    ]

    for cat_key, cat_heading in cat_titles:
        group = [s for s in specs if s.category == cat_key]
        if not group:
            continue
        lines.append(f"---")
        lines.append(f"## {cat_heading} ({len(group)})")
        lines.append("")
        for sp in group:
            dirs = _char_dirs(sp)
            has_input = dirs["input_sheet"].is_file()
            has_nano = _resolve_nano_sheet(sp).is_file()
            status = "Projected/Ready" if dirs["preview_glb"].is_file() else ("Nano Ready" if has_nano else ("Input Ready" if has_input else "Pending Ortho"))
            lines.append(f"### `{sp.char_id}` — {sp.display_name} ({status})")
            lines.append(f"- **GLB:** `JakHybridUE/RawAssets/{sp.glb_rel}` -> UE `{char_ue_dest(sp)}`")
            lines.append(f"- **Upload:** `TextureUpgradePack/Jak1/Characters_And_Mobs/{sp.char_id}/02_ortho_turnaround_input.png`")
            lines.append(f"- **Save 4K As:** `TextureUpgradePack/Jak1/Characters_And_Mobs/{sp.char_id}/02_ortho_turnaround_nano.png`")
            lines.append("")
            lines.append("```text")
            lines.append(build_turnaround_prompt(sp))
            lines.append("```")
            lines.append("")

    out_md.write_text("\n".join(lines), encoding="utf-8")
    print(f"[export-prompts] Wrote {out_md} ({len(specs)} entries).", flush=True)


def main() -> None:
    raw_argv = sys.argv[sys.argv.index("--") + 1 :] if "--" in sys.argv else sys.argv[1:]
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--list", action="store_true", help="List supported characters and exit")
    ap.add_argument("--char", choices=sorted(CHARACTER_REGISTRY.keys()), default="daxter")
    ap.add_argument("--chars", default=None, help="Comma-separated character IDs for batch-ortho or batch-project")
    ap.add_argument("--category", choices=("all", "hero", "npc", "boss", "mob"), default="all")
    ap.add_argument("--skip-existing", action="store_true", help="For batch-ortho: skip entries that already have 02_ortho_turnaround_input.png")
    ap.add_argument(
        "--stage",
        choices=(
            "ortho-input",
            "batch-ortho",
            "batch-project",
            "export-prompts",
            "project-hybrid",
            "verify-glb",
            "render-compare",
            "stage-assets",
            "print-prompt",
        ),
    )
    ap.add_argument("--nano-turn", default=None)
    ap.add_argument("--atlas-size", type=int, default=4096, help="Output PBR atlas resolution (default: 4096)")
    ap.add_argument("--save-debug-aligned", action="store_true", help="Also write aligned_*.png debug images")
    args = ap.parse_args(raw_argv)

    if args.list:
        for cid, sp in CHARACTER_REGISTRY.items():
            exists = (RAW_DIR / sp.glb_rel).is_file()
            print(f"  {cid:22s} | {sp.category:4s} | {sp.display_name:28s} | glb={sp.glb_rel} (exists={exists})")
        return

    if not args.stage:
        ap.error("--stage is required unless --list is used.")

    if args.chars:
        wanted = [c.strip() for c in args.chars.split(",") if c.strip()]
        specs_filtered = [CHARACTER_REGISTRY[c] for c in wanted]
    else:
        specs_filtered = [
            sp for sp in CHARACTER_REGISTRY.values()
            if args.category == "all" or sp.category == args.category
        ]

    if args.stage == "batch-ortho":
        stage_batch_ortho(specs_filtered, skip_existing=args.skip_existing)
        return
    if args.stage == "batch-project":
        stage_batch_project(specs_filtered, atlas_size=args.atlas_size)
        return
    if args.stage == "export-prompts":
        stage_export_prompts(specs_filtered)
        return

    spec = CHARACTER_REGISTRY[args.char]

    if args.stage == "print-prompt":
        print(build_turnaround_prompt(spec))
    elif args.stage == "ortho-input":
        stage_ortho_input(spec)
    elif args.stage == "project-hybrid":
        nano_p = _resolve_nano_sheet(spec, args.nano_turn)
        stage_project_hybrid(spec, nano_p, atlas_size=args.atlas_size, save_debug_aligned=args.save_debug_aligned)
    elif args.stage == "verify-glb":
        stage_verify_glb(spec)
    elif args.stage == "render-compare":
        stage_render_compare(spec)
    elif args.stage == "stage-assets":
        stage_stage_assets(spec)


if __name__ == "__main__":
    main()
