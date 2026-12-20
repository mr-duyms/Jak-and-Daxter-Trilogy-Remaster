"""Reusable multi-game parallel character projection runner (Jak 1, Jak 2, Jak 3).

Runs N persistent headless Blender 5.3 worker processes (each keeping Blender warm across
its assigned slice, distributing worst offenders round-robin so every worker starts on the
highest-priority characters immediately).

For each character:
  1. `stage_project_hybrid` (welded proxy CONCAVE pack, 4K atlas, dynamic align_scale,
     memory-only temp bakes, lightweight GLB with zero duplicate 4K embedded PNGs)
  2. `stage_verify_glb` (preserves skeleton, morphs, UV0, UV1, Color, vertex bounds)
  3. optional `stage_stage_assets` (copies lightweight GLB + shared 4K PBR PNGs to RawAssets/)

Usage:
  # Jak 1 worst-offenders-first, 4 parallel workers, skip jak/daxter/samos:
  python tools/batch_reproject_parallel.py --game jak1 --workers 4 --atlas-size 4096 --order-worst-first --skip jak,daxter,samos --stage-assets

  # Jak 2 newly added 8K turnarounds (auto-detects all chars with Nano images):
  python tools/batch_reproject_parallel.py --game jak2 --workers 4 --atlas-size 4096 --stage-assets --resume

  # Jak 3:
  python tools/batch_reproject_parallel.py --game jak3 --workers 4 --atlas-size 4096 --stage-assets --resume
"""
from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
import time
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]
TOOLS_DIR = REPO_ROOT / "tools"
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

DEFAULT_BLENDER = r"C:\Program Files\Blender Foundation\Blender 5.3\blender.exe"


def _load_game_specs(game: str):
    import character_nano_pipeline as cnp

    if game == "jak1":
        return dict(cnp.CHARACTER_REGISTRY), cnp.OUT_ROOT
    import trilogy_character_pipeline as tcp

    specs, _extras = tcp._configure_game_context(game)
    return specs, tcp.GAME_CFG[game]["out_root"]


def _is_already_done_4k(spec, atlas_size: int) -> bool:
    import character_nano_pipeline as cnp
    from PIL import Image

    dirs = cnp._char_dirs(spec)
    stem = cnp.char_tex_stem(spec)
    bc_p = dirs["hybrid"] / f"{stem}_BC.png"
    prev_p = dirs["preview_glb"]
    if not bc_p.is_file() or not prev_p.is_file():
        return False
    try:
        nano_p = cnp._resolve_nano_sheet(spec)
        with Image.open(nano_p) as nim:
            nw, nh = nim.size
        expected_atlas = cnp._resolve_zero_downscale_atlas_size(nw, nh, atlas_size)
        with Image.open(bc_p) as im:
            if im.size != (expected_atlas, expected_atlas):
                return False
        # Lightweight GLB check (< 15 MB indicates no 18x duplicated textures, unless hero mesh)
        cnp.stage_verify_glb(spec)
        return True
    except Exception:
        return False


def _run_blender_worker(args: argparse.Namespace) -> int:
    import bpy
    import character_nano_pipeline as cnp

    specs, out_root = _load_game_specs(args.game)
    chars = [c.strip() for c in args.chars.split(",") if c.strip()]
    jsonl_path = Path(args.worker_log)
    jsonl_path.parent.mkdir(parents=True, exist_ok=True)
    wid = args.worker_id

    ok_cnt = 0
    fail_cnt = 0
    for idx, cid in enumerate(chars, 1):
        spec = specs[cid]
        nano_p = cnp._resolve_nano_sheet(spec)
        t0 = time.time()
        rec: dict = {"worker": wid, "char_id": cid, "nano_file": nano_p.name, "ok": False}
        print(f"[W{wid} {idx}/{len(chars)}] START {cid} ({nano_p.name})", flush=True)
        try:
            bpy.ops.wm.read_factory_settings(use_empty=True)
            cov, ious = cnp.stage_project_hybrid(
                spec,
                nano_p,
                atlas_size=args.atlas_size,
                save_debug_aligned=args.save_debug_aligned,
            )
            cnp.stage_verify_glb(spec)
            if args.stage_assets:
                cnp.stage_stage_assets(spec)
            dirs = cnp._char_dirs(spec)
            glb_kb = dirs["preview_glb"].stat().st_size // 1024 if dirs["preview_glb"].is_file() else 0
            rec.update({
                "ok": True,
                "elapsed_s": round(time.time() - t0, 2),
                "coverage_pct": round(cov * 100.0, 2),
                "ious": {k: round(float(v), 4) for k, v in ious.items()},
                "min_iou": round(min(float(v) for v in ious.values()), 4),
                "glb_kb": glb_kb,
                "error": "",
            })
            ok_cnt += 1
            print(
                f"[W{wid} {idx}/{len(chars)}] OK {cid:24s} "
                f"cov={rec['coverage_pct']:5.1f}% iou={rec['min_iou']:.3f} glb={glb_kb}KB t={rec['elapsed_s']:.1f}s",
                flush=True,
            )
        except Exception as exc:
            rec.update({
                "ok": False,
                "elapsed_s": round(time.time() - t0, 2),
                "error": str(exc),
            })
            fail_cnt += 1
            print(f"[W{wid} {idx}/{len(chars)}] FAIL {cid}: {exc}", flush=True)
        finally:
            with jsonl_path.open("a", encoding="utf-8") as fp:
                fp.write(json.dumps(rec) + "\n")

    print(f"[W{wid}] DONE ok={ok_cnt} fail={fail_cnt}", flush=True)
    return 0


