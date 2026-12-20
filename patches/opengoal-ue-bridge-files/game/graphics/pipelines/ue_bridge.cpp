#include "ue_bridge.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "JakBridgeShared.h"

#include "third-party/SDL/include/SDL3/SDL.h"

#include "common/dma/dma_chain_read.h"
#include "common/dma/dma_copy.h"
#include "common/dma/gs.h"
#include "common/goal_constants.h"
#include "common/log/log.h"
#include "common/symbols.h"
#include "common/util/FrameLimiter.h"
#include "common/util/Timer.h"

#include "game/bridge/ue_bridge_shm.h"
#include "game/graphics/gfx.h"
#include "game/graphics/opengl_renderer/buckets.h"
#include "game/graphics/opengl_renderer/sprite/sprite_common.h"
#include "game/graphics/texture/TexturePool.h"
#include "game/kernel/common/kmachine.h"
#include "game/kernel/common/kscheme.h"
#include "game/overlord/jak1/iso_api.h"
#include "game/overlord/jak2/vag.h"
#include "game/overlord/jak3/vag.h"
#include "game/runtime.h"

namespace {

struct UEBridgeState {
  std::mutex mtx;
  std::condition_variable sync_cv;
  std::condition_variable dma_cv;

  u64 frame_idx = 0;
  u64 frame_idx_of_input_data = 0;
  bool has_data_to_render = false;
  FixedChunkDmaCopier dma_copier;

  FrameLimiter frame_limiter;
  Timer engine_timer;
  double last_engine_time = 1. / 60.;
  float pmode_alp = 1.f;
  std::vector<std::string> active_levels;

  SDL_Gamepad* sdl_gamepad = nullptr;
  bool sdl_init_ok = false;
  u64 last_hotplug_probe_frame = 0;

