#pragma once

// Draws the launcher window with ImGui. No Windows calls, so it can also be
// drawn on another platform to check how it looks.

#include "launcher_model.hpp"

#include <functional>

#include <imgui.h>

namespace launcher {
struct fonts {
  ImFont *regular = nullptr;
  ImFont *bold = nullptr;
};

enum class preview_state : uint8_t { missing, loading, ready };

struct preview {
  preview_state state = preview_state::missing;
  ImTextureID texture = ImTextureID_Invalid;
  image_size size;
};

struct view_state {
  // What the user can change. A name is limited to MAX_PLAYER_NAME_LENGTH
  // characters, and a character takes up to 4 bytes.
  std::array<char, (MAX_PLAYER_NAME_LENGTH * 4) + 1> player_name{};
  option_set options;
  appearance look;

  std::vector<installed_item> items;

  // The launcher's own version, shown at the top
  std::string version;

  // Moves the keyboard focus to the name, after it was refused
  bool focus_name = false;

  // Used by draw_view only
  item_filter filter = item_filter::all;
  // Hides the maps of the game and its DLC
  bool added_only = false;
  std::vector<size_t> shown_items;
  size_t focused_card = 0;
  int32_t name_cursor = 0;
  bool first_frame = true;
};

struct view_result {
  bool launch = false;
  bool exit = false;
  bool minimize = false;
  bool look_changed = false;
};

// Stands for Enter, which ImGui would use to press the focused control. Going
// through ImGui's input queue keeps the order: a character typed right before
// Enter is in the name before it launches.
constexpr ImGuiKey LAUNCH_KEY = ImGuiKey_F24;

// Size of a card's preview, in pixels at 100% display scaling
constexpr ImVec2 PREVIEW_AREA{172, 107};

// Draws one frame, between ImGui::NewFrame and ImGui::Render. `get_preview` is
// only called for cards that are visible.
view_result draw_view(view_state &state, const fonts &fonts, float scale,
                      const std::function<preview(size_t item)> &get_preview);

// Settings that must be in place before the first frame
void configure_imgui();
} // namespace launcher
