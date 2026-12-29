# Jak and Daxter Trilogy Remaster — AI Code Reference

> Header-verified reference generated directly from `mr-duyms/Jak-and-Daxter-Trilogy-Remaster` `v0.1.18-alpha` (UE `5.9.0` with `5.8` fallback + OpenGOAL 60 Hz runtime, Win64, D3D12 SM6).

- **Publisher:** Unofficial non-commercial fan project (`MIT` licence for original code/scripts; OpenGOAL retains `ISC` licence; no Sony/Naughty Dog material included)
- **Repository:** `https://github.com/mr-duyms/Jak-and-Daxter-Trilogy-Remaster`
- **Live Hub Copy:** `https://duyms-design-hub-171320760942.asia-east1.run.app/docs/jak-and-daxter-trilogy-remaster.md`
- **Master AI Index:** `https://duyms-design-hub-171320760942.asia-east1.run.app/llms.txt`
- **Legal / IP Boundary:** BYO legally owned PS2 ISO required (`Jak 1`, `Jak II`, `Jak 3`, optional `Jak X`). Never ships PS2 ISOs, BIOS files, extracted `.fr3`/`.dgo`/`.cgo`/`.str`/`.mus`, or compiled `.uasset`/`.umap` files.
- **Inventory:** `16` C++ headers (`1` shared ABI + `8` public `JakBridge` + `4` private `JakBridge` + `2` OpenGOAL bridge + `1` game module) · `50` patched OpenGOAL files (`patches/opengoal-ue-bridge.patch`, `3,359` lines) + `5` added OpenGOAL bridge source files (`patches/opengoal-ue-bridge-files/`, `4,070` lines) on pinned `open-goal/jak-project` commit `e91274cfdce1d19fd03fdb1a956eab3c8a71f443` (`#4502`) · `1` CVar (`jak.DebugBones`) · `4` Windows Shared Memory channels · `37` UE CLI flags + `3` `gk.exe` bridge flags · `55` Python tools · `127` cooked maps across `4` chapters

## 1. Repository Layout, UE Modules & `Build.cs` Dependencies

| Path | Role |
|---|---|
| `JakHybridUE/` | UE 5.9 project (`5.8` fallback): `Source/`, `Config/`, `Plugins/JakBridge/`, and source `RawAssets/` (generated `Content/` is gitignored) |
| `Shared/JakBridgeShared.h` | Authoritative cross-process Windows Shared Memory ABI (`JAK_BRIDGE_MAGIC = 0x4A414B35`, `JAK_BRIDGE_VERSION = 10`) |
| `external/opengoal/` | Pinned OpenGOAL git submodule (patched locally by `Setup.ps1`) |
| `patches/` | `opengoal-ue-bridge.patch` + `patches/opengoal-ue-bridge-files/` (native C++ bridge sources copied into OpenGOAL) |
| `opengoal_config/` | Per-game OpenGOAL `debug-settings.json` and `pc-settings.gc` templates |
| `CustomOverrides/` | Example contributor override manifest (`override_manifest.example.json`) and optional fonts README |
| `TextureUpgradePack/` | Contributor texture pack layout and outfit helper scripts |
| `tools/` | `55` Python asset/texture/automation scripts and PowerShell build/release helpers |
| `docs/` | Design notes, water evaluation, release logs, and `latest.json` update manifest |

### Project & Plugin Descriptors
- **`JakHybridUE/JakHybridUE.uproject`**: `EngineAssociation: "5.9"`, module `JakHybridUE` (`Runtime`, `Default`), enabled plugins: `JakBridge`, `PythonScriptPlugin`, `EditorScriptingUtilities`.
- **`JakHybridUE/Plugins/JakBridge/JakBridge.uplugin`**: `VersionName: "1.0"`, `CanContainContent: false`, module `JakBridge` (`Runtime`, `Default`).
- **`JakHybridUE/Source/JakHybridUE/JakHybridUE.Build.cs`**: Public=[`Core`, `CoreUObject`, `Engine`, `InputCore`, `JakBridge`].
- **`JakHybridUE/Plugins/JakBridge/Source/JakBridge/JakBridge.Build.cs`**:
  - Adds `Shared/` (`PluginDirectory/../../../Shared`) to `PublicIncludePaths`.
  - Public=[`AssetRegistry`, `Core`, `CoreUObject`, `Engine`, `HTTP`, `InputCore`, `Json`, `JsonUtilities`, `RenderCore`, `RHI`, `Slate`, `SlateCore`, `UMG`].
  - Links `Comdlg32.lib` (Windows ISO file dialog).

## 2. Cross-Process Shared Memory ABI (`Shared/JakBridgeShared.h`)

Headless OpenGOAL (`gk.exe --ue-bridge [--ue-overlay]`) runs gameplay, physics, AI, checkpoints, saves, and audio at 60 Hz; UE 5.9 `JakBridge` renders the world and injects controller/keyboard input over 4 named Windows shared-memory mappings.

- **Header Constants:** `JAK_BRIDGE_MAGIC = 0x4A414B35` (`"JAK5"`), `JAK_BRIDGE_VERSION = 10`
- **Ring & Pool Capacities:** `JAK_BRIDGE_RING_SLOTS = 3`, `JAK_BRIDGE_MAX_ACTORS = 256`, `JAK_BRIDGE_MAX_SPRITES = 1536`, `JAK_BRIDGE_MAX_BONES = 4096`, `JAK_BRIDGE_MAX_BLERC = 40`, `JAK_BRIDGE_MAX_LEVELS = 12`, `JAK_BRIDGE_CMD_QUEUE_SIZE = 16`
- **Auxiliary Capacities:** `OVERLAY = 1280x720x4` (`JAK_OVERLAY_SLOTS = 3`, per-slot atomic `seq`), `EYE = 40` slots (`8x5` atlas, `128x128` RGBA + `JakBridgeEyeSlotAnim` per slot, odd/even seqlock), `CARTEX = 128` slots (`max 256x256` RGBA per slot, per-slot odd/even seqlock)

