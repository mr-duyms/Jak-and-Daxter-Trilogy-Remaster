"""Clean trilogy character model turnaround & Hybrid PBR pipeline for Jak II and Jak 3.

Supports:
  - Playable Jak & alternate Eco states:
      Jak II: `jakb`, `jakb-dark`, `jak-highres`, `jak-highres-prison`, `darkjak-highres`, `jakone-highres`
      Jak 3:  `jakb-c`, `jakb-c-dark`, `jakb-c-light`, `jakb-normal`, `jakc-highres`, `darkjak-highres`,
              `jakb-wings-wings`, `jakb-shield-shield`
  - Full main casts of Jak II (27 models) and Jak 3 (30 models), sourced directly from
    `opengoal/decompiler_out/jak{2,3}/levels/*/*-lod0.glb`.
  - Clean segment isolation (`hide_mats`) so Dark Jak horns are hidden on Normal/Light Jak
    turnarounds and shown on Dark Jak turnarounds, plus reversible `capture_pose` fixes.
  - Visual contact-sheet generator (`--stage contact-sheet`) + safety-sanitized prompt exporter
    (`PROMPTS_ALL_JAK2.md` / `PROMPTS_ALL_JAK3.md`) + `project-hybrid` / `verify-glb` / `stage-assets`.

Usage:
  python tools/trilogy_character_pipeline.py --game jak2 --list
  blender.exe --background --python-exit-code 1 --python tools/trilogy_character_pipeline.py -- --game jak2 --stage batch-ortho --skip-existing
  blender.exe --background --python-exit-code 1 --python tools/trilogy_character_pipeline.py -- --game jak3 --stage batch-ortho --skip-existing
  python tools/trilogy_character_pipeline.py --game jak2 --stage export-prompts
  python tools/trilogy_character_pipeline.py --game jak2 --stage contact-sheet
"""
from __future__ import annotations

import argparse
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

import character_nano_pipeline as cnp  # noqa: E402
from texture_pack_paths import JAK2_CHARS_DIR, JAK3_CHARS_DIR  # noqa: E402

try:
    import numpy as np
    import jak_nano_texture_pipeline as jp  # noqa: E402
except ImportError:
    np = None  # type: ignore[assignment]
    jp = None  # type: ignore[assignment]

try:
    from PIL import Image, ImageDraw
except ImportError:
    Image = None  # type: ignore[assignment]
    ImageDraw = None  # type: ignore[assignment]

DECOMP_ROOT = REPO_ROOT / "opengoal" / "decompiler_out"
RAW_DIR = REPO_ROOT / "JakHybridUE" / "RawAssets"
EYES_DIR = RAW_DIR / "Textures" / "Eyes"


@dataclass(frozen=True)
class TrilogyCharExtra:
    game: str
    model_key: str  # OpenGOAL MercActor name without -lod0
    hide_mats: tuple[str, ...] = ()
    hide_bones: tuple[str, ...] = ()
    hide_mat_bone_islands: tuple[tuple[str, tuple[str, ...]], ...] = ()
    eye_tex_right: str = ""
    eco_variant: str = "normal"  # normal | dark | light
    forward_override: tuple[float, float, float] | None = None


GAME_CFG = {
    "jak2": {
        "title": "Jak II",
        "out_root": JAK2_CHARS_DIR,
        "hybrid_raw": RAW_DIR / "Textures" / "CharacterHybrid_Jak2",
        "raw_sub": "Jak2/MercActors",
        "ue_root": "/Game/Jak2/MercActors",
        "prompts_md": "PROMPTS_ALL_JAK2.md",
        "sheet_prefix": "_ALL_JAK2",
    },
    "jak3": {
        "title": "Jak 3",
        "out_root": JAK3_CHARS_DIR,
        "hybrid_raw": RAW_DIR / "Textures" / "CharacterHybrid_Jak3",
        "raw_sub": "Jak3/MercActors",
        "ue_root": "/Game/Jak3/MercActors",
        "prompts_md": "PROMPTS_ALL_JAK3.md",
        "sheet_prefix": "_ALL_JAK3",
    },
}


def find_source_lod0(game: str, model_key: str) -> str:
    lvl_dir = DECOMP_ROOT / game / "levels"
    hits = sorted(
        lvl_dir.glob(f"*/{model_key}-lod0.glb"),
        key=lambda p: (0 if p.parent.name == "common" else 1, -p.stat().st_size, p.parent.name),
    )
    if hits:
        return hits[0].relative_to(REPO_ROOT).as_posix()
    return f"opengoal/decompiler_out/{game}/levels/common/{model_key}-lod0.glb"


def _spec(
    game: str,
    char_id: str,
    display_name: str,
    desc: str,
    *,
    model_key: str | None = None,
    category: str = "npc",
    eye_tex: str = "",
    eye_tex_right: str = "",
    hide_mats: tuple[str, ...] = (),
    hide_bones: tuple[str, ...] = (),
    hide_mat_bone_islands: tuple[tuple[str, tuple[str, ...]], ...] = (),
    eco_variant: str = "normal",
    forward_override: tuple[float, float, float] | None = None,
    capture_pose: dict | None = None,
    front_cam_dist: float = 3.6,
    closeup_z_frac: float = 0.24,
) -> tuple[cnp.CharacterSpec, TrilogyCharExtra]:
    mkey = model_key or char_id
    src_rel = find_source_lod0(game, mkey)
    cfg = GAME_CFG[game]
    # Note: glb_rel points to RAW_DIR/{raw_sub}/{char_id}.glb for staging, while _source_glb prefers REPO_ROOT/src_rel
    spec = cnp.CharacterSpec(
        char_id=char_id,
        display_name=display_name,
        glb_rel=f"{cfg['raw_sub']}/{char_id}.glb",
        eye_tex=eye_tex,
        uv_atlas_idx=1,
        category=category,
        ue_dest=f"{cfg['ue_root']}/{mkey}",
        tex_stem=f"T_{''.join(p.capitalize() for p in re.split(r'[^a-zA-Z0-9]+', char_id) if p)}_Hybrid",
        prompt_materials_desc=desc,
        capture_pose=capture_pose or {},
        front_cam_dist=front_cam_dist,
        closeup_z_frac=closeup_z_frac,
    )
    extra = TrilogyCharExtra(
        game=game,
        model_key=mkey,
        hide_mats=hide_mats,
        hide_bones=hide_bones,
        hide_mat_bone_islands=hide_mat_bone_islands,
        eye_tex_right=eye_tex_right,
        eco_variant=eco_variant,
        forward_override=forward_override,
    )
    # Attach exact decompiler source path via side-dict lookup
    SOURCE_GLB_BY_KEY[(game, char_id)] = REPO_ROOT / src_rel
    return spec, extra


SOURCE_GLB_BY_KEY: dict[tuple[str, str], Path] = {}


