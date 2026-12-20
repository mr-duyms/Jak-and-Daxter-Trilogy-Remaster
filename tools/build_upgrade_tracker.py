"""Single-source-of-truth asset & texture upgrade tracker generator.

Scans all four games in ``TextureUpgradePack/``, ``JakHybridUE/RawAssets/``,
and ``opengoal/decompiler_out/`` and emits:
  - ``docs/assets/upgrade_tracker.json`` (consumed live by ``docs/tracker.html``)
  - ``TextureUpgradePack/ASSET_UPGRADE_TRACKER.csv`` (UTF-8 BOM spreadsheet)
  - ``TextureUpgradePack/ASSET_UPGRADE_TRACKER.xlsx`` (pure-stdlib OOXML workbook)
  - ``TextureUpgradePack/README.md`` (contributor guide)

Zero personal machine paths, Drive links, or raw game image data are written to
``docs/assets/upgrade_tracker.json`` or ``TextureUpgradePack/README.md``.
"""
from __future__ import annotations

import csv
import json
import sys
import zipfile
from collections import Counter, defaultdict
from datetime import datetime, timezone
from pathlib import Path
from xml.sax.saxutils import escape as xml_escape

REPO_ROOT = Path(__file__).resolve().parents[1]
TOOLS_DIR = REPO_ROOT / "tools"
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

import character_nano_pipeline as cnp  # noqa: E402
import jakx_character_pipeline as jxp  # noqa: E402
import trilogy_character_pipeline as tcp  # noqa: E402
from texture_pack_paths import (  # noqa: E402
    EYES_PACK_DIR,
    JAK1_CHARS_DIR,
    JAK1_WORLD_DIR,
    JAK2_CHARS_DIR,
    JAK2_WORLD_DIR,
    JAK3_CHARS_DIR,
    JAK3_WORLD_DIR,
    JAKX_CHARS_DIR,
    JAKX_WORLD_DIR,
    PACK_ROOT,
)

RAW_DIR = REPO_ROOT / "JakHybridUE" / "RawAssets"
EYES_RAW_DIR = RAW_DIR / "Textures" / "Eyes"
DECOMP_DIR = REPO_ROOT / "opengoal" / "decompiler_out"
DOCS_JSON_OUT = REPO_ROOT / "docs" / "assets" / "upgrade_tracker.json"
CSV_OUT = PACK_ROOT / "ASSET_UPGRADE_TRACKER.csv"
XLSX_OUT = PACK_ROOT / "ASSET_UPGRADE_TRACKER.xlsx"
README_OUT = PACK_ROOT / "README.md"

GAME_LABELS = {
    "jak1": "Jak 1",
    "jak2": "Jak II",
    "jak3": "Jak 3",
    "jakx": "Jak X",
    "shared": "Shared",
}

CAT_LABELS = {
    "hero": "Hero",
    "npc": "Cast / NPC",
    "boss": "Boss",
    "mob": "Mob / Enemy",
    "vehicle": "Vehicle / Mesh",
    "prop": "Prop / Collectable",
    "foliage": "Foliage Mesh",
    "eyes": "Eyes",
    "world_tex": "World Texture Pack",
}

# Expected canonical repo-relative pack paths (always unified layout for docs/CSV)
GAME_PACK_PATHS = {
    "jak1": {
        "chars": "TextureUpgradePack/Jak1/Characters_And_Mobs",
        "world": "TextureUpgradePack/Jak1/World_Textures",
    },
    "jak2": {
        "chars": "TextureUpgradePack/Jak2/Characters_And_Mobs",
        "world": "TextureUpgradePack/Jak2/World_Textures",
    },
    "jak3": {
        "chars": "TextureUpgradePack/Jak3/Characters_And_Mobs",
        "world": "TextureUpgradePack/Jak3/World_Textures",
    },
    "jakx": {
        "chars": "TextureUpgradePack/JakX/Characters_And_Drivers",
        "world": "TextureUpgradePack/JakX/World_And_Vehicle_Textures",
    },
}

JAK2_VEHICLES = [
    "bikea", "bikeb", "bikec", "cara", "carb", "carc", "crimson-bike",
    "hellcat", "helldog", "paddy-wagon", "barge", "errol-racer",
    "race-bike-b", "race-bike-c",
]
JAK3_VEHICLES = [
    "fox", "toad", "turtle", "snake", "scorpion", "rhino", "catapult",
    "interceptor", "interceptor-b", "faccar", "kg-pickup", "newbike",
    "bikea", "bikeb", "bikec", "cara", "carb", "carc", "hellcat", "barge",
]


def _png_dimensions(path: Path) -> tuple[int, int] | None:
    """Read PNG width/height directly from the IHDR header (no PIL required)."""
    try:
        with path.open("rb") as fh:
            hdr = fh.read(24)
        if len(hdr) < 24 or hdr[:8] != b"\x89PNG\r\n\x1a\n" or hdr[12:16] != b"IHDR":
            return None
        w = int.from_bytes(hdr[16:20], "big")
        h = int.from_bytes(hdr[20:24], "big")
        return (w, h)
    except OSError:
        return None