def _run_coordinator(args: argparse.Namespace) -> int:
    import character_nano_pipeline as cnp

    specs, out_root = _load_game_specs(args.game)
    skip_set = {x.strip().lower() for x in (args.skip or "").split(",") if x.strip()}
    only_set = {x.strip().lower() for x in (args.chars or "").split(",") if x.strip()} if args.chars else None

    eligible: list[str] = []
    skipped_no_nano: list[str] = []
    skipped_user: list[str] = []
    skipped_resume: list[str] = []

    for cid, spec in specs.items():
        if only_set is not None and cid.lower() not in only_set:
            continue
        if cid.lower() in skip_set:
            skipped_user.append(cid)
            continue
        dirs = cnp._char_dirs(spec)
        if not (dirs["ortho"] / "ortho_meta.json").is_file():
            skipped_no_nano.append(cid)
            continue
        nano_p = cnp._resolve_nano_sheet(spec)
        if not nano_p.is_file():
            skipped_no_nano.append(cid)
            continue
        if args.resume and _is_already_done_4k(spec, args.atlas_size):
            skipped_resume.append(cid)
            continue
        eligible.append(cid)

    if args.order_worst_first and args.game == "jak1":
        metrics_p = out_root / "_UPGRADED_SHEET_METRICS.json"
        if metrics_p.is_file():
            m_list = json.loads(metrics_p.read_text(encoding="utf-8"))
            uv_by_cid = {m["char_id"]: float(m.get("uv_area_pct", 99.0)) for m in m_list}
            eligible.sort(key=lambda c: uv_by_cid.get(c, 99.0))

    print(
        f"[batch:{args.game}] eligible={len(eligible)} workers={args.workers} "
        f"atlas={args.atlas_size} stage={args.stage_assets} "
        f"skipped_user={skipped_user} skipped_no_nano={len(skipped_no_nano)} skipped_resume={len(skipped_resume)}",
        flush=True,
    )
    if eligible:
        print(f"[batch:{args.game}] First 12 (worst-first): {eligible[:12]}", flush=True)
    if not eligible:
        print("[batch] Nothing to do.", flush=True)
        return 0

    n_workers = max(1, min(args.workers, len(eligible)))
    # Round-robin distribution so ALL workers start on the worst offenders simultaneously
    slices: list[list[str]] = [[] for _ in range(n_workers)]
    for i, cid in enumerate(eligible):
        slices[i % n_workers].append(cid)

    log_dir = out_root / "_batch_worker_logs"
    log_dir.mkdir(parents=True, exist_ok=True)
    for old_f in log_dir.glob("worker_*.jsonl"):
        old_f.unlink(missing_ok=True)
    for old_f in log_dir.glob("worker_*.log"):
        old_f.unlink(missing_ok=True)

    blender_exe = args.blender
    t_start = time.time()
    procs: list[tuple[int, subprocess.Popen, Path, Path, object]] = []
    for wid, sl in enumerate(slices):
        jsonl_p = log_dir / f"worker_{wid}.jsonl"
        out_log = log_dir / f"worker_{wid}.log"
        cmd = [
            blender_exe,
            "--background",
            "--threads",
            str(args.threads_per_worker),
            "--python-exit-code",
            "1",
            "--python",
            str(Path(__file__).resolve()),
            "--",
            "--blender-worker",
            "--worker-id",
            str(wid),
            "--game",
            args.game,
            "--chars",
            ",".join(sl),
            "--atlas-size",
            str(args.atlas_size),
            "--worker-log",
            str(jsonl_p),
        ]
        if args.stage_assets:
            cmd.append("--stage-assets")
        if args.save_debug_aligned:
            cmd.append("--save-debug-aligned")
        log_fp = out_log.open("w", encoding="utf-8", errors="replace")
        p = subprocess.Popen(cmd, stdout=log_fp, stderr=subprocess.STDOUT)
        procs.append((wid, p, jsonl_p, out_log, log_fp))
        print(f"[batch] Launched W{wid} ({len(sl)} chars): first={sl[0]} -> {out_log}", flush=True)

    # Poll JSONL progress files every 10s until all workers finish
    seen_counts = {wid: 0 for wid, *_ in procs}
    done_total = 0
    while True:
        alive = 0
        for wid, p, jsonl_p, _out_log, _log_fp in procs:
            if jsonl_p.is_file():
                lines = [ln for ln in jsonl_p.read_text(encoding="utf-8").splitlines() if ln.strip()]
                if len(lines) > seen_counts[wid]:
                    for ln in lines[seen_counts[wid] :]:
                        rec = json.loads(ln)
                        done_total += 1
                        tag = "OK  " if rec.get("ok") else "FAIL"
                        extra = (
                            f"cov={rec.get('coverage_pct', 0):5.1f}% iou={rec.get('min_iou', 0):.3f} glb={rec.get('glb_kb', 0)}KB"
                            if rec.get("ok")
                            else f"err={rec.get('error', '')[:120]}"
                        )
                        print(
                            f"[{done_total:2d}/{len(eligible)}] W{wid} {tag} {rec['char_id']:24s} "
                            f"{extra} ({rec.get('elapsed_s', 0):.1f}s) | wall={time.time()-t_start:.0f}s",
                            flush=True,
                        )
                    seen_counts[wid] = len(lines)
            if p.poll() is None:
                alive += 1
        if alive == 0:
            break
        time.sleep(5.0)

    # Final drain & close logs
    all_records: list[dict] = []
    for wid, p, jsonl_p, _out_log, log_fp in procs:
        log_fp.close()
        if jsonl_p.is_file():
            for ln in jsonl_p.read_text(encoding="utf-8").splitlines():
                if ln.strip():
                    all_records.append(json.loads(ln))
        if p.returncode != 0:
            print(f"[batch] WARN: W{wid} exited with code {p.returncode}", flush=True)

    succeeded = [r for r in all_records if r.get("ok")]
    failed = [r for r in all_records if not r.get("ok")]
    wall_s = round(time.time() - t_start, 1)
    summary = {
        "game": args.game,
        "atlas_size": args.atlas_size,
        "workers": n_workers,
        "wall_seconds": wall_s,
        "eligible": len(eligible),
        "succeeded_count": len(succeeded),
        "failed_count": len(failed),
        "skipped_user": skipped_user,
        "skipped_no_nano": skipped_no_nano,
        "skipped_resume": skipped_resume,
        "succeeded": succeeded,
        "failed": failed,
    }
    sum_path = out_root / "_BATCH_REPROJECT_SUMMARY.json"
    sum_path.write_text(json.dumps(summary, indent=2), encoding="utf-8")

    print(
        f"\n[batch:{args.game}] FINISHED wall={wall_s}s ok={len(succeeded)}/{len(eligible)} failed={len(failed)} -> {sum_path}",
        flush=True,
    )
    if failed:
        print("FAILED:")
        for r in failed:
            print(f"  - {r['char_id']}: {r.get('error', '')}")
    ok_ids = ",".join(r["char_id"] for r in succeeded)
    print(f"JAK_HYBRID_CHARS={ok_ids}", flush=True)
    return 1 if failed else 0