  explicit UEBridgeState() : dma_copier(EE_MAIN_MEM_SIZE) {}
};

std::unique_ptr<UEBridgeState> g_ue_bridge_state;

inline bool is_jak1_merc_bucket(int bucket_id) {
  using namespace jak1;
  switch (static_cast<BucketId>(bucket_id)) {
    case BucketId::MERC_TFRAG_TEX_LEVEL0:
    case BucketId::MERC_TFRAG_TEX_LEVEL1:
    case BucketId::MERC_AFTER_ALPHA:
    case BucketId::MERC_PRIS_LEVEL0:
    case BucketId::MERC_PRIS_LEVEL1:
    case BucketId::MERC_AFTER_PRIS:
    case BucketId::MERC_WATER_LEVEL0:
    case BucketId::MERC_WATER_LEVEL1:
      return true;
    default:
      return false;
  }
}

inline const char* jak1_bucket_level_hint(int bucket_id, const std::vector<std::string>& levels) {
  using namespace jak1;
  switch (static_cast<BucketId>(bucket_id)) {
    case BucketId::MERC_TFRAG_TEX_LEVEL0:
    case BucketId::MERC_PRIS_LEVEL0:
    case BucketId::MERC_WATER_LEVEL0:
      return levels.size() > 0 ? levels[0].c_str() : "level0";
    case BucketId::MERC_TFRAG_TEX_LEVEL1:
    case BucketId::MERC_PRIS_LEVEL1:
    case BucketId::MERC_WATER_LEVEL1:
      return levels.size() > 1 ? levels[1].c_str() : "level1";
    default:
      return "common";
  }
}

inline bool is_jak2_merc_bucket(int bucket_id) {
  using namespace jak2;
  const int id = bucket_id;
  if (id >= static_cast<int>(BucketId::TEX_L0_TFRAG) && id <= static_cast<int>(BucketId::TIE_V_L5_TFRAG)) {
    const int rem = (id - static_cast<int>(BucketId::TEX_L0_TFRAG)) % 11;
    return rem == 7 || rem == 8 || rem == 9;  // MERC, EMERC, GMERC
  }
  if (id >= static_cast<int>(BucketId::TEX_L0_SHRUB) && id <= static_cast<int>(BucketId::GMERC_L5_SHRUB)) {
    const int rem = (id - static_cast<int>(BucketId::TEX_L0_SHRUB)) % 9;
    return rem >= 6;
  }
  if (id >= static_cast<int>(BucketId::TEX_L0_ALPHA) && id <= static_cast<int>(BucketId::TFRAG_ST_L5_ALPHA)) {
    const int rem = (id - static_cast<int>(BucketId::TEX_L0_ALPHA)) % 10;
    return rem >= 4 && rem <= 6;
  }
  if (id >= static_cast<int>(BucketId::TEX_LCOM_TFRAG) && id <= static_cast<int>(BucketId::GMERC_LCOM_SHRUB)) {
    const int b = id;
    return b != static_cast<int>(BucketId::TEX_LCOM_TFRAG) && b != static_cast<int>(BucketId::TEX_LCOM_SHRUB);
  }
  if (id >= static_cast<int>(BucketId::TEX_L0_PRIS) && id <= static_cast<int>(BucketId::GMERC_LCOM_PRIS2)) {
    const int b = id;
    if (b <= static_cast<int>(BucketId::GMERC_LCOM_PRIS)) {
      return ((b - static_cast<int>(BucketId::TEX_L0_PRIS)) % 4) != 0;
    }
    return ((b - static_cast<int>(BucketId::TEX_L0_PRIS2)) % 4) != 0;
  }
  if (id >= static_cast<int>(BucketId::TEX_L0_WATER) && id <= static_cast<int>(BucketId::GMERC_LCOM_WATER)) {
    if (id >= static_cast<int>(BucketId::TEX_LCOM_WATER)) {
      return id != static_cast<int>(BucketId::TEX_LCOM_WATER);
    }
    const int rem = (id - static_cast<int>(BucketId::TEX_L0_WATER)) % 9;
    return rem == 1 || rem == 2;
  }
  return id == static_cast<int>(BucketId::GMERC_WARP);
}

inline const char* jak2_bucket_level_hint(int bucket_id, const std::vector<std::string>& levels) {
  using namespace jak2;
  int lvl_idx = -1;
  if (bucket_id >= static_cast<int>(BucketId::TEX_L0_TFRAG) && bucket_id <= static_cast<int>(BucketId::TIE_V_L5_TFRAG)) {
    lvl_idx = (bucket_id - static_cast<int>(BucketId::TEX_L0_TFRAG)) / 11;
  } else if (bucket_id >= static_cast<int>(BucketId::TEX_L0_SHRUB) && bucket_id <= static_cast<int>(BucketId::GMERC_L5_SHRUB)) {
    lvl_idx = (bucket_id - static_cast<int>(BucketId::TEX_L0_SHRUB)) / 9;
  } else if (bucket_id >= static_cast<int>(BucketId::TEX_L0_ALPHA) && bucket_id <= static_cast<int>(BucketId::TFRAG_ST_L5_ALPHA)) {
    lvl_idx = (bucket_id - static_cast<int>(BucketId::TEX_L0_ALPHA)) / 10;
  } else if (bucket_id >= static_cast<int>(BucketId::TEX_L0_PRIS) && bucket_id <= static_cast<int>(BucketId::GMERC_L5_PRIS)) {
    lvl_idx = (bucket_id - static_cast<int>(BucketId::TEX_L0_PRIS)) / 4;
  } else if (bucket_id >= static_cast<int>(BucketId::TEX_L0_PRIS2) && bucket_id <= static_cast<int>(BucketId::GMERC_L5_PRIS2)) {
    lvl_idx = (bucket_id - static_cast<int>(BucketId::TEX_L0_PRIS2)) / 4;
  } else if (bucket_id >= static_cast<int>(BucketId::TEX_L0_WATER) && bucket_id <= static_cast<int>(BucketId::ETIE_SW_L5_WATER)) {
    lvl_idx = (bucket_id - static_cast<int>(BucketId::TEX_L0_WATER)) / 9;
  }
  if (lvl_idx >= 0 && lvl_idx < static_cast<int>(levels.size())) {
    return levels[lvl_idx].c_str();
  }
  return "common";
}

inline bool is_jak3_merc_bucket(int bucket_id) {
  using namespace jak3;
  if (bucket_id >= static_cast<int>(BucketId::TEX_L0_TFRAG) && bucket_id <= static_cast<int>(BucketId::GMERC2_L9_TFRAG)) {
    const int rem = (bucket_id - static_cast<int>(BucketId::TEX_L0_TFRAG)) % 12;
    return rem == 7 || rem == 8 || rem == 9 || rem == 11;  // MERC, EMERC, GMERC, GMERC2
  }
  if (bucket_id >= static_cast<int>(BucketId::TEX_L0_SHRUB) && bucket_id <= static_cast<int>(BucketId::GMERC2_L9_SHRUB)) {
    const int rem = (bucket_id - static_cast<int>(BucketId::TEX_L0_SHRUB)) % 10;
    return rem >= 6;
  }
  if (bucket_id >= static_cast<int>(BucketId::TEX_L0_ALPHA) && bucket_id <= static_cast<int>(BucketId::GMERC2_L9_ALPHA)) {
    const int rem = (bucket_id - static_cast<int>(BucketId::TEX_L0_ALPHA)) % 11;
    return (rem >= 4 && rem <= 6) || rem == 10;
  }
  if (bucket_id >= static_cast<int>(BucketId::TEX_LCOM_TFRAG) && bucket_id <= static_cast<int>(BucketId::GMERC2_LCOM_SHRUB)) {
    return bucket_id != static_cast<int>(BucketId::TEX_LCOM_TFRAG) &&
           bucket_id != static_cast<int>(BucketId::TEX_LCOM_SHRUB);
  }
  if (bucket_id >= static_cast<int>(BucketId::TEX_L0_PRIS) && bucket_id <= static_cast<int>(BucketId::GMERC2_LCOM_PRIS)) {
    return bucket_id != static_cast<int>(BucketId::TEX_LCOM_PRIS) &&
           ((bucket_id - static_cast<int>(BucketId::TEX_L0_PRIS)) % 5) != 0;
  }
  if (bucket_id >= static_cast<int>(BucketId::TEX_L0_PRIS2) && bucket_id <= static_cast<int>(BucketId::GMERC2_LCOM_PRIS2)) {
    return bucket_id != static_cast<int>(BucketId::TEX_LCOM_PRIS2) &&
           ((bucket_id - static_cast<int>(BucketId::TEX_L0_PRIS2)) % 5) != 0;
  }
  if (bucket_id >= static_cast<int>(BucketId::TEX_L0_WATER) && bucket_id <= static_cast<int>(BucketId::GMERC2_LCOM_WATER)) {
    if (bucket_id >= static_cast<int>(BucketId::TEX_LCOM_WATER)) {
      return bucket_id != static_cast<int>(BucketId::TEX_LCOM_WATER);
    }
    const int rem = (bucket_id - static_cast<int>(BucketId::TEX_L0_WATER)) % 10;
    return rem == 1 || rem == 2 || rem == 9;
  }
  return bucket_id == static_cast<int>(BucketId::GENERIC_WARP);
}

inline const char* jak3_bucket_level_hint(int bucket_id, const std::vector<std::string>& levels) {
  using namespace jak3;
  int lvl_idx = -1;
  if (bucket_id >= static_cast<int>(BucketId::TEX_L0_TFRAG) && bucket_id <= static_cast<int>(BucketId::GMERC2_L9_TFRAG)) {
    lvl_idx = (bucket_id - static_cast<int>(BucketId::TEX_L0_TFRAG)) / 12;
  } else if (bucket_id >= static_cast<int>(BucketId::TEX_L0_SHRUB) && bucket_id <= static_cast<int>(BucketId::GMERC2_L9_SHRUB)) {
    lvl_idx = (bucket_id - static_cast<int>(BucketId::TEX_L0_SHRUB)) / 10;
  } else if (bucket_id >= static_cast<int>(BucketId::TEX_L0_ALPHA) && bucket_id <= static_cast<int>(BucketId::GMERC2_L9_ALPHA)) {
    lvl_idx = (bucket_id - static_cast<int>(BucketId::TEX_L0_ALPHA)) / 11;
  } else if (bucket_id >= static_cast<int>(BucketId::TEX_L0_PRIS) && bucket_id <= static_cast<int>(BucketId::GMERC2_L9_PRIS)) {
    lvl_idx = (bucket_id - static_cast<int>(BucketId::TEX_L0_PRIS)) / 5;
  } else if (bucket_id >= static_cast<int>(BucketId::TEX_L0_PRIS2) && bucket_id <= static_cast<int>(BucketId::GMERC2_L9_PRIS2)) {
    lvl_idx = (bucket_id - static_cast<int>(BucketId::TEX_L0_PRIS2)) / 5;
  } else if (bucket_id >= static_cast<int>(BucketId::TEX_L0_WATER) && bucket_id <= static_cast<int>(BucketId::GMERC2_L9_WATER)) {
    lvl_idx = (bucket_id - static_cast<int>(BucketId::TEX_L0_WATER)) / 10;
  }
  if (lvl_idx >= 0 && lvl_idx < static_cast<int>(levels.size())) {
    return levels[lvl_idx].c_str();
  }
  return "common";
}

// Sorted ASCII basenames matching build_effects_atlas.py (8x6 grid, cell 0..47)
constexpr const char* kEffectTexNames[48] = {
    "bigpuff",                  "bigpuff-half",           "bigpuff2",
    "binoculars-corner",        "binoculars-notch",       "binoculars-notch-big",
    "binoculars-notch-main",    "butterfly-wing",         "buzzerwing",
    "checker",                  "citadel-shield",         "crate-metalbolt-splinter",
    "crate-wood-01-splinter",   "dragonfly",              "e-white",
    "falls-particle",           "falls-particle-02",      "flare",
    "footprntr",                "harddot",                "hotdot",
    "hud-buzzer",               "hud-ecometer",           "hud-egg",
    "hud-health01",             "hud-health02",           "hud-health03",
    "hud-pie",                  "hud-powercell",          "hud-powercell-orbit",
    "hummingbird-body",         "hummingbird-wing",       "hummingbird-wing2",
    "lakedrop",                 "lava-part-01",           "lightning",
    "lightning2",               "lightning3",             "middot",
    "p-white",                  "rockbit",                "starflash",
    "starflash2",               "surfacebubble",          "water-ring",
    "water-splash",             "water-wave",             "woodchip",
};

std::mutex g_tbp_mtx;
std::array<u16, 16384> g_tbp_to_effect = []() {
  std::array<u16, 16384> a{};
  a.fill(0xFFFFu);
  return a;
}();

u16 find_effect_tex_id(const char* name) {
  if (!name || !name[0]) {
    return 0xFFFFu;
  }
  static const std::unordered_map<std::string, u16> kMap = []() {
    std::unordered_map<std::string, u16> m;
    m.reserve(48);
    for (u16 i = 0; i < 48; ++i) {
      m.emplace(kEffectTexNames[i], i);
    }
    return m;
  }();
  auto it = kMap.find(name);
  return (it != kMap.end()) ? it->second : 0xFFFFu;
}

void record_tpage_upload(const u8* tpage, int mode, u32 s7_ptr) {
  if (!tpage || !g_ee_main_mem || s7_ptr < 0x80000u) {
    return;
  }
  GoalTexturePage tp{};
  memcpy(&tp, tpage, sizeof(GoalTexturePage));
  if (tp.length <= 0 || tp.length > 512) {
    return;
  }
  bool has_seg[3] = {true, true, true};
  if (mode == -1) {
  } else if (mode == 2) {
    has_seg[0] = false;
    has_seg[1] = false;
  } else if (mode == -2) {
    has_seg[2] = false;
  } else if (mode == 0) {
    has_seg[1] = false;
    has_seg[2] = false;
  } else {
    return;
  }

  std::lock_guard<std::mutex> lk(g_tbp_mtx);
  for (int i = 0; i < tp.length; ++i) {
    GoalTexture tex{};
    if (!tp.try_copy_texture_description(&tex, i, g_ee_main_mem, tpage, s7_ptr)) {
      continue;
    }
    if (tex.name_ptr < 0x80000u || tex.name_ptr >= EE_MAIN_MEM_SIZE - 8) {
      continue;
    }
    const char* tname = reinterpret_cast<const char*>(g_ee_main_mem + tex.name_ptr + 4);
    const u16 eff_id = find_effect_tex_id(tname);
    const int nmips = std::clamp<int>(tex.num_mips, 1, 7);
    for (int m = 0; m < nmips; ++m) {
      const s32 seg = tex.segment_of_mip(m);
      if (seg >= 0 && seg < 3 && has_seg[seg]) {
        const u16 dst = tex.dest[m];
        if (dst < g_tbp_to_effect.size()) {
          g_tbp_to_effect[dst] = eff_id;
        }
      }
    }
  }
}

struct SpriteBucketParser {
  u32 num_sprites = 0;
  bool has_header = false;
  float frame_deg_to_rad = 3.14159265f / 180.0f;
  TexturePool* tex_pool = nullptr;
  u8 vec_buf[48 * sizeof(SpriteVecData2d)] = {};
  u32 vec_bytes = 0;
  u8 adgif_buf[48 * sizeof(AdGifData)] = {};
  u32 adgif_bytes = 0;

