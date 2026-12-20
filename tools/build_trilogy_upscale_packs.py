"""Build zero-duplicate AI upscale texture packs for Jak II and Jak 3.

Extracts every world surface PNG directly from `opengoal/decompiler_out/jak{2,3}/levels/*/*-background.glb`,
separates PS2 envmap shininess masks and tiny utility textures, performs 3-tier deduplication:
  1. Cross-game against Jak 1 (`Textures_For_AI_Upscale/` active + upscaled originals) and (for Jak 3) Jak 2
  2. Within-game exact file MD5 and decoded RGBA pixel-byte MD5
  3. Within-game PS2 CLUT palette-reindexed / renamed visual duplicates (`16x16` RGB MAD <= threshold)
Organizes unique canonical textures cleanly into `Textures_For_AI_Upscale_Jak2/` and
`Textures_For_AI_Upscale_Jak3/` matching Jak 1's folder layout, writes `texture_manifest.csv` and
`README.md`, and runs a strict zero-duplicate assertion pass at the end.
"""
from __future__ import annotations

import argparse
import base64
import csv
import hashlib
import io
import json
import os
import re
import shutil
import struct
import time
from collections import defaultdict
from dataclasses import dataclass
from pathlib import Path

import numpy as np
from PIL import Image

REPO_ROOT = Path(__file__).resolve().parents[1]
TOOLS_DIR = REPO_ROOT / "tools"
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))
from texture_pack_paths import (
    JAK1_WORLD_DIR,
    JAK2_WORLD_DIR,
    JAK3_WORLD_DIR,
    JAKX_WORLD_DIR,
)

JAK1_AI_DIR = JAK1_WORLD_DIR
DECOMP_DIR = REPO_ROOT / "opengoal" / "decompiler_out"

JAK2_OUT_DIR = JAK2_WORLD_DIR
JAK3_OUT_DIR = JAK3_WORLD_DIR
JAKX_OUT_DIR = JAKX_WORLD_DIR

# Priority surface keywords
EXCLUDE_SURFACE_KW = (
    "black", "white", "envmap", "4x4", "8x8", "16x16", "glow", "flash",
    "bluelight", "light-blue", "lamp", "book", "apple", "fish", "vase",
    "pillow", "bed", "scroll", "chisel", "binoc", "bucket", "kettle",
    "cage", "barrel", "rope", "net", "cloth", "curtain", "tarp", "sail",
    "balloon", "egg", "tooth", "bone", "goggle", "wheel", "cannon",
    "valve", "grate", "shield", "sphere", "circuit", "glass", "nail",
    "bolt", "rivet", "brace", "ring", "hang", "fringe", "sign", "neon",
    "banner", "poster", "logo", "hud", "arrow", "target", "radar",
    "leaf", "leaves", "plant", "flower", "bush", "shrub", "fern", "vine",
    "palm", "kelp", "coral", "cattail", "weed", "lily", "mushroom",
    "pine", "canopy", "branch", "splinter", "debris", "notes", "map",
    "schematic", "crate", "sack", "haybale", "chest", "tool", "pole",
    "handle", "eyelid", "fur", "screw", "hinge", "coil", "roll",
    "gondola", "paddle", "endcap", "lens", "torch", "bumper", "hose",
    "switch", "button", "screen", "monitor", "cable", "wire", "antenna",
)

CLIFF_ROCK_KW = (
    "rockwall", "rockblock", "spikerock", "largerock", "smallrock",
    "statue-rock", "boulder", "beachrock", "icewall", "cliff", "rock",
    "canyon", "crag", "mesa", "cav-wall", "desert-wall", "mtn-wall",
    "lava-wall", "ruin-rock", "rubble", "wasteland-rock",
)

GROUND_KW = (
    "ground", "grass", "beach-01", "sand", "path", "dirt", "soil", "mud",
    "quicksand", "crackedfloor", "cavefloor", "cave-floor", "lava-ground",
    "lava-floor", "lava-flow", "thicklava", "coal", "moss", "turf", "scum",
    "tar", "hutfloor", "stonefloor", "snow", "grnd", "cobl", "cobble",
    "asphalt", "road", "street", "sidewalk", "pave", "plaza", "courtyard",
    "tile-floor", "floor", "terra", "desert", "dune", "gravel", "ash",
)

WALL_ARCH_KW = (
    "wall", "stonehenge", "stone", "brick", "idol", "plaster", "roof",
    "plank", "wood", "timber", "logwood", "treebark", "bark", "gate",
    "bridge", "pillar", "column", "arch", "temple", "monument", "statue",
    "seawall", "fortwall", "forwall", "outpost", "tower", "palace",
    "marble", "concrete", "cement", "stucco", "coping", "parapet",
    "balcony", "stairs", "steps", "trim", "panel", "facade", "walkway",
    "platform", "hull", "precur", "precursor", "metal-wall", "metalwall",
    "bulkhead", "girder", "sewer-wall", "sew-wall", "deck", "slum",
)

FOLIAGE_KW = (
    "leaf", "leaves", "plant", "flower", "bush", "shrub", "fern", "vine",
    "palm", "kelp", "coral", "cattail", "weed", "lily", "mushroom",
    "pine", "canopy", "branch", "foliage", "ivy", "moss-hang", "hedge",
)

FX_SKY_WATER_KW = (
    "water", "ripple", "foam", "caustic", "sky", "cloud", "star", "moon",
    "sun", "fog", "mist", "glow", "beam", "ray", "laser", "holo",
    "hologram", "portal", "shield", "energy", "eco", "lava", "fire",
    "flame", "smoke", "Steam", "splash", "wave", "ocean", "sea-surf",
)

# Level prefixes across Jak 1 / Jak 2 / Jak 3 for canonical cross-level stem normalization
ALL_LEVEL_PREFIXES = tuple(sorted({
    # Jak 1
    "vil1-", "vil2-", "vil3-", "vil-", "bch-", "tra-", "trn-", "jngb-", "jng-",
    "mis-", "fcn-", "sun-", "swp-", "rol-", "ogr-", "org-", "snow-", "snw-",
    "cav-", "cv-", "lava-", "citb-", "cit-", "fin-", "cmn-", "v2-", "lv1-",
    "gen-", "pbot-",
    # Jak 2
    "city-", "citywide-", "ctyn-", "ctyport-", "cty-", "city-port-", "fort-",
    "fordump-", "palcab-", "pal-", "tpal-", "drill-", "stdmb-", "stdm-",
    "sewer-", "sew-", "strip-", "tomb-", "dig-", "mtn-", "hip-", "ruins-",
    "atoll-", "onin-", "prison-", "gun-", "consite-", "consiteb-", "thrm-",
    "vin-", "under-", "skatea-", "hide-", "nest-", "sage-", "tcas-", "cpad-",
    "for-", "kiosk-", "tent-", "mincan-", "cboss-", "cas-", "t-", "common-",
    # Jak 3
    "rail-", "rub-", "des-", "desw-", "precur-", "temple_pre-", "temple-",
    "wascity-", "wascitya-", "wascityb-", "waspala-", "was-", "wstd-",
    "comb-", "facc-", "lfacrm-", "lfac-", "fac-", "facb-", "minc-", "minb-",
    "mine-", "ctyslumc-", "cityslumc-", "ctysluma-", "ctyslumb-", "tow-",
    "freehq-", "mhcity-", "fora-", "vola-", "vol-", "tcab-", "nsta-", "nstb-",
    # Jak X
    "kras-", "kcro-", "kcros-", "grg-", "gar-", "spar-", "desa-", "desisle-",
    "disle-", "clif-", "coli-", "drom-", "hav-", "haven-", "sew-", "sewx-",
    "snob-", "snow-", "ice-", "icp-", "icb-", "menu-", "worldmap-", "brd-",
    "car-", "falc-", "falcon-", "bear-", "bobc-", "chee-", "coug-", "daxt-",
    "foxl-", "gila-", "leop-", "mong-", "pant-", "poss-", "snak-", "tige-",
    "toad-", "turt-", "wolf-", "womb-", "rth-", "rusty-",
}, key=len, reverse=True))

