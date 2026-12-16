# Jak & Daxter Hybrid — OpenGOAL + Unreal Engine 5.9 / 5.8

> **Status (16 Dec 2026): Stage 2 + Stage 3 Launcher, OG 2D Overlay, Zoomer Boat, Continuous Trilogy, and Custom Overrides landed — upgraded and verified live on Unreal Engine 5.9.0 (`5.9.0-61469031`) with UE 5.8 fallback.** See [Current state](#current-state), [Two File Sets & Launcher Plan](docs/TWO_FILE_SETS_AND_LAUNCHER_PLAN.md), [Continuous Trilogy & Cross-Game Systems](docs/CONTINUOUS_TRILOGY_AND_CROSS_GAME.md), and [Custom Assets & Overrides](docs/CUSTOM_ASSETS_AND_OVERRIDES.md) before you start.

A personal, non-commercial fan project that runs *Jak and Daxter: The Precursor Legacy* (plus early *Jak II* & *Jak 3* support in the shared Trilogy Lobby) with the open-source **OpenGOAL** engine doing the gameplay and audio, and **Unreal Engine 5.9** (with **UE 5.8** fallback) doing the rendering (Lumen/Nanite + `SingleLayerWater`).

This project is **not affiliated with, endorsed by, or sponsored by Naughty Dog or Sony Interactive Entertainment**. Jak and Daxter is their property.

## You must own the game

This repository contains **code only**. It does **not** include the game, the ISO, or any extracted models, textures, audio or levels. You need your own legally owned copy of *Jak and Daxter: The Precursor Legacy* (PS2 disc image / ISO). Setup reads your ISO on your own PC and builds the game data there, the same way the OpenGOAL launcher does.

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
git clone --recurse-submodules https://github.com/mr-duyms/Jak-n-Daxter.git
cd Jak-n-Daxter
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
6. Import the levels and characters into the Unreal project *(not portable yet, see below)*.
7. Build the Unreal project (`JakHybridUEEditor`, Win64 Development).
8. Write `setup_settings.json` (local only, gitignored).

Setup can be run again; finished steps are skipped (`-Force` redoes everything, `-Skip <step>` skips one, `-CheckOnly` only checks prerequisites). Logs go to `logs\setup.log`.

## Play

Double-click `Play.cmd`. It finds UE 5.9 (or UE 5.8 fallback via `UE_ROOT`, `setup_settings.json`, or the default install folder) and opens the launcher menu. Choose **JAK AND DAXTER**.

When the launcher Setup screen is opened (`SETUP & OVERRIDES` / `[O]`), pick your PS2 ISO via the Windows file dialog, run `Setup.ps1` with the live progress log, or reload contributor asset manifests from `CustomOverrides/override_manifest.json`.

## Continuous Trilogy, OG 2D Overlay & Cross-Game Powers

- **Trilogy Hub (`SJakTrilogyLauncher`):** Full SDL3 + XInput controller navigation, `CONTINUE TRILOGY` unified campaign resume (`JakTrilogyCampaign.json`), per-game `[READY]`/`[NEEDS ISO]` status badges, `Fast World` vs `Full OG Title & Intro` start mode, and the `SETUP & OVERRIDES` drawer (`[O]`).
- **Authentic OG Menus & Cutscenes (`--ue-overlay`):** Composites OpenGOAL's hidden `1280x720` OpenGL overlay into UE5 via `Local\JakPoC_Overlay_SHM_v1`. Controller `Start` opens OpenGOAL's original PS2 Progress Ring / Pause Menu while `Esc`/`Tab`/`P`/`Select` opens the UE5 Remaster Settings menu.
- **Zoomer-Physics Boat Mode (`[B]`):** Hover, boost (`Shift`/`L1`), and carving roll physics replacing the spooled Jak 1 boat ride.
- **Precursor Rift Gates & Backported Powers:** Enter glowing Rift Gates (`[F]`/`Triangle`) linking Jak 1 <-> Jak II <-> Jak 3, or activate **Dark Jak Surge (`[Z]`)**, **Light Jak Glide (`[G]` / hold `[Space]`)**, and **Light Jak Flash Freeze (`[X]`)**. See [docs/CONTINUOUS_TRILOGY_AND_CROSS_GAME.md](docs/CONTINUOUS_TRILOGY_AND_CROSS_GAME.md) and [docs/CUSTOM_ASSETS_AND_OVERRIDES.md](docs/CUSTOM_ASSETS_AND_OVERRIDES.md).

## Current state

This repo is being prepared in stages. Stage 1 (repo, docs, scripts) is done, and Stage 2 core portability (`DefaultEngine.ini`, `JakBridgeSubsystem`, `JakBridgeHUD`, `JakBridgeWorldManager`, `SingleLayerWater` material builder, UE 5.9 script support, Contributor Agreement) has landed. Until the rest of Stage 2 lands:

- The Unreal import scripts in `tools/` and the legacy `Play_*.cmd` launchers still contain personal paths from the original development PC and remain held out of the repo for now, so **a fresh clone does not build full visual maps yet**, and `Setup` skips the import step (unless `-ForceImport`).
- A fresh clone has **no Unreal content at all** (no maps, meshes or materials). Everything visual has to be generated on your PC from your own ISO.
- The `extract` step's data-folder layout has not been tested end to end on a clean machine.

See [docs/TWO_FILE_SETS_AND_LAUNCHER_PLAN.md](docs/TWO_FILE_SETS_AND_LAUNCHER_PLAN.md) and [docs/WATER_EVALUATION.md](docs/WATER_EVALUATION.md) for the roadmap: Stage 2 full tool portability, Stage 3 Setup screen inside the launcher menu, Stage 4 runtime asset loading (no Unreal Editor needed), Stage 5 packaged release.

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

- Early proof of concept. Expect bugs, missing effects and rough spots.
- The current setup needs the Unreal Editor installed (about 100 GB). The packaged, no-editor release is planned.
- Jak II and Jak 3 are in the project but are not part of this release.
- Title and demo sequences are incomplete.

## Credits

- **OpenGOAL team and contributors** — the open-source engine and tools this project is built on (ISC licence): https://github.com/open-goal/jak-project
- Naughty Dog — the original *Jak and Daxter: The Precursor Legacy*.
- Epic Games — Unreal Engine 5.

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md) and [CONTRIBUTOR_AGREEMENT.md](CONTRIBUTOR_AGREEMENT.md) before contributing code, art, shaders, or documentation.

## Licence

The original code and scripts in this repository are under the MIT licence (see `LICENSE`). This covers only our own code. OpenGOAL keeps its ISC licence. No licence is granted for any Naughty Dog or Sony material, and none is included here.