| Mapping / Event Name | Type | Direction | Purpose |
|---|---|---|---|
| `Local\JakPoC_HybridUE5_SHM_v1` | `JakBridgeSharedMemory` | OpenGOAL ↔ UE5 | Triple-buffered 60 Hz frames (`seq_cst` claim/confirm: camera, world, actors, sprites, bones, skin matrices) + UE5 → OpenGOAL pad input & SPSC `cmd_queue[16]` |
| `Local\JakPoC_Overlay_SHM_v1` | `JakBridgeOverlayShared` | OpenGOAL → UE5 | Triple-buffered `1280x720` RGBA authentic PS2 2D overlay (menus, progress ring, cutscenes, subtitles) with atomic per-slot `seq` |
| `Local\JakPoC_Eyes_SHM_v1` | `JakBridgeEyesShared` | OpenGOAL → UE5 | Live `8x5` eye atlas (`40` slots × `128x128` RGBA) + `anim[40]` (`JakBridgeEyeSlotAnim`) protected by odd/even seqlock (`seq`) and atomic `valid_mask` |
| `Local\JakBridgeCarTexV9` | `JakBridgeCarTexShared` | OpenGOAL → UE5 | Live Jak X vehicle/wheel paint textures (`128` slots, `max 256x256`) protected by per-slot odd/even seqlock (`seq`) |
| `Local\JakPoC_FrameReady` | Win32 Event | OpenGOAL → UE5 | Signaled on `ue_bridge_publish_frame` |
| `Local\JakPoC_InputUpdated` | Win32 Event | UE5 → OpenGOAL | Input update notification handle |

### Key Enums
- `JakGameId : uint8`: `JAK_GAME_UNKNOWN=0`, `JAK_GAME_JAK1=1`, `JAK_GAME_JAK2=2`, `JAK_GAME_JAK3=3`, `JAK_GAME_JAKX=4`
- `JakPadButtons : uint16`: PS2 `libpad.cpp` active-high bit positions (`SELECT=1<<0`, `L3=1<<1`, `R3=1<<2`, `START=1<<3`, `DUP..DLEFT=1<<4..7`, `L2/R2/L1/R1=1<<8..11`, `TRIANGLE..SQUARE=1<<12..15`)
- `JakInputFlags : uint32`: `UE_CONNECTED (1<<0)`, `PAUSE_SIM (1<<1)`, `REQUEST_SHUTDOWN (1<<2)`, `ALLOW_START (1<<3)`, `NEUTRAL_PAD (1<<4)`, `OVERLAY_ALWAYS (1<<5)`, `DEV_MODE (1<<6)`
- `JakTrilogyFlags : uint32`: `BOAT_ZOOMER (1<<0)`, `DARK_SURGE (1<<1)`, `LIGHT_GLIDE (1<<2)`, `LIGHT_FREEZE (1<<3)`, `STORY_COMPLETE (1<<4)`, `DARK_JAK (1<<5)`, `LIGHT_JAK (1<<6)`
- `JakActorFlags : uint32`: `WORLD_BONES (1<<0)`, `HUD_SPACE (1<<1)`, `HAS_BLERC (1<<2)`, `USES_WATER (1<<3)`, `ENVMAP (1<<4)`, `GENERIC2 (1<<5)`, `SKIN_MATS (1<<6)`
- `JakEcoType : uint8`: `NONE=0`, `YELLOW=1`, `RED=2`, `BLUE=3`, `GREEN=4`, `DARK=5`
- `JakMasterMode : uint8`: `GAME=0`, `PAUSE=1`, `PROGRESS=2`, `MENU=3`, `FREEZE=4`
- `JakEyeAnimFlags : uint32`: `JAK_EYE_ANIM_HAS_IRIS (1<<0)`, `JAK_EYE_ANIM_HAS_LID (1<<1)`