def build_registry(game: str) -> tuple[dict[str, cnp.CharacterSpec], dict[str, TrilogyCharExtra]]:
    specs: dict[str, cnp.CharacterSpec] = {}
    extras: dict[str, TrilogyCharExtra] = {}

    def add(pair: tuple[cnp.CharacterSpec, TrilogyCharExtra]) -> None:
        sp, ex = pair
        specs[sp.char_id] = sp
        extras[sp.char_id] = ex

    if game == "jak2":
        # Playable Jak II & Eco Forms
        add(_spec(
            "jak2", "jakb", "Jak (Standard Tunic)",
            "stylized fair skin, spiky blonde-to-green hair, high-collared slate-navy jacket sleeve and dark vest, faded indigo trousers, crimson fabric sash belt and scarf, worn brown leather boots and wrist straps, and crimson-lensed aviator goggles",
            model_key="jakb", category="hero", eye_tex="01_jak_eye.png", hide_mats=("horn",),
        ))
        add(_spec(
            "jak2", "jakb-dark", "Jak — Dark Form (Horned)",
            "pale spectral lavender-grey skin with faint glowing violet markings, frosted silver-white hair tips darkening to indigo at the roots, curved obsidian-violet brow horns, dark charcoal tunic and boots, crimson sash, and sharp dark clawed fingertips",
            model_key="jakb", category="hero", eye_tex="darkjak_eye.png", hide_mats=(), eco_variant="dark",
        ))
        add(_spec(
            "jak2", "jak-highres", "Jak (High-Res Cutscene)",
            "detailed stylized fair skin shading, layered blonde-to-green hair strands, stitched crimson-and-slate tunic panels, textured leather belt pouches and straps, metallic clips, and crimson goggle lenses",
            model_key="jak-highres", category="hero", eye_tex="01_jak_eye.png", hide_mats=("horn",),
        ))
        add(_spec(
            "jak2", "jak-highres-prison", "Jak (Prison Jumpsuit)",
            "weathered bearded face and jaw stubble shading, tousled blonde-green hair, heavy slate-grey sleeveless prisoner vest and ragged trousers, wrapped ankle bindings, and dark iron collar cuffs",
            model_key="jak-highres-prison", category="hero", eye_tex="01_jak_eye.png", hide_mats=("horn",),
        ))
        add(_spec(
            "jak2", "darkjak-highres", "Dark Jak (High-Res Form)",
            "pale lavender-grey skin with glowing violet energy veins, frosted white-tipped hair, obsidian brow horns, dark charcoal tattered tunic and sash, and glossy obsidian bracers",
            model_key="darkjak-highres", category="hero", eye_tex="darkjak_eye.png", hide_mats=(), eco_variant="dark",
        ))
        add(_spec(
            "jak2", "jakone-highres", "Young Jak (Classic Outfit)",
            "stylized fair skin, spiky blonde-green hair, crisp cobalt woven tunic with brown shoulder leather and metal buckles, cream trousers, amber boots and fingerless gloves, and red aviator goggles",
            model_key="jakone-highres", category="hero", eye_tex="01_jak_eye.png", hide_mats=("horn",),
        ))
        # Partners & Cast
        add(_spec(
            "jak2", "daxter", "Daxter (Gameplay)",
            "lush fiery orange-to-golden-yellow ottsel fur strands along head, ears, back, and tail, cream belly fur, crisp dark nose on the snout tip, and expressive fingerless paw hands",
            model_key="daxter", category="hero", eye_tex="02_daxter_eye.png", front_cam_dist=2.5,
        ))
        add(_spec(
            "jak2", "daxter-highres", "Daxter (High-Res Cutscene)",
            "detailed painterly fiery orange-to-gold ottsel fur tufts, soft cream chest fur, sculpted snout with glossy dark nose tip, ear shading, and sleek tail gradient",
            model_key="daxter-highres", category="hero", eye_tex="02_daxter_eye.png", front_cam_dist=2.5,
        ))
        add(_spec(
            "jak2", "keira-highres", "Keira (High-Res)",
            "stylized warm skin, sculpted teal-green hair with headband, cropped mechanic jacket, fitted trousers, stitched leather belt and sandals, and translucent brass goggles",
            model_key="keira-highres", category="npc", eye_tex="04_keira_eye.png",
            hide_mats=("torch", "keira-mask", "keira-maskbolt"),
            hide_bones=("maskstrap", "mask", "torch"),
            hide_mat_bone_islands=(
                ("keira-blackstrap", ("ltopstrap", "ltopstrap2", "rtopstrap", "rtopstrap2", "lbotstrap", "lbotstrap2", "rbotstrap", "rbotstrap2")),
            ),
        ))
        add(_spec(
            "jak2", "samos-highres", "Samos the Sage (High-Res)",
            "weathered bark-textured sage robes, leafy moss-green beard and brow hair, carved wooden sash accents, and weathered sage skin",
            model_key="samos-highres", category="npc", eye_tex="03_samos_eye.png",
            hide_mats=("samosbird",),
        ))
        add(_spec(
            "jak2", "youngsamos-highres", "Young Samos (Shadow)",
            "mossy green botanical tunic and hooded leaf cape, youthful stylized skin, knotted belt, and woven nature wraps",
            model_key="youngsamos-highres", category="npc", eye_tex="03_samos_eye.png",
        ))
        add(_spec(
            "jak2", "ashelin-highres", "Ashelin Praxis",
            "tanned skin shading, swept auburn-red bob hair, crimson-and-gold commander vest armor, fitted dark utility trousers, leather holster belt, and polished metal shoulder plates",
            model_key="ashelin-highres", category="npc", eye_tex="ashelin_eye.png", hide_mats=("gunbarrel",), hide_bones=("gun",),
        ))
        add(_spec(
            "jak2", "torn-highres", "Torn",
            "scarred fair skin, slicked dark ponytail, rugged olive-drab underground commander coat with metallic clasps, leather chest harness, utility boots, and dark trousers",
            model_key="torn-highres", category="npc", eye_tex="torn_eye.png", hide_mats=("gunbarrel",), hide_bones=("gun",),
        ))
        add(_spec(
            "jak2", "kor-highres", "Kor (Elder)",
            "deeply lined weathered elder skin, tall braided white beard and brows, patched brown hermit cloak, woven scarf, and carved wooden beads",
            model_key="kor-highres", category="npc", eye_tex="kor_eye.png",
        ))
        add(_spec(
            "jak2", "metalkor-highres", "Metal Kor (Insectoid Boss)",
            "iridescent chitinous violet-green insectoid carapace plates, segmented metallic insect limbs, glowing mandible detail, and armored abdomen rings",
            model_key="metalkor-highres", category="boss", eye_tex="",
        ))
        add(_spec(
            "jak2", "krew-highres", "Krew",
            "pale stylized skin, round shaded spectacles, tailored velvet crime-boss coat with gold filigree trim, plump collared vest, and hovering leather-cushioned chair shell",
            model_key="krew-highres", category="boss", eye_tex="krew_eye_left.png", eye_tex_right="krew_eye_right.png",
        ))
        add(_spec(
            "jak2", "baron-highres", "Baron Praxis",
            "scarred battle-hardened skin, angular beard, gleaming crimson-and-steel Baron fortress armor plating with gold trim, heavy mechanized prosthetic gauntlet, and tailored cape",
            model_key="baron-highres", category="boss", eye_tex="baron_eye.png", forward_override=(0.0, -1.0, 0.0),
        ))
        add(_spec(
            "jak2", "errol-highres", "Erol (Commander)",
            "sleek silver-and-crimson racer captain armor plates, sculpted white hair, visor helmet accents, and dark fitted flight suit",
            model_key="errol-highres", category="npc", eye_tex="errol_eye.png", hide_mats=("gunbarrel", "gunhandle"), hide_bones=("gun",),
        ))
        add(_spec(
            "jak2", "sig-highres", "Sig",
            "broad-shouldered dark-skinned wastelander hunter shading, spiked mohawk, heavy brass-and-leather utility vest, studded bracers, and rugged boots",
            model_key="sig-highres", category="npc", eye_tex="sig_eye.png", hide_mats=("sig-gun", "charhold"), hide_bones=("gun",),
        ))
        add(_spec(
            "jak2", "tess-highres", "Tess",
            "expressive stylized skin, voluminous copper-blonde curled hair, stylish cream-and-plum city blouse, pleated skirt, leather boots, and metallic accessories",
            model_key="tess-highres", category="npc", eye_tex="tess_eye.png",
        ))
        add(_spec(
            "jak2", "vin", "Vin",
            "nervous pale scientist shading, thick-rimmed optical glasses, messy dark hair, quilted orange-and-grey lab technician coat, utility pouch belt, and rubberized boots",
            model_key="vin", category="npc", eye_tex="", hide_mats=("gunbarrel", "gunhandle"), hide_bones=("gun",),
        ))
        add(_spec(
            "jak2", "brutter-highres", "Brutter (Lurker Leader)",
            "textured turquoise-purple scaly hide shading, heavy leather harness straps, bronze shoulder rings, tufted mane, and ragged cloth wraps",
            model_key="brutter-highres", category="npc", eye_tex="brutter_eye.png",
        ))
        add(_spec(
            "jak2", "onin-highres", "Onin",
            "ancient wrinkled fortune-teller skin, ornate ceremonial headdress with dangling amber beads, layered emerald-and-gold mystic robes, and embroidered sash",
            model_key="onin-highres", category="npc", eye_tex="onin_eye.png",
        ))
        add(_spec(
            "jak2", "pecker-highres", "Pecker",
            "vibrant tropical macaw plumage in scarlet red, cobalt blue, and golden yellow feathers, expressive white cheek patch, curved keratin beak, and clawed toes",
            model_key="pecker-highres", category="npc", eye_tex="pecker_eye.png",
        ))
        add(_spec(
            "jak2", "kid-highres", "The Kid",
            "youthful fair skin, neat brown hair, regal oversized emerald-and-gold royal jacket sleeve, brass buttons, and neat boots",
            model_key="kid-highres", category="npc", eye_tex="kid_eye.png",
        ))
        add(_spec(
            "jak2", "crocadog-highres", "Croca-Dog",
            "glossy emerald crocodile-puppy scales, cream underbelly scales, leather collar studs, and expressive snout nostrils",
            model_key="crocadog-highres", category="mob", eye_tex="crocadog_eye.png",
        ))
        add(_spec(
            "jak2", "crimson-guard-highres", "Crimson Guard Trooper",
            "glossy lacquered crimson-and-gunmetal plate armor with clean specular edge wear, dark tactical undersuit, and visor helmet",
            model_key="crimson-guard-highres", category="mob", eye_tex="",
            hide_mats=("guntube", "gunmetal", "gunbolt", "gunleather", "gunstrap", "gunhandle"),
            hide_bones=("gun",),
            forward_override=(0.0, -1.0, 0.0),
        ))
        add(_spec(
            "jak2", "mecha-daxter", "Mecha-Daxter Bot",
            "painted riveted orange-and-steel miniature mechanical toy casing with brushed copper joints and cartoon painted markings",
            model_key="mecha-daxter", category="mob", eye_tex="", front_cam_dist=2.4,
        ))
        # Jak II Metal Heads & Creatures (27)
        add(_spec("jak2", "grunt", "Metal Head Grunt", "armored bronze-brown chitinous carapace, spiky purple crest plates, glowing amber visor eyes, sinewy grey-olive skin, and dark metallic claws", model_key="grunt", category="mob"))
        add(_spec("jak2", "flitter", "Metal Head Flitter", "compact insectoid dark-violet chitin shell, translucent amber wing membranes, glowing yellow eyes, and articulated bronze-grey legs", model_key="flitter", category="mob"))
        add(_spec("jak2", "hopper", "Metal Head Hopper", "agile lime-olive armored hide, horned magenta-violet head crest, coiled muscular hind legs, and glowing amber eye lenses", model_key="hopper", category="mob"))
        add(_spec("jak2", "grenadier", "Metal Head Grenadier", "bulky slate-purple armored carapace, glowing lime-green dorsal sac, heavy clawed forearms, and riveted bronze skull plate", model_key="grenadier", category="mob"))
        add(_spec("jak2", "juicer", "Metal Head Juicer", "hunched dark-indigo armored torso, glowing translucent amber energy tank on back, pale fleshy ridges, and bronze limb guards", model_key="juicer", category="mob"))
        add(_spec("jak2", "mantis", "Metal Head Mantis", "sleek emerald-and-bronze segmented exoskeleton, curved iridescent scythe forearms, faceted golden eyes, and sharp dark chitin ridges", model_key="mantis", category="mob"))
        add(_spec("jak2", "centurion", "Metal Head Centurion", "heavy obsidian-and-violet plated armor torso, gilded spiked pauldrons, glowing emerald chest core, and scarred grey-green skin", model_key="centurion", category="mob"))
        add(_spec("jak2", "metalmonk", "Metal Head Monk", "tall gaunt plum-grey skeletal creature wearing tattered burgundy robes, glowing amber skull crest, and dark bronze shackles", model_key="metalmonk", category="mob"))
        add(_spec("jak2", "predator", "Metal Head Predator", "sinister charcoal-violet stealth carapace, elongated horned crest, glowing crimson eyes, and lean agile clawed limbs", model_key="predator", category="mob", hide_mats=("common-white",)))
        add(_spec("jak2", "amphibian", "Metal Head Amphibian", "slick teal-green amphibious scaly hide, webbed bronze-tipped claws, luminous yellow throat markings, and curved dorsal fins", model_key="amphibian", category="mob"))
        add(_spec("jak2", "fodder", "Metal Head Fodder", "small wiry dark-olive shelled creature, oversized crested skull plate, mottled amber spots, and clawed feet", model_key="fodder", category="mob"))
        add(_spec("jak2", "mammoth", "Metal Head Mammoth", "massive weathered charcoal-brown armored hide, curved bone-ivory tusks, thick bronze brow plates, and glowing amber eyes", model_key="mammoth", category="mob"))
        add(_spec("jak2", "rhino", "Wasteland Rhino Creature", "thick pebbled ochre-slate armored hide, heavy weathered ivory nose horn, dark leathery folds, and bronze ridge plates", model_key="rhino", category="mob"))
        add(_spec("jak2", "wasp", "Metal Head Wasp", "striped obsidian-and-amber armored thorax, iridescent translucent wings, sharp bronze stinger tail, and faceted glowing eyes", model_key="wasp", category="mob"))
        add(_spec("jak2", "flamer", "Hover Flamer Unit", "sleek hovering crimson-and-gunmetal mechanical chassis, glowing orange thermal vents, riveted steel hull, and dark glass optic", model_key="flamer", category="mob"))
        add(_spec("jak2", "hosehead", "Sewer Hosehead", "industrial dark-teal rubberized aquatic hide, coiled flexible breathing tubes, weathered brass collar, and glowing cyan eyes", model_key="hosehead", category="mob"))
        add(_spec("jak2", "centipede", "Underground Centipede", "glossy segmented chestnut-and-violet chitin armor rings, rows of nimble metallic legs, curved mandibles, and glowing amber eyes", model_key="centipede", category="mob"))
        add(_spec("jak2", "jellyfish", "Bioluminescent Jellyfish", "translucent electric-cyan and soft violet gelatinous bell dome, glowing bioluminescent ribs, and trailing luminous tendrils", model_key="jellyfish", category="mob"))
        add(_spec("jak2", "monster-frog", "Cavern Spined Frog", "mottled mossy-emerald warty amphibian skin, pale cream belly, bright amber dorsal spots, and glowing golden eyes", model_key="monster-frog", category="mob"))
        add(_spec("jak2", "flying-spider", "Nest Flying Spider", "glossy dark-plum armored abdomen, translucent veined membrane wings, metallic bronze legs, and cluster of glowing amber eyes", model_key="flying-spider", category="mob"))
        add(_spec("jak2", "tomb-baby-spider", "Tomb Spiderling", "compact dark-bronze chitin body, subtle dusty tan markings, spindly articulated legs, and bright amber eye beads", model_key="tomb-baby-spider", category="mob"))
        add(_spec("jak2", "tomb-beetle", "Tomb Scarab Beetle", "metallic iridescent emerald-gold domed shell, carved stone-dust edge wear, dark bronze legs, and glossy obsidian head", model_key="tomb-beetle", category="mob"))
        add(_spec("jak2", "tomb-boulder-spider", "Tomb Boulder Spider", "weathered sandstone-textured carapace disguised as ancient carved rock, dark crevices, and segmented amber-eyed legs", model_key="tomb-boulder-spider", category="mob"))
        add(_spec("jak2", "pegasus", "Forest Pegasus", "graceful pearlescent ivory-and-slate feathered wings, sleek cream equine coat, silver-blue mane, and warm amber hoof highlights", model_key="pegasus", category="mob"))
        add(_spec("jak2", "yakow", "Haven Yakow", "shaggy russet-brown tufted fur coat, thick curved bone horns, cream snout, and worn leather village harness", model_key="yakow", category="mob"))
        add(_spec("jak2", "babak", "Jungle Babak", "wiry olive-tan primitive creature with painted tribal markings, leather loin wraps, carved bone beads, and bright amber eyes", model_key="babak", category="mob"))
        add(_spec("jak2", "dig-balloon-lurker", "Dig Balloon Pilot", "weathered slate-green scaly creature in aviator leather goggles, stitched patched canvas vest, and brass buckle straps", model_key="dig-balloon-lurker", category="mob"))
        # Jak II Krimson Guard Units, Bots & Turrets (14)
        add(_spec("jak2", "crimson-guard-hover", "Crimson Guard Hover Trooper", "glossy crimson-and-gunmetal flying armor suit, sleek turbine jetpack with blue exhaust vents, and darkened visor helmet", model_key="crimson-guard-hover", category="mob"))
        add(_spec("jak2", "roboguard", "Krimson Roboguard", "heavy industrial brushed-steel and crimson painted combat android chassis, glowing amber optic band, and hydraulic joints", model_key="roboguard", category="mob"))
        add(_spec("jak2", "bombbot", "Krimson Bomb Bot", "spherical riveted charcoal-and-crimson mechanical walker, four sturdy articulated tripod legs, glowing red sensor beacon, and hazard stripes", model_key="bombbot", category="mob"))
        add(_spec("jak2", "spydroid", "Krimson Spydroid", "compact glossy red-and-silver four-legged reconnaissance drone, domed glass sensor lens, and brushed aluminum legs", model_key="spydroid", category="mob"))
        add(_spec("jak2", "spyder", "Industrial Spyder Bot", "angular weathered steel-and-ochre mechanical arachnid frame, glowing amber optical eye, and dark hydraulic struts", model_key="spyder", category="mob", hide_mats=("common-white",)))
        add(_spec("jak2", "ginsu", "Drill Platform Ginsu", "compact spinning crimson-and-steel rotary drone, brushed titanium blade fins, riveted hazard housing, and glowing amber core", model_key="ginsu", category="mob"))
        add(_spec("jak2", "rapid-gunner", "Ruins Rapid Mechanical Unit", "heavy weathered olive-iron tripod emplacement, riveted brass shield plates, coiled power cables, and glowing amber lens", model_key="rapid-gunner", category="mob"))
        add(_spec("jak2", "shield-gunner", "Shielded Trooper Unit", "lacquered crimson-and-steel armored frame carrying a tall translucent cyan energy barrier plate with brushed metal trim", model_key="shield-gunner", category="mob"))
        add(_spec("jak2", "fort-robotank", "Fortress Robotank", "heavy armored crimson-and-slate tracked mechanical vehicle, riveted steel hull plates, amber floodlights, and hazard markings", model_key="fort-robotank", category="mob"))
        add(_spec("jak2", "fort-turret", "Fortress Auto-Emplacement", "compact riveted dark-steel rotating housing, brushed brass collars, crimson painted stripe markings, and glowing red sensor lens", model_key="fort-turret", category="mob"))
        add(_spec("jak2", "sew-gunturret", "Sewer Auto-Emplacement", "weathered damp bronze-and-iron mechanical dome, oxidized verdigris patina, yellow hazard trim, and bright red optic light", model_key="sew-gunturret", category="mob"))
        add(_spec("jak2", "pal-gun-turret", "Palace Security Emplacement", "sleek ivory-and-crimson lacquered security dome, polished brass bezel trim, and glowing ruby sensor eye", model_key="pal-gun-turret", category="mob"))
        add(_spec("jak2", "cty-guard-turret", "City Security Emplacement", "cylindrical brushed-steel and crimson urban security tower, yellow warning bands, and glowing amber optic lens", model_key="cty-guard-turret", category="mob"))
        add(_spec("jak2", "gun-buoy", "Aquatic Security Buoy", "weathered painted orange-and-steel floating beacon hull, barnacle-flecked dark base, riveted metal dome, and glowing beacon light", model_key="gun-buoy", category="mob"))
        # Jak II Bosses (5)
        add(_spec("jak2", "baron-pod", "Baron Praxis Armored Pod", "heavy ornate crimson-and-gold imperial hover cockpit, riveted gunmetal stabilizer fins, glowing amber energy coils, and tinted glass canopy", model_key="baron-pod", category="boss"))
        add(_spec("jak2", "widow", "Tomb Spider Mech", "towering weathered crimson-and-brass arachnid mechanical walker, articulated dark-iron legs, glowing amber furnace core, and ornate imperial trim", model_key="widow", category="boss"))
        add(_spec("jak2", "squid", "Palace Squid Mech", "massive gilded bronze-and-crimson biomechanical octopus machine, flexible ribbed metallic tentacles, glowing cyan visor dome, and riveted plating", model_key="squid", category="boss", hide_mats=("common-white",)))
        add(_spec("jak2", "krew-clone", "Krew Hover Suit", "bulky glossy ivory-and-brass luxury hover apparatus, weathered crimson velvet cushions, pale stylized skin, and gleaming gold gauges", model_key="krew-clone", category="boss"))
        add(_spec("jak2", "drill-barons-ship", "Baron Drill Command Ship", "massive industrial crimson-and-gunmetal aerial dreadnought hull, glowing orange thruster turbines, riveted armor panels, and brass insignia", model_key="drill-barons-ship", category="boss"))
        # Jak II Haven Citizens & Rebels (4)
        add(_spec("jak2", "citizen-norm", "Haven City Citizen (Male)", "stylized warm fair skin, simple brown hair, fitted indigo-and-cream linen tunic, woven utility belt, and worn leather boots", model_key="citizen-norm", category="npc"))
        add(_spec("jak2", "citizen-chick", "Haven City Citizen (Female)", "stylized warm skin, neat chestnut bob hair, teal-and-cream pleated urban jacket, fitted trousers, and polished ankle boots", model_key="citizen-chick", category="npc"))
        add(_spec("jak2", "citizen-fat", "Haven City Merchant", "jovial ruddy stylized skin, thick rolled apron over cream shirt, weathered brown leather vest, and sturdy work boots", model_key="citizen-fat", category="npc"))
        add(_spec("jak2", "citizen-rebel", "Underground Rebel", "weathered stylized skin, olive-and-charcoal patched utility coat, crimson bandana scarf, leather satchel straps, and scuffed boots", model_key="citizen-rebel", category="npc"))
    else:
        # Playable Jak 3 & Dark/Light Eco Forms + Wings/Shield
        add(_spec(
            "jak3", "jakb-c", "Jak 3 (Desert Armor)",
            "stylized fair skin, spiky blonde-green hair strands, crimson-and-navy jacket, metallic bronze-gold chestplate and shoulder pauldron with dark leather straps, desert wraps, crimson scarf, and aviator goggles",
            model_key="jakb-c", category="hero", eye_tex="01_jak_eye.png", hide_mats=("horn",),
        ))
        add(_spec(
            "jak3", "jakb-c-dark", "Jak 3 — Dark Form (Horned)",
            "pale spectral lavender-grey skin with glowing violet energy markings, frosted white-tipped hair with deep purple roots, curved obsidian brow horns, dark charcoal desert armor and scarf, and dark clawed fingertips",
            model_key="jakb-c", category="hero", eye_tex="darkjak_eye.png", hide_mats=(), eco_variant="dark",
        ))
        add(_spec(
            "jak3", "jakb-c-light", "Jak 3 — Light Form (Radiant)",
            "luminous pearlescent ivory-white skin with subtle ice-cyan aura highlights, platinum-white spiky hair, radiant white-gold desert armor plates and glowing pale cyan scarf trim",
            model_key="jakb-c", category="hero", eye_tex="lightjak_eye.png", hide_mats=("horn",), eco_variant="light",
        ))
        add(_spec(
            "jak3", "jakb-normal", "Jak 3 (Classic Haven Tunic)",
            "stylized fair skin, spiky blonde-green hair, classic slate-blue tunic, crimson waist sash and scarf, leather boots, and crimson goggles",
            model_key="jakb-normal", category="hero", eye_tex="01_jak_eye.png", hide_mats=("horn",),
        ))
        add(_spec(
            "jak3", "jakc-highres", "Jak 3 (High-Res Cutscene)",
            "crisp stylized skin shading, detailed hair strands, sculpted bronze-gold desert armor plating, stitched crimson tunic, layered leather harness straps, and wrapped boots",
            model_key="jakc-highres", category="hero", eye_tex="01_jak_eye.png", hide_mats=("horn",),
        ))
        add(_spec(
            "jak3", "darkjak-highres", "Dark Jak 3 (High-Res Form)",
            "pale lavender-grey skin with glowing dark purple markings, frosted white hair tips, obsidian curved horns, darkened armor plating, and indigo tattered scarf",
            model_key="darkjak-highres", category="hero", eye_tex="darkjak_eye.png", hide_mats=(), eco_variant="dark",
        ))
        add(_spec(
            "jak3", "jakb-wings-wings", "Light Jak — Angelic Wings",
            "ethereal translucent pearl-white and soft sky-cyan feathered energy wings with fine luminous feather vane striations",
            model_key="jakb-wings-wings", category="hero", eye_tex="", eco_variant="light",
        ))
        add(_spec(
            "jak3", "jakb-shield-shield", "Light Jak — Crystal Energy Shield",
            "faceted iridescent crystal-white and pale ice-cyan geometric energy shield dome",
            model_key="jakb-shield-shield", category="hero", eye_tex="", eco_variant="light",
        ))
        # Partners & Jak 3 Cast
        add(_spec(
            "jak3", "daxter", "Daxter (Gameplay)",
            "lush fiery orange-to-golden-yellow ottsel fur strands along head, ears, back, and tail, cream belly fur, and dark nose tip on snout",
            model_key="daxter", category="hero", eye_tex="02_daxter_eye.png", front_cam_dist=2.5,
        ))
        add(_spec(
            "jak3", "daxter-highres", "Daxter (High-Res Cutscene)",
            "detailed painterly fiery orange-to-gold ottsel fur tufts, cream chest fur, sculpted snout with dark brown nose, and expressive ears",
            model_key="daxter-highres", category="hero", eye_tex="02_daxter_eye.png", front_cam_dist=2.5,
        ))
        add(_spec(
            "jak3", "king-highres", "King Damas",
            "rugged weathered desert ruler skin shading, silver-streaked beard and mane, heavy burnished gold-and-crimson wastelander armor plates, tattered royal cape, and studded leather gauntlets",
            model_key="king-highres", category="npc", eye_tex="king_eye.png",
        ))
        add(_spec(
            "jak3", "kleever-highres", "Kleiver",
            "heavy scarred olive-ochre wastelander muscle skin, desert mechanic goggles, stitched leather harness belts and heavy iron gauntlets",
            model_key="kleever-highres", category="npc", eye_tex="kleever_eye.png",
            hide_mats=("gunmetal", "klever-horn"),
            hide_bones=("gun",),
            forward_override=(0.0, -1.0, 0.0),
        ))
        add(_spec(
            "jak3", "seem-highres", "Seem",
            "pale stylized monk skin with subtle forehead markings, sculpted bronze-and-ivory ascetic robes, woven cord belt, and desert sandals",
            model_key="seem-highres", category="npc", eye_tex="seem_eye.png",
        ))
        add(_spec(
            "jak3", "veger-highres", "Count Veger",
            "aristocratic pale skin, combed silver hair, gleaming ivory-and-gold councilman robes with crimson trim and geometric brass filigree",
            model_key="veger-highres", category="boss", eye_tex="veger_eye.png",
            hide_mats=("veger-book", "veger-pages", "veger-endpaper", "veger-parchment", "veger-walkingstick", "veger-stickwrap"),
            hide_bones=("cane", "book_MAIN", "book_a", "book_b", "book_c", "book_d"),
        ))
        add(_spec(
            "jak3", "ottsel-veger", "Ottsel Veger",
            "pompous cream-and-plum-furred tiny ottsel creature wearing miniature aristocratic crimson velvet robes and gold trim",
            model_key="ottsel-veger", category="npc", eye_tex="veger_eye.png", front_cam_dist=2.5,
        ))
        add(_spec(
            "jak3", "errol-highres", "Cyber Errol",
            "sleek silver-and-crimson cybernetic commander armor plating, metallic visor, brushed steel mechanical limbs, and fitted flight suit",
            model_key="errol-highres", category="boss", eye_tex="errol_eye.png", hide_mats=("gunbarrel", "gunhandle"), hide_bones=("gun",),
        ))
        add(_spec(
            "jak3", "ashelin-highres", "Ashelin Praxis",
            "tanned skin, auburn-red bob hair, crimson-and-gold commander vest armor, utility trousers, leather belt, and polished metal shoulder guards",
            model_key="ashelin-highres", category="npc", eye_tex="ashelin_eye.png", hide_mats=("gunbarrel",), hide_bones=("gun",),
        ))
        add(_spec(
            "jak3", "keira-highres", "Keira (High-Res)",
            "warm stylized skin, teal-green hair with headband, crisp cropped mechanic jacket, fitted trousers, stitched leather sandals, and brass goggles",
            model_key="keira-highres", category="npc", eye_tex="04_keira_eye.png",
            hide_mats=("torch", "keira-mask", "keira-maskbolt"),
            hide_bones=("maskstrap", "mask", "torch"),
            hide_mat_bone_islands=(
                ("keira-blackstrap", ("ltopstrap", "ltopstrap2", "rtopstrap", "rtopstrap2", "lbotstrap", "lbotstrap2", "rbotstrap", "rbotstrap2")),
            ),
        ))
        add(_spec(
            "jak3", "samos-highres", "Samos the Sage (High-Res)",
            "weathered bark-textured sage robes, leafy moss-green beard and hair, carved wooden sash accents, and weathered skin",
            model_key="samos-highres", category="npc", eye_tex="03_samos_eye.png", hide_mats=("samosbird",),
        ))
        add(_spec(
            "jak3", "torn-highres", "Torn",
            "fair scarred skin, dark ponytail, rugged olive-drab commander coat with metal clasps, leather chest harness, and dark utility trousers",
            model_key="torn-highres", category="npc", eye_tex="torn_eye.png", hide_mats=("gunbarrel",), hide_bones=("gun",),
        ))
        add(_spec(
            "jak3", "sig-highres", "Sig",
            "broad-shouldered dark-skinned wastelander shading, mohawk, brass-and-leather utility vest, studded bracers, and rugged boots",
            model_key="sig-highres", category="npc", eye_tex="sig_eye.png", hide_mats=("sig-gun", "charhold"), hide_bones=("gun",),
        ))
        add(_spec(
            "jak3", "tess-highres", "Tess",
            "stylized fair skin, voluminous copper-blonde curled hair, stylish cream-and-plum blouse, pleated skirt, and polished leather boots",
            model_key="tess-highres", category="npc", eye_tex="tess_eye.png",
        ))
        add(_spec(
            "jak3", "pecker-highres", "Pecker",
            "vibrant tropical macaw plumage in scarlet red, cobalt blue, and golden yellow feathers, white cheek patch, and curved keratin beak",
            model_key="pecker-highres", category="npc", eye_tex="pecker_eye.png",
        ))
        add(_spec(
            "jak3", "onin-highres", "Onin",
            "ancient wrinkled skin, ornate mystic headdress with amber beads, and layered emerald-and-gold ceremonial robes",
            model_key="onin-highres", category="npc", eye_tex="onin_eye.png",
        ))
        add(_spec(
            "jak3", "brutter-highres", "Brutter",
            "textured turquoise-purple scaly hide shading, heavy leather harness straps, bronze rings, and woven cloth wraps",
            model_key="brutter-highres", category="npc", eye_tex="brutter_eye.png",
        ))
        add(_spec(
            "jak3", "kid-highres", "The Kid",
            "youthful fair skin, neat brown hair, ornate emerald-and-gold royal jacket sleeve, and polished boots",
            model_key="kid-highres", category="npc", eye_tex="kid_eye.png",
        ))
        add(_spec(
            "jak3", "jinx-highres", "Jinx",
            "grizzled fair skin with dark shade visor goggles, sleek midnight-blue mercenary vest, utility straps, and dark boots",
            model_key="jinx-highres", category="npc", eye_tex="jinx_eye.png",
        ))
        add(_spec(
            "jak3", "crimson-guard-highres", "Crimson Guard Trooper",
            "glossy lacquered crimson-and-gunmetal plate armor with clean specular edge wear and visor helmet",
            model_key="crimson-guard-highres", category="mob", eye_tex="",
            hide_mats=("guntube", "gunmetal", "gunbolt", "gunleather", "gunstrap", "gunhandle"),
            hide_bones=("gun",),
            forward_override=(0.0, -1.0, 0.0),
        ))
        add(_spec(
            "jak3", "red-crimson-guard-highres", "Death Bot Crimson Trooper",
            "heavy crimson-and-black cybernetic plate armor with glowing optic slit and riveted steel joints",
            model_key="red-crimson-guard-highres", category="mob", eye_tex="",
            hide_mats=("guntube", "gunmetal", "gunbolt", "gunleather", "gunstrap", "gunhandle"),
            hide_bones=("gun",),
            forward_override=(0.0, -1.0, 0.0),
        ))
        add(_spec(
            "jak3", "mecha-daxter", "Mecha-Daxter Bot",
            "painted riveted orange-and-steel miniature mechanical toy casing with brushed copper joints and cartoon painted markings",
            model_key="mecha-daxter", category="mob", eye_tex="", front_cam_dist=2.4,
        ))
        # Jak 3 Metal Heads, Dark Makers & Creatures (38)
        add(_spec("jak3", "grunt", "Metal Head Grunt", "armored bronze-brown chitinous carapace, spiky purple crest plates, glowing amber visor eyes, sinewy grey-olive skin, and dark metallic claws", model_key="grunt", category="mob"))
        add(_spec("jak3", "city-grunt", "Haven City Grunt", "battle-worn dark-violet armored chitin, dusty bronze shoulder ridges, glowing yellow eye slits, and heavy clawed gauntlets", model_key="city-grunt", category="mob"))
        add(_spec("jak3", "flitter", "Metal Head Flitter", "compact insectoid dark-violet chitin shell, translucent amber wing membranes, glowing yellow eyes, and articulated bronze-grey legs", model_key="flitter", category="mob"))
        add(_spec("jak3", "city-flitter", "Haven City Flitter", "dust-streaked violet carapace, iridescent bronze-edged wings, glowing amber optical beads, and dark hooked legs", model_key="city-flitter", category="mob"))
        add(_spec("jak3", "mantis", "Metal Head Mantis", "sleek emerald-and-bronze segmented exoskeleton, curved iridescent scythe forearms, faceted golden eyes, and sharp dark chitin ridges", model_key="mantis", category="mob"))
        add(_spec("jak3", "predator", "Metal Head Predator", "sinister charcoal-violet stealth carapace, elongated horned crest, glowing crimson eyes, and lean agile clawed limbs", model_key="predator", category="mob", hide_mats=("common-white",)))
        add(_spec("jak3", "mh-bat", "Metal Head Winged Bat", "leathery deep-plum wing membranes, bony bronze wing spars, spiked violet cranial crest, and glowing amber eyes", model_key="mh-bat", category="mob"))
        add(_spec("jak3", "mh-flyer", "Wasteland Flyer Creature", "broad mottled ochre-and-violet gliding wings, streamlined armored torso, curved beak plate, and luminous yellow eyes", model_key="mh-flyer", category="mob"))
        add(_spec("jak3", "mh-centipede", "Hive Centipede", "segmented glossy dark-purple and crimson chitin rings, nimble bronze underside legs, arched mandibles, and glowing amber eyes", model_key="mh-centipede", category="mob"))
        add(_spec("jak3", "dp-bipedal", "Ancient Sentinel Bipedal", "ornate dark-obsidian and burnished gold biomechanical armor, glowing cyan precursor runes, slender articulated legs, and angular crest", model_key="dp-bipedal", category="mob"))
        add(_spec("jak3", "dm-robot", "Dark Maker Mech", "sleek charcoal-purple and tarnished gold biomechanical plating, glowing violet energy vents, curved visor helm, and heavy gauntlets", model_key="dm-robot", category="mob"))
        add(_spec("jak3", "dm-mine-spider", "Dark Maker Mine Spider", "spherical dark-obsidian armored core, luminous magenta energy seam lines, four sleek gilded legs, and glowing optic eye", model_key="dm-mine-spider", category="mob"))
        add(_spec("jak3", "dm-urchin", "Dark Maker Spine Urchin", "faceted dark-violet metallic shell bristling with curved obsidian spines and pulsing neon magenta core crevices", model_key="dm-urchin", category="mob"))
        add(_spec("jak3", "neo-grenadier", "Neo-Metal Head Grenadier", "sleek indigo-and-crimson mutated carapace, glowing electric-magenta dorsal sac, heavy spiked arms, and gilded skull crest", model_key="neo-grenadier", category="mob"))
        add(_spec("jak3", "neo-juicer", "Neo-Metal Head Juicer", "armored obsidian-violet torso, translucent glowing cyan-magenta energy canister on back, and sharp crimson ridge spikes", model_key="neo-juicer", category="mob"))
        add(_spec("jak3", "neo-wasp", "Neo-Metal Head Wasp", "striped midnight-purple and neon-gold armored thorax, translucent violet wings, metallic stinger tail, and glowing eyes", model_key="neo-wasp", category="mob"))
        add(_spec("jak3", "neo-wasp-b", "Ancient Winged Wasp", "sleek dark-obsidian and antique-gold winged drone shell, glowing violet thruster seams, and slender articulated wings", model_key="neo-wasp-b", category="mob"))
        add(_spec("jak3", "neo-satellite", "Neo-Satellite Orb", "floating geometric dark-purple and brushed-gold concentric rings orbiting a glowing cyan-and-magenta energy core", model_key="neo-satellite", category="mob"))
        add(_spec("jak3", "flamer-lava", "Temple Lava Flamer", "heat-scorched obsidian-and-copper hovering chassis, glowing molten-orange grill vents, weathered bronze plates, and dark glass visor", model_key="flamer-lava", category="mob"))
        add(_spec("jak3", "monster-frog", "Mine Spined Frog", "mottled mossy-emerald warty amphibian skin, pale cream belly, bright amber dorsal spots, and glowing golden eyes", model_key="monster-frog", category="mob"))
        add(_spec("jak3", "sewer-frog", "Sewer Swamp Frog", "damp olive-and-teal slimy amphibian hide, weathered orange spot markings, wide webbed feet, and luminous amber eyes", model_key="sewer-frog", category="mob"))
        add(_spec("jak3", "spiky-frog", "Volcano Spiky Frog", "charred crimson-and-slate rough hide, sharp obsidian dorsal spikes, glowing amber belly seams, and bright golden eyes", model_key="spiky-frog", category="mob"))
        add(_spec("jak3", "tomb-baby-spider", "Temple Spiderling", "compact dark-bronze chitin body, subtle dusty tan markings, spindly articulated legs, and bright amber eye beads", model_key="tomb-baby-spider", category="mob"))
        add(_spec("jak3", "egg-spider", "Nest Egg Spider", "glossy amber-and-plum rounded abdomen, sturdy dark-bronze segmented legs, delicate cream spots, and glowing yellow eyes", model_key="egg-spider", category="mob"))
        add(_spec("jak3", "gekko", "Mine Cavern Gekko", "vibrant turquoise-and-ochre scaly lizard skin, padded climbing toes, curled spotted tail, and bright golden reptile eyes", model_key="gekko", category="mob"))
        add(_spec("jak3", "manta", "Subterranean Manta", "iridescent slate-blue and pearlescent ivory gliding skin, broad undulating wing fins, sleek tail ridge, and subtle glowing spots", model_key="manta", category="mob"))
        add(_spec("jak3", "rat", "Mine Tunnel Rat", "scruffy dusty-brown matted rodent fur, pale pink ears and tail, dark button eyes, and nimble clawed paws", model_key="rat", category="mob"))
        add(_spec("jak3", "saberfish", "Sewer Saberfish", "metallic silver-blue scaled aquatic body, razor-edged dorsal fins, ivory protruding lower fangs, and glowing amber eyes", model_key="saberfish", category="mob"))
        add(_spec("jak3", "needle-fish", "Sewer Needle Fish", "sleek iridescent teal-and-chrome narrow swimmer body, tapered metallic snout, fine translucent fins, and glowing cyan markings", model_key="needle-fish", category="mob"))
        add(_spec("jak3", "des-beast", "Wasteland Armored Beast", "massive sand-dusted slate-and-ochre scaled reptile hide, curved bone dorsal plates, leather harness straps, and fierce amber eyes", model_key="des-beast", category="mob"))
        add(_spec("jak3", "beast-rider", "Wasteland Beast Rider", "weathered tan desert rider robes, scarred bronze face mask, wrapped leather arm guards, and dusty ochre scarf", model_key="beast-rider", category="mob"))
        add(_spec("jak3", "kanga-lizard", "Spargus Kanga Lizard", "sun-bleached sandy-gold and terracotta scaly hide, powerful long hind legs, striped tail, and bright expressive amber eyes", model_key="kanga-lizard", category="mob"))
        add(_spec("jak3", "tizard", "Spargus Desert Tizard", "compact speckled ochre-and-olive desert reptile, smooth cream underside, bright turquoise throat pouch, and amber eyes", model_key="tizard", category="mob"))
        add(_spec("jak3", "flut-wild", "Wild Wasteland Flut", "vibrant cobalt-and-gold tropical flightless bird plumage, cream chest feathers, strong tan talons, and curved yellow beak", model_key="flut-wild", category="mob"))
        add(_spec("jak3", "flut-saddle", "Saddled Racing Flut", "cobalt-and-gold plumage fitted with stitched brown leather riding saddle, brass stirrup buckles, and crimson cloth trim", model_key="flut-saddle", category="mob"))
        add(_spec("jak3", "dogat", "Spargus Stray Dogat", "scruffy sandy-tan short fur coat, floppy patched ears, curled tail, worn leather collar, and warm expressive brown eyes", model_key="dogat", category="mob"))
        add(_spec("jak3", "cav-eco-lg", "Cavern Eco Creature", "crystalline deep-indigo rocky hide cracked with glowing turquoise energy veins, horned brow crest, and bright cyan eyes", model_key="cav-eco-lg", category="mob"))
        add(_spec("jak3", "marauder-male", "Desert Marauder", "sun-weathered olive skin, ragged rust-and-charcoal nomad rags, brass-studded leather pauldrons, desert goggles, and dust wraps", model_key="marauder-male", category="mob"))
        # Jak 3 KG Deathbots, Turrets & Cyber Units (16)
        add(_spec("jak3", "kg-grunt", "KG Deathbot Grunt", "angular lacquered crimson-and-gunmetal mechanical soldier chassis, glowing red visor slit, riveted shoulder shields, and steel joints", model_key="kg-grunt", category="mob"))
        add(_spec("jak3", "kg-hopper", "KG Deathbot Hopper", "agile brushed-steel and crimson mechanical quadruped, coiled hydraulic spring legs, glowing amber optic core, and caution stripes", model_key="kg-hopper", category="mob"))
        add(_spec("jak3", "kg-fighter", "KG Aerial Fighter", "sleek swept-wing crimson-and-charcoal metallic drone craft, glowing blue rear thrusters, riveted canopy glass, and hazard trim", model_key="kg-fighter", category="mob"))
        add(_spec("jak3", "kg-flying-turret", "KG Flying Security Drone", "compact hovering steel-and-crimson octagonal ring chassis, glowing red lens dome, brushed aluminum fins, and vent louvers", model_key="kg-flying-turret", category="mob"))
        add(_spec("jak3", "roboguard", "Factory Roboguard", "heavy industrial brushed-steel and crimson combat android chassis, glowing amber optic band, hydraulic forearms, and hazard stripes", model_key="roboguard", category="mob"))
        add(_spec("jak3", "roboguard-city", "Haven City Roboguard", "scuffed crimson-and-slate street patrol android frame, chipped enamel paint, glowing red sensor strip, and riveted chest plate", model_key="roboguard-city", category="mob"))
        add(_spec("jak3", "robo-hover", "KG Hover Robot", "sleek crimson-and-gunmetal hovering android torso, glowing cyan turbine ring beneath waist, articulated metal arms, and visor head", model_key="robo-hover", category="mob"))
        add(_spec("jak3", "missile-bot", "Factory Missile Bot", "bulky olive-and-crimson tracked launcher robot, hinged steel pod doors, yellow hazard striping, and glowing amber eye sensor", model_key="missile-bot", category="mob"))
        add(_spec("jak3", "bombbot", "KG Bomb Bot", "spherical riveted charcoal-and-crimson mechanical walker, four sturdy articulated tripod legs, glowing red sensor beacon, and hazard stripes", model_key="bombbot", category="mob"))
        add(_spec("jak3", "spyder", "KG Spyder Bot", "angular weathered steel-and-ochre mechanical arachnid frame, glowing amber optical eye, and dark hydraulic struts", model_key="spyder", category="mob"))
        add(_spec("jak3", "spydroid", "KG Spydroid", "compact glossy red-and-silver four-legged reconnaissance drone, domed glass sensor lens, and brushed aluminum legs", model_key="spydroid", category="mob"))
        add(_spec("jak3", "spydroid-orig", "Factory Spydroid Classic", "brushed titanium-and-crimson spherical patrol drone, segmented dark iron legs, and glowing amber sensor lens", model_key="spydroid-orig", category="mob"))
        add(_spec("jak3", "fac-robotank", "Factory Robotank", "heavy armored crimson-and-slate tracked mechanical vehicle, riveted steel hull plates, amber floodlights, and hazard markings", model_key="fac-robotank", category="mob"))
        add(_spec("jak3", "fac-gun-tower-turret", "Factory Tower Emplacement", "tall cylindrical gunmetal-and-crimson armored housing, bolted brass collar rings, yellow caution stripes, and glowing red lens", model_key="fac-gun-tower-turret", category="mob"))
        add(_spec("jak3", "sew-laser-guard", "Sewer Laser Drone", "sleek hovering brushed-iron and oxidized-bronze emitter frame, glowing cyan crystal lens ring, and worn steel fins", model_key="sew-laser-guard", category="mob"))
        add(_spec("jak3", "sew-laser-turret", "Sewer Laser Emplacement", "riveted damp bronze-and-steel rotating turret base, glowing emerald-cyan beam emitter core, and yellow hazard trim", model_key="sew-laser-turret", category="mob"))
        # Jak 3 Bosses (4)
        add(_spec("jak3", "prebot", "Precursor Defense Mech", "colossal ancient carved bronze-and-gold biomechanical titan, glowing turquoise energy conduits, weathered green patina, and ornate geometric plates", model_key="prebot", category="boss"))
        add(_spec("jak3", "terraformer", "Dark Maker Terraformer", "towering obsidian-and-crimson planetary walker hull, glowing violet furnace seams, tarnished gold armor ribs, and riveted dark iron struts", model_key="terraformer", category="boss"))
        add(_spec("jak3", "terraformer-head", "Terraformer Command Head", "angular dark-obsidian and gilded-bronze colossal head module, glowing magenta optic visor, notched crest fins, and energy vents", model_key="terraformer-head", category="boss"))
        add(_spec("jak3", "terraformer-drone", "Terraformer Escort Drone", "sleek dark-violet and gold floating geometric drone, glowing magenta stabilizer rings, and polished metallic armor shells", model_key="terraformer-drone", category="boss"))
        # Jak 3 Haven & Spargus Citizens (7)
        add(_spec("jak3", "wlander-male", "Spargus Wastelander (Male)", "sun-tanned stylized skin, weathered sand-and-rust desert tunic, layered leather chest straps, woven turban scarf, and dusty boots", model_key="wlander-male", category="npc"))
        add(_spec("jak3", "wlander-female", "Spargus Wastelander (Female)", "warm tanned stylized skin, tied dark hair, woven ochre-and-indigo desert wrap vest, leather sash belt, and laced sand boots", model_key="wlander-female", category="npc"))
        add(_spec("jak3", "wland-driver", "Wasteland Buggy Driver", "dusty leather aviator cap and brass goggles, weathered ochre canvas driving coat, padded gauntlets, and strapped boots", model_key="wland-driver", category="npc"))
        add(_spec("jak3", "wland-passenger", "Wasteland Passenger", "tanned stylized skin, flowing sand-colored linen cloak over leather jerkin, cord belt, and dusty desert boots", model_key="wland-passenger", category="npc"))
        add(_spec("jak3", "citizen-norm", "Haven City Citizen (Male)", "stylized warm fair skin, simple brown hair, fitted indigo-and-cream linen tunic, woven utility belt, and worn leather boots", model_key="citizen-norm", category="npc"))
        add(_spec("jak3", "citizen-chick", "Haven City Citizen (Female)", "stylized warm skin, neat chestnut bob hair, teal-and-cream pleated urban jacket, fitted trousers, and polished ankle boots", model_key="citizen-chick", category="npc"))
        add(_spec("jak3", "citizen-fat", "Haven City Merchant", "jovial ruddy stylized skin, thick rolled apron over cream shirt, weathered brown leather vest, and sturdy work boots", model_key="citizen-fat", category="npc"))

    return specs, extras