def main() -> int:
    if "--" in sys.argv:
        raw_argv = sys.argv[sys.argv.index("--") + 1 :]
    else:
        raw_argv = sys.argv[1:]

    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--game", choices=("jak1", "jak2", "jak3"), default="jak1")
    ap.add_argument("--workers", type=int, default=4)
    ap.add_argument("--threads-per-worker", type=int, default=6)
    ap.add_argument(
        "--atlas-size",
        type=int,
        default=0,
        help="Atlas resolution (0 = auto zero-downscale: 4096 for <=4K inputs, 8192 for 8K inputs)",
    )
    ap.add_argument("--skip", default="")
    ap.add_argument("--chars", default=None)
    ap.add_argument("--order-worst-first", action="store_true")
    ap.add_argument("--stage-assets", action="store_true")
    ap.add_argument("--resume", action="store_true")
    ap.add_argument("--save-debug-aligned", action="store_true")
    ap.add_argument("--blender", default=DEFAULT_BLENDER)
    # Internal worker flags
    ap.add_argument("--blender-worker", action="store_true")
    ap.add_argument("--worker-id", type=int, default=0)
    ap.add_argument("--worker-log", default="")
    args = ap.parse_args(raw_argv)

    if args.blender_worker:
        return _run_blender_worker(args)
    return _run_coordinator(args)


if __name__ == "__main__":
    raise SystemExit(main())