def _res_label(dim: tuple[int, int] | None) -> str:
    if not dim:
        return ""
    w, h = dim
    hi = max(w, h)
    if hi >= 8000:
        return f"8K ({w}x{h})"
    if hi >= 4000:
        return f"4K ({w}x{h})"
    if hi >= 2000:
        return f"2K ({w}x{h})"
    if hi >= 1000:
        return f"1K ({w}x{h})"
    return f"{w}x{h}"


def _find_nano_file(char_dir: Path) -> Path | None:
    if not char_dir.is_dir():
        return None
    for name in ("02_ortho_turnaround_nano.png", "02_ortho_turnaround_nano.jpg"):
        p = char_dir / name
        if p.is_file():
            return p
    # Also accept UUID AI Studio outputs (excluding input/ortho/comparison/preview)
    candidates = []
    for p in char_dir.iterdir():
        if not p.is_file() or p.suffix.lower() not in (".png", ".jpg", ".jpeg", ".webp"):
            continue
        low = p.name.lower()
        if any(k in low for k in ("input", "comparison", "preview", "reference", "contact", "debug", "aligned")):
            continue
        if p.stat().st_size > 200_000:
            candidates.append(p)
    return max(candidates, key=lambda x: x.stat().st_mtime) if candidates else None


def _human_title(slug: str) -> str:
    return " ".join(w.upper() if w.lower() in ("kg", "dm", "dp", "mh", "og", "hr", "ui", "hud") else w.capitalize() for w in slug.replace("_", "-").split("-") if w)


def collect_characters() -> list[dict]:
    items: list[dict] = []

    game_configs = [
        ("jak1", cnp.CHARACTER_REGISTRY, JAK1_CHARS_DIR, RAW_DIR / "Textures" / "CharacterHybrid"),
        ("jak2", tcp.build_registry("jak2")[0], JAK2_CHARS_DIR, RAW_DIR / "Textures" / "CharacterHybrid_Jak2"),
        ("jak3", tcp.build_registry("jak3")[0], JAK3_CHARS_DIR, RAW_DIR / "Textures" / "CharacterHybrid_Jak3"),
        ("jakx", jxp.build_jakx_registry()[0], JAKX_CHARS_DIR, RAW_DIR / "Textures" / "CharacterHybrid_JakX"),
    ]

    # Build reverse map from canonical (game, char_id) -> list of games sharing this identical mesh
    shared_by_canon: dict[tuple[str, str], list[str]] = defaultdict(list)
    for (dg, _did), canon in tcp.SHARED_DUPLICATE_MAP.items():
        if dg != canon[0]:
            lbl = GAME_LABELS.get(dg, dg)
            if lbl not in shared_by_canon[canon]:
                shared_by_canon[canon].append(lbl)

    for game, specs, chars_dir, hybrid_dir in game_configs:
        pack_base = GAME_PACK_PATHS[game]["chars"]
        for cid, sp in sorted(specs.items(), key=lambda kv: (kv[1].category, kv[0])):
            char_dir = chars_dir / cid
            input_png = char_dir / "02_ortho_turnaround_input.png"
            nano_file = _find_nano_file(char_dir)

            bc_files = []
            hsub = hybrid_dir / cid
            if hsub.is_dir():
                bc_files = sorted(hsub.glob("*_BC.png"))

            notes_parts: list[str] = []
            if bc_files:
                status = "Complete"
                res = _res_label(_png_dimensions(bc_files[0]))
                if game == "jak1" and cid == "jak":
                    notes_parts.append("V15 Pure V2 + 3D hardware + 4K PBR")
                else:
                    notes_parts.append("Staged 4K/8K PBR maps in RawAssets")
                if (RAW_DIR / "HighResTrilogy" / game / f"{cid}.glb").is_file():
                    notes_parts.append("HighResTrilogy mesh swap")
            elif nano_file is not None:
                status = "Nano Ready"
                res = _res_label(_png_dimensions(nano_file)) if nano_file.suffix.lower() == ".png" else "Turnaround Image"
                notes_parts.append("Turnaround image present; pending projection/staging")
            elif input_png.is_file():
                status = "Pack Ready"
                res = _res_label(_png_dimensions(input_png))
                notes_parts.append("02_ortho_turnaround_input.png + prompt ready")
            else:
                status = "Pending"
                res = ""
                notes_parts.append("Awaiting ortho turnaround render")

            extra_games = shared_by_canon.get((game, cid))
            if extra_games:
                notes_parts.append(f"Shared mesh with {', '.join(extra_games)} (1 turnaround upgrades both)")

            items.append({
                "id": f"{game}:char:{cid}",
                "name": sp.display_name,
                "game": GAME_LABELS[game],
                "game_key": game,
                "category": CAT_LABELS.get(sp.category, sp.category.title()),
                "asset_type": "character",
                "status": status,
                "resolution": res,
                "pack_path": f"{pack_base}/{cid}",
                "texture_count": 1,
                "notes": "; ".join(notes_parts),
            })

    return items


