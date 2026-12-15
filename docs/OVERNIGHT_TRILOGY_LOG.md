# Overnight Trilogy Scale-Out & Remaster Polish Log

Started: `2026-12-14 23:16 NZDT`  
Baseline Gate 2 State (`C:` **151.99 GB** free):
- **Jak 1:** `22` / `22` levels imported, Pass 16 master lighting/clouds/waterfalls/grass. (`Content\Authentic`: `1.61 GB`)
- **Jak 2:** `10` / `146` levels imported (`prison` vertical slice), `54` / `734` Merc actors, `1` UI PNG imported (`cover.png` — subfolder PNGs skipped by `glob('*.png')`). (`Content\Jak2`: `1.77 GB`, `decompiler_out\jak2`: `10.61 GB`)
- **Jak 3:** `11` / `272` levels imported (`wascitya` vertical slice), `98` / `864` Merc actors. (`Content\Jak3`: `1.38 GB`, `decompiler_out\jak3`: `14.47 GB`)
- **Launchers:** `Play_JakTrilogy_UE5.cmd`, `Play_Jak1_UE5.cmd`, `Play_Jak2_UE5.cmd`, `Play_Jak3_UE5.cmd`.

---

## Step 1 — Diagnostics & `build_game_levels.py` Hardening

### Findings
- **Jak 3 Black Sky Root Cause Diagnosed (Zero Guessing):** Raycasting camera viewport rays (`(sx, sy)` across top 25% of frame from `CamUE = (2242.1, -67.0, 11.75) m`) against all 5 Spargus GLBs proved `waspala/waspala-yellow-01` (Spargus Palace floor at `Z = +24 m`) hovers directly above Spargus South (`L_wascitya`), occluding the sky whenever `L_waspala` is force-prefetched as a neighbor (`GetNeighborLevels()`).
- **Root Cause for Missing Jak 2 UI PNGs:** `tools/build_game_levels.py` used `src_ui.glob("*.png")` instead of `rglob("*.png")`, missing the `223` `Jak II - Refreshed HUD 1.2` PNGs nested in 27 bucket subdirectories (`level-default-minimap/`, `ctywide-minimap/`, `gamefont/`, etc.).
- **`build_game_levels.py` Hardened:** Upgraded with recursive UI import + priority deduplication, `--skip-existing` level skip behavior, Pass-16 cloud/moon/SkyAtmosphere/PostProcess master rig, `< 512` byte GLB guard, try/except batch resilience, and `--hub-cards-only`.

---

## Step 2 — Refreshed HD UI Import & Master World Rig Upgrade
- `--game jak2 --ui-only`: `EXIT=0` -> **219** unique UI textures imported & verified in `/Game/Jak2/UI/OGHud` (including `hud-jak-head-01`, `hud-darkjak-head-01`, `hud-darksymbol-lit-01`, `hud-skullgem`, `hud-orb`, `hud-gun-{yellow,red,blue,purple}-01`, `hud-health-01..04`).
- `--game jak2 --persistent-only --force`: `EXIT=0` -> `L_Jak2World_Hybrid` rebuilt with Pass-16 Volumetric Clouds, Moon, Sun light-shaft bloom, SkyAtmosphere, SkyLight (`1.65`), and ACES/Lumen PostProcessVolume.
- `--game jak3 --persistent-only --force`: `EXIT=0` -> `L_Jak3World_Hybrid` rebuilt with the same Pass-16 cloud/sky/lighting/PostProcess rig.

---