def _delete_hidden_mats_bmesh(obj, hide_mats: tuple[str, ...]) -> int:
    import bpy
    import bmesh

    if not hide_mats:
        return 0
    mesh = obj.data
    mat_names = [(m.name if m else "").lower() for m in mesh.materials]
    hide_indices = {i for i, mn in enumerate(mat_names) if any(h in mn for h in hide_mats)}
    if not hide_indices:
        return 0
    bpy.context.view_layer.objects.active = obj
    bpy.ops.object.mode_set(mode="EDIT")
    bm = bmesh.from_edit_mesh(mesh)
    bm.faces.ensure_lookup_table()
    to_del = [f for f in bm.faces if f.material_index in hide_indices]
    if to_del:
        bmesh.ops.delete(bm, geom=to_del, context="FACES")
    bmesh.update_edit_mesh(mesh)
    bpy.ops.object.mode_set(mode="OBJECT")
    bpy.context.view_layer.update()
    return len(to_del)


def _delete_hidden_bones_bmesh(obj, hide_bones: tuple[str, ...]) -> int:
    import bpy
    import bmesh

    if not hide_bones:
        return 0
    mesh = obj.data
    target_names = {b.lower() for b in hide_bones}
    vg_indices = {vg.index for vg in obj.vertex_groups if vg.name.lower() in target_names}
    if not vg_indices:
        return 0
    bad_verts = set()
    for v in mesh.vertices:
        best_g = -1
        best_w = 0.0
        for g in v.groups:
            if g.weight > best_w:
                best_w = g.weight
                best_g = g.group
        if best_g in vg_indices and best_w > 0.4:
            bad_verts.add(v.index)
    if not bad_verts:
        return 0
    bpy.context.view_layer.objects.active = obj
    bpy.ops.object.mode_set(mode="EDIT")
    bm = bmesh.from_edit_mesh(mesh)
    bm.faces.ensure_lookup_table()
    to_del = [f for f in bm.faces if any(v.index in bad_verts for v in f.verts)]
    if to_del:
        bmesh.ops.delete(bm, geom=to_del, context="FACES")
    bmesh.update_edit_mesh(mesh)
    bpy.ops.object.mode_set(mode="OBJECT")
    bpy.context.view_layer.update()
    return len(to_del)


