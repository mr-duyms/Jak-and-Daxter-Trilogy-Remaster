#include "ue_bridge_shm.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "JakBridgeShared.h"

#include "third-party/SDL/include/SDL3/SDL.h"

#include "common/dma/dma_chain_read.h"
#include "common/dma/gs.h"
#include "common/goal_constants.h"
#include "common/log/log.h"
#include "common/symbols.h"
#include "common/util/FileUtil.h"

#include "game/graphics/opengl_renderer/sprite/sprite_common.h"
#include "game/kernel/common/kernel_types.h"
#include "game/kernel/common/kscheme.h"
#include "game/kernel/jak1/kscheme.h"
#include "game/kernel/jak2/kscheme.h"
#include "game/kernel/jak3/kscheme.h"
#include "game/kernel/jakx/kscheme.h"
#include "game/runtime.h"

namespace {

HANDLE g_shm_handle = nullptr;
HANDLE g_frame_event = nullptr;
HANDLE g_input_event = nullptr;
JakBridgeSharedMemory* g_shm = nullptr;

HANDLE g_overlay_shm_handle = nullptr;
JakBridgeOverlayShared* g_overlay_shm = nullptr;
uint64_t g_overlay_seq = 0;

HANDLE g_eyes_shm_handle = nullptr;
JakBridgeEyesShared* g_eyes_shm = nullptr;
uint64_t g_eyes_seq = 0;
uint64_t g_eyes_pending_mask = 0;

HANDLE g_cartex_shm_handle = nullptr;
JakBridgeCarTexShared* g_cartex_shm = nullptr;
std::mutex g_cartex_mtx;
std::unordered_map<std::string, uint32_t> g_cartex_slot_map;
std::unordered_set<std::string> g_cartex_logged;
uint32_t g_cartex_next_wrap = 0;

SDL_Gamepad* g_sdl_gamepad = nullptr;
bool g_sdl_init_ok = false;
u64 g_last_hotplug_probe_frame = 0;

uint32_t g_write_slot = 0;
bool g_in_frame = false;

std::mutex g_hint_mtx;
uint32_t g_hint_cells = 0;
uint32_t g_hint_orbs = 0;
uint32_t g_hint_flies = 0;
bool g_hint_cutscene = false;
uint8_t g_rumble_low = 0;
uint8_t g_rumble_high = 0;
std::string g_hint_levels[2];

bool g_sdl_connected = false;
u16 g_sdl_buttons = 0;
u8 g_sdl_lx = 127;
u8 g_sdl_ly = 127;
u8 g_sdl_rx = 127;
u8 g_sdl_ry = 127;
u8 g_sdl_l2_pressure = 0;
u8 g_sdl_r2_pressure = 0;
std::string g_sdl_name;
uint32_t g_last_cmd_seq = 0;
std::string g_pending_continue_warp;
bool g_deferred_tp_active = false;
float g_deferred_tp_xyz[3] = {0.0f, 0.0f, 0.0f};
int g_deferred_tp_frames = 0;

std::unordered_set<std::string> g_dumped_joint_models;
double g_qpc_inv_freq = 0.0;

float g_locked_tod_hour = -1.0f;  // <0: normal OpenGOAL cycle; >=0: time-locked at exact hour

// Zoomer-Physics Boat Mode & Cross-Game Trilogy Powers state
bool g_boat_zoomer_active = false;
bool g_boat_prev_active = false;
bool g_boat_near_player = false;
int g_boat_board_suppress_frames = 0;
float g_boat_yaw_rad = 0.0f;
float g_boat_roll_rad = 0.0f;
float g_boat_speed_mps = 0.0f;
float g_boat_vel_xz_mps[2] = {0.0f, 0.0f};
float g_boat_vel_y_mps = 0.0f;
bool g_boat_prev_cross = false;
u8 g_last_master_mode = JAK_MODE_GAME;
bool g_last_progress_active = false;

bool g_trilogy_dark_surge = false;
bool g_trilogy_light_glide = false;
bool g_trilogy_light_freeze = false;
bool g_overlay_capture_needed = false;
std::atomic<bool> g_movie_playing{false};

uint32_t fnv1a_32(const char* s) {
  uint32_t h = 2166136261u;
  while (*s) {
    h ^= static_cast<uint8_t>(*s++);
    h *= 16777619u;
  }
  return h;
}

JakMat4f mul_mat4_row_major(const JakMat4f& a, const JakMat4f& b) {
  JakMat4f out{};
  for (int r = 0; r < 4; ++r) {
    for (int c = 0; c < 4; ++c) {
      out.m[r][c] = a.m[r][0] * b.m[0][c] + a.m[r][1] * b.m[1][c] +
                    a.m[r][2] * b.m[2][c] + a.m[r][3] * b.m[3][c];
    }
  }
  return out;
}

inline bool ee_ptr_valid(u32 addr, u32 size = 4) {
  if (!g_ee_main_mem) {
    return false;
  }
  return addr >= 0x80000u && size <= EE_MAIN_MEM_SIZE && addr <= (EE_MAIN_MEM_SIZE - size);
}

template <typename T>
inline bool ee_read(u32 addr, T& out) {
  if (!ee_ptr_valid(addr, static_cast<u32>(sizeof(T)))) {
    return false;
  }
  memcpy(&out, g_ee_main_mem + addr, sizeof(T));
  return true;
}

inline bool ee_read_goal_string(u32 str_ptr, char* out_buf, size_t out_cap) {
  if (!out_buf || out_cap == 0) {
    return false;
  }
  out_buf[0] = '\0';
  if (!ee_ptr_valid(str_ptr, 8) || str_ptr == s7.offset) {
    return false;
  }
  u32 len = 0;
  if (!ee_read(str_ptr, len)) {
    return false;
  }
  if (len > 256 || !ee_ptr_valid(str_ptr + 4, len + 1)) {
    return false;
  }
  size_t copy_len = std::min<size_t>(len, out_cap - 1);
  memcpy(out_buf, g_ee_main_mem + str_ptr + 4, copy_len);
  out_buf[copy_len] = '\0';
  return true;
}

inline u32 goal_bone_stride() {
  return (g_game_version == GameVersion::Jak1) ? 96u : 80u;
}

inline uint8_t current_jak_game_id() {
  switch (g_game_version) {
    case GameVersion::Jak1: return JAK_GAME_JAK1;
    case GameVersion::Jak2: return JAK_GAME_JAK2;
    case GameVersion::Jak3: return JAK_GAME_JAK3;
    case GameVersion::JakX: return JAK_GAME_JAKX;
    default: return JAK_GAME_UNKNOWN;
  }
}

inline bool ee_read_sym_val(u32 sym_off, u32& out_val) {
  if (sym_off == 0) {
    return false;
  }
  const u32 val_addr = (g_game_version == GameVersion::Jak1) ? sym_off : (sym_off - 1u);
  return ee_read(val_addr, out_val);
}

inline bool ee_read_symbol_name(u32 sym_ptr, char* out_buf, size_t out_cap) {
  if (!out_buf || out_cap == 0) {
    return false;
  }
  out_buf[0] = '\0';
  if (!ee_ptr_valid(sym_ptr, 4) || sym_ptr == s7.offset) {
    return false;
  }
  if (g_game_version == GameVersion::Jak1) {
    u32 info_ptr = jak1::info(Ptr<jak1::Symbol>(sym_ptr)).offset;
    if (!ee_ptr_valid(info_ptr, sizeof(jak1::SymInfo))) {
      return false;
    }
    u32 str_ptr = 0;
    if (!ee_read(info_ptr + 4, str_ptr)) {
      return false;
    }
    return ee_read_goal_string(str_ptr, out_buf, out_cap);
  } else if (g_game_version == GameVersion::Jak2) {
    const u32 str_slot = sym_ptr + static_cast<u32>(jak2::SYM_TO_STRING_OFFSET);
    u32 str_ptr = 0;
    if (!ee_read(str_slot, str_ptr)) {
      return false;
    }
    return ee_read_goal_string(str_ptr, out_buf, out_cap);
  } else if (g_game_version == GameVersion::Jak3) {
    if (jak3::SymbolString.offset < 0x80000u) {
      return false;
    }
    const s64 str_slot_s =
        static_cast<s64>(jak3::SymbolString.offset) + (static_cast<s64>(sym_ptr) - static_cast<s64>(s7.offset));
    if (str_slot_s < 0x80000 || str_slot_s > static_cast<s64>(EE_MAIN_MEM_SIZE) - 4) {
      return false;
    }
    u32 str_ptr = 0;
    if (!ee_read(static_cast<u32>(str_slot_s), str_ptr)) {
      return false;
    }
    return ee_read_goal_string(str_ptr, out_buf, out_cap);
  } else if (g_game_version == GameVersion::JakX) {
    if (jakx::SymbolString.offset < 0x80000u) {
      return false;
    }
    const s64 str_slot_s =
        static_cast<s64>(jakx::SymbolString.offset) + (static_cast<s64>(sym_ptr) - static_cast<s64>(s7.offset));
    if (str_slot_s < 0x80000 || str_slot_s > static_cast<s64>(EE_MAIN_MEM_SIZE) - 4) {
      return false;
    }
    u32 str_ptr = 0;
    if (!ee_read(static_cast<u32>(str_slot_s), str_ptr)) {
      return false;
    }
    return ee_read_goal_string(str_ptr, out_buf, out_cap);
  }
  return false;
}

inline u32 ee_probe_fixed_symbol_readonly(u32 hash, const char* name) {
  const u32 fixed_start = s7.offset;
  const u32 fixed_end = fixed_start + static_cast<u32>(jak1_symbols::FIX_FIXED_SYM_END_OFFSET);
  char buf[260] = {};
  for (u32 i = fixed_start; i < fixed_end; i += 8) {
    const u32 info_ptr = jak1::info(Ptr<jak1::Symbol>(i)).offset;
    jak1::SymInfo sym_info{};
    if (!ee_read(info_ptr, sym_info)) {
      continue;
    }
    if (sym_info.hash == hash &&
        ee_read_goal_string(sym_info.str.offset, buf, sizeof(buf)) &&
        strcmp(buf, name) == 0) {
      return i;
    }
  }
  return 0;
}

inline u32 ee_probe_symbol_area_readonly(u32 hash,
                                         const char* name,
                                         u32 start,
                                         u32 end,
                                         bool& out_hit_empty) {
  out_hit_empty = false;
  if (start < 0x80000u || end > EE_MAIN_MEM_SIZE || start >= end) {
    return 0;
  }
  char buf[260] = {};
  for (u32 i = start; i < end; i += 8) {
    const u32 info_ptr = jak1::info(Ptr<jak1::Symbol>(i)).offset;
    jak1::SymInfo sym_info{};
    if (!ee_read(info_ptr, sym_info)) {
      return 0;
    }
    if (sym_info.hash == hash &&
        ee_read_goal_string(sym_info.str.offset, buf, sizeof(buf)) &&
        strcmp(buf, name) == 0) {
      return i;
    }
    if (sym_info.hash == 0) {
      out_hit_empty = true;
      return ee_probe_fixed_symbol_readonly(hash, name);
    }
  }
  return 0;
}

/*!
 * Thread-safe, lock-free read-only GOAL symbol lookup mirroring kscheme
 * without ever writing to kscheme's non-atomic globals. Supports Jak 1, Jak 2, and Jak 3.
 */
u32 ee_find_symbol_readonly(const char* name) {
  if (!name || !g_ee_main_mem || s7.offset < 0x80000u || SymbolTable2.offset < 0x80000u ||
      LastSymbol.offset <= s7.offset || LastSymbol.offset > EE_MAIN_MEM_SIZE) {
    return 0;
  }

  const u32 hash = crc32(reinterpret_cast<const u8*>(name), static_cast<s32>(strlen(name)));
  if (g_game_version == GameVersion::Jak2) {
    if (hash == EMPTY_HASH && strcmp(name, "_empty_") == 0) {
      return static_cast<u32>(static_cast<s64>(s7.offset) + jak2_symbols::S7_OFF_FIX_SYM_EMPTY_PAIR);
    }
    char buf[260] = {};
    auto scan_jak2 = [&](u32 start, u32 end, bool check_empty) -> u32 {
      if (start < 0x80000u || end > EE_MAIN_MEM_SIZE || start >= end) {
        return 0;
      }
      for (u32 i = start; i < end; i += 4) {
        u32 sym_hash = 0;
        u32 str_ptr = 0;
        if (!ee_read(i + static_cast<u32>(jak2::SYM_TO_HASH_OFFSET), sym_hash)) {
          break;
        }
        if (sym_hash == hash &&
            ee_read(i + static_cast<u32>(jak2::SYM_TO_STRING_OFFSET), str_ptr) &&
            ee_read_goal_string(str_ptr, buf, sizeof(buf)) &&
            strcmp(buf, name) == 0) {
          return i;
        }
        if (check_empty && sym_hash == 0) {
          break;
        }
      }
      return 0;
    };
    const s32 sh1 = static_cast<s32>(hash << 0x13);
    const s32 sh2 = sh1 >> 0x10;
    const u32 lower_end = (s7.offset > 0x10u) ? (s7.offset - 0x10u) : s7.offset;
    const u32 fixed_end = s7.offset + static_cast<u32>(jak2_symbols::FIX_FIXED_SYM_END_OFFSET);
    if (sh2 > 0) {
      if (u32 f = scan_jak2(static_cast<u32>(static_cast<s64>(s7.offset) + sh2), LastSymbol.offset, true)) return f;
      if (u32 f = scan_jak2(SymbolTable2.offset, lower_end, true)) return f;
    } else {
      if (u32 f = scan_jak2(static_cast<u32>(static_cast<s64>(s7.offset) + sh2), lower_end, true)) return f;
      if (u32 f = scan_jak2(fixed_end, LastSymbol.offset, true)) return f;
    }
    if (u32 f = scan_jak2(s7.offset, fixed_end, false)) return f;
    // Full table fallback (cached once per symbol)
    if (u32 f = scan_jak2(s7.offset, LastSymbol.offset, false)) return f;
    return scan_jak2(SymbolTable2.offset, lower_end, false);
  }

  if (g_game_version == GameVersion::Jak3 || g_game_version == GameVersion::JakX) {
    if (strcmp(name, "_empty_") == 0) {
      const s64 empty_off = (g_game_version == GameVersion::JakX)
                                ? jakx_symbols::S7_OFF_FIX_SYM_EMPTY_PAIR
                                : jak3_symbols::S7_OFF_FIX_SYM_EMPTY_PAIR;
      return static_cast<u32>(static_cast<s64>(s7.offset) + empty_off);
    }
    char buf[260] = {};
    auto scan_jak3x = [&](u32 start, u32 end) -> u32 {
      if (start < 0x80000u || end > EE_MAIN_MEM_SIZE || start >= end) {
        return 0;
      }
      for (u32 i = start; i < end; i += 4) {
        if (ee_read_symbol_name(i, buf, sizeof(buf)) && strcmp(buf, name) == 0) {
          return i;
        }
      }
      return 0;
    };
    if (u32 f = scan_jak3x(s7.offset, LastSymbol.offset)) {
      return f;
    }
    const u32 lower_end = (s7.offset > 0x10u) ? (s7.offset - 0x10u) : s7.offset;
    return scan_jak3x(SymbolTable2.offset, lower_end);
  }

  if (hash == EMPTY_HASH && strcmp(name, "_empty_") == 0) {
    return static_cast<u32>(static_cast<s64>(s7.offset) + jak1_symbols::FIX_SYM_EMPTY_PAIR);
  }

  const auto bits = jak1::bits_for_sym() - 1;
  const s32 sh1 = static_cast<s32>(hash << (0x20 - bits));
  const s32 sh2 = sh1 >> (0x20 - bits - 3);
  const u32 start = static_cast<u32>(static_cast<s64>(s7.offset) + sh2);
  const u32 lower_end = (s7.offset > 0x10u) ? (s7.offset - 0x10u) : s7.offset;
  const u32 fixed_wrap_start = s7.offset + static_cast<u32>(jak1_symbols::FIX_FIXED_SYM_END_OFFSET);

  bool hit_empty = false;
  if (sh2 > 0) {
    if (u32 found = ee_probe_symbol_area_readonly(hash, name, start, LastSymbol.offset, hit_empty)) {
      return found;
    }
    if (hit_empty) {
      return 0;
    }
    if (u32 found = ee_probe_symbol_area_readonly(hash, name, SymbolTable2.offset, lower_end, hit_empty)) {
      return found;
    }
    if (hit_empty) {
      return 0;
    }
    return ee_probe_fixed_symbol_readonly(hash, name);
  } else {
    if (u32 found = ee_probe_symbol_area_readonly(hash, name, start, lower_end, hit_empty)) {
      return found;
    }
    if (hit_empty) {
      return 0;
    }
    if (u32 found = ee_probe_symbol_area_readonly(hash, name, fixed_wrap_start, LastSymbol.offset, hit_empty)) {
      return found;
    }
    if (hit_empty) {
      return 0;
    }
    return ee_probe_fixed_symbol_readonly(hash, name);
  }
}

struct CachedGoalSyms {
  u32 cached_s7 = 0;
  u32 math_camera = 0;
  u32 tod = 0;
  u32 tod_proc = 0;
  u32 display = 0;
  u32 target = 0;
  u32 level = 0;
  u32 game_info = 0;
  u32 master_mode = 0;
  u32 progress_process = 0;
  u32 progress_save_info = 0;
  u32 camera = 0;
  u32 camera_combiner = 0;
  u32 hud_parts = 0;
  u32 display_sha = 0;
  u32 stdcon = 0;
  u32 stdcon0 = 0;
  u32 stdcon1 = 0;
  u32 bone_calc_list = 0;
  u32 entity_pool = 0;
  u32 draw_control_type = 0;
  u32 views = 0;
  u32 viewport_array = 0;
};
CachedGoalSyms g_sym_cache;

inline u32 resolve_cached_sym(u32& slot_ref, const char* name) {
  if (slot_ref == 0) {
    slot_ref = ee_find_symbol_readonly(name);
  }
  return slot_ref;
}

void write_tod_hour(float clamped_hour, bool write_clock) {
  const bool is_j1 = (g_game_version == GameVersion::Jak1);
  const bool is_j2 = (g_game_version == GameVersion::Jak2);
  const u32 tp_sym = resolve_cached_sym(
      g_sym_cache.tod_proc, is_j1 ? "*time-of-day-proc*" : "*time-of-day*");
  u32 ptr_addr = 0;
  u32 proc_ptr = 0;
  if (ee_read_sym_val(tp_sym, ptr_addr) && ptr_addr != s7.offset &&
      ee_ptr_valid(ptr_addr, 4) && ee_read(ptr_addr, proc_ptr) && proc_ptr != s7.offset &&
      ee_ptr_valid(proc_ptr, 180)) {
    const int32_t h = static_cast<int32_t>(clamped_hour);
    const float rem_m = (clamped_hour - static_cast<float>(h)) * 60.0f;
    const int32_t m = static_cast<int32_t>(rem_m);
    const int32_t s = static_cast<int32_t>((rem_m - static_cast<float>(m)) * 60.0f);
    const int32_t f = 0;
    const float ratio = 0.0f;
    memcpy(g_ee_main_mem + proc_ptr + 124, &h, sizeof(int32_t));
    memcpy(g_ee_main_mem + proc_ptr + 128, &m, sizeof(int32_t));
    memcpy(g_ee_main_mem + proc_ptr + 132, &s, sizeof(int32_t));
    if (is_j1) {
      memcpy(g_ee_main_mem + proc_ptr + 136, &f, sizeof(int32_t));
      memcpy(g_ee_main_mem + proc_ptr + 140, &clamped_hour, sizeof(float));
      memcpy(g_ee_main_mem + proc_ptr + 144, &ratio, sizeof(float));
    } else {
      memcpy(g_ee_main_mem + proc_ptr + 156, &f, sizeof(int32_t));
      memcpy(g_ee_main_mem + proc_ptr + 164, &clamped_hour, sizeof(float));
    }
  }
  if (!is_j1 && write_clock) {
    const u32 disp_sym = resolve_cached_sym(g_sym_cache.display, "*display*");
    u32 disp = 0;
    u32 bg_clk = 0;
    if (ee_read_sym_val(disp_sym, disp) && disp != s7.offset &&
        ee_ptr_valid(disp, 80) && ee_read(disp + 72, bg_clk) && bg_clk != s7.offset &&
        ee_ptr_valid(bg_clk, 32)) {
      int64_t fc = 0;
      if (ee_read(bg_clk + 20, fc)) {
        constexpr int64_t kDayTicks = 432000;
        constexpr double kHourTicks = 18000.0;
        const int64_t day_base = (fc / kDayTicks) * kDayTicks;
        const int64_t new_fc =
            day_base + static_cast<int64_t>(std::llround(static_cast<double>(clamped_hour) * kHourTicks));
        memcpy(g_ee_main_mem + bg_clk + 20, &new_fc, sizeof(int64_t));
      }
    }
  }
  const bool is_jx = (g_game_version == GameVersion::JakX);
  const u32 tod_time_off = is_j1 ? 2076u : (is_j2 ? 2044u : (is_jx ? 2524u : 2636u));
  const u32 tod_sym = resolve_cached_sym(g_sym_cache.tod, "*time-of-day-context*");
  u32 tod = 0;
  if (ee_read_sym_val(tod_sym, tod) && tod != s7.offset &&
      ee_ptr_valid(tod, tod_time_off + 8u)) {
    memcpy(g_ee_main_mem + tod + tod_time_off, &clamped_hour, sizeof(float));
  }
}

void apply_tod_state(float new_hour, bool lock_time, JakBridgeWorldState* out_world, const char* dbg_arg) {
  if (!lock_time) {
    g_locked_tod_hour = -1.0f;
    if (g_game_version == GameVersion::Jak1) {
      const u32 tp_sym = resolve_cached_sym(g_sym_cache.tod_proc, "*time-of-day-proc*");
      u32 ptr_addr = 0, proc_ptr = 0;
      if (ee_read_sym_val(tp_sym, ptr_addr) && ptr_addr != s7.offset &&
          ee_ptr_valid(ptr_addr, 4) && ee_read(ptr_addr, proc_ptr) && proc_ptr != s7.offset &&
          ee_ptr_valid(proc_ptr, 160)) {
        float ratio = 300.0f;
        memcpy(g_ee_main_mem + proc_ptr + 144, &ratio, sizeof(float));
      }
    }
  } else {
    g_locked_tod_hour = std::clamp(new_hour, 0.0f, 23.99f);
    write_tod_hour(g_locked_tod_hour, true);
    if (out_world) {
      out_world->time_of_day = g_locked_tod_hour;
    }
  }
  if (dbg_arg) {
    lg::info("[UEBridge] SetTimeOfDay game={} arg='{}' hr={:.2f} lock={}",
             static_cast<int>(g_game_version), dbg_arg, g_locked_tod_hour, lock_time ? 1 : 0);
  }
}

void reassert_locked_tod(JakBridgeWorldState* out_world) {
  if (g_locked_tod_hour < 0.0f) {
    return;
  }
  write_tod_hour(g_locked_tod_hour, g_game_version != GameVersion::Jak1);
  if (out_world) {
    out_world->time_of_day = g_locked_tod_hour;
  }
}

#pragma pack(push, 1)
struct GoalBoneCalc {
  u16 flags;                // +0
  u16 num_bones;            // +2
  u32 matrix_area;          // +4
  u32 joints;               // +8
  u32 bones;                // +12
  float ripple_scale;       // +16
  float ripple_y_scale;     // +20
  float ripple_norm_scale;  // +24
  u32 ripple_area;          // +28
  u32 next;                 // +32
};

struct MercVuLights {
  float dir0[3];
  u32 w0;
  float dir1[3];
  u32 w1;
  float dir2[3];
  u32 w2;
  float col0[4];
  float col1[4];
  float col2[4];
  float ambient[4];
};

struct PcMercFlags {
  u64 enable_mask;
  u64 ignore_alpha_mask;
  u8 effect_count;
  u8 bitflags;
};
#pragma pack(pop)

void maybe_dump_joint_hierarchy(const char* model_name, u32 joints_ptr, u16 num_bones) {
  if (!model_name || !model_name[0] || num_bones <= 1) {
    return;
  }
  if (g_dumped_joint_models.count(model_name)) {
    return;
  }
  u16 num_joints = num_bones - 1;
  if (!ee_ptr_valid(joints_ptr, static_cast<u32>(num_joints) * 80u)) {
    return;
  }

  g_dumped_joint_models.insert(model_name);

  try {
    const char* env_dump = std::getenv("JAK_JOINT_DUMP_DIR");
    std::filesystem::path dump_dir =
        (env_dump && env_dump[0]) ? std::filesystem::path(env_dump)
                                  : (std::filesystem::current_path() / "joint_dumps");
    std::filesystem::create_directories(dump_dir);
    std::filesystem::path out_path = dump_dir / (std::string(model_name) + ".json");
    std::ofstream ofs(out_path, std::ios::trunc);
    if (!ofs.is_open()) {
      return;
    }
    ofs << "{\n  \"model\": \"" << model_name << "\",\n  \"num_bones\": " << num_bones
        << ",\n  \"joints\": [\n";
    for (u16 j = 0; j < num_joints; j++) {
      // joint is a `basic` whose pointer points 4 bytes past the type tag
      u32 j_addr = joints_ptr + static_cast<u32>(j) * 80u;
      u32 name_ptr = 0;
      s32 number = 0;
      u32 parent_ptr = 0;
      ee_read(j_addr + 0, name_ptr);
      ee_read(j_addr + 4, number);
      ee_read(j_addr + 8, parent_ptr);
      char jname[128] = {};
      ee_read_goal_string(name_ptr, jname, sizeof(jname));
      int parent_joint_idx = -1;
      if (parent_ptr >= joints_ptr && parent_ptr < joints_ptr + static_cast<u32>(num_joints) * 80u &&
          ((parent_ptr - joints_ptr) % 80u) == 0) {
        parent_joint_idx = static_cast<int>((parent_ptr - joints_ptr) / 80u);
      }
      ofs << "    {\"bone_index\": " << (j + 1) << ", \"joint_index\": " << j
          << ", \"number\": " << number << ", \"parent_bone_index\": "
          << (parent_joint_idx >= 0 ? (parent_joint_idx + 1) : -1) << ", \"name\": \"" << jname
          << "\"}";
      if (j + 1 < num_joints) {
        ofs << ",";
      }
      ofs << "\n";
    }
    ofs << "  ]\n}\n";
  } catch (...) {
  }
}

bool find_bone_calc_for_matrix_area(u32 matrix_area_base, GoalBoneCalc& out_bc) {
  const u32 bone_stride = goal_bone_stride();

  // Pass 0: Walk *bone-calculation-list* directly (exact O(N) lookup for both normal and ripple water-anim actors)
  if (const u32 bcl_sym = resolve_cached_sym(g_sym_cache.bone_calc_list, "*bone-calculation-list*");
      bcl_sym != 0) {
    u32 list_ptr = 0;
    if (ee_read_sym_val(bcl_sym, list_ptr) && list_ptr != s7.offset && ee_ptr_valid(list_ptr, 8)) {
      u32 cur = 0;
      if (ee_read(list_ptr, cur)) {
        for (int step = 0;
             step < 512 && cur != 0 && cur != s7.offset && ee_ptr_valid(cur, sizeof(GoalBoneCalc));
             ++step) {
          GoalBoneCalc bc{};
          if (!ee_read(cur, bc)) {
            break;
          }
          if (bc.num_bones > 0 && bc.num_bones <= 128 &&
              ee_ptr_valid(bc.bones, static_cast<u32>(bc.num_bones) * bone_stride) &&
              (bc.matrix_area == matrix_area_base ||
               (bc.ripple_area != 0 && bc.ripple_area == matrix_area_base))) {
            out_bc = bc;
            return true;
          }
          cur = bc.next;
        }
      }
    }
  }

  // Pass 1: standard Merc2 actors store matrix_area right after the bone-calculation node
  for (u32 off = 48; off <= 512; off += 16) {
    if (matrix_area_base < 0x80000u + off) {
      continue;
    }
    const u32 cand = matrix_area_base - off;
    GoalBoneCalc bc{};
    if (!ee_read(cand, bc)) {
      continue;
    }
    if (bc.matrix_area == matrix_area_base && bc.num_bones > 0 && bc.num_bones <= 128 &&
        ee_ptr_valid(bc.bones, static_cast<u32>(bc.num_bones) * bone_stride)) {
      out_bc = bc;
      return true;
    }
  }

  // Pass 2: ripple actors (water-anim-*) point Merc2 DMA at bc.ripple_area (+num_bones*128 after matrix_area)
  constexpr int32_t kRippleOffsets[] = {-32, -16, 0, 16, 32};
  for (u32 nb = 1; nb <= 128; ++nb) {
    const u32 base_delta = nb * 128u + 80u;
    for (const int32_t rel : kRippleOffsets) {
      const u32 delta = static_cast<u32>(static_cast<int32_t>(base_delta) + rel);
      if (matrix_area_base < 0x80000u + delta) {
        continue;
      }
      const u32 cand = matrix_area_base - delta;
      GoalBoneCalc bc{};
      if (!ee_read(cand, bc)) {
        continue;
      }
      if ((bc.flags & 1u) != 0 && bc.num_bones == nb && bc.ripple_area == matrix_area_base &&
          ee_ptr_valid(bc.bones, nb * bone_stride)) {
        out_bc = bc;
        return true;
      }
    }
  }
  return false;
}

void ee_reset_tracking_spline(u32 spline_base, const float pos[4]) {
  if (!ee_ptr_valid(spline_base, 1636)) {
    return;
  }
  constexpr s32 kSplineEnd = -134250495;  // exact GOAL tracking-spline-method-10 sentinel
  const float zf = 0.0f;
  const s32 i0 = 0;
  const s32 i1 = 1;
  memcpy(g_ee_main_mem + spline_base + 0, pos, 16);             // point[0].position
  memcpy(g_ee_main_mem + spline_base + 36, &kSplineEnd, 4);     // point[0].next
  memcpy(g_ee_main_mem + spline_base + 1536, &zf, 4);           // summed-len
  memcpy(g_ee_main_mem + spline_base + 1540, &i1, 4);           // free-point
  memcpy(g_ee_main_mem + spline_base + 1544, &i0, 4);           // used-point
  memcpy(g_ee_main_mem + spline_base + 1548, &zf, 4);           // partial-point
  memcpy(g_ee_main_mem + spline_base + 1552, &i0, 4);           // end-point
  memcpy(g_ee_main_mem + spline_base + 1556, &kSplineEnd, 4);   // next-to-last-point
  memcpy(g_ee_main_mem + spline_base + 1560, &zf, 4);           // max-move
  memcpy(g_ee_main_mem + spline_base + 1564, &zf, 4);           // sample-len
  memcpy(g_ee_main_mem + spline_base + 1568, &i1, 4);           // used-count
  memcpy(g_ee_main_mem + spline_base + 1584, pos, 16);          // old-position
  for (s32 k = 1; k < 31; ++k) {
    const s32 nxt = k + 1;
    memcpy(g_ee_main_mem + spline_base + static_cast<u32>(k) * 48u + 36u, &nxt, 4);
  }
  memcpy(g_ee_main_mem + spline_base + 31u * 48u + 36u, &kSplineEnd, 4);
}

// Export Jak 1 foreground ripple actors (such as dark-eco-pool-*) that OpenGOAL's bones.gc
// routes exclusively through Generic2 (`pc-force-mercneric #t` when `ripple->query` is set),
// bypassing Merc2::init_pc and therefore never hitting ue_bridge_add_merc_actor.
void export_jak1_generic_ripple_actors(JakBridgeFrameSlot& slot, u32 lvl_grp) {
  if (g_game_version != GameVersion::Jak1 || !g_ee_main_mem ||
      slot.actor_count >= JAK_BRIDGE_MAX_ACTORS) {
    return;
  }

  const u32 ep_sym = resolve_cached_sym(g_sym_cache.entity_pool, "*entity-pool*");
  const u32 dc_sym = resolve_cached_sym(g_sym_cache.draw_control_type, "draw-control");
  if (ep_sym == 0 || dc_sym == 0) {
    return;
  }

  u32 entity_pool_ptr = 0;
  u32 draw_ctrl_type_ptr = 0;
  if (!ee_read_sym_val(ep_sym, entity_pool_ptr) ||
      !ee_read_sym_val(dc_sym, draw_ctrl_type_ptr) ||
      entity_pool_ptr == 0 || entity_pool_ptr == s7.offset ||
      draw_ctrl_type_ptr == 0 || draw_ctrl_type_ptr == s7.offset ||
      !ee_ptr_valid(entity_pool_ptr - 4u, 32)) {
    return;
  }

  std::unordered_set<u32> existing_ids;
  existing_ids.reserve(slot.actor_count + 16u);
  for (u32 i = 0; i < slot.actor_count && i < JAK_BRIDGE_MAX_ACTORS; ++i) {
    existing_ids.insert(slot.actors[i].actor_id);
  }

  u32 first_child_pp = 0;
  u32 first_child = 0;
  if (!ee_read(entity_pool_ptr + 16u, first_child_pp) ||
      first_child_pp == 0 || first_child_pp == s7.offset ||
      !ee_ptr_valid(first_child_pp, 4u) ||
      !ee_read(first_child_pp, first_child) ||
      first_child == 0 || first_child == s7.offset) {
    return;
  }

  std::vector<u32> stack;
  stack.reserve(256);
  stack.push_back(first_child);
  std::unordered_set<u32> visited;
  visited.reserve(512);

  while (!stack.empty() && visited.size() < 1024u && slot.actor_count < JAK_BRIDGE_MAX_ACTORS) {
    const u32 proc = stack.back();
    stack.pop_back();
    if (proc == 0 || proc == s7.offset || !ee_ptr_valid(proc - 4u, 32u) ||
        !visited.insert(proc).second) {
      continue;
    }

    // Recurse brother (+12) and child (+16) inside *entity-pool*
    u32 bro_pp = 0;
    u32 bro_proc = 0;
    if (ee_read(proc + 12u, bro_pp) && bro_pp != 0 && bro_pp != s7.offset &&
        ee_ptr_valid(bro_pp, 4u) && ee_read(bro_pp, bro_proc) &&
        bro_proc != 0 && bro_proc != s7.offset) {
      stack.push_back(bro_proc);
    }
    u32 child_pp = 0;
    u32 child_proc = 0;
    if (ee_read(proc + 16u, child_pp) && child_pp != 0 && child_pp != s7.offset &&
        ee_ptr_valid(child_pp, 4u) && ee_read(child_pp, child_proc) &&
        child_proc != 0 && child_proc != s7.offset) {
      stack.push_back(child_proc);
    }

    if (!ee_ptr_valid(proc, 124u)) {
      continue;
    }
    u32 draw_ptr = 0;
    if (!ee_read(proc + 116u, draw_ptr) || draw_ptr == 0 || draw_ptr == s7.offset ||
        !ee_ptr_valid(draw_ptr - 4u, 0xc0u)) {
      continue;
    }

    u32 draw_type = 0;
    u32 draw_owner = 0;
    if (!ee_read(draw_ptr - 4u, draw_type) || draw_type != draw_ctrl_type_ptr ||
        !ee_read(draw_ptr + 84u, draw_owner) || draw_owner != proc) {
      continue;
    }

    u8 status = 0;
    u8 data_format = 0;
    ee_read(draw_ptr + 0u, status);
    ee_read(draw_ptr + 2u, data_format);
    // Must be format 1 (merc), not hidden (bit 1), passed cull (`was-drawn` bit 3), and have bones (not skip-bones bit 5)
    if (data_format != 1u || (status & 0x02u) != 0u || (status & 0x08u) == 0u || (status & 0x20u) != 0u) {
      continue;
    }

    u32 ripple_ptr = 0;
    if (!ee_read(draw_ptr + 60u, ripple_ptr) || ripple_ptr == 0 || ripple_ptr == s7.offset ||
        !ee_ptr_valid(ripple_ptr, 36u)) {
      continue;
    }
    u32 ripple_query = 0;
    if (!ee_read(ripple_ptr + 32u, ripple_query) ||
        ripple_query == 0 || ripple_query == s7.offset) {
      continue;
    }

    u32 jgeo_ptr = 0;
    u32 mgeo_ptr = 0;
    u32 skel_ptr = 0;
    s8 cur_lod = 0;
    u8 level_index = 0;
    ee_read(draw_ptr + 8u, jgeo_ptr);
    ee_read(draw_ptr + 12u, mgeo_ptr);
    ee_read(draw_ptr + 20u, skel_ptr);
    ee_read(draw_ptr + 58u, cur_lod);
    ee_read(draw_ptr + 181u, level_index);

    if (jgeo_ptr == 0 || jgeo_ptr == s7.offset || !ee_ptr_valid(jgeo_ptr, 32u) ||
        mgeo_ptr == 0 || mgeo_ptr == s7.offset || !ee_ptr_valid(mgeo_ptr, 32u) ||
        skel_ptr == 0 || skel_ptr == s7.offset || !ee_ptr_valid(skel_ptr, 16u)) {
      continue;
    }

    const u32 bones_ptr = skel_ptr + 12u;
    if (existing_ids.count(bones_ptr) != 0) {
      continue;
    }

    const int lod_idx = std::clamp<int>(cur_lod, 0, 3);
    u32 geo_ptr = 0;
    ee_read(draw_ptr + 24u + static_cast<u32>(lod_idx) * 8u, geo_ptr);
    if (geo_ptr == 0 || geo_ptr == s7.offset || !ee_ptr_valid(geo_ptr, 24u)) {
      geo_ptr = mgeo_ptr;
    }

    u32 name_ptr = 0;
    char model_name[128] = {};
    if (!ee_read(geo_ptr + 4u, name_ptr) ||
        !ee_read_goal_string(name_ptr, model_name, sizeof(model_name)) ||
        model_name[0] == '\0') {
      continue;
    }

    s32 num_joints = 0;
    if (!ee_read(mgeo_ptr + 16u, num_joints)) {
      continue;
    }
    const s32 num_bones_s = num_joints + 3;
    if (num_bones_s < 1 || num_bones_s > 128) {
      continue;
    }
    const u16 count = static_cast<u16>(num_bones_s);

    u32 joints_ptr = 0;
    if (!ee_read(jgeo_ptr + 28u, joints_ptr) || joints_ptr == 0 || joints_ptr == s7.offset) {
      continue;
    }

    const u32 bone_stride = goal_bone_stride();
    if (!ee_ptr_valid(bones_ptr, static_cast<u32>(count) * bone_stride) ||
        slot.bone_pool_used + count > JAK_BRIDGE_MAX_BONES) {
      continue;
    }

    char level_name[32] = "common";
    if (lvl_grp != 0 && lvl_grp != s7.offset && level_index < 3u) {
      const u32 lvl_base = lvl_grp + 92u + static_cast<u32>(level_index) * 0xa30u;
      u32 name_sym = 0;
      char lvl_tmp[32] = {};
      if (ee_ptr_valid(lvl_base, 8u) && ee_read(lvl_base, name_sym) &&
          ee_read_symbol_name(name_sym, lvl_tmp, sizeof(lvl_tmp)) && lvl_tmp[0] != '\0') {
        strncpy(level_name, lvl_tmp, sizeof(level_name) - 1);
        level_name[sizeof(level_name) - 1] = '\0';
      }
    }

    JakBridgeActor& actor = slot.actors[slot.actor_count];
    memset(&actor, 0, sizeof(actor));
    actor.actor_id = bones_ptr;
    actor.eye_slot_left = 0xFFu;
    actor.eye_slot_right = 0xFFu;
    strncpy(actor.model_name, model_name, sizeof(actor.model_name) - 1);
    strncpy(actor.level_name, level_name, sizeof(actor.level_name) - 1);
    actor.model_hash = fnv1a_32(actor.model_name);
    actor.effect_enable_mask = ~0ull;
    actor.flags = JAK_ACTOR_USES_WATER | JAK_ACTOR_WORLD_BONES;
    actor.bone_offset = static_cast<uint16_t>(slot.bone_pool_used);
    actor.bone_count = count;

    bool all_skin_valid = (count > 0);
    for (u16 b = 0; b < count; b++) {
      JakMat4f& dst_bone = slot.bone_pool[slot.bone_pool_used + b];
      JakMat4f& dst_skin = slot.skin_pool[slot.bone_pool_used + b];
      memcpy(&dst_bone, g_ee_main_mem + bones_ptr + static_cast<u32>(b) * bone_stride, sizeof(JakMat4f));
      if (b == 0) {
        dst_skin = dst_bone;
      } else {
        const u32 bind_addr = joints_ptr + static_cast<u32>(b - 1u) * 80u + 12u;
        JakMat4f bind_pose{};
        if (ee_read(bind_addr, bind_pose)) {
          dst_skin = mul_mat4_row_major(bind_pose, dst_bone);
        } else {
          dst_skin = dst_bone;
          all_skin_valid = false;
        }
      }
    }
    slot.bone_pool_used += count;
    if (all_skin_valid) {
      actor.flags |= JAK_ACTOR_SKIN_MATS;
    }

    maybe_dump_joint_hierarchy(actor.model_name, joints_ptr, count);
    existing_ids.insert(bones_ptr);
    slot.actor_count++;

    static std::unordered_set<std::string> s_logged_generic_ripple;
    if (s_logged_generic_ripple.insert(actor.model_name).second) {
      lg::info("[UEBridge] Exported Generic2 ripple actor '{}' (level='{}', bones={}, id=0x{:x})",
               actor.model_name, actor.level_name, actor.bone_count, actor.actor_id);
    }
  }
}

void populate_ee_state(JakBridgeFrameSlot& slot, float pmode_alp, const u8 fog_rgba[4]) {
  slot.camera.pmode_alp = pmode_alp;
  if (fog_rgba) {
    memcpy(slot.camera.fog_rgba, fog_rgba, 4);
  }

  {
    std::lock_guard<std::mutex> lk(g_hint_mtx);
    slot.world.power_cells = g_hint_cells;
    slot.world.precursor_orbs = g_hint_orbs;
    slot.world.scout_flies = g_hint_flies;
    slot.world.rumble_low = g_rumble_low;
    slot.world.rumble_high = g_rumble_high;
    slot.camera.is_cutscene =
        (g_hint_cutscene || g_movie_playing.load(std::memory_order_relaxed)) ? 1u : 0u;
    slot.world.sdl_connected = g_sdl_connected ? 1u : 0u;
    slot.world.sdl_buttons = g_sdl_buttons;
    slot.world.sdl_left_x = g_sdl_lx;
    slot.world.sdl_left_y = g_sdl_ly;
    slot.world.sdl_right_x = g_sdl_rx;
    slot.world.sdl_right_y = g_sdl_ry;
    if (!g_sdl_name.empty()) {
      strncpy(slot.world.controller_name, g_sdl_name.c_str(), sizeof(slot.world.controller_name) - 1);
      slot.world.controller_name[sizeof(slot.world.controller_name) - 1] = '\0';
    }
  }
  const bool is_j1 = (g_game_version == GameVersion::Jak1);
  const bool is_j2 = (g_game_version == GameVersion::Jak2);
  const bool is_j3 = (g_game_version == GameVersion::Jak3);
  const bool is_jx = (g_game_version == GameVersion::JakX);
  slot.world.active_game_id = current_jak_game_id();
  slot.world.health_max = is_j1 ? 3.0f : (is_jx ? 100.0f : 8.0f);
  slot.world.progress_screen = -1;

  // Only inspect GOAL symbol table after kernel initialized symbols
  if (!g_ee_main_mem || s7.offset < 0x80000u || LastSymbol.offset <= s7.offset) {
    return;
  }

  if (g_sym_cache.cached_s7 != s7.offset) {
    g_sym_cache = {};
    g_sym_cache.cached_s7 = s7.offset;
  }

  // *math-camera* (basic: ptr points 4 bytes past type tag)
  // Jak X replaced *math-camera* and *target* globals with *views* (boxed array of view)
  // and *viewport-array* (structure holding viewport[0..2]).
  u32 jakx_view0 = 0;
  u32 mc = 0;
  if (is_jx) {
    if (const u32 vs_sym = resolve_cached_sym(g_sym_cache.views, "*views*"); vs_sym != 0) {
      u32 views_arr = 0;
      if (ee_read_sym_val(vs_sym, views_arr) && views_arr != s7.offset && ee_ptr_valid(views_arr, 20u)) {
        u32 v0 = 0;
        if (ee_read(views_arr + 12u, v0) && v0 != s7.offset && ee_ptr_valid(v0, 24u)) {
          jakx_view0 = v0;
          ee_read(v0 + 16u, mc);
        }
      }
    }
    if (mc == 0 || mc == s7.offset || !ee_ptr_valid(mc, 0x420)) {
      mc = 0;
      if (const u32 vp_sym = resolve_cached_sym(g_sym_cache.viewport_array, "*viewport-array*"); vp_sym != 0) {
        u32 vp_arr = 0;
        if (ee_read_sym_val(vp_sym, vp_arr) && vp_arr != s7.offset && ee_ptr_valid(vp_arr, 200u)) {
          // viewport-array is a structure: data[0] at +16, viewport::math-camera at +176 => +192
          ee_read(vp_arr + 192u, mc);
        }
      }
    }
  } else {
    if (const u32 sym_off = resolve_cached_sym(g_sym_cache.math_camera, "*math-camera*");
        sym_off != 0) {
      ee_read_sym_val(sym_off, mc);
    }
  }
  if (mc != 0 && mc != s7.offset && ee_ptr_valid(mc, 0x420)) {
    float d = 1024.f, f = 40960000.f, fov_goal = 11650.845f, xr = 0.5f, yr = 0.375f;
    float fog_s = 40960.f, fog_e = 819200.f;
    ee_read(mc + 0, d);
    ee_read(mc + 4, f);
    ee_read(mc + 8, fov_goal);
    ee_read(mc + 12, xr);
    ee_read(mc + 16, yr);
    ee_read(mc + 116, fog_s);
    ee_read(mc + 120, fog_e);
    ee_read(mc + 428, slot.camera.inv_camera_rot);
    ee_read(mc + (is_j1 ? 844u : 924u), slot.camera.pos);
    slot.camera.near_clip = d;
    slot.camera.far_clip = f;
    slot.camera.fov_deg = fov_goal * (360.0f / 65536.0f);
    slot.camera.x_ratio = xr;
    slot.camera.y_ratio = yr;
    slot.camera.fog_start = fog_s;
    slot.camera.fog_end = fog_e;
  }

  // Drain lock-free SPSC command ring buffer (falls back to legacy single-slot cmd_seq if untouched).
  u32 pending_cmd_type = 0;
  char pending_cmd_arg[64] = {};
  if (g_shm) {
    auto handle_cmd = [&](u32 ctype, const char* carg) {
      pending_cmd_type = ctype;
      strncpy(pending_cmd_arg, carg, sizeof(pending_cmd_arg) - 1);
      pending_cmd_arg[sizeof(pending_cmd_arg) - 1] = '\0';
      if (ctype == 5 && pending_cmd_arg[0] != '\0') {
        g_deferred_tp_active = false;
        std::lock_guard<std::mutex> lk(g_hint_mtx);
        g_pending_continue_warp = pending_cmd_arg;
      } else if (ctype == 6) {
        g_boat_prev_active = g_boat_zoomer_active;
        if (strncmp(pending_cmd_arg, "on", 2) == 0) g_boat_zoomer_active = true;
        else if (strncmp(pending_cmd_arg, "off", 3) == 0) g_boat_zoomer_active = false;
        else g_boat_zoomer_active = !g_boat_zoomer_active;
        g_boat_vel_xz_mps[0] = 0.0f;
        g_boat_vel_xz_mps[1] = 0.0f;
        g_boat_vel_y_mps = 0.0f;
        g_boat_speed_mps = 0.0f;
        g_boat_roll_rad = 0.0f;
        g_boat_prev_cross = false;
        g_boat_board_suppress_frames = 15;
        lg::info("[UEBridge] Zoomer-Physics Boat Mode -> {}", g_boat_zoomer_active ? "ON" : "OFF");
      } else if (ctype == 7) {
        if (strcmp(pending_cmd_arg, "dark:1") == 0) g_trilogy_dark_surge = true;
        else if (strcmp(pending_cmd_arg, "dark:0") == 0) g_trilogy_dark_surge = false;
        else if (strcmp(pending_cmd_arg, "glide:1") == 0) g_trilogy_light_glide = true;
        else if (strcmp(pending_cmd_arg, "glide:0") == 0) g_trilogy_light_glide = false;
        else if (strcmp(pending_cmd_arg, "freeze:1") == 0) g_trilogy_light_freeze = true;
        else if (strcmp(pending_cmd_arg, "freeze:0") == 0) g_trilogy_light_freeze = false;
        lg::info("[UEBridge] Trilogy Powers -> dark={} glide={} freeze={}",
                 g_trilogy_dark_surge ? 1 : 0, g_trilogy_light_glide ? 1 : 0, g_trilogy_light_freeze ? 1 : 0);
      } else if (ctype == 2) {
        if (strncmp(pending_cmd_arg, "auto", 4) == 0) {
          apply_tod_state(0.0f, false, &slot.world, pending_cmd_arg);
        } else {
          const float new_hour = std::strtof(pending_cmd_arg, nullptr);
          apply_tod_state(new_hour, true, &slot.world, pending_cmd_arg);
        }
      }
    };

    const uint32_t w_idx = g_shm->input.cmd_write_idx.load(std::memory_order_acquire);
    uint32_t r_idx = g_shm->input.cmd_read_idx.load(std::memory_order_relaxed);
    bool drained_ring = false;
    while (r_idx != w_idx) {
      drained_ring = true;
      const JakBridgeCmdEntry& entry = g_shm->input.cmd_queue[r_idx % JAK_BRIDGE_CMD_QUEUE_SIZE];
      char arg_copy[64] = {};
      memcpy(arg_copy, entry.cmd_arg, sizeof(arg_copy));
      arg_copy[sizeof(arg_copy) - 1] = '\0';
      handle_cmd(entry.cmd_type, arg_copy);
      r_idx += 1u;
    }
    if (drained_ring) {
      g_shm->input.cmd_read_idx.store(r_idx, std::memory_order_release);
      g_last_cmd_seq = g_shm->input.cmd_seq.load(std::memory_order_acquire);
    } else {
      const uint32_t cur_seq = g_shm->input.cmd_seq.load(std::memory_order_acquire);
      if (cur_seq != g_last_cmd_seq) {
        g_last_cmd_seq = cur_seq;
        char arg_copy[64] = {};
        memcpy(arg_copy, g_shm->input.cmd_arg, sizeof(arg_copy));
        arg_copy[sizeof(arg_copy) - 1] = '\0';
        handle_cmd(g_shm->input.cmd_type, arg_copy);
      }
    }
  }

  // *time-of-day-context* & *time-of-day-proc* / *time-of-day* persistence
  // (cmd_type == 2 was already applied inside handle_cmd during queue drain above)
  if (pending_cmd_type != 2 && g_locked_tod_hour >= 0.0f) {
    reassert_locked_tod(&slot.world);
  }
  const u32 tod_time_off = is_j1 ? 2076u : (is_j2 ? 2044u : (is_jx ? 2524u : 2636u));
  if (const u32 sym_off = resolve_cached_sym(g_sym_cache.tod, "*time-of-day-context*");
      sym_off != 0) {
    u32 tod = 0;
    if (ee_read_sym_val(sym_off, tod) && tod != s7.offset && ee_ptr_valid(tod, tod_time_off + 8u)) {
      if (g_locked_tod_hour >= 0.0f) {
        slot.world.time_of_day = g_locked_tod_hour;
      } else {
        ee_read(tod + tod_time_off, slot.world.time_of_day);
      }
    }
  }

  // *target* (basic: ptr points 4 bytes past type tag)
  const u32 tgt_state_off = is_j1 ? 52u : (is_jx ? 68u : 60u);
  const u32 tgt_root_off = is_j1 ? 108u : (is_jx ? 184u : 124u);
  const u32 tgt_fact_off = is_j1 ? 140u : (is_jx ? 212u : 156u);
  const u32 fact_hp_off = is_j1 ? 60u : 76u;
  bool did_teleport = false;
  float tp_x = 0.0f, tp_y = 0.0f, tp_z = 0.0f;
  bool boat_nearby_moving = false;
  g_boat_near_player = false;
  u32 jakx_target0 = 0;
  if (is_jx && jakx_view0 != 0) {
    ee_read(jakx_view0 + 12u, jakx_target0);
  }
  {
    u32 target = 0;
    if (is_jx) {
      target = jakx_target0;
    } else if (const u32 sym_off = resolve_cached_sym(g_sym_cache.target, "*target*"); sym_off != 0) {
      ee_read_sym_val(sym_off, target);
    }
    if (target != 0 && target != s7.offset && ee_ptr_valid(target, 0x244)) {
      char target_state_name[48] = {};
      u32 st_ptr = 0;
      if (ee_read(target + tgt_state_off, st_ptr) && st_ptr != s7.offset && ee_ptr_valid(st_ptr, 8)) {
        u32 st_sym = 0;
        if (ee_read(st_ptr + 0, st_sym) && st_sym != s7.offset) {
          ee_read_symbol_name(st_sym, target_state_name, sizeof(target_state_name));
        }
      }

      u32 root = 0;
      if (ee_read(target + tgt_root_off, root) && root != s7.offset && ee_ptr_valid(root, 0x50)) {
        float cur_pos[3] = {};
        ee_read(root + 12, cur_pos);

        if (is_j1) {
          // Check if player is riding/on fishermans-boat away from docked coords
          for (u32 ai = 0; ai < slot.actor_count && ai < JAK_BRIDGE_MAX_ACTORS; ++ai) {
            const auto& act = slot.actors[ai];
            if (strstr(act.model_name, "fishermans-boat") != nullptr &&
                (act.flags & JAK_ACTOR_WORLD_BONES) != 0 && act.bone_count > 3 &&
                static_cast<u32>(act.bone_offset) + 3u < slot.bone_pool_used) {
              const JakMat4f& bmat = slot.bone_pool[act.bone_offset + 3];
              const float dx = (bmat.m[3][0] - cur_pos[0]) / 4096.0f;
              const float dy = (bmat.m[3][1] - cur_pos[1]) / 4096.0f;
              const float dz = (bmat.m[3][2] - cur_pos[2]) / 4096.0f;
              if ((dx * dx + dz * dz) < (6.2f * 6.2f) && std::fabs(dy) < 5.0f) {
                g_boat_near_player = true;
              }
              if ((dx * dx + dz * dz) < (16.0f * 16.0f)) {
                const float bx_m = bmat.m[3][0] / 4096.0f;
                const float bz_m = bmat.m[3][2] / 4096.0f;
                const float dock_dx = bx_m - (-21.6f);
                const float dock_dz = bz_m - 104.0f;
                if ((dock_dx * dock_dx + dock_dz * dock_dz) > (12.0f * 12.0f) || g_hint_cutscene) {
                  boat_nearby_moving = true;
                }
              }
            }
          }
        }

        const bool in_locked_state =
            g_hint_cutscene || boat_nearby_moving ||
            (strstr(target_state_name, "clone-anim") != nullptr) ||
            (strstr(target_state_name, "grab") != nullptr) ||
            (strstr(target_state_name, "racer") != nullptr) ||
            (strstr(target_state_name, "flut") != nullptr);

        if (pending_cmd_type == 3) {
          float tx = 0.0f, ty = 0.0f, tz = 0.0f;
          if (sscanf(pending_cmd_arg, "%f,%f,%f", &tx, &ty, &tz) == 3) {
            if (in_locked_state && is_j1) {
              // Exit cutscene / boat / grabbed state cleanly first, then teleport
              g_deferred_tp_active = true;
              g_deferred_tp_xyz[0] = tx;
              g_deferred_tp_xyz[1] = ty;
              g_deferred_tp_xyz[2] = tz;
              g_deferred_tp_frames = 18;
              std::lock_guard<std::mutex> lk(g_hint_mtx);
              g_pending_continue_warp = "village1-hut";
              lg::info("[UEBridge] Teleport requested during locked state ('{}', cutscene={}, boat={}); resetting to village1-hut first.",
                       target_state_name, g_hint_cutscene ? 1 : 0, boat_nearby_moving ? 1 : 0);
            } else {
              float pos_goal[3] = {tx * 4096.0f, ty * 4096.0f, tz * 4096.0f};
              float vel_zero[3] = {0.0f, 0.0f, 0.0f};
              memcpy(g_ee_main_mem + root + 12, pos_goal, sizeof(pos_goal));
              memcpy(g_ee_main_mem + root + 60, vel_zero, sizeof(vel_zero));  // trsqv::transv
              did_teleport = true;
              tp_x = tx;
              tp_y = ty;
              tp_z = tz;
            }
          }
        } else if (g_deferred_tp_active) {
          if (g_deferred_tp_frames > 0) {
            g_deferred_tp_frames--;
          } else if (!in_locked_state) {
            tp_x = g_deferred_tp_xyz[0];
            tp_y = g_deferred_tp_xyz[1];
            tp_z = g_deferred_tp_xyz[2];
            float pos_goal[3] = {tp_x * 4096.0f, tp_y * 4096.0f, tp_z * 4096.0f};
            float vel_zero[3] = {0.0f, 0.0f, 0.0f};
            memcpy(g_ee_main_mem + root + 12, pos_goal, sizeof(pos_goal));
            memcpy(g_ee_main_mem + root + 60, vel_zero, sizeof(vel_zero));
            did_teleport = true;
            g_deferred_tp_active = false;
          }
        }

        // Handle Zoomer-Physics Boat Mode mount / dismount transitions cleanly
        if (g_boat_board_suppress_frames > 0) {
          g_boat_board_suppress_frames--;
        }
        if (is_j1 && pending_cmd_type == 6) {
          if (g_boat_zoomer_active && !g_boat_prev_active) {
            if (g_hint_cutscene || strstr(target_state_name, "clone-anim") != nullptr || boat_nearby_moving) {
              std::lock_guard<std::mutex> lk(g_hint_mtx);
              g_pending_continue_warp = (cur_pos[2] / 4096.0f > 420.0f) ? "misty-start" : "village1-hut";
            } else {
              const float fx = slot.camera.inv_camera_rot[2][0];
              const float fz = slot.camera.inv_camera_rot[2][2];
              if ((fx * fx + fz * fz) > 1e-4f) {
                g_boat_yaw_rad = std::atan2(fx, fz);
              }
            }
          } else if (!g_boat_zoomer_active && g_boat_prev_active) {
            float pos_m[3] = {cur_pos[0] / 4096.0f, cur_pos[1] / 4096.0f, cur_pos[2] / 4096.0f};
            const float sand_dx = pos_m[0] - (-21.6f);
            const float sand_dz = pos_m[2] - 104.0f;
            const float misty_dx = pos_m[0] - 12.2f;
            const float misty_dz = pos_m[2] - 714.0f;
            float hop_vel[3] = {0.0f, 6.5f * 4096.0f, 0.0f};
            if ((sand_dx * sand_dx + sand_dz * sand_dz) < (35.0f * 35.0f) ||
                (misty_dx * misty_dx + misty_dz * misty_dz) < (35.0f * 35.0f)) {
              pos_m[1] = std::max(pos_m[1] + 0.6f, 3.2f);
              hop_vel[1] = 2.0f * 4096.0f;
            } else {
              pos_m[1] += 1.6f;
            }
            float new_pos_goal[3] = {pos_m[0] * 4096.0f, pos_m[1] * 4096.0f, pos_m[2] * 4096.0f};
            memcpy(g_ee_main_mem + root + 12, new_pos_goal, sizeof(new_pos_goal));
            memcpy(g_ee_main_mem + root + 60, hop_vel, sizeof(hop_vel));
            memcpy(cur_pos, new_pos_goal, sizeof(cur_pos));
          }
          g_boat_prev_active = g_boat_zoomer_active;
        }

        // --- Zoomer-Physics Boat Mode (Jak 1: replaces rigid-body / spooled boat with responsive Zoomer hover dynamics) ---
        if (is_j1 && g_boat_zoomer_active && !g_hint_cutscene &&
            slot.world.master_mode == JAK_MODE_GAME && slot.world.progress_active == 0) {
          const bool ue_conn = (g_shm && (g_shm->input.flags & JAK_INPUT_UE_CONNECTED) != 0);
          u16 b_btns = (ue_conn ? g_shm->input.buttons : 0) | (g_sdl_connected ? g_sdl_buttons : 0);
          auto pick_ax = [](u8 a, u8 b) -> u8 {
            return (std::abs(static_cast<int>(a) - 127) >= std::abs(static_cast<int>(b) - 127)) ? a : b;
          };
          const u8 lx = pick_ax(ue_conn ? g_shm->input.left_x : 127, g_sdl_connected ? g_sdl_lx : 127);
          const u8 ly = pick_ax(ue_conn ? g_shm->input.left_y : 127, g_sdl_connected ? g_sdl_ly : 127);

          const float steer = std::clamp((static_cast<float>(lx) - 127.0f) / 127.0f, -1.0f, 1.0f);
          const float throttle = std::clamp(-(static_cast<float>(ly) - 127.0f) / 127.0f, -1.0f, 1.0f);
          const bool boost = ((b_btns & (JAK_BTN_R1 | JAK_BTN_L1)) != 0);
          const bool cross = (b_btns & JAK_BTN_CROSS) != 0;
          const float dt = 1.0f / 60.0f;

          g_boat_yaw_rad += steer * 2.25f * dt;
          const float max_spd = boost ? 38.0f : 26.0f;
          const float accel = boost ? 44.0f : 30.0f;
          const float dir_x = std::sin(g_boat_yaw_rad);
          const float dir_z = std::cos(g_boat_yaw_rad);

          // Zoomer-style thrust + strong lateral carve grip
          float v_fwd = g_boat_vel_xz_mps[0] * dir_x + g_boat_vel_xz_mps[1] * dir_z;
          float v_lat = g_boat_vel_xz_mps[0] * dir_z - g_boat_vel_xz_mps[1] * dir_x;
          v_fwd += throttle * accel * dt;
          v_fwd *= (std::fabs(throttle) > 0.05f ? 0.978f : 0.935f);
          v_lat *= 0.84f;
          g_boat_vel_xz_mps[0] = v_fwd * dir_x + v_lat * dir_z;
          g_boat_vel_xz_mps[1] = v_fwd * dir_z - v_lat * dir_x;

          const float spd = std::sqrt(g_boat_vel_xz_mps[0] * g_boat_vel_xz_mps[0] +
                                      g_boat_vel_xz_mps[1] * g_boat_vel_xz_mps[1]);
          if (spd > max_spd) {
            const float s = max_spd / spd;
            g_boat_vel_xz_mps[0] *= s;
            g_boat_vel_xz_mps[1] *= s;
            g_boat_speed_mps = max_spd;
          } else {
            g_boat_speed_mps = spd;
          }
          const float target_roll = steer * 0.28f * std::clamp(g_boat_speed_mps / 16.0f, 0.20f, 1.0f);
          g_boat_roll_rad += (target_roll - g_boat_roll_rad) * 0.18f;

          float pos_m[3] = {cur_pos[0] / 4096.0f, cur_pos[1] / 4096.0f, cur_pos[2] / 4096.0f};
          pos_m[0] += g_boat_vel_xz_mps[0] * dt;
          pos_m[2] += g_boat_vel_xz_mps[1] * dt;

          const float water_hover_y = 0.85f + 0.06f * std::sin(static_cast<float>(slot.frame_seq) * 0.08f);
          if (cross && !g_boat_prev_cross && pos_m[1] <= water_hover_y + 0.55f) {
            g_boat_vel_y_mps = 14.0f;
          }
          g_boat_prev_cross = cross;
          if (pos_m[1] > water_hover_y + 0.05f || g_boat_vel_y_mps > 0.0f) {
            g_boat_vel_y_mps -= 34.0f * dt;
            pos_m[1] += g_boat_vel_y_mps * dt;
            if (pos_m[1] <= water_hover_y) {
              pos_m[1] = water_hover_y;
              g_boat_vel_y_mps = 0.0f;
            }
          } else {
            pos_m[1] += (water_hover_y - pos_m[1]) * 0.28f;
            g_boat_vel_y_mps = 0.0f;
          }

          float new_pos_goal[3] = {pos_m[0] * 4096.0f, pos_m[1] * 4096.0f, pos_m[2] * 4096.0f};
          float new_vel_goal[3] = {g_boat_vel_xz_mps[0] * 4096.0f, g_boat_vel_y_mps * 4096.0f, g_boat_vel_xz_mps[1] * 4096.0f};
          const float half_yaw = g_boat_yaw_rad * 0.5f;
          float new_quat[4] = {0.0f, std::sin(half_yaw), 0.0f, std::cos(half_yaw)};
          memcpy(g_ee_main_mem + root + 12, new_pos_goal, sizeof(new_pos_goal));
          memcpy(g_ee_main_mem + root + 28, new_quat, sizeof(new_quat));
          memcpy(g_ee_main_mem + root + 108, new_quat, sizeof(new_quat));
          memcpy(g_ee_main_mem + root + 60, new_vel_goal, sizeof(new_vel_goal));
        } else {
          // --- Cross-Game Trilogy Powers (Jak 2 Dark Surge & Jak 3 Light Glide in earlier games) ---
          float vel_goal[3] = {};
          if (ee_read(root + 60, vel_goal)) {
            bool vel_changed = false;
            if (is_j1 && g_trilogy_dark_surge) {
              const float hv = std::sqrt(vel_goal[0] * vel_goal[0] + vel_goal[2] * vel_goal[2]);
              const float max_hv = 17.5f * 4096.0f;
              if (hv > 1.5f * 4096.0f && hv < max_hv) {
                vel_goal[0] *= 1.025f;
                vel_goal[2] *= 1.025f;
                vel_changed = true;
              }
            }
            if ((is_j1 || is_j2) && g_trilogy_light_glide) {
              const bool ue_conn = (g_shm && (g_shm->input.flags & JAK_INPUT_UE_CONNECTED) != 0);
              const u16 btns = (ue_conn ? g_shm->input.buttons : 0) | (g_sdl_connected ? g_sdl_buttons : 0);
              if ((btns & JAK_BTN_CROSS) != 0 && vel_goal[1] < (-2.2f * 4096.0f)) {
                vel_goal[1] = -2.2f * 4096.0f;
                vel_changed = true;
              }
            }
            if (vel_changed) {
              memcpy(g_ee_main_mem + root + 60, vel_goal, sizeof(vel_goal));
            }
          }
        }
        ee_read(root + 12, slot.world.jak_pos);
      }
      if (!is_jx) {
        u32 fact = 0;
        if (ee_read(target + tgt_fact_off, fact) && fact != s7.offset && ee_ptr_valid(fact, 0x8c)) {
          if (pending_cmd_type == 4) {
            float full_hp = is_j1 ? 3.0f : 8.0f;
            memcpy(g_ee_main_mem + fact + fact_hp_off, &full_hp, sizeof(float));
          }
          s32 eco_type = 0;
          float eco_level = 0.f;
          float health = 0.f;
          ee_read(fact + 36, eco_type);
          ee_read(fact + 40, eco_level);
          ee_read(fact + fact_hp_off, health);
          if (!is_j1) {
            float fmax = 8.0f;
            if (ee_read(fact + 80u, fmax) && std::isfinite(fmax) && fmax >= 1.0f && fmax <= 32.0f) {
              slot.world.health_max = fmax;
            }
          }
          slot.world.eco_type = (eco_type >= 0 && eco_type <= 5) ? static_cast<uint8_t>(eco_type) : 0;
          slot.world.eco_level = eco_level;
          slot.world.health = health;
        }
      }
    }
  }

  // Snap OpenGOAL *camera* & *camera-combiner* on Dev Teleport so camera immediately follows Jak
  if (did_teleport) {
    const float tgt_goal[4] = {tp_x * 4096.0f, (tp_y + 1.5f) * 4096.0f, tp_z * 4096.0f, 1.0f};
    const float cam_goal[4] = {tp_x * 4096.0f, (tp_y + 3.2f) * 4096.0f, (tp_z + 7.5f) * 4096.0f, 1.0f};
    const float view_flat[4] = {0.0f, 0.0f, 7.5f * 4096.0f, 1.0f};
    const float vel_zero[3] = {0.0f, 0.0f, 0.0f};
    u32 dbg_cm = 0;
    s32 dbg_slaves = 0;
    u32 dbg_cc = 0;

    if (const u32 cam_sym = resolve_cached_sym(g_sym_cache.camera, "*camera*");
        cam_sym != 0) {
      u32 cm = 0;
      if (ee_read_sym_val(cam_sym, cm) && cm != s7.offset && ee_ptr_valid(cm, 0x900)) {
        dbg_cm = cm;
        if (is_j1) {
          memcpy(g_ee_main_mem + cm + 508, tgt_goal, sizeof(tgt_goal));
          memcpy(g_ee_main_mem + cm + 524, tgt_goal, sizeof(tgt_goal));
          memcpy(g_ee_main_mem + cm + 556, tgt_goal, sizeof(tgt_goal));
          memcpy(g_ee_main_mem + cm + 572, tgt_goal, sizeof(tgt_goal));
          memcpy(g_ee_main_mem + cm + 588, tgt_goal, sizeof(tgt_goal));
          ee_reset_tracking_spline(cm + 652, tgt_goal);

          s32 num_slaves = 0;
          ee_read(cm + 112, num_slaves);
          num_slaves = std::clamp(num_slaves, 0, 2);
          dbg_slaves = num_slaves;
          for (s32 si = 0; si < num_slaves; ++si) {
            u32 slave_pp = 0;
            if (ee_read(cm + 116 + static_cast<u32>(si) * 4u, slave_pp) &&
                slave_pp != s7.offset && ee_ptr_valid(slave_pp, 4)) {
              u32 cs = 0;
              if (ee_read(slave_pp, cs) && cs != s7.offset && ee_ptr_valid(cs, 0x900)) {
                memcpy(g_ee_main_mem + cs + 108, cam_goal, sizeof(cam_goal));
                memcpy(g_ee_main_mem + cs + 268, tgt_goal, sizeof(tgt_goal));
                memcpy(g_ee_main_mem + cs + 444, view_flat, sizeof(view_flat));
                memcpy(g_ee_main_mem + cs + 476, cam_goal, sizeof(cam_goal));
                ee_reset_tracking_spline(cs + 492, cam_goal);
                memcpy(g_ee_main_mem + cs + 2204, vel_zero, sizeof(vel_zero));
                memcpy(g_ee_main_mem + cs + 2220, cam_goal, sizeof(cam_goal));
                s32 los_none = 0;
                memcpy(g_ee_main_mem + cs + 2240, &los_none, sizeof(los_none));
                memcpy(g_ee_main_mem + cs + 2252, cam_goal, sizeof(cam_goal));
                memcpy(g_ee_main_mem + cs + 2284, cam_goal, sizeof(cam_goal));
              }
            }
          }
        } else {
          memcpy(g_ee_main_mem + cm + 476, tgt_goal, sizeof(tgt_goal));
          memcpy(g_ee_main_mem + cm + 492, tgt_goal, sizeof(tgt_goal));
          memcpy(g_ee_main_mem + cm + 508, tgt_goal, sizeof(tgt_goal));
          memcpy(g_ee_main_mem + cm + 524, tgt_goal, sizeof(tgt_goal));
          memcpy(g_ee_main_mem + cm + 540, tgt_goal, sizeof(tgt_goal));
          ee_reset_tracking_spline(cm + 588, tgt_goal);

          u32 slave_pp = 0;
          if (ee_read(cm + 132, slave_pp) && slave_pp != s7.offset && ee_ptr_valid(slave_pp, 4)) {
            u32 cs = 0;
            if (ee_read(slave_pp, cs) && cs != s7.offset && ee_ptr_valid(cs, 0x980)) {
              dbg_slaves = 1;
              memcpy(g_ee_main_mem + cs + 124, cam_goal, sizeof(cam_goal));
              memcpy(g_ee_main_mem + cs + 204 + 80, tgt_goal, sizeof(tgt_goal));
              memcpy(g_ee_main_mem + cs + 524, view_flat, sizeof(view_flat));
              memcpy(g_ee_main_mem + cs + 556, cam_goal, sizeof(cam_goal));
              ee_reset_tracking_spline(cs + 572, cam_goal);
              memcpy(g_ee_main_mem + cs + 2316, vel_zero, sizeof(vel_zero));
            }
          }
        }
      }
    }

    if (const u32 comb_sym = resolve_cached_sym(g_sym_cache.camera_combiner, "*camera-combiner*");
        comb_sym != 0) {
      u32 cc = 0;
      if (ee_read_sym_val(comb_sym, cc) && cc != s7.offset && ee_ptr_valid(cc, 0x1e0)) {
        dbg_cc = cc;
        memcpy(g_ee_main_mem + cc + (is_j1 ? 108u : 124u), cam_goal, sizeof(cam_goal));
        if (is_j1) {
          float zero_f = 0.0f;
          memcpy(g_ee_main_mem + cc + 192, &zero_f, sizeof(zero_f));
          memcpy(g_ee_main_mem + cc + 348, tgt_goal, sizeof(tgt_goal));
        }
      }
    }
    lg::info("[UEBridge] Teleport ({:.2f},{:.2f},{:.2f}) cm=0x{:x} slaves={} cc=0x{:x}",
             tp_x, tp_y, tp_z, dbg_cm, dbg_slaves, dbg_cc);
  }

  // *level* (level-group is basic: ptr points 4 bytes past type tag)
  // Jak X level-group: level0 name at +548 (+544 from lvl_grp), level1 at +1988 (stride 0x5A0).
  // Slots 0..5 are world levels; slots 6..17 are car0..5 / driver0..5 (skip those so they never
  // pollute active_levels or unload world sublevels like L_menu2).
  const s32 max_lvl_slots = is_j1 ? 3 : (is_j2 ? 7 : (is_jx ? 6 : 11));
  const u32 lvl_base_off = is_j1 ? 92u : (is_j2 ? 252u : (is_jx ? 544u : 316u));
  const u32 lvl_stride = is_j1 ? 0xa30u : (is_j2 ? 0x1470u : (is_jx ? 0x5a0u : 0x1530u));
  u8 active_cnt = 0;
  u32 cached_lvl_grp = 0;
  if (const u32 sym_off = resolve_cached_sym(g_sym_cache.level, "*level*");
      sym_off != 0) {
    u32 lvl_grp = 0;
    if (ee_read_sym_val(sym_off, lvl_grp) && lvl_grp != s7.offset && ee_ptr_valid(lvl_grp, lvl_base_off + 32u)) {
      cached_lvl_grp = lvl_grp;
      s32 len = 0;
      ee_read(lvl_grp + 0, len);
      if (len <= 0 || len > max_lvl_slots) {
        len = max_lvl_slots;
      }
      if (is_jx && len > 6) {
        len = 6;
      }
      for (s32 i = 0; i < len && active_cnt < JAK_BRIDGE_MAX_LEVELS; i++) {
        u32 lvl_base = lvl_grp + lvl_base_off + static_cast<u32>(i) * lvl_stride;
        if (!ee_ptr_valid(lvl_base, 24)) {
          break;
        }
        u32 name_sym = 0;
        u32 status_sym = 0;
        ee_read(lvl_base + 0, name_sym);
        ee_read(lvl_base + 16, status_sym);
        char status_str[32] = {};
        if (ee_read_symbol_name(status_sym, status_str, sizeof(status_str)) &&
            strcmp(status_str, "active") == 0) {
          char lvl_name[32] = {};
          if (ee_read_symbol_name(name_sym, lvl_name, sizeof(lvl_name)) && lvl_name[0]) {
            strncpy(slot.world.active_levels[active_cnt], lvl_name, 15);
            slot.world.active_levels[active_cnt][15] = '\0';
            active_cnt++;
          }
        }
      }
    }
  }
  if (active_cnt == 0) {
    std::lock_guard<std::mutex> lk(g_hint_mtx);
    for (int i = 0; i < 2 && active_cnt < JAK_BRIDGE_MAX_LEVELS; i++) {
      if (!g_hint_levels[i].empty()) {
        strncpy(slot.world.active_levels[active_cnt], g_hint_levels[i].c_str(), 15);
        slot.world.active_levels[active_cnt][15] = '\0';
        active_cnt++;
      }
    }
  }
  slot.world.active_level_count = active_cnt;

  // Ensure index 0 is always Jak's actual current level (*target* -> current-level -> name)
  // Also read Dark Jak / Light Jak runtime state from *target* (focus-status + darkjak-interp).
  bool dark_jak_active = (!is_j1 && !is_jx && g_trilogy_dark_surge);
  bool light_jak_active = (is_j3 && (g_trilogy_light_glide || g_trilogy_light_freeze));
  float dark_jak_interp = dark_jak_active ? 1.0f : 0.0f;
  float light_jak_interp = light_jak_active ? 1.0f : 0.0f;
  const u32 tgt_curlvl_off = is_j1 ? 472u : (is_j2 ? 1948u : (is_jx ? 332u : 2108u));
  if (const u32 tgt_sym = resolve_cached_sym(g_sym_cache.target, "*target*");
      tgt_sym != 0) {
    u32 tgt = 0;
    if (ee_read_sym_val(tgt_sym, tgt) && tgt != s7.offset && ee_ptr_valid(tgt, tgt_curlvl_off + 8u)) {
      if (!is_j1 && !is_jx) {
        u32 focus_status = 0;
        if (ee_read(tgt + 196u, focus_status)) {
          if ((focus_status & (1u << 22)) != 0) {
            dark_jak_active = true;
          }
          if (is_j3 && (focus_status & (1u << 17)) != 0) {
            light_jak_active = true;
          }
        }
        float raw_dark_interp = 0.0f;
        const u32 dark_interp_off = is_j2 ? 236u : 2460u;
        if (ee_ptr_valid(tgt, dark_interp_off + 4u) && ee_read(tgt + dark_interp_off, raw_dark_interp) &&
            std::isfinite(raw_dark_interp)) {
          dark_jak_interp = std::clamp(raw_dark_interp, 0.0f, 1.0f);
        }
        if (dark_jak_active) {
          dark_jak_interp = std::max(dark_jak_interp, 1.0f);
        }
        if (light_jak_active) {
          light_jak_interp = 1.0f;
        }
      }
      u32 cur_lvl = 0;
      if (ee_read(tgt + tgt_curlvl_off, cur_lvl) && cur_lvl != 0 && cur_lvl != s7.offset &&
          ee_ptr_valid(cur_lvl, 24)) {
        u32 cur_name_sym = 0;
        char cur_lvl_name[32] = {};
        if (ee_read(cur_lvl + 0, cur_name_sym) &&
            ee_read_symbol_name(cur_name_sym, cur_lvl_name, sizeof(cur_lvl_name)) &&
            cur_lvl_name[0] && strcmp(cur_lvl_name, "none") != 0 && strcmp(cur_lvl_name, "#f") != 0) {
          auto strip_vis = [](const char* s, char* out, size_t cap) {
            strncpy(out, s, cap - 1);
            out[cap - 1] = '\0';
            if (char* v = strstr(out, "-vis")) {
              *v = '\0';
            }
          };
          char cur_base[32] = {};
          strip_vis(cur_lvl_name, cur_base, sizeof(cur_base));
          int match_idx = -1;
          for (u8 i = 0; i < active_cnt; ++i) {
            char act_base[32] = {};
            strip_vis(slot.world.active_levels[i], act_base, sizeof(act_base));
            if (strcmp(slot.world.active_levels[i], cur_lvl_name) == 0 ||
                strcmp(act_base, cur_base) == 0) {
              match_idx = static_cast<int>(i);
              break;
            }
          }
          if (match_idx > 0) {
            char tmp[16] = {};
            memcpy(tmp, slot.world.active_levels[0], 16);
            memcpy(slot.world.active_levels[0], slot.world.active_levels[match_idx], 16);
            memcpy(slot.world.active_levels[match_idx], tmp, 16);
          } else if (match_idx < 0) {
            if (active_cnt < JAK_BRIDGE_MAX_LEVELS) {
              if (active_cnt > 0) {
                memcpy(slot.world.active_levels[active_cnt], slot.world.active_levels[0], 16);
              }
              active_cnt++;
            }
            strncpy(slot.world.active_levels[0], cur_lvl_name, 15);
            slot.world.active_levels[0][15] = '\0';
            slot.world.active_level_count = active_cnt;
          }
        }
      }
    }
  }

  // *game-info* (basic: ptr points 4 bytes past type tag)
  bool story_complete = false;
  if (const u32 sym_off = resolve_cached_sym(g_sym_cache.game_info, "*game-info*");
      sym_off != 0) {
    u32 gi = 0;
    const u32 gi_req = is_j1 ? 0x80u : (is_j2 ? 0x100u : (is_jx ? 0x5b0u : 0x340u));
    if (ee_read_sym_val(sym_off, gi) && gi != s7.offset && ee_ptr_valid(gi, gi_req)) {
      if (is_jx) {
        u32 cont_ptr = 0;
        float hp = 100.0f;
        float hp_veh = 100.0f;
        ee_read(gi + 12u, cont_ptr);
        ee_read(gi + 1124u, hp);
        ee_read(gi + 1436u, hp_veh);
        if (std::isfinite(hp_veh) && hp_veh > 0.0f && hp_veh <= 1000.0f) {
          slot.world.health = hp_veh;
        } else if (std::isfinite(hp) && hp >= 0.0f && hp <= 1000.0f) {
          slot.world.health = hp;
        }
        if (cont_ptr != s7.offset && ee_ptr_valid(cont_ptr, 16)) {
          u32 cont_name_ptr = 0;
          ee_read(cont_ptr + 0, cont_name_ptr);
          ee_read_goal_string(cont_name_ptr, slot.world.current_continue, sizeof(slot.world.current_continue));
        }
      } else if (is_j1) {
        float life = 3.0f, life_max = 3.0f, money = 0.0f, buzzer = 0.0f, fuel = 0.0f;
        u32 task_perm_ptr = 0;
        u32 cont_ptr = 0;
        ee_read(gi + 8, life);
        ee_read(gi + 12, life_max);
        ee_read(gi + 16, money);
        if (pending_cmd_type == 4) {
          life = std::clamp(life_max, 3.0f, 10.0f);
          money += 100.0f;
          memcpy(g_ee_main_mem + gi + 8, &life, sizeof(float));
          memcpy(g_ee_main_mem + gi + 16, &money, sizeof(float));

          // Keep *hud-parts*->money value & target-value synced (Jak 1 only)
          if (const u32 hp_sym = resolve_cached_sym(g_sym_cache.hud_parts, "*hud-parts*");
              ee_ptr_valid(hp_sym, 4)) {
            u32 hud_parts_ptr = 0;
            if (ee_read(hp_sym, hud_parts_ptr) && hud_parts_ptr != s7.offset && ee_ptr_valid(hud_parts_ptr, 8)) {
              u32 money_pp = 0;
              if (ee_read(hud_parts_ptr + 4, money_pp) && money_pp != s7.offset && ee_ptr_valid(money_pp, 4)) {
                u32 hud_money = 0;
                if (ee_read(money_pp, hud_money) && hud_money != s7.offset && ee_ptr_valid(hud_money, 128)) {
                  const s32 money_int = static_cast<s32>(std::lround(money));
                  memcpy(g_ee_main_mem + hud_money + 108, &money_int, sizeof(s32));
                  memcpy(g_ee_main_mem + hud_money + 116, &money_int, sizeof(s32));
                }
              }
            }
          }
        }
        ee_read(gi + 88, buzzer);
        ee_read(gi + 92, fuel);
        ee_read(gi + 100, task_perm_ptr);
        ee_read(gi + 104, cont_ptr);
        if (task_perm_ptr != s7.offset && ee_ptr_valid(task_perm_ptr, 16)) {
          s32 perm_len = 0;
          constexpr u32 kJak1FinalBossMovies = 112u;
          constexpr u16 kRealCompleteBit = (1u << 8);
          if (ee_read(task_perm_ptr + 0, perm_len) &&
              perm_len > static_cast<s32>(kJak1FinalBossMovies) &&
              ee_ptr_valid(task_perm_ptr + 12u + kJak1FinalBossMovies * 16u, 16u)) {
            u16 status = 0;
            if (ee_read(task_perm_ptr + 12u + kJak1FinalBossMovies * 16u + 8u, status) &&
                (status & kRealCompleteBit) != 0) {
              story_complete = true;
            }
          }
        }
        if (life_max >= 1.0f && life_max <= 10.0f) {
          slot.world.health_max = life_max;
          if (slot.world.health <= 0.0f) {
            slot.world.health = std::max(0.0f, life);
          }
        }
        if (money >= 0.0f && money < 100000.0f) {
          slot.world.precursor_orbs = static_cast<uint32_t>(std::lround(money));
        }
        if (buzzer >= 0.0f && buzzer < 1000.0f) {
          slot.world.scout_flies = static_cast<uint32_t>(std::lround(buzzer));
        }
        if (fuel >= 0.0f && fuel < 1000.0f) {
          slot.world.power_cells = static_cast<uint32_t>(std::lround(fuel));
        }
        if (cont_ptr != s7.offset && ee_ptr_valid(cont_ptr, 16)) {
          u32 cont_name_ptr = 0;
          ee_read(cont_ptr + 0, cont_name_ptr);
          ee_read_goal_string(cont_name_ptr, slot.world.current_continue, sizeof(slot.world.current_continue));
        }
      } else {
        float gem = 0.0f, skill = 0.0f, dark_eco = 0.0f, light_eco = 0.0f, shield = 0.0f;
        s32 gun_type = 0;
        float ammo[4] = {};
        u32 cont_ptr = 0;
        const u32 dark_off = is_j2 ? 116u : 128u;
        const u32 gun_off = is_j2 ? 156u : 212u;
        const u32 ammo_off = is_j2 ? 160u : 216u;
        const u32 shield_off = is_j2 ? 176u : 232u;
        const u32 cont_off = is_j2 ? 236u : 392u;
        ee_read(gi + 96u, gem);
        ee_read(gi + 104u, skill);
        ee_read(gi + dark_off, dark_eco);
        if (is_j3) {
          ee_read(gi + 136u, light_eco);
          float pct = 0.0f;
          if (ee_read(gi + 800u, pct) && std::isfinite(pct) && pct >= 0.0f && pct <= 200.0f) {
            slot.world.completion_pct = pct;
          }
        }
        ee_read(gi + gun_off, gun_type);
        ee_read(gi + ammo_off, ammo);
        ee_read(gi + shield_off, shield);
        ee_read(gi + cont_off, cont_ptr);
        if (pending_cmd_type == 4) {
          skill += 100.0f;
          dark_eco = 100.0f;
          memcpy(g_ee_main_mem + gi + 104u, &skill, sizeof(float));
          memcpy(g_ee_main_mem + gi + dark_off, &dark_eco, sizeof(float));
          if (is_j3) {
            light_eco = 100.0f;
            memcpy(g_ee_main_mem + gi + 136u, &light_eco, sizeof(float));
          }
        }
        if (std::isfinite(gem) && gem >= 0.0f && gem < 100000.0f) {
          slot.world.skull_gems = static_cast<uint32_t>(std::lround(gem));
        }
        if (std::isfinite(skill) && skill >= 0.0f && skill < 100000.0f) {
          slot.world.precursor_orbs = static_cast<uint32_t>(std::lround(skill));
        }
        slot.world.dark_eco = std::isfinite(dark_eco) ? std::max(0.0f, dark_eco) : 0.0f;
        slot.world.light_eco = std::isfinite(light_eco) ? std::max(0.0f, light_eco) : 0.0f;
        slot.world.gun_type = static_cast<uint8_t>(std::clamp(gun_type, 0, 255));
        for (int k = 0; k < 4; ++k) {
          slot.world.gun_ammo[k] = (std::isfinite(ammo[k]) && ammo[k] >= 0.0f) ? ammo[k] : 0.0f;
        }
        slot.world.shield = std::isfinite(shield) ? std::max(0.0f, shield) : 0.0f;
        if (cont_ptr != s7.offset && ee_ptr_valid(cont_ptr, 16)) {
          u32 cont_name_ptr = 0;
          ee_read(cont_ptr + 0, cont_name_ptr);
          ee_read_goal_string(cont_name_ptr, slot.world.current_continue, sizeof(slot.world.current_continue));
        }
        if (is_j2) {
          u32 sub_task_ptr = 0;
          constexpr u32 kJak2NestBossResolution = 245u;
          constexpr u32 kGameTaskNodeInfoFlagsOff = 16u;
          if (ee_read(gi + 248u, sub_task_ptr) &&
              sub_task_ptr != s7.offset && ee_ptr_valid(sub_task_ptr, 16u)) {
            s32 arr_len = 0;
            if (ee_read(sub_task_ptr + 0, arr_len) &&
                arr_len > static_cast<s32>(kJak2NestBossResolution) &&
                ee_ptr_valid(sub_task_ptr + 12u + kJak2NestBossResolution * 4u, 4u)) {
              u32 node_ptr = 0;
              if (ee_read(sub_task_ptr + 12u + kJak2NestBossResolution * 4u, node_ptr) &&
                  node_ptr != s7.offset && ee_ptr_valid(node_ptr, 64u)) {
                u32 node_flags = 0;
                if (ee_read(node_ptr + kGameTaskNodeInfoFlagsOff, node_flags) &&
                    (node_flags & 1u) != 0) {
                  story_complete = true;
                }
              }
            }
          }
        }
      }
    }
  }

  uint32_t tflags = 0;
  if (is_j1 && g_boat_zoomer_active) tflags |= JAK_TRILOGY_FLAG_BOAT_ZOOMER;
  if (g_trilogy_dark_surge) tflags |= JAK_TRILOGY_FLAG_DARK_SURGE;
  if (g_trilogy_light_glide) tflags |= JAK_TRILOGY_FLAG_LIGHT_GLIDE;
  if (g_trilogy_light_freeze) tflags |= JAK_TRILOGY_FLAG_LIGHT_FREEZE;
  if (story_complete) tflags |= JAK_TRILOGY_FLAG_STORY_COMPLETE;
  if (dark_jak_active) tflags |= JAK_TRILOGY_FLAG_DARK_JAK;
  if (light_jak_active) tflags |= JAK_TRILOGY_FLAG_LIGHT_JAK;
  slot.world.active_trilogy_flags = tflags;
  slot.world.boat_yaw_rad = g_boat_yaw_rad;
  slot.world.boat_roll_rad = g_boat_roll_rad;
  slot.world.boat_speed_mps = g_boat_speed_mps;
  slot.world.dark_jak_morph_u8 = static_cast<uint8_t>(std::lround(std::clamp(dark_jak_interp, 0.0f, 1.0f) * 255.0f));
  slot.world.light_jak_morph_u8 = static_cast<uint8_t>(std::lround(std::clamp(light_jak_interp, 0.0f, 1.0f) * 255.0f));

  // Sync *display-sha* so OpenGOAL's build hash text (acf0c392) only displays in Dev Mode
  if (const u32 sha_sym = resolve_cached_sym(g_sym_cache.display_sha, "*display-sha*");
      ee_ptr_valid(sha_sym, 4)) {
    const u32 desired = ue_bridge_is_dev_mode() ? (s7.offset + 8u) : s7.offset;
    memcpy(g_ee_main_mem + sha_sym, &desired, sizeof(u32));
  }

  // Clear *stdcon0* and *stdcon1* when Dev Mode is off so early-boot or F9-toggled debug text vanishes
  if (!ue_bridge_is_dev_mode()) {
    for (u32* cached : {&g_sym_cache.stdcon0, &g_sym_cache.stdcon1}) {
      const char* name = (cached == &g_sym_cache.stdcon0) ? "*stdcon0*" : "*stdcon1*";
      if (const u32 sym = resolve_cached_sym(*cached, name); sym != 0) {
        u32 sptr = 0;
        if (ee_read_sym_val(sym, sptr) && sptr != 0 && sptr != s7.offset && ee_ptr_valid(sptr, 5)) {
          g_ee_main_mem[sptr + 4] = 0;
        }
      }
    }
  }

  // *master-mode* symbol ('game, 'pause, 'progress, 'menu, 'freeze)
  if (const u32 sym_off = resolve_cached_sym(g_sym_cache.master_mode, "*master-mode*");
      sym_off != 0) {
    u32 mode_sym = 0;
    if (ee_read_sym_val(sym_off, mode_sym) && mode_sym != s7.offset) {
      char mode_str[32] = {};
      if (ee_read_symbol_name(mode_sym, mode_str, sizeof(mode_str))) {
        if (strcmp(mode_str, "pause") == 0)         slot.world.master_mode = JAK_MODE_PAUSE;
        else if (strcmp(mode_str, "progress") == 0) slot.world.master_mode = JAK_MODE_PROGRESS;
        else if (strcmp(mode_str, "menu") == 0)     slot.world.master_mode = JAK_MODE_MENU;
        else if (strcmp(mode_str, "freeze") == 0)   slot.world.master_mode = JAK_MODE_FREEZE;
        else                                        slot.world.master_mode = JAK_MODE_GAME;
      }
    }
  }
  if (!is_j1) {
    bool prog_proc_open = false;
    if (const u32 psym = resolve_cached_sym(g_sym_cache.progress_process, "*progress-process*");
        ee_ptr_valid(psym, 4)) {
      u32 pp = 0;
      if (ee_read(psym, pp) && pp != s7.offset && ee_ptr_valid(pp, 4)) {
        u32 proc = 0;
        if (ee_read(pp, proc) && proc != s7.offset && ee_ptr_valid(proc, 16)) {
          prog_proc_open = true;
        }
      }
    }
    slot.world.progress_active =
        (slot.world.master_mode == JAK_MODE_PROGRESS || prog_proc_open) ? 1u : 0u;
    if (is_j1) {
    export_jak1_generic_ripple_actors(slot, cached_lvl_grp);
  }
    const bool has_title =
        (slot.world.active_level_count > 0 && strcmp(slot.world.active_levels[0], "title") == 0) ||
        (slot.world.active_level_count > 1 && strcmp(slot.world.active_levels[1], "title") == 0) ||
        (strstr(slot.world.current_continue, "title") != nullptr);
    const bool movie_active = g_movie_playing.load(std::memory_order_relaxed);
    const bool ov_always = (g_shm && (g_shm->input.flags & JAK_INPUT_OVERLAY_ALWAYS) != 0);
    g_overlay_capture_needed = is_jx || ov_always || movie_active ||
        (slot.world.progress_active != 0) || (slot.world.master_mode != JAK_MODE_GAME) ||
        (slot.camera.is_cutscene != 0) || has_title;
    g_last_master_mode = slot.world.master_mode;
    g_last_progress_active = (slot.world.progress_active != 0);
    return;
  }

  // *progress-process* is a (pointer progress) -> double dereference to get the `progress` basic
  if (const u32 sym_off = resolve_cached_sym(g_sym_cache.progress_process, "*progress-process*");
      ee_ptr_valid(sym_off, 4)) {
    u32 ppointer = 0;
    if (ee_read(sym_off, ppointer) && ppointer != s7.offset && ee_ptr_valid(ppointer, 4)) {
      u32 prog = 0;
      if (ee_read(ppointer, prog) && prog != s7.offset && ee_ptr_valid(prog, 0x100)) {
        s32 in_out_pos = 4096;
        s64 display_state = -1;
        s32 opt_idx = 0;
        float comp_pct = 0.0f;
        s32 lvl_idx = 0;
        s32 task_idx = 0;
        ee_read(prog + 120, in_out_pos);
        ee_read(prog + 124, display_state);
        ee_read(prog + 140, opt_idx);
        ee_read(prog + 148, comp_pct);
        ee_read(prog + 156, lvl_idx);
        ee_read(prog + 164, task_idx);
        slot.world.progress_screen = static_cast<int32_t>(display_state);
        slot.world.progress_option_idx = opt_idx;
        slot.world.progress_level_idx = lvl_idx;
        slot.world.progress_task_idx = task_idx;
        if (std::isfinite(comp_pct) && comp_pct >= 0.0f && comp_pct <= 200.0f) {
          slot.world.completion_pct = comp_pct;
        }
        slot.world.progress_active = (display_state >= 0 && in_out_pos < 4096) ? 1u : 0u;
      }
    }
  }

  // *progress-save-info* (mc-slot-info: 28-byte header + 4 inline mc-file-info of 68 bytes)
  if (const u32 sym_off = resolve_cached_sym(g_sym_cache.progress_save_info, "*progress-save-info*");
      ee_ptr_valid(sym_off, 4)) {
    u32 mc = 0;
    if (ee_read(sym_off, mc) && mc != s7.offset && ee_ptr_valid(mc, 28 + 4 * 68)) {
      for (int s = 0; s < 4; ++s) {
        const u32 fbase = mc + 28u + static_cast<u32>(s) * 68u;
        s32 present = 0, lvl_idx = 0;
        float cells = 0.0f, orbs = 0.0f, flies = 0.0f, comp = 0.0f;
        u8 minute = 0, hour = 0, day = 0, month = 0, year = 0;
        ee_read(fbase + 0, present);
        ee_read(fbase + 4, lvl_idx);
        ee_read(fbase + 8, cells);
        ee_read(fbase + 12, orbs);
        ee_read(fbase + 16, flies);
        ee_read(fbase + 20, comp);
        ee_read(fbase + 24, minute);
        ee_read(fbase + 25, hour);
        ee_read(fbase + 27, day);
        ee_read(fbase + 28, month);
        ee_read(fbase + 29, year);
        auto& dst = slot.world.save_slots[s];
        dst.present = (present != 0) ? 1u : 0u;
        dst.level_index = static_cast<uint16_t>(std::clamp(lvl_idx, 0, 255));
        dst.cells = std::isfinite(cells) ? cells : 0.0f;
        dst.orbs = std::isfinite(orbs) ? orbs : 0.0f;
        dst.flies = std::isfinite(flies) ? flies : 0.0f;
        dst.completion_pct = std::isfinite(comp) ? comp : 0.0f;
        dst.minute = minute;
        dst.hour = hour;
        dst.day = day;
        dst.month = month;
        dst.year = year;
      }
    }
  }
  if (is_j1) {
    export_jak1_generic_ripple_actors(slot, cached_lvl_grp);
  }
  const bool has_title =
      (slot.world.active_level_count > 0 && strcmp(slot.world.active_levels[0], "title") == 0) ||
      (slot.world.active_level_count > 1 && strcmp(slot.world.active_levels[1], "title") == 0) ||
      (strstr(slot.world.current_continue, "title") != nullptr);
  const bool ov_always = (g_shm && (g_shm->input.flags & JAK_INPUT_OVERLAY_ALWAYS) != 0);
  g_overlay_capture_needed = ov_always || (slot.world.progress_active != 0) ||
      (slot.world.master_mode != JAK_MODE_GAME) || (slot.camera.is_cutscene != 0) || has_title;
  g_last_master_mode = slot.world.master_mode;
  g_last_progress_active = (slot.world.progress_active != 0);
}

}  // namespace