## Step 3 — Cross-Game `JakBridge` C++ Upgrades & Compile
- Removed `waspala` prefetch from Spargus outdoor `GatherHubHorizonNeighbors()` (`JakBridgeWorldManager.cpp`) and expanded Jak 2/3 Haven City, Forest, Sewers, Wasteland, and Spargus streaming neighbors + all 9 RemasterEngine biome palettes + coastal ocean gating + `RecaptureSky()` trigger.
- Upgraded `JakBridgeHUD.{h,cpp}` with Refreshed HD 1.2 icons (`hud-jak-head-01`, `hud-darkjak-head-01`, `hud-darksymbol-lit-01`, `hud-skullgem`, `hud-orb`, `hud-gun-{yellow,red,blue,purple}-01`), Jak 3 12-mode Morph Gun labels, expanded zone names/warps, and the **Remaster Color Grade** stepper persisted in `JakRemasterSettings.json`.
- Extended `AJakBridgeActorVisual::UpdateEcoGlow()` to drive Dark Eco purple, Light Eco radiant cyan, and Morph Gun color accents on `jakb`, `jakb-c`, and `jakc-highres`.
- Added 16:9 Hub card artwork slot (`T_Card_Jak{1,2,3}` via `TStrongObjectPtr<UTexture2D>`) in `SJakTrilogyLauncher.{h,cpp}`.
- **Compiled:** `Build.bat JakHybridUEEditor Win64 Development` -> `Result: Succeeded` (`BUILD_EXIT=0`).

---

## Step 4 — Disk-Smart Curated Showcase World + Key Merc Import + Launcher Rebuild
- **4A/4B Pivot (`task-1221` stopped at 37 Jak 2 levels, `68.19 GB` free):**
  - Blind alphabetical batching consumed ~1.8–2.9 GB/level in Zen/DDC + duplicate `RawAssets` copies; removed redundant GLBs under `JakHybridUE/RawAssets/Jak{2,3}/{Levels,MercActors}` (`~1.58 GB` reclaimed).
  - Optimized `tools/build_game_levels.py`: zero-copy direct import from `opengoal/decompiler_out/`, batched dirty saves (removed per-MI/SM `save_loaded_asset` flushes), and added `MAX_BG_MESH_NODES = 350` node-count safety guard.
- **Root-Cause Discovery (`foresta`/`forestb` VM Spike):**
  - `foresta-background.glb` contains **1,468** mesh nodes (`1,394` `wind-group-*` nodes) and `forestb-background.glb` contains **671** mesh nodes (`616` `wind-group-*` nodes). Importing 1,394 individual meshes triggers ~70 MB/mesh parallel static-mesh build allocations (~97 GB Windows Pagefile commit spike and >10 min stall). Added the `> 350` mesh-node guard cleanly and selected `<= 173`-node showcase zones instead.
- **Curated Showcase Level Batches (All `EXIT=0`, 0 errors):**
  - `J2-A` (`forest, forestb, mountain`): `DT=139.3s`, `FreeGB=109.10`
  - `J2-B` (`ruins, sewer, stadium`): `DT=145.5s`, `FreeGB=108.24`
  - `J3-A` (`desertd, templea, templex, precura`): `DT=135.5s`, `FreeGB=99.53`
  - `J3-B` (`volcanoa, ctywide, ctyport`): `DT=149.5s`, `FreeGB=98.46`
  - `J3-C` (`ctysluma, mhcitya, sewc, sewd`): `DT=151.7s`, `FreeGB=97.42`
  - `J2-C` (`strip, palroof, nest`): `DT=177.2s`, `FreeGB=96.08`
- **Priority Merc Actor Batches (`120` Jak 2 + `120` Jak 3 keys in 40-key batches, all `EXIT=0`):**
  - `MERC_jak2_0..2`: `128.3s / 41.4s / 41.0s`, `FreeGB=95.75`
  - `MERC_jak3_0..2`: `81.5s / 35.7s / 39.8s`, `FreeGB=95.46`
- **Final Imported Assets on Disk (Step 4 End):**
  - **Jak 1:** `22` zones (untouched)
  - **Jak 2:** `46` zones (`L_*.umap`), `174` Merc actors, `219` UI PNGs
  - **Jak 3:** `22` zones (`L_*.umap`), `218` Merc actors
  - **Disk Space:** **`95.46 GB` free** (comfortably above `45.0 GB` budget / `40.0 GB` hard floor)