def _delete_mat_bone_islands_bmesh(obj, rules: tuple[tuple[str, tuple[str, ...]], ...]) -> int:
    """Delete connected mesh islands on matching materials that touch any flagged bone (weight > 0.05)."""
    import bpy
    import bmesh

    if not rules:
        return 0
    mesh = obj.data
    mat_names = [(m.name if m else "").lower() for m in mesh.materials]
    vgs = {vg.name.lower(): vg.index for vg in obj.vertex_groups}

    total_deleted = 0
    for mat_sub, bone_names in rules:
        mat_sub_low = mat_sub.lower()
        mat_indices = {i for i, mn in enumerate(mat_names) if mat_sub_low in mn}
        vg_indices = {vgs[b.lower()] for b in bone_names if b.lower() in vgs}
        if not mat_indices or not vg_indices:
            continue

        flagged_verts = set()
        for v in mesh.vertices:
            if any(g.group in vg_indices and g.weight > 0.05 for g in v.groups):
                flagged_verts.add(v.index)
        if not flagged_verts:
            continue

        bpy.context.view_layer.objects.active = obj
        bpy.ops.object.mode_set(mode="EDIT")
        bm = bmesh.from_edit_mesh(mesh)
        bm.faces.ensure_lookup_table()
        bm.verts.ensure_lookup_table()
        mat_faces = {f.index for f in bm.faces if f.material_index in mat_indices}
        visited: set[int] = set()
        to_del = []
        for fi in mat_faces:
            if fi in visited:
                continue
            comp = []
            touches_flagged = False
            stack = [fi]
            visited.add(fi)
            while stack:
                cur = stack.pop()
                f = bm.faces[cur]
                comp.append(f)
                for v in f.verts:
                    if v.index in flagged_verts:
                        touches_flagged = True
                    for nf in v.link_faces:
                        if nf.index in mat_faces and nf.index not in visited:
                            visited.add(nf.index)
                            stack.append(nf.index)
            if touches_flagged:
                to_del.extend(comp)
        if to_del:
            bmesh.ops.delete(bm, geom=to_del, context="FACES")
            total_deleted += len(to_del)
        bmesh.update_edit_mesh(mesh)
        bpy.ops.object.mode_set(mode="OBJECT")
        bpy.context.view_layer.update()
    return total_deleted