### Key Structs (`static_assert`-checked)
- `JakMat4f` (`64 B`, `alignas(16)`): OpenGOAL row-major 4×4 matrix (row 3 = translation in GOAL units).
- `JakBridgeEyeSlotAnim` (`48 B`, `alignas(16)`): `flags` (`JakEyeAnimFlags`), normalized `[0,1]` `iris_cx/cy/sx/sy`, `lid_x0/y0/x1/y1`, `pupil_ratio`, `_pad[2]`.
- `JakBridgeCmdEntry`: `cmd_type`, `cmd_arg[64]` (element of lock-free SPSC `cmd_queue[16]`).
- `JakBridgeInput` (`alignas(64)`): `std::atomic<uint64_t> input_seq`, `ue_pid`, `flags`, `buttons`, `left_x/y`, `right_x/y`, `pressure[12]`, legacy `std::atomic<uint32_t> cmd_seq` / `cmd_type` / `cmd_arg[64]`, plus lock-free SPSC ring `std::atomic<uint32_t> cmd_write_idx`, `cmd_read_idx`, `cmd_queue[16]`.
- `JakBridgeCamera` (`alignas(16)`): `pos[4]`, `inv_camera_rot[4][4]`, `fov_deg`, `x_ratio`, `y_ratio`, `near_clip`, `far_clip`, `fog_start`, `fog_end`, `pmode_alp`, `fog_rgba[4]`, `is_cutscene`.
- `JakBridgeSaveSlot`: `present`, date/time fields, `level_index`, `cells`, `orbs`, `flies`, `completion_pct`.
- `JakBridgeWorldState` (`alignas(16)`): `time_of_day`, `eco_level`, `health`, `health_max`, `power_cells`, `precursor_orbs`, `scout_flies`, `eco_type`, `rumble_low/high`, `active_level_count`, `active_levels[12][16]`, `jak_pos[4]`, SDL3 pad state + `controller_name[48]`, `master_mode`, `progress_*`, `completion_pct`, `current_continue[32]`, `save_slots[4]`, `subtitle_text[256]`, `active_game_id`, `gun_type`, `skull_gems`, `dark_eco`, `light_eco`, `gun_ammo[4]`, `shield`, `active_trilogy_flags`, `boat_yaw_rad`, `boat_roll_rad`, `boat_speed_mps`, `dark_jak_morph_u8`, `light_jak_morph_u8`.
- `JakBridgeActor` (`272 B`, `alignas(16)`): `actor_id`, `model_hash` (FNV-1a), `flags`, `bone_offset`, `bone_count`, `effect_enable_mask`, `fade[4]`, `blerc_count`, `blerc_weights[40]`, `model_name[48]`, `level_name[16]`, `eye_slot_left/right`.
- `JakBridgeSprite` (`48 B`, `alignas(16)`): `pos[4]` (`xyz` + `size_x`), `rgba[4]`, `size_y`, `rot_rad`, `tex_id`, `blend_mode`, `is_3d`, `quat[3]`, `sprite_flags`.
- `JakBridgeFrameSlot` (`alignas(64)`): `frame_seq`, `sim_time_sec`, `camera`, `world`, `actor_count`, `bone_pool_used`, `sprite_count`, `actors[256]`, `sprites[1536]`, `bone_pool[4096]`, `skin_pool[4096]`.
- `JakBridgeSharedMemory` (`alignas(64)`): header (`magic`, `version`, `gk_pid`, `gk_ready`, atomic `published_slot`, atomic `ue_reading_slot`, `active_game_id`), `input`, `slots[3]`.

### Bridge Command Channel (`UE5 -> OpenGOAL`, `JakBridgeInput.cmd_type`)
| `cmd_type` | Helper (`UJakBridgeSubsystem`) | `cmd_arg` Format | Effect in `ue_bridge_shm.cpp` |
|---|---|---|---|
| `2` | `SendSetTimeOfDay(Hour, bLock)` | `"auto"` or `"%.2f,lock"` | Unlocks or locks time-of-day hour |
| `3` | `SendTeleportMeters(X, Y, Z)` | `"%.2f,%.2f,%.2f"` | Teleports player (meters) |
| `4` | `SendDevRefillAndOrbs()` | `"1"` | Refills health/eco/ammo/orbs |
| `5` | `SendContinueWarp(ContinueName)` | e.g. `"village1-hut"` | Warps to named continue checkpoint |
| `6` | `SendBoatZoomerMode(Mode)` | `"toggle"`, `"on"`, `"off"` | Toggles Jak 1 Zoomer-physics boat mode |
| `7` | `SendTrilogyPower(PowerCmd)` | `"dark:0\|1"`, `"glide:0\|1"`, `"freeze:0\|1"` | Toggles cross-game Dark/Light Jak powers |

> **ABI Sync Status (`JAK_BRIDGE_VERSION = 10`):** Restored `JakBridgeEyeSlotAnim` (`48 B`), `JakEyeAnimFlags`, and `JakBridgeEyesShared::anim[40]`; bumped `JAK_BRIDGE_VERSION` `9 → 10` and `JAK_OVERLAY_SLOTS` `2 → 3`; upgraded triple-buffer claim/confirm to `seq_cst`, added `cmd_queue[16]` SPSC ring buffer, and added odd/even seqlocks on eyes and car textures. Note: rebuild both `gk.exe` and `JakHybridUEEditor` together when moving between ABI `9` and `10`.

## 3. Coordinate Conversion Math (`JakCoordMath.h`)

Path: `JakHybridUE/Plugins/JakBridge/Source/JakBridge/Public/JakCoordMath.h`

- **Scale:** `4096.0 GOAL units = 1.0 m = 100.0 UE cm` (`JAK_GOAL_TO_UE_CM = 100.0 / 4096.0 = 0.0244140625`).
- **Axis Basis Swap (RH Y-up → LH Z-up):** `UE.X = OG.X`, `UE.Y = OG.Z`, `UE.Z = OG.Y`.
- **Bounds Guard:** `MaxValidGoalCoord = 1.0e8` (~24.4 km, safely inside UE LWC origin bounds).
- **Verified `FJakCoordMath` Helpers:**
  - `IsValidGoalPos(const float Pos[4])`
  - `IsValidGoalMat(const JakMat4f& M)` / `IsNonZeroGoalMat(const JakMat4f& M)`
  - `GoalPosToUE(const float Pos[4])` / `GoalDirToUE(const float Dir[3])`
  - `GoalMat4ToUEMatrix(const JakMat4f& M)` (preserves shear & non-uniform scale via `P * M_og * P`)
  - `UEMatrixToSafeTransform(const FMatrix& Mat)` (Gram-Schmidt orthonormalization + negative-determinant handling)
  - `GoalMat4ToUETransform(const JakMat4f& M)`
  - `GoalCameraToUE(const JakBridgeCamera& Cam, FVector& OutLocation, FRotator& OutRotation, float& OutHorizFovDeg)` (`inv_camera_rot[2]` = forward, `[1]` = up)
  - `RacerBone3ToUprightBikeXf(const FTransform& Bone3Xf)` (un-rotates Jak 1 `racer` joint 3 Maya bind rotation into upright UE bike axes)

## 4. UE 5.9 `JakBridge` Plugin Classes & APIs

