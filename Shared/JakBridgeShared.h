#pragma once

#include <atomic>
#include <cstdint>

static constexpr uint32_t JAK_BRIDGE_MAGIC         = 0x4A414B35; // "JAK5"
static constexpr uint32_t JAK_BRIDGE_VERSION       = 10;
static constexpr uint32_t JAK_BRIDGE_RING_SLOTS    = 3;
static constexpr uint32_t JAK_BRIDGE_MAX_ACTORS    = 256;
static constexpr uint32_t JAK_BRIDGE_MAX_SPRITES   = 1536;
static constexpr uint32_t JAK_BRIDGE_MAX_BONES     = 4096;
static constexpr uint32_t JAK_BRIDGE_MAX_BLERC     = 40;
static constexpr uint32_t JAK_BRIDGE_MAX_LEVELS    = 12;
static constexpr uint32_t JAK_BRIDGE_CMD_QUEUE_SIZE = 16;

static constexpr uint32_t JAK_OVERLAY_MAX_W        = 1280;
static constexpr uint32_t JAK_OVERLAY_MAX_H        = 720;
static constexpr uint32_t JAK_OVERLAY_SLOTS        = 3;
static constexpr const wchar_t* JAK_BRIDGE_OVERLAY_SHM_NAME = L"Local\\JakPoC_Overlay_SHM_v1";

static constexpr uint32_t JAK_EYE_MAX_SLOTS      = 40; // 20 pairs * 2 eyes
static constexpr uint32_t JAK_EYE_TEX_DIM        = 128;
static constexpr uint32_t JAK_EYE_ATLAS_COLS     = 8;
static constexpr uint32_t JAK_EYE_ATLAS_ROWS     = 5;
static constexpr const wchar_t* JAK_BRIDGE_EYES_SHM_NAME = L"Local\\JakPoC_Eyes_SHM_v1";

static constexpr uint32_t JAK_CARTEX_MAX_SLOTS    = 128;
static constexpr uint32_t JAK_CARTEX_MAX_DIM      = 256;
static constexpr const wchar_t* JAK_BRIDGE_CARTEX_SHM_NAME = L"Local\\JakBridgeCarTexV9";

enum JakGameId : uint8_t {
  JAK_GAME_UNKNOWN = 0,
  JAK_GAME_JAK1    = 1,
  JAK_GAME_JAK2    = 2,
  JAK_GAME_JAK3    = 3,
  JAK_GAME_JAKX    = 4,
};

// Exact 1:1 scale conversion: 4096.0 GOAL units = 1.0 meter = 100.0 UE centimeters
static constexpr double JAK_GOAL_UNITS_PER_METER = 4096.0;
static constexpr double JAK_GOAL_TO_UE_CM        = 100.0 / 4096.0; // 0.0244140625

static constexpr const wchar_t* JAK_BRIDGE_SHM_NAME          = L"Local\\JakPoC_HybridUE5_SHM_v1";
static constexpr const wchar_t* JAK_BRIDGE_EVENT_FRAME_READY = L"Local\\JakPoC_FrameReady";
static constexpr const wchar_t* JAK_BRIDGE_EVENT_INPUT_UPD   = L"Local\\JakPoC_InputUpdated";

// Matches PadData::ButtonIndex bit positions in OpenGOAL libpad.cpp (active-high)
enum JakPadButtons : uint16_t {
  JAK_BTN_SELECT   = 1u << 0,
  JAK_BTN_L3       = 1u << 1,
  JAK_BTN_R3       = 1u << 2,
  JAK_BTN_START    = 1u << 3,
  JAK_BTN_DUP      = 1u << 4,
  JAK_BTN_DRIGHT   = 1u << 5,
  JAK_BTN_DDOWN    = 1u << 6,
  JAK_BTN_DLEFT    = 1u << 7,
  JAK_BTN_L2       = 1u << 8,
  JAK_BTN_R2       = 1u << 9,
  JAK_BTN_L1       = 1u << 10,
  JAK_BTN_R1       = 1u << 11,
  JAK_BTN_TRIANGLE = 1u << 12,
  JAK_BTN_CIRCLE   = 1u << 13,
  JAK_BTN_CROSS    = 1u << 14,
  JAK_BTN_SQUARE   = 1u << 15,
};