def _apply_eco_variant_tint(mat, eco_variant: str, col_mean: float) -> None:
    """Shift emission shader palette via desaturation + tint so Dark Jak & Light Jak are unmistakable."""
    if eco_variant == "normal" or not mat or not mat.node_tree:
        return
    nt = mat.node_tree
    em = next((n for n in nt.nodes if n.type == "EMISSION"), None)
    out = next((n for n in nt.nodes if n.type == "OUTPUT_MATERIAL"), None)
    if em is None or out is None:
        return
    mlow = mat.name.lower()

    if eco_variant == "dark":
        if "horn" in mlow:
            nt.nodes.clear()
            out_n = nt.nodes.new("ShaderNodeOutputMaterial")
            cnp._apply_sculpted_tint_shader(nt, out_n, (0.28, 0.14, 0.48, 1.0), lo=0.25, hi=1.0)
            return
        sat = 0.18
        val = 0.88
        if any(k in mlow for k in ("face", "facert", "facelft", "finger", "forearm", "arm")):
            tint_rgb = (0.76, 0.62, 0.98, 1.0)  # spectral lavender-grey Dark Jak skin
            val = 1.05
        elif "hair" in mlow or "eyebrow" in mlow:
            tint_rgb = (1.10, 0.96, 1.25, 1.0)  # frosted white-violet Dark Jak hair
            val = 1.22
        elif "scarf" in mlow or "wraps" in mlow:
            tint_rgb = (0.68, 0.24, 1.00, 1.0)  # dark eco purple sash
            sat = 0.45
        else:
            tint_rgb = (0.42, 0.36, 0.58, 1.0)  # darkened indigo-charcoal outfit
            sat = 0.30
    elif eco_variant == "light":
        if "lightjak-wings" in mlow or "common-white" in mlow:
            nt.nodes.clear()
            out_n = nt.nodes.new("ShaderNodeOutputMaterial")
            cnp._apply_sculpted_tint_shader(nt, out_n, (0.78, 0.96, 1.0, 1.0), lo=0.52, hi=1.0)
            return
        sat = 0.10
        val = 1.48
        if any(k in mlow for k in ("face", "facert", "facelft", "finger", "forearm", "arm", "hair")):
            tint_rgb = (0.98, 1.12, 1.25, 1.0)  # luminous pearlescent white-ice skin/hair
            val = 1.65
        elif "armor" in mlow or "chestplate" in mlow or "shoulder" in mlow:
            tint_rgb = (1.22, 1.16, 0.88, 1.0)  # radiant celestial white-gold armor
            sat = 0.30
        else:
            tint_rgb = (0.82, 1.08, 1.22, 1.0)  # pale ice-cyan Light Jak tunic
            sat = 0.25
    else:
        return

    src_sock = em.inputs["Color"].links[0].from_socket if em.inputs["Color"].is_linked else None
    hsv = nt.nodes.new("ShaderNodeHueSaturation")
    hsv.inputs["Saturation"].default_value = sat
    hsv.inputs["Value"].default_value = val
    if src_sock is not None:
        nt.links.new(src_sock, hsv.inputs["Color"])
    else:
        hsv.inputs["Color"].default_value = em.inputs["Color"].default_value

    mix = nt.nodes.new("ShaderNodeMix")
    mix.data_type = "RGBA"
    mix.blend_type = "MULTIPLY"
    mix.inputs["Factor"].default_value = 0.92
    mix.inputs[7].default_value = tint_rgb
    nt.links.new(hsv.outputs["Color"], mix.inputs[6])
    nt.links.new(mix.outputs[2], em.inputs["Color"])