bool ue_bridge_init() {
  if (g_shm) {
    return true;
  }

  LARGE_INTEGER freq{};
  QueryPerformanceFrequency(&freq);
  g_qpc_inv_freq = (freq.QuadPart > 0) ? (1.0 / static_cast<double>(freq.QuadPart)) : 0.0;

  g_shm_handle = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                    static_cast<DWORD>(sizeof(JakBridgeSharedMemory)),
                                    JAK_BRIDGE_SHM_NAME);
  if (!g_shm_handle) {
    lg::error("[UEBridge] CreateFileMappingW failed: {}", GetLastError());
    return false;
  }
  bool already_exists = (GetLastError() == ERROR_ALREADY_EXISTS);

  g_shm = static_cast<JakBridgeSharedMemory*>(
      MapViewOfFile(g_shm_handle, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(JakBridgeSharedMemory)));
  if (!g_shm) {
    lg::error("[UEBridge] MapViewOfFile failed: {}", GetLastError());
    CloseHandle(g_shm_handle);
    g_shm_handle = nullptr;
    return false;
  }

  g_frame_event = CreateEventW(nullptr, 0, 0, JAK_BRIDGE_EVENT_FRAME_READY);
  g_input_event = CreateEventW(nullptr, 0, 0, JAK_BRIDGE_EVENT_INPUT_UPD);

  if (!already_exists || g_shm->magic != JAK_BRIDGE_MAGIC ||
      g_shm->version != JAK_BRIDGE_VERSION) {
    memset(g_shm, 0, sizeof(JakBridgeSharedMemory));
    g_shm->magic = JAK_BRIDGE_MAGIC;
    g_shm->version = JAK_BRIDGE_VERSION;
    g_shm->published_slot.store(0, std::memory_order_relaxed);
    g_shm->ue_reading_slot.store(0xFFFFFFFFu, std::memory_order_relaxed);
    g_shm->input.left_x = 127;
    g_shm->input.left_y = 127;
    g_shm->input.right_x = 127;
    g_shm->input.right_y = 127;
  }

  g_shm->gk_pid = GetCurrentProcessId();
  g_shm->active_game_id = current_jak_game_id();
  g_shm->gk_ready = 0;

  // Map 2D OG Menu/Cutscene Overlay SHM
  if (!g_overlay_shm) {
    g_overlay_shm_handle = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                              static_cast<DWORD>(sizeof(JakBridgeOverlayShared)),
                                              JAK_BRIDGE_OVERLAY_SHM_NAME);
    if (g_overlay_shm_handle) {
      bool ov_exists = (GetLastError() == ERROR_ALREADY_EXISTS);
      g_overlay_shm = static_cast<JakBridgeOverlayShared*>(
          MapViewOfFile(g_overlay_shm_handle, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(JakBridgeOverlayShared)));
      if (g_overlay_shm && (!ov_exists || g_overlay_shm->magic != JAK_BRIDGE_MAGIC ||
                            g_overlay_shm->version != JAK_BRIDGE_VERSION)) {
        memset(g_overlay_shm, 0, sizeof(JakBridgeOverlayShared));
        g_overlay_shm->magic = JAK_BRIDGE_MAGIC;
        g_overlay_shm->version = JAK_BRIDGE_VERSION;
        g_overlay_shm->write_slot.store(0, std::memory_order_relaxed);
        g_overlay_shm->published_seq.store(0, std::memory_order_relaxed);
      }
    }
  }

  // Map Live Eye Atlas SHM
  if (!g_eyes_shm) {
    g_eyes_shm_handle = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                           static_cast<DWORD>(sizeof(JakBridgeEyesShared)),
                                           JAK_BRIDGE_EYES_SHM_NAME);
    if (g_eyes_shm_handle) {
      bool eye_exists = (GetLastError() == ERROR_ALREADY_EXISTS);
      g_eyes_shm = static_cast<JakBridgeEyesShared*>(
          MapViewOfFile(g_eyes_shm_handle, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(JakBridgeEyesShared)));
      if (g_eyes_shm && (!eye_exists || g_eyes_shm->magic != JAK_BRIDGE_MAGIC ||
                         g_eyes_shm->version != JAK_BRIDGE_VERSION)) {
        memset(g_eyes_shm, 0, sizeof(JakBridgeEyesShared));
        g_eyes_shm->magic = JAK_BRIDGE_MAGIC;
        g_eyes_shm->version = JAK_BRIDGE_VERSION;
        g_eyes_shm->seq.store(0, std::memory_order_relaxed);
        g_eyes_shm->valid_mask.store(0, std::memory_order_relaxed);
      } else if (g_eyes_shm) {
        g_eyes_shm->valid_mask.store(0, std::memory_order_release);
      }
    }
  }
  // Map Live Car Texture SHM (Jak X dynamic *-dest paint / wheels / damage)
  if (!g_cartex_shm) {
    g_cartex_shm_handle = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                             static_cast<DWORD>(sizeof(JakBridgeCarTexShared)),
                                             JAK_BRIDGE_CARTEX_SHM_NAME);
    if (g_cartex_shm_handle) {
      bool ct_exists = (GetLastError() == ERROR_ALREADY_EXISTS);
      g_cartex_shm = static_cast<JakBridgeCarTexShared*>(
          MapViewOfFile(g_cartex_shm_handle, FILE_MAP_ALL_ACCESS, 0, 0,
                        sizeof(JakBridgeCarTexShared)));
      if (g_cartex_shm && (!ct_exists || g_cartex_shm->magic != JAK_BRIDGE_MAGIC ||
                           g_cartex_shm->version != JAK_BRIDGE_VERSION)) {
        memset(g_cartex_shm, 0, sizeof(JakBridgeCarTexShared));
        g_cartex_shm->magic = JAK_BRIDGE_MAGIC;
        g_cartex_shm->version = JAK_BRIDGE_VERSION;
        g_cartex_shm->global_seq.store(0, std::memory_order_relaxed);
        g_cartex_shm->slot_count.store(0, std::memory_order_relaxed);
      }
    }
  }
  g_overlay_capture_needed = true;

  lg::info("[UEBridge] Shared memory ready ({} KB, overlay {} MB, pid={})",
           sizeof(JakBridgeSharedMemory) / 1024, sizeof(JakBridgeOverlayShared) / (1024 * 1024),
           g_shm->gk_pid);
  return true;
}