| Class / Namespace | Files | Responsibility & Key APIs |
|---|---|---|
| `UJakBridgeSubsystem` | `Public/JakBridgeSubsystem.h`, `Private/JakBridgeSubsystem.cpp` (`2646 L`) | `UGameInstanceSubsystem` + `FTickableGameObject`. Manages `gk.exe` child process (auto-restart up to 3×), 4 SHM mappings, `seq_cst` triple-buffer frame reader, SPSC command ring writer (`SendBridgeCommand`), atomic 3-slot overlay reader, odd/even seqlock eye & car texture readers (split `LiveCarTextures` `level:tex` vs `LiveCarTexturesFallback` `tex`, `FlushRenderingCommands()` before clearing), SDL3/UE5 input writer, OpenGOAL Launcher auto-detection, chapter pak checks (`IsChapterContentAvailable`, `DetectMisplacedChapterPackFolder`), save lookup (`FindGameSaveFile`), campaign JSON (`LoadTrilogyCampaign`/`SaveTrilogyCampaign`), and isolated lobby capture/playback. Blueprint APIs: `StartBridgeForGame`, `StartBridge`, `StopBridge`, `SwitchAmbientLobbyGame`. |
| `AJakBridgeWorldManager` | `Public/JakBridgeWorldManager.h`, `Private/JakBridgeWorldManager.cpp` (`4280 L`) | Pools `AJakBridgeActorVisual` instances (reusable member `PrevActorById`), manages `ULevelStreamingDynamic` sublevels + preload caches, updates biome atmosphere & 24 h Time-of-Day sun/moon/sky/fog/post-process, renders additive/alpha eco sprites via ISMs, drives Precursor Rift Gates & progression spots, Zoomer boat & marketing explosion VFX, character/Daxter/Zoomer skins, and looping procedural lobby music. |
| `UJakPoseableMeshComponent` & `AJakBridgeActorVisual` | `Public/JakBridgeActorVisual.h`, `Private/JakBridgeActorVisual.cpp` (`2619 L`) | Overrides `RefreshBoneTransforms` to accept pre-solved component-space transforms (`DirectCompSpaceTransforms`), preventing PS2 non-uniform squash-and-stretch bones from corrupting child bones. Handles BLERC morph targets, live `8x5` eye atlas + HD eye animation params, live Jak X car paint textures, Dark/Light Jak morphs, eco glow lights, Zoomer pilot pose overrides, thruster/smoke particle pool, and flying-debris explosion physics. |
| `AJakBridgeCameraActor` | `Public/JakBridgeCameraActor.h`, `Private/JakBridgeCameraActor.cpp` (`351 L`) | `TG_PostUpdateWork` camera locking to `GoalCameraToUE`, ambient lobby orbit camera, studio focus camera (`All Three / Jak & Daxter / Zoomer`), marketing Zoomer cam, and decaying camera shake (`TriggerCameraShake`). |
| `AJakBridgeGameMode` | `Public/JakBridgeGameMode.h`, `Private/JakBridgeGameMode.cpp` (`839 L`) | Branches on map name containing `L_JakTrilogy_Launcher` (mounts `SJakTrilogyLauncher` + ambient lobby) vs world map (boots `UJakBridgeSubsystem` for target game). Also drives automated lobby scene capture queue and Zoomer marketing capture timers. |
| `AJakBridgeHUD` | `Public/JakBridgeHUD.h`, `Private/JakBridgeHUD.cpp` (`4111 L`) | Renders authentic OG Jak 1 HUD, Trilogy HUD (`Jak II/3/X`), progress ring menu, and composited `--ue-overlay` texture; mounts `SJakRemasterMenu` & OG pill bar (using `TWeakObjectPtr` captures in Slate lambdas); persists `JakRemasterSettings.json`; implements `F8`/`F12`/`L3+R3` bug capture and `F7` zero-login Discord webhook / GitHub issue modal (redacting `%USERPROFILE%` from log tails). |
| `FJakLobbySceneData` & `JakLobbySceneIO` | `Private/JakLobbyScene.h`, `Private/JakLobbyScene.cpp` (`410 L`) | Binary `JLBS` v1 diorama recorder/loader (`scene.jaklobby`, up to 150 frames @ 30 Hz, ping-pong loop, eye atlas & car texture snapshots) + `music.wav` PCM loader. |
| `SJakTrilogyLauncher` | `Private/SJakTrilogyLauncher.h`, `Private/SJakTrilogyLauncher.cpp` (`2479 L`) | Native Slate Trilogy Hub with SDL3/XInput/keyboard nav, 8-row rail (`Continue`, `New Game`, `Load Game`, `Original Title Menu`, `Skin & VFX Studio`, `Options`, `Setup & Overrides`, `Quit`), chapter selector, Windows ISO file picker, `Setup.ps1` live runner, and HTTP update check against `https://mr-duyms.github.io/Jak-and-Daxter-Trilogy-Remaster/latest.json`. |
| `SJakRemasterMenu` | `Private/SJakRemasterMenu.h`, `Private/SJakRemasterMenu.cpp` (`731 L`) | DPI-aware native Slate pause/settings/dev-options/save-status menu (`ActiveTab`: `0=Settings`, `1=Dev Options`, `2=Progress & Saves`). |
| `FJakBridgeModule` | `Public/JakBridgeModule.h`, `Private/JakBridgeModule.cpp` (`15 L`) | Module entry point declaring `LogJakBridge`. |

## 5. OpenGOAL UE-Bridge Port (`patches/` & `external/opengoal`)

Our port layers a cross-process Windows Shared Memory bridge, hidden OpenGL 2D overlay pipeline, live eye/vehicle texture readbacks, SDL3 gamepad/rumble forwarding, Zoomer-physics boat sim, cross-game powers, audio loop capture, and HFRAG heightfield glTF export directly onto OpenGOAL (`gk`, `goalc`, `extractor`, `decompiler`, `fr3_hfrag_export`).