def _configure_game_context(game: str) -> tuple[dict[str, cnp.CharacterSpec], dict[str, TrilogyCharExtra]]:
    cfg = GAME_CFG[game]
    specs, extras = build_registry(game)
    cnp.OUT_ROOT = cfg["out_root"]
    cnp.HYBRID_RAW_DIR = cfg["hybrid_raw"]
    cnp.CHARACTER_REGISTRY = specs

    # Point cnp._source_glb to our decompiler GLBs when staged backup/RawAssets does not exist yet
    def _trilogy_source_glb(sp: cnp.CharacterSpec) -> Path:
        backup = cfg["out_root"] / sp.char_id / f"{sp.char_id}_orig_source.glb"
        if backup.is_file():
            return backup
        raw_p = RAW_DIR / sp.glb_rel
        if raw_p.is_file():
            return raw_p
        return SOURCE_GLB_BY_KEY[(game, sp.char_id)]

    cnp._source_glb = _trilogy_source_glb
    return specs, extras


def stage_ortho_trilogy(spec: cnp.CharacterSpec, extra: TrilogyCharExtra) -> list[dict]:
    """Wrap character_nano_pipeline.stage_ortho_input with hide_mats + Eco tint support."""
    import bpy
    from mathutils import Vector

    dirs = cnp._char_dirs(spec)
    dirs["base"].mkdir(parents=True, exist_ok=True)
    dirs["ortho"].mkdir(parents=True, exist_ok=True)

    src_glb = cnp._source_glb(spec)
    if not src_glb.is_file():
        raise FileNotFoundError(f"Missing GLB: {src_glb}")

    arm, char_obj = cnp._import_clean_char(src_glb)
    fwd_unposed, _c0, _bmin0, _bmax0, _span0 = cnp._detect_char_forward_and_bbox(char_obj)
    cnp._apply_capture_pose(arm, spec)
    deleted_shells = cnp._delete_shell_faces_bmesh(char_obj, spec)
    deleted_hidden = _delete_hidden_mats_bmesh(char_obj, extra.hide_mats)
    deleted_bones = _delete_hidden_bones_bmesh(char_obj, extra.hide_bones)
    deleted_islands = _delete_mat_bone_islands_bmesh(char_obj, extra.hide_mat_bone_islands)
    if deleted_shells or deleted_hidden or deleted_bones or deleted_islands:
        print(
            f"[{extra.game}:{spec.char_id}:ortho-input] Removed {deleted_shells} shells, "
            f"{deleted_hidden} mat faces, {deleted_bones} bone faces, {deleted_islands} island faces.",
            flush=True,
        )

    _fwd_posed, center, _bmin, _bmax, span = cnp._detect_char_forward_and_bbox(char_obj)
    fwd = Vector(extra.forward_override).normalized() if extra.forward_override else fwd_unposed
    has_col_attr, col_means = cnp._compute_mat_color_stats(char_obj.data)
    audit_list: list[dict] = []

    eye_tex_left_path = EYES_DIR / spec.eye_tex if spec.eye_tex else Path("")
    eye_tex_right_path = EYES_DIR / extra.eye_tex_right if extra.eye_tex_right else eye_tex_left_path
    for midx, mat in enumerate(char_obj.data.materials):
        if mat is None:
            continue
        orig_img = cnp._get_original_tex_from_mat(mat)
        if cnp._is_eye_mat(mat.name):
            chosen_eye_path = eye_tex_right_path if "right" in mat.name.lower() else eye_tex_left_path
            if chosen_eye_path.name and chosen_eye_path.is_file():
                cnp._apply_eye_shader(mat, chosen_eye_path, as_bsdf=False, fallback_img=orig_img)
            elif extra.eco_variant == "dark":
                nt = mat.node_tree
                nt.nodes.clear()
                out = nt.nodes.new("ShaderNodeOutputMaterial")
                em = nt.nodes.new("ShaderNodeEmission")
                em.inputs["Color"].default_value = (0.72, 0.22, 0.98, 1.0)
                em.inputs["Strength"].default_value = 1.25
                nt.links.new(em.outputs["Emission"], out.inputs["Surface"])
            elif extra.eco_variant == "light":
                nt = mat.node_tree
                nt.nodes.clear()
                out = nt.nodes.new("ShaderNodeOutputMaterial")
                em = nt.nodes.new("ShaderNodeEmission")
                em.inputs["Color"].default_value = (0.85, 0.98, 1.0, 1.0)
                em.inputs["Strength"].default_value = 1.25
                nt.links.new(em.outputs["Emission"], out.inputs["Surface"])
            else:
                cnp._apply_eye_shader(mat, chosen_eye_path, as_bsdf=False, fallback_img=orig_img)
            continue

        cnp._build_ortho_emission_shader(
            mat,
            orig_img,
            col_mean=col_means.get(midx, 0.5),
            has_col_attr=has_col_attr,
            spec=spec,
            audit_list=audit_list,
            allow_alpha=True,
        )
        _apply_eco_variant_tint(mat, extra.eco_variant, col_means.get(midx, 0.5))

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
        "game": extra.game,
        "char_id": spec.char_id,
        "model_key": extra.model_key,
        "eco_variant": extra.eco_variant,
        "forward": [float(fwd.x), float(fwd.y), float(fwd.z)],
        "bbox_center": [float(center.x), float(center.y), float(center.z)],
        "ortho_scale": ortho_scale,
        "mat_denom": mat_denom,
        "views": meta_views,
    }
    (dirs["ortho"] / "ortho_meta.json").write_text(json.dumps(meta, indent=2), encoding="utf-8")
    (dirs["ortho"] / "material_audit.json").write_text(json.dumps(audit_list, indent=2), encoding="utf-8")
    print(f"[{extra.game}:{spec.char_id}:ortho-input] Wrote {dirs['input_sheet']}.", flush=True)
    return audit_list