void ue_bridge_shutdown() {
  ue_bridge_shutdown_sdl_gamepad();
  if (g_cartex_shm) {
    UnmapViewOfFile(g_cartex_shm);
    g_cartex_shm = nullptr;
  }
  if (g_cartex_shm_handle) {
    CloseHandle(g_cartex_shm_handle);
    g_cartex_shm_handle = nullptr;
  }
  {
    std::lock_guard<std::mutex> lk(g_cartex_mtx);
    g_cartex_slot_map.clear();
    g_cartex_logged.clear();
    g_cartex_next_wrap = 0;
  }
  if (g_eyes_shm) {
    UnmapViewOfFile(g_eyes_shm);
    g_eyes_shm = nullptr;
  }
  if (g_eyes_shm_handle) {
    CloseHandle(g_eyes_shm_handle);
    g_eyes_shm_handle = nullptr;
  }
  if (g_overlay_shm) {
    UnmapViewOfFile(g_overlay_shm);
    g_overlay_shm = nullptr;
  }
  if (g_overlay_shm_handle) {
    CloseHandle(g_overlay_shm_handle);
    g_overlay_shm_handle = nullptr;
  }
  if (g_shm) {
    g_shm->gk_ready = 0;
    UnmapViewOfFile(g_shm);
    g_shm = nullptr;
  }
  if (g_frame_event) {
    CloseHandle(g_frame_event);
    g_frame_event = nullptr;
  }
  if (g_input_event) {
    CloseHandle(g_input_event);
    g_input_event = nullptr;
  }
  if (g_shm_handle) {
    CloseHandle(g_shm_handle);
    g_shm_handle = nullptr;
  }
}