- **Launcher Rebuild:** Updated `SJakTrilogyLauncher.cpp` to count `L_*.umap` dynamically via `IFileManager::Get().FindFiles(...)` (`PLAYABLE WORLD • %d ZONES`); `Build.bat JakHybridUEEditor Win64 Development` -> `Result: Succeeded` (`BUILD_EXIT=0`, `DT=15.3s`).

---

## Step 5 — Cross-Game Waterfalls & 3D Grass HISM (`apply_trilogy_foliage_and_waterfalls.py`)
- Fixed UE5 embedded Python compatibility (pure-Python glTF triangle sampler replacing `numpy`, `SubobjectDataSubsystem` HISM creation on `StaticMeshActor`) and verified `STEP5_VFX EXIT=0 DT=48.7s FreeGB=95.45`.
- **Total Waterfalls Spawned (`101`):**
  - Jak 2 (`60`): `ctypal=27`, `forest=6`, `mountain=9`, `stadium=18`
  - Jak 3 (`41`): `desertd=10`, `sewc=1`, `sewd=2`, `templea=1`, `templex=7`, `waspala=20`
- **Total 3D Grass HISM Instances (`19,722` using `SM_MWAM_GrassA..D`):**
  - Jak 2 (`16,245`): `ctyfarma=2000`, `ctyfarmb=2000`, `ctypal=1800`, `ctysluma=1400`, `forest=3600`, `forestb=1083`, `mountain=2800`, `ruins=1562`
  - Jak 3 (`3,477`): `deserta=624`, `desertb=7`, `desertd=46`, `wascitya=1600`, `wascityb=1200`

---

## Step 6 — Gate 3 Live 1920x1080 Verification & Visual Inspection (PASS)
- **Jak 1 (`L_JakWorld_Hybrid`):** `EXIT=0`, `DT=55.7s`, `Hz=60.47`, `Actors=19`, `eichar-lod0` (`81/84` bones), `tools/verify_trilogy_jak1.png` (`4,066,526 B`) visually verified pristine (waterfalls, ocean, foliage, HD HUD, zero regressions).
- **Jak 2 (`L_Jak2World_Hybrid`):** `EXIT=0`, `DT=87.2s`, `Hz=59.99`, `Actors=12`, `Level=prison`, `174` Indexed SkelMeshes, `tools/verify_trilogy_jak2.png` (`3,263,456 B`) visually verified (green eco gas vents, Fortress Prison geometry & lighting). *(Note: UE5 logged a non-fatal handled `ensure` on morph target count buffer mismatch in `SkeletalRenderGPUSkin.cpp:1530`; `EXIT=0`.)*
- **Jak 3 (`L_Jak3World_Hybrid`):** `EXIT=0`, `DT=36.1s`, `Hz=59.99`, `Actors=64`, `Level=wascitya`, `tools/verify_trilogy_jak3.png` (`3,599,786 B`) visually verified: **clear desert sky with ZERO `waspala` overhead occlusion**, crisp Spargus lighting, Refreshed HD 1.2 icons (`hud-jak-head-01`, `hud-gun-yellow-01`, `hud-skullgem`, `hud-orb`).
- **Hub Beauty Cards (`--hub-cards-only`):** `EXIT=0`, `DT=21.6s` -> imported `/Game/UI/TrilogyHub/T_Card_Jak{1,2,3}`.
- **Trilogy Hub (`L_JakTrilogy_Launcher`):** `EXIT=0`, `DT=31.1s`, `tools/verify_trilogy_hub.png` (`625,613 B`) visually verified with 3 hero artwork banners and dynamic counts (`22`, `46`, `22` zones), `LINGERING=0`.

---

## Step 7 — Final Sync & Handover State
- Updated `docs/GAME_MANIFEST.json` programmatically from exact disk scan (`JSON_TOOL_EXIT=0`):
  - **Jak 1:** `22` zones
  - **Jak 2:** `46` zones, `174` Merc actors, `219` UI PNG assets
  - **Jak 3:** `22` zones, `218` Merc actors
