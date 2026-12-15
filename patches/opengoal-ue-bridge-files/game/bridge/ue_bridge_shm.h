#pragma once

#include "common/common_types.h"
#include "common/dma/dma_chain_read.h"

struct CPadInfo;

bool ue_bridge_init();
void ue_bridge_shutdown();

void ue_bridge_begin_frame();
void ue_bridge_add_merc_actor(const DmaTransfer& setup, const char* level_name);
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
                          u16 tex_id,
                          u8 blend_mode,
                          bool is_3d);
void ue_bridge_publish_frame(u64 frame_seq, float pmode_alp, const u8 fog_rgba[4]);
bool ue_bridge_is_sim_paused();
void ue_bridge_publish_paused_heartbeat();

void ue_bridge_set_discord_state(u32 cells, u32 orbs, u32 scout_flies, bool in_cutscene);
void ue_bridge_set_active_levels_hint(const char* l0, const char* l1);
void ue_bridge_set_rumble(u8 low, u8 high);
void ue_bridge_get_rumble(u8& out_low, u8& out_high);
void ue_bridge_update_sdl_pad(bool connected,
                              const char* name,
                              u16 buttons,
                              u8 lx,
                              u8 ly,
                              u8 rx,
                              u8 ry);

bool ue_bridge_read_pad(int port, CPadInfo* out_cpad);
bool ue_bridge_check_shutdown_requested();
bool ue_bridge_consume_continue_warp(char* out_name, size_t cap);