void ue_bridge_begin_frame() {
  if (!g_shm) {
    return;
  }
  // Full seq_cst handshake prevents StoreLoad reordering against reader's claim of ue_reading_slot.
  uint32_t pub = g_shm->published_slot.load(std::memory_order_seq_cst);
  uint32_t read = g_shm->ue_reading_slot.load(std::memory_order_seq_cst);

  uint32_t w = 0;
  for (uint32_t i = 0; i < JAK_BRIDGE_RING_SLOTS; i++) {
    if (i != pub && i != read) {
      w = i;
      break;
    }
  }
  g_write_slot = w;
  JakBridgeFrameSlot& slot = g_shm->slots[g_write_slot];
  slot.actor_count = 0;
  slot.bone_pool_used = 0;
  slot.sprite_count = 0;
  g_eyes_pending_mask = 0;
  memset(&slot.camera, 0, sizeof(slot.camera));
  memset(&slot.world, 0, sizeof(slot.world));
  g_in_frame = true;
}

void ue_bridge_add_sprite(float x,
                          float y,
                          float z,
                          float sx,
                          float sy,
                          u8 r,
                          u8 g,
                          u8 b,
                          u8 a,
                          float rot_rad,
                          float qx,
                          float qy,
                          float qz,
                          u16 tex_id,
                          u8 blend_mode,
                          bool is_3d,
                          u32 sprite_flags) {
  if (!g_shm || !g_in_frame) {
    return;
  }
  JakBridgeFrameSlot& slot = g_shm->slots[g_write_slot];
  if (slot.sprite_count >= JAK_BRIDGE_MAX_SPRITES) {
    return;
  }
  JakBridgeSprite& sp = slot.sprites[slot.sprite_count++];
  sp.pos[0] = x;
  sp.pos[1] = y;
  sp.pos[2] = z;
  sp.pos[3] = sx;
  sp.rgba[0] = r;
  sp.rgba[1] = g;
  sp.rgba[2] = b;
  sp.rgba[3] = a;
  sp.size_y = sy;
  sp.rot_rad = rot_rad;
  sp.tex_id = tex_id;
  sp.blend_mode = blend_mode;
  sp.is_3d = is_3d ? 1u : 0u;
  sp.quat[0] = qx;
  sp.quat[1] = qy;
  sp.quat[2] = qz;
  sp.sprite_flags = sprite_flags;
}