JAK2_HUB_RULES = [
    ("01_Haven_City_Hub", {
        "ctyport", "ctywide", "ctyasha", "ctyfarma", "ctyfarmb", "ctygena", "ctygenb", "ctygenc",
        "ctyinda", "ctyindb", "ctymarka", "ctymarkb", "ctysluma", "ctyslumb", "ctyslumc",
        "ctypal", "hiphog", "vinroom", "onintent", "sagehut", "garage", "gungame", "hideout",
        "kiosk", "lcitylow", "portwall", "stadium", "stadiumb", "stadiumc", "stadiumd",
        "halfpipe", "skatea",
    }),
    ("02_Dead_Town_And_Ruins", {
        "village1", "ruins", "oracle", "atoll", "atollext", "consite", "consiteb",
        "ltentob", "ltentout",
    }),
    ("03_Pumping_Sewer_And_Strip", {
        "sewer", "sewerb", "sewesc", "sewescb", "strip", "dig1", "dig3a", "dig3b",
        "drill", "drillb", "drillmid", "drillmtn", "fordumpa", "fordumpb", "fordumpc", "mincan",
    }),
    ("04_Mountain_Tomb_And_Palace", {
        "mountain", "mtnext", "forest", "forestb", "forexita", "forexitb", "forresca", "forrescb",
        "tomba", "tombb", "tombboss", "tombc", "tombd", "tombe", "palcab", "palent", "palout",
        "palroof", "palshaft", "throne", "prison", "under", "underb", "casboss", "cascity",
        "caspad", "castle", "lracecb", "lracecf",
    }),
    ("05_Metal_Head_Nest_And_Core", {
        "nest", "nestb",
    }),
]

JAK3_HUB_RULES = [
    ("01_Spargus_And_Wasteland_Hub", {
        "wascitya", "wascityb", "wasdoors", "wasintro", "waspala", "wasstada", "wasstadb",
        "waswide", "desert", "deserta", "desertb", "desertc", "desertd", "deserte",
        "desertf", "desertg", "deserth", "deswalk",
    }),
    ("02_New_Haven_City_Hub", {
        "ctyfarma", "ctyfarmb", "ctygenb", "ctyinda", "ctyindb", "ctyport", "ctysluma",
        "ctyslumb", "ctyslumc", "ctywide", "hiphog", "vinroom", "onintent", "freehq",
        "lfreeout", "gungame", "halfpipe", "hanga", "hangb", "lcitysml", "lctydest",
        "powergd", "stadium", "stadiuma", "stadiumb", "slumbset",
        "sewa", "sewb", "sewc", "sewd", "sewe", "sewf", "sewg", "sewh",
        "sewi", "sewj", "sewk", "sewl", "sewm", "sewn", "sewo",
        "railb", "railb2", "railc", "raild", "raile", "railf", "railx",
        "rubblea", "rubblea2", "rubbleb", "rubblec", "rublcst",
    }),
    ("03_Volcano_Temple_And_Monk_Ruins", {
        "templea", "templeb", "templec", "templed", "templex",
        "volcanoa", "volcanox", "minea", "mineb", "minec", "mined", "minee",
        "foresta", "forestb", "forestx",
        "comba", "combb", "combc", "combd", "combe", "combn", "combx",
        "nsta", "nstb", "intpalrf", "intpfall",
    }),
    ("04_Precursor_Core_And_War_Factory", {
        "precura", "precurb", "precurc", "precurd",
        "factoryb", "factoryc", "factoryd",
        "lfaccity", "lfacctyb", "lfacout", "lfacrm1", "lfacrm2",
        "mhcitya", "mhcityb", "lmhcitya", "lmhcityb",
        "ltowcity", "ltowera", "ltowerb", "towerb", "towercst",
    }),
]

# Priority level ordering keys so city/hub levels own shared canonical textures first
JAK2_LEVEL_ORDER_PRIORITY = [
    "ctyport", "ctywide", "ctysluma", "ctyslumb", "ctyslumc", "ctymarka", "ctymarkb",
    "ctygena", "ctygenb", "ctygenc", "ctyinda", "ctyindb", "ctyfarma", "ctyfarmb", "ctyasha", "ctypal",
    "hiphog", "vinroom", "onintent", "sagehut", "gungame", "hideout", "kiosk", "portwall", "stadium",
    "village1", "ruins", "atoll", "atollext", "consite", "strip", "sewer", "mountain", "forest",
    "tomba", "palcab", "palent", "palout", "palroof", "prison", "castle", "under", "nest", "nestb",
]
JAK3_LEVEL_ORDER_PRIORITY = [
    "wascitya", "wascityb", "wasdoors", "waswide", "waspala", "wasstada", "wasstadb", "wasintro",
    "desert", "deserta", "desertb", "desertc", "desertd", "deserte", "desertf", "desertg", "deserth", "deswalk",
    "ctyport", "ctywide", "ctysluma", "ctyslumb", "ctyslumc", "ctyfarma", "ctyfarmb", "ctygenb", "ctyinda", "ctyindb",
    "hiphog", "vinroom", "onintent", "freehq", "lfreeout", "gungame", "stadium", "stadiuma", "stadiumb",
    "templea", "templeb", "templec", "templed", "volcanoa", "foresta", "forestb",
    "minea", "mineb", "sewa", "railb", "rubblea", "precura", "precurb", "factoryb", "mhcitya", "towerb",
]

JAKX_HUB_RULES = [
    ("01_Garage_And_Kras_City", {
        "menu2", "menumap", "garage", "garageb", "krasa", "krasb", "krasc", "kcross",
        "dromex", "dromdocs", "dromdocw", "dromes", "dromew", "dockkras", "dockkraw",
    }),
    ("02_Spargus_And_Desert_Circuits", {
        "spargusb", "sparguss", "spargusw", "spartems", "spartemw", "sparttt",
        "desarena", "desarens", "desisle", "desisles", "canyons", "canyonw",
        "canspars", "cansparw", "coliseum", "coliseus", "cliffs", "cliffss",
    }),
    ("03_Frozen_And_Mountain_Circuits", {
        "snow", "snows", "snobowl", "snobowls", "ices", "icew",
        "icebergs", "icebergw", "icepasss", "icepassw", "icetours", "icetourw",
        "peaks", "peakw", "temples", "templew",
    }),
    ("04_Haven_Atoll_And_Sewer_Circuits", {
        "havena", "havens", "havenw", "havjungs", "havjungw", "havsews", "havseww",
        "havtours", "havtourw", "jungles", "junglew", "atoll", "atolls", "sewerx", "sewers", "sewerw",
    }),
    ("05_Cutscene_And_Story_Rooms", {
        "brdroom", "brdroomf", "credits", "rustyh", "rth", "eight", "eightb", "fmvlev",
    }),
]

JAKX_LEVEL_ORDER_PRIORITY = [
    "menu2", "garage", "garageb", "menumap", "krasa", "kcross", "dromex",
    "spargusb", "desarena", "coliseum", "cliffs", "desisle",
    "snow", "snobowl", "havena", "atoll", "sewerx",
    "brdroom", "brdroomf", "rustyh", "rth", "eight", "eightb", "credits",
]

DYNAMIC_EYE_UI_KW = (
    "autoeye", "eye-iris", "eye-pupil", "eye-lid", "eyelid", "eyelense",
    "iris-16x16", "programmer_eye", "iscreen-video", "colorbars",
    "hud-", "font-", "press-start", "loading-bar",
)

JAKX_VEHICLE_KEYS = (
    "falcon", "bear", "bobc", "chee", "coug", "daxt", "foxl", "gila", "leop",
    "mong", "pant", "poss", "snak", "tige", "toad", "turt", "wolf", "womb",
    "wheel", "car-interior", "chassis", "fender", "hood", "roof", "trunk", "door", "turbo",
)

JAKX_CHARACTER_KEYS = (
    "jak", "dax", "daxter", "kei", "keira", "ash", "ashelin", "sig", "torn",
    "krew", "kle", "kleever", "raz", "razor", "ray", "rayn", "gtb", "pec",
    "pecker", "tha", "thb", "thc", "tor", "ur8", "mizo", "osm", "rat", "tar",
    "xim", "kae", "kie", "driver", "helmet",
)

JAKX_WEAPON_PROP_KEYS = (
    "gun", "missile", "grenade", "mine", "shield", "eco-", "drone", "weapon",
    "banner", "linebot", "crate", "pickup", "boost", "flag", "ctf",
)


@dataclass
class TexSig:
    game: str
    rel_path: str
    level: str
    orig_name: str
    stem: str
    norm_stem: str
    width: int
    height: int
    file_md5: str
    rgb_md5: str
    thumb16: np.ndarray  # shape (16, 16, 3) float32
    has_alpha: bool = False