  void reset_batch() {
    num_sprites = 0;
    has_header = false;
    vec_bytes = 0;
    adgif_bytes = 0;
  }

  void process_vif(const DmaTransfer& t, const VifCode& code) {
    if (code.kind == VifCode::Kind::UNPACK_V4_32) {
      const VifCodeUnpack up(code);
      if (!up.use_tops_flag) {
        if (up.addr_qw == static_cast<u16>(SpriteDataMem::FrameData) && t.data) {
          if (t.size_bytes == static_cast<u32>(sizeof(SpriteFrameDataJak1))) {
            SpriteFrameDataJak1 fd{};
            memcpy(&fd, t.data, sizeof(fd));
            if (std::isfinite(fd.deg_to_rad) && std::fabs(fd.deg_to_rad) > 1e-6f &&
                std::fabs(fd.deg_to_rad) < 1.0f) {
              frame_deg_to_rad = fd.deg_to_rad;
            }
          } else if (t.size_bytes == static_cast<u32>(sizeof(SpriteFrameData))) {
            SpriteFrameData fd{};
            memcpy(&fd, t.data, sizeof(fd));
            if (std::isfinite(fd.deg_to_rad) && std::fabs(fd.deg_to_rad) > 1e-6f &&
                std::fabs(fd.deg_to_rad) < 1.0f) {
              frame_deg_to_rad = fd.deg_to_rad;
            }
          }
        }
        return;
      }
      const u16 local_qw = (up.addr_qw >= static_cast<u16>(SpriteDataMem::Buffer1))
          ? static_cast<u16>(up.addr_qw - static_cast<u16>(SpriteDataMem::Buffer1))
          : up.addr_qw;
      if (local_qw == static_cast<u16>(SpriteDataMem::Header) && t.size_bytes == 16 && t.data) {
        s32 cnt = 0;
        memcpy(&cnt, t.data, sizeof(cnt));
        num_sprites = static_cast<u32>(std::clamp(cnt, 0, 48));
        has_header = true;
      } else if (local_qw == static_cast<u16>(SpriteDataMem::Vector) && t.data && t.size_bytes > 0) {
        vec_bytes = std::min<u32>(t.size_bytes, static_cast<u32>(sizeof(vec_buf)));
        memcpy(vec_buf, t.data, vec_bytes);
      } else if (local_qw == static_cast<u16>(SpriteDataMem::Adgif) && t.data && t.size_bytes > 0) {
        adgif_bytes = std::min<u32>(t.size_bytes, static_cast<u32>(sizeof(adgif_buf)));
        memcpy(adgif_buf, t.data, adgif_bytes);
      }
    } else if (code.kind == VifCode::Kind::MSCAL || code.kind == VifCode::Kind::MSCALF) {
      const bool is_2d_world = (code.immediate == static_cast<u16>(SpriteProgMem::Sprites2dGrp0));
      const bool is_3d_world = (code.immediate == static_cast<u16>(SpriteProgMem::Sprites3d));
      if ((is_2d_world || is_3d_world) && has_header && vec_bytes >= 48) {
        const u32 count = std::min<u32>(num_sprites, vec_bytes / static_cast<u32>(sizeof(SpriteVecData2d)));
        std::array<u16, 16384> tbp_snap{};
        {
          std::lock_guard<std::mutex> lk(g_tbp_mtx);
          tbp_snap = g_tbp_to_effect;
        }
        for (u32 i = 0; i < count; i++) {
          SpriteVecData2d vd{};
          memcpy(&vd, vec_buf + i * sizeof(SpriteVecData2d), sizeof(SpriteVecData2d));
          if (!is_3d_world && vd.matrix() == -1) {
            continue;
          }
          const float sx = std::fabs(vd.sx());
          const float sy = std::fabs(vd.sy());
          if (!std::isfinite(vd.xyz_sx.x()) || !std::isfinite(vd.xyz_sx.y()) ||
              !std::isfinite(vd.xyz_sx.z()) || !std::isfinite(sx) || !std::isfinite(sy)) {
            continue;
          }
          // Skip giant screen-covering/blackout glitch cards and degenerate tiny dots
          const float max_dim = is_3d_world ? 120000.0f : 60000.0f;
          if (sx <= 10.0f || sy <= 10.0f || sx > max_dim || sy > max_dim) {
            continue;
          }
          auto to_u8 = [](float v) -> u8 {
            if (!std::isfinite(v)) return 0;
            return static_cast<u8>(std::clamp(static_cast<int>(std::lround(v)), 0, 255));
          };
          const u8 r = to_u8(vd.rgba.x());
          const u8 g = to_u8(vd.rgba.y());
          const u8 b = to_u8(vd.rgba.z());
          const u8 a = to_u8(vd.rgba.w());
          if (a == 0 || (r == 0 && g == 0 && b == 0)) {
            continue;
          }

          u16 tex_id = 0xFFFFu;
          u8 blend_mode = 0;
          if ((i + 1) * sizeof(AdGifData) <= adgif_bytes) {
            AdGifData adgif{};
            memcpy(&adgif, adgif_buf + i * sizeof(AdGifData), sizeof(AdGifData));
            const GsTex0 tex0(adgif.tex0_data);
            const u32 tbp0 = tex0.tbp0();
            if (tbp0 < tbp_snap.size()) {
              tex_id = tbp_snap[tbp0];
            }
            // Skip debug/mask/footprint/binoculars effect cards
            if (tex_id == 9 || tex_id == 18 || (tex_id >= 3 && tex_id <= 6)) {
              continue;
            }
            // Filter giant OG sun-glare / sky god-ray cards (flare=17, starflash=41/42, e-white=14, p-white=39)
            if ((tex_id == 17 || tex_id == 41 || tex_id == 42 || tex_id == 14 || tex_id == 39) &&
                (sx > 28000.0f || sy > 28000.0f)) {
              continue;
            }
            const GsAlpha alpha(adgif.alpha_data);
            // Skip subtractive darkening overlays (dest - src or 0 - src -> black blotches on beach/ground/misty)
            if ((alpha.a_mode() == GsAlpha::BlendMode::DEST &&
                 alpha.b_mode() == GsAlpha::BlendMode::SOURCE) ||
                (alpha.a_mode() == GsAlpha::BlendMode::ZERO_OR_FIXED &&
                 alpha.b_mode() == GsAlpha::BlendMode::SOURCE)) {
              continue;
            }
            const bool is_alpha_blend =
                (alpha.a_mode() == GsAlpha::BlendMode::SOURCE &&
                 alpha.b_mode() == GsAlpha::BlendMode::DEST);
            blend_mode = is_alpha_blend ? 1u : 0u;
            // Unmapped non-effects textures must not fall back to bigpuff (phantom black smoke)
            if (tex_id >= 48 && blend_mode != 0) {
              continue;
            }
          }

          const float rot_rad = (!is_3d_world && std::isfinite(vd.rot()))
              ? (vd.rot() * frame_deg_to_rad)
              : 0.0f;
          const float qx = is_3d_world && std::isfinite(vd.flag_rot_sy.x()) ? vd.flag_rot_sy.x() : 0.0f;
          const float qy = is_3d_world && std::isfinite(vd.flag_rot_sy.y()) ? vd.flag_rot_sy.y() : 0.0f;
          const float qz = is_3d_world && std::isfinite(vd.flag_rot_sy.z()) ? vd.flag_rot_sy.z() : 0.0f;
          const u32 sprite_flags = !is_3d_world ? static_cast<u32>(vd.flag() & 0xFFFF) : 0u;
          ue_bridge_add_sprite(vd.xyz_sx.x(), vd.xyz_sx.y(), vd.xyz_sx.z(), sx, sy,
                               r, g, b, a, rot_rad, qx, qy, qz, tex_id, blend_mode, is_3d_world,
                               sprite_flags);
        }
      }
      reset_batch();
    }
  }