def collect_meshes_and_vehicles() -> list[dict]:
    items: list[dict] = []

    # Upgraded Jak 1 Collectables & Foliage
    for folder, cat_key, label_prefix in (
        (RAW_DIR / "Collectables", "prop", "Collectable"),
        (RAW_DIR / "FoliageKit", "foliage", "Foliage"),
    ):
        if folder.is_dir():
            for glb in sorted(folder.glob("*.glb")):
                kb = round(glb.stat().st_size / 1024, 1)
                items.append({
                    "id": f"jak1:{cat_key}:{glb.stem}",
                    "name": _human_title(glb.stem.replace("_Aligned", "").replace("_Clean", "")),
                    "game": "Jak 1",
                    "game_key": "jak1",
                    "category": CAT_LABELS[cat_key],
                    "asset_type": "mesh",
                    "status": "Complete",
                    "resolution": f"{kb} KB GLB",
                    "pack_path": f"JakHybridUE/RawAssets/{folder.name}/{glb.name}",
                    "texture_count": 1,
                    "notes": f"Bundled upgraded {label_prefix.lower()} mesh in Git repo",
                })

    # Jak 2 & Jak 3 Vehicles
    for game, keys in (("jak2", JAK2_VEHICLES), ("jak3", JAK3_VEHICLES)):
        lvls = DECOMP_DIR / game / "levels"
        for k in keys:
            hits = list(lvls.glob(f"*/{k}-lod0.glb")) if lvls.is_dir() else []
            if not hits:
                continue
            src = max(hits, key=lambda p: p.stat().st_size)
            items.append({
                "id": f"{game}:vehicle:{k}",
                "name": _human_title(k),
                "game": GAME_LABELS[game],
                "game_key": game,
                "category": CAT_LABELS["vehicle"],
                "asset_type": "vehicle",
                "status": "Pack Ready",
                "resolution": f"{round(src.stat().st_size / 1024)} KB GLB",
                "pack_path": GAME_PACK_PATHS[game]["world"],
                "texture_count": 1,
                "notes": f"Level '{src.parent.name}'; vehicle textures included in World_Textures pack",
            })

    # Jak X Customizable Vehicles (discover *-chassis)
    jx_lvls = DECOMP_DIR / "jakx" / "levels"
    if jx_lvls.is_dir():
        chassis_map: dict[str, Path] = {}
        for p in jx_lvls.glob("*/*-chassis-lod0.glb"):
            car = p.stem.replace("-chassis-lod0", "")
            if car not in chassis_map or p.stat().st_size > chassis_map[car].stat().st_size:
                chassis_map[car] = p
        for car in sorted(chassis_map):
            src = chassis_map[car]
            items.append({
                "id": f"jakx:vehicle:{car}",
                "name": f"{_human_title(car)} (Race Vehicle)",
                "game": "Jak X",
                "game_key": "jakx",
                "category": CAT_LABELS["vehicle"],
                "asset_type": "vehicle",
                "status": "Pack Ready",
                "resolution": f"{round(src.stat().st_size / 1024)} KB GLB",
                "pack_path": f"{GAME_PACK_PATHS['jakx']['world']}/01_Vehicles_And_Characters",
                "texture_count": 1,
                "notes": f"Dynamic paint layers in Vehicles_Paint_Layers*; chassis from '{src.parent.name}'",
            })

    return items


def collect_eyes() -> list[dict]:
    items: list[dict] = []
    manifest_p = EYES_PACK_DIR / "ALL_EYES_GRID_MANIFEST.json"
    cells_by_name: dict[str, dict] = {}
    if manifest_p.is_file():
        data = json.loads(manifest_p.read_text(encoding="utf-8"))
        for c in data.get("cells", []):
            cells_by_name[c["filename"]] = c

    eye_files = sorted(EYES_RAW_DIR.glob("*.png")) if EYES_RAW_DIR.is_dir() else []
    for ef in eye_files:
        if ef.name.startswith("_"):
            continue
        dim = _png_dimensions(ef)
        hi = max(dim) if dim else 0
        c = cells_by_name.get(ef.name)
        in_atlas = c is not None
        status = "Complete" if hi >= 1024 else ("Pack Ready" if in_atlas else "Pending")
        note = "HD eye ready" if hi >= 1024 else (
            f"8x8 Atlas cell ({c['row']},{c['col']}) in EyesUpgradePack" if in_atlas else "Authentic PS2 extract"
        )
        items.append({
            "id": f"shared:eye:{ef.stem}",
            "name": _human_title(ef.stem),
            "game": "Shared",
            "game_key": "shared",
            "category": CAT_LABELS["eyes"],
            "asset_type": "eye",
            "status": status,
            "resolution": _res_label(dim),
            "pack_path": "TextureUpgradePack/Shared/EyesUpgradePack",
            "texture_count": 1,
            "notes": note,
        })
    return items


