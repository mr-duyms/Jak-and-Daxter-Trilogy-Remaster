# Jak & Daxter Trilogy Remaster + Jak X — Unified Texture Upgrade Pack

Last generated: `2026-12-20T01:38:49Z`

> **Check the live tracker before starting** so nobody duplicates work:
> https://mr-duyms.github.io/Jak-and-Daxter-Trilogy-Remaster/tracker.html
> (This folder also includes `ASSET_UPGRADE_TRACKER.xlsx` and `ASSET_UPGRADE_TRACKER.csv` generated from the exact same data.)

## Folder Layout

```text
TextureUpgradePack/
├── README.md
├── ASSET_UPGRADE_TRACKER.xlsx
├── ASSET_UPGRADE_TRACKER.csv
├── Jak1/
│   ├── Characters_And_Mobs/          # 71 heroes, NPCs, bosses & mobs (turnarounds + prompts)
│   ├── World_Textures/               # Active world, UI & priority textures
│   └── Jak1_Outfit_Tool/             # Jak 1 swatch/UV guide starter kit
├── Jak2/
│   ├── Characters_And_Mobs/          # Cast, Metal Heads, Krimson bots, bosses & citizens
│   └── World_Textures/               # Active world textures by priority hub & level
├── Jak3/
│   ├── Characters_And_Mobs/          # Cast, Metal Heads, Dark Makers, KG bots, bosses & citizens
│   └── World_Textures/               # Active world textures by priority hub & level
├── JakX/
│   ├── Characters_And_Drivers/       # 22 racers & cutscene characters
│   └── World_And_Vehicle_Textures/   # Tracks, props, vehicles & customizable paint layers
└── Shared/
    └── EyesUpgradePack/              # Single 4096×4096 8×8 atlas containing all 52 eye textures
```

## Progress Snapshot

| Game | Characters & Mobs Complete | Characters & Mobs Outstanding | World Texture PNGs Remaining |
|---|---:|---:|---:|
| **Jak 1** | 68 / 71 | 3 | 1,395 |
| **Jak II** | 10 / 78 | 68 | 2,341 |
| **Jak 3** | 5 / 95 | 90 | 1,236 |
| **Jak X** | 1 / 22 | 21 | 2,953 |
| **Shared Eyes** | 52 / 52 | 0 | — |

## How to Help Upgrade Textures

### 1. Claim an Asset First
Open the live website tracker (`tracker.html`), filter by game/category/status, and click **Claim / Submit** on any `Pack Ready` row. That opens a quick GitHub issue so everyone sees what is being worked on.

### 2. World, Prop & Vehicle Textures (`World_Textures/`)
- Pick a folder (for example `Jak2/World_Textures/00_Priority_Cliffs_Walls_And_Ground/01_Haven_City_Hub/`).
- Upscale **at 4× or 8×** (avoid adding fake lighting/shadows — keep albedo flat & clean).
- **Keep the exact original filename** (e.g., `vil-beachrock.png`) and **preserve transparency** on alpha-masked PNGs (foliage, grates, decals).
- Never re-save flat opaque textures with modified alpha; our pipeline handles PS2 alpha flags automatically.

### 3. Characters, Bosses, Mobs & Drivers (`Characters_And_Mobs/`)
- Open the game's `PROMPTS_ALL_*.md` file for the ready-to-use prompt and exact upload/output paths.
- Upload `<char_id>/02_ortho_turnaround_input.png` (4-view orthographic sheet: Front, Back, Left, Right on neutral grey).
- Keep the **exact same silhouette, pose, and framing** when generating or painting your 4K/8K upgrade.
- Save the upgraded sheet as `<char_id>/02_ortho_turnaround_nano.png`.

### 4. All 52 Eyes (`Shared/EyesUpgradePack/`)
- Upload `ALL_EYES_FOR_NANO_BANANA.png` (4096×4096 8×8 grid) with the prompt from `PROMPTS_ALL_EYES.md`, using `ALL_EYES_LABELED_REFERENCE.png` to double-check every cell.
- Do **not** shift, resize, or crop cells — our slicer reads the exact 8×8 grid back into all 52 individual eye textures.

### 5. Submitting Your Work
- **Zip only the upgraded files** (preserving their relative folder path inside `TextureUpgradePack/`).
- Share the link in Discord `#playtest-feedback` or attach/link it on your claimed GitHub issue.
- Read `CONTRIBUTING.md` and `CONTRIBUTOR_AGREEMENT.md` in the GitHub repo before submitting.

## Legal / Privacy Note
This pack contains extracted game textures for volunteer, non-commercial fan remastering only. Never upload raw game assets, PS2 ISOs, or Google Drive links to the public GitHub repository.
