# Continuous Trilogy & Cross-Game Systems

This project unifies **Jak and Daxter: The Precursor Legacy**, **Jak II**, and **Jak 3** into one shared Unreal Engine 5.8/5.9 application driven by a single headless **OpenGOAL** 60 Hz simulation (`gk.exe --ue-bridge --ue-overlay`).

## 1. Authentic OpenGOAL 2D Overlay (`--ue-overlay`)
- `gk.exe --ue-overlay` renders OpenGOAL's original PS2 2D screens (Title Screen, Progress Ring Save/Load Menu, Cutscene Subtitles/Bars, Precursor Orbs/Cell banners) into a hidden `1280x720` OpenGL framebuffer with transparent background (`alpha = 0` on skipped 3D world buckets: `TFRAG`, `TIE`, `SHRUB`, `OCEAN`, `SKY`, `HFRAG`, `SHADOW`).
- Frames transfer lock-free to Unreal Engine 5 via `Local\JakPoC_Overlay_SHM_v1` (`JakBridgeOverlayShared`) and composite onto `UTexture2D` using `RHICmdList.UpdateTexture2D`.
- Controller **Start** routes directly to OpenGOAL's authentic PS2 Progress/Pause Menu and cutscene skip, while **Esc / Tab / P / Select (Share)** opens the **UE5 Remaster Settings Menu** (`SJakRemasterMenu`).
- In **Start Mode: Full OG Title & Intro**, `-level village1` is omitted on launch so players experience the original Naughty Dog title menu and Sandover intro sequence cleanly.

## 2. Zoomer-Physics Boat Mode (`[B]` / Dev Options)
- Replaces the legacy spooled Fisherman's Boat ride in Jak 1 with a responsive **60 Hz Zoomer-style hover vehicle** (`JAK_TRILOGY_FLAG_BOAT_ZOOMER`) modeled after OpenGOAL's `*racer-mods*`:
  - Forward thrust (`W` / Left Stick Up / Cross), carving steering with velocity damping and roll banking (`boat_roll_rad`), boost (`Shift` / `L1`), and water-skimming hover physics.
  - Unreal Engine mounts the `fishermans-boat` mesh (`CustomOverrides`-capable) beneath Jak and banks/rotates in real time from `boat_yaw_rad` and `boat_roll_rad`.

## 3. Continuous Trilogy World & Progression
- **Unified Campaign Save (`JakHybridUE/Saved/Config/JakTrilogyCampaign.json`):** Automatically records your active trilogy entry and latest checkpoint (`village1-hut`, `vinroom`, `wascityb-game-start`, etc.). Select **CONTINUE TRILOGY** in the Trilogy Hub to resume right where you left off.
- **Precursor Rift Gates (`[F]` / `Triangle`):** Glowing in-world Rift Gate landmarks connect all three eras in sequence:
  - **Jak 1 (Sandover Village near Samos's Hut)** -> Warps to **Jak II (Haven City)**
  - **Jak 2** -> Warps to **Jak 3 (Spargus City)**
  - **Jak 3** -> Warps to **Jak 1 (Sandover Village)**
- **Trilogy Chapter Jump:** Switch immediately between chapters at any time from the **Dev Options** tab in `SJakRemasterMenu`.

## 4. Cross-Game Powers Backported Across All Chapters
Implemented in `opengoal/game/bridge/ue_bridge_shm.cpp` (`cmd_type = 7`) and surfaced via UE5 HUD & `JakBridgeActorVisual`:
- **Dark Jak Surge (`[Z]`):** 1.45x sprint impulse, boosted jump impulse, and Dark Eco aura lighting.
- **Light Jak Glide (`[G]` or hold `[Space]` airborne):** Reduced downward descent gravity and radiant white-gold Precursor aura lighting.
- **Light Jak Flash Freeze (`[X]`):** Halves OpenGOAL's simulation pace (`0.5x` time) in the OpenGL frame limiter with an icy HUD vignette.