  void process_transfer(const DmaTransfer& t) {
    process_vif(t, t.vifcode0());
    process_vif(t, t.vifcode1());
  }
};

static void process_jak1_sprite_dma_impl(DmaFollower dma_copy,
                                         u32 next_bucket,
                                         bool is_pre_sprite_tex,
                                         TexturePool* tex_pool) {
  SpriteBucketParser sprite_parser;
  sprite_parser.tex_pool = tex_pool;
  u32 tag_guard = 0;
  while (!dma_copy.ended() && dma_copy.current_tag_offset() != next_bucket) {
    auto t = dma_copy.read_and_advance();
    if (is_pre_sprite_tex && t.size_bytes == 16 &&
        t.vifcode0().kind == VifCode::Kind::PC_PORT && t.vif1() == 3 && t.data) {
      struct {
        u64 page;
        s64 mode;
      } up{};
      memcpy(&up, t.data, sizeof(up));
      const u32 page_ee = static_cast<u32>(up.page);
      if (g_ee_main_mem && page_ee >= 0x80000u &&
          page_ee <= EE_MAIN_MEM_SIZE - sizeof(GoalTexturePage)) {
        record_tpage_upload(g_ee_main_mem + page_ee, static_cast<int>(up.mode), s7.offset);
      }
    } else if (!is_pre_sprite_tex) {
      sprite_parser.process_transfer(t);
    }
    if (++tag_guard > 200000) {
      break;
    }
  }
}

void process_jak1_dma_headless(DmaFollower dma,
                               const std::vector<std::string>& levels,
                               u64 frame_seq,
                               float pmode_alp) {
  ue_bridge_begin_frame();

  u32 buckets_base = dma.current_tag_offset() + 16;
  u32 next_bucket = buckets_base;
  u8 fog_rgba[4] = {0, 0, 0, 0};

  // Initial call to default-regs chain
  auto initial_call_tag = dma.current_tag();
  if (initial_call_tag.kind == DmaTag::Kind::CALL) {
    dma.read_and_advance();
    auto default_data = dma.read_and_advance();
    if (default_data.size_bytes > 148) {
      memcpy(fog_rgba, default_data.data + 144, 4);
    }
    dma.read_and_advance();  // RET
  }

  next_bucket += 16;

  for (int bucket_id = 0; bucket_id < static_cast<int>(jak1::BucketId::MAX_BUCKETS); bucket_id++) {
    bool is_merc = is_jak1_merc_bucket(bucket_id);
    bool is_pre_sprite_tex = (bucket_id == static_cast<int>(jak1::BucketId::PRE_SPRITE_TEX));
    bool is_sprite = (bucket_id == static_cast<int>(jak1::BucketId::SPRITE));
    const char* lev_hint = jak1_bucket_level_hint(bucket_id, levels);
    SpriteBucketParser sprite_parser;

    u32 tag_guard = 0;
    while (!dma.ended() && dma.current_tag_offset() != next_bucket) {
      auto t = dma.read_and_advance();
      if (is_merc && t.vifcode1().kind == VifCode::Kind::PC_PORT) {
        ue_bridge_add_merc_actor(t, lev_hint);
      } else if (is_pre_sprite_tex && t.size_bytes == 16 &&
                 t.vifcode0().kind == VifCode::Kind::PC_PORT && t.vif1() == 3 && t.data) {
        struct {
          u64 page;
          s64 mode;
        } up{};
        memcpy(&up, t.data, sizeof(up));
        const u32 page_ee = static_cast<u32>(up.page);
        if (g_ee_main_mem && page_ee >= 0x80000u &&
            page_ee <= EE_MAIN_MEM_SIZE - sizeof(GoalTexturePage)) {
          record_tpage_upload(g_ee_main_mem + page_ee, static_cast<int>(up.mode), s7.offset);
        }
      } else if (is_sprite) {
        sprite_parser.process_transfer(t);
      }
      if (++tag_guard > 200000) {
        lg::error("[UEBridge] DMA guard tripped at frame={} bucket={} cur=0x{:x} next=0x{:x}",
                  frame_seq, bucket_id, dma.current_tag_offset(), next_bucket);
        break;
      }
    }

    next_bucket += 16;
    vif_interrupt_callback(bucket_id);
  }

  ue_bridge_publish_frame(frame_seq, pmode_alp, fog_rgba);
}

template <typename IsMercFn, typename LevHintFn>
void process_trilogy_dma_headless(DmaFollower& dma,
                                  int max_buckets,
                                  int pre_sprite_tex_bucket,
                                  int sprite_bucket,
                                  const std::vector<std::string>& levels,
                                  u64 frame_seq,
                                  float pmode_alp,
                                  IsMercFn is_merc_fn,
                                  LevHintFn lev_hint_fn) {
  ue_bridge_begin_frame();

  u32 buckets_base = dma.current_tag_offset();  // Starts directly at bucket 0 in Jak 2/3
  u32 next_bucket = buckets_base + 16;
  u8 fog_rgba[4] = {0, 0, 0, 0};

  for (int bucket_id = 0; bucket_id < max_buckets; bucket_id++) {
    const bool is_merc = is_merc_fn(bucket_id);
    const bool is_pre_sprite_tex = (bucket_id == pre_sprite_tex_bucket);
    const bool is_sprite = (bucket_id == sprite_bucket);
    const char* lev_hint = lev_hint_fn(bucket_id, levels);
    SpriteBucketParser sprite_parser;

    u32 tag_guard = 0;
    while (!dma.ended() && dma.current_tag_offset() != next_bucket) {
      auto t = dma.read_and_advance();
      if (is_merc && t.vifcode1().kind == VifCode::Kind::PC_PORT) {
        ue_bridge_add_merc_actor(t, lev_hint);
      } else if (is_pre_sprite_tex && t.size_bytes == 16 &&
                 t.vifcode0().kind == VifCode::Kind::PC_PORT && t.vif1() == 3 && t.data) {
        struct {
          u64 page;
          s64 mode;
        } up{};
        memcpy(&up, t.data, sizeof(up));
        const u32 page_ee = static_cast<u32>(up.page);
        if (g_ee_main_mem && page_ee >= 0x80000u &&
            page_ee <= EE_MAIN_MEM_SIZE - sizeof(GoalTexturePage)) {
          record_tpage_upload(g_ee_main_mem + page_ee, static_cast<int>(up.mode), s7.offset);
        }
      } else if (is_sprite) {
        sprite_parser.process_transfer(t);
      }
      if (++tag_guard > 200000) {
        lg::error("[UEBridge] DMA guard tripped at frame={} bucket={} cur=0x{:x} next=0x{:x}",
                  frame_seq, bucket_id, dma.current_tag_offset(), next_bucket);
        break;
      }
    }

    next_bucket += 16;
    vif_interrupt_callback(bucket_id + 1);
  }
  vif_interrupt_callback(max_buckets);

  ue_bridge_publish_frame(frame_seq, pmode_alp, fog_rgba);
}

void process_jak2_dma_headless(DmaFollower dma,
                               const std::vector<std::string>& levels,
                               u64 frame_seq,
                               float pmode_alp) {
  process_trilogy_dma_headless(
      dma, static_cast<int>(jak2::BucketId::MAX_BUCKETS),
      static_cast<int>(jak2::BucketId::TEX_ALL_SPRITE),
      static_cast<int>(jak2::BucketId::PARTICLES), levels, frame_seq, pmode_alp,
      is_jak2_merc_bucket, jak2_bucket_level_hint);
}

void process_jak3_dma_headless(DmaFollower dma,
                               const std::vector<std::string>& levels,
                               u64 frame_seq,
                               float pmode_alp) {
  process_trilogy_dma_headless(
      dma, static_cast<int>(jak3::BucketId::MAX_BUCKETS),
      static_cast<int>(jak3::BucketId::TEX_SPRITE),
      static_cast<int>(jak3::BucketId::PARTICLES), levels, frame_seq, pmode_alp,
      is_jak3_merc_bucket, jak3_bucket_level_hint);
}

int ueb_init(GfxGlobalSettings& /*settings*/) {
  lg::info("[UEBridge] Initializing headless 60Hz renderer pipeline");
  g_ue_bridge_state = std::make_unique<UEBridgeState>();
  if (!ue_bridge_init()) {
    lg::error("[UEBridge] Failed to initialize shared memory");
    return 1;
  }

  SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
  SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS4, "1");
  SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS5, "1");
  if (SDL_InitSubSystem(SDL_INIT_GAMEPAD | SDL_INIT_JOYSTICK)) {
    g_ue_bridge_state->sdl_init_ok = true;
    int gp_count = 0;
    if (SDL_JoystickID* ids = SDL_GetGamepads(&gp_count)) {
      lg::info("[UEBridge] SDL3 detected {} gamepad(s)", gp_count);
      if (gp_count > 0) {
        g_ue_bridge_state->sdl_gamepad = SDL_OpenGamepad(ids[0]);
        if (g_ue_bridge_state->sdl_gamepad) {
          const char* nm = SDL_GetGamepadName(g_ue_bridge_state->sdl_gamepad);
          lg::info("[UEBridge] Opened SDL3 gamepad: '{}'", nm ? nm : "Unknown");
        }
      }
      SDL_free(ids);
    }
  } else {
    lg::warn("[UEBridge] SDL3 gamepad init failed: {}", SDL_GetError());
  }
  return 0;
}