- Updated `docs/KNOWN_FIXES_AND_INVARIANTS.md` and `PROJECT_BIBLE.md`.
- **Witcher 3 Cinematic Pre-Game Hub Upgrade (`SJakTrilogyLauncher.{h,cpp}`):** Upgraded `/Game/Maps/L_JakTrilogy_Launcher` to a full-bleed 1920×1080 dynamic world backdrop (`T_Card_Jak1..3` swapped live on hover/selection), left obsidian glass command rail (`500px`) with `I / II / III` chapter rows, high-contrast obsidian+gold CTA button, live `COLOR GRADE` stepper (`< Auto Biome >` persisted to `Saved/Config/JakRemasterSettings.json`), chapter highlights panel, and bottom-right spotlight + 3-thumbnail quick-switch strip. Rebuilt (`BUILD_EXIT=0`, `8.4s`) and visually verified at 1920×1080 (`tools/verify_trilogy_hub.png`, `2,282,543 B`, `LINGERING=0`).
- Final disk headroom: **`95.38 GB` free** on `C:` (well above `40.0 GB` guardrail); `LINGERING=0`.

---

## Step 8 — Morning Follow-Up Fixes (Warps, Sand Textures, Ambient Witcher 3 Launcher & Dev Mode)
- **Jak 2 & Jak 3 Continue Warps:** Fixed `jak3/kmachine_extras.cpp` (method `19`, `intern_from_c(-1, 0, ...)`) and `jak2/kmachine_extras.cpp` (method `20`, invoking `start` via `_call_goal8_asm_win32` with `pp = *dproc*` once `FIX_SYM_LOADING_LEVEL == FIX_SYM_GLOBAL_HEAP`). Rebuilt OpenGOAL (`REBUILD_EXIT=0`) and verified live via `tools/shm_probe.exe --game jak2 --warp ctyport-start` (`JAK2_EXIT=0`, `60.00 Hz`) and `--game jak3 --warp templea-start` (`JAK3_EXIT=0`, `60.00 Hz`). Updated `JakBridgeHUD.cpp` with `13` verified Jak 2 and `14` verified Jak 3 continue points, fixed Tab 0 row count (`19`, `1..16`), and hid `Sandover Quick Spot` in Jak 2/3.
- **Jak 3 & Jak 2 Stretched Texture Fix:** Ran `tools/fix_trilogy_texture_wrap.py` (`WRAP_EXIT=0`): scanned `10,048` textures and switched `7,692` clamped textures under `/Game/Jak{2,3}/Authentic` to `TA_WRAP` (`build_game_levels.py` also enforces `TA_WRAP` on future imports).
- **Minimalist Witcher 3 Menu + Live 3D Ambient Idle Scene:** Rebuilt `L_JakTrilogy_Launcher` (`--launcher-only`, `LAUNCHER_EXIT=0`) with full Pass-16 lighting and `Global_OceanGrid`; added `bAmbientLauncherMode` (`JAK_INPUT_NEUTRAL_PAD` in `UJakBridgeSubsystem` so OpenGOAL runs authentic idle animations), calibrated front-3/4 portrait camera in `AJakBridgeCameraActor`, suppressed gameplay HUD on the launcher, redesigned `SJakTrilogyLauncher` into a borderless `410px` left typographic rail over the live 3D scene, and refined `SJakRemasterMenu` glass styling.
- **Dev Mode & `BugReports/` Tracker:** Added `Play_JakTrilogy_DevMode.cmd` (`-JakDevMode`), launcher `DEV MODE` toggle, `F8`/`F12`/`L3+R3` snapshot capture writing `BugReports/bug_<game>_<level>_<timestamp>.{png,json}` + `BugReports/index.jsonl`.
- **Verification:** Rebuilt `JakHybridUEEditor` (`BUILD_EXIT=0`, `5.39s`) and visually verified 1920×1080 captures `verify_trilogy_hub.png`, `verify_trilogy_jak3.png`, `verify_trilogy_jak2.png`, and `verify_trilogy_jak1.png`.