def pick_idle_action_name(char_id: str, action_names: list[str]) -> str | None:
    """Choose the cleanest neutral in-game idle/stand animation from embedded glTF actions."""
    if not action_names:
        return None
    bad_kw = (
        "die", "death", "knocked", "hit", "attack", "explode", "hurt", "fall",
        "stun", "victory", "celebrate", "look-left", "look-right", "to-", "mech-",
        "grab", "throw", "shoot", "jump", "hop", "charge", "run",
    )
    cid = char_id.lower()

    def _score(name: str):
        al = name.lower()
        exact = 1 if al in (f"{cid}-idle", f"{cid}-idle0", f"{cid}-idle-0", f"{cid}-{cid}-idle", "idle", "idle0") else 0
        has_bad = 1 if any(k in al for k in bad_kw) else 0
        ends_idle = 1 if (not has_bad and re.search(r"-(idle|idle0|idle1|stand|stance|hover|float|swim|fly|wait)$", al)) else 0
        has_idle = 1 if (not has_bad and any(k in al for k in ("idle", "stand", "stance", "hover", "patrol", "walk", "swim", "fly"))) else 0
        return (exact, ends_idle, has_idle, 1 - has_bad, -len(al))

    return sorted(action_names, key=_score, reverse=True)[0]


def stage_ortho_idle_trilogy(spec: cnp.CharacterSpec, extra: TrilogyCharExtra) -> tuple[str, int] | None:
    """Render optional neutral in-game idle-stance 2x2 ortho sheet + depth/matid maps into ortho_views_idle/."""
    import bpy
    from mathutils import Vector

    dirs = cnp._char_dirs(spec)
    idle_dir = dirs["base"] / "ortho_views_idle"
    idle_sheet = dirs["base"] / "03_ortho_idle_stance_input.png"
    dirs["base"].mkdir(parents=True, exist_ok=True)
    idle_dir.mkdir(parents=True, exist_ok=True)

    src_glb = cnp._source_glb(spec)
    if not src_glb.is_file():
        raise FileNotFoundError(f"Missing GLB: {src_glb}")

    arm, char_obj = cnp._import_clean_char(src_glb, keep_actions=True)
    action_names = [a.name for a in bpy.data.actions]
    picked = pick_idle_action_name(spec.char_id, action_names)
    if not picked or arm is None:
        print(f"[{extra.game}:{spec.char_id}:ortho-idle] SKIP (no embedded animations)", flush=True)
        return None

    fwd_unposed, _c0, _bmin0, _bmax0, _span0 = cnp._detect_char_forward_and_bbox(char_obj)
    act_name, frame_num = cnp._apply_idle_action(arm, picked)
    deleted_shells = cnp._delete_shell_faces_bmesh(char_obj, spec)
    deleted_hidden = _delete_hidden_mats_bmesh(char_obj, extra.hide_mats)
    deleted_bones = _delete_hidden_bones_bmesh(char_obj, extra.hide_bones)
    deleted_islands = _delete_mat_bone_islands_bmesh(char_obj, extra.hide_mat_bone_islands)
    if deleted_shells or deleted_hidden or deleted_bones or deleted_islands:
        print(
            f"[{extra.game}:{spec.char_id}:ortho-idle] Removed {deleted_shells} shells, "
            f"{deleted_hidden} mat faces, {deleted_bones} bone faces, {deleted_islands} island faces.",
            flush=True,
        )

    _fwd_posed, center, bmin, bmax, span = cnp._detect_char_forward_and_bbox(char_obj)
    fwd = Vector(extra.forward_override).normalized() if extra.forward_override else fwd_unposed
    has_col_attr, col_means = cnp._compute_mat_color_stats(char_obj.data)
    audit_list: list[dict] = []

    eye_tex_left_path = EYES_DIR / spec.eye_tex if spec.eye_tex else Path("")
    eye_tex_right_path = EYES_DIR / extra.eye_tex_right if extra.eye_tex_right else eye_tex_left_path
    for midx, mat in enumerate(char_obj.data.materials):
        if mat is None:
            continue
        orig_img = cnp._get_original_tex_from_mat(mat)
        if cnp._is_eye_mat(mat.name):
            chosen_eye_path = eye_tex_right_path if "right" in mat.name.lower() else eye_tex_left_path
            if chosen_eye_path.name and chosen_eye_path.is_file():
                cnp._apply_eye_shader(mat, chosen_eye_path, as_bsdf=False, fallback_img=orig_img)
            else:
                cnp._apply_eye_shader(mat, chosen_eye_path, as_bsdf=False, fallback_img=orig_img)
            continue

        cnp._build_ortho_emission_shader(
            mat,
            orig_img,
            col_mean=col_means.get(midx, 0.5),
            has_col_attr=has_col_attr,
            spec=spec,
            audit_list=audit_list,
            allow_alpha=True,
        )
        _apply_eco_variant_tint(mat, extra.eco_variant, col_means.get(midx, 0.5))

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

        raw_rgba_p = idle_dir / f"_raw_{vname}.png"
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

        jp._save_numpy_as_png_blender((fg.astype(np.uint8) * 255), idle_dir / f"mask_{vname}.png", is_rgba=False)
        jp._save_numpy_as_png_blender(comp_u8, idle_dir / f"view_{vname}.png", is_rgba=False)

        meta_views[vname] = {
            "cam_pos": [float(cpos.x), float(cpos.y), float(cpos.z)],
            "cam_fwd": [float(cfwd.x), float(cfwd.y), float(cfwd.z)],
            "cam_right": [float(cright.x), float(cright.y), float(cright.z)],
            "cam_up": [float(cup.x), float(cup.y), float(cup.z)],
            "ortho_scale": ortho_scale,
            "res": res,
            "fg_bbox": fg_bbox,
        }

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
        scene.render.filepath = str(idle_dir / f"matid_{vname}.exr")
        bpy.ops.render.render(write_still=True)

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
        scene.render.filepath = str(idle_dir / f"depth_{vname}.exr")
        bpy.ops.render.render(write_still=True)

    grid = np.zeros((res * 2, res * 2, 3), dtype=np.uint8)
    grid[0:res, 0:res] = quad_imgs["front"]
    grid[0:res, res : 2 * res] = quad_imgs["back"]
    grid[res : 2 * res, 0:res] = quad_imgs["left"]
    grid[res : 2 * res, res : 2 * res] = quad_imgs["right"]
    jp._save_numpy_as_png_blender(grid, idle_sheet, is_rgba=False)

    meta = {
        "game": extra.game,
        "char_id": spec.char_id,
        "model_key": extra.model_key,
        "eco_variant": extra.eco_variant,
        "pose_mode": "idle_anim",
        "idle_action": act_name,
        "idle_frame": frame_num,
        "forward": [float(fwd.x), float(fwd.y), float(fwd.z)],
        "bbox_min": [float(bmin.x), float(bmin.y), float(bmin.z)],
        "bbox_max": [float(bmax.x), float(bmax.y), float(bmax.z)],
        "bbox_center": [float(center.x), float(center.y), float(center.z)],
        "ortho_scale": ortho_scale,
        "mat_denom": mat_denom,
        "views": meta_views,
    }
    (idle_dir / "ortho_meta.json").write_text(json.dumps(meta, indent=2), encoding="utf-8")
    (idle_dir / "material_audit.json").write_text(json.dumps(audit_list, indent=2), encoding="utf-8")
    print(f"[{extra.game}:{spec.char_id}:ortho-idle] Wrote {idle_sheet} (action={act_name}@{frame_num}).", flush=True)
    return act_name, frame_num