bool ue_bridge_is_sim_paused() {
  if (!g_shm) {
    return false;
  }
  std::atomic_thread_fence(std::memory_order_acquire);
  return (g_shm->input.flags & JAK_INPUT_PAUSE_SIM) != 0;
}

void ue_bridge_publish_paused_heartbeat() {
  if (!g_shm || !g_shm->gk_ready) {
    return;
  }
  const uint32_t pub = g_shm->published_slot.load(std::memory_order_seq_cst);
  const uint32_t read = g_shm->ue_reading_slot.load(std::memory_order_seq_cst);
  if (pub >= JAK_BRIDGE_RING_SLOTS) {
    return;
  }
  uint32_t w = 0;
  for (uint32_t i = 0; i < JAK_BRIDGE_RING_SLOTS; i++) {
    if (i != pub && i != read) {
      w = i;
      break;
    }
  }
  const JakBridgeFrameSlot& src = g_shm->slots[pub];
  JakBridgeFrameSlot& dst = g_shm->slots[w];
  dst.frame_seq = src.frame_seq;
  LARGE_INTEGER now{};
  QueryPerformanceCounter(&now);
  dst.sim_time_sec = static_cast<double>(now.QuadPart) * g_qpc_inv_freq;
  dst.camera = src.camera;
  dst.world = src.world;
  bool applied_tod = false;
  const uint32_t w_idx = g_shm->input.cmd_write_idx.load(std::memory_order_acquire);
  uint32_t r_idx = g_shm->input.cmd_read_idx.load(std::memory_order_relaxed);
  while (r_idx != w_idx) {
    const JakBridgeCmdEntry& entry = g_shm->input.cmd_queue[r_idx % JAK_BRIDGE_CMD_QUEUE_SIZE];
    if (entry.cmd_type != 2) {
      break;  // Leave non-ToD commands queued for active sim tick
    }
    char arg[64] = {};
    memcpy(arg, entry.cmd_arg, sizeof(arg));
    arg[sizeof(arg) - 1] = '\0';
    if (strncmp(arg, "auto", 4) == 0) {
      apply_tod_state(0.0f, false, &dst.world, arg);
    } else {
      const float new_hour = std::strtof(arg, nullptr);
      apply_tod_state(new_hour, true, &dst.world, arg);
    }
    applied_tod = true;
    r_idx += 1u;
  }
  if (applied_tod) {
    g_shm->input.cmd_read_idx.store(r_idx, std::memory_order_release);
    g_last_cmd_seq = g_shm->input.cmd_seq.load(std::memory_order_acquire);
  } else {
    const uint32_t cur_seq = g_shm->input.cmd_seq.load(std::memory_order_acquire);
    if (cur_seq != g_last_cmd_seq && g_shm->input.cmd_type == 2) {
      g_last_cmd_seq = cur_seq;
      char arg[64] = {};
      memcpy(arg, g_shm->input.cmd_arg, sizeof(arg));
      arg[sizeof(arg) - 1] = '\0';
      if (strncmp(arg, "auto", 4) == 0) {
        apply_tod_state(0.0f, false, &dst.world, arg);
      } else {
        const float new_hour = std::strtof(arg, nullptr);
        apply_tod_state(new_hour, true, &dst.world, arg);
      }
      applied_tod = true;
    }
  }
  if (!applied_tod && g_locked_tod_hour >= 0.0f) {
    dst.world.time_of_day = g_locked_tod_hour;
  }
  dst.actor_count = src.actor_count;
  dst.bone_pool_used = src.bone_pool_used;
  dst.sprite_count = src.sprite_count;
  if (src.actor_count > 0) {
    const u32 n = std::min<u32>(src.actor_count, JAK_BRIDGE_MAX_ACTORS);
    memcpy(dst.actors, src.actors, n * sizeof(JakBridgeActor));
  }
  if (src.sprite_count > 0) {
    const u32 n = std::min<u32>(src.sprite_count, JAK_BRIDGE_MAX_SPRITES);
    memcpy(dst.sprites, src.sprites, n * sizeof(JakBridgeSprite));
  }
  if (src.bone_pool_used > 0) {
    const u32 n = std::min<u32>(src.bone_pool_used, JAK_BRIDGE_MAX_BONES);
    memcpy(dst.bone_pool, src.bone_pool, n * sizeof(JakMat4f));
    memcpy(dst.skin_pool, src.skin_pool, n * sizeof(JakMat4f));
  }

  populate_ee_state(dst, src.camera.pmode_alp, src.camera.fog_rgba);

  g_shm->published_slot.store(w, std::memory_order_seq_cst);
  if (g_frame_event) {
    SetEvent(g_frame_event);
  }
}