### 5.1 Base Submodule, Build Targets & `gk.exe` Runtime Modes
- **Pinned Upstream Submodule:** `https://github.com/open-goal/jak-project.git` @ `e91274cfdce1d19fd03fdb1a956eab3c8a71f443` (`#4502`, `external/opengoal`, `ISC` licence; bumped from `acf0c392...`, where `patches/opengoal-ue-bridge.patch` failed to apply).
- **Patch Application:** `Setup.ps1` runs `git submodule update --init --recursive`, applies `patches/opengoal-ue-bridge.patch` (`3,359` lines, `50` modified files) idempotently, and copies `patches/opengoal-ue-bridge-files/` (`5` files, `4,070` lines) into `external/opengoal/`.
- **Build Targets (MSVC + Ninja + NASM, Release):** `gk`, `goalc`, `extractor`, `decompiler`, plus added CLI target `fr3_hfrag_export`.
- **Runtime Flags (`game/main.cpp`):**

| `gk.exe` Flag | Global Flag | Mode & Behaviour |
|---|---|---|
| `--ue-bridge` | `g_ue_bridge_enabled` | Selects `GfxPipeline::UEBridge` (`gRendererUEBridge` / headless `UEBridgeDisplay`), no OpenGL window. |
| `--ue-bridge --ue-overlay` | `g_ue_bridge_overlay` | Hidden `1280×720` `GLDisplay` (`SDL_WINDOW_HIDDEN`), skips 3D world buckets (`TFRAG`, `TIE`, `SHRUB`, `OCEAN`, `SKY`, `HFRAG`, `SHADOW`) with `alpha = 0` clear, renders PS2 2D menus/subtitles/movies + `EyeRenderer` + `CarTextureRenderer` + `TextureAnimator`, publishing RGBA over SHM. |
| `--ue-bridge --ue-bridge-preview` | `g_ue_bridge_preview` | Visible OpenGL debug preview window while simultaneously publishing SHM frames. |

### 5.2 OpenGOAL Port Environment Variables
| Env Var | Source | Purpose |
|---|---|---|
| `JAK_SHADER_DIR` | `Shader::resolve_shader_file_path` (`Shader.cpp`) | Overrides GLSL shader lookup dir (falls back to `<exe_dir>/shaders/`, repo-relative `game/graphics/opengl_renderer/shaders/`, then `--proj-path`). |
| `JAK_AUDIO_CAPTURE_WAV` | `game/sound/989snd/player.cpp` | Enables optional WAV loop capture tap inside `Player::Tick` (atomic temp-file write with `0.5 s` seamless loop crossfade). |
| `JAK_AUDIO_CAPTURE_SEC` | `game/sound/989snd/player.cpp` | Capture length in seconds (`4.0–120.0`, default `26.0`). |
| `JAK_AUDIO_CAPTURE_SKIP_SEC` | `game/sound/989snd/player.cpp` | Initial silence/intro skip in seconds (`0.0–60.0`, default `3.5`). |
| `JAK_JOINT_DUMP_DIR` | `ue_bridge_shm.cpp` (`L608`) | Optional directory for dumping runtime actor joint hierarchies to JSON. |

### 5.3 Added Native Bridge Source Files (`patches/opengoal-ue-bridge-files/`, `5` files, `4,070` L)
- **`game/bridge/ue_bridge_shm.h` (`78 L`) / `ue_bridge_shm.cpp` (`3,026 L`)**: Core SHM publisher, per-game EE memory reader (`Jak 1` `96 B` bone stride vs `Jak 2/3/X` `80 B` bone stride; `jak2::SYM_TO_STRING_OFFSET`, `jak3::SymbolString`, `jakx::SymbolString`), single SDL3 HIDAPI PS4/PS5 gamepad + rumble poller, Zoomer-physics boat simulation, Dark/Light Jak cross-game powers, `seq_cst` triple-buffer publish, atomic 3-slot overlay publish, odd/even seqlocks on eyes (`ue_bridge_publish_eye_slot(..., const JakBridgeEyeSlotAnim* anim = nullptr)`) and car textures, and SPSC `cmd_queue[16]` drain (`cmd_type` 2–7, including paused heartbeat `cmd_type == 2`). **All `32` exported functions:**
  - *Lifecycle:* `ue_bridge_init()`, `ue_bridge_shutdown()`, `ue_bridge_check_shutdown_requested()`
  - *Per-frame & Actors:* `ue_bridge_begin_frame()`, `ue_bridge_add_merc_actor(...)`, `ue_bridge_add_sprite(...)`, `ue_bridge_publish_frame(...)`, `ue_bridge_is_sim_paused()`, `ue_bridge_publish_paused_heartbeat()`
  - *Textures & Overlay:* `ue_bridge_set_last_actor_eyes(...)`, `ue_bridge_publish_eye_slot(...)`, `ue_bridge_commit_eyes()`, `ue_bridge_publish_car_tex(...)`, `ue_bridge_publish_overlay(...)`, `ue_bridge_should_capture_overlay()`, `ue_bridge_record_tpage_upload(...)`, `ue_bridge_record_texture_relocate(...)`
  - *Sprites:* `ue_bridge_extract_jak1_sprites(...)`, `ue_bridge_process_jak1_sprite_dma(...)`
  - *Input, Rumble & Pad:* `ue_bridge_read_pad(...)`, `ue_bridge_update_sdl_pad(...)`, `ue_bridge_poll_sdl_gamepad(...)`, `ue_bridge_shutdown_sdl_gamepad()`, `ue_bridge_set_rumble(...)`, `ue_bridge_get_rumble(...)`
  - *Game State & Modes:* `ue_bridge_set_discord_state(...)`, `ue_bridge_set_movie_playing(...)`, `ue_bridge_set_active_levels_hint(...)`, `ue_bridge_consume_continue_warp(...)`, `ue_bridge_should_freeze_half_rate()`, `ue_bridge_is_dev_mode()`, `ue_bridge_is_stdcon_ptr(...)`
