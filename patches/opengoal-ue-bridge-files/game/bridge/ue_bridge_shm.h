#pragma once

#include "common/common_types.h"
#include "common/dma/dma_chain_read.h"

struct CPadInfo;
struct JakBridgeEyeSlotAnim;
class TexturePool;

bool ue_bridge_init();
void ue_bridge_shutdown();

void ue_bridge_begin_frame();
bool ue_bridge_add_merc_actor(const DmaTransfer& setup, const char* level_name);
void ue_bridge_set_last_actor_eyes(u8 left_slot, u8 right_slot);
void ue_bridge_publish_eye_slot(u32 slot_idx,
                                const u8* rgba_128x128,
                                const JakBridgeEyeSlotAnim* anim = nullptr);
void ue_bridge_commit_eyes();
void ue_bridge_publish_car_tex(const char* level_name,
                               const char* tex_name,
                               u32 width,
                               u32 height,
                               const u8* rgba);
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
                          u32 sprite_flags = 0);
void ue_bridge_publish_frame(u64 frame_seq, float pmode_alp, const u8 fog_rgba[4]);
bool ue_bridge_is_sim_paused();
void ue_bridge_publish_paused_heartbeat();

void ue_bridge_set_discord_state(u32 cells, u32 orbs, u32 scout_flies, bool in_cutscene);
void ue_bridge_set_movie_playing(bool playing);
void ue_bridge_set_active_levels_hint(const char* l0, const char* l1);
void ue_bridge_set_rumble(u8 low, u8 high);
void ue_bridge_get_rumble(u8& out_low, u8& out_high);
void ue_bridge_update_sdl_pad(bool connected,
                              const char* name,
                              u16 buttons,
                              u8 lx,
                              u8 ly,
                              u8 rx,
                              u8 ry,
                              u8 l2_pressure = 0,
                              u8 r2_pressure = 0);

bool ue_bridge_read_pad(int port, CPadInfo* out_cpad);
bool ue_bridge_check_shutdown_requested();
bool ue_bridge_consume_continue_warp(char* out_name, size_t cap);

void ue_bridge_publish_overlay(u32 width, u32 height, bool flip_y, bool active, const u8* rgba);
bool ue_bridge_should_capture_overlay();
bool ue_bridge_should_freeze_half_rate();
bool ue_bridge_is_dev_mode();
bool ue_bridge_is_stdcon_ptr(uint32_t ptr);
void ue_bridge_poll_sdl_gamepad(u64 frame_idx);
void ue_bridge_shutdown_sdl_gamepad();
void ue_bridge_record_tpage_upload(const u8* tpage, int mode, u32 s7_ptr);
void ue_bridge_record_texture_relocate(u32 dst, u32 src);
void ue_bridge_extract_jak1_sprites(const DmaTransfer& setup, bool is_pre_sprite_tex);
void ue_bridge_process_jak1_sprite_dma(DmaFollower dma_copy,
                                       u32 next_bucket,
                                       bool is_pre_sprite_tex,
                                       TexturePool* tex_pool = nullptr);