bool ue_bridge_add_merc_actor(const DmaTransfer& setup, const char* level_name) {
  if (!g_shm || !g_in_frame || !setup.data || setup.size_bytes < 128) {
    return false;
  }
  JakBridgeFrameSlot& slot = g_shm->slots[g_write_slot];
  if (slot.actor_count >= JAK_BRIDGE_MAX_ACTORS) {
    return false;
  }

  const u8* p = setup.data;
  const u8* p_end = setup.data + setup.size_bytes;

  char model_name[128] = {};
  memcpy(model_name, p, 127);
  model_name[127] = '\0';
  p += 128;
  if (p + sizeof(MercVuLights) + 16 + 128 > p_end) {
    return false;
  }

  p += sizeof(MercVuLights);

  u64 uses_water = 0;
  if (g_game_version == GameVersion::Jak1) {
    memcpy(&uses_water, p, 8);
    p += 16;
  }

  const u8* matrix_slot_str = p;
  const u32* matrix_array = reinterpret_cast<const u32*>(p + 128);
  int num_slot_entries = 0;
  bool have_first_slot = false;
  u8 first_slot_idx = 0;
  u32 first_matrix_addr = 0;
  for (int i = 0; i < 128; i++) {
    if (matrix_slot_str[i] == 0xff) {
      break;
    }
    if (!have_first_slot && (p + 128 + i * 16 + 4 <= p_end)) {
      first_slot_idx = matrix_slot_str[i];
      memcpy(&first_matrix_addr, &matrix_array[i * 4], 4);
      have_first_slot = true;
    }
    num_slot_entries++;
  }
  p += 128 + 16 * num_slot_entries;

  u64 enable_mask = ~0ull;
  u32 blerc_count = 0;
  float blerc_weights[JAK_BRIDGE_MAX_BLERC] = {};
  u8 fade[4] = {0, 0, 0, 0};
  bool uses_blerc = false;
  bool has_fade = false;

  if (p + 32 <= p_end) {
    PcMercFlags flags{};
    memcpy(&flags, p, sizeof(PcMercFlags));
    enable_mask = flags.enable_mask;
    uses_blerc = (flags.bitflags & 4) != 0;
    p += 32;

    if (uses_blerc && p + JAK_BRIDGE_MAX_BLERC * sizeof(float) <= p_end) {
      memcpy(blerc_weights, p, JAK_BRIDGE_MAX_BLERC * sizeof(float));
      blerc_count = JAK_BRIDGE_MAX_BLERC;
      p += JAK_BRIDGE_MAX_BLERC * sizeof(float);
    }

    if (flags.effect_count > 0 && p + 4 <= p_end) {
      memcpy(fade, p, 4);
      has_fade = (fade[0] | fade[1] | fade[2] | fade[3]) != 0;
    }
  }

  JakBridgeActor& actor = slot.actors[slot.actor_count];
  memset(&actor, 0, sizeof(actor));
  actor.eye_slot_left = 0xFFu;
  actor.eye_slot_right = 0xFFu;
  strncpy(actor.model_name, model_name, sizeof(actor.model_name) - 1);
  if (level_name && level_name[0]) {
    strncpy(actor.level_name, level_name, sizeof(actor.level_name) - 1);
  }
  actor.model_hash = fnv1a_32(actor.model_name);
  actor.effect_enable_mask = enable_mask;
  memcpy(actor.fade, fade, 4);
  if (uses_water) {
    actor.flags |= JAK_ACTOR_USES_WATER;
  }
  if (has_fade) {
    actor.flags |= JAK_ACTOR_ENVMAP;
  }
  if (uses_blerc) {
    actor.flags |= JAK_ACTOR_HAS_BLERC;
    actor.blerc_count = blerc_count;
    memcpy(actor.blerc_weights, blerc_weights, sizeof(blerc_weights));
  }

  GoalBoneCalc bc{};
  bool found_bc = false;
  u32 matrix_area_base = 0;
  if (have_first_slot && first_matrix_addr >= 128u * first_slot_idx) {
    matrix_area_base = first_matrix_addr - 128u * first_slot_idx;
    found_bc = find_bone_calc_for_matrix_area(matrix_area_base, bc);
  }
  if (strstr(actor.model_name, "water-anim") != nullptr) {
    static int s_water_anim_logs = 0;
    if (s_water_anim_logs < 20) {
      s_water_anim_logs++;
      lg::info("[UEBridge] water-anim '{}' found_bc={} slot={} first_mat=0x{:x} base=0x{:x} nb={} flags=0x{:x} mat=0x{:x} rip=0x{:x}",
               actor.model_name, found_bc, first_slot_idx, first_matrix_addr, matrix_area_base,
               bc.num_bones, bc.flags, bc.matrix_area, bc.ripple_area);
    }
  }

  if (found_bc) {
    actor.actor_id = bc.bones;
    if (bc.flags & 2) {
      actor.flags |= JAK_ACTOR_HUD_SPACE;
    }

    u16 count = bc.num_bones;
    const u32 bone_stride = goal_bone_stride();
    if (slot.bone_pool_used + count <= JAK_BRIDGE_MAX_BONES) {
      actor.bone_offset = static_cast<uint16_t>(slot.bone_pool_used);
      actor.bone_count = count;
      bool all_skin_valid = (count > 0);
      for (u16 b = 0; b < count; b++) {
        JakMat4f& dst_bone = slot.bone_pool[slot.bone_pool_used + b];
        JakMat4f& dst_skin = slot.skin_pool[slot.bone_pool_used + b];
        memcpy(&dst_bone, g_ee_main_mem + bc.bones + static_cast<u32>(b) * bone_stride, sizeof(JakMat4f));
        if (b == 0) {
          dst_skin = dst_bone;
        } else {
          const u32 bind_addr = bc.joints + static_cast<u32>(b - 1u) * 80u + 12u;
          JakMat4f bind_pose{};
          if (ee_read(bind_addr, bind_pose)) {
            dst_skin = mul_mat4_row_major(bind_pose, dst_bone);
          } else {
            dst_skin = dst_bone;
            all_skin_valid = false;
          }
        }
      }
      slot.bone_pool_used += count;
      actor.flags |= JAK_ACTOR_WORLD_BONES;
      if (all_skin_valid) {
        actor.flags |= JAK_ACTOR_SKIN_MATS;
      }
    }

    maybe_dump_joint_hierarchy(actor.model_name, bc.joints, bc.num_bones);
  } else {
    actor.actor_id = setup.data_offset;
  }

  const bool in_menu_or_title =
      (slot.world.progress_active != 0) ||
      (slot.world.master_mode != JAK_MODE_GAME) ||
      (strstr(slot.world.current_continue, "title") != nullptr);

  const bool is_hud_or_menu =
      ((actor.flags & JAK_ACTOR_HUD_SPACE) != 0) ||
      (strstr(actor.model_name, "logo") != nullptr &&
       !(g_game_version == GameVersion::JakX && strcmp(actor.model_name, "jakxlogo") == 0)) ||
      (strncmp(actor.model_name, "ndi", 3) == 0) ||
      (strncmp(actor.model_name, "progress", 8) == 0) ||
      (strncmp(actor.model_name, "hud-", 4) == 0) ||
      (strncmp(actor.model_name, "bigmap", 6) == 0) ||
      (in_menu_or_title &&
       (strncmp(actor.model_name, "fuelcell-naked", 14) == 0 ||
        strcmp(actor.model_name, "money") == 0));

  slot.actor_count++;
  return is_hud_or_menu;
}