- **`game/graphics/pipelines/ue_bridge.h` (`20 L`) / `ue_bridge.cpp` (`886 L`)**: Headless `UEBridgeDisplay : public GfxDisplay` (`is_headless() == true`), `gRendererUEBridge` (`GfxPipeline::UEBridge`), `process_jak1_dma_headless`, `process_jak2_dma_headless`, `process_jak3_dma_headless` (handles both `GameVersion::Jak3` and `GameVersion::JakX`), `JakX` VAG pause/unpause, `SpriteBucketParser` (`48`-entry `kEffectTexNames` effects atlas table, cached `tbp_snap`), delegates gamepad polling/shutdown to `ue_bridge_poll_sdl_gamepad`/`ue_bridge_shutdown_sdl_gamepad`, and `FrameLimiter` (`0.5×` rate under Light Jak Flash Freeze).
- **`decompiler/level_extractor/fr3_hfrag_export.cpp` (`60 L`)**: Standalone CLI (`fr3_hfrag_export <input.fr3> <output.glb>`) invoking `save_level_hfrag_as_gltf` to export Zstd-compressed FR3 HFRAG heightfield terrain to GLB.

### 5.4 Complete `50`-File Patch Map (`patches/opengoal-ue-bridge.patch`, `3,359` L)
| Subsystem | Files (`count`) | Key Changes |
|---|---|---|
| Runtime, Build & Diagnostics | `game/main.cpp` (`+56/-3`), `game/runtime.cpp`, `game/runtime.h`, `game/CMakeLists.txt`, `game/common/game_common_types.h` (`5`) | Parses `--ue-bridge`, `--ue-bridge-preview`, `--ue-overlay`; installs `ue_bridge_crash_handler` (DbgHelp 32-frame stack backtrace); wires `ue_bridge_shm.cpp` and `ue_bridge.cpp` into CMake; registers `GfxPipeline::UEBridge`. |
| Display, Gfx & Overlay Pipeline | `game/graphics/display.cpp`, `display.h`, `gfx.cpp`, `gfx.h`, `pipelines/opengl.cpp` (`+83/-22`), `OpenGLRenderer.cpp` (`+217/-15`), `OpenGLRenderer.h` (`+10/-1`), `BucketRenderer.h`, `Shader.cpp` (`+39/-4`), `Shader.h` (`10`) | Creates hidden `1280×720` OpenGL window in `--ue-overlay` mode; clears overlay FBO with `alpha = 0` (`alpha = 1` for movies); skips 3D world buckets; performs 2-slot async `GL_PIXEL_PACK_BUFFER` overlay readback (`m_overlay_pbos[2]`) to `ue_bridge_publish_overlay`; preserves `last_fog_rgba()`; pauses/unpauses VAG audio (including Jak X) on `JAK_INPUT_PAUSE_SIM`; adds `Shader::resolve_shader_file_path`. |
| Foreground, Sprite, Eye & CarTex Extractors | `Merc2.cpp` (`+47/-1`), `shaders/merc2.frag`, `Generic2_OpenGL.cpp`, `DirectRenderer.cpp`, `DirectRenderer2.cpp`, `background_common.cpp`, `Sprite3.cpp` (`+137/-72`), `Sprite3.h`, `Sprite3_Distort.cpp`, `EyeRenderer.cpp` (`+89`), `CarTextureRenderer.cpp` (`+33`), `CarTextureRenderer.h` (`+6`), `TextureAnimator.cpp` (`+39`), `TextureUploadHandler.cpp` (`14`) | Calls `ue_bridge_add_merc_actor` + eye slot mapping in `Merc2`; reads back `128×128` eye FBOs + `[0,1]` normalized `JakBridgeEyeSlotAnim` (32- & 64-slot layouts) to `ue_bridge_publish_eye_slot`; reads back Jak X vehicle paint FBOs via persistent `m_read_buf` (promoting PS2 opaque alpha `128 -> 255`) to `ue_bridge_publish_car_tex`; records texture uploads/relocations and forwards 2D/3D sprites. |
| Kernel, Input, Audio & Overlord | `game/kernel/common/kmachine.cpp`, `jak1/{kmachine,kprint}.cpp`, `jak2/{kboot,kmachine_extras.cpp,kmachine_extras.h,kprint}.cpp`, `jak3/{kboot,kmachine_extras.cpp,kmachine_extras.h,kprint}.cpp`, `jakx/{kmachine_extras.cpp,kmachine_extras.h,kprint}.cpp`, `game/sce/libpad.cpp`, `game/overlord/jakx/iso.cpp`, `game/sound/989snd/player.cpp` (`+147/-1`) (`17`) | Taps Discord RPC state for cells/orbs/cutscene hints, forwards active level hints, executes `check_ue_bridge_warp()` via `_call_goal8_asm_win32`, filters `stdcon` noise, routes `scePadRead` to `ue_bridge_read_pad` and rumble to `ue_bridge_set_rumble`, null-guards missing Jak X soundbanks, and taps `989snd` `Player::Tick` for `JAK_AUDIO_CAPTURE_WAV` with detached `write_wav_async()`. |
| Decompiler & HFRAG glTF Export | `decompiler/CMakeLists.txt` (`+13`), `extractor/extractor_util.cpp`, `level_extractor/fr3_to_gltf.cpp` (`+275`), `level_extractor/fr3_to_gltf.h` (`+1`) (`4`) | Implements `save_level_hfrag_as_gltf` (`512×512`, `8.0 m` grid spacing, Wang tile montage texture) and registers the `fr3_hfrag_export` build target. |

