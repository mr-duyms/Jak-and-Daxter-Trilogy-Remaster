# Two File Sets & OpenGOAL-Style Trilogy Launcher Architecture

## 1. One Trilogy Lobby vs. Three Separate Projects
Keep **all three games inside one unified project (`JakHybridUE` + `SJakTrilogyLauncher`)** rather than splitting into three separate Unreal projects:
- The existing Slate Trilogy Hub (`L_JakTrilogy_Launcher` / `SJakTrilogyLauncher`) already houses **JAK AND DAXTER**, **JAK II**, and **JAK 3** together, sharing `JakBridge`, `Shared/JakBridgeShared.h`, master materials, and the OpenGOAL bridge patch.
- Splitting into 3 projects would triple the C++ plugin maintenance and break the unified Trilogy Hub flow.
- Instead, the public launcher can treat **Jak 1 as the default/required ISO**, with **Jak II** and **Jak 3** unlocking in the same lobby as optional ISOs are provided.

---

## 2. Why Not Push the Full 56 GB Game Files to a Private GitHub Repo?
1. **GitHub technical limits:** GitHub rejects any single file over **100 MB**, warns above **50 MB**, and flags repos over **5 GB** (even private repos). Free GitHub LFS only includes **1 GB** storage / bandwidth, while `JakAndDaxterTrilogyRemaster` is ~56 GB on disk (`JakHybridUE/Content/` alone is ~20 GB across 62k `.uasset`/`.umap` files, plus `opengoal/decompiler_out/` ~25.7 GB).
2. **Copyright / DMCA:** Extracted Naughty Dog geometry, textures, audio, and `.uasset`s converted from them cannot safely be hosted on GitHub — even privately — and conflict with Clause 4 of [CONTRIBUTOR_AGREEMENT.md](CONTRIBUTOR_AGREEMENT.md).

---

## 3. The Two File Sets (Clean Split)

### File Set A — Full Playable Local/Private Backup (Not on GitHub)
For your own private backup / external SSD / private cloud drive (to preserve the exact current working Trilogy build without wasting space):
- Use `tools/export_full_backup.ps1` (supports `-DryRun` and `-Destination <path>`).
- **Includes:**
  - `JakHybridUE/Content/` (all imported Jak 1/2/3 maps, meshes, materials)
  - `JakHybridUE/Config/`, `JakHybridUE/Source/`, `JakHybridUE/Plugins/JakBridge/` (without build temp)
  - `opengoal/out/build/Release/bin/` (compiled `gk.exe`, `extractor.exe`, `decompiler.exe`)
  - `opengoal_config/`, `Shared/`, `patches/`, `tools/` (excluding logs/dumps), launchers (`*.cmd`, `*.ps1`), `docs/`, `README.md`, `LICENSE`
- **Excludes (~35 GB of regenerable temp/intermediates):**
  - `opengoal/decompiler_out/`, `JakHybridUE/RawAssets/`, `**/Intermediate/`, `**/Saved/`, `**/DerivedDataCache/`, `logs/`, `BugReports/`
- **Result:** A clean, immediately playable ~21 GB archive (even smaller if compressed).

### File Set B — Public Code-Only Repo + Our OpenGOAL-Style Launcher (`github.com/mr-duyms/Jak-and-Daxter-Trilogy-Remaster`)
100% original code, scripts, patches, and docs (~500 KB total) so anyone can clone/download and build their own playable copy from their own PS2 ISO:

1. **Stage 1 (Done):** Code-only repo skeleton, `external/opengoal` submodule + `patches/opengoal-ue-bridge.patch`, `Setup.ps1` / `Setup.cmd`, `Play.cmd`, `LICENSE`, `.gitignore`.
2. **Stage 2 (In Progress — Core Done Now):** Make C++ (`JakBridgeSubsystem.cpp`, `JakBridgeHUD.cpp`, `JakBridgeWorldManager.cpp`), `DefaultEngine.ini`, and `tools/` scripts path-portable (no `C:/Users/<user>/...`), add UE 5.9 support, fix water with `SingleLayerWater`, and migrate `tools/` import scripts to build master materials procedurally on a clean checkout.
3. **Stage 3 (Next):** Extend `SJakTrilogyLauncher` inside the lobby with a native **SETUP** screen (Windows ISO file picker, ISO validation, background `extractor.exe` / `decompiler.exe` / import runner via `FPlatformProcess::CreateProc`, progress bar + log panel, and Play unlock per game).
4. **Stage 4 & 5 (Public End-User Launcher — No 100 GB UE Editor Needed):** Replace editor-only `.uasset`/`.umap` importing with runtime GLB/PNG loading + procedural level assembly inside a packaged Win64 Shipping build (`JakTrilogyLauncher.exe` + prebuilt `gk.exe`/`extractor.exe`/`decompiler.exe`), audited clean of any Naughty Dog assets before public release on GitHub Releases.
