# Jak and Daxter Trilogy Remaster (OpenGOAL + Unreal Engine 5.9 / 5.8)

> **Project Website, Showcase, Playtest Waitlist & Bug Guide:** https://mr-duyms.github.io/Jak-and-Daxter-Trilogy-Remaster/
> **Official Playtest Discord Server:** https://discord.gg/KAMjMDRhFu

> **Status (16 Dec 2026): Stage 2 + Stage 3 Launcher, OG 2D Overlay, Zoomer Boat, Continuous Trilogy, and Custom Overrides landed — upgraded and verified live on Unreal Engine 5.9.0 (`5.9.0-61469031`) with UE 5.8 fallback.** See [Current state](#current-state), [Two File Sets & Launcher Plan](docs/TWO_FILE_SETS_AND_LAUNCHER_PLAN.md), [Continuous Trilogy & Cross-Game Systems](docs/CONTINUOUS_TRILOGY_AND_CROSS_GAME.md), and [Custom Assets & Overrides](docs/CUSTOM_ASSETS_AND_OVERRIDES.md) before you start.

A personal, non-commercial fan project that runs *Jak and Daxter: The Precursor Legacy* (plus early *Jak II* & *Jak 3* support in the shared Trilogy Lobby) with the open-source **OpenGOAL** engine doing the gameplay and audio, and **Unreal Engine 5.9** (with **UE 5.8** fallback) doing the rendering (Lumen/Nanite + `SingleLayerWater`).

This project is **not affiliated with, endorsed by, or sponsored by Naughty Dog or Sony Interactive Entertainment**. Jak and Daxter is their property.

## You must own the game

This repository includes our original code, build scripts, and the team's remastered meshes, AI-upscaled textures, HD replacement textures, custom eyes, and HD HUD assets under `JakHybridUE/RawAssets/`. It does **not** include the game ISO, compiled `.uasset`/`.umap` files, or extracted game audio/levels. You need your own legally owned copy of *Jak and Daxter: The Precursor Legacy* (PS2 disc image / ISO). Setup reads your ISO on your own PC and builds the base game data there, the same way the OpenGOAL launcher does.

Do not share extracted game files or generated Unreal content with anyone.

## How it works

1. OpenGOAL's tools extract and compile the game from your ISO.
2. A headless OpenGOAL `gk.exe --ue-bridge` runs the original gameplay, physics, AI, checkpoints, saves and audio at 60 Hz.
3. The Unreal **JakBridge** plugin reads that state through shared memory and draws the world in UE 5.9 / 5.8.
4. Our launcher menu (the trilogy lobby) is where you set up and start the game.

## Requirements

- Windows 10/11 64-bit
- Your own Jak 1 ISO
- Git and Git LFS
- Python 3.10 or newer
- Visual Studio 2022 Build Tools (MSVC C++ tools, CMake, Ninja) and NASM
- **Developer path for now:** Unreal Engine 5.9 or 5.8 (Epic Games Launcher, free for personal use). See `tools/upgrade_to_ue59.ps1` for migrating an existing UE 5.8 checkout to UE 5.9.
- A GPU that runs UE 5 with Lumen and `SingleLayerWater`

> Planned: a packaged release that does not need the Unreal Editor. Setup will run inside our launcher: pick your ISO, watch the progress bar while it extracts and converts, then press Play.

## Getting it

```bat
git clone --recurse-submodules https://github.com/mr-duyms/Jak-and-Daxter-Trilogy-Remaster.git
cd Jak-and-Daxter-Trilogy-Remaster
```

If you cloned without submodules: `git submodule update --init --recursive`

## Upgrading to Unreal Engine 5.9

This checkout builds cleanly on **UE 5.8.4** with forward-compatible UE 5.9 APIs (including non-deprecated `RHICmdList.UpdateTexture2D`):

1. Open **Epic Games Launcher -> Unreal Engine -> Library -> Engine Versions (+)** and install **Unreal Engine 5.9** (uncheck Android / iOS / Linux target platforms under **Options** to keep the Win64 install compact at ~35 GB).
2. Close any running Unreal Editor windows and run:
   ```powershell
   powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\upgrade_to_ue59.ps1
   ```
3. Launch via `Play.cmd` (auto-detects UE 5.9 first, falling back to UE 5.8 if 5.9 is not installed).

## Setup

Double-click `Setup.cmd` (or run `Setup.ps1`). It will:

1. Check the prerequisites above and tell you what is missing and where to get it (free). It never installs anything by itself.
2. Fetch the pinned OpenGOAL version (`external/opengoal`) and apply our UE bridge patch from `patches/`.
3. Ask for the path to your Jak 1 ISO (or pass `-IsoPath "D:\path\to\your.iso"`).
4. Build OpenGOAL (`gk`, `goalc`, `extractor`, `decompiler`) with MSVC + Ninja.
5. Extract, decompile and compile your ISO into `gamedata\jak1\data`, then rip levels/actors/textures (stays on your PC, never committed).
6. Import the levels and characters from your extracted `decompiler_out` GLBs and apply the bundled remaster meshes, AI-upscaled PBR textures, HD replacements, and HD HUD assets into Unreal (`tools/import_from_opengoal.py` + `tools/rebuild_water_single_layer.py` + `tools/import_remaster_assets.py`, path-portable).
7. Build the Unreal project (`JakHybridUEEditor`, Win64 Development).
8. Write `setup_settings.json` (local only, gitignored).

Setup can be run again; finished steps are skipped (`-Force` redoes everything, `-Skip <step>` skips one, `-CheckOnly` only checks prerequisites). Logs go to `logs\setup.log`.

### Prebuilt Playtester Mode & OpenGOAL Auto-Detection

If you downloaded a prebuilt playtester release instead of cloning the full source repo, `Setup.cmd` runs in **Prebuilt Playtester Mode** automatically — you only need **Unreal Engine 5.9** (Option B) or **no Unreal Engine at all** (Option A Standalone `.exe`) unless you pass `-ForceFullBuild`.

- **Already playing Jak 1 / II / 3 / X via the official OpenGOAL Launcher?** Both `Setup.cmd` and `Play.cmd` (and `JakHybridUE.exe`) auto-detect your existing extracted `gamedata` from `%APPDATA%\OpenGOAL-Launcher\settings.json` (and standard OpenGOAL Launcher folders) so you don't need to re-extract your ISO.

### Standalone Playtester Install & Troubleshooting FAQ (Option A — No UE Editor Needed)

**Required base + optional chapter packs (from Discord `#playtest-downloads`):**
- `Standalone_01_Core_Jak1_v0.1.15-alpha.zip` (required — includes `JakHybridUE.exe`, `vc_redist.x64.exe`, self-contained legal OpenGOAL runtime & compiler, and Jak 1 content).
- Optional drop-in chapter packs (extract into the **same root folder** as `Core_Jak1`):
  - `Standalone_02_Chapter_Jak2_v0.1.15-alpha.zip`
  - `Standalone_03_Chapter_Jak3_v0.1.15-alpha.zip`
  - `Standalone_04_Chapter_JakX_v0.1.15-alpha.zip`
- **Important for `v0.1.15-alpha` base installs:** also extract `Standalone_ChapterMaps_Patch_v0.1.18-alpha.zip` (~5 MB) into the same root folder and run `Update.cmd` (fixes [#31](https://github.com/mr-duyms/Jak-and-Daxter-Trilogy-Remaster/issues/31), where Jak 2 / 3 / X showed `DOWNLOAD CHAPTER PACK TO PLAY` because the chapter `.umap` files were omitted from `MapsToCook`).

**Expected folder layout after extracting (watch out for Windows "Extract All..." nested subfolders!):**
```text
YourGameFolder\
├── JakHybridUE.exe
├── Play_Standalone.cmd
├── Setup.cmd / Update.cmd
├── opengoal\
└── JakHybridUE\
    └── Content\
        └── Paks\
            ├── global.utoc / global.ucas
            ├── pakchunk0-Windows.{pak,ucas,utoc}   (Core + Jak 1)
            ├── pakchunk2-Windows.{pak,ucas,utoc}   (Jak II — if installed)
            ├── pakchunk3-Windows.{pak,ucas,utoc}   (Jak 3 — if installed)
            ├── pakchunk4-Windows.{pak,ucas,utoc}   (Jak X — if installed)
            └── pakchunk20-Windows_P.{pak,ucas,utoc}  (if on v0.1.15 base)
```
- **Common trap:** Right-clicking a zip in Windows Explorer and clicking **"Extract All..."** creates a nested folder like `YourGameFolder\Standalone_02_Chapter_Jak2_v0.1.15-alpha\JakHybridUE\Content\Paks\pakchunk2-Windows.ucas`, which the launcher cannot load. Either extract directly to `YourGameFolder\`, or run **`Update.cmd` / `Setup.cmd`** — both now automatically detect and move nested `pakchunk*` files into `JakHybridUE\Content\Paks\`.
- **BYO-ISO (Legal Disc Dumping):** We never supply or link game ISOs, BIOS files, or copyrighted assets. You must dump your own legally owned PS2 disc (or use your existing official OpenGOAL Launcher data). Once a chapter shows `NEEDS ISO SETUP`, open `SETUP & OVERRIDES` (`[O]`), select your own `.iso`, and click `RUN SETUP`.
- **Missing `VCRUNTIME140_1.dll`?** Run `Engine\Extras\Redist\en-us\vc_redist.x64.exe` bundled inside `Core_Jak1`.
- **Still stuck?** Check `JakHybridUE\Saved\Logs\JakHybridUE.log` for `[ChapterCheck] jak1=1 jak2=...` or ask in Discord `#install-help`.

## Play

Double-click **`Play.cmd`** (the single game launcher at repo root). It auto-detects Unreal Engine 5.9 (`%USERPROFILE%\Epic Games\UE_5.9`, `%ProgramFiles%\Epic Games\UE_5.9`, registry, or `setup_settings.json`), falls back cleanly to UE 5.8, and launches the **Trilogy Hub (`L_JakTrilogy_Launcher`)**.

### One-Click Hotfixes (`Update.cmd`)

Double-click **`Update.cmd`** to pull lightweight code, script, and binary updates (`00_Hotfix_Code_Binaries.zip`, ~15 MB) directly from GitHub Releases without re-downloading multi-gigabyte Content archives.

### Optional Menu Logo Font (Ottselesque)
To display the authentic fan-made *Jak and Daxter* **Ottselesque** logo typography in the Trilogy Hub and Remaster Menu:
1. Download `Ottselesque-Regular.zip` from Christopher Kirk-Nielsen's page: https://chriskirknielsen.com/fonts/ottselesque/
2. Place `Ottselesque-Regular.otf` (or `.ttf`) into `CustomOverrides/Fonts/` (gitignored locally; see [CustomOverrides/Fonts/README.md](CustomOverrides/Fonts/README.md)).

When the launcher Setup screen is opened (`SETUP & OVERRIDES` / `[O]`), pick your PS2 ISO via the Windows file dialog, run `Setup.ps1` with the live progress log, or reload contributor asset manifests from `CustomOverrides/override_manifest.json`.

## Continuous Trilogy, OG 2D Overlay & Cross-Game Powers

- **Trilogy Hub (`SJakTrilogyLauncher`):** Full SDL3 + XInput controller navigation, `CONTINUE TRILOGY` unified campaign resume (`JakTrilogyCampaign.json`), per-game `[READY]`/`[NEEDS ISO]` status badges, `Fast World` vs `Full OG Title & Intro` start mode, and the `SETUP & OVERRIDES` drawer (`[O]`).
- **Authentic OG Menus & Cutscenes (`--ue-overlay`):** Composites OpenGOAL's hidden `1280x720` OpenGL overlay into UE5 via `Local\JakPoC_Overlay_SHM_v1`. Controller `Start` opens OpenGOAL's original PS2 Progress Ring / Pause Menu while `Esc`/`Tab`/`P`/`Select` opens the UE5 Remaster Settings menu.
- **Zoomer-Physics Boat Mode (`[B]`):** Hover, boost (`Shift`/`L1`), and carving roll physics replacing the spooled Jak 1 boat ride.
- **Precursor Rift Gates & Backported Powers:** Enter glowing Rift Gates (`[F]`/`Triangle`) linking Jak 1 <-> Jak II <-> Jak 3, or activate **Dark Jak Surge (`[Z]`)**, **Light Jak Glide (`[G]` / hold `[Space]`)**, and **Light Jak Flash Freeze (`[X]`)**. See [docs/CONTINUOUS_TRILOGY_AND_CROSS_GAME.md](docs/CONTINUOUS_TRILOGY_AND_CROSS_GAME.md) and [docs/CUSTOM_ASSETS_AND_OVERRIDES.md](docs/CUSTOM_ASSETS_AND_OVERRIDES.md).

## Current state

This repo now includes the complete path-portable fresh-clone pipeline:
- `Setup.cmd` / `Setup.ps1` builds OpenGOAL, extracts your own legal ISO, runs `tools/sanitize_gltf_joints.py` + `tools/import_from_opengoal.py` + `tools/rebuild_water_single_layer.py` + `tools/import_remaster_assets.py` to generate UE 5.9 maps/materials/ocean and import the bundled remaster meshes & AI-upscaled/HD textures locally, and compiles `JakHybridUEEditor`.
- **Single-click launch:** Double-click `Play.cmd` to open the live Sandover Trilogy Hub.
- A fresh clone excludes generated `.uasset`/`.umap` files (`JakHybridUE/Content/`), ISO extracts (`decompiler_out/`, `opengoal/`), and optional `CustomOverrides/Fonts/*.otf`, while including all remaster source meshes and textures under `JakHybridUE/RawAssets/` (~400 MB) — everything Unreal-compiled is built cleanly on your PC from your own ISO + the included remaster assets.
- Stage 4 (runtime asset loading without Unreal Editor) and Stage 5 (packaged release) are tracked in [docs/TWO_FILE_SETS_AND_LAUNCHER_PLAN.md](docs/TWO_FILE_SETS_AND_LAUNCHER_PLAN.md) and [docs/WATER_EVALUATION.md](docs/WATER_EVALUATION.md).

## Publishing to GitHub (Repo Owner)

This local repository (`main`) is audited for code-only distribution (`docs/GITHUB_AUDIT.txt`). When you are ready to push to a public GitHub repository:

```bat
git remote add origin https://github.com/mr-duyms/Jak-and-Daxter-Trilogy-Remaster.git
git push -u origin main
```

For backing up your full ~20 GB local playable `Content/` + `opengoal/` snapshot privately, use `tools/export_full_backup.ps1` or private cloud storage (such as Google Drive) rather than pushing binaries to GitHub.

## Repository layout

| Path | What |
|---|---|
| `JakHybridUE/` | UE 5.9 project (`5.8` fallback): `Source/`, `Config/`, `Plugins/JakBridge/` (our C++ bridge, HUD, launcher menu). No `Content/` is committed. |
| `Shared/JakBridgeShared.h` | Shared-memory layout (`Local\JakPoC_Bridge_SHM_v1` & `Local\JakPoC_Overlay_SHM_v1`). |
| `CustomOverrides/` | Example contributor override manifest (`override_manifest.example.json`) for custom meshes/textures. |
| `external/opengoal/` | OpenGOAL (git submodule, pinned). |
| `patches/` | Our OpenGOAL changes: `opengoal-ue-bridge.patch` + new bridge source files. Applied by Setup. |
| `opengoal_config/` | OpenGOAL settings used by the bridge. |
| `tools/` | Editor Python import scripts and build helpers. |
| `docs/` | Design notes, findings and the release log. |

## Controls

| Action | Keyboard / mouse | Controller |
|---|---|---|
| Move | WASD | Left stick |
| Jump | Space | A |
| Punch | F / left mouse | X |
| Spin | E / right mouse | B |
| Crouch / roll | Ctrl / C | LB |
| Status HUD | H / L2 | Y |
| Pause / Progress Ring (OG) | Start (via controller) | Start |
| UE5 Remaster Settings Menu | Esc / Tab / P | Select / Share |
| Zoomer Boat / Powers / Rift Gate | B / Z / G / X / F | L1+Cross / Triangle |
| Console | ~ | |

## Known issues

- Early development build. Expect bugs, missing effects and rough spots.
- The current setup needs the Unreal Editor installed (about 100 GB). The packaged, no-editor release is planned.
- Jak II and Jak 3 are in the project but are not part of this release.
- Title and demo sequences are incomplete.

### Windows SmartScreen & Smart App Control

- **SmartScreen ("Windows protected your PC"):** Before extracting a downloaded release `.zip`, right-click the `.zip` -> **Properties -> Unblock -> Apply** (or click **More info -> Run anyway** on `Play.cmd` / `Update.cmd`).
- **Windows 11 Smart App Control (SAC):** Kernel-level SAC blocks unsigned alpha `.dll`/`.exe` binaries (`UnrealEditor-JakBridge.dll`, `gk.exe`) until binaries carry a trusted Authenticode signature ([#18](https://github.com/mr-duyms/Jak-and-Daxter-Trilogy-Remaster/issues/18)). Trying `JakHybridUE\JakHybridUE.uproject` directly checks whether only the `.cmd` wrapper was blocked. Please do **not** feel pressured to disable Smart App Control on your main PC. If you do choose to toggle it (`Settings -> Privacy & security -> Windows Security -> App & browser control -> Smart App Control settings`), run **Windows Update** first: up-to-date Windows 11 (24H2/25H2+) lets you toggle SAC Off and back On later without resetting Windows, while Windows Defender Antivirus and SmartScreen remain active.

## Credits

- **OpenGOAL team and contributors** — the open-source engine and tools this project is built on (ISC licence): https://github.com/open-goal/jak-project
- **Christopher Kirk-Nielsen** — creator of the *Ottselesque* Jak-inspired display font (optional download, personal/fan use): https://chriskirknielsen.com/fonts/ottselesque/
- Naughty Dog — the original *Jak and Daxter: The Precursor Legacy*, *Jak II*, and *Jak 3*.
- Epic Games — Unreal Engine 5.

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md) and [CONTRIBUTOR_AGREEMENT.md](CONTRIBUTOR_AGREEMENT.md) before contributing code, art, shaders, or documentation.

## Licence

The original code and scripts in this repository are under the MIT licence (see `LICENSE`). This covers only our own code. OpenGOAL keeps its ISC licence. No licence is granted for any Naughty Dog or Sony material, and none is included here.