*(Count note: `5 + 10 + 14 + 17 + 4 = 50` modified files total.)*

### 5.5 OpenGOAL Config Templates (`opengoal_config/OpenGOAL/`)
- Includes `misc/debug-settings.json` and `settings/pc-settings.gc` templates for `jak1`, `jak2`, `jak3`, and `jakx`.

## 6. CVar, CLI Flags & Runtime Config Files

### Console Variable (`1`)
| CVar | Type | Default | Source | Description |
|---|---|---|---|---|
| `jak.DebugBones` | `int32` | `0` | `JakBridgeWorldManager.cpp` | Draw live OpenGOAL world-space bones and labels in UE5 (`0`=off, `1`=on) |

### Key CLI Flags (`37` total across `JakBridge`)
- **Launch & Game Selection:** `-JakGame=<jak1\|jak2\|jak3\|jakx>`, `-JakStartLevel=<level>`, `-JakLobbyGame=<game>`, `-JakLobbySwitchTo=<game>`, `-JakNewGame`, `-JakOriginalTitle`, `-JakNoOverlay`, `-JakDevMode`.
- **Visual / Override Controls:** `-JakAuthenticChars=<0\|1>`, `-JakOGHud=<0\|1>`, `-JakHideHud=<0\|1>`, `-JakForceEcoForm=<dark\|light>`.
- **Lobby & Marketing Capture:** `-JakCaptureLobbyScenes`, `-JakCaptureLobbyGame=<game>`, `-JakAutoZoomerMarketing=<dir>`, `-JakMarketingWarp=<warp>`, `-JakAutoStudio{Eco,Focus,Orbit,Shot,Tod,Zoomer,ZoomerTest}=`.
- **Automated Verification:** `-JakAutoShot=<png>`, `-JakAutoShotSec=<sec>`, `-JakAutoShotWithUI`, `-JakAutoPulseStart`, `-JakAutoMenuTab=<idx>`, `-JakAutoContinue=<warp>`, `-JakAutoTeleport=<x,y,z>`, `-JakAutoWarpIdx=<idx>`, `-JakAutoVerify{Action,Boat,Menu,Phase12,Shot,ToD}=`.

### Local & Runtime JSON/Binary Files
| File | Location | Purpose |
|---|---|---|
| `version.json` | Repo root | Installed code/content release version (`0.1.18-alpha`) |
| `setup_settings.json` | Repo root *(gitignored)* | `ue_root`, `iso_path`, `iso_version`, per-game `jak*_data_root`, `opengoal_bin` |
| `standalone_manifest.json` | Packaged root | Marks standalone modular build (`chapters`, `code_version`, `content_version`) |
| `bug_report_config.json` | Packaged root *(from gitignored `tools/bug_report_webhook.local.json`)* | Optional Discord webhook URL (`https://discord.com/api/webhooks/...`) for zero-login F7 bug reports |
| `JakRemasterSettings.json` | `JakHybridUE/Saved/Config/` | Graphics preset, TSR scale, Lumen/shadow/foliage, HUD mode, skins, reporter handle |
| `JakTrilogyCampaign.json` | `JakHybridUE/Saved/Config/` | Unified cross-game resume state (`LastGame`, `LastCheckpoints[4]`, `UnlockedDestinations`) |
| `override_manifest.json` | `CustomOverrides/` | Optional contributor mesh/texture overrides |
| `scene.jaklobby` & `music.wav` | `JakHybridUE/Saved/LobbyScenes/<game>/` | Pre-captured `JLBS` v1 lobby diorama + looping audio |

## 7. Packaging, Chapter Paks & Release Pipeline