enum JakInputFlags : uint32_t {
  JAK_INPUT_UE_CONNECTED     = 1u << 0,
  JAK_INPUT_PAUSE_SIM        = 1u << 1,
  JAK_INPUT_REQUEST_SHUTDOWN = 1u << 2,
  JAK_INPUT_ALLOW_START      = 1u << 3,
  JAK_INPUT_NEUTRAL_PAD      = 1u << 4,
  JAK_INPUT_OVERLAY_ALWAYS   = 1u << 5,
  JAK_INPUT_DEV_MODE         = 1u << 6,
};

enum JakTrilogyFlags : uint32_t {
  JAK_TRILOGY_FLAG_BOAT_ZOOMER    = 1u << 0,
  JAK_TRILOGY_FLAG_DARK_SURGE     = 1u << 1,
  JAK_TRILOGY_FLAG_LIGHT_GLIDE    = 1u << 2,
  JAK_TRILOGY_FLAG_LIGHT_FREEZE   = 1u << 3,
  JAK_TRILOGY_FLAG_STORY_COMPLETE = 1u << 4,
  JAK_TRILOGY_FLAG_DARK_JAK       = 1u << 5,
  JAK_TRILOGY_FLAG_LIGHT_JAK      = 1u << 6,
};

enum JakActorFlags : uint32_t {
  JAK_ACTOR_WORLD_BONES = 1u << 0, // bone_pool contains world-space 4x4 bone.transform
  JAK_ACTOR_HUD_SPACE   = 1u << 1, // bncfl01 identity-camera HUD mesh (skip in 3D world)
  JAK_ACTOR_HAS_BLERC   = 1u << 2, // blend-shape weights populated
  JAK_ACTOR_USES_WATER  = 1u << 3, // drawn in Jak 1 water bucket
  JAK_ACTOR_ENVMAP      = 1u << 4, // uses environment map / fade
  JAK_ACTOR_GENERIC2    = 1u << 5, // fallback Generic2 mercneric actor
  JAK_ACTOR_SKIN_MATS   = 1u << 6, // skin_pool contains bind_pose * bone.transform
};

enum JakEcoType : uint8_t {
  JAK_ECO_NONE   = 0,
  JAK_ECO_YELLOW = 1,
  JAK_ECO_RED    = 2,
  JAK_ECO_BLUE   = 3,
  JAK_ECO_GREEN  = 4,
  JAK_ECO_DARK   = 5,
};

struct alignas(16) JakMat4f {
  // OpenGOAL row-major 4x4 (row 3 = translation in GOAL units, 4096 = 1m)
  float m[4][4];
};

enum JakEyeAnimFlags : uint32_t {
  JAK_EYE_ANIM_HAS_IRIS = 1u << 0,
  JAK_EYE_ANIM_HAS_LID  = 1u << 1,
};

struct alignas(16) JakBridgeEyeSlotAnim {
  uint32_t flags;
  float    iris_cx;
  float    iris_cy;
  float    iris_sx;
  float    iris_sy;
  float    lid_x0;
  float    lid_y0;
  float    lid_x1;
  float    lid_y1;
  float    pupil_ratio;
  uint32_t _pad[2];
};
static_assert(sizeof(JakBridgeEyeSlotAnim) == 48, "JakBridgeEyeSlotAnim size mismatch");

struct JakBridgeCmdEntry {
  uint32_t cmd_type;          // 0=none, 2=set_tod, 3=teleport, 4=dev_refill, 5=load_continue, 6=boat_zoomer, 7=trilogy_power
  char     cmd_arg[64];
};