def _count_pngs(directory: Path) -> int:
    return sum(1 for _ in directory.rglob("*.png")) if directory.is_dir() else 0


def collect_world_texture_packs() -> list[dict]:
    items: list[dict] = []
    game_dirs = [
        ("jak1", JAK1_WORLD_DIR),
        ("jak2", JAK2_WORLD_DIR),
        ("jak3", JAK3_WORLD_DIR),
        ("jakx", JAKX_WORLD_DIR),
    ]

    for game, wdir in game_dirs:
        if not wdir.is_dir():
            continue
        rel_base = GAME_PACK_PATHS[game]["world"]
        for top in sorted(x for x in wdir.iterdir() if x.is_dir()):
            tname = top.name
            # Skip pure dedup/skipped archives from contributor claim list
            if tname.startswith("_Deduplicated_") or tname.startswith("_Skipped_") or tname.startswith("_Shared_"):
                continue

            if tname.startswith("_Already_Upscaled_"):
                # Summarize already-upscaled batches as Complete
                if tname == "_Already_Upscaled_Originals_Archive":
                    continue
                cnt = _count_pngs(top)
                if cnt == 0:
                    continue
                items.append({
                    "id": f"{game}:world:{tname.lower()}",
                    "name": _human_title(tname.replace("_Already_Upscaled_", "") + " (Upscaled)"),
                    "game": GAME_LABELS[game],
                    "game_key": game,
                    "category": CAT_LABELS["world_tex"],
                    "asset_type": "world_tex",
                    "status": "Complete",
                    "resolution": f"{cnt} PNGs",
                    "pack_path": f"{rel_base}/{tname}",
                    "texture_count": cnt,
                    "notes": "Already upgraded and wired into RawAssets / UE5",
                })
                continue

            if tname == "05_UE5_Custom_And_Procedural":
                cnt = _count_pngs(top)
                if cnt:
                    items.append({
                        "id": f"{game}:world:ue5_custom",
                        "name": "UE5 Custom & Procedural Maps",
                        "game": GAME_LABELS[game],
                        "game_key": game,
                        "category": CAT_LABELS["world_tex"],
                        "asset_type": "world_tex",
                        "status": "Complete",
                        "resolution": f"{cnt} PNGs",
                        "pack_path": f"{rel_base}/{tname}",
                        "texture_count": cnt,
                        "notes": "Custom procedural/PBR textures already built",
                    })
                continue

            if tname == "06_PS2_Envmap_Shininess_Masks":
                # Not a primary upscale target; skip from main claimable queue
                continue

            # Expand subfolders (levels, priority hubs, vehicle categories, UI groups)
            subs = sorted(s for s in top.iterdir() if s.is_dir())
            if subs and tname in ("00_Priority_Cliffs_Walls_And_Ground", "01_Vehicles_And_Characters", "02_Global_Shared", "03_UI_HUD_And_Screens", "04_Levels"):
                for sub in subs:
                    cnt = _count_pngs(sub)
                    if cnt == 0:
                        continue
                    items.append({
                        "id": f"{game}:world:{tname}:{sub.name}",
                        "name": f"{_human_title(tname.split('_', 1)[1] if '_' in tname else tname)} — {_human_title(sub.name)}",
                        "game": GAME_LABELS[game],
                        "game_key": game,
                        "category": CAT_LABELS["world_tex"],
                        "asset_type": "world_tex",
                        "status": "Pack Ready",
                        "resolution": f"{cnt} PNGs",
                        "pack_path": f"{rel_base}/{tname}/{sub.name}",
                        "texture_count": cnt,
                        "notes": "Upscale matching exact filename(s) & preserve alpha",
                    })
                # Count any loose PNGs directly under top
                loose = sum(1 for f in top.iterdir() if f.is_file() and f.suffix.lower() == ".png")
                if loose:
                    items.append({
                        "id": f"{game}:world:{tname}:root",
                        "name": f"{_human_title(tname.split('_', 1)[1] if '_' in tname else tname)} — Misc",
                        "game": GAME_LABELS[game],
                        "game_key": game,
                        "category": CAT_LABELS["world_tex"],
                        "asset_type": "world_tex",
                        "status": "Pack Ready",
                        "resolution": f"{loose} PNGs",
                        "pack_path": f"{rel_base}/{tname}",
                        "texture_count": loose,
                        "notes": "Top-level PNGs; preserve exact filename & alpha",
                    })
            else:
                cnt = _count_pngs(top)
                if cnt == 0:
                    continue
                items.append({
                    "id": f"{game}:world:{tname}",
                    "name": _human_title(tname),
                    "game": GAME_LABELS[game],
                    "game_key": game,
                    "category": CAT_LABELS["world_tex"],
                    "asset_type": "world_tex",
                    "status": "Pack Ready",
                    "resolution": f"{cnt} PNGs",
                    "pack_path": f"{rel_base}/{tname}",
                    "texture_count": cnt,
                    "notes": "Upscale matching exact filename(s) & preserve alpha",
                })

    return items


