# Contributing to Jak and Daxter Trilogy Remaster (OpenGOAL + UE5)

Thank you for helping build the *Jak and Daxter* OpenGOAL + Unreal Engine 5 fan project!

## 1. Contributor Agreement (Required)
Before submitting code, art, shaders, or docs, please read and sign [CONTRIBUTOR_AGREEMENT.md](CONTRIBUTOR_AGREEMENT.md) (volunteer, non-commercial, CC BY-NC-SA 4.0).

> **Note for maintainer:** Currently [LICENSE](LICENSE) lists MIT for the initial skeleton while [CONTRIBUTOR_AGREEMENT.md](CONTRIBUTOR_AGREEMENT.md) specifies CC BY-NC-SA 4.0 for contributions. Please keep your contributions compatible with the Contributor Agreement, and avoid adding any non-original or commercial-only assets.

## 2. Hard Rules (No ISOs, Compiled Content, or Marketplace Packs)
1. **Never commit or upload PS2 ISOs, compiled Unreal content, or raw game extracts.**
   - No `.iso`, `.bin`, `.chd`, `iso_data/`, `decompiler_out/`, `gamedata/`, `JakHybridUE/Content/`, `.uasset`, `.umap`, `.vag`, `.sbk`, `.mus`, `.str`, or gameplay screenshots/videos.
   - Remastered meshes and AI-upscaled/HD source textures belong under the allow-listed `JakHybridUE/RawAssets/` subdirectories (`Characters/`, `Collectables/`, `FoliageKit/`, `NPCs/`, `Textures/`, `UI/OGHud/`).
2. **Never commit third-party Marketplace asset packs or non-redistributable plugins.**
   - Use Unreal Engine's built-in plugins (such as `Water`) or procedurally generated Python/C++ material builders instead.
3. **Never hardcode personal machine paths** (such as `C:/Users/<name>/...`). Use repo-relative paths, `FPaths::ProjectDir()`, `setup_settings.json`, or `JAK_DATA_ROOT`.

## 3. Local Dev Setup
1. Clone with submodules:
   ```bat
   git clone --recurse-submodules https://github.com/mr-duyms/Jak-and-Daxter-Trilogy-Remaster.git
   ```
2. Run `Setup.cmd` (or `.\Setup.ps1 -CheckOnly` to verify prerequisites: Unreal Engine 5.9 or 5.8, VS 2022 Build Tools, NASM, Python 3.10+, Git LFS) and supply your own legally owned Jak ISO.
3. See [docs/TWO_FILE_SETS_AND_LAUNCHER_PLAN.md](docs/TWO_FILE_SETS_AND_LAUNCHER_PLAN.md) for how the private full-game backup and public launcher repository work together.