// Written by UE5 -> Read by gk.exe (scePadRead)
struct alignas(64) JakBridgeInput {
  std::atomic<uint64_t> input_seq;
  uint32_t ue_pid;
  uint32_t flags;             // JakInputFlags
  uint16_t buttons;           // JakPadButtons bitmask (active-high)
  uint8_t  left_x;            // 0..255 (127 neutral)
  uint8_t  left_y;            // 0..255 (127 neutral)
  uint8_t  right_x;           // 0..255 (127 neutral)
  uint8_t  right_y;           // 0..255 (127 neutral)
  uint8_t  pressure[12];      // PS2 analog button pressure
  uint8_t  _pad0[2];
  // Legacy single-slot command fields (retained for compatibility)
  std::atomic<uint32_t> cmd_seq;
  uint32_t cmd_type;          // 0=none, 2=set_tod, 3=teleport, 4=dev_refill, 5=load_continue, 6=boat_zoomer, 7=trilogy_power
  char     cmd_arg[64];
  // Lock-free SPSC command ring buffer (UE -> gk) preventing dropped back-to-back commands
  std::atomic<uint32_t> cmd_write_idx;
  std::atomic<uint32_t> cmd_read_idx;
  JakBridgeCmdEntry     cmd_queue[JAK_BRIDGE_CMD_QUEUE_SIZE];
};

struct alignas(16) JakBridgeCamera {
  float    pos[4];               // *math-camera* trans (GOAL units)
  float    inv_camera_rot[4][4]; // *math-camera* inv-camera-rot (row-major world-space basis)
  float    fov_deg;              // *math-camera* fov converted to degrees
  float    x_ratio;
  float    y_ratio;
  float    near_clip;            // d (GOAL units)
  float    far_clip;             // f (GOAL units)
  float    fog_start;            // GOAL units
  float    fog_end;              // GOAL units
  float    pmode_alp;            // 0.0 (blackout/fade) .. 1.0 (full visible)
  uint8_t  fog_rgba[4];
  uint32_t is_cutscene;          // 1 when movie/cutscene active
  uint32_t _pad[2];
};

enum JakMasterMode : uint8_t {
  JAK_MODE_GAME     = 0,
  JAK_MODE_PAUSE    = 1,
  JAK_MODE_PROGRESS = 2,
  JAK_MODE_MENU     = 3,
  JAK_MODE_FREEZE   = 4,
};

struct JakBridgeSaveSlot {
  uint8_t  present;
  uint8_t  year;
  uint8_t  month;
  uint8_t  day;
  uint8_t  hour;
  uint8_t  minute;
  uint16_t level_index;
  float    cells;
  float    orbs;
  float    flies;
  float    completion_pct;
};

