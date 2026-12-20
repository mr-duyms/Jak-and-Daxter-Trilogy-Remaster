"""Bake the 6 newly added 8K (8192x8192) character turnarounds onto their matching
high-res gameplay and cutscene meshes at full zero-downscale PBR atlas resolution
(`--atlas-size 0`, auto-resolving to 8192x8192 for 8K inputs and 4096x4096 for <=4K),
including Jak 1/2/3 horned Dark Jak and Jak 1/2/3/X Pants Daxter.

Usage:
  blender.exe --background --threads 8 --python-exit-code 1 `
    --python tools/apply_new_8k_batch_v10.py -- --atlas-size 0 --audit-dir <path>
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]
TOOLS_DIR = REPO_ROOT / "tools"
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

import apply_trilogy_8k_textures as b8k  # noqa: E402
import jakx_character_pipeline as jxp  # noqa: E402
import trilogy_character_pipeline as tcp  # noqa: E402

from texture_pack_paths import JAK2_CHARS_DIR, JAK3_CHARS_DIR, JAKX_CHARS_DIR  # noqa: E402

RAW_DIR = REPO_ROOT / "JakHybridUE" / "RawAssets"
HR_DIR = RAW_DIR / "HighResTrilogy"
JAK2_NANO = JAK2_CHARS_DIR
JAK3_NANO = JAK3_CHARS_DIR
JAKX_NANO = JAKX_CHARS_DIR


def _copy_tex_dir(src_dir: Path, dst_dir: Path, stem: str) -> None:
    import shutil
    dst_dir.mkdir(parents=True, exist_ok=True)
    for ch in ("BC", "N", "R", "M"):
        s = src_dir / f"{stem}_{ch}.png"
        if s.is_file():
            shutil.copy2(s, dst_dir / s.name)


def parse_args() -> argparse.Namespace:
    argv = sys.argv
    argv = argv[argv.index("--") + 1 :] if "--" in argv else []
    p = argparse.ArgumentParser()
    p.add_argument("--atlas-size", type=int, default=0, help="0 = auto zero-downscale (8192 for >4K inputs, 4096 for <=4K)")
    p.add_argument("--audit-dir", required=True)
    p.add_argument("--only", default="")
    p.add_argument("--summary-name", default="", help="Optional summary filename for parallel shard safety")
    return p.parse_args(argv)


def main() -> int:
    args = parse_args()
    audit_dir = Path(args.audit_dir).resolve()
    audit_dir.mkdir(parents=True, exist_ok=True)
    want = {x.strip() for x in args.only.split(",") if x.strip()}

    def _want(jid: str) -> bool:
        return (not want) or (jid in want)

    results: list[dict] = []
    # Re-use UV caches when multiple target GLBs share the exact same mesh topology
    j2_specs, _ = tcp._configure_game_context("jak2", include_shared_dupes=True)
    j3_specs, _ = tcp._configure_game_context("jak3", include_shared_dupes=True)
    jx_specs, _ = jxp.build_jakx_registry()

    def _safe_run(label: str, fn):
        try:
            r, _ = fn()
            r["status"] = "OK"
            results.append(r)
        except Exception as exc:
            print(f"  [WARN] {label} FAILED: {exc}", flush=True)
            results.append({"job_id": label, "status": "FAIL", "error": str(exc)})

    import trilogy_character_pipeline as _tcp
    import rebind_highres_trilogy_characters as _rbh
    _orig_del_mats = _tcp._delete_hidden_mats_bmesh

    def _del_mats_and_gun(char_obj, hide_mats):
        cnt = _orig_del_mats(char_obj, hide_mats)
        if hide_mats == cg_hide_mats:
            cnt += _rbh._delete_unwanted_faces(char_obj, (), (), ("gun",))
        return cnt

    cg_hide_mats = ("guntube", "gunmetal", "gunbolt", "gunleather", "gunstrap", "gunhandle")
    _tcp._delete_hidden_mats_bmesh = _del_mats_and_gun

    # 1. Jak 2 & 3 Crimson Guard (d5a550ba)
    cg_img = JAK2_NANO / "crimson-guard-highres" / "d5a550ba-0511-440c-9364-0c25318d086c.png"
    cg_ortho = JAK2_NANO / "crimson-guard-highres" / "ortho_views"
    cg_tex_j2 = RAW_DIR / "Textures" / "CharacterHybrid_Jak2" / "crimson-guard-highres"
    if _want("jak2:crimson-guard"):
        _safe_run(
            "jak2:crimson-guard",
            lambda: b8k._bake_one_job(
                job_id="jak2:crimson-guard",
                game="jak2",
                char_id="crimson-guard-highres",
                spec=j2_specs["crimson-guard-highres"],
                src_glb=HR_DIR / "jak2" / "crimson-guard.glb",
                ortho_dir=cg_ortho,
                nano_img_path=cg_img,
                out_hybrid_dir=JAK2_NANO / "crimson-guard-highres" / "hybrid",
                stage_glb_dst=HR_DIR / "jak2" / "crimson-guard_pbr.glb",
                stage_tex_dir=cg_tex_j2,
                hide_mats=cg_hide_mats,
                atlas_size=args.atlas_size,
                preview_out=audit_dir / "j2_crimson_guard.png",
            ),
        )
    if _want("jak2:crimson-guard-lowres"):
        _safe_run(
            "jak2:crimson-guard-lowres",
            lambda: b8k._bake_one_job(
                job_id="jak2:crimson-guard-lowres",
                game="jak2",
                char_id="crimson-guard-highres",
                spec=j2_specs["crimson-guard-highres"],
                src_glb=HR_DIR / "jak2" / "crimson-guard-lowres.glb",
                ortho_dir=cg_ortho,
                nano_img_path=cg_img,
                out_hybrid_dir=JAK2_NANO / "crimson-guard-highres" / "hybrid_lowres",
                stage_glb_dst=HR_DIR / "jak2" / "crimson-guard-lowres_pbr.glb",
                stage_tex_dir=None,
                hide_mats=cg_hide_mats,
                atlas_size=args.atlas_size,
                render_preview=False,
            ),
        )
    if _want("jak2:crimson-guard-highres"):
        _safe_run(
            "jak2:crimson-guard-highres",
            lambda: b8k._bake_one_job(
                job_id="jak2:crimson-guard-highres",
                game="jak2",
                char_id="crimson-guard-highres",
                spec=j2_specs["crimson-guard-highres"],
                src_glb=b8k._find_decomp_glb("jak2", "crimson-guard-highres"),
                ortho_dir=cg_ortho,
                nano_img_path=cg_img,
                out_hybrid_dir=JAK2_NANO / "crimson-guard-highres" / "hybrid_hr",
                stage_glb_dst=RAW_DIR / "Jak2" / "MercActors" / "crimson-guard-highres.glb",
                stage_tex_dir=None,
                hide_mats=cg_hide_mats,
                atlas_size=args.atlas_size,
                render_preview=False,
            ),
        )
    if _want("jak3:crimson-guard"):
        _safe_run(
            "jak3:crimson-guard",
            lambda: b8k._bake_one_job(
                job_id="jak3:crimson-guard",
                game="jak3",
                char_id="crimson-guard-highres",
                spec=j3_specs["crimson-guard-highres"],
                src_glb=HR_DIR / "jak3" / "crimson-guard.glb",
                ortho_dir=cg_ortho,
                nano_img_path=cg_img,
                out_hybrid_dir=JAK3_NANO / "crimson-guard-highres" / "hybrid",
                stage_glb_dst=HR_DIR / "jak3" / "crimson-guard_pbr.glb",
                stage_tex_dir=RAW_DIR / "Textures" / "CharacterHybrid_Jak3" / "crimson-guard-highres",
                hide_mats=cg_hide_mats,
                atlas_size=args.atlas_size,
                preview_out=audit_dir / "j3_crimson_guard.png",
            ),
        )

    # 2. Dark Jak (df6e580d) -> Jak 1, Jak 2 gameplay, Jak 2 cutscene
    dj_img = JAK2_NANO / "darkjak-highres" / "df6e580d-01a1-4d71-bf9f-cc15b091f893.png"
    dj_ortho = JAK2_NANO / "darkjak-highres" / "ortho_views"
    dj_tex_j2 = RAW_DIR / "Textures" / "CharacterHybrid_Jak2" / "darkjak-highres"
    if _want("jak2:darkjak_jak2"):
        _safe_run(
            "jak2:darkjak_jak2",
            lambda: b8k._bake_one_job(
                job_id="jak2:darkjak_jak2",
                game="jak2",
                char_id="darkjak-highres",
                spec=j2_specs["darkjak-highres"],
                src_glb=HR_DIR / "jak2" / "darkjak_highres_jak2.glb",
                ortho_dir=dj_ortho,
                nano_img_path=dj_img,
                out_hybrid_dir=JAK2_NANO / "darkjak-highres" / "hybrid",
                stage_glb_dst=HR_DIR / "jak2" / "darkjak_highres_jak2_pbr.glb",
                stage_tex_dir=dj_tex_j2,
                atlas_size=args.atlas_size,
                preview_out=audit_dir / "j2_darkjak.png",
            ),
        )
    if _want("jak1:darkjak_jak1"):
        _safe_run(
            "jak1:darkjak_jak1",
            lambda: b8k._bake_one_job(
                job_id="jak1:darkjak_jak1",
                game="jak1",
                char_id="darkjak-highres",
                spec=j2_specs["darkjak-highres"],
                src_glb=HR_DIR / "jak1" / "darkjak_highres_jak1.glb",
                ortho_dir=dj_ortho,
                nano_img_path=dj_img,
                out_hybrid_dir=JAK2_NANO / "darkjak-highres" / "hybrid_j1",
                stage_glb_dst=HR_DIR / "jak1" / "darkjak_highres_jak1_pbr.glb",
                stage_tex_dir=None,
                atlas_size=args.atlas_size,
                preview_out=audit_dir / "j1_darkjak.png",
            ),
        )
    if _want("jak2:darkjak_cutscene"):
        _safe_run(
            "jak2:darkjak_cutscene",
            lambda: b8k._bake_one_job(
                job_id="jak2:darkjak_cutscene",
                game="jak2",
                char_id="darkjak-highres",
                spec=j2_specs["darkjak-highres"],
                src_glb=b8k._find_decomp_glb("jak2", "darkjak-highres"),
                ortho_dir=dj_ortho,
                nano_img_path=dj_img,
                out_hybrid_dir=JAK2_NANO / "darkjak-highres" / "hybrid_cut",
                stage_glb_dst=RAW_DIR / "Jak2" / "MercActors" / "darkjak-highres.glb",
                stage_tex_dir=None,
                atlas_size=args.atlas_size,
                render_preview=False,
            ),
        )

    # 3. Jak 2 Tess High-Res (ac070a8b)
    tess_img = JAK2_NANO / "tess-highres" / "ac070a8b-61e7-4baa-a5e6-2d5d41fd10d3.png"
    tess_ortho = JAK2_NANO / "tess-highres" / "ortho_views"
    if _want("jak2:tess-highres"):
        _safe_run(
            "jak2:tess-highres",
            lambda: b8k._bake_one_job(
                job_id="jak2:tess-highres",
                game="jak2",
                char_id="tess-highres",
                spec=j2_specs["tess-highres"],
                src_glb=b8k._find_decomp_glb("jak2", "tess-highres"),
                ortho_dir=tess_ortho,
                nano_img_path=tess_img,
                out_hybrid_dir=JAK2_NANO / "tess-highres" / "hybrid",
                stage_glb_dst=RAW_DIR / "Jak2" / "MercActors" / "tess-highres.glb",
                stage_tex_dir=RAW_DIR / "Textures" / "CharacterHybrid_Jak2" / "tess-highres",
                atlas_size=args.atlas_size,
                preview_out=audit_dir / "j2_tess.png",
            ),
        )

    # 4. Jak 3 Ashelin (e62f1f88) -> gameplay jak3/ashelin, cutscene jak3/ashelin-highres, try jak2/ashelin
    ash_img = JAK3_NANO / "ashelin-highres" / "e62f1f88-420a-42e6-bdb6-537f6ec331e2.png"
    ash_ortho = JAK3_NANO / "ashelin-highres" / "ortho_views"
    ash_tex_j3 = RAW_DIR / "Textures" / "CharacterHybrid_Jak3" / "ashelin-highres"
    if _want("jak3:ashelin"):
        _safe_run(
            "jak3:ashelin",
            lambda: b8k._bake_one_job(
                job_id="jak3:ashelin",
                game="jak3",
                char_id="ashelin-highres",
                spec=j3_specs["ashelin-highres"],
                src_glb=HR_DIR / "jak3" / "ashelin.glb",
                ortho_dir=ash_ortho,
                nano_img_path=ash_img,
                out_hybrid_dir=JAK3_NANO / "ashelin-highres" / "hybrid",
                stage_glb_dst=HR_DIR / "jak3" / "ashelin_pbr.glb",
                stage_tex_dir=ash_tex_j3,
                atlas_size=args.atlas_size,
                preview_out=audit_dir / "j3_ashelin.png",
            ),
        )
    if _want("jak3:ashelin-highres"):
        _safe_run(
            "jak3:ashelin-highres",
            lambda: b8k._bake_one_job(
                job_id="jak3:ashelin-highres",
                game="jak3",
                char_id="ashelin-highres",
                spec=j3_specs["ashelin-highres"],
                src_glb=b8k._find_decomp_glb("jak3", "ashelin-highres"),
                ortho_dir=ash_ortho,
                nano_img_path=ash_img,
                out_hybrid_dir=JAK3_NANO / "ashelin-highres" / "hybrid_hr",
                stage_glb_dst=RAW_DIR / "Jak3" / "MercActors" / "ashelin-highres.glb",
                stage_tex_dir=None,
                atlas_size=args.atlas_size,
                render_preview=False,
            ),
        )
    if _want("jak2:ashelin"):
        _safe_run(
            "jak2:ashelin",
            lambda: b8k._bake_one_job(
                job_id="jak2:ashelin",
                game="jak2",
                char_id="ashelin-highres",
                spec=j2_specs["ashelin-highres"],
                src_glb=HR_DIR / "jak2" / "ashelin.glb",
                ortho_dir=ash_ortho,
                nano_img_path=ash_img,
                out_hybrid_dir=JAK2_NANO / "ashelin-highres" / "hybrid",
                stage_glb_dst=HR_DIR / "jak2" / "ashelin_pbr.glb",
                stage_tex_dir=RAW_DIR / "Textures" / "CharacterHybrid_Jak2" / "ashelin-highres",
                atlas_size=args.atlas_size,
                render_preview=False,
            ),
        )

    # 5. Jak 3 Desert Armor Jak (1907d40d) -> gameplay jak3/jakb-c & cutscene jak3/jakc-highres
    jc_img = JAK3_NANO / "jakc-highres" / "1907d40d-f207-4f30-92ad-748fc38f596f.png"
    jc_ortho = JAK3_NANO / "jakc-highres" / "ortho_views"
    jc_tex_j3 = RAW_DIR / "Textures" / "CharacterHybrid_Jak3" / "jakc-highres"
    if _want("jak3:jakb-c"):
        _safe_run(
            "jak3:jakb-c",
            lambda: b8k._bake_one_job(
                job_id="jak3:jakb-c",
                game="jak3",
                char_id="jakc-highres",
                spec=j3_specs["jakc-highres"],
                src_glb=HR_DIR / "jak3" / "jakb-c.glb",
                ortho_dir=jc_ortho,
                nano_img_path=jc_img,
                out_hybrid_dir=JAK3_NANO / "jakc-highres" / "hybrid",
                stage_glb_dst=HR_DIR / "jak3" / "jakb-c_pbr.glb",
                stage_tex_dir=jc_tex_j3,
                atlas_size=args.atlas_size,
                preview_out=audit_dir / "j3_jakc_desert.png",
            ),
        )
    if _want("jak3:jakc-highres"):
        _safe_run(
            "jak3:jakc-highres",
            lambda: b8k._bake_one_job(
                job_id="jak3:jakc-highres",
                game="jak3",
                char_id="jakc-highres",
                spec=j3_specs["jakc-highres"],
                src_glb=b8k._find_decomp_glb("jak3", "jakc-highres"),
                ortho_dir=jc_ortho,
                nano_img_path=jc_img,
                out_hybrid_dir=JAK3_NANO / "jakc-highres" / "hybrid_hr",
                stage_glb_dst=RAW_DIR / "Jak3" / "MercActors" / "jakc-highres.glb",
                stage_tex_dir=None,
                hide_mats=("horn",),
                atlas_size=args.atlas_size,
                render_preview=False,
            ),
        )

    # 6. Jak X Pants Daxter (b554ebb7) -> jakx dax-driver/daxter + jak1/2/3 daxter_jakx_pants!
    dx_img = JAKX_NANO / "dax-hr-cred" / "b554ebb7-10b7-4a87-93ea-52693ddec6f4.png"
    dx_ortho = JAKX_NANO / "dax-hr-cred" / "ortho_views"
    dx_tex_jx = RAW_DIR / "Textures" / "CharacterHybrid_JakX" / "dax-hr-cred"
    if _want("jakx:dax-driver"):
        _safe_run(
            "jakx:dax-driver",
            lambda: b8k._bake_one_job(
                job_id="jakx:dax-driver",
                game="jakx",
                char_id="dax-hr-cred",
                spec=jx_specs["dax-hr-cred"],
                src_glb=HR_DIR / "jakx" / "dax-driver.glb",
                ortho_dir=dx_ortho,
                nano_img_path=dx_img,
                out_hybrid_dir=JAKX_NANO / "dax-hr-cred" / "hybrid",
                stage_glb_dst=HR_DIR / "jakx" / "dax-driver_pbr.glb",
                stage_tex_dir=dx_tex_jx,
                atlas_size=args.atlas_size,
                preview_out=audit_dir / "jx_daxter_pants.png",
                allow_mesh_mismatch=True,
            ),
        )
    if _want("jakx:daxter"):
        _safe_run(
            "jakx:daxter",
            lambda: b8k._bake_one_job(
                job_id="jakx:daxter",
                game="jakx",
                char_id="dax-hr-cred",
                spec=jx_specs["dax-hr-cred"],
                src_glb=HR_DIR / "jakx" / "daxter.glb",
                ortho_dir=dx_ortho,
                nano_img_path=dx_img,
                out_hybrid_dir=JAKX_NANO / "dax-hr-cred" / "hybrid_daxter",
                stage_glb_dst=HR_DIR / "jakx" / "daxter_pbr.glb",
                stage_tex_dir=None,
                atlas_size=args.atlas_size,
                render_preview=False,
                allow_mesh_mismatch=True,
            ),
        )
    for g_name in ("jak1", "jak2", "jak3"):
        jid = f"{g_name}:daxter_jakx_pants"
        if _want(jid):
            _safe_run(
                jid,
                lambda gn=g_name, j=jid: b8k._bake_one_job(
                    job_id=j,
                    game=gn,
                    char_id="dax-hr-cred",
                    spec=jx_specs["dax-hr-cred"],
                    src_glb=HR_DIR / gn / "daxter_jakx_pants.glb",
                    ortho_dir=dx_ortho,
                    nano_img_path=dx_img,
                    out_hybrid_dir=JAKX_NANO / "dax-hr-cred" / f"hybrid_pants_{gn}",
                    stage_glb_dst=HR_DIR / gn / "daxter_jakx_pants_pbr.glb",
                    stage_tex_dir=None,
                    atlas_size=args.atlas_size,
                    render_preview=(gn == "jak2"),
                    preview_out=audit_dir / "j2_daxter_pants.png",
                    allow_mesh_mismatch=True,
                ),
            )

    if args.summary_name:
        sum_name = args.summary_name
    elif want:
        import hashlib
        tag = hashlib.md5(",".join(sorted(want)).encode("utf-8")).hexdigest()[:8]
        sum_name = f"batch_v10_summary_{tag}.json"
    else:
        sum_name = "batch_v10_summary.json"
    sum_p = audit_dir / sum_name
    sum_p.write_text(json.dumps(results, indent=2), encoding="utf-8")
    ok_cnt = sum(1 for r in results if r.get("status") == "OK")
    print(f"\n=== BATCH V10 DONE: {ok_cnt}/{len(results)} OK -> {sum_p} ===", flush=True)
    for r in results:
        print(f"  {r.get('status'):4s} {r.get('job_id', r.get('id','?'))} {r.get('error','')}", flush=True)
    return 0 if ok_cnt == len(results) else 1


if __name__ == "__main__":
    raise SystemExit(main())
