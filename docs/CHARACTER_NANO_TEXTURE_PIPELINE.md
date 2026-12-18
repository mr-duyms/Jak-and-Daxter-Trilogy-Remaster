# Hybrid 4-View Character Texture Pipeline (Nano Banana Pro 3)

Systematized PBR texture remastering workflow for active Remastered OG characters and NPCs in `JakHybridUE`, powered by `tools/character_nano_pipeline.py` and `tools/wire_hybrid_character_pbr_ue.py`.

---

## 1. Pipeline Overview & Why Hybrid 4-View Projection Won

Direct 2D editing of PS2/OpenGOAL character UV textures breaks down on the active Remastered meshes (`eichar_upgraded_ue.glb`, `sidekick_upgraded_ue.glb`, `assistant_morphs_ue.glb`) because:
- Each character splits surface regions across **13–21 tiny swatches** (`4x4` to `256x256` pixels) with heavy UV reuse.
- Shading relies heavily on **`COLOR_0` vertex color modulation** (`BaseColorTex * clamp(VertexColor * 2.2, 0.04, 1.55)` in `M_JakCharacter`).
- Live animated eyes (`programmer_eye_left-envmap` / `programmer_eye_right-envmap`) are driven separately in-engine by `/Game/Sandover/M_JakEye` (`8x5` EyeAtlas + `EyeUVRect`).

### Selected Approach: Method 2 — Hybrid 4-View Projected PBR
1. **`ortho-input` (`2048x2048` 2x2 Sheet):** Renders clean unlit orthographic **Front, Back, Left, Right** views onto a flat `#808080` background with all OpenGOAL shape keys zeroed to `Basis`, vertex colors baked accurately, and neutral eye textures applied in place.
2. **Single 4K AI Pass (Manual Google AI Studio):** Run **1 call** through **Nano Banana Pro 3** (`gemini-3-pro-image`, `4K`, `1:1`) and save the output as `JakTextureTool/CharacterNanoPipeline/<char_id>/02_ortho_turnaround_nano.png`.
   - **No 3x3 swatch grid needed** for Daxter, Keira, or NPCs: embedded textures matched in OkLab color space already fill occluded crevices cleanly.
   - **No top/bottom views by default:** Including top/bottom views shrinks the 4 main character views in the `4096x4096` grid and increases AI silhouette drift.
   - **Manual AI Studio workflow:** Running the prompt directly in Google AI Studio is faster and avoids headless browser download sandbox limitations on `blob:` exports; simply drop the downloaded 4K image into `JakTextureTool/CharacterNanoPipeline/<char_id>/02_ortho_turnaround_nano.png`.