def strip_level_prefix(stem: str) -> str:
    s = stem.lower()
    changed = True
    while changed:
        changed = False
        for pr in ALL_LEVEL_PREFIXES:
            if s.startswith(pr) and len(s) > len(pr) + 1:
                s = s[len(pr):]
                changed = True
                break
    return s


def sanitize_filename(name: str) -> str:
    clean = re.sub(r'[<>:"/\\|?*\x00-\x1f]+', "_", name.strip())
    return clean or "unnamed"


def is_envmap_or_mask(name: str) -> bool:
    low = name.lower()
    return (
        "-envmap-strength" in low
        or "envmap-strength" in low
        or "pal-environment" in low
        or low.endswith("-envmap")
        or "shininess" in low
    )


def is_dynamic_eye_or_ui(name: str) -> bool:
    low = name.lower()
    return any(kw in low for kw in DYNAMIC_EYE_UI_KW)


def is_dynamic_car_dest(name: str) -> bool:
    low = name.lower()
    return "-dest" in low or low.endswith("dest")


def recommended_upscale_factor(w: int, h: int, has_alpha: bool) -> str:
    mx = max(w, h)
    if mx <= 64:
        return "4x (keep alpha)" if has_alpha else "4x"
    if mx <= 256:
        return "4x (2K max, keep alpha)" if has_alpha else "4x (2K max)"
    return "2x (keep alpha)" if has_alpha else "2x"


def compute_sig_from_png_bytes(
    png_bytes: bytes,
    game: str,
    rel_path: str,
    level: str,
    orig_name: str,
) -> tuple[TexSig | None, bool]:
    """Return (TexSig, is_tiny_or_flat)."""
    try:
        with Image.open(io.BytesIO(png_bytes)) as im:
            w, h = im.size
            rgba = im.convert("RGBA")
            arr_rgba = np.asarray(rgba, dtype=np.uint8)
            alpha_ch = arr_rgba[:, :, 3]
            # PS2 GS uses alpha=128 uniformly for opaque surfaces; only treat textures with actual
            # alpha variation and transparent pixels as alpha-masked.
            has_alpha = bool(int(np.ptp(alpha_ch)) > 8 and int(alpha_ch.min()) < 250)
            is_tiny_or_flat = (w <= 4 and h <= 4) or (
                int(np.ptp(arr_rgba[:, :, :3])) == 0 and int(np.ptp(arr_rgba[:, :, 3])) == 0 and w <= 16 and h <= 16
            )
            file_md5 = hashlib.md5(png_bytes).hexdigest()
            rgb_md5 = hashlib.md5(arr_rgba.tobytes()).hexdigest()
            thumb = np.asarray(
                rgba.convert("RGB").resize((16, 16), Image.Resampling.BILINEAR),
                dtype=np.float32,
            )
            stem = orig_name.lower()
            if stem.endswith(".png"):
                stem = stem[:-4]
            sig = TexSig(
                game=game,
                rel_path=rel_path,
                level=level,
                orig_name=orig_name,
                stem=stem,
                norm_stem=strip_level_prefix(stem),
                width=w,
                height=h,
                file_md5=file_md5,
                rgb_md5=rgb_md5,
                thumb16=thumb,
                has_alpha=has_alpha,
            )
            return sig, is_tiny_or_flat
    except Exception:
        return None, True


def thumb_mad(a: np.ndarray, b: np.ndarray) -> float:
    return float(np.mean(np.abs(a - b)))