std::shared_ptr<GfxDisplay> ueb_make_display(int /*width*/,
                                             int /*height*/,
                                             const char* /*title*/,
                                             GfxGlobalSettings& /*settings*/,
                                             GameVersion /*version*/,
                                             bool is_main) {
  return std::make_shared<UEBridgeDisplay>(is_main);
}

void ueb_exit() {
  if (g_ue_bridge_state) {
    if (g_ue_bridge_state->sdl_gamepad) {
      SDL_CloseGamepad(g_ue_bridge_state->sdl_gamepad);
      g_ue_bridge_state->sdl_gamepad = nullptr;
    }
    if (g_ue_bridge_state->sdl_init_ok) {
      SDL_QuitSubSystem(SDL_INIT_GAMEPAD | SDL_INIT_JOYSTICK);
      g_ue_bridge_state->sdl_init_ok = false;
    }
  }
  ue_bridge_shutdown();
  g_ue_bridge_state.reset();
}

void poll_sdl3_gamepad() {
  if (!g_ue_bridge_state || !g_ue_bridge_state->sdl_init_ok) {
    return;
  }

  SDL_PumpEvents();
  SDL_UpdateGamepads();

  SDL_Gamepad* pad = g_ue_bridge_state->sdl_gamepad;
  if (pad && !SDL_GamepadConnected(pad)) {
    lg::info("[UEBridge] SDL3 gamepad disconnected");
    SDL_CloseGamepad(pad);
    pad = nullptr;
    g_ue_bridge_state->sdl_gamepad = nullptr;
  }

  if (!pad && (g_ue_bridge_state->frame_idx - g_ue_bridge_state->last_hotplug_probe_frame) >= 30) {
    g_ue_bridge_state->last_hotplug_probe_frame = g_ue_bridge_state->frame_idx;
    int gp_count = 0;
    if (SDL_JoystickID* ids = SDL_GetGamepads(&gp_count)) {
      if (gp_count > 0) {
        pad = SDL_OpenGamepad(ids[0]);
        if (pad) {
          const char* nm = SDL_GetGamepadName(pad);
          lg::info("[UEBridge] Opened SDL3 gamepad: '{}'", nm ? nm : "Unknown");
          g_ue_bridge_state->sdl_gamepad = pad;
        }
      }
      SDL_free(ids);
    }
  }

  if (!pad) {
    ue_bridge_update_sdl_pad(false, "", 0, 127, 127, 127, 127);
    return;
  }

  u16 btns = 0;
  if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_SOUTH))          btns |= JAK_BTN_CROSS;
  if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_EAST))           btns |= JAK_BTN_CIRCLE;
  if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_WEST))           btns |= JAK_BTN_SQUARE;
  if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_NORTH))          btns |= JAK_BTN_TRIANGLE;
  if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER))  btns |= JAK_BTN_L1;
  if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)) btns |= JAK_BTN_R1;
  if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_LEFT_STICK))     btns |= JAK_BTN_L3;
  if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_RIGHT_STICK))    btns |= JAK_BTN_R3;
  if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_START))          btns |= JAK_BTN_START;
  if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_BACK))           btns |= JAK_BTN_SELECT;
  if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_UP))        btns |= JAK_BTN_DUP;
  if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT))     btns |= JAK_BTN_DRIGHT;
  if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN))      btns |= JAK_BTN_DDOWN;
  if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_LEFT))      btns |= JAK_BTN_DLEFT;
  if (SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 8000)  btns |= JAK_BTN_L2;
  if (SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 8000) btns |= JAK_BTN_R2;

  auto map_stick = [](Sint16 v) -> u8 {
    if (std::abs(static_cast<int>(v)) < 3000) {
      return 127;
    }
    const float norm = static_cast<float>(v) / 32768.0f;
    return static_cast<u8>(std::clamp(static_cast<int>(std::lround(127.0f + norm * 127.0f)), 0, 255));
  };

  const u8 lx = map_stick(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX));
  const u8 ly = map_stick(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY));
  const u8 rx = map_stick(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTX));
  const u8 ry = map_stick(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTY));

  ue_bridge_update_sdl_pad(true, SDL_GetGamepadName(pad), btns, lx, ly, rx, ry);

  u8 rumble_low = 0, rumble_high = 0;
  ue_bridge_get_rumble(rumble_low, rumble_high);
  if (rumble_low > 0 || rumble_high > 0) {
    SDL_RumbleGamepad(pad, static_cast<Uint16>(rumble_low) * 257u,
                      static_cast<Uint16>(rumble_high) * 257u, 200);
  }
}

