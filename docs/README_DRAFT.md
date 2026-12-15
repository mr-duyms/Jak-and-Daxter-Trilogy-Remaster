# Jak & Daxter Hybrid — OpenGOAL + Unreal Engine 5.8

> Draft README, 15 Dec 2026. Starting point for Claude; update to match what actually gets built.

A personal, non-commercial fan project that runs *Jak and Daxter: The Precursor Legacy* with the open-source **OpenGOAL** engine doing the gameplay and audio, and **Unreal Engine 5.8** doing the rendering (Lumen/Nanite).

This project is **not affiliated with, endorsed by, or sponsored by Naughty Dog or Sony Interactive Entertainment**. Jak and Daxter is their property.

## You must own the game

This repository contains **code only**. It does **not** include the game, the ISO, or any extracted models, textures, audio or levels. You need your own legally owned copy of *Jak and Daxter: The Precursor Legacy* (PS2 disc image / ISO). Setup reads your ISO on your own PC and builds the game data there, the same way the OpenGOAL launcher does.

Do not share extracted game files or generated Unreal content with anyone.

## How it works

1. OpenGOAL's tools extract and compile the game from your ISO.
2. A headless OpenGOAL `gk.exe --ue-bridge` runs the original gameplay, physics, AI, checkpoints, saves and audio at 60 Hz.
3. The Unreal **JakBridge** plugin reads that state through shared memory and draws the world in UE 5.8.
4. Our launcher menu (the trilogy lobby) is where you set up and start the game.

## Requirements

- Windows 10/11 64-bit
- Your own Jak 1 ISO
- Git and Git LFS
- Python 3.10 or newer
- Visual Studio 2022 Build Tools (MSVC C++ tools, CMake, Ninja) and NASM
- **Developer path for now:** Unreal Engine 5.8 (Epic Games Launcher, free for personal use)
- A GPU that runs UE 5.8 with Lumen

> Planned: a packaged release that does not need the Unreal Editor. Setup will run inside our launcher: pick your ISO, watch the progress bar while it extracts and converts, then press Play.

## Getting it

```bat
git clone --recurse-submodules https://github.com/mr-duyms/Jak-n-Daxter.git
cd Jak-n-Daxter
```

If you cloned without submodules: `git submodule update --init --recursive`

## Setup

Double-click `Setup.cmd` (or run `Setup.ps1`). It will:

1. Check the prerequisites above.
2. Fetch the pinned OpenGOAL version and apply our UE bridge patch.
3. Ask for the path to your Jak 1 ISO.
4. Build OpenGOAL (`gk`, `extractor`, `decompiler`).
5. Extract, decompile and compile your ISO into `gamedata\jak1\data` (stays on your PC, never committed).
6. Import the levels and characters into the Unreal project.
7. Build the Unreal project.

Setup can be run again; finished steps are skipped. Logs go to `logs\setup.log`.

## Play

Double-click `Play.cmd`. The launcher menu opens. Choose **JAK AND DAXTER**.

When the launcher Setup is built, the flow will be: **Setup** (pick ISO, extract, convert, progress bar) then **Play**.

## Controls

| Action | Keyboard / mouse | Controller |
|---|---|---|
| Move | WASD | Left stick |
| Jump | Space | A |
| Punch | F / left mouse | X |
| Spin | E / right mouse | B |
| Crouch / roll | Ctrl / C | LB |
| Status HUD | Tab | Y |
| Pause | P | Start |
| Console | ~ | |

## Known issues

- Early proof of concept. Expect bugs, missing effects and rough spots.
- The current setup needs the Unreal Editor installed. The packaged, no-editor release is planned.
- Jak II and Jak 3 are in the project but are not part of this release.
- Title and demo sequences are incomplete.

## Credits

- **OpenGOAL team and contributors** — the open-source engine and tools this project is built on (ISC licence): https://github.com/open-goal/jak-project
- Naughty Dog — the original *Jak and Daxter: The Precursor Legacy*.
- Epic Games — Unreal Engine 5.

## Licence

The original code and scripts in this repository are under the MIT licence (see `LICENSE`). This covers only our own code. OpenGOAL keeps its ISC licence. No licence is granted for any Naughty Dog or Sony material, and none is included here.