class DedupIndex:
    """Fast 3-tier hash + perceptual LUT index."""

    def __init__(self) -> None:
        self.by_file_md5: dict[str, TexSig] = {}
        self.by_rgb_md5: dict[str, TexSig] = {}
        self.by_norm_stem: dict[str, list[TexSig]] = defaultdict(list)
        self.by_dim_quant: dict[tuple[int, int, int, int, int], list[TexSig]] = defaultdict(list)

    @staticmethod
    def _dim_quant_keys(sig: TexSig) -> list[tuple[int, int, int, int, int]]:
        mean_rgb = sig.thumb16.mean(axis=(0, 1))
        qr, qg, qb = int(mean_rgb[0] // 8), int(mean_rgb[1] // 8), int(mean_rgb[2] // 8)
        keys = []
        for dr in (-1, 0, 1):
            for dg in (-1, 0, 1):
                for db in (-1, 0, 1):
                    keys.append((sig.width, sig.height, qr + dr, qg + dg, qb + db))
        return keys

    def add(self, sig: TexSig) -> None:
        self.by_file_md5.setdefault(sig.file_md5, sig)
        self.by_rgb_md5.setdefault(sig.rgb_md5, sig)
        self.by_norm_stem[sig.norm_stem].append(sig)
        mean_rgb = sig.thumb16.mean(axis=(0, 1))
        qr, qg, qb = int(mean_rgb[0] // 8), int(mean_rgb[1] // 8), int(mean_rgb[2] // 8)
        self.by_dim_quant[(sig.width, sig.height, qr, qg, qb)].append(sig)

    def find_match(self, sig: TexSig) -> tuple[TexSig | None, str]:
        if sig.file_md5 in self.by_file_md5:
            return self.by_file_md5[sig.file_md5], "exact_file_md5"
        if sig.rgb_md5 in self.by_rgb_md5:
            return self.by_rgb_md5[sig.rgb_md5], "decoded_rgba_md5"

        # Tier 3a: Normalized stem + same aspect ratio + low MAD (PS2 CLUT palette reindex across levels)
        aspect_a = sig.width / max(1, sig.height)
        for cand in self.by_norm_stem.get(sig.norm_stem, ()):
            aspect_b = cand.width / max(1, cand.height)
            if abs(aspect_a - aspect_b) <= 0.02 and thumb_mad(sig.thumb16, cand.thumb16) <= 2.0:
                return cand, "clut_stem_visual_match"

        # Tier 3b: Identical dimensions & virtually identical pixels across renamed stems
        for qk in self._dim_quant_keys(sig):
            for cand in self.by_dim_quant.get(qk, ()):
                if thumb_mad(sig.thumb16, cand.thumb16) <= 1.0:
                    return cand, "renamed_visual_match"

        return None, ""


def build_jak1_index() -> tuple[DedupIndex, DedupIndex]:
    """Index all Jak 1 world originals (active + already-upscaled originals) + envmap index."""
    world_idx = DedupIndex()
    env_idx = DedupIndex()

    world_roots = [
        JAK1_AI_DIR / "00_Priority_Cliffs_Walls_And_Ground",
        JAK1_AI_DIR / "02_Global_Shared",
        JAK1_AI_DIR / "04_Levels",
        JAK1_AI_DIR / "_Already_Upscaled_Originals_Archive",
    ]
    for root in world_roots:
        if not root.exists():
            continue
        for p in sorted(root.rglob("*.png")):
            rel = p.relative_to(JAK1_AI_DIR).as_posix()
            raw = p.read_bytes()
            sig, _ = compute_sig_from_png_bytes(raw, "jak1", rel, p.parent.name, p.stem)
            if sig:
                world_idx.add(sig)

    env_root = JAK1_AI_DIR / "06_PS2_Envmap_Shininess_Masks"
    if env_root.exists():
        for p in sorted(env_root.rglob("*.png")):
            rel = p.relative_to(JAK1_AI_DIR).as_posix()
            raw = p.read_bytes()
            sig, _ = compute_sig_from_png_bytes(raw, "jak1", rel, "envmap", p.stem)
            if sig:
                env_idx.add(sig)

    return world_idx, env_idx


def iter_glb_embedded_images(glb_path: Path):
    """Yield (image_name, png_bytes) for every embedded image in a GLB."""
    with open(glb_path, "rb") as f:
        hdr = f.read(12)
        if len(hdr) < 12:
            return
        magic, _, _ = struct.unpack("<III", hdr)
        if magic != 0x46546C67:
            return
        jlen, jtype = struct.unpack("<II", f.read(8))
        if jtype != 0x4E4F534A:
            return
        gltf = json.loads(f.read(jlen).decode("utf-8"))
        blob = b""
        rem = f.read(8)
        if len(rem) == 8:
            blen, btype = struct.unpack("<II", rem)
            if btype == 0x004E4942:
                blob = f.read(blen)

    buf_views = gltf.get("bufferViews", [])
    for idx, im in enumerate(gltf.get("images", [])):
        name = sanitize_filename((im.get("name") or f"img_{idx:03d}").strip())
        if name.lower().endswith(".png"):
            name = name[:-4]
        uri = im.get("uri") or ""
        if uri.startswith("data:image/"):
            b64_part = uri.split(",", 1)[1] if "," in uri else ""
            if b64_part:
                yield name, base64.b64decode(b64_part)
            continue
        if "bufferView" in im and blob:
            bv = buf_views[int(im["bufferView"])]
            off = int(bv.get("byteOffset", 0))
            length = int(bv["byteLength"])
            yield name, blob[off : off + length]


def build_readonly_game_index(game_name: str, game_dir: Path) -> tuple[DedupIndex, DedupIndex]:
    """Read-only index of an already-built Textures_For_AI_Upscale_Jak{2,3} folder."""
    world_idx = DedupIndex()
    env_idx = DedupIndex()
    for sub in ("00_Priority_Cliffs_Walls_And_Ground", "01_Vehicles_And_Characters", "04_Levels"):
        root = game_dir / sub
        if not root.exists():
            continue
        for p in sorted(root.rglob("*.png")):
            rel = p.relative_to(game_dir).as_posix()
            raw = p.read_bytes()
            sig, _ = compute_sig_from_png_bytes(raw, game_name, rel, p.parent.name, p.stem)
            if sig:
                world_idx.add(sig)
    env_root = game_dir / "06_PS2_Envmap_Shininess_Masks"
    if env_root.exists():
        for p in sorted(env_root.rglob("*.png")):
            rel = p.relative_to(game_dir).as_posix()
            raw = p.read_bytes()
            sig, _ = compute_sig_from_png_bytes(raw, game_name, rel, "envmap", p.stem)
            if sig:
                env_idx.add(sig)
    return world_idx, env_idx


def classify_hub_and_surface(game: str, level: str, stem: str) -> tuple[str | None, str]:
    """Return (priority_hub_or_None, category_subfolder)."""
    low = stem.lower()
    norm = strip_level_prefix(low)
    rules = JAK2_HUB_RULES if game == "jak2" else (JAKX_HUB_RULES if game == "jakx" else JAK3_HUB_RULES)

    hub = None
    for hub_name, lvl_set in rules:
        if level in lvl_set:
            hub = hub_name
            break

    is_excluded_surface = any(kw in low for kw in EXCLUDE_SURFACE_KW)
    if not is_excluded_surface:
        if any(kw in norm for kw in CLIFF_ROCK_KW) or any(kw in low for kw in CLIFF_ROCK_KW):
            if hub:
                return hub, "01_Cliffs_And_Rocks"
            return None, "01_Terrain_Rocks_And_Cliffs"
        if any(kw in norm for kw in GROUND_KW) or any(kw in low for kw in GROUND_KW):
            if hub:
                return hub, "02_Ground_Grass_Sand_Paths"
            return None, "01_Terrain_Rocks_And_Cliffs"
        if any(kw in norm for kw in WALL_ARCH_KW) or any(kw in low for kw in WALL_ARCH_KW):
            if hub:
                return hub, "03_Walls_Architecture_And_Wood"
            return None, "02_Walls_Architecture_And_Metal"

    if any(kw in low for kw in FOLIAGE_KW):
        return None, "03_Foliage_And_Nature"
    if any(kw in low for kw in FX_SKY_WATER_KW):
        return None, "04_Water_Sky_And_FX"
    if "metal" in low or "tech" in low or "pipe" in low or "panel" in low or "grate" in low:
        return None, "02_Walls_Architecture_And_Metal"
    return None, "05_Props_Signage_And_Details"


def sorted_bg_glbs(game: str) -> list[tuple[str, Path]]:
    prio_list = (
        JAK2_LEVEL_ORDER_PRIORITY if game == "jak2"
        else (JAKX_LEVEL_ORDER_PRIORITY if game == "jakx" else JAK3_LEVEL_ORDER_PRIORITY)
    )
    prio_rank = {name: i for i, name in enumerate(prio_list)}
    glbs = []
    lvl_dir = DECOMP_DIR / game / "levels"
    for p in lvl_dir.glob("*/*-background.glb"):
        if p.stat().st_size > 1024:
            lvl = p.parent.name
            glbs.append((prio_rank.get(lvl, 9999), lvl, p))
    glbs.sort(key=lambda t: (t[0], t[1]))
    return [(lvl, p) for _, lvl, p in glbs]


def classify_jakx_merc_subfolder(actor_stem: str, img_name: str, has_alpha: bool) -> str:
    low_a = actor_stem.lower()
    low_i = img_name.lower()
    if any(k in low_a or k in low_i for k in JAKX_VEHICLE_KEYS):
        base = "Vehicles"
    elif any(k in low_a or k in low_i for k in JAKX_CHARACTER_KEYS):
        base = "Characters_And_Drivers"
    else:
        base = "Weapons_And_Props"
    return f"{base}_Alpha_Masked" if has_alpha else base


def sorted_merc_glbs(game: str) -> list[tuple[str, str, Path]]:
    lvl_dir = DECOMP_DIR / game / "levels"
    items = []
    for p in sorted(lvl_dir.rglob("*-lod0.glb")):
        if p.stat().st_size > 512:
            lvl = p.parent.name
            actor_stem = p.stem[:-5] if p.stem.lower().endswith("-lod0") else p.stem
            items.append((lvl, actor_stem, p))
    return items


def unique_dest_path(target_dir: Path, base_name: str, level: str) -> Path:
    target_dir.mkdir(parents=True, exist_ok=True)
    cand = target_dir / f"{base_name}.png"
    if not cand.exists():
        return cand
    cand2 = target_dir / f"{base_name}__{level}.png"
    if not cand2.exists():
        return cand2
    n = 2
    while True:
        candn = target_dir / f"{base_name}__{level}_{n}.png"
        if not candn.exists():
            return candn
        n += 1


def build_pack_for_game(
    game: str,
    out_dir: Path,
    prev_world_indexes: list[tuple[str, DedupIndex]],
    prev_env_indexes: list[tuple[str, DedupIndex]],
) -> tuple[DedupIndex, DedupIndex, dict[str, int]]:
    t0 = time.time()
    if out_dir.exists():
        shutil.rmtree(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)

    prio_dir = out_dir / "00_Priority_Cliffs_Walls_And_Ground"
    vc_dir = out_dir / "01_Vehicles_And_Characters"
    levels_dir = out_dir / "04_Levels"
    env_dir = out_dir / "06_PS2_Envmap_Shininess_Masks"
    if game == "jak2":
        shared_arch_name = "_Shared_With_Jak1_Archive"
    elif game == "jakx":
        shared_arch_name = "_Shared_With_Jak1_Jak2_Or_Jak3_Archive"
    else:
        shared_arch_name = "_Shared_With_Jak1_Or_Jak2_Archive"
    shared_arch_dir = out_dir / shared_arch_name
    dupe_arch_dir = out_dir / "_Deduplicated_Repeats_Archive"
    tiny_arch_dir = out_dir / "_Skipped_Utility_And_Tiny_Archive"
    dyn_arch_dir = out_dir / "_Skipped_Dynamic_Eyes_And_UI_Archive"
    car_dest_arch_dir = out_dir / "_Skipped_Dynamic_Car_Dest_Archive"
    mk_dirs = [prio_dir, levels_dir, env_dir, shared_arch_dir, dupe_arch_dir, tiny_arch_dir]
    if game == "jakx":
        mk_dirs.extend([vc_dir, dyn_arch_dir, car_dest_arch_dir])
    for d in mk_dirs:
        d.mkdir(parents=True, exist_ok=True)

    world_idx = DedupIndex()
    env_idx = DedupIndex()
    stats: dict[str, int] = defaultdict(int)
    manifest_rows: list[dict[str, str]] = []

    bg_glbs = sorted_bg_glbs(game)
    print(f"[{game.upper()}] Extracting embedded world textures from {len(bg_glbs)} non-empty background GLBs...")

    for lvl, glb_path in bg_glbs:
        for img_name, png_bytes in iter_glb_embedded_images(glb_path):
            stats["total_extracted"] += 1
            sig, is_tiny = compute_sig_from_png_bytes(png_bytes, game, "", lvl, img_name)
            if sig is None:
                stats["decode_failed"] += 1
                continue

            if is_tiny:
                dest = unique_dest_path(tiny_arch_dir / lvl, img_name, lvl)
                dest.write_bytes(png_bytes)
                rel = dest.relative_to(out_dir).as_posix()
                stats["tiny_or_flat"] += 1
                manifest_rows.append({
                    "game": game, "status": "skipped_tiny_or_flat", "match_type": "tiny_or_flat",
                    "level": lvl, "orig_name": img_name, "stem": sig.stem, "norm_stem": sig.norm_stem,
                    "width": str(sig.width), "height": str(sig.height),
                    "file_md5": sig.file_md5, "rgb_md5": sig.rgb_md5,
                    "active_path": "", "archive_path": rel,
                    "canonical_source": "", "canonical_path": "",
                })
                continue

            if game == "jakx" and is_dynamic_eye_or_ui(img_name):
                dest = unique_dest_path(dyn_arch_dir / lvl, img_name, lvl)
                dest.write_bytes(png_bytes)
                rel = dest.relative_to(out_dir).as_posix()
                stats["dynamic_eye_ui"] += 1
                manifest_rows.append({
                    "game": game, "status": "skipped_dynamic_eye_or_ui", "match_type": "dynamic_eye_ui",
                    "level": lvl, "orig_name": img_name, "stem": sig.stem, "norm_stem": sig.norm_stem,
                    "width": str(sig.width), "height": str(sig.height),
                    "has_alpha": str(sig.has_alpha), "recommended_scale": "DO_NOT_UPSCALE",
                    "file_md5": sig.file_md5, "rgb_md5": sig.rgb_md5,
                    "active_path": "", "archive_path": rel,
                    "canonical_source": "", "canonical_path": "",
                })
                continue

            if is_envmap_or_mask(img_name):
                # Deduplicate masks across previous games & within game
                matched_game = ""
                matched_sig = None
                match_reason = ""
                for pg, pidx in prev_env_indexes:
                    m, mr = pidx.find_match(sig)
                    if m is not None:
                        matched_game, matched_sig, match_reason = pg, m, mr
                        break
                if matched_sig is not None:
                    dest = unique_dest_path(shared_arch_dir / "envmap_masks" / lvl, img_name, lvl)
                    dest.write_bytes(png_bytes)
                    stats["envmap_shared_prev"] += 1
                    manifest_rows.append({
                        "game": game, "status": "shared_envmap_prev_game", "match_type": match_reason,
                        "level": lvl, "orig_name": img_name, "stem": sig.stem, "norm_stem": sig.norm_stem,
                        "width": str(sig.width), "height": str(sig.height),
                        "file_md5": sig.file_md5, "rgb_md5": sig.rgb_md5,
                        "active_path": "", "archive_path": dest.relative_to(out_dir).as_posix(),
                        "canonical_source": f"{matched_game}:{matched_sig.rel_path}",
                        "canonical_path": matched_sig.rel_path,
                    })
                    continue

                m_in, mr_in = env_idx.find_match(sig)
                if m_in is not None:
                    dest = unique_dest_path(dupe_arch_dir / "envmap_masks" / lvl, img_name, lvl)
                    dest.write_bytes(png_bytes)
                    stats["envmap_within_dupe"] += 1
                    manifest_rows.append({
                        "game": game, "status": "dedup_envmap_repeat", "match_type": mr_in,
                        "level": lvl, "orig_name": img_name, "stem": sig.stem, "norm_stem": sig.norm_stem,
                        "width": str(sig.width), "height": str(sig.height),
                        "file_md5": sig.file_md5, "rgb_md5": sig.rgb_md5,
                        "active_path": "", "archive_path": dest.relative_to(out_dir).as_posix(),
                        "canonical_source": game, "canonical_path": m_in.rel_path,
                    })
                    continue

                dest = unique_dest_path(env_dir, img_name, lvl)
                dest.write_bytes(png_bytes)
                rel = dest.relative_to(out_dir).as_posix()
                sig.rel_path = rel
                env_idx.add(sig)
                stats["active_envmap"] += 1
                manifest_rows.append({
                    "game": game, "status": "active_envmap_mask", "match_type": "unique",
                    "level": lvl, "orig_name": img_name, "stem": sig.stem, "norm_stem": sig.norm_stem,
                    "width": str(sig.width), "height": str(sig.height),
                    "file_md5": sig.file_md5, "rgb_md5": sig.rgb_md5,
                    "active_path": rel, "archive_path": "",
                    "canonical_source": game, "canonical_path": rel,
                })
                continue

            # World textures: Tier 1 cross-game dedup
            matched_game = ""
            matched_sig = None
            match_reason = ""
            for pg, pidx in prev_world_indexes:
                m, mr = pidx.find_match(sig)
                if m is not None:
                    matched_game, matched_sig, match_reason = pg, m, mr
                    break
            if matched_sig is not None:
                dest = unique_dest_path(shared_arch_dir / lvl, img_name, lvl)
                dest.write_bytes(png_bytes)
                stats["shared_prev_game"] += 1
                manifest_rows.append({
                    "game": game, "status": "shared_with_previous_game", "match_type": match_reason,
                    "level": lvl, "orig_name": img_name, "stem": sig.stem, "norm_stem": sig.norm_stem,
                    "width": str(sig.width), "height": str(sig.height),
                    "file_md5": sig.file_md5, "rgb_md5": sig.rgb_md5,
                    "active_path": "", "archive_path": dest.relative_to(out_dir).as_posix(),
                    "canonical_source": f"{matched_game}:{matched_sig.rel_path}",
                    "canonical_path": matched_sig.rel_path,
                })
                continue

            # Tier 2 + 3 within-game dedup
            m_in, mr_in = world_idx.find_match(sig)
            if m_in is not None:
                dest = unique_dest_path(dupe_arch_dir / lvl, img_name, lvl)
                dest.write_bytes(png_bytes)
                stats["within_game_dupe"] += 1
                manifest_rows.append({
                    "game": game, "status": "dedup_within_game_repeat", "match_type": mr_in,
                    "level": lvl, "orig_name": img_name, "stem": sig.stem, "norm_stem": sig.norm_stem,
                    "width": str(sig.width), "height": str(sig.height),
                    "file_md5": sig.file_md5, "rgb_md5": sig.rgb_md5,
                    "active_path": "", "archive_path": dest.relative_to(out_dir).as_posix(),
                    "canonical_source": game, "canonical_path": m_in.rel_path,
                })
                continue

            # Canonical unique texture -> organize cleanly
            hub, cat = classify_hub_and_surface(game, lvl, img_name)
            cat_folder = f"{cat}_Alpha_Masked" if (game == "jakx" and sig.has_alpha) else cat
            if hub is not None:
                target_dir = prio_dir / hub / cat_folder
                stats["active_priority"] += 1
                status = "active_priority_surface"
            else:
                target_dir = levels_dir / lvl / cat_folder
                stats["active_levels"] += 1
                status = "active_level_texture"

            dest = unique_dest_path(target_dir, img_name, lvl)
            dest.write_bytes(png_bytes)
            rel = dest.relative_to(out_dir).as_posix()
            sig.rel_path = rel
            world_idx.add(sig)
            manifest_rows.append({
                "game": game, "status": status, "match_type": "unique",
                "level": lvl, "orig_name": img_name, "stem": sig.stem, "norm_stem": sig.norm_stem,
                "width": str(sig.width), "height": str(sig.height),
                "has_alpha": str(sig.has_alpha),
                "recommended_scale": recommended_upscale_factor(sig.width, sig.height, sig.has_alpha),
                "file_md5": sig.file_md5, "rgb_md5": sig.rgb_md5,
                "active_path": rel, "archive_path": "",
                "canonical_source": game, "canonical_path": rel,
            })

    # Jak X: also extract unique MercActor textures (Vehicles / Characters / Weapons)
    if game == "jakx":
        merc_glbs = sorted_merc_glbs(game)
        print(f"[JAKX] Extracting unique MercActor textures from {len(merc_glbs)} *-lod0.glb files...")
        for lvl, actor_stem, glb_path in merc_glbs:
            for img_name, png_bytes in iter_glb_embedded_images(glb_path):
                stats["total_extracted"] += 1
                sig, is_tiny = compute_sig_from_png_bytes(png_bytes, game, "", lvl, img_name)
                if sig is None:
                    stats["decode_failed"] += 1
                    continue
                if is_tiny:
                    dest = unique_dest_path(tiny_arch_dir / "merc" / lvl, img_name, lvl)
                    dest.write_bytes(png_bytes)
                    stats["tiny_or_flat"] += 1
                    manifest_rows.append({
                        "game": game, "status": "skipped_tiny_or_flat", "match_type": "tiny_or_flat",
                        "level": lvl, "orig_name": img_name, "stem": sig.stem, "norm_stem": sig.norm_stem,
                        "width": str(sig.width), "height": str(sig.height),
                        "has_alpha": str(sig.has_alpha), "recommended_scale": "DO_NOT_UPSCALE",
                        "file_md5": sig.file_md5, "rgb_md5": sig.rgb_md5,
                        "active_path": "", "archive_path": dest.relative_to(out_dir).as_posix(),
                        "canonical_source": "", "canonical_path": "",
                    })
                    continue
                if is_dynamic_eye_or_ui(img_name):
                    dest = unique_dest_path(dyn_arch_dir / "merc" / lvl, img_name, lvl)
                    dest.write_bytes(png_bytes)
                    stats["dynamic_eye_ui"] += 1
                    manifest_rows.append({
                        "game": game, "status": "skipped_dynamic_eye_or_ui", "match_type": "dynamic_eye_ui",
                        "level": lvl, "orig_name": img_name, "stem": sig.stem, "norm_stem": sig.norm_stem,
                        "width": str(sig.width), "height": str(sig.height),
                        "has_alpha": str(sig.has_alpha), "recommended_scale": "DO_NOT_UPSCALE",
                        "file_md5": sig.file_md5, "rgb_md5": sig.rgb_md5,
                        "active_path": "", "archive_path": dest.relative_to(out_dir).as_posix(),
                        "canonical_source": "", "canonical_path": "",
                    })
                    continue
                if is_dynamic_car_dest(img_name):
                    dest = unique_dest_path(car_dest_arch_dir / lvl, img_name, lvl)
                    dest.write_bytes(png_bytes)
                    stats["dynamic_car_dest"] += 1
                    manifest_rows.append({
                        "game": game, "status": "skipped_dynamic_car_dest", "match_type": "dynamic_car_dest",
                        "level": lvl, "orig_name": img_name, "stem": sig.stem, "norm_stem": sig.norm_stem,
                        "width": str(sig.width), "height": str(sig.height),
                        "has_alpha": str(sig.has_alpha), "recommended_scale": "DO_NOT_UPSCALE",
                        "file_md5": sig.file_md5, "rgb_md5": sig.rgb_md5,
                        "active_path": "", "archive_path": dest.relative_to(out_dir).as_posix(),
                        "canonical_source": "", "canonical_path": "",
                    })
                    continue
                if is_envmap_or_mask(img_name):
                    matched_game = ""
                    matched_sig = None
                    match_reason = ""
                    for pg, pidx in prev_env_indexes:
                        m, mr = pidx.find_match(sig)
                        if m is not None:
                            matched_game, matched_sig, match_reason = pg, m, mr
                            break
                    if matched_sig is not None:
                        dest = unique_dest_path(shared_arch_dir / "envmap_masks" / lvl, img_name, lvl)
                        dest.write_bytes(png_bytes)
                        stats["envmap_shared_prev"] += 1
                        manifest_rows.append({
                            "game": game, "status": "shared_envmap_prev_game", "match_type": match_reason,
                            "level": lvl, "orig_name": img_name, "stem": sig.stem, "norm_stem": sig.norm_stem,
                            "width": str(sig.width), "height": str(sig.height),
                            "has_alpha": str(sig.has_alpha), "recommended_scale": "DO_NOT_UPSCALE",
                            "file_md5": sig.file_md5, "rgb_md5": sig.rgb_md5,
                            "active_path": "", "archive_path": dest.relative_to(out_dir).as_posix(),
                            "canonical_source": f"{matched_game}:{matched_sig.rel_path}",
                            "canonical_path": matched_sig.rel_path,
                        })
                        continue
                    m_in, mr_in = env_idx.find_match(sig)
                    if m_in is not None:
                        dest = unique_dest_path(dupe_arch_dir / "envmap_masks" / lvl, img_name, lvl)
                        dest.write_bytes(png_bytes)
                        stats["envmap_within_dupe"] += 1
                        manifest_rows.append({
                            "game": game, "status": "dedup_envmap_repeat", "match_type": mr_in,
                            "level": lvl, "orig_name": img_name, "stem": sig.stem, "norm_stem": sig.norm_stem,
                            "width": str(sig.width), "height": str(sig.height),
                            "has_alpha": str(sig.has_alpha), "recommended_scale": "DO_NOT_UPSCALE",
                            "file_md5": sig.file_md5, "rgb_md5": sig.rgb_md5,
                            "active_path": "", "archive_path": dest.relative_to(out_dir).as_posix(),
                            "canonical_source": game, "canonical_path": m_in.rel_path,
                        })
                        continue
                    dest = unique_dest_path(env_dir, img_name, lvl)
                    dest.write_bytes(png_bytes)
                    rel = dest.relative_to(out_dir).as_posix()
                    sig.rel_path = rel
                    env_idx.add(sig)
                    stats["active_envmap"] += 1
                    manifest_rows.append({
                        "game": game, "status": "active_envmap_mask", "match_type": "unique",
                        "level": lvl, "orig_name": img_name, "stem": sig.stem, "norm_stem": sig.norm_stem,
                        "width": str(sig.width), "height": str(sig.height),
                        "has_alpha": str(sig.has_alpha), "recommended_scale": "DO_NOT_UPSCALE",
                        "file_md5": sig.file_md5, "rgb_md5": sig.rgb_md5,
                        "active_path": rel, "archive_path": "",
                        "canonical_source": game, "canonical_path": rel,
                    })
                    continue

                matched_game = ""
                matched_sig = None
                match_reason = ""
                for pg, pidx in prev_world_indexes:
                    m, mr = pidx.find_match(sig)
                    if m is not None:
                        matched_game, matched_sig, match_reason = pg, m, mr
                        break
                if matched_sig is not None:
                    dest = unique_dest_path(shared_arch_dir / "merc" / lvl, img_name, lvl)
                    dest.write_bytes(png_bytes)
                    stats["shared_prev_game"] += 1
                    manifest_rows.append({
                        "game": game, "status": "shared_with_previous_game", "match_type": match_reason,
                        "level": lvl, "orig_name": img_name, "stem": sig.stem, "norm_stem": sig.norm_stem,
                        "width": str(sig.width), "height": str(sig.height),
                        "has_alpha": str(sig.has_alpha), "recommended_scale": "SHARED_SKIP",
                        "file_md5": sig.file_md5, "rgb_md5": sig.rgb_md5,
                        "active_path": "", "archive_path": dest.relative_to(out_dir).as_posix(),
                        "canonical_source": f"{matched_game}:{matched_sig.rel_path}",
                        "canonical_path": matched_sig.rel_path,
                    })
                    continue

                m_in, mr_in = world_idx.find_match(sig)
                if m_in is not None:
                    dest = unique_dest_path(dupe_arch_dir / "merc" / lvl, img_name, lvl)
                    dest.write_bytes(png_bytes)
                    stats["within_game_dupe"] += 1
                    manifest_rows.append({
                        "game": game, "status": "dedup_within_game_repeat", "match_type": mr_in,
                        "level": lvl, "orig_name": img_name, "stem": sig.stem, "norm_stem": sig.norm_stem,
                        "width": str(sig.width), "height": str(sig.height),
                        "has_alpha": str(sig.has_alpha), "recommended_scale": "DUPE_SKIP",
                        "file_md5": sig.file_md5, "rgb_md5": sig.rgb_md5,
                        "active_path": "", "archive_path": dest.relative_to(out_dir).as_posix(),
                        "canonical_source": game, "canonical_path": m_in.rel_path,
                    })
                    continue

                sub = classify_jakx_merc_subfolder(actor_stem, img_name, sig.has_alpha)
                dest = unique_dest_path(vc_dir / sub, img_name, actor_stem)
                dest.write_bytes(png_bytes)
                rel = dest.relative_to(out_dir).as_posix()
                sig.rel_path = rel
                world_idx.add(sig)
                stats["active_merc"] += 1
                manifest_rows.append({
                    "game": game, "status": "active_vehicle_or_character", "match_type": "unique",
                    "level": lvl, "orig_name": img_name, "stem": sig.stem, "norm_stem": sig.norm_stem,
                    "width": str(sig.width), "height": str(sig.height),
                    "has_alpha": str(sig.has_alpha),
                    "recommended_scale": recommended_upscale_factor(sig.width, sig.height, sig.has_alpha),
                    "file_md5": sig.file_md5, "rgb_md5": sig.rgb_md5,
                    "active_path": rel, "archive_path": "",
                    "canonical_source": game, "canonical_path": rel,
                })

        # Ingest real high-res car paint source layers (*-base, *-stripe, *-detail, *-damage, *-blur)
        # extracted from Jak X car DGO tpages into decompiler_out/jakx/textures/.
        tex_root = DECOMP_DIR / "jakx" / "textures"
        if tex_root.is_dir():
            paint_suffixes = ("-base", "-stripe", "-detail", "-damage", "-blur", "-decal", "-paint")
            paint_files = sorted(
                p for p in tex_root.rglob("*.png")
                if p.stem.lower().endswith(paint_suffixes)
            )
            print(f"[JAKX] Ingesting {len(paint_files)} car paint source layer PNGs from decompiler_out/jakx/textures...")
            for png_path in paint_files:
                lvl = png_path.parent.name
                img_name = png_path.name
                png_bytes = png_path.read_bytes()
                stats["total_extracted"] += 1
                sig, is_tiny = compute_sig_from_png_bytes(png_bytes, game, "", lvl, img_name)
                if sig is None:
                    stats["decode_failed"] += 1
                    continue
                if is_tiny:
                    dest = unique_dest_path(tiny_arch_dir / "car_layers" / lvl, img_name, lvl)
                    dest.write_bytes(png_bytes)
                    stats["tiny_or_flat"] += 1
                    continue
                if is_dynamic_car_dest(img_name):
                    dest = unique_dest_path(car_dest_arch_dir / lvl, img_name, lvl)
                    dest.write_bytes(png_bytes)
                    stats["dynamic_car_dest"] += 1
                    continue
                matched_game = ""
                matched_sig = None
                match_reason = ""
                for pg, pidx in prev_world_indexes:
                    m, mr = pidx.find_match(sig)
                    if m is not None:
                        matched_game, matched_sig, match_reason = pg, m, mr
                        break
                if matched_sig is not None:
                    dest = unique_dest_path(shared_arch_dir / "car_layers" / lvl, img_name, lvl)
                    dest.write_bytes(png_bytes)
                    stats["shared_prev_game"] += 1
                    manifest_rows.append({
                        "game": game, "status": "shared_with_previous_game", "match_type": match_reason,
                        "level": lvl, "orig_name": img_name, "stem": sig.stem, "norm_stem": sig.norm_stem,
                        "width": str(sig.width), "height": str(sig.height),
                        "has_alpha": str(sig.has_alpha), "recommended_scale": "SHARED_SKIP",
                        "file_md5": sig.file_md5, "rgb_md5": sig.rgb_md5,
                        "active_path": "", "archive_path": dest.relative_to(out_dir).as_posix(),
                        "canonical_source": f"{matched_game}:{matched_sig.rel_path}",
                        "canonical_path": matched_sig.rel_path,
                    })
                    continue
                m_in, mr_in = world_idx.find_match(sig)
                if m_in is not None:
                    dest = unique_dest_path(dupe_arch_dir / "car_layers" / lvl, img_name, lvl)
                    dest.write_bytes(png_bytes)
                    stats["within_game_dupe"] += 1
                    manifest_rows.append({
                        "game": game, "status": "dedup_within_game_repeat", "match_type": mr_in,
                        "level": lvl, "orig_name": img_name, "stem": sig.stem, "norm_stem": sig.norm_stem,
                        "width": str(sig.width), "height": str(sig.height),
                        "has_alpha": str(sig.has_alpha), "recommended_scale": "DUPE_SKIP",
                        "file_md5": sig.file_md5, "rgb_md5": sig.rgb_md5,
                        "active_path": "", "archive_path": dest.relative_to(out_dir).as_posix(),
                        "canonical_source": game, "canonical_path": m_in.rel_path,
                    })
                    continue
                sub = "Vehicles_Paint_Layers_Alpha_Masked" if sig.has_alpha else "Vehicles_Paint_Layers"
                dest = unique_dest_path(vc_dir / sub, img_name, lvl)
                dest.write_bytes(png_bytes)
                rel = dest.relative_to(out_dir).as_posix()
                sig.rel_path = rel
                world_idx.add(sig)
                stats["active_car_layers"] += 1
                manifest_rows.append({
                    "game": game, "status": "active_car_paint_layer", "match_type": "unique",
                    "level": lvl, "orig_name": img_name, "stem": sig.stem, "norm_stem": sig.norm_stem,
                    "width": str(sig.width), "height": str(sig.height),
                    "has_alpha": str(sig.has_alpha),
                    "recommended_scale": recommended_upscale_factor(sig.width, sig.height, sig.has_alpha),
                    "file_md5": sig.file_md5, "rgb_md5": sig.rgb_md5,
                    "active_path": rel, "archive_path": "",
                    "canonical_source": game, "canonical_path": rel,
                })

    # Write manifest CSV
    csv_path = out_dir / "texture_manifest.csv"
    fieldnames = [
        "game", "status", "match_type", "level", "orig_name", "stem", "norm_stem",
        "width", "height", "has_alpha", "recommended_scale", "file_md5", "rgb_md5",
        "active_path", "archive_path", "canonical_source", "canonical_path",
    ]
    with open(csv_path, "w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=fieldnames, extrasaction="ignore")
        w.writeheader()
        w.writerows(manifest_rows)

    title = "Jak II" if game == "jak2" else ("Jak X: Combat Racing" if game == "jakx" else "Jak 3")
    merc_line = (
        f"- **Vehicles, Characters & Weapons (`01_Vehicles_And_Characters/`)**: `{stats['active_merc']}` unique textures\n"
        f"- **Car Paint Source Layers (`01_Vehicles_And_Characters/Vehicles_Paint_Layers*/`)**: `{stats['active_car_layers']}` unique high-res `*-base`/`*-stripe`/`*-detail`/`*-damage`/`*-blur` layers\n"
        f"- **Skipped Dynamic Car `*-dest` Placeholders (`_Skipped_Dynamic_Car_Dest_Archive/`)**: `{stats['dynamic_car_dest']}` (`8×8` dummy targets painted live at runtime by `CarTextureRenderer` — do NOT upscale)\n"
        f"- **Skipped Dynamic Eyes & UI (`_Skipped_Dynamic_Eyes_And_UI_Archive/`)**: `{stats['dynamic_eye_ui']}` (driven live by OpenGOAL — do NOT upscale)\n"
        if game == "jakx" else ""
    )
    readme = out_dir / "README.md"
    readme.write_text(
        f"# {title} AI Upscale Pack (Zero-Duplicate Edition)\n\n"
        f"Every PNG here was extracted directly from `{game}` decompiled level geometry (`*-background.glb`)"
        f"{' and MercActor geometry (`*-lod0.glb`)' if game == 'jakx' else ''},\n"
        f"deduplicated across games (excluding textures already covered by previous games) and within `{game}`\n"
        f"(exact file MD5, decoded RGBA pixel MD5, and PS2 CLUT palette-reindexed / renamed copies).\n\n"
        f"## Summary Counts\n"
        f"- **Priority Cliffs / Ground / Walls (`00_Priority_Cliffs_Walls_And_Ground/`)**: `{stats['active_priority']}` unique textures\n"
        f"{merc_line}"
        f"- **Remaining Unique Level Textures (`04_Levels/`)**: `{stats['active_levels']}` unique textures\n"
        f"- **PS2 Envmap / Shininess Masks (`06_PS2_Envmap_Shininess_Masks/`)**: `{stats['active_envmap']}` unique masks (do NOT upscale)\n"
        f"- **Excluded Shared Previous-Game Textures (`{shared_arch_name}/`)**: `{stats['shared_prev_game'] + stats['envmap_shared_prev']}`\n"
        f"- **Archived Within-Game Repeats (`_Deduplicated_Repeats_Archive/`)**: `{stats['within_game_dupe'] + stats['envmap_within_dupe']}`\n"
        f"- **Skipped Tiny/Flat Utility (`_Skipped_Utility_And_Tiny_Archive/`)**: `{stats['tiny_or_flat']}`\n\n"
        f"## Rules To Avoid Past Upscale Mistakes\n"
        f"- **Keep Alpha Channels Intact:** Any folder ending in `_Alpha_Masked` contains RGBA textures with transparency (`has_alpha=True` in `texture_manifest.csv`). Use an RGBA-preserving model/export — never flatten onto black or white.\n"
        f"- **Do NOT Upscale Archive / Mask / Dynamic Folders:** Skip `06_PS2_Envmap_Shininess_Masks/`, `_Skipped_Dynamic_Car_Dest_Archive/`, `_Skipped_Dynamic_Eyes_And_UI_Archive/`, `_Skipped_Utility_And_Tiny_Archive/`, `_Deduplicated_Repeats_Archive/`, and `{shared_arch_name}/`.\n"
        f"- **Keep Exact Filenames:** Drop upscaled outputs in-place under `00_Priority_Cliffs_Walls_And_Ground/`, `01_Vehicles_And_Characters/`, or `04_Levels/` with identical filenames.\n\n"
        f"## How To Apply Your Upscaled Textures Into UE 5.9 (3D PBR)\n"
        f"1. Upscale PNGs in-place (following `recommended_scale` in `texture_manifest.csv`).\n"
        f"2. Run `python tools/stage_trilogy_surfaces.py --game {game}` to bake 2K power-of-2 `{game}` `_BC`, `_N`, `_ORM` sets (alpha preserved automatically).\n"
        f"3. Run `UnrealEditor-Cmd.exe` with `JAK_SURFACE_GAMES={game}` and `tools/wire_trilogy_surfaces_ue.py` to wire every unique + deduplicated repeat Material Instance across all `{game}` levels automatically!\n",
        encoding="utf-8",
    )

    dt = time.time() - t0
    print(
        f"[{game.upper()}] Done in {dt:.1f}s | extracted={stats['total_extracted']} "
        f"active_priority={stats['active_priority']} active_merc={stats['active_merc']} active_car_layers={stats['active_car_layers']} active_levels={stats['active_levels']} "
        f"active_envmap={stats['active_envmap']} dynamic_ui={stats['dynamic_eye_ui']} dynamic_car_dest={stats['dynamic_car_dest']} "
        f"shared_prev={stats['shared_prev_game']} within_dupe={stats['within_game_dupe']} tiny_flat={stats['tiny_or_flat']}"
    )
    return world_idx, env_idx, dict(stats)


def verify_zero_duplicates(jak1_dir: Path, jak2_dir: Path, jak3_dir: Path, jakx_dir: Path | None = None) -> None:
    """Strict verification across all active upscale folders (Jak 1 + Jak 2 + Jak 3 + optional Jak X)."""
    active_roots = [
        ("jak1", jak1_dir / "00_Priority_Cliffs_Walls_And_Ground"),
        ("jak1", jak1_dir / "02_Global_Shared"),
        ("jak1", jak1_dir / "04_Levels"),
        ("jak1", jak1_dir / "_Already_Upscaled_Originals_Archive"),
        ("jak2", jak2_dir / "00_Priority_Cliffs_Walls_And_Ground"),
        ("jak2", jak2_dir / "04_Levels"),
        ("jak3", jak3_dir / "00_Priority_Cliffs_Walls_And_Ground"),
        ("jak3", jak3_dir / "04_Levels"),
    ]
    check_parents = {jak2_dir, jak3_dir}
    if jakx_dir is not None and jakx_dir.exists():
        active_roots.extend([
            ("jakx", jakx_dir / "00_Priority_Cliffs_Walls_And_Ground"),
            ("jakx", jakx_dir / "01_Vehicles_And_Characters"),
            ("jakx", jakx_dir / "04_Levels"),
        ])
        check_parents.add(jakx_dir)
    seen_file: dict[str, tuple[str, str]] = {}
    seen_rgba: dict[str, tuple[str, str]] = {}
    file_dupes = 0
    rgba_dupes = 0
    cross_game_dupes = 0
    checked = 0

    for game, r in active_roots:
        if not r.exists():
            continue
        is_active_trilogy_pack = r.parent in check_parents
        for p in sorted(r.rglob("*.png")):
            raw = p.read_bytes()
            fmd5 = hashlib.md5(raw).hexdigest()
            with Image.open(io.BytesIO(raw)) as im:
                rmd5 = hashlib.md5(np.asarray(im.convert("RGBA"), dtype=np.uint8).tobytes()).hexdigest()
            checked += 1
            loc = f"{game}:{p.relative_to(r.parent).as_posix()}"

            if fmd5 in seen_file:
                prev_game, prev_loc = seen_file[fmd5]
                if is_active_trilogy_pack:
                    file_dupes += 1
                    if prev_game != game:
                        cross_game_dupes += 1
                    print(f"DUPE_FILE_MD5: {loc} == {prev_loc}")
            else:
                seen_file[fmd5] = (game, loc)

            if rmd5 in seen_rgba:
                prev_game, prev_loc = seen_rgba[rmd5]
                if is_active_trilogy_pack:
                    rgba_dupes += 1
                    if prev_game != game:
                        cross_game_dupes += 1
                    print(f"DUPE_RGBA_MD5: {loc} == {prev_loc}")
            else:
                seen_rgba[rmd5] = (game, loc)

    print(
        f"TRILOGY_DEDUP_VERIFY checked={checked} file_dupes={file_dupes} "
        f"rgba_dupes={rgba_dupes} cross_game_dupes={cross_game_dupes}"
    )
    if file_dupes != 0 or rgba_dupes != 0 or cross_game_dupes != 0:
        raise RuntimeError("Zero-duplicate verification failed!")


def main() -> int:
    parser = argparse.ArgumentParser(description="Build zero-duplicate Jak II, Jak 3, & Jak X AI upscale packs")
    parser.add_argument("--verify-only", action="store_true")
    parser.add_argument("--game", choices=("all", "jak2", "jak3", "jakx"), default="all")
    args = parser.parse_args()

    if args.verify_only:
        verify_zero_duplicates(JAK1_AI_DIR, JAK2_OUT_DIR, JAK3_OUT_DIR, JAKX_OUT_DIR)
        return 0

    j1_world, j1_env = build_jak1_index()
    print(f"[JAK1_INDEX] world_file_md5={len(j1_world.by_file_md5)} world_rgba_md5={len(j1_world.by_rgb_md5)} env_rgba={len(j1_env.by_rgb_md5)}")

    if args.game == "jakx":
        j2_world, j2_env = build_readonly_game_index("jak2", JAK2_OUT_DIR)
        j3_world, j3_env = build_readonly_game_index("jak3", JAK3_OUT_DIR)
        print(f"[JAK2_INDEX] world_file_md5={len(j2_world.by_file_md5)} world_rgba_md5={len(j2_world.by_rgb_md5)} env_rgba={len(j2_env.by_rgb_md5)}")
        print(f"[JAK3_INDEX] world_file_md5={len(j3_world.by_file_md5)} world_rgba_md5={len(j3_world.by_rgb_md5)} env_rgba={len(j3_env.by_rgb_md5)}")
        build_pack_for_game(
            "jakx",
            JAKX_OUT_DIR,
            [("jak1", j1_world), ("jak2", j2_world), ("jak3", j3_world)],
            [("jak1", j1_env), ("jak2", j2_env), ("jak3", j3_env)],
        )
        verify_zero_duplicates(JAK1_AI_DIR, JAK2_OUT_DIR, JAK3_OUT_DIR, JAKX_OUT_DIR)
        return 0

    if args.game in ("all", "jak2"):
        j2_world, j2_env, _ = build_pack_for_game(
            "jak2",
            JAK2_OUT_DIR,
            [("jak1", j1_world)],
            [("jak1", j1_env)],
        )
    else:
        j2_world, j2_env = build_readonly_game_index("jak2", JAK2_OUT_DIR)

    if args.game in ("all", "jak3"):
        j3_world, j3_env, _ = build_pack_for_game(
            "jak3",
            JAK3_OUT_DIR,
            [("jak1", j1_world), ("jak2", j2_world)],
            [("jak1", j1_env), ("jak2", j2_env)],
        )
    else:
        j3_world, j3_env = build_readonly_game_index("jak3", JAK3_OUT_DIR)

    if args.game == "all":
        build_pack_for_game(
            "jakx",
            JAKX_OUT_DIR,
            [("jak1", j1_world), ("jak2", j2_world), ("jak3", j3_world)],
            [("jak1", j1_env), ("jak2", j2_env), ("jak3", j3_env)],
        )
    verify_zero_duplicates(JAK1_AI_DIR, JAK2_OUT_DIR, JAK3_OUT_DIR, JAKX_OUT_DIR if args.game == "all" else None)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