u32 ueb_vsync() {
  if (!g_ue_bridge_state) {
    return 0;
  }
  std::unique_lock<std::mutex> lock(g_ue_bridge_state->mtx);
  auto init_frame = g_ue_bridge_state->frame_idx_of_input_data;
  g_ue_bridge_state->sync_cv.wait(lock, [=] {
    return (MasterExit != RuntimeExitStatus::RUNNING) || g_ue_bridge_state->frame_idx > init_frame;
  });
  return static_cast<u32>(g_ue_bridge_state->frame_idx & 1);
}

u32 ueb_sync_path() {
  if (!g_ue_bridge_state) {
    return 0;
  }
  std::unique_lock<std::mutex> lock(g_ue_bridge_state->mtx);
  g_ue_bridge_state->last_engine_time = g_ue_bridge_state->engine_timer.getSeconds();
  if (!g_ue_bridge_state->has_data_to_render) {
    return 0;
  }
  g_ue_bridge_state->sync_cv.wait(lock, [=] {
    return (MasterExit != RuntimeExitStatus::RUNNING) || !g_ue_bridge_state->has_data_to_render;
  });
  return 0;
}

void ueb_send_chain(const void* data, u32 offset) {
  if (!g_ue_bridge_state) {
    return;
  }
  std::unique_lock<std::mutex> lock(g_ue_bridge_state->mtx);
  if (g_ue_bridge_state->has_data_to_render) {
    return;
  }
  g_ue_bridge_state->dma_copier.set_input_data(data, offset, false);
  g_ue_bridge_state->has_data_to_render = true;
  g_ue_bridge_state->dma_cv.notify_all();
}