struct alignas(16) JakBridgeWorldState {
  float    time_of_day;       // 0.0 .. 24.0 hours
  float    eco_level;         // 0.0 .. 1.0 normalized eco charge
  float    health;            // Jak health (0..3)
  uint32_t power_cells;
  uint32_t precursor_orbs;
  uint32_t scout_flies;
  uint8_t  eco_type;          // JakEcoType
  uint8_t  rumble_low;        // Feedback from scePadSetActDirect -> UE5 haptics
  uint8_t  rumble_high;
  uint8_t  active_level_count;
  char     active_levels[JAK_BRIDGE_MAX_LEVELS][16]; // e.g. "village1", "beach"
  float    jak_pos[4];        // *target* root trans (GOAL units)
  uint16_t sdl_buttons;       // Live SDL3 physical controller buttons (JakPadButtons)
  uint8_t  sdl_left_x;        // 0..255 (127 neutral)
  uint8_t  sdl_left_y;
  uint8_t  sdl_right_x;
  uint8_t  sdl_right_y;
  uint8_t  sdl_connected;     // 1 if SDL3 gamepad is open
  uint8_t  _pad_sdl;
  char     controller_name[48]; // e.g. "PS4 Controller"
  float    health_max;        // *game-info* life-max (typically 3.0)
  uint8_t  master_mode;       // JakMasterMode
  uint8_t  progress_active;   // 1 when *progress-process* is visible/active
  uint8_t  reserved_ui[2];
  int32_t  progress_screen;   // OpenGOAL progress-screen enum (-1 if inactive)
  int32_t  progress_option_idx;
  int32_t  progress_level_idx;
  int32_t  progress_task_idx;
  float    completion_pct;
  char     current_continue[32];
  JakBridgeSaveSlot save_slots[4];
  char     subtitle_text[256];
  uint8_t  active_game_id;    // JakGameId (1=Jak1, 2=Jak2, 3=Jak3)
  uint8_t  gun_type;          // Jak 2/3 Morph Gun pickup-type
  uint8_t  _pad_trilogy[2];
  uint32_t skull_gems;        // Jak 2/3 Metal Head Skull Gems
  float    dark_eco;          // Jak 2/3 eco-pill-dark
  float    light_eco;         // Jak 3 eco-pill-light
  float    gun_ammo[4];       // Jak 2/3 Yellow, Red, Blue, Dark ammo
  float    shield;            // Jak 2/3 / vehicle shield
  uint32_t active_trilogy_flags; // JakTrilogyFlags bitmask
  float    boat_yaw_rad;      // Zoomer-physics boat heading (UE/GOAL yaw)
  float    boat_roll_rad;     // Zoomer-physics boat bank angle
  float    boat_speed_mps;    // Zoomer-physics boat speed (m/s)
  uint8_t  dark_jak_morph_u8; // 0..255 Dark Jak material blend alpha
  uint8_t  light_jak_morph_u8;// 0..255 Light Jak material blend alpha
  uint8_t  _pad_trilogy3[2];
};

struct alignas(16) JakBridgeActor {
  uint32_t actor_id;          // Persistent EE address of draw->skeleton->bones
  uint32_t model_hash;        // FNV-1a 32-bit hash of model_name
  uint32_t flags;             // JakActorFlags
  uint16_t bone_offset;       // Start index into frame.bone_pool
  uint16_t bone_count;        // Number of bones in bone_pool
  uint64_t effect_enable_mask;
  uint8_t  fade[4];           // Envmap / fade tint
  uint32_t blerc_count;
  float    blerc_weights[JAK_BRIDGE_MAX_BLERC];
  char     model_name[48];    // e.g. "eichar-lod0", "sidekick-lod0", "money-lod0"
  char     level_name[16];    // e.g. "village1", "GAME"
  uint8_t  eye_slot_left;     // 0..39 EyeRenderer slot (0xFF = none)
  uint8_t  eye_slot_right;    // 0..39 EyeRenderer slot (0xFF = none)
  uint8_t  _pad_eye[14];
};

struct alignas(16) JakBridgeSprite {
  float    pos[4];      // xyz = GOAL world pos, w = size_x (GOAL units)
  uint8_t  rgba[4];     // 0..255 vertex tint/alpha
  float    size_y;      // GOAL units
  float    rot_rad;     // sprite rotation in radians
  uint16_t tex_id;      // 0..47 index into effects atlas, or 0xFFFF unknown
  uint8_t  blend_mode;  // 0 = additive, 1 = alpha blend
  uint8_t  is_3d;       // 0 = 2D camera-facing, 1 = 3D flat sprite
  float    quat[3];     // 3D sprite quaternion (qx, qy, qz) matching sprite3_3d.vert
  uint32_t sprite_flags; // 2D sprite flag bits (e.g. bit 2 / value 4 = left-edge pivot cdata[4..7])
};
static_assert(sizeof(JakBridgeSprite) == 48, "JakBridgeSprite size mismatch");