def build_summary(items: list[dict]) -> dict:
    overall_status = Counter(i["status"] for i in items)
    by_game: dict[str, dict] = {}
    for gk in ("jak1", "jak2", "jak3", "jakx", "shared"):
        g_items = [i for i in items if i["game_key"] == gk]
        if not g_items:
            continue
        chars = [i for i in g_items if i["asset_type"] == "character"]
        world = [i for i in g_items if i["asset_type"] == "world_tex"]
        meshes = [i for i in g_items if i["asset_type"] in ("mesh", "vehicle")]
        eyes = [i for i in g_items if i["asset_type"] == "eye"]
        by_game[gk] = {
            "label": GAME_LABELS[gk],
            "total_items": len(g_items),
            "complete_items": sum(1 for i in g_items if i["status"] == "Complete"),
            "outstanding_items": sum(1 for i in g_items if i["status"] != "Complete"),
            "chars_total": len(chars),
            "chars_complete": sum(1 for i in chars if i["status"] == "Complete"),
            "chars_nano_ready": sum(1 for i in chars if i["status"] == "Nano Ready"),
            "chars_pack_ready": sum(1 for i in chars if i["status"] == "Pack Ready"),
            "meshes_total": len(meshes),
            "meshes_complete": sum(1 for i in meshes if i["status"] == "Complete"),
            "eyes_total": len(eyes),
            "eyes_complete": sum(1 for i in eyes if i["status"] == "Complete"),
            "world_packs_total": len(world),
            "world_pngs_complete": sum(i["texture_count"] for i in world if i["status"] == "Complete"),
            "world_pngs_remaining": sum(i["texture_count"] for i in world if i["status"] != "Complete"),
        }

    world_all = [i for i in items if i["asset_type"] == "world_tex"]
    return {
        "total_items": len(items),
        "complete": overall_status["Complete"],
        "nano_ready": overall_status["Nano Ready"],
        "pack_ready": overall_status["Pack Ready"],
        "pending": overall_status["Pending"],
        "world_pngs_complete": sum(i["texture_count"] for i in world_all if i["status"] == "Complete"),
        "world_pngs_remaining": sum(i["texture_count"] for i in world_all if i["status"] != "Complete"),
        "by_game": by_game,
    }


def _col_letter(idx: int) -> str:
    """1-based column index -> Excel column letters."""
    out = ""
    while idx > 0:
        idx, rem = divmod(idx - 1, 26)
        out = chr(65 + rem) + out
    return out