void ueb_texture_upload_now(const u8* tpage, int mode, u32 s7_ptr) {
  record_tpage_upload(tpage, mode, s7_ptr);
}
void ueb_texture_relocate(u32 dst, u32 src, u32) {
  std::lock_guard<std::mutex> lk(g_tbp_mtx);
  if (dst < g_tbp_to_effect.size() && src < g_tbp_to_effect.size()) {
    g_tbp_to_effect[dst] = g_tbp_to_effect[src];
  }
}

void ueb_set_levels(const std::vector<std::string>& levels) {
  if (g_ue_bridge_state) {
    std::lock_guard<std::mutex> lock(g_ue_bridge_state->mtx);
    g_ue_bridge_state->active_levels = levels;
  }
}

void ueb_set_active_levels(const std::vector<std::string>& levels) {
  if (g_ue_bridge_state) {
    std::lock_guard<std::mutex> lock(g_ue_bridge_state->mtx);
    g_ue_bridge_state->active_levels = levels;
  }
}

void ueb_noop() {}
void ueb_noop_str(const std::string&) {}

void ueb_set_pmode_alp(float val) {
  if (g_ue_bridge_state) {
    std::lock_guard<std::mutex> lock(g_ue_bridge_state->mtx);
    g_ue_bridge_state->pmode_alp = val;
  }
}

}  // namespace

