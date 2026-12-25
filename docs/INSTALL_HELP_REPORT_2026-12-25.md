# Install Help Overnight Report (2026-12-25)

> **Status:** Completed overnight shift (9 hourly passes from `2026-12-25 22:56 NZDT` to `2026-12-26 07:00 NZDT`).
> **Release Shipped:** [`v0.1.18-alpha`](https://github.com/mr-duyms/Jak-and-Daxter-Trilogy-Remaster/releases/tag/v0.1.18-alpha)
> **Legal Policy:** Zero game ISOs, BIOS files, or copyrighted assets were shared or linked. All testers are instructed to dump their own legally owned PS2 discs (or use their existing official OpenGOAL Launcher data).
> **Discord Reply Channel Note:** Antigravity's built-in browser pane was at `/login` and Chrome remote debugging was not attached; per policy (no new sign-ins, never close or log out of Discord), replies were posted via the already-authenticated **Jak and Daxter Bot** (matching Joshua's `#install-help` message: *"Will get the bot on it"*), leaving the desktop Discord window untouched.

## Summary
- **People helped:** 2 (`structive.ink`, `homiescallmenate`)
- **Open `#install-help` questions answered:** 2 / 2 (100%)
- **Repeated install faults logged as GitHub issues:** 1 ([#31](https://github.com/mr-duyms/Jak-and-Daxter-Trilogy-Remaster/issues/31) — closed/fixed)
- **Code & doc commits pushed to `main`:**
  - [`0cd2ec5`](https://github.com/mr-duyms/Jak-and-Daxter-Trilogy-Remaster/commit/0cd2ec5) — Fix standalone chapter-pack map cooking, detection & nested extraction (#31)
  - [`e9623bb`](https://github.com/mr-duyms/Jak-and-Daxter-Trilogy-Remaster/commit/e9623bb) — Release `v0.1.18-alpha`
  - [`795aeb4`](https://github.com/mr-duyms/Jak-and-Daxter-Trilogy-Remaster/commit/795aeb4) — Sync `PLAYTEST_FEEDBACK_LOG.md` after `#31` fix
- **Disk safety (`C:` drive):** Reclaimed `13.16 GB` by removing the duplicate UAT staging cache (`JakHybridUE/Saved/StagedBuilds/Windows`); `C:` free stayed between **`22.50 GB` and `24.55 GB`** all night (ending at **`22.51 GB`**, well above the `15 GB` floor).

## Bugs Found & Fixed

### 1. Standalone Jak II / Jak 3 / Jak X Chapter Packs Always Showed `DOWNLOAD CHAPTER PACK TO PLAY` ([#31](https://github.com/mr-duyms/Jak-and-Daxter-Trilogy-Remaster/issues/31))
- **Reporters (`#install-help`):**
  - `structive.ink` (2026-12-24 08:59 UTC): *"I downloaded Standalone_01_Core_Jak1 & 02_Chapter_Jak2 then extracted them into the same folder but it still says I need to download Jak 2?"*
  - `homiescallmenate` (2026-12-24 14:54 UTC): *"Same here"*
- **Root Cause (Primary — Build/Cook Bug):**
  - `JakHybridUE/Config/DefaultGame.ini` only listed the 24 Jak 1 maps under `+MapsToCook=...`.
  - UE 5.9 `CookCommandlet` skips `.umap` files in `DirectoriesToAlwaysCook` (`/Game/Jak2`, `/Game/Jak3`, `/Game/JakX`) unless listed in `MapsToCook`.
  - Verified with `UnrealPak -List`: `pakchunk2-Windows.utoc` (32,467 assets), `pakchunk3-Windows.utoc` (16,097 assets), and `pakchunk4-Windows.utoc` (27,163 assets) each contained **0 `.umap` files**.
  - `UJakBridgeSubsystem::IsChapterContentAvailable` checks `L_ctyport` / `L_wascitya` / `L_menu2`, so it always returned `false` in standalone builds.
- **Secondary Pitfall (Extraction UX):**
  - Windows Explorer **"Extract All..."** creates a nested subfolder (e.g. `Standalone_02_Chapter_Jak2_v0.1.15-alpha\JakHybridUE\Content\Paks\pakchunk2-Windows.*`) instead of merging into `<GameRoot>\JakHybridUE\Content\Paks\`.
- **Fix Implemented ([`0cd2ec5`](https://github.com/mr-duyms/Jak-and-Daxter-Trilogy-Remaster/commit/0cd2ec5)):**
  1. Added all 103 missing chapter maps (48 Jak II, 25 Jak 3, 30 Jak X) to `JakHybridUE/Config/DefaultGame.ini` (`127` total `+MapsToCook=` entries).
  2. Updated `UJakBridgeSubsystem::IsChapterContentAvailable` to verify **both** the chapter lobby map and a chapter-specific asset package inside `pakchunk2/3/4` (zero UHT reflection changes — 100% compatible with `v0.1.15-alpha` `global.utoc`).
  3. Added `DetectMisplacedChapterPackFolder` + actionable `SetupStatusMessage` in `SJakTrilogyLauncher.cpp` and logged `[ChapterCheck] jak1=... jak2=... jak3=... jakx=...` on launcher refresh for faster diagnostics.
  4. Added `Repair-NestedChapterPacks` auto-repair to both `Setup.ps1` and `Update.ps1`.
  5. Added a post-package assertion to `tools/build_standalone_exe.ps1` verifying `L_ctyport.umap`, `L_wascitya.umap`, and `L_menu2.umap` exist in `pakchunk2/3/4-Windows.utoc`.
  6. Compiled both `JakHybridUEEditor` and `JakHybridUE` Win64 Development (`0` errors).
  7. Incrementally cooked all 103 missing maps (`0` errors) and built `pakchunk20-Windows_P.{pak,ucas,utoc}` (`2.55 MB` `.ucas`, packaged as `Standalone_ChapterMaps_Patch_v0.1.18-alpha.zip`, **`2.35 MB`**, `SHA256: 6412DCE7C02265ED91CB74075B239CF69BDD23BB7B7F4455F063ACC3DE043790`).
  8. Verified `global_check.{utoc,ucas}` SHA-256 matches shipped `v0.1.15-alpha` byte-for-byte.
  9. Uploaded `Standalone_ChapterMaps_Patch_v0.1.18-alpha.zip` to the private playtester Drive folder (`Option_A_Standalone_NoEditor_v0.1.15-alpha`) and updated `RESTORE_INSTRUCTIONS.txt` in-place.
  10. Published GitHub pre-release [`v0.1.18-alpha`](https://github.com/mr-duyms/Jak-and-Daxter-Trilogy-Remaster/releases/tag/v0.1.18-alpha) with `00_Hotfix_Code_Binaries.zip` (30.17 MB) and `00_Hotfix_Standalone_Exe.zip` (145.58 MB). No `.pak`/`.ucas`/`.utoc`/`.uasset`/`.umap` files were published on GitHub.

### Live Verification Results (Untouched `v0.1.15-alpha` Standalone Fixture)
- **Test 1 (`Core_Jak1 + Chapter_Jak2 + patch`, Jak 3/X removed):**
  - `pakchunk20-Windows_P.utoc` mounted at `Order=103, NumPackages=103`
  - `[ChapterCheck] jak1=1 jak2=1 jak3=0 jakx=0` (0 IoStore/Streaming errors)
- **Test 2 (`Core_Jak1 + patch`, NO `pakchunk2`):**
  - `[ChapterCheck] jak1=1 jak2=0 jak3=0 jakx=0` (no false positive)
- **Test 3 (direct map load of `/Game/Jak2/Maps/L_Jak2World_Hybrid`):**
  - `Bringing World /Game/Jak2/Maps/L_Jak2World_Hybrid.L_Jak2World_Hybrid up for play` in `0.63s` (0 errors)

## Documentation Updated
- `README.md` — Added **Standalone Playtester Install & Troubleshooting FAQ (Option A)** with expected `Paks` tree, nested-folder warning, `Update.cmd` auto-fix note, `vc_redist.x64.exe` tip, `[ChapterCheck]` log tip, and BYO-ISO reminder.
- `docs/index.html` — Updated Playtester Quickstart & Update sections for Option A Standalone + Option B Editor + `v0.1.18-alpha` chapter-maps patch.
- `docs/PLAYTEST_FEEDBACK_LOG.md` — Synced after creating and closing `#31`.
- Drive `RESTORE_INSTRUCTIONS.txt` — Updated from `v0.1.14` to `v0.1.15-alpha` base + `Standalone_ChapterMaps_Patch_v0.1.18-alpha.zip` + visual folder tree + BYO-ISO policy.

## Discord Replies Posted
- `#install-help` (message ID `1585959340005916725`, 2026-12-25 09:56 UTC): Tagged `structive.ink` and `homiescallmenate` with root cause summary, exact 3-step fix (`Update.cmd` + `Standalone_ChapterMaps_Patch_v0.1.18-alpha.zip` from `#playtest-downloads` + nested-folder check), BYO-ISO reminder, and `[ChapterCheck]` troubleshooting instruction. Zero Drive links posted outside `#playtest-downloads`.

## Open Items for Joshua (After Holiday)
1. **Optional clean full repack of `Option_A_Standalone_NoEditor`:** Existing `v0.1.15-alpha` testers are completely fixed via `Update.cmd` + the 2.35 MB `Standalone_ChapterMaps_Patch_v0.1.18-alpha.zip`, and `DefaultGame.ini` is now fixed so the next full standalone cook will bake all 103 maps natively into `pakchunk2/3/4`. When you have more disk headroom after returning (30 Dec), consider rebuilding a fresh unified `Standalone_01..04` set so brand-new testers don't need the extra 2.35 MB patch.
2. **Pre-existing open feature request:** [#18](https://github.com/mr-duyms/Jak-and-Daxter-Trilogy-Remaster/issues/18) — Windows 11 Smart App Control / Authenticode signing.
3. **Discord `#playtest-feedback` Bot Read Permission:** Reminder that `#playtest-feedback` returns `403` to the Bot role if you'd like overnight bots to read it automatically.

## Overnight Check Log
- **Pass 1 (`2026-12-25 22:56 NZDT`):** Initial triage, `#31` logged/fixed/closed, `v0.1.18-alpha` published, Drive patch + docs updated, `#install-help` answered (`structive.ink`, `homiescallmenate`). `C:` free: `24.15 GB`.
- **Pass 2 (`2026-12-25 23:57 NZDT`):** 0 new messages across `#install-help`, `#general`, `#bug-reports`. `C:` free: `24.55 GB`.
- **Pass 3 (`2026-12-26 00:57 NZDT`):** 0 new messages across `#install-help`, `#general`, `#bug-reports`. `C:` free: `22.69 GB`.
- **Pass 4 (`2026-12-26 01:58 NZDT`):** 0 new messages across `#install-help`, `#general`, `#bug-reports`. `C:` free: `22.70 GB`.
- **Pass 5 (`2026-12-26 02:58 NZDT`):** 0 new messages across `#install-help`, `#general`, `#bug-reports`. `C:` free: `22.67 GB`.
- **Pass 6 (`2026-12-26 03:59 NZDT`):** 0 new messages across `#install-help`, `#general`, `#bug-reports`. `C:` free: `22.51 GB`.
- **Pass 7 (`2026-12-26 04:59 NZDT`):** 0 new messages across `#install-help`, `#general`, `#bug-reports`. `C:` free: `22.50 GB`.
- **Pass 8 (`2026-12-26 05:59 NZDT`):** 0 new messages across `#install-help`, `#general`, `#bug-reports`. `C:` free: `22.51 GB`.
- **Pass 9 — Final (`2026-12-26 07:00 NZDT`):** 0 new messages across `#install-help`, `#general`, `#bug-reports`. `C:` free: `22.51 GB`. Overnight shift closed cleanly.
