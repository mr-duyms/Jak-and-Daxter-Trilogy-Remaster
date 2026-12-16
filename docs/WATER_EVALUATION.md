# Water System Evaluation (`Water/` Plugins vs. UE5 `SingleLayerWater`)

During the 16 Dec 2026 water overhaul for **Jak and Daxter Trilogy Remaster** (`JakAndDaxterTrilogyRemaster`), we evaluated the three plugins placed in `Water/` against both **visual quality** (eliminating the harsh cyan/white horizontal zebra stripes from the earlier opaque `M_SandoverOcean` Eikonal shader) and **public GitHub code-only repo compatibility**.

## 1. `Water/WaterPhysics` (v1.4.2, by Mans Isaksson)
- **What it is:** Commercial Unreal Engine Marketplace plugin for Chaos rigid-body buoyancy and swimming forces (`OceanologyIntegration`, `RiverologyIntegration`, `UEWaterIntegration`).
- **Why not used:**
  1. It is a **physics buoyancy** plugin, not a visual water surface shader. In our hybrid architecture, Jak's swimming, buoyancy, and water physics run authentically inside OpenGOAL (`gk.exe` at 60 Hz), not UE Chaos.
  2. Engine target is UE 5.7.
  3. Commercial Marketplace license prohibits redistributing plugin source in a public GitHub repository.

## 2. `Water/CustomWater` (v1.0)
- **What it is:** Standalone water quad-tree tessellation plugin extracted from Epic's built-in `Water` plugin (UE 5.3 API adapted for UE 5.7).
- **Why not used:**
  1. `JakHybridUE.uproject` already enables Epic's native built-in **`Water`** plugin directly from UE 5.8 / UE 5.9 — duplicating an older extracted copy is redundant and risks engine API breaks across UE 5.8 → 5.9.
  2. Epic engine plugin source cannot be redistributed in a third-party GitHub repo.

## 3. `Water/FluidForge` (v0.4.0, MIT, by AlfonsoPrograms)
- **What it is:** Early-development GPU shallow-water-equation (SWE) heightfield compute prototype (`FFWaveSolverCS.usf`).
- **Why not used:**
  1. `AFFWaterActor` is currently a local 32×32 debug-line grid (`bShowDebugVis = true`) meant for small pool/ripple experiments, not a coastal trilogy ocean with shoreline foam, depth absorption, and multi-level streaming support.
  2. License is MIT (compatible if ever needed later for localized interactive ripples), so it remains excluded from the active build for now.

## 4. Selected Solution: Native UE5 `SingleLayerWater` (`M_SandoverOcean`)
- **How it works:** Rebuilt procedurally via `tools/rebuild_water_single_layer.py` using UE5's built-in `MSM_SINGLE_LAYER_WATER` shading model and `MaterialExpressionSingleLayerWaterMaterialOutput`.
- **Visual improvements over previous `M_SandoverOcean`:**
  - True physical depth-based light scattering and absorption (`SceneDepthWithoutWater - PixelDepth`), giving Sandover Bay a natural tropical turquoise shallow gradient into deep cerulean ocean without opaque Eikonal cosine zebra stripes.
  - Clean depth-gated shoreline foam (`0–130 cm`) with organic scrolling lace texture, fading cleanly to `0` in open water.
  - Smooth 3-octave multi-directional normal ripples with distance attenuation (no distant shimmer) and gentle shallow-damped World Position Offset swells.
- **Repo & UE 5.9 benefits:** 100% original Python material-builder script, zero third-party plugin dependencies or Marketplace licensing issues, and works identically on UE 5.8 and UE 5.9.