void ue_bridge_record_tpage_upload(const u8* tpage, int mode, u32 s7_ptr) {
  record_tpage_upload(tpage, mode, s7_ptr);
}

void ue_bridge_record_texture_relocate(u32 dst, u32 src) {
  std::lock_guard<std::mutex> lk(g_tbp_mtx);
  if (dst < g_tbp_to_effect.size() && src < g_tbp_to_effect.size()) {
    g_tbp_to_effect[dst] = g_tbp_to_effect[src];
  }
}

void ue_bridge_process_jak1_sprite_dma(DmaFollower dma_copy,
                                       u32 next_bucket,
                                       bool is_pre_sprite_tex,
                                       TexturePool* tex_pool) {
  process_jak1_sprite_dma_impl(dma_copy, next_bucket, is_pre_sprite_tex, tex_pool);
}

void UEBridgeDisplay::render() {
  if (!g_ue_bridge_state) {
    return;
  }

  poll_sdl3_gamepad();

  static bool s_was_paused = false;
  const bool is_paused = (g_ue_bridge_state->frame_idx > 0 && ue_bridge_is_sim_paused() &&
                          !ue_bridge_check_shutdown_requested());
  if (is_paused != s_was_paused) {
    s_was_paused = is_paused;
    if (g_game_version == GameVersion::Jak1) {
      if (is_paused) {
        jak1::PauseVAGStream();
      } else {
        jak1::UnpauseVAGStream();
      }
    } else if (g_game_version == GameVersion::Jak2) {
      if (is_paused) {
        jak2::PauseVagStreams();
      } else {
        jak2::UnPauseVagStreams();
      }
    } else if (g_game_version == GameVersion::Jak3) {
      if (is_paused) {
        jak3::PauseVagStreams(true);
      } else {
        jak3::UnPauseVagStreams(true);
      }
    }
  }
  if (is_paused) {
    ue_bridge_publish_paused_heartbeat();
    std::this_thread::sleep_for(std::chrono::milliseconds(16));
    return;
  }

  bool got_chain = false;
  u64 next_seq = 0;
  float pmode_alp = 1.f;
  std::vector<std::string> levels;
  const void* dma_data = nullptr;
  u32 dma_offset = 0;
  {
    std::unique_lock<std::mutex> lock(g_ue_bridge_state->mtx);
    got_chain = g_ue_bridge_state->dma_cv.wait_for(
        lock, std::chrono::milliseconds(40), [=] {
          return (MasterExit != RuntimeExitStatus::RUNNING) || g_ue_bridge_state->has_data_to_render;
        });
    if (got_chain && g_ue_bridge_state->has_data_to_render) {
      g_ue_bridge_state->frame_idx_of_input_data = g_ue_bridge_state->frame_idx;
      next_seq = g_ue_bridge_state->frame_idx + 1;
      pmode_alp = g_ue_bridge_state->pmode_alp;
      levels = g_ue_bridge_state->active_levels;
      dma_data = g_ue_bridge_state->dma_copier.get_last_input_data();
      dma_offset = g_ue_bridge_state->dma_copier.get_last_input_offset();
    } else {
      got_chain = false;
    }
  }

  if (got_chain) {
    DmaFollower dma(dma_data, dma_offset);
    if (g_game_version == GameVersion::Jak2) {
      process_jak2_dma_headless(dma, levels, next_seq, pmode_alp);
    } else if (g_game_version == GameVersion::Jak3) {
      process_jak3_dma_headless(dma, levels, next_seq, pmode_alp);
    } else {
      process_jak1_dma_headless(dma, levels, next_seq, pmode_alp);
    }
  }

  {
    std::unique_lock<std::mutex> lock(g_ue_bridge_state->mtx);
    g_ue_bridge_state->engine_timer.start();
    g_ue_bridge_state->has_data_to_render = false;
    g_ue_bridge_state->sync_cv.notify_all();
  }

  if (Gfx::g_global_settings.framelimiter) {
    double last_eng = 1. / 60.;
    {
      std::lock_guard<std::mutex> lock(g_ue_bridge_state->mtx);
      last_eng = g_ue_bridge_state->last_engine_time;
    }
    const float target_fps = ue_bridge_should_freeze_half_rate()
        ? (Gfx::g_global_settings.target_fps * 0.5f)
        : Gfx::g_global_settings.target_fps;
    g_ue_bridge_state->frame_limiter.run(
        target_fps, Gfx::g_global_settings.experimental_accurate_lag,
        Gfx::g_global_settings.sleep_in_frame_limiter, last_eng);
  }

  {
    std::unique_lock<std::mutex> lock(g_ue_bridge_state->mtx);
    g_ue_bridge_state->frame_idx++;
    g_ue_bridge_state->sync_cv.notify_all();
    if (ue_bridge_check_shutdown_requested()) {
      MasterExit = RuntimeExitStatus::EXIT;
      g_ue_bridge_state->sync_cv.notify_all();
    }
  }
}

static void ueb_send_movie_frame(std::shared_ptr<const VideoFrame>, u32) {}
static void ueb_discard_next_chain() {}

const GfxRendererModule gRendererUEBridge = {
    ueb_init,                // init
    ueb_make_display,        // make_display
    ueb_exit,                // exit
    ueb_vsync,               // vsync
    ueb_sync_path,           // sync_path
    ueb_send_chain,          // send_chain
    ueb_texture_upload_now,  // texture_upload_now
    ueb_texture_relocate,    // texture_relocate
    ueb_set_levels,          // set_levels
    ueb_set_active_levels,   // set_active_levels
    ueb_noop,                // force_reload_all
    ueb_noop_str,            // force_reload_level
    ueb_noop,                // force_reload_common
    ueb_set_pmode_alp,       // set_pmode_alp
    ueb_send_movie_frame,    // send_movie_frame
    ueb_discard_next_chain,  // discard_next_chain
    GfxPipeline::UEBridge,   // pipeline
    "UE5 SharedMemory"       // name
};
