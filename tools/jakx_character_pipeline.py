"""Jak X: Combat Racing character model turnaround & Hybrid PBR upgrade pack pipeline.

Standalone companion to `tools/trilogy_character_pipeline.py` (reuses its ortho renderer,
contact-sheet builder, prompt exporter, and projection/staging stages without modifying it).

Generates:
  - `JakTextureTool/CharacterNanoPipeline_JakX/<char_id>/02_ortho_turnaround_input.png`
  - `JakTextureTool/CharacterNanoPipeline_JakX/PROMPTS_ALL_JAKX.md`
  - `JakTextureTool/CharacterNanoPipeline_JakX/_ALL_JAKX_CONTACT_SHEET_PART{A,B}.png`

Usage:
  python tools/jakx_character_pipeline.py --list
  blender.exe --background --python-exit-code 1 --python tools/jakx_character_pipeline.py -- --stage batch-ortho --skip-existing
  python tools/jakx_character_pipeline.py --stage export-prompts
  python tools/jakx_character_pipeline.py --stage contact-sheet
  blender.exe --background --python-exit-code 1 --python tools/jakx_character_pipeline.py -- --char jakd-hr-cred --stage project-hybrid
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]
TOOLS_DIR = REPO_ROOT / "tools"
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

import character_nano_pipeline as cnp  # noqa: E402
import trilogy_character_pipeline as tcp  # noqa: E402
from texture_pack_paths import JAKX_CHARS_DIR  # noqa: E402

GAME_KEY = "jakx"

tcp.GAME_CFG[GAME_KEY] = {
    "title": "Jak X: Combat Racing",
    "out_root": JAKX_CHARS_DIR,
    "hybrid_raw": tcp.RAW_DIR / "Textures" / "CharacterHybrid_JakX",
    "raw_sub": "JakX/MercActors",
    "ue_root": "/Game/JakX/MercActors",
    "prompts_md": "PROMPTS_ALL_JAKX.md",
    "sheet_prefix": "_ALL_JAKX",
}


def build_jakx_registry() -> tuple[dict[str, cnp.CharacterSpec], dict[str, tcp.TrilogyCharExtra]]:
    specs: dict[str, cnp.CharacterSpec] = {}
    extras: dict[str, tcp.TrilogyCharExtra] = {}

    def add(pair: tuple[cnp.CharacterSpec, tcp.TrilogyCharExtra]) -> None:
        sp, ex = pair
        specs[sp.char_id] = sp
        extras[sp.char_id] = ex

    # Note: Keep prompt descriptions free of safety-filter trigger words.
    # --- Heroes (4) ---
    add(tcp._spec(
        GAME_KEY, "jakd-hr-cred", "Combat Racer Hero",
        "stylized fair skin, spiky blonde-to-green hair strands, crimson scarf, weathered leather racing jacket with bronze chest and shoulder armor plating, fitted cream trousers, stitched gauntlets, racing boots, and ruby-lensed aviator goggles",
        model_key="jakd-hr-cred", category="hero", eye_tex="01_jak_eye.png",
    ))
    add(tcp._spec(
        GAME_KEY, "dax-hr-cred", "Ottsel Partner (Racing Outfit)",
        "detailed fiery orange-to-golden-yellow ottsel fur tufts, cream chest fur, sculpted snout with glossy dark nose tip, ear shading, fitted dark utility trousers, buckled racing belt, short fabric sleeves, and aviator goggles",
        model_key="dax-hr-cred", category="hero", eye_tex="02_daxter_eye.png", front_cam_dist=2.5,
    ))
    add(tcp._spec(
        GAME_KEY, "kei-hr-cred", "Chief Mechanic",
        "stylized warm skin, sculpted teal-green hair with headband, cropped mechanic jacket, fitted trousers, stitched leather belt and sandals, and translucent brass goggles",
        model_key="kei-hr-cred", category="hero", eye_tex="04_keira_eye.png",
        hide_mats=("torch", "keira-mask", "keira-maskbolt"),
        hide_bones=("maskstrap", "mask", "torch"),
        hide_mat_bone_islands=(
            ("keira-blackstrap", ("ltopstrap", "ltopstrap2", "rtopstrap", "rtopstrap2", "lbotstrap", "lbotstrap2", "rbotstrap", "rbotstrap2")),
        ),
    ))
    add(tcp._spec(
        GAME_KEY, "ratchet", "Guest Lombax Racer",
        "stylized golden-tan fur with warm tiger stripes along the tall pointed ears and head, crisp aviator pilot cap with dark goggles, rugged slate-and-amber armored racing harness, and fingerless pilot gloves",
        model_key="ratchet", category="hero", eye_tex="ratchet_eye.png", front_cam_dist=3.0,
    ))

    # --- Main Cast & Allies (9) ---
    add(tcp._spec(
        GAME_KEY, "ash-hr-cred", "Governor Racer",
        "tanned stylized skin, swept auburn-red bob hair, crimson-and-gold armored commander vest, fitted dark utility trousers, leather belt holster, and polished metal shoulder plates",
        model_key="ash-hr-cred", category="npc", eye_tex="ashelin_eye.png",
        hide_mats=("gunbarrel",), hide_bones=("gun",),
    ))
    add(tcp._spec(
        GAME_KEY, "tor-hr-cred", "Underground Commander Racer",
        "scarred fair skin, slicked dark ponytail, rugged olive-drab commander coat with metallic clasps, leather chest harness, utility boots, and dark trousers",
        model_key="tor-hr-cred", category="npc", eye_tex="torn_eye.png",
        hide_mats=("gunbarrel", "charhold"), hide_bones=("gun",),
    ))
    add(tcp._spec(
        GAME_KEY, "sig-hr-cred", "Wastelander Racer",
        "broad-shouldered dark-skinned wastelander shading, spiked mohawk, heavy brass-and-leather utility vest, studded bracers, armored greaves, and rugged boots",
        model_key="sig-hr-cred", category="npc", eye_tex="sig_eye.png",
        hide_mats=("sig-gun", "charhold"), hide_bones=("gun",),
    ))
    add(tcp._spec(
        GAME_KEY, "pec-hr-cred", "Macaw Announcer Racer",
        "vibrant tropical macaw plumage in scarlet red, cobalt blue, and golden yellow feathers, expressive white cheek patch, curved keratin beak, and clawed toes",
        model_key="pec-hr-cred", category="npc", eye_tex="pecker_eye.png", front_cam_dist=2.6,
    ))
    add(tcp._spec(
        GAME_KEY, "kle-hr-cred", "Gladiator Mechanic Racer",
        "weathered fair skin, bold brow and beard, heavy dark-steel and brass spiked shoulder armor, strapped leather chest harness, studded belt, cream shorts, and armored shin greaves",
        model_key="kle-hr-cred", category="npc", eye_tex="kleever_eye.png",
        hide_mats=("klever-gunmetal",), hide_bones=("gun",),
    ))
    add(tcp._spec(
        GAME_KEY, "ray-hr-cred", "Crime Boss Heir Racer",
        "stylized fair skin, dark olive aviator cap and goggles, tailored sage-green cropped jacket with high collar, light olive riding trousers, leather belt, and tall brown lace-up boots",
        model_key="ray-hr-cred", category="npc", eye_tex="rayn_eye.png",
    ))
    add(tcp._spec(
        GAME_KEY, "osmo", "Desert Outpost Racer",
        "stout elder mechanic with weathered fair skin, full white beard and swept white hair, emerald-green collared shirt under olive denim overalls with brass buttons, and sturdy brown boots",
        model_key="osmo", category="npc", eye_tex="osmo_eye.png", front_cam_dist=3.0,
    ))
    add(tcp._spec(
        GAME_KEY, "taryn", "City Resistance Racer",
        "warm stylized skin, swept slate-blue hair, fitted crimson sleeveless crop top, charcoal utility trousers with strapped knee guards, leather gloves, and crimson-trimmed boots",
        model_key="taryn", category="npc", eye_tex="taryn_eye.png", front_cam_dist=3.0,
    ))
    add(tcp._spec(
        GAME_KEY, "ximon", "Kras City Racer",
        "stylized fair skin, blonde ponytail under a crimson-and-tan cap, fitted teal short-sleeved racing tee, olive cargo shorts with utility belt, and dark strapped sandals",
        model_key="ximon", category="npc", eye_tex="ximon_eye.png", front_cam_dist=3.0,
    ))

    # --- Antagonists & Rival Racers (7) ---
    add(tcp._spec(
        GAME_KEY, "gtb-hr-cred", "Championship Host & Rival",
        "polished stylized skin, neatly combed blonde hair, flamboyant violet-purple pinstripe racing suit jacket with golden lapel trim, matching tailored trousers, orange necktie, and brown dress boots",
        model_key="gtb-hr-cred", category="boss", eye_tex="gtblitz_eye.png",
    ))
    add(tcp._spec(
        GAME_KEY, "raz-hr-cred", "Crimson-Coated Rival",
        "pale stylized skin, swept jet-black hair, tailored crimson long coat with dark collar and gold crest lapel, black fitted trousers, strapped gauntlets, and brown leather boots",
        model_key="raz-hr-cred", category="boss", eye_tex="razer_eye.png",
    ))
    add(tcp._spec(
        GAME_KEY, "ur8-hr-cred", "Heavy Battle Drone Racer",
        "glossy crimson-red and dark-charcoal mechanical chassis plating with brushed white accent panels, glowing blue optical sensor eye, riveted articulated joints, and heavy industrial foot clamps",
        model_key="ur8-hr-cred", category="boss", eye_tex="",
    ))
    add(tcp._spec(
        GAME_KEY, "kaeden", "Rival Syndicate Racer",
        "stern pale stylized skin, tall pointed ears, dark swept hood over flowing floor-length slate-blue draped robe revealing warm orange inner sleeves",
        model_key="kaeden", category="boss", eye_tex="kaeden_eye.png", front_cam_dist=3.0,
    ))
    add(tcp._spec(
        GAME_KEY, "tha-hr-cred", "Syndicate Enforcer A",
        "rugged stylized skin, stitched dark leather mask and metal brow strap, heavy matte-charcoal armored vest, brass buckles, cargo trousers, and heavy treaded boots",
        model_key="tha-hr-cred", category="boss", eye_tex="thuga_eye.png",
    ))
    add(tcp._spec(
        GAME_KEY, "thb-hr-cred", "Syndicate Enforcer B",
        "rugged stylized skin, riveted dark leather face mask with metallic straps, broad olive-and-iron plated jacket, leather utility harness, and sturdy boots",
        model_key="thb-hr-cred", category="boss", eye_tex="thuga_eye.png",
    ))
    add(tcp._spec(
        GAME_KEY, "thc-hr-cred", "Syndicate Enforcer C",
        "rugged stylized skin, scarred brow above dark leather mask and metallic clasps, layered slate-and-brown racing armor, stitched leather straps, and reinforced boots",
        model_key="thc-hr-cred", category="boss", eye_tex="thugc_eye.png",
    ))

    # --- City Cast (2) ---
    add(tcp._spec(
        GAME_KEY, "krasmale", "Kras City Patrol (Male)",
        "rugged stylized skin with dark eyepatch, crimson-and-slate helmet crest, weathered leather and bone-trimmed shoulder armor, heavy brown apron over blue tunic, strapped shin guards, and industrial tool pack",
        model_key="krasmale", category="mob", eye_tex="",
    ))
    add(tcp._spec(
        GAME_KEY, "krasfemale", "Kras City Patrol (Female)",
        "stylized warm skin, blonde tied-up hair, fitted pale-sage armored bodice with crimson neck scarf, layered leather-and-steel thigh plates, strapped greaves, and compact back-mounted equipment rig",
        model_key="krasfemale", category="mob", eye_tex="",
    ))

    return specs, extras


def configure_jakx_context() -> tuple[dict[str, cnp.CharacterSpec], dict[str, tcp.TrilogyCharExtra]]:
    cfg = tcp.GAME_CFG[GAME_KEY]
    specs, extras = build_jakx_registry()
    cnp.OUT_ROOT = cfg["out_root"]
    cnp.HYBRID_RAW_DIR = cfg["hybrid_raw"]
    cnp.CHARACTER_REGISTRY = specs

    def _jakx_source_glb(sp: cnp.CharacterSpec) -> Path:
        backup = cfg["out_root"] / sp.char_id / f"{sp.char_id}_orig_source.glb"
        if backup.is_file():
            return backup
        raw_p = tcp.RAW_DIR / sp.glb_rel
        if raw_p.is_file():
            return raw_p
        return tcp.SOURCE_GLB_BY_KEY[(GAME_KEY, sp.char_id)]

    cnp._source_glb = _jakx_source_glb
    return specs, extras


def main() -> int:
    raw_argv = sys.argv[sys.argv.index("--") + 1 :] if "--" in sys.argv else sys.argv[1:]
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--char", default=None)
    ap.add_argument("--chars", default=None)
    ap.add_argument("--skip-existing", action="store_true")
    ap.add_argument(
        "--stage",
        choices=(
            "ortho-input",
            "batch-ortho",
            "batch-project",
            "export-prompts",
            "contact-sheet",
            "project-hybrid",
            "verify-glb",
            "render-compare",
            "stage-assets",
            "print-prompt",
        ),
    )
    ap.add_argument("--nano-turn", default=None)
    args = ap.parse_args(raw_argv)

    specs, extras = configure_jakx_context()
    if args.list:
        for cid, sp in specs.items():
            src = tcp.SOURCE_GLB_BY_KEY[(GAME_KEY, cid)]
            print(f"  {cid:18s} | {sp.category:4s} | exists={src.is_file()} | {src.relative_to(REPO_ROOT).as_posix()}")
        return 0

    if not args.stage:
        ap.error("--stage is required unless --list is used.")

    if args.chars:
        wanted = [c.strip() for c in args.chars.split(",") if c.strip()]
        specs_filtered = [specs[c] for c in wanted]
    else:
        specs_filtered = list(specs.values())

    if args.stage == "export-prompts":
        tcp.export_prompts_trilogy(GAME_KEY, specs_filtered, extras)
        return 0

    if args.stage == "contact-sheet":
        tcp.build_contact_sheets(GAME_KEY, specs_filtered)
        return 0

    if args.stage == "batch-ortho":
        ok, skipped, failed = [], [], []
        for idx, sp in enumerate(specs_filtered, 1):
            dirs = cnp._char_dirs(sp)
            if args.skip_existing and dirs["input_sheet"].is_file() and (dirs["ortho"] / "ortho_meta.json").is_file():
                skipped.append(sp.char_id)
                print(f"[jakx {idx}/{len(specs_filtered)}] SKIP {sp.char_id}", flush=True)
                continue
            print(f"[jakx {idx}/{len(specs_filtered)}] START {sp.char_id}", flush=True)
            try:
                tcp.stage_ortho_trilogy(sp, extras[sp.char_id])
                ok.append(sp.char_id)
            except Exception as exc:
                failed.append((sp.char_id, str(exc)))
                print(f"[jakx {idx}/{len(specs_filtered)}] FAILED {sp.char_id}: {exc}", flush=True)
        print(f"[jakx:batch-ortho] DONE ok={len(ok)} skipped={len(skipped)} failed={len(failed)}", flush=True)
        for cid, err in failed:
            print(f"  FAIL {cid}: {err}", flush=True)
        return 1 if failed else 0

    if args.stage == "batch-project":
        cnp.stage_batch_project(specs_filtered)
        return 0

    if not args.char or args.char not in specs:
        ap.error(f"Unknown or missing --char for jakx: {args.char}")
    spec = specs[args.char]
    extra = extras[args.char]

    if args.stage == "print-prompt":
        print(cnp.build_turnaround_prompt(spec))
    elif args.stage == "ortho-input":
        tcp.stage_ortho_trilogy(spec, extra)
    elif args.stage == "project-hybrid":
        nano_p = cnp._resolve_nano_sheet(spec, args.nano_turn)
        cnp.stage_project_hybrid(spec, nano_p)
    elif args.stage == "verify-glb":
        cnp.stage_verify_glb(spec)
    elif args.stage == "render-compare":
        cnp.stage_render_compare(spec)
    elif args.stage == "stage-assets":
        cnp.stage_stage_assets(spec)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