def export_prompts_trilogy(game: str, specs: list[cnp.CharacterSpec], extras: dict[str, TrilogyCharExtra]) -> Path:
    cfg = GAME_CFG[game]
    out_root = cfg["out_root"]
    out_root.mkdir(parents=True, exist_ok=True)
    out_md = out_root / cfg["prompts_md"]

    cat_titles = [
        ("hero", f"{cfg['title']} Heroes & Alternate Eco Forms (incl. Dark / Light States)"),
        ("npc", f"{cfg['title']} Main Cast & Allies"),
        ("boss", f"{cfg['title']} Antagonists & Bosses"),
        ("mob", f"{cfg['title']} Guards & Creatures"),
    ]

    rel_root = out_root.relative_to(REPO_ROOT).as_posix()
    lines = [
        f"# {cfg['title']} Complete Nano Banana Pro 3 Turnaround Prompt Pack",
        "",
        f"Total registered characters & alternate Eco forms: **{len(specs)}**",
        "",
        "## How to Run Any Character in Google AI Studio + Any Chat",
        "1. Open Google AI Studio -> **Nano Banana Pro 3** (`gemini-3-pro-image`, **4K**, **1:1**).",
        f"2. Upload `{rel_root}/<char_id>/02_ortho_turnaround_input.png` (or optional in-game idle stance `03_ortho_idle_stance_input.png` if the bind pose looks awkward).",
        f"3. Paste the prompt below and save the 4K result as `{rel_root}/<char_id>/02_ortho_turnaround_nano.png` (or `03_ortho_idle_stance_nano.png` when using the idle stance sheet).",
        "4. Run (or ask any Antigravity chat to run):",
        f"   - `blender.exe --background --python-exit-code 1 --python tools/trilogy_character_pipeline.py -- --game {game} --char <char_id> --stage project-hybrid`",
        f"   - `python tools/trilogy_character_pipeline.py --game {game} --char <char_id> --stage verify-glb`",
        f"   - `blender.exe --background --python-exit-code 1 --python tools/trilogy_character_pipeline.py -- --game {game} --char <char_id> --stage render-compare`",
        f"   - `python tools/trilogy_character_pipeline.py --game {game} --char <char_id> --stage stage-assets` -> wire live in UE 5.9 via `tools/wire_hybrid_character_pbr_ue.py`.",
        "",
    ]

    for cat_key, cat_heading in cat_titles:
        group = [s for s in specs if s.category == cat_key]
        if not group:
            continue
        lines.append("---")
        lines.append(f"## {cat_heading} ({len(group)})")
        lines.append("")
        for sp in group:
            ex = extras[sp.char_id]
            dirs = cnp._char_dirs(sp)
            has_input = dirs["input_sheet"].is_file()
            has_nano = cnp._resolve_nano_sheet(sp).is_file()
            status = "Projected/Ready" if dirs["preview_glb"].is_file() else ("Nano Ready" if has_nano else ("Input Ready" if has_input else "Pending Ortho"))
            lines.append(f"### `{sp.char_id}` — {sp.display_name} ({status})")
            lines.append(f"- **Model Key:** `{ex.model_key}` (`eco={ex.eco_variant}`) -> UE `{sp.ue_dest}`")
            lines.append(f"- **Upload:** `{rel_root}/{sp.char_id}/02_ortho_turnaround_input.png`")
            lines.append(f"- **Save 4K As:** `{rel_root}/{sp.char_id}/02_ortho_turnaround_nano.png`")
            if (dirs["base"] / "03_ortho_idle_stance_input.png").is_file():
                lines.append(
                    f"- **Optional In-Game Idle Stance:** `{rel_root}/{sp.char_id}/03_ortho_idle_stance_input.png` "
                    f"(save upgrade as `03_ortho_idle_stance_nano.png`)"
                )
            lines.append("")
            lines.append("```text")
            lines.append(cnp.build_turnaround_prompt(sp))
            lines.append("```")
            lines.append("")

    content = "\n".join(lines)
    out_md.write_text(content, encoding="utf-8")

    # Safety-filter self check on prompt blocks only
    blocks = re.findall(r"```text\n(.*?)```", content, flags=re.S)
    banned = ("jak", "daxter", "lurker", "kill", "weapon", "gun", "blood", "death", "murder", "shoot", "corrupt", "monster")
    hits = []
    for idx, blk in enumerate(blocks):
        low = blk.lower()
        for bw in banned:
            if re.search(rf"\b{re.escape(bw)}\b", low):
                hits.append((specs[idx].char_id, bw))
    print(f"[export-prompts:{game}] Wrote {out_md} ({len(blocks)} blocks, CODE_BLOCK_TRIGGER_HITS={len(hits)})", flush=True)
    if hits:
        for cid, bw in hits:
            print(f"  TRIGGER_HIT: {cid} -> {bw}", flush=True)
    return out_md


def build_contact_sheets(
    game: str,
    specs: list[cnp.CharacterSpec],
    *,
    input_filename: str = "02_ortho_turnaround_input.png",
    infix: str = "",
) -> list[Path]:
    """Composite crisp 4-column visual contact sheets (Part A / Part B <= 16 tiles each) for inspection."""
    cfg = GAME_CFG[game]
    out_root = cfg["out_root"]
    tiles: list[tuple[str, Path]] = []
    for sp in specs:
        p = out_root / sp.char_id / input_filename
        if p.is_file():
            tiles.append((f"{sp.char_id}", p))

    written: list[Path] = []
    chunk_size = 16
    for part_idx in range(0, max(1, len(tiles)), chunk_size):
        chunk = tiles[part_idx : part_idx + chunk_size]
        if not chunk:
            continue
        suffix = "" if len(tiles) <= chunk_size else f"_PART{chr(ord('A') + part_idx // chunk_size)}"
        sheet_path = out_root / f"{cfg['sheet_prefix']}{infix}_CONTACT_SHEET{suffix}.png"
        cols = 4
        rows = (len(chunk) + cols - 1) // cols
        cell = 480
        pad = 28
        canvas = Image.new("RGB", (cols * cell, rows * (cell + pad)), (48, 48, 52))
        draw = ImageDraw.Draw(canvas)
        for i, (label, img_p) in enumerate(chunk):
            r, c = divmod(i, cols)
            x0, y0 = c * cell, r * (cell + pad)
            with Image.open(img_p) as im:
                thumb = im.convert("RGB").resize((cell - 8, cell - 8), Image.Resampling.LANCZOS)
            canvas.paste(thumb, (x0 + 4, y0 + pad))
            draw.rectangle([x0, y0, x0 + cell - 1, y0 + pad - 1], fill=(32, 34, 40))
            draw.text((x0 + 10, y0 + 7), label, fill=(245, 225, 130))
        canvas.save(sheet_path)
        written.append(sheet_path)
        print(f"[contact-sheet:{game}{infix.lower()}] Wrote {sheet_path} ({len(chunk)} tiles)", flush=True)
    return written


def main() -> int:
    raw_argv = sys.argv[sys.argv.index("--") + 1 :] if "--" in sys.argv else sys.argv[1:]
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--game", choices=("jak2", "jak3"), required=True)
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--char", default=None)
    ap.add_argument("--chars", default=None)
    ap.add_argument("--skip-existing", action="store_true")
    ap.add_argument(
        "--stage",
        choices=(
            "ortho-input",
            "ortho-idle",
            "batch-ortho",
            "batch-ortho-idle",
            "batch-project",
            "export-prompts",
            "contact-sheet",
            "contact-sheet-idle",
            "project-hybrid",
            "verify-glb",
            "render-compare",
            "stage-assets",
            "print-prompt",
        ),
    )
    ap.add_argument("--nano-turn", default=None)
    ap.add_argument("--use-idle-pose", action="store_true")
    args = ap.parse_args(raw_argv)

    specs, extras = _configure_game_context(args.game)
    if args.list:
        for cid, sp in specs.items():
            src = SOURCE_GLB_BY_KEY[(args.game, cid)]
            print(f"  {cid:26s} | {sp.category:4s} | eco={extras[cid].eco_variant:6s} | exists={src.is_file()} | {src.relative_to(REPO_ROOT).as_posix()}")
        return 0

    if not args.stage:
        ap.error("--stage is required unless --list is used.")

    if args.chars:
        wanted = [c.strip() for c in args.chars.split(",") if c.strip()]
        specs_filtered = [specs[c] for c in wanted]
    else:
        specs_filtered = list(specs.values())

    if args.stage == "export-prompts":
        export_prompts_trilogy(args.game, specs_filtered, extras)
        return 0

    if args.stage == "contact-sheet":
        build_contact_sheets(args.game, specs_filtered)
        return 0

    if args.stage == "contact-sheet-idle":
        build_contact_sheets(
            args.game,
            specs_filtered,
            input_filename="03_ortho_idle_stance_input.png",
            infix="_IDLE_STANCE",
        )
        return 0

    if args.stage == "batch-ortho-idle":
        target_specs = (
            specs_filtered
            if args.chars
            else [
                s for s in specs_filtered
                if s.category in ("mob", "boss") or s.char_id.startswith(("citizen-", "wland"))
            ]
        )
        ok, skipped, no_anim, failed = [], [], [], []
        for idx, sp in enumerate(target_specs, 1):
            dirs = cnp._char_dirs(sp)
            idle_sheet = dirs["base"] / "03_ortho_idle_stance_input.png"
            idle_meta = dirs["base"] / "ortho_views_idle" / "ortho_meta.json"
            if args.skip_existing and idle_sheet.is_file() and idle_meta.is_file():
                skipped.append(sp.char_id)
                print(f"[{args.game} {idx}/{len(target_specs)}] SKIP {sp.char_id}", flush=True)
                continue
            print(f"[{args.game} {idx}/{len(target_specs)}] START IDLE {sp.char_id}", flush=True)
            try:
                res = stage_ortho_idle_trilogy(sp, extras[sp.char_id])
                if res is None:
                    no_anim.append(sp.char_id)
                else:
                    ok.append(sp.char_id)
            except Exception as exc:
                failed.append((sp.char_id, str(exc)))
                print(f"[{args.game} {idx}/{len(target_specs)}] FAILED IDLE {sp.char_id}: {exc}", flush=True)
        print(
            f"[{args.game}:batch-ortho-idle] DONE ok={len(ok)} skipped={len(skipped)} "
            f"no_anim={len(no_anim)} failed={len(failed)}",
            flush=True,
        )
        for cid, err in failed:
            print(f"  FAIL {cid}: {err}", flush=True)
        return 1 if failed else 0

    if args.stage == "batch-ortho":
        ok, skipped, failed = [], [], []
        for idx, sp in enumerate(specs_filtered, 1):
            dirs = cnp._char_dirs(sp)
            if args.skip_existing and dirs["input_sheet"].is_file() and (dirs["ortho"] / "ortho_meta.json").is_file():
                skipped.append(sp.char_id)
                print(f"[{args.game} {idx}/{len(specs_filtered)}] SKIP {sp.char_id}", flush=True)
                continue
            print(f"[{args.game} {idx}/{len(specs_filtered)}] START {sp.char_id}", flush=True)
            try:
                stage_ortho_trilogy(sp, extras[sp.char_id])
                ok.append(sp.char_id)
            except Exception as exc:
                failed.append((sp.char_id, str(exc)))
                print(f"[{args.game} {idx}/{len(specs_filtered)}] FAILED {sp.char_id}: {exc}", flush=True)
        print(f"[{args.game}:batch-ortho] DONE ok={len(ok)} skipped={len(skipped)} failed={len(failed)}", flush=True)
        for cid, err in failed:
            print(f"  FAIL {cid}: {err}", flush=True)
        return 1 if failed else 0

    if args.stage == "batch-project":
        cnp.stage_batch_project(specs_filtered)
        return 0

    if not args.char or args.char not in specs:
        ap.error(f"Unknown or missing --char for --game {args.game}: {args.char}")
    spec = specs[args.char]
    extra = extras[args.char]

    if args.stage == "print-prompt":
        print(cnp.build_turnaround_prompt(spec))
    elif args.stage == "ortho-input":
        stage_ortho_trilogy(spec, extra)
    elif args.stage == "ortho-idle":
        stage_ortho_idle_trilogy(spec, extra)
    elif args.stage == "project-hybrid":
        nano_p = cnp._resolve_nano_sheet(spec, args.nano_turn)
        cnp.stage_project_hybrid(spec, nano_p, use_idle_pose=args.use_idle_pose)
    elif args.stage == "verify-glb":
        cnp.stage_verify_glb(spec)
    elif args.stage == "render-compare":
        cnp.stage_render_compare(spec)
    elif args.stage == "stage-assets":
        cnp.stage_stage_assets(spec)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