3. **`project-hybrid` (Depth-Tested + Per-Material-ID Occlusion Projection):**
   - Renders per-view EXR depth (`depth_{front,back,left,right}.exr`) and per-material-ID EXRs (`matid_{front,back,left,right}.exr`) with **1px screen-space material boundary erosion** and a **`0.015` depth threshold**. This prevents foreground overlapping parts (such as Keira's front hanging straps) from bleeding onto underlying torso/clothing surfaces.
   - Projects visible pixels from all 4 Nano views onto a clean, non-overlapping **`UV_Atlas`** (`UV1` for standard characters, **`UV2`** for Daxter so `UV1` fur-shell heights remain untouched).
   - Fills unprojected/occluded crevices using per-material OkLab-matched embedded fallback textures plus 16px UV border dilation.
   - Bakes material-aware **PBR maps** (`T_<Name>_Hybrid_BC.png`, `_N.png`, `_R.png`, `_M.png`) and exports `<char_id>_hybrid_preview.glb` with all skeleton joints, morph targets, `COLOR_0`, `UV0`, and `UV_Atlas` preserved.

---

## 2. Active Mesh Scope & Strict Exclusions

Only target the **active Remastered character/NPC meshes** wired by `JakBridgeWorldManager.cpp`:

| Character | Target GLB (`JakHybridUE/RawAssets/...`) | UE Asset Root | `UV_Atlas` Slot | Notes |
|---|---|---|---|---|
| **Jak** (`jak`) | `Characters/eichar_upgraded_ue.glb` | `/Game/Characters/Jak/eichar_upgraded_ue` | `UV1` (`TEXCOORD_1`) | `13` mats, `83` joints, `14` morphs |
| **Daxter** (`daxter`) | `Characters/sidekick_upgraded_ue.glb` | `/Game/Characters/Daxter/sidekick_upgraded_ue` | `UV2` (`TEXCOORD_2`) | `20` mats, `49` joints, `30` morphs; preserves `UV1` fur-shell heights + BVH-transfers `UV2` onto `64,170` `Daxter_FurShell__*` loops |
| **Keira** (`keira`) | `NPCs/assistant_morphs_ue.glb` | `/Game/NPCs/assistant/assistant_morphs_ue` | `UV1` (`TEXCOORD_1`) | `21` mats, `96` joints, `29` morphs |

### Strictly Untouched Assets & Files
- **Unused character prototypes:** `jak_v3_ue.glb`, `daxter_v2_ue.glb`, `daxter_v3_ue.glb`
- **Authentic toggle meshes:** `eichar_og_morphs_ue.glb`, `sidekick_og_morphs_ue.glb`
- **Live eye slots:** `programmer_eye_left-envmap` / `programmer_eye_right-envmap` (kept on `/Game/Sandover/M_JakEye` `8x5` EyeAtlas)
- **User runtime settings:** `opengoal_config/OpenGOAL/jak{1,2}/settings/pc-settings.gc`

---

## 3. Current Character Status

| Character | Generation & Projection | Preview & Verification | `RawAssets/` & UE 5.9 Status | Git / Release Status |
|---|---|---|---|---|
| **Jak** (`jak`) | **Done (Re-run Updated):** `minIoU=0.9386`, `63.95%` direct coverage (`4K` Nano Pro 3 -> `UV1` projection from clean `_orig_source.glb` backup) | `jak_comparison.png` & `VERIFY_GLB_OK` (`13` mats, `83` joints, `14` morphs) | **Staged & Live in UE 5.9 (`UE_EXIT=0`):** `eichar_upgraded_ue.glb` + `Textures/CharacterHybrid/jak/T_Jak_Hybrid_{BC,N,R,M}.png`; `11` PBR MIs on `M_JakCharacter_HybridPBR` (`vs=260 ps=284`); `M_JakEye` live eyes verified | **Committed & Pushed** |
| **Keira** (`keira`) | **Done (Re-run Updated):** `minIoU=0.9751`, `53.00%` direct coverage; **zero strap bleed** via MatID EXR gating | `keira_comparison.png` & `VERIFY_GLB_OK` (`21` mats, `96` joints, `29` morphs, `TEXCOORD_0` + `TEXCOORD_1`) | **Staged & Live in UE 5.9 (`UE_EXIT=0`):** `assistant_morphs_ue.glb` + `Textures/CharacterHybrid/keira/T_Keira_Hybrid_{BC,N,R,M}.png`; `19` PBR MIs on `M_JakCharacter_HybridPBR` | **Committed & Pushed** |
| **Daxter** (`daxter`) | **Done (Rerun Approved):** `front=0.936`, `back=0.931`, `left=0.961`, `right=0.957` IoU; `65.4%` coverage; `64,170` fur-shell loops BVH-transferred to `UV2` | `daxter_comparison.png` & `VERIFY_GLB_OK` (`20` mats, `49` joints, `30` morphs) | **Staged & Live in UE 5.9 (`UE_EXIT=0`):** `sidekick_upgraded_ue.glb` + `Textures/CharacterHybrid/daxter/T_Daxter_Hybrid_{BC,N,R,M}.png`; `5` PBR MIs on `M_JakCharacter_HybridPBR_UV2` (`vs=262 ps=284`) + `13` fur MIs on `M_Daxter_Undercoat_Hybrid` (`vs=262 ps=298`) & `M_Daxter_FurShell_Hybrid` (`vs=302 ps=291`) | **Committed & Pushed** |
| **Human Daxter + 24 NPCs & Sages + 3 Bosses + 33 Mobs & Wildlife** (`sidekick-human`, `samos`, `mayor`, `sculptor`, `sculptor-muse`, `explorer`, `farmer`, `fisher`, `bird-lady`, `yakow`, `sharkey`, `warrior`, `geologist`, `billy`, `billy-sidekick`, `minershort`, `minertall`, `bluesage`, `redsage`, `yellowsage`, `evilbro`, `evilsis`, `flutflut`, `plant-boss-main`, `ogreboss`, `robotboss-basic`, `babak`, `bonelurker`, `aphid-lurker`, `balloonlurker`, `balloonlurker-pilot`, `bully`, `double-lurker`, `double-lurker-top`, `driller-lurker`, `flying-lurker`, `lurkerworm`, `plunger-lurker`, `quicksandlurker`, `baby-spider`, `mother-spider`, `gnawer`, `hopper`, `ice-cube`, `junglesnake`, `kermit`, `lightning-mole`, `pelican`, `puffer-main`, `ram`, `ram-boss`, `robber`, `snow-bunny`, `citb-bunny`, `swamp-bat`, `evilplant`, `happy-plant`, `junglefish`, `catch-fisha`) | **Done (`61/61` Projected Cleanly):** `minIoU` `0.8387–0.994` across standard sheets (`0.541–0.757` `[direct-1:1]` on `fisher`, `0.655` on ribbon-tail `junglesnake`); all **61** visually inspected & verified | `VERIFY_GLB_OK` across all 61 models (`Morphs` preserved, `UV1` projected, non-`programmer_eye` textures baked) | **Staged & Live in UE 5.9 (`UE_EXIT=0`):** All 61 GLBs (`NPCs/*.glb` + 52 allow-listed `MercActors/*.glb`) & `Textures/CharacterHybrid/<char_id>/` sets wired (`5–35` PBR MIs each) + live `programmer_eye` MIs verified on `M_JakEye`; **0** SM6 errors (**64/71** total live incl. Jak, Keira, Daxter) | **Committed & Pushed** |
| **Remaining 7 Jak 1 Models + `samos` Rerun** (`gambler`, `green-eco-lurker`, `jaws`, `seagull`, `swamp-rat`, `yeti`, `sunkenfisha-red-yellow` + fixed `samos` input) | **Turnaround Inputs & Clean Prompts Ready (`71/71` total):** Fixed `samos` rest-pose beard/belly obstruction via `capture_pose` and fixed `green-eco-lurker` flat-grey envmap body via sculpted emerald-teal shading. | Ready for manual 4K generation (`batch-project --chars ...` supports transparent RGBA cutouts & `[direct-1:1]` fallback) | `wire_hybrid_character_pbr_ue.py` supports full runs or incremental `JAK_HYBRID_CHARS` batches | Ready to finish in any fresh chat |

---

## 4. Exact Stage-by-Stage Commands

Run from `<REPO_ROOT>` (`<BLENDER_EXE>` = Blender 5.3 executable; `<UE_5.9_ROOT>` = Unreal Engine 5.9 install folder):

```powershell
# 1. List all 71 registered Jak 1 characters/NPCs/bosses/mobs & inspect prompts
python tools/character_nano_pipeline.py --list
python tools/character_nano_pipeline.py --char <char_id> --stage print-prompt

# 2. Generate 2048x2048 2x2 orthographic input turnaround (or batch-generate all)
& "<BLENDER_EXE>" --background --python-exit-code 1 --python tools/character_nano_pipeline.py -- --char <char_id> --stage ortho-input
& "<BLENDER_EXE>" --background --python-exit-code 1 --python tools/character_nano_pipeline.py -- --stage batch-ortho --skip-existing
python tools/character_nano_pipeline.py --stage export-prompts

# 3. Run 4K Nano Banana Pro 3 manually in Google AI Studio (gemini-3-pro-image, 4K, 1:1)
#    All 71 copy-paste prompts + input paths live in:
#    JakTextureTool/CharacterNanoPipeline/PROMPTS_ALL_JAK1.md
#    Upload JakTextureTool/CharacterNanoPipeline/<char_id>/02_ortho_turnaround_input.png
#    Save the 4K result as:
#    JakTextureTool/CharacterNanoPipeline/<char_id>/02_ortho_turnaround_nano.png (or .jpg)

# 4. Project 4 views onto UV_Atlas + bake PBR textures (_BC, _N, _R, _M) + preview GLB
& "<BLENDER_EXE>" --background --python-exit-code 1 --python tools/character_nano_pipeline.py -- --char <char_id> --stage project-hybrid

# 5. Verify GLB integrity (joints, morph targets, COLOR_0, UV channels, live eye slots)
python tools/character_nano_pipeline.py --char <char_id> --stage verify-glb

# 6. Render side-by-side OG vs Hybrid PBR comparison sheet
& "<BLENDER_EXE>" --background --python-exit-code 1 --python tools/character_nano_pipeline.py -- --char <char_id> --stage render-compare

# 7. Stage verified GLB + Hybrid PBR PNGs into RawAssets/
python tools/character_nano_pipeline.py --char <char_id> --stage stage-assets
```

### Staging & Wiring into UE 5.9

1. **Stage verified outputs into tracked `RawAssets/` paths:**
   - Run `python tools/character_nano_pipeline.py --char <char_id> --stage stage-assets` (copies `<char_id>_hybrid_preview.glb` -> `JakHybridUE/RawAssets/<glb_rel>` and `hybrid/T_<Name>_Hybrid_{BC,N,R,M}.png` -> `JakHybridUE/RawAssets/Textures/CharacterHybrid/<char_id>/`).
   - Note: if `<glb_rel>` lives under `MercActors/` (such as `sidekick-human` / Human Daxter, `evilbro`, `ogreboss`, or mobs), allow-list `!JakHybridUE/RawAssets/MercActors/<char_id>.glb` in `.gitignore` before committing.
2. **Import & wire all staged characters into UE 5.9 (active RHI required):**
   > **CRITICAL:** Use active-RHI `UnrealEditor.exe` **WITHOUT `-unattended`**, and pass **forward slashes** inside `-ExecCmds="py .../wire_hybrid_character_pbr_ue.py"`.

```powershell
Start-Process -FilePath "<UE_5.9_ROOT>\Engine\Binaries\Win64\UnrealEditor.exe" `
  -ArgumentList @(
    '"<REPO_ROOT>\JakHybridUE\JakHybridUE.uproject"',
    "/Engine/Maps/Entry",
    '"-ExecCmds=py <REPO_ROOT_FWD>/tools/wire_hybrid_character_pbr_ue.py"',
    "-nop4",
    "-nosplash"
  ) -Wait -PassThru
```

Fresh contributor/builder installs via `tools/import_remaster_assets.py` automatically execute `wire_hybrid_character_pbr_ue.main(standalone=False)` in **Step 9c**.

---

## 5. Technical Invariants & Pitfalls

- **Stacked OpenGOAL Morph Trap on Blender Import:** `eichar_upgraded_ue.glb` (`14` morphs) and `sidekick_upgraded_ue.glb` (`30` morphs) import into Blender with all non-`Basis` shape keys set to `value = 1.0` simultaneously, distorting faces. Every Blender import MUST zero `shape_keys.key_blocks[1:]` to `0.0`.
- **Daxter `UV1` Fur-Shell Preservation:** `sidekick_upgraded_ue.glb` uses `UV1` (`UVMap.001` / `TEXCOORD_1`) for fur shell height (`h_clamp`). Place Daxter's `UV_Atlas` on **`UV2` (`TEXCOORD_2`)** (`uv_atlas_idx=2`) and BVH-transfer barycentric coordinates from solid undercoat triangles onto all `Daxter_FurShell__*` loops.
- **Depth-Aware MatID Occlusion Gating (No Seam Rejection):** Foreground geometry sitting close to torso surfaces (e.g., Keira's `assis-beltandstraps` sitting ~2.24 cm in front of her chest/hips) uses 1px boundary erosion ONLY when adjacent pixels have a real depth discontinuity (`>= 0.012 m`) or border background/eye slots, while allowing continuous surface material boundaries (such as Daxter's `0.18 mm` brow bridge between `sk-orange2yellowfur` and `sk-yellowfurnew`) to project seamlessly without falling back to low-res OG textures.
- **Anti-Missing-Nose / Anti-Blown-Out-White Capture & Prop/Pose Fixes:**
  - `REST` pose is enforced on import (`arm.data.pose_position = "REST"`, actions cleared, forward axis detected on evaluated REST mesh) so MercActors with embedded idle/attack animations (`evilbro`, `warrior`, `ogreboss`, etc.) never twist in `ortho-input`.
  - Characters whose static props block the camera (`fisher`, `billy`, `bluesage`, `yellowsage`, `minertall`, `flying-lurker`, `bully`) offset only the obstructing bone/part during `ortho-input` / `project-hybrid` (`prop_offsets`), while arms-down bosses (`ogreboss`, `robotboss-basic`) apply reversible capture-only `capture_pose` shoulder rotations so both arms render in a clean T-pose without altering the staged GLB rest rig.
  - Non-destructive source backups (`<char_id>_orig_source.glb`) ensure repeated runs on `jak`, `keira`, `daxter`, `evilbro`, `evilsis`, etc. always re-project from pristine original UVs/morphs, and `_resolve_nano_sheet` automatically picks the newest PNG/JPG dropped into `<char_id>/` (including AI Studio UUID filenames).
  - **Transparent RGBA Cutouts, Direct 1:1 Alignment & Monochrome Body Rescue:**
    - `_align_nano_quadrant` accepts both flat `#808080` RGB sheets and transparent RGBA cutouts (`alpha = 0` background), segmenting directly from `alpha > 0.5`, dilating foreground RGB outward with `_dilate_rgba`, and comparing against `[direct-1:1]` unwarped alignment (plus foreground-mask gating in `stage_project_hybrid`) so sheets where detached props were omitted still align cleanly with `0` void bleed.
    - `_apply_sculpted_tint_shader` provides front-lit `Geometry -> Normal` sculpting both for flat pure-white slots and for monochrome envmap bodies such as `green-eco-lurker`'s `blob-skin` (`samos` uses reversible `capture_pose` offsets on `belly`, `beard_lip`, `beard`, and `staffMAIN` so his face/glasses render cleanly).
    - `wire_hybrid_character_pbr_ue.py` supports `JAK_HYBRID_CHARS=<comma-list>` for fast incremental UE 5.9 wiring batches.
  - **Safety-Clean Prompts (`PROMPTS_ALL_JAK1.md`):** Prompts omit third-party game titles and false-positive trigger words, focusing purely on neutral surface/material and color descriptions for plants, bosses, and creatures.
  - UE 5.9 Interchange strips morph targets whose vertex delta is zero across all primitives (e.g. `samos`: `30` glTF -> `28` UE5), and `import_glb(..., expect_morphs=...)` skips the morph-retry fallback when `expect_morphs=False` so `0`-morph actors (`sculptor-muse`, `flutflut`, mobs) always keep their `MaterialInstanceConstant`s cleanly wired.
  - `_build_ortho_emission_shader` never mixes `Transparent BSDF` on PNG alpha channels (OpenGOAL Merc2 uses alpha for envmap strength, not opacity), clamps `COLOR_0` at `1.0x` when `col_mean > 0.72` (stopping `*-envmap` skin/metal blow-out), and gives flat pure-white placeholder slots (`e-white-alpha-envmap` nose, `charHOLD`) sculpted neutral shading (or Daxter's explicit brown nose `(0.26, 0.14, 0.07)`) + `strength=1.0` OkLab fallback matching so small noses never get white halos.
  - Camera `clip_end` scales with bounding span (`>= 1000.0`) so giant bosses like `robotboss-basic` (`104.5 m`) never clip.
- **Exact `-envmap` PBR Rules:** Match full material names before stripped `_mat_key` so Daxter's metallic goggles (`sk-shinywhite-envmap`, `metallic=0.65`) stay distinct from his teeth (`sk-shinywhite`, `metallic=0.0`) and nose (`e-white-alpha-envmap`, `metallic=0.0`).
- **UE 5.9 Non-NULL `NormalTex` Defaults (SM5/SM6):** Leaving `NormalTex` unassigned on `TextureSampleParameter2D` (`SAMPLERTYPE_NORMAL`) causes SM5/SM6 material compilation errors (`Found NULL, requires Texture2D`). Always bind a valid `TC_NORMALMAP` default texture on master materials (`M_JakCharacter_HybridPBR`, `M_JakCharacter_HybridPBR_UV2`, `M_Daxter_Undercoat`, `M_Daxter_Undercoat_Hybrid`).
- **UE 5.9 Python Has No `numpy`:** Keep `numpy` / `jak_nano_texture_pipeline` imports guarded in `tools/character_nano_pipeline.py` because `wire_hybrid_character_pbr_ue.py` imports `CHARACTER_REGISTRY` inside UE 5.9's embedded Python.
- **Blender vs System Python:** Blender's bundled Python includes `numpy` (`2.3.4`) but **not** `PIL`/`Pillow`. Use native `bpy.data.images` + NumPy inside Blender scripts, and Pillow only in standalone system Python helpers.
- **Git & Release Distribution:**
  - Intermediate folders (`JakTextureTool/05_Nano_Pipeline/`, `JakTextureTool/CharacterNanoPipeline/`) are gitignored; only staged `RawAssets/` GLBs and `RawAssets/Textures/CharacterHybrid/*/*.png` textures belong in Git.
  - Run a privacy/leak scan on staged diffs before pushing and keep `opengoal_config/OpenGOAL/jak{1,2}/settings/pc-settings.gc` unstaged/untouched.
  - **Hotfix vs Core Zip:** `00_Hotfix_Code_Binaries.zip` intentionally excludes `.uasset` and `RawAssets/`. Shipping new character `.uasset`/`.glb`/texture updates requires committing to `main` (for `Setup.ps1` source builders) **AND** refreshing Core Zip 01 (`01_Core_Project_Code_Binaries_Jak1World.zip`) for prebuilt playtesters alongside `tools/publish_release.ps1`.

---

## 6. Spin Up Any Fresh Chat (Copy-Paste Handoff Prompt)

All 71 Jak 1 input turnarounds (`02_ortho_turnaround_input.png`) and copy-paste AI Studio prompts (`JakTextureTool/CharacterNanoPipeline/PROMPTS_ALL_JAK1.md`) are already generated. In any new Antigravity chat, drop your 4K Nano Banana Pro 3 output as `JakTextureTool/CharacterNanoPipeline/<char_id>/02_ortho_turnaround_nano.png` (or `.jpg`) and paste:

```text
Read JakAndDaxterTrilogyRemaster/docs/CHARACTER_NANO_TEXTURE_PIPELINE.md first (and any workspace coordination rules in the root directory).
I dropped the new 4K Nano Banana Pro 3 turnaround(s) into JakTextureTool/CharacterNanoPipeline/<char_id>/.
1. Run Blender 5.3 project-hybrid, verify-glb, and render-compare (--python-exit-code 1) for <char_id>, and inspect <char_id>_comparison.png with me.
2. Once approved, run stage-assets (allow-list any MercActors/*.glb in .gitignore), wire live in active-RHI UnrealEditor.exe (NO -unattended, forward slashes in -ExecCmds), verify 0 shader errors, privacy-scan staged diffs (never touch pc-settings.gc), commit & push to main.
```