def write_xlsx(path: Path, sheets: list[tuple[str, list[list]]]) -> None:
    """Write a clean, valid OOXML ``.xlsx`` workbook using only Python stdlib."""
    shared_strings: list[str] = []
    ss_index: dict[str, int] = {}

    def get_ss(val: str) -> int:
        if val not in ss_index:
            ss_index[val] = len(shared_strings)
            shared_strings.append(val)
        return ss_index[val]

    sheet_xmls: list[str] = []
    for _sname, rows in sheets:
        # Compute column widths
        col_widths: dict[int, int] = defaultdict(lambda: 12)
        for row in rows:
            for ci, val in enumerate(row, 1):
                s = str(val)
                col_widths[ci] = min(64, max(col_widths[ci], len(s) + 3))

        cols_xml = "".join(
            f'<col min="{ci}" max="{ci}" width="{col_widths[ci]}" customWidth="1"/>'
            for ci in sorted(col_widths)
        )
        rows_xml_parts: list[str] = []
        for ri, row in enumerate(rows, 1):
            style = "1" if ri == 1 else "0"
            cells: list[str] = []
            for ci, val in enumerate(row, 1):
                ref = f"{_col_letter(ci)}{ri}"
                if isinstance(val, (int, float)) and not isinstance(val, bool) and ri > 1:
                    cells.append(f'<c r="{ref}" s="{style}"><v>{val}</v></c>')
                else:
                    idx = get_ss(str(val))
                    cells.append(f'<c r="{ref}" t="s" s="{style}"><v>{idx}</v></c>')
            rows_xml_parts.append(f'<row r="{ri}">{"".join(cells)}</row>')

        last_col = _col_letter(max((len(r) for r in rows), default=1))
        last_row = max(1, len(rows))
        sheet_xml = (
            '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
            '<worksheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main">'
            '<sheetViews><sheetView workbookViewId="0">'
            '<pane ySplit="1" topLeftCell="A2" activePane="bottomLeft" state="frozen"/>'
            '</sheetView></sheetViews>'
            f'<cols>{cols_xml}</cols>'
            f'<sheetData>{"".join(rows_xml_parts)}</sheetData>'
            f'<autoFilter ref="A1:{last_col}{last_row}"/>'
            '</worksheet>'
        )
        sheet_xmls.append(sheet_xml)

    ss_items = "".join(
        f'<si><t xml:space="preserve">{xml_escape(s)}</t></si>' for s in shared_strings
    )
    shared_strings_xml = (
        '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
        f'<sst xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main" '
        f'count="{len(shared_strings)}" uniqueCount="{len(shared_strings)}">'
        f'{ss_items}</sst>'
    )

    styles_xml = (
        '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
        '<styleSheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main">'
        '<fonts count="2">'
        '<font><sz val="11"/><name val="Calibri"/></font>'
        '<font><b/><sz val="11"/><color rgb="FFFFFFFF"/><name val="Calibri"/></font>'
        '</fonts>'
        '<fills count="3">'
        '<fill><patternFill patternType="none"/></fill>'
        '<fill><patternFill patternType="gray125"/></fill>'
        '<fill><patternFill patternType="solid"><fgColor rgb="FF1E293B"/></patternFill></fill>'
        '</fills>'
        '<borders count="1"><border><left/><right/><top/><bottom/><diagonal/></border></borders>'
        '<cellStyleXfs count="1"><xf numFmtId="0" fontId="0" fillId="0" borderId="0"/></cellStyleXfs>'
        '<cellXfs count="2">'
        '<xf numFmtId="0" fontId="0" fillId="0" borderId="0" xfId="0"/>'
        '<xf numFmtId="0" fontId="1" fillId="2" borderId="0" xfId="0" applyFont="1" applyFill="1"/>'
        '</cellXfs>'
        '</styleSheet>'
    )

    workbook_sheets_xml = "".join(
        f'<sheet name="{xml_escape(sname[:31])}" sheetId="{i}" r:id="rId{i}"/>'
        for i, (sname, _) in enumerate(sheets, 1)
    )
    workbook_xml = (
        '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
        '<workbook xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main" '
        'xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships">'
        f'<sheets>{workbook_sheets_xml}</sheets></workbook>'
    )

    wb_rels_xml = (
        '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
        '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
        + "".join(
            f'<Relationship Id="rId{i}" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet" Target="worksheets/sheet{i}.xml"/>'
            for i in range(1, len(sheets) + 1)
        )
        + f'<Relationship Id="rId{len(sheets) + 1}" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles" Target="styles.xml"/>'
        + f'<Relationship Id="rId{len(sheets) + 2}" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/sharedStrings" Target="sharedStrings.xml"/>'
        + '</Relationships>'
    )

    root_rels_xml = (
        '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
        '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
        '<Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument" Target="xl/workbook.xml"/>'
        '</Relationships>'
    )

    content_types_xml = (
        '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
        '<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">'
        '<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>'
        '<Default Extension="xml" ContentType="application/xml"/>'
        '<Override PartName="/xl/workbook.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml"/>'
        '<Override PartName="/xl/styles.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml"/>'
        '<Override PartName="/xl/sharedStrings.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.sharedStrings+xml"/>'
        + "".join(
            f'<Override PartName="/xl/worksheets/sheet{i}.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml"/>'
            for i in range(1, len(sheets) + 1)
        )
        + '</Types>'
    )

    path.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(path, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        zf.writestr("[Content_Types].xml", content_types_xml)
        zf.writestr("_rels/.rels", root_rels_xml)
        zf.writestr("xl/workbook.xml", workbook_xml)
        zf.writestr("xl/_rels/workbook.xml.rels", wb_rels_xml)
        zf.writestr("xl/styles.xml", styles_xml)
        zf.writestr("xl/sharedStrings.xml", shared_strings_xml)
        for i, sxml in enumerate(sheet_xmls, 1):
            zf.writestr(f"xl/worksheets/sheet{i}.xml", sxml)


def write_readme(summary: dict, generated_at: str) -> None:
    by_g = summary["by_game"]
    lines = [
        "# Jak & Daxter Trilogy Remaster + Jak X — Unified Texture Upgrade Pack",
        "",
        f"Last generated: `{generated_at}`",
        "",
        "> **Check the live tracker before starting** so nobody duplicates work:",
        "> https://mr-duyms.github.io/Jak-and-Daxter-Trilogy-Remaster/tracker.html",
        "> (This folder also includes `ASSET_UPGRADE_TRACKER.xlsx` and `ASSET_UPGRADE_TRACKER.csv` generated from the exact same data.)",
        "",
        "## Folder Layout",
        "",
        "```text",
        "TextureUpgradePack/",
        "├── README.md",
        "├── ASSET_UPGRADE_TRACKER.xlsx",
        "├── ASSET_UPGRADE_TRACKER.csv",
        "├── Jak1/",
        "│   ├── Characters_And_Mobs/          # 71 heroes, NPCs, bosses & mobs (turnarounds + prompts)",
        "│   ├── World_Textures/               # Active world, UI & priority textures",
        "│   └── Jak1_Outfit_Tool/             # Jak 1 swatch/UV guide starter kit",
        "├── Jak2/",
        "│   ├── Characters_And_Mobs/          # Cast, Metal Heads, Krimson bots, bosses & citizens",
        "│   └── World_Textures/               # Active world textures by priority hub & level",
        "├── Jak3/",
        "│   ├── Characters_And_Mobs/          # Cast, Metal Heads, Dark Makers, KG bots, bosses & citizens",
        "│   └── World_Textures/               # Active world textures by priority hub & level",
        "├── JakX/",
        "│   ├── Characters_And_Drivers/       # 22 racers & cutscene characters",
        "│   └── World_And_Vehicle_Textures/   # Tracks, props, vehicles & customizable paint layers",
        "└── Shared/",
        "    └── EyesUpgradePack/              # Single 4096×4096 8×8 atlas containing all 52 eye textures",
        "```",
        "",
        "## Progress Snapshot",
        "",
        "| Game | Characters & Mobs Complete | Characters & Mobs Outstanding | World Texture PNGs Remaining |",
        "|---|---:|---:|---:|",
    ]
    for gk in ("jak1", "jak2", "jak3", "jakx"):
        if gk not in by_g:
            continue
        g = by_g[gk]
        out_c = g["chars_total"] - g["chars_complete"]
        lines.append(
            f"| **{g['label']}** | {g['chars_complete']} / {g['chars_total']} | {out_c} | {g['world_pngs_remaining']:,} |"
        )
    if "shared" in by_g:
        g = by_g["shared"]
        lines.append(f"| **Shared Eyes** | {g['eyes_complete']} / {g['eyes_total']} | {g['eyes_total'] - g['eyes_complete']} | — |")

    lines += [
        "",
        "## How to Help Upgrade Textures",
        "",
        "### 1. Claim an Asset First",
        "Open the live website tracker (`tracker.html`), filter by game/category/status, and click **Claim / Submit** on any `Pack Ready` row. That opens a quick GitHub issue so everyone sees what is being worked on.",
        "",
        "### 2. World, Prop & Vehicle Textures (`World_Textures/`)",
        "- Pick a folder (for example `Jak2/World_Textures/00_Priority_Cliffs_Walls_And_Ground/01_Haven_City_Hub/`).",
        "- Upscale **at 4× or 8×** (avoid adding fake lighting/shadows — keep albedo flat & clean).",
        "- **Keep the exact original filename** (e.g., `vil-beachrock.png`) and **preserve transparency** on alpha-masked PNGs (foliage, grates, decals).",
        "- Never re-save flat opaque textures with modified alpha; our pipeline handles PS2 alpha flags automatically.",
        "- **Zero-downscale formula:** World surfaces preserve full power-of-2 resolution up to **8K** (`4096×4096` stays `4K`, `5760×2880 → 4096×2048`, `8192×2048` stays `8K×2K`) with 4-octave PBR (`ORM.B = Height` for POM) and `TEXTUREGROUP_WORLD` streaming. Seamless terrain with large PS2 tiles (`>= 4 m/tile`) uses `UVTilingScale` (`1.35–2.0×`) for crisp texel density.",
        "",
        "### 3. Characters, Bosses, Mobs & Drivers (`Characters_And_Mobs/`)",
        "- Open the game's `PROMPTS_ALL_*.md` file for the ready-to-use prompt and exact upload/output paths.",
        "- Upload `<char_id>/02_ortho_turnaround_input.png` (4-view orthographic sheet: Front, Back, Left, Right on neutral grey).",
        "- **Optional in-game idle stance:** For mobs whose bind pose looks awkward, most Jak II & Jak 3 mobs/bosses/citizens also include `<char_id>/03_ortho_idle_stance_input.png` posed from their authentic in-game idle animation (use it as a reference or upgrade it directly and save as `<char_id>/03_ortho_idle_stance_nano.png`).",
        "- Keep the **exact same silhouette, pose, and framing** when generating or painting your **8K** (preferred) or 4K upgrade.",
        "- Save the upgraded sheet as `<char_id>/02_ortho_turnaround_nano.png`.",
        "- **Zero-downscale formula:** 4-view `8192×8192` turnarounds auto-bake at full **`8192×8192`** PBR atlas resolution (`--atlas-size 0`); `<=4K` turnarounds bake at **`4096×4096`**.",
        "",
        "### 4. All 52 Eyes (`Shared/EyesUpgradePack/`)",
        "- Upload `ALL_EYES_FOR_NANO_BANANA.png` (4096×4096 8×8 grid) with the prompt from `PROMPTS_ALL_EYES.md`, using `ALL_EYES_LABELED_REFERENCE.png` to double-check every cell.",
        "- Do **not** shift, resize, or crop cells — our slicer reads the exact 8×8 grid back into all 52 individual eye textures.",
        "",
        "### 5. Submitting Your Work",
        "- **Zip only the upgraded files** (preserving their relative folder path inside `TextureUpgradePack/`).",
        "- Share the link in Discord `#playtest-feedback` or attach/link it on your claimed GitHub issue.",
        "- Read `CONTRIBUTING.md` and `CONTRIBUTOR_AGREEMENT.md` in the GitHub repo before submitting.",
        "",
        "## Legal / Privacy Note",
        "This pack contains extracted game textures for volunteer, non-commercial fan remastering only. Never upload raw game assets, PS2 ISOs, or Google Drive links to the public GitHub repository.",
        "",
    ]
    README_OUT.parent.mkdir(parents=True, exist_ok=True)
    README_OUT.write_text("\n".join(lines), encoding="utf-8")


def main() -> int:
    generated_at = datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    items: list[dict] = []
    items.extend(collect_characters())
    items.extend(collect_meshes_and_vehicles())
    items.extend(collect_eyes())
    items.extend(collect_world_texture_packs())

    # Deterministic clean sort: Game -> Category -> Status -> Name
    game_order = {"jak1": 0, "jak2": 1, "jak3": 2, "jakx": 3, "shared": 4}
    status_order = {"Pack Ready": 0, "Nano Ready": 1, "Pending": 2, "Complete": 3}
    items.sort(key=lambda x: (game_order.get(x["game_key"], 9), x["category"], status_order.get(x["status"], 9), x["name"].lower()))

    summary = build_summary(items)

    # 1. Website JSON
    payload = {
        "generated_at": generated_at,
        "summary": summary,
        "items": items,
    }
    DOCS_JSON_OUT.parent.mkdir(parents=True, exist_ok=True)
    DOCS_JSON_OUT.write_text(json.dumps(payload, indent=2) + "\n", encoding="utf-8")

    # 2. CSV (UTF-8 BOM so Excel opens cleanly)
    headers = ["ID", "Name", "Game", "Category", "Type", "Status", "Resolution / Count", "Texture Count", "Pack Path", "Notes"]
    CSV_OUT.parent.mkdir(parents=True, exist_ok=True)
    with CSV_OUT.open("w", encoding="utf-8-sig", newline="") as fh:
        w = csv.writer(fh)
        w.writerow(headers)
        for it in items:
            w.writerow([
                it["id"], it["name"], it["game"], it["category"], it["asset_type"],
                it["status"], it["resolution"], it["texture_count"], it["pack_path"], it["notes"],
            ])

    # 3. XLSX Workbook
    def to_rows(subset: list[dict]) -> list[list]:
        out = [headers]
        for it in subset:
            out.append([
                it["id"], it["name"], it["game"], it["category"], it["asset_type"],
                it["status"], it["resolution"], it["texture_count"], it["pack_path"], it["notes"],
            ])
        return out

    summary_rows: list[list] = [
        ["Game", "Total Tracked Items", "Complete", "Outstanding", "Chars/Mobs Total", "Chars/Mobs Complete", "World PNGs Complete", "World PNGs Remaining"],
    ]
    for gk in ("jak1", "jak2", "jak3", "jakx", "shared"):
        if gk not in summary["by_game"]:
            continue
        g = summary["by_game"][gk]
        summary_rows.append([
            g["label"], g["total_items"], g["complete_items"], g["outstanding_items"],
            g["chars_total"], g["chars_complete"], g["world_pngs_complete"], g["world_pngs_remaining"],
        ])
    summary_rows.append([
        "TOTAL", summary["total_items"], summary["complete"], summary["total_items"] - summary["complete"],
        sum(g["chars_total"] for g in summary["by_game"].values()),
        sum(g["chars_complete"] for g in summary["by_game"].values()),
        summary["world_pngs_complete"], summary["world_pngs_remaining"],
    ])

    sheets = [
        ("Summary", summary_rows),
        ("Characters & Mobs", to_rows([i for i in items if i["asset_type"] == "character"])),
        ("Vehicles & Meshes", to_rows([i for i in items if i["asset_type"] in ("mesh", "vehicle")])),
        ("Eyes", to_rows([i for i in items if i["asset_type"] == "eye"])),
        ("World Texture Packs", to_rows([i for i in items if i["asset_type"] == "world_tex"])),
    ]
    write_xlsx(XLSX_OUT, sheets)

    # 4. README.md
    write_readme(summary, generated_at)

    print(json.dumps({
        "generated_at": generated_at,
        "json": str(DOCS_JSON_OUT.relative_to(REPO_ROOT)),
        "csv": str(CSV_OUT.relative_to(REPO_ROOT)),
        "xlsx": str(XLSX_OUT.relative_to(REPO_ROOT)),
        "readme": str(README_OUT.relative_to(REPO_ROOT)),
        "summary": summary,
    }, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