- **`JakHybridUE/Config/DefaultEngine.ini`**: DX12 (`DefaultGraphicsRHI_DX12`), Lumen GI + reflections (`r.DynamicGlobalIlluminationMethod=1`, `r.ReflectionMethod=1`), Nanite (`r.Nanite=1`), Virtual Shadow Maps (`r.Shadow.Virtual.Enable=1`), TSR (`r.AntiAliasingMethod=4`), `r.Streaming.PoolSize=6144`, `r.MaxAnisotropy=16`, `GameDefaultMap=/Game/Maps/L_JakTrilogy_Launcher.L_JakTrilogy_Launcher`.
- **`JakHybridUE/Config/DefaultGame.ini`**: `UsePakFile=True`, `bUseIoStore=True`, `bCompressed=True`, `bGenerateChunks=True`, `bCookAll=False`. `MapsToCook` lists **`127` maps**: `1` Launcher + `23` Jak 1 + `48` Jak 2 + `25` Jak 3 + `30` Jak X.
- **Modular Standalone Pak Chunks (`JakHybridUE/Content/Paks/`):**
  - `pakchunk0-Windows.{pak,ucas,utoc}` — Core + Jak 1 (required base)
  - `pakchunk2-Windows.{pak,ucas,utoc}` — Jak II chapter pack (optional)
  - `pakchunk3-Windows.{pak,ucas,utoc}` — Jak 3 chapter pack (optional)
  - `pakchunk4-Windows.{pak,ucas,utoc}` — Jak X chapter pack (optional)
  - `pakchunk20-Windows_P.{pak,ucas,utoc}` — Patch pak (v0.1.18-alpha chapter `.umap` hotfix for v0.1.15-alpha bases, fixing #31)
- **Build & Release Scripts:**
  - `Setup.ps1` / `Setup.cmd` — Full developer build OR Prebuilt/Standalone playtester setup (auto-detects OpenGOAL Launcher data, repairs nested chapter packs).
  - `Update.ps1` / `Update.cmd` — Downloads hotfix zip from GitHub Releases via `latest.json`, verifies SHA-256, overlays code/binaries without touching protected user/content dirs.
  - `Play.cmd` / `Play_JakX_UE5.cmd` — Detects UE 5.9 (5.8 fallback), checks `latest.json`, launches `/Game/Maps/L_JakTrilogy_Launcher`.
  - `tools/build_standalone_exe.ps1` — Runs `RunUAT BuildCookRun`, stages legal OpenGOAL binaries/shaders/dioramas (hard-aborts on forbidden `.iso`/`.fr3`/`.dgo`/`.cgo`/`.str`/`.mus`/`pc-settings.gc`), asserts required lobby `.umap` files exist in `pakchunk2..4-Windows.utoc`.
  - `tools/build_standalone_patch_pak.ps1`, `tools/build_hotfix_zip.py`, `tools/build_content_patch_zip.py`, `tools/publish_release.ps1`, `tools/upgrade_to_ue59.ps1`.

## 8. Python Asset, Texture & Automation Toolchain (`tools/*.py`, `55` scripts)

All 55 scripts pass Python AST syntax checks.

| Category | Key Scripts | Purpose |
|---|---|---|
| Core Import & Levels | `import_from_opengoal.py`, `rebuild_water_single_layer.py`, `import_remaster_assets.py`, `sanitize_gltf_joints.py`, `build_game_levels.py`, `add_hfrag_to_level.py` | Fresh-clone OpenGOAL GLB import, native `SingleLayerWater` ocean rebuild, remaster asset wiring, binary GLB `JOINTS_0` sanitizer, manifest-driven level builder, HFRAG heightfield attachment |
| Character & Eye Pipelines | `character_nano_pipeline.py`, `trilogy_character_pipeline.py`, `jak_nano_texture_pipeline.py`, `jakx_character_pipeline.py`, `rebind_highres_trilogy_characters.py`, `fix_daxter_v3_rig.py`, `extract_trilogy_eyes.py`, `extract_jakx_eyes.py`, `eye_atlas_pack.py`, `generate_jak1_joint_dumps.py` | Dual-UV character texture pipelines, cutscene high-res skeleton rebinding, Daxter v3 rig fix, PS2 iris extraction & 8×8 eye atlas packer, joint dump generator |
| Zoomer & World PBR | `prepare_jak2_zoomer_skins.py`, `capture_jak2_pilot_poses.py`, `import_zoomer_skins_ue.py`, `upgrade_world_opaque_uv_pbr_ue.py`, `stage_area1_surfaces.py`, `stage_trilogy_surfaces.py`, `build_trilogy_upscale_packs.py`, `build_upgrade_tracker.py` | Zoomer glTF calibration/VFX manifest, Jak II pilot poses, UV0-aligned PBR world material upgrade, surface staging, zero-duplicate upscale packs, `docs/assets/upgrade_tracker.json` generator |
| Packaging & Ops | `create_chunk_labels_ue.py`, `build_hotfix_zip.py`, `build_content_patch_zip.py`, `build_contributor_texture_pack_zip.py`, `playtest_automation_bot.py`, `sync_feedback_log.py` | `PrimaryAssetLabel` chunking, zip builders, event-driven Discord/GitHub playtest bot, GitHub feedback log sync |
| One-Off / Batch Utilities | `apply_*.py`, `wire_*.py`, `boost_firecanyon_rock_relief_ue.py`, `fix_standalone_texture_and_nanite_ue.py`, `fix_jakx_cutout_materials_ue.py`, `fix_trilogy_texture_wrap.py`, `import_highres_trilogy_skins_ue.py`, `import_skin_selector_assets_ue.py`, `batch_reproject_parallel.py`, `render_upgraded_contact_sheet.py`, `reorganize_textures_for_ai.py`, `build_jak_texture_tool.py`, `apply_jak_reimagined_textures.py`, `upgrade_og_jak_daxter.py`, `texture_pack_paths.py` | Targeted migration, material fix, and contact-sheet utilities |

## 9. AI Agent Working Rules & Critical Gotchas

- **Clean-IP / BYO-ISO Rule:** Never commit, upload, or link PS2 ISOs, BIOS files, extracted game data, `JakHybridUE/Content/`, `setup_settings.json`, or `tools/bug_report_webhook.local.json`.
- **Check ABI Sync Before Editing SHM:** Verify `Shared/JakBridgeShared.h`, `JakHybridUE/Plugins/JakBridge/`, and `patches/opengoal-ue-bridge-files/game/bridge/ue_bridge_shm.cpp` define identical structs, enums, and `JAK_BRIDGE_VERSION` (currently `10`).
- **Adding Maps:** Always add new `.umap` paths to `JakHybridUE/Config/DefaultGame.ini` (`+MapsToCook=`) and verify `build_standalone_exe.ps1` post-package `.utoc` checks pass.
- **No Hardcoded User Paths:** Resolve paths relative to `UJakBridgeSubsystem::ResolveProjectRootDir()`, `setup_settings.json`, `%USERPROFILE%`, or `%APPDATA%\OpenGOAL-Launcher\settings.json`.
- **PowerShell Safety:** Remember Windows PowerShell 5.1 converts native stderr to terminating `ErrorRecord`s under `$ErrorActionPreference = "Stop"`; wrap native calls with `Continue` + `$LASTEXITCODE` checks (see `Setup.ps1` `Invoke-Logged`).
- **DUYMS Ecosystem Note:** `JakHybridUE` currently has **no hard dependency** on the commercial DUYMS UE 5.9 plugins (`SurgeWater`, `RedSand`, `GaleField`, `TitanGrip`, `VerdantCut`, `AegisCloth`, `HorizonState`, `VantagePCG`) and uses native UE5 `SingleLayerWater` to keep the public GitHub repo MIT/clean-IP compliant.
