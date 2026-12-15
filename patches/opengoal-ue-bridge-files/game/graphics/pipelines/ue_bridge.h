#pragma once

#include "game/graphics/display.h"
#include "game/graphics/gfx.h"

class UEBridgeDisplay : public GfxDisplay {
 public:
  explicit UEBridgeDisplay(bool is_main) { m_main = is_main; }
  ~UEBridgeDisplay() override = default;

  std::shared_ptr<DisplayManager> get_display_manager() const override { return nullptr; }
  std::shared_ptr<InputManager> get_input_manager() const override { return nullptr; }

  void render() override;
  void init_splash() override {}
  void draw_splash(int /*fb_w*/, int /*fb_h*/) override {}
  bool is_headless() const override { return true; }
};

extern const GfxRendererModule gRendererUEBridge;