void ue_bridge_set_last_actor_eyes(u8 left_slot, u8 right_slot) {
  if (!g_shm || !g_in_frame) {
    return;
  }
  JakBridgeFrameSlot& slot = g_shm->slots[g_write_slot];
  if (slot.actor_count == 0) {
    return;
  }
  JakBridgeActor& actor = slot.actors[slot.actor_count - 1];
  actor.eye_slot_left = left_slot;
  actor.eye_slot_right = right_slot;
}

void ue_bridge_publish_eye_slot(u32 slot_idx,
                                const u8* rgba_128x128,
                                const JakBridgeEyeSlotAnim* anim) {
  if (!g_eyes_shm || !rgba_128x128 || slot_idx >= JAK_EYE_MAX_SLOTS ||
      g_eyes_shm->magic != JAK_BRIDGE_MAGIC || g_eyes_shm->version != JAK_BRIDGE_VERSION) {
    return;
  }
  // Begin seqlock odd-phase on the first slot published this frame.
  if (g_eyes_pending_mask == 0) {
    g_eyes_seq = (g_eyes_seq & ~1ull) + 1ull;
    g_eyes_shm->seq.store(g_eyes_seq, std::memory_order_release);
  }
  memcpy(g_eyes_shm->rgba[slot_idx], rgba_128x128, JAK_EYE_TEX_DIM * JAK_EYE_TEX_DIM * 4u);
  if (anim) {
    g_eyes_shm->anim[slot_idx] = *anim;
  } else {
    memset(&g_eyes_shm->anim[slot_idx], 0, sizeof(JakBridgeEyeSlotAnim));
  }
  g_eyes_pending_mask |= (1ull << slot_idx);
}

void ue_bridge_commit_eyes() {
  if (!g_eyes_shm || g_eyes_shm->magic != JAK_BRIDGE_MAGIC ||
      g_eyes_shm->version != JAK_BRIDGE_VERSION || g_eyes_pending_mask == 0) {
    return;
  }
  const uint64_t prev_mask = g_eyes_shm->valid_mask.load(std::memory_order_acquire);
  g_eyes_shm->valid_mask.store(prev_mask | g_eyes_pending_mask, std::memory_order_release);
  // Publish even seqlock sequence indicating consistent rgba + anim snapshot.
  g_eyes_seq = (g_eyes_seq | 1ull) + 1ull;
  g_eyes_shm->seq.store(g_eyes_seq, std::memory_order_release);
  g_eyes_pending_mask = 0;
}

