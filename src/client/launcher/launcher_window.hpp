#pragma once

#include "launcher_view.hpp"

namespace launcher {
enum class launch_result : uint8_t {
  stay_open,
  close,
  // Close, and start the game in this process
  start_game,
};

struct window_callbacks {
  std::function<launch_result(HWND window)> launch;
  std::function<void()> look_changed;
};

// Shows the window until the user leaves it. Everything it created is released
// before this returns or throws, because the game goes on in this process and
// its overlay sets up ImGui again. Returns whether to start the game here.
bool show_window(view_state &state, const window_callbacks &callbacks);
} // namespace launcher