struct alignas(64) JakBridgeFrameSlot {
  uint64_t            frame_seq;       // Monotonic 60Hz OpenGOAL frame index
  double              sim_time_sec;    // High-res QPC timestamp when published
  JakBridgeCamera     camera;
  JakBridgeWorldState world;
  uint32_t            actor_count;
  uint32_t            bone_pool_used;
  uint32_t            sprite_count;
  uint32_t            _pad;
  JakBridgeActor      actors[JAK_BRIDGE_MAX_ACTORS];
  JakBridgeSprite     sprites[JAK_BRIDGE_MAX_SPRITES];
  JakMat4f            bone_pool[JAK_BRIDGE_MAX_BONES];
  JakMat4f            skin_pool[JAK_BRIDGE_MAX_BONES];
};

struct alignas(64) JakBridgeOverlaySlot {
  std::atomic<uint64_t> seq;
  uint32_t width;
  uint32_t height;
  uint32_t flip_y;
  uint32_t active;
  uint8_t  rgba[JAK_OVERLAY_MAX_W * JAK_OVERLAY_MAX_H * 4];
};

struct alignas(64) JakBridgeOverlayShared {
  uint32_t              magic;
  uint32_t              version;
  std::atomic<uint32_t> write_slot;
  std::atomic<uint64_t> published_seq;
  JakBridgeOverlaySlot  slots[JAK_OVERLAY_SLOTS];
};

struct alignas(64) JakBridgeEyesShared {
  uint32_t              magic;
  uint32_t              version;
  uint32_t              _pad_hdr[2];
  // Seqlock convention: odd = writer modifying rgba/anim, even = published consistent snapshot
  std::atomic<uint64_t> seq;
  std::atomic<uint64_t> valid_mask;
  JakBridgeEyeSlotAnim  anim[JAK_EYE_MAX_SLOTS];
  uint8_t               rgba[JAK_EYE_MAX_SLOTS][JAK_EYE_TEX_DIM * JAK_EYE_TEX_DIM * 4];
};

struct alignas(64) JakBridgeCarTexSlot {
  // Seqlock convention: odd = writer modifying slot metadata/rgba, even = published consistent snapshot
  std::atomic<uint64_t> seq;
  uint32_t              width;
  uint32_t              height;
  char                  tex_name[64];   // lowercase debug_name, e.g. "falcon-hood-a-dest"
  char                  level_name[32]; // lowercase level, e.g. "falcl"
  uint8_t               rgba[JAK_CARTEX_MAX_DIM * JAK_CARTEX_MAX_DIM * 4];
};

struct alignas(64) JakBridgeCarTexShared {
  uint32_t              magic;
  uint32_t              version;
  uint32_t              _pad[2];
  std::atomic<uint64_t> global_seq;
  std::atomic<uint32_t> slot_count;
  uint32_t              _pad2;
  JakBridgeCarTexSlot   slots[JAK_CARTEX_MAX_SLOTS];
};

struct alignas(64) JakBridgeSharedMemory {
  uint32_t              magic;           // JAK_BRIDGE_MAGIC
  uint32_t              version;         // JAK_BRIDGE_VERSION
  uint32_t              gk_pid;
  uint32_t              gk_ready;        // 1 once EE booted and publishing frames
  std::atomic<uint32_t> published_slot;  // Latest complete slot index (0..2)
  std::atomic<uint32_t> ue_reading_slot; // Slot currently being read by UE5 (0..2, or 0xFFFFFFFF)
  uint32_t              active_game_id;  // JakGameId currently hosted by gk.exe
  uint32_t              _pad_hdr;
  uint64_t              _reserved[4];
  JakBridgeInput        input;
  JakBridgeFrameSlot    slots[JAK_BRIDGE_RING_SLOTS];
};

static_assert(std::atomic<uint32_t>::is_always_lock_free, "32-bit atomics must be lock-free");
static_assert(std::atomic<uint64_t>::is_always_lock_free, "64-bit atomics must be lock-free");
static_assert(sizeof(JakBridgeActor) == 272, "JakBridgeActor size mismatch");
static_assert(sizeof(JakMat4f) == 64, "JakMat4f size mismatch");