void ue_bridge_publish_car_tex(const char* level_name,
                               const char* tex_name,
                               u32 width,
                               u32 height,
                               const u8* rgba) {
  if (!g_cartex_shm || !tex_name || !tex_name[0] || !rgba || width == 0 || height == 0 ||
      g_cartex_shm->magic != JAK_BRIDGE_MAGIC || g_cartex_shm->version != JAK_BRIDGE_VERSION) {
    return;
  }

  auto to_lower_str = [](const char* s, size_t max_len) {
    std::string out;
    if (!s) return out;
    out.reserve(max_len);
    for (size_t i = 0; i < max_len && s[i] != '\0'; ++i) {
      out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(s[i]))));
    }
    return out;
  };

  std::string lvl = to_lower_str(level_name, 31);
  std::string tex = to_lower_str(tex_name, 63);
  if (tex.empty()) {
    return;
  }
  std::string key = lvl + ":" + tex;

  uint32_t slot_idx = 0;
  bool should_log = false;
  {
    std::lock_guard<std::mutex> lk(g_cartex_mtx);
    auto it = g_cartex_slot_map.find(key);
    if (it != g_cartex_slot_map.end()) {
      slot_idx = it->second;
    } else {
      uint32_t cur_cnt = g_cartex_shm->slot_count.load(std::memory_order_relaxed);
      if (cur_cnt < JAK_CARTEX_MAX_SLOTS) {
        slot_idx = cur_cnt;
        g_cartex_shm->slot_count.store(cur_cnt + 1, std::memory_order_release);
      } else {
        slot_idx = g_cartex_next_wrap % JAK_CARTEX_MAX_SLOTS;
        g_cartex_next_wrap++;
      }
      g_cartex_slot_map[key] = slot_idx;
    }
    if (g_cartex_logged.size() < 20 && g_cartex_logged.insert(key).second) {
      should_log = true;
    }
  }

  u32 out_w = std::min<u32>(width, JAK_CARTEX_MAX_DIM);
  u32 out_h = std::min<u32>(height, JAK_CARTEX_MAX_DIM);
  JakBridgeCarTexSlot& slot = g_cartex_shm->slots[slot_idx];
  // Seqlock: advance to odd before mutating metadata/pixels, then even when consistent.
  const uint64_t odd_seq = (slot.seq.load(std::memory_order_relaxed) & ~1ull) + 1ull;
  slot.seq.store(odd_seq, std::memory_order_release);
  slot.width = out_w;
  slot.height = out_h;
  memset(slot.tex_name, 0, sizeof(slot.tex_name));
  memset(slot.level_name, 0, sizeof(slot.level_name));
  strncpy(slot.tex_name, tex.c_str(), sizeof(slot.tex_name) - 1);
  strncpy(slot.level_name, lvl.c_str(), sizeof(slot.level_name) - 1);

  if (out_w == width && out_h == height) {
    memcpy(slot.rgba, rgba, static_cast<size_t>(out_w) * static_cast<size_t>(out_h) * 4u);
  } else {
    for (u32 y = 0; y < out_h; ++y) {
      const u32 sy = (y * height) / out_h;
      for (u32 x = 0; x < out_w; ++x) {
        const u32 sx = (x * width) / out_w;
        const size_t src_off = (static_cast<size_t>(sy) * width + sx) * 4u;
        const size_t dst_off = (static_cast<size_t>(y) * out_w + x) * 4u;
        memcpy(&slot.rgba[dst_off], &rgba[src_off], 4u);
      }
    }
  }

  slot.seq.store(odd_seq + 1ull, std::memory_order_release);
  g_cartex_shm->global_seq.fetch_add(1, std::memory_order_release);

  if (should_log) {
    lg::info("[UEBridge] Published car texture '{}:{}' ({}x{}, slot={})", lvl, tex, out_w, out_h,
             slot_idx);
  }
}

void ue_bridge_publish_frame(u64 frame_seq, float pmode_alp, const u8 fog_rgba[4]) {
  if (!g_shm || !g_in_frame) {
    return;
  }
  JakBridgeFrameSlot& slot = g_shm->slots[g_write_slot];
  slot.frame_seq = frame_seq;

  LARGE_INTEGER now{};
  QueryPerformanceCounter(&now);
  slot.sim_time_sec = static_cast<double>(now.QuadPart) * g_qpc_inv_freq;

  populate_ee_state(slot, pmode_alp, fog_rgba);

  g_shm->published_slot.store(g_write_slot, std::memory_order_seq_cst);
  g_shm->gk_ready = 1;
  g_in_frame = false;

  if (g_frame_event) {
    SetEvent(g_frame_event);
  }
}

void ue_bridge_set_discord_state(u32 cells, u32 orbs, u32 scout_flies, bool in_cutscene) {
  std::lock_guard<std::mutex> lk(g_hint_mtx);
  g_hint_cells = cells;
  g_hint_orbs = orbs;
  g_hint_flies = scout_flies;
  g_hint_cutscene = in_cutscene;
}

void ue_bridge_set_movie_playing(bool playing) {
  g_movie_playing.store(playing, std::memory_order_relaxed);
}

void ue_bridge_set_active_levels_hint(const char* l0, const char* l1) {
  std::lock_guard<std::mutex> lk(g_hint_mtx);
  g_hint_levels[0] = (l0 && strcmp(l0, "none") != 0 && strcmp(l0, "#f") != 0) ? l0 : "";
  g_hint_levels[1] = (l1 && strcmp(l1, "none") != 0 && strcmp(l1, "#f") != 0) ? l1 : "";
}

void ue_bridge_set_rumble(u8 low, u8 high) {
  std::lock_guard<std::mutex> lk(g_hint_mtx);
  g_rumble_low = low;
  g_rumble_high = high;
}

void ue_bridge_get_rumble(u8& out_low, u8& out_high) {
  std::lock_guard<std::mutex> lk(g_hint_mtx);
  out_low = g_rumble_low;
  out_high = g_rumble_high;
}

void ue_bridge_update_sdl_pad(bool connected,
                              const char* name,
                              u16 buttons,
                              u8 lx,
                              u8 ly,
                              u8 rx,
                              u8 ry,
                              u8 l2_pressure,
                              u8 r2_pressure) {
  std::lock_guard<std::mutex> lk(g_hint_mtx);
  g_sdl_connected = connected;
  g_sdl_buttons = buttons;
  g_sdl_lx = lx;
  g_sdl_ly = ly;
  g_sdl_rx = rx;
  g_sdl_ry = ry;
  g_sdl_l2_pressure = connected ? l2_pressure : 0;
  g_sdl_r2_pressure = connected ? r2_pressure : 0;
  g_sdl_name = (connected && name) ? name : "";
}

bool ue_bridge_read_pad(int port, CPadInfo* out_cpad) {
  if (!g_shm || !out_cpad) {
    return false;
  }
  out_cpad->valid = 0;
  out_cpad->status = 0x70 | (20 / 2);
  if (port != 0) {
    out_cpad->button0 = 0;
    out_cpad->leftx = 127;
    out_cpad->lefty = 127;
    out_cpad->rightx = 127;
    out_cpad->righty = 127;
    memset(out_cpad->abutton, 0, sizeof(out_cpad->abutton));
    return true;
  }

  std::atomic_thread_fence(std::memory_order_acquire);
  const u32 ue_flags = g_shm->input.flags;
  if ((ue_flags & (JAK_INPUT_PAUSE_SIM | JAK_INPUT_NEUTRAL_PAD)) != 0) {
    // Pause menu open or close cooldown in UE5: feed neutral pad to OpenGOAL
    out_cpad->button0 = 0;
    out_cpad->leftx = 127;
    out_cpad->lefty = 127;
    out_cpad->rightx = 127;
    out_cpad->righty = 127;
    memset(out_cpad->abutton, 0, sizeof(out_cpad->abutton));
    return true;
  }

  bool sdl_conn = false;
  bool in_cutscene = false;
  u16 sdl_btns = 0;
  u8 sdl_lx = 127, sdl_ly = 127, sdl_rx = 127, sdl_ry = 127;
  u8 sdl_l2_p = 0, sdl_r2_p = 0;
  {
    std::lock_guard<std::mutex> lk(g_hint_mtx);
    sdl_conn = g_sdl_connected;
    in_cutscene = g_hint_cutscene;
    sdl_btns = g_sdl_buttons;
    sdl_lx = g_sdl_lx;
    sdl_ly = g_sdl_ly;
    sdl_rx = g_sdl_rx;
    sdl_ry = g_sdl_ry;
    sdl_l2_p = g_sdl_l2_pressure;
    sdl_r2_p = g_sdl_r2_pressure;
  }

  const bool ue_conn = (ue_flags & JAK_INPUT_UE_CONNECTED) != 0;
  (void)in_cutscene;
  const u16 merged_btns = (ue_conn ? g_shm->input.buttons : 0) | (sdl_conn ? sdl_btns : 0);

  auto pick_axis = [](u8 a, u8 b) -> u8 {
    return (std::abs(static_cast<int>(a) - 127) >= std::abs(static_cast<int>(b) - 127)) ? a : b;
  };

  const u16 blocked_btns = (g_game_version == GameVersion::Jak1)
      ? static_cast<u16>(JAK_BTN_SELECT | JAK_BTN_R3 | JAK_BTN_R2)
      : static_cast<u16>(JAK_BTN_SELECT | JAK_BTN_R3);
  u16 filtered_btns = merged_btns & static_cast<u16>(~blocked_btns);
  if ((ue_flags & JAK_INPUT_ALLOW_START) == 0 && !in_cutscene && !(sdl_conn && (sdl_btns & JAK_BTN_START) != 0)) {
    filtered_btns &= static_cast<u16>(~JAK_BTN_START);
  }
  if ((g_game_version == GameVersion::Jak1 && g_boat_near_player) || g_boat_board_suppress_frames > 0) {
    filtered_btns &= static_cast<u16>(~JAK_BTN_CIRCLE);
  }
  const bool boat_override_pad =
      (g_game_version == GameVersion::Jak1) && g_boat_zoomer_active &&
      !in_cutscene && (g_last_master_mode == JAK_MODE_GAME) && !g_last_progress_active;
  if (boat_override_pad) {
    filtered_btns &= static_cast<u16>(
        ~(JAK_BTN_CROSS | JAK_BTN_CIRCLE | JAK_BTN_SQUARE | JAK_BTN_TRIANGLE | JAK_BTN_L1 | JAK_BTN_R1));
    out_cpad->button0 = filtered_btns;
    out_cpad->leftx = 127;
    out_cpad->lefty = 127;
  } else {
    out_cpad->button0 = filtered_btns;
    out_cpad->leftx = pick_axis(ue_conn ? g_shm->input.left_x : 127, sdl_conn ? sdl_lx : 127);
    out_cpad->lefty = pick_axis(ue_conn ? g_shm->input.left_y : 127, sdl_conn ? sdl_ly : 127);
  }
  out_cpad->rightx = pick_axis(ue_conn ? g_shm->input.right_x : 127, sdl_conn ? sdl_rx : 127);
  out_cpad->righty = pick_axis(ue_conn ? g_shm->input.right_y : 127, sdl_conn ? sdl_ry : 127);
  // Populate DualShock 2 analog pressure bytes (pad.gc abutton-idx: 0=R,1=L,2=U,3=D,
  // 4=Tri,5=Cir,6=X,7=Sq,8=L1,9=R1,10=L2,11=R2). Jak X vehicles read abutton[] directly
  // for throttle/brake/handbrake because status=0x7a bypasses pad.gc's digital fallback.
  static constexpr u16 kAbuttonBits[10] = {
      JAK_BTN_DRIGHT, JAK_BTN_DLEFT, JAK_BTN_DUP,   JAK_BTN_DDOWN, JAK_BTN_TRIANGLE,
      JAK_BTN_CIRCLE, JAK_BTN_CROSS, JAK_BTN_SQUARE, JAK_BTN_L1,   JAK_BTN_R1,
  };
  for (int i = 0; i < 10; ++i) {
    const u8 ue_p = ue_conn ? g_shm->input.pressure[i] : 0;
    const u8 btn_p = (filtered_btns & kAbuttonBits[i]) ? 255u : 0u;
    out_cpad->abutton[i] = std::max<u8>(ue_p, btn_p);
  }
  {
    u8 p10 = std::max<u8>(ue_conn ? g_shm->input.pressure[10] : 0, sdl_conn ? sdl_l2_p : 0);
    if ((filtered_btns & JAK_BTN_L2) && p10 == 0) {
      p10 = 255u;
    }
    out_cpad->abutton[10] = p10;
  }
  {
    if (g_game_version == GameVersion::Jak1 && (blocked_btns & JAK_BTN_R2) != 0) {
      out_cpad->abutton[11] = 0;
    } else {
      u8 p11 = std::max<u8>(ue_conn ? g_shm->input.pressure[11] : 0, sdl_conn ? sdl_r2_p : 0);
      if ((filtered_btns & JAK_BTN_R2) && p11 == 0) {
        p11 = 255u;
      }
      out_cpad->abutton[11] = p11;
    }
  }
  return true;
}

bool ue_bridge_check_shutdown_requested() {
  if (!g_shm) {
    return false;
  }
  return (g_shm->input.flags & JAK_INPUT_REQUEST_SHUTDOWN) != 0;
}

bool ue_bridge_consume_continue_warp(char* out_name, size_t cap) {
  if (!out_name || cap == 0) {
    return false;
  }
  std::lock_guard<std::mutex> lk(g_hint_mtx);
  if (g_pending_continue_warp.empty()) {
    return false;
  }
  strncpy(out_name, g_pending_continue_warp.c_str(), cap - 1);
  out_name[cap - 1] = '\0';
  g_pending_continue_warp.clear();
  return true;
}

void ue_bridge_publish_overlay(u32 width, u32 height, bool flip_y, bool active, const u8* rgba) {
  if (!g_overlay_shm || g_overlay_shm->magic != JAK_BRIDGE_MAGIC ||
      g_overlay_shm->version != JAK_BRIDGE_VERSION) {
    return;
  }
  const uint32_t w_idx = g_overlay_shm->write_slot.load(std::memory_order_relaxed) % JAK_OVERLAY_SLOTS;
  JakBridgeOverlaySlot& slot = g_overlay_shm->slots[w_idx];
  const uint64_t next_seq = ++g_overlay_seq;
  slot.seq.store(0, std::memory_order_release);
  slot.active = (active && rgba && width > 0 && height > 0) ? 1u : 0u;
  slot.flip_y = flip_y ? 1u : 0u;
  if (slot.active) {
    const uint32_t cw = std::min<uint32_t>(width, JAK_OVERLAY_MAX_W);
    const uint32_t ch = std::min<uint32_t>(height, JAK_OVERLAY_MAX_H);
    slot.width = cw;
    slot.height = ch;
    if (cw == width && ch == height) {
      memcpy(slot.rgba, rgba, static_cast<size_t>(cw) * static_cast<size_t>(ch) * 4u);
    } else {
      for (uint32_t row = 0; row < ch; ++row) {
        memcpy(slot.rgba + static_cast<size_t>(row) * cw * 4u,
               rgba + static_cast<size_t>(row) * width * 4u,
               static_cast<size_t>(cw) * 4u);
      }
    }
  } else {
    slot.width = 0;
    slot.height = 0;
  }
  slot.seq.store(next_seq, std::memory_order_release);
  g_overlay_shm->write_slot.store((w_idx + 1u) % JAK_OVERLAY_SLOTS, std::memory_order_relaxed);
  g_overlay_shm->published_seq.store(next_seq, std::memory_order_release);
}

bool ue_bridge_should_capture_overlay() {
  return g_overlay_capture_needed;
}

bool ue_bridge_should_freeze_half_rate() {
  return g_trilogy_light_freeze;
}

bool ue_bridge_is_dev_mode() {
  return g_shm && (g_shm->input.flags & JAK_INPUT_DEV_MODE) != 0;
}

bool ue_bridge_is_stdcon_ptr(uint32_t ptr) {
  if (!g_ee_main_mem || ptr == 0 || ptr == s7.offset) {
    return false;
  }
  const struct {
    u32* cache;
    const char* name;
  } syms[] = {
      {&g_sym_cache.stdcon, "*stdcon*"},
      {&g_sym_cache.stdcon0, "*stdcon0*"},
      {&g_sym_cache.stdcon1, "*stdcon1*"},
  };
  for (const auto& s : syms) {
    const u32 sym = resolve_cached_sym(*s.cache, s.name);
    if (sym == 0) {
      continue;
    }
    u32 val = 0;
    if (ee_read_sym_val(sym, val) && val == ptr) {
      return true;
    }
  }
  return false;
}

void ue_bridge_poll_sdl_gamepad(u64 frame_idx) {
  if (!g_sdl_init_ok) {
    // Allow SDL3 to read PS4/DualShock/DualSense inputs on Windows while UE5 holds foreground focus.
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS4, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS5, "1");
    if (SDL_InitSubSystem(SDL_INIT_GAMEPAD | SDL_INIT_JOYSTICK)) {
      g_sdl_init_ok = true;
    } else {
      return;
    }
  }

  SDL_PumpEvents();
  SDL_UpdateGamepads();

  SDL_Gamepad* pad = g_sdl_gamepad;
  if (pad && !SDL_GamepadConnected(pad)) {
    lg::info("[UEBridge] SDL3 gamepad disconnected");
    SDL_CloseGamepad(pad);
    pad = nullptr;
    g_sdl_gamepad = nullptr;
  }

  if (!pad && (frame_idx - g_last_hotplug_probe_frame) >= 30) {
    g_last_hotplug_probe_frame = frame_idx;
    int gp_count = 0;
    if (SDL_JoystickID* ids = SDL_GetGamepads(&gp_count)) {
      if (gp_count > 0) {
        pad = SDL_OpenGamepad(ids[0]);
        if (pad) {
          const char* nm = SDL_GetGamepadName(pad);
          lg::info("[UEBridge] Opened SDL3 gamepad: '{}'", nm ? nm : "Unknown");
          g_sdl_gamepad = pad;
        }
      }
      SDL_free(ids);
    }
  }

  if (!pad) {
    ue_bridge_update_sdl_pad(false, "", 0, 127, 127, 127, 127, 0, 0);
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
  auto map_trigger = [](Sint16 v) -> u8 {
    if (v <= 0) {
      return 0;
    }
    return static_cast<u8>(std::clamp(static_cast<int>(v) * 255 / 32767, 0, 255));
  };
  const Sint16 raw_l2 = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
  const Sint16 raw_r2 = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
  const u8 l2_p = map_trigger(raw_l2);
  const u8 r2_p = map_trigger(raw_r2);
  if (raw_l2 > 8000) btns |= JAK_BTN_L2;
  if (raw_r2 > 8000) btns |= JAK_BTN_R2;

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

  ue_bridge_update_sdl_pad(true, SDL_GetGamepadName(pad), btns, lx, ly, rx, ry, l2_p, r2_p);

  u8 rumble_low = 0, rumble_high = 0;
  ue_bridge_get_rumble(rumble_low, rumble_high);
  if (rumble_low > 0 || rumble_high > 0) {
    SDL_RumbleGamepad(pad, static_cast<Uint16>(rumble_low) * 257u,
                      static_cast<Uint16>(rumble_high) * 257u, 200);
  }
}

void ue_bridge_shutdown_sdl_gamepad() {
  if (g_sdl_gamepad) {
    SDL_CloseGamepad(g_sdl_gamepad);
    g_sdl_gamepad = nullptr;
  }
  if (g_sdl_init_ok) {
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD | SDL_INIT_JOYSTICK);
    g_sdl_init_ok = false;
  }
}
