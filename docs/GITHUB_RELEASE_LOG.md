# GITHUB_RELEASE_LOG.md

Log for the GitHub release prep job (brief: docs/GITHUB_RELEASE_BRIEF.md). Stage 1 only.

## 2026-12-15 — Stage 1 started
- Read brief and README_DRAFT. Root had no git repo. git 2.56.1, git-lfs 3.8.1 available.
- Exported OpenGOAL changes read-only from opengoal\ (git diff, untracked bridge files copied) into patches\opengoal-ue-bridge.patch and patches\opengoal-ue-bridge-files\. In those NEW copies only, replaced two personal paths: CMake include dir -> "${CMAKE_SOURCE_DIR}/../../Shared"; joint dump dir -> env JAK_JOINT_DUMP_DIR or ./joint_dumps. Joshua's opengoal\ untouched.
- git init -b main at repo root (new .git only). Added submodule external/opengoal (https://github.com/open-goal/jak-project.git) pinned to acf0c39262c03b9df5f4e2b7ff377c593cd2ae88. `git apply --check` of the patch on the clean submodule: see next line.
- 20:42 Re-read brief: HARD RULE added (only add new files; never edit existing). Nothing existing has been edited so far.
- `git apply --check ../../patches/opengoal-ue-bridge.patch` on clean external/opengoal @ acf0c392: PASSES. Submodule LICENSE (ISC) present and untouched.
- ~21:25 NOTICED: CustomWater/, FluidForge/, WaterPhysics/ now sit at the repo root (mtime 21:01) and JakHybridUE/Plugins/ holds only JakBridge (mtime 21:14). A new Marketing/ folder of screenshots appeared (21:17-21:23). NOT done by this job — left exactly as found. All four are gitignored.
- Created .gitignore (brief section 5 + the root plugin folders + Marketing/ + a "TEMPORARY Stage 1 hold" list of existing files that contain personal paths or a generated token; see report).
- Created patches\ (above), Setup.ps1, Setup.cmd, Play.cmd, README.md (from docs\README_DRAFT.md), LICENSE (MIT + scope note), .gitattributes (line endings only, no LFS).
- Setup.ps1 parse-checked with the PowerShell 5.1 parser; `Setup.ps1 -CheckOnly` ran on this PC: all prerequisites found (VS 2022 BuildTools, NASM, UE 5.8). Its marker file was removed afterwards. Steps 2-8 were NOT run (no ISO used, no builds started).
- Audit: git add -A; 56 files + submodule gitlink staged, 345,265 bytes, nothing > 5 MB. Path grep clean. Text grep found one more personal path (tools/generate_trilogy_joint_dumps.py, backslash form); unstaged it with `git rm --cached` (index only, no commit existed yet so `git restore --staged` could not run; the file on disk is untouched) and added it to the hold list. Re-grep clean. Listing in docs\GITHUB_AUDIT.txt.
- Commit abec4aa "Stage 1: code-only repo skeleton (bring-your-own-ISO)". Local only, no remote, nothing pushed.
- Post-commit check: opengoal\ still at acf0c392 with the same 22 local changes; gk.exe, Run_Sandover_Hybrid.cmd and Play_JakTrilogy_UE5.cmd timestamps unchanged; external/opengoal submodule clean (patch not applied there, Setup does that).

---

# STAGE 1 REPORT (15 Dec 2026)

## Commits (local, branch main, no remote)
1. abec4aa — Stage 1: code-only repo skeleton (58 tracked entries: 57 files + submodule gitlink).
2. (this report) — docs/GITHUB_RELEASE_LOG.md only.
Author identity: no git user is configured on this PC, so commits were made with a per-command identity `mr-duyms <mr-duyms@users.noreply.github.com>` (GitHub noreply form, keeps the private email out of public history). No global git config was changed. Joshua: if you want a different author, say so before the first push. Nothing can be amended by this job.

## Audit result: PASS
- 56 staged files + gitlink at audit time, 345,265 bytes total, no file > 5 MB (listing: docs/GITHUB_AUDIT.txt). The audit file and this log add a few KB.
- No game data, imported content, third-party plugins/packs, screenshots, binaries or logs staged.
- No secrets or personal paths in committed text (only the word "token" in a .gitignore comment and this log).
- One file was unstaged during the audit (tools/generate_trilogy_joint_dumps.py, personal path). It is still on disk, untouched.

## Files edited
- No existing file was edited, moved, renamed or deleted.
- New files only: .gitignore, .gitattributes, .gitmodules, external/opengoal (submodule), patches/**, Setup.ps1, Setup.cmd, Play.cmd, README.md, LICENSE, docs/GITHUB_RELEASE_LOG.md, docs/GITHUB_AUDIT.txt. Local/ignored: logs/ (from the -CheckOnly test).
- The patch and bridge copies in patches/ differ from opengoal\ in two lines each (personal paths made portable, see top of log). Joshua's opengoal\ build is unchanged.

## Held back (exist on disk, deliberately NOT committed; listed under "TEMPORARY Stage 1 hold" in .gitignore)
They contain personal absolute paths (or, for DefaultEngine.ini, the auto-generated Android File Server token). Under the HARD RULE they could not be fixed in Stage 1.
- Source/config: JakHybridUE/Config/DefaultEngine.ini, JakBridgeSubsystem.cpp (data root), JakBridgeHUD.cpp and JakBridgeWorldManager.cpp (screenshot paths). **So the committed tree does not build or run yet.**
- Launchers: Play_Jak1/2/3_UE5.cmd, Play_JakTrilogy_UE5.cmd, Play_JakTrilogy_DevMode.cmd, Run_Sandover_Hybrid.cmd (replaced by the new Play.cmd for the repo).
- 39 tools/*.py / *.cmd files (see .gitignore list).
- Docs: PROJECT_BIBLE.md, docs/GAME_MANIFEST.json, GITHUB_RELEASE_BRIEF.md, HYBRID_POC_FINDINGS_AND_LEARNINGS.md, KNOWN_FIXES_AND_INVARIANTS.md, PARALLEL_RESEARCH_JAK23_AND_ASSETS.md, POSTMORTEM_AND_INVARIANTS.md, USER_TODO_AND_ASSET_WISHLIST.md.
Why hold instead of commit: history can't be rewritten under this job's rules, so anything committed now would keep the personal paths forever once pushed.

## Open problems / things Joshua should know
1. **Folder changed during the job (not by me):** at ~21:01-21:14, CustomWater/, FluidForge/, WaterPhysics/ moved from JakHybridUE/Plugins/ to the repo root, and Marketing/ (5 screenshots) appeared at 21:17-21:23. Left as found; all ignored. If that move wasn't intended, the UE project may no longer load those plugins.
2. FluidForge (MIT) is not referenced by our code or .uproject, so it is excluded.
3. The .uproject enables Epic's "Water" plugin (engine plugin, fine to reference; nothing copied).
4. tools/alpha_masked_manifest.json and merc_keys_*.txt are committed: they list game asset *names* only (as OpenGOAL's own source does), no asset data. Say if you want them out.
5. Setup.ps1 steps 2-8 are untested end to end. The extract step copies OpenGOAL source folders into gamedata/jak1/data to imitate the launcher's data layout; this needs a real run to confirm.
6. LICENSE holder is "the Jak-n-Daxter hybrid contributors" (no personal name). Change it if you prefer.

## Proposals for Stage 2 (each needs an edit to an existing file, so not done)
- JakBridgeSubsystem.cpp ~line 134: data root = env JAK_DATA_ROOT, else setup_settings.json jak1_data_root, else <repo>/gamedata/<game>/data, else the old OpenGOAL launcher path as a last fallback so your current setup keeps working.
- JakBridgeHUD.cpp / JakBridgeWorldManager.cpp: build verify_*.png paths from FPaths::ProjectDir()/../tools (or Saved/Screenshots).
- DefaultEngine.ini: remove the [AndroidFileServerRuntimeSettings] token line (or the section), then commit.
- tools/*.py and *.cmd: ROOT = Path(__file__).resolve().parents[1]; data root from setup_settings.json / JAK_DATA_ROOT; build_gk.cmd / rebuild_all_og.cmd find VS with vswhere and NASM like Setup.ps1 does.
- Docs: replace personal paths with <repo> / <data_root> placeholders, then commit them; GAME_MANIFEST.json proj_path -> relative.
- Master materials (/Game/Sandover/M_JakWorld*) must be generated by script on a clean checkout.
- After each fix: remove that file's line from the .gitignore hold block, re-run the audit greps, commit.

## Stage 3-5 needs (unchanged from brief)
- Stage 3: SETUP screen in SJakTrilogyLauncher (ISO picker, validation, background processes calling the same steps as Setup.ps1, progress/log panel, cancel), PLAY enabled once setup_settings.json says done.
- Stage 4: runtime GLB/PNG loading in a packaged build (no imported content), runtime level assembly, plain bootstrap backdrop.
- Stage 5: packaging script + content audit of the packaged build. Joshua decides about any upload.

## Next step
Joshua reviews this report, then approves Stage 2 (which needs edits to existing files).
Stage 1 is finished. Stopped here.


---

# STAGE 2 (CORE PORTABILITY, WATER FIX, UE 5.9 PREP & CONTRIBUTOR DOCS — 16 Dec 2026)

## Changes included
- **Core C++ & Config Portability:**
  - `JakHybridUE/Config/DefaultEngine.ini`: removed generated `AndroidFileServerRuntimeSettings` token entry.
  - `JakHybridUE/Plugins/JakBridge/Source/JakBridge/Private/JakBridgeSubsystem.cpp`: replaced hardcoded personal `active/<game>/data` path with `ResolveGameDataDir` (`JAK_DATA_ROOT` env var -> `setup_settings.json` -> `<repo>/gamedata/<game>/data` -> `UserDir()/active/<game>/data` fallback) and added `external/opengoal` `gk.exe` lookup fallback.
  - `JakHybridUE/Plugins/JakBridge/Source/JakBridge/Private/JakBridgeHUD.cpp` & `JakBridgeWorldManager.cpp`: replaced hardcoded `tools/verify_*.png` paths with `FPaths::ProjectDir()/../tools/...`.
  - Built `JakHybridUEEditor Win64 Development` cleanly (`Result: Succeeded`).
- **Water Overhaul (`SingleLayerWater`):**
  - Evaluated `Water/{CustomWater,FluidForge,WaterPhysics}` in `docs/WATER_EVALUATION.md`; excluded all 3 (license/redundancy/debug-grid reasons).
  - Created `tools/rebuild_water_single_layer.py` to rebuild `/Game/Sandover/M_SandoverOcean` with native UE5 `MSM_SINGLE_LAYER_WATER` (`SceneDepthWithoutWater - PixelDepth` shoreline foam + 3-octave normal ripples + gentle swell).
  - Verified live in Sandover Village (`logs/verify_water_single_layer.png`, 60.00 Hz, zero stripes).
- **UE 5.9 Migration Prep:**
  - Updated `Setup.ps1` and `Play.cmd` to prefer UE 5.9 with UE 5.8 fallback; added `tools/upgrade_to_ue59.ps1` for one-step upgrade once UE 5.9 is installed.
  - Verified `Setup.ps1 -CheckOnly` (PASS, UE 5.8 fallback detected).
- **Contributor Agreement & Two-File-Sets Plan:**
  - Added `CONTRIBUTOR_AGREEMENT.md`, `CONTRIBUTING.md`, `jak-remake-contributor-agreement.docx`, `docs/TWO_FILE_SETS_AND_LAUNCHER_PLAN.md`, and `tools/export_full_backup.ps1` (`-DryRun` PASS: 19.84 GB across 62,814 files).
- **`.gitignore` & `README.md`:**
  - Added `/Water/` to `.gitignore` and removed the 4 portable core files from the Stage 1 hold list.

## Stage 3 — Continuous Trilogy Launcher, OG 2D Overlay, Zoomer Boat & Custom Overrides (16 Dec 2026)
- **OpenGOAL Bridge (`Shared/JakBridgeShared.h` v8, `patches/`):**
  - Added `--ue-overlay` hidden `1280x720` OpenGL offscreen FBO + lock-free `Local\JakPoC_Overlay_SHM_v1` compositor feed, controller `Start` pass-through to OG PS2 Progress/Pause ring & cutscenes, Zoomer-physics boat mode (`cmd_type=6`), and Dark/Light cross-game powers (`cmd_type=7`).
  - Rebuilt `gk.exe` & `shm_probe.exe`, synced `patches/opengoal-ue-bridge.patch` + `patches/opengoal-ue-bridge-files/`, and verified `git -C external\opengoal apply --check` exits `0`.
- **UE 5.8.4 Editor & Runtime (`JakBridge`, UE 5.9 forward-compatible):**
  - Upgraded `SJakTrilogyLauncher` with SDL3 + XInput controller navigation, `CONTINUE TRILOGY` (`JakTrilogyCampaign.json`), per-game `[READY]`/`[NEEDS ISO]` badges, `Fast World` vs `Full OG Title & Intro` start mode, and an async `SETUP & OVERRIDES` drawer (`GetOpenFileNameW` ISO picker, `Setup.ps1` pipe runner, `CustomOverrides/override_manifest.json` loader).
  - Added glowing **Precursor Rift Gate** landmarks linking Jak 1 <-> Jak II <-> Jak 3 (`[F]`/`Triangle`), `fishermans-boat` Zoomer visual + speed HUD (`[B]`), Dark Jak Surge (`[Z]`), Light Jak Glide (`[G]`/`Hold Space`), Light Jak Flash Freeze (`[X]` + 0.5x sim vignette), and non-deprecated `RHICmdList.UpdateTexture2D` overlay rendering in `AJakBridgeHUD`.
  - Added `docs/CONTINUOUS_TRILOGY_AND_CROSS_GAME.md`, `docs/CUSTOM_ASSETS_AND_OVERRIDES.md`, `CustomOverrides/override_manifest.example.json`, and UE 5.9 upgrade instructions in `README.md`.
  - Audited clean (`Tracked: 73 | Over5MB: 0 | BadPath: 0 | BadText: 0`).

## UE 5.9 Migration & Live Verification (16 Dec 2026)
- Upgraded `JakHybridUE/JakHybridUE.uproject` to `EngineAssociation: "5.9"` via `tools/upgrade_to_ue59.ps1`.
- Added `%USERPROFILE%\Epic Games\UE_5.9` discovery fallback to `Play.cmd`, `Setup.ps1`, and `tools/upgrade_to_ue59.ps1` alongside `%ProgramFiles%\Epic Games` and registry/launcher manifest paths.
- Updated `SJakTrilogyLauncher` hub banner to `UE5.9 LUMEN  •  OPENGOAL CONNECTED TRILOGY` and built `JakHybridUEEditor Win64 Development` on **UE 5.9.0 (`5.9.0-61469031`)** with zero errors and zero deprecation warnings.
- Verified live Sandover Village + `SingleLayerWater` bay + Precursor Rift Gate + `gk.exe --ue-bridge --ue-overlay` (`59.82 Hz`, `Actors=20`) in `logs/verify_world_ue59.png` and `logs/verify_launcher_ue59.png`.

## Contributor Turnkey Package, Single Play.cmd & Ottselesque Menu Typography (16 Dec 2026)
- **Root Cleanup & Single Launcher:** Archived superseded per-game `Play_Jak*_UE5.cmd` / `Run_Sandover_Hybrid.cmd` scripts, old root screenshots, and `[ANTIQUATED] UserArtKit` out of repo root so `Setup.cmd` + `Play.cmd` are the sole entrypoints; verified `Play.cmd` end-to-end on UE 5.9 (`verify_play_ottselesque.png`).
- **Ottselesque Display Typography (`JakBridgeStyleHelpers.h`):** Wired runtime loading of `CustomOverrides/Fonts/Ottselesque-Regular.otf`/`.ttf` via UE 5.9 non-deprecated `FStandaloneCompositeFont` into `SJakTrilogyLauncher` & `SJakRemasterMenu` with automatic fallback; font binaries are gitignored alongside `CustomOverrides/Fonts/README.md` crediting Christopher Kirk-Nielsen.
- **Stage 2 Fresh-Clone Import Gap Closed:** Added path-portable `tools/import_from_opengoal.py`, made `tools/build_game_levels.py` path-portable, enabled `sanitize_gltf_joints.py` -> `import_from_opengoal.py` -> `rebuild_water_single_layer.py` inside `Setup.ps1`, and added `.github/ISSUE_TEMPLATE/bug_report.md` + `.github/PULL_REQUEST_TEMPLATE.md`.
- **Setup.ps1 Fresh-Clone Sanity Fixes:** Removed stray merge lines in `Setup.ps1`, ordered `uebuild` before `import` (so `JakHybridUEEditor` exists before Python import scripts execute), fixed undefined `$Python` + added optional `numpy` guard for `sanitize_gltf_joints.py`, and verified `Setup.ps1 -CheckOnly` + `git apply --check`.
