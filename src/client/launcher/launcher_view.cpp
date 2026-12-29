#include <std_include.hpp>

#include "launcher_view.hpp"

#include <cfloat>
#include <cmath>

// Names, folders and titles come from strangers. They are only ever passed to
// ImDrawList::AddText, which shows any text as it is: a function that takes a
// format would act on "%n", and a widget label or ID on "##".

namespace launcher {
namespace {
// Colors

struct palette {
  ImU32 main;
  // Between main and dim, for options that are off
  ImU32 option;
  ImU32 dim;
  ImU32 border;
  ImU32 warning;
  ImU32 background;
  ImU32 background_center;
  ImU32 highlight;
};

constexpr palette GREEN{
    IM_COL32(0x5D, 0xFF, 0x9A, 0xFF), IM_COL32(0x46, 0xCE, 0x7B, 0xFF),
    IM_COL32(0x2F, 0x9D, 0x5D, 0xFF), IM_COL32(0x2B, 0x7D, 0x4C, 0xFF),
    IM_COL32(0xFF, 0xB5, 0x45, 0xFF), IM_COL32(0x03, 0x05, 0x04, 0xFF),
    IM_COL32(0x08, 0x17, 0x0E, 0xFF), IM_COL32(0xB4, 0xFF, 0xD0, 0xFF)};
constexpr palette AMBER{
    IM_COL32(0xFF, 0xBE, 0x4D, 0xFF), IM_COL32(0xD6, 0x9C, 0x3A, 0xFF),
    IM_COL32(0xAD, 0x7A, 0x28, 0xFF), IM_COL32(0x8A, 0x61, 0x20, 0xFF),
    IM_COL32(0xFF, 0x6B, 0x5E, 0xFF), IM_COL32(0x05, 0x04, 0x02, 0xFF),
    IM_COL32(0x17, 0x0F, 0x05, 0xFF), IM_COL32(0xFF, 0xE2, 0xA8, 0xFF)};

constexpr ImU32 with_alpha(const ImU32 color, const uint32_t alpha) {
  return (color & ~IM_COL32_A_MASK) | (alpha << IM_COL32_A_SHIFT);
}

// Pixel art. Each character is one square, "#" is filled.

template <size_t Rows> using pixel_art = std::array<std::string_view, Rows>;

// Only the letters of the title. The stems are two squares wide, so that the
// word stays solid with the scanlines on top.
using letter = pixel_art<7>;

constexpr letter find_letter(const char character) {
  switch (character) {
  case 'A':
    return {".####.", "##..##", "##..##", "######",
            "##..##", "##..##", "##..##"};
  case 'B':
    return {"#####.", "##..##", "##..##", "#####.",
            "##..##", "##..##", "#####."};
  case 'C':
    return {".####.", "##..##", "##....", "##....",
            "##....", "##..##", ".####."};
  case 'D':
    return {"#####.", "##..##", "##..##", "##..##",
            "##..##", "##..##", "#####."};
  case 'F':
    return {"######", "##....", "##....", "#####.",
            "##....", "##....", "##...."};
  case 'I':
    return {"##", "##", "##", "##", "##", "##", "##"};
  case 'K':
    return {"##..##", "##..##", "##.##.", "####..",
            "##.##.", "##..##", "##..##"};
  case 'L':
    return {"##...", "##...", "##...", "##...", "##...", "##...", "#####"};
  case 'O':
    return {".####.", "##..##", "##..##", "##..##",
            "##..##", "##..##", ".####."};
  case 'P':
    return {"#####.", "##..##", "##..##", "#####.",
            "##....", "##....", "##...."};
  case 'S':
    return {".#####", "##....", "##....", ".####.",
            "....##", "....##", "#####."};
  case 'T':
    return {"######", "..##..", "..##..", "..##..",
            "..##..", "..##..", "..##.."};
  case 'U':
    return {"##..##", "##..##", "##..##", "##..##",
            "##..##", "##..##", ".####."};
  case 'Y':
    return {"##..##", "##..##", "##..##", ".####.",
            "..##..", "..##..", "..##.."};
  default:
    return {"...", "...", "...", "...", "...", "...", "..."};
  }
}

// Contents

struct option_row {
  option id;
  const char *label;
  // Shown at the bottom of the window. Says what the code does with the option.
  const char *help;
};

constexpr option_row STARTUP_ROWS[] = {
    {option::nointro, "Skip intro videos",
     "Skips the videos that play when the game starts."},
    {option::nocinematics, "Skip all cinematics",
     "Skips every cinematic and video in the game."},
    {option::noforestcinematic, "Skip forest video",
     "Skips the video that plays before you join a Zombies game."},
    {option::ultrawide, "Ultrawide menus",
     "Uses the full width of an ultrawide screen. Some menus may be "
     "misaligned."},
};
constexpr option_row COMPATIBILITY_ROWS[] = {
    {option::nouiscripts, "Game's own menus",
     "Uses the menus of the game, or of a mod, instead of BOIII's."},
    {option::safe, "Safe mode",
     "Starts in a window with vsync off. Try this if the screen stays black."},
    {option::nosteam, "Bypass Steam",
     "Starts without connecting to the Steam client."},
};
constexpr option_row ADVANCED_ROWS[] = {
    {option::noconsole, "No console window",
     "Hides the separate console window. Messages are still logged."},
    {option::console, "Developer console",
     "Opens the console window under Wine or Proton. On Windows it opens "
     "anyway."},
    {option::fulllogs, "Full console log",
     "Removes the size limit of the console log."},
    {option::cheats, "Allow cheats",
     "Allows commands such as god and noclip, also for players in your match."},
};
constexpr const char *CHEATS_NOTE = "Also affects players you host";

// Every option but "keep window open", which has its own place below
static_assert(std::size(STARTUP_ROWS) + std::size(COMPATIBILITY_ROWS) +
                  std::size(ADVANCED_ROWS) + 1 ==
              LAUNCH_OPTIONS.size());

// Font sizes
constexpr float SMALL_TEXT = 13;
constexpr float NORMAL_TEXT = 15;
constexpr float LARGE_TEXT = 18;

constexpr float BLOCK_CURSOR_WIDTH = 9;

struct control {
  bool pressed = false;
  bool focused = false;
  bool hovered = false;
};

// The line at the bottom. It explains the control under the mouse, or else the
// one with the keyboard focus.
struct help_line {
  std::string_view text;
  bool from_mouse = false;

  void offer(const control &state, const std::string_view help) {
    if (state.hovered || (state.focused && !from_mouse)) {
      text = help;
      from_mouse = state.hovered;
    }
  }
};

// Positions and sizes are in pixels at 100% scaling, relative to the window
class painter {
public:
  painter(const fonts &fonts, const float scale, const appearance &look)
      : fonts_(fonts), scale_(scale), effects_(look.effects),
        colors_(look.colors == theme::amber ? AMBER : GREEN),
        list_(ImGui::GetWindowDrawList()) {}

  [[nodiscard]] const palette &colors() const { return colors_; }
  [[nodiscard]] float scale() const { return scale_; }
  [[nodiscard]] ImDrawList *list() const { return list_; }
  void set_list(ImDrawList *list) { list_ = list; }

  [[nodiscard]] ImVec2 at(const float x, const float y) const {
    return {std::round(x * scale_), std::round(y * scale_)};
  }

  // Whole pixels, or thin parts of letters blur away, such as the underscores
  // in folder names
  [[nodiscard]] float pixel_size(const float text_size) const {
    return std::round(text_size * scale_);
  }

  [[nodiscard]] float line() const {
    return std::max(1.0F, std::round(scale_));
  }

  void fill(const rectangle &area, const ImU32 color) const {
    list_->AddRectFilled(at(area.left, area.top), at(area.right, area.bottom),
                         color);
  }

  void outline(const rectangle &area, const ImU32 color) const {
    list_->AddRect(at(area.left, area.top), at(area.right, area.bottom), color,
                   0, 0, line());
  }

  void double_line(const float left, const float right, const float y,
                   const ImU32 color) const {
    fill({left, y, right, y + 1}, color);
    fill({left, y + 2, right, y + 3}, color);
  }

  // A soft glow around bright areas: a few larger, faint copies
  void glow(const rectangle &area, const ImU32 color) const {
    if (!effects_) {
      return;
    }
    for (int32_t i = 1; i <= 6; ++i) {
      const auto grow = static_cast<float>(i) * 1.5F;
      list_->AddRectFilled(at(area.left - grow, area.top - grow),
                           at(area.right + grow, area.bottom + grow),
                           with_alpha(color, 12), grow * scale_);
    }
  }

  [[nodiscard]] float text_width(const std::string_view text, const float size,
                                 const bool bold = false,
                                 const float spacing = 0) const {
    const float width =
        font(bold)
            ->CalcTextSizeA(pixel_size(size), FLT_MAX, 0, text.data(),
                            text.data() + text.size())
            .x /
        scale_;
    return width + (spacing * static_cast<float>(text.size()));
  }

  [[nodiscard]] float text_height(const std::string_view text, const float size,
                                  const bool bold, const float width) const {
    return font(bold)
               ->CalcTextSizeA(pixel_size(size), FLT_MAX, width * scale_,
                               text.data(), text.data() + text.size())
               .y /
           scale_;
  }

  // Vertically centered on `y`. With `wrap_width`, `y` is the top instead.
  void text(const float x, const float y, const std::string_view text,
            const float size, const ImU32 color, const bool bold = false,
            const float wrap_width = 0, const bool glowing = false) const {
    const ImVec2 position = at(x, wrap_width > 0 ? y : y - (size / 2));
    const auto add = [&](const ImVec2 offset, const ImU32 text_color) {
      list_->AddText(font(bold), pixel_size(size),
                     {position.x + offset.x, position.y + offset.y}, text_color,
                     text.data(), text.data() + text.size(),
                     wrap_width * scale_);
    };
    if (effects_ && glowing) {
      const float inner = 1.0F * scale_;
      const float outer = 2.2F * scale_;
      const ImU32 faint = with_alpha(color, 20);
      for (const ImVec2 offset :
           {ImVec2{-inner, 0}, ImVec2{inner, 0}, ImVec2{0, -inner},
            ImVec2{0, inner}, ImVec2{-outer, 0}, ImVec2{outer, 0},
            ImVec2{0, -outer}, ImVec2{0, outer}}) {
        add(offset, faint);
      }
    }
    add({0, 0}, color);
  }

  // Only for the launcher's own texts, which are plain ASCII
  void spaced_text(float x, const float y, const std::string_view text,
                   const float size, const ImU32 color, const float spacing,
                   const bool bold = false) const {
    for (size_t i = 0; i < text.size(); ++i) {
      const std::string_view character = text.substr(i, 1);
      this->text(x, y, character, size, color, bold);
      x += text_width(character, size, bold) + spacing;
    }
  }

  template <size_t Rows>
  void pixels(const float x, const float y, const pixel_art<Rows> &art,
              const ImVec2 step, const float gap, const ImU32 color,
              const bool glowing = false) const {
    const auto draw = [&](const float grow, const ImU32 square_color) {
      for (size_t row = 0; row < Rows; ++row) {
        for (size_t column = 0; column < art[row].size(); ++column) {
          if (art[row][column] == '#') {
            const float left = x + (static_cast<float>(column) * step.x) - grow;
            const float top = y + (static_cast<float>(row) * step.y) - grow;
            fill({left, top, left + step.x - gap + (2 * grow),
                  top + step.y - gap + (2 * grow)},
                 square_color);
          }
        }
      }
    };
    if (effects_ && glowing) {
      draw(4, with_alpha(color, 14));
      draw(2, with_alpha(color, 22));
    }
    draw(0, color);
  }

private:
  [[nodiscard]] ImFont *font(const bool bold) const {
    return bold ? fonts_.bold : fonts_.regular;
  }

  const fonts &fonts_;
  float scale_;
  bool effects_;
  const palette &colors_;
  ImDrawList *list_;
};

control add_control(const painter &paint, const char *id,
                    const rectangle &area) {
  const ImVec2 start = paint.at(area.left, area.top);
  const ImVec2 end = paint.at(area.right, area.bottom);
  ImGui::SetCursorScreenPos(start);
  control result;
  // Without EnableNav, the keyboard would skip it
  result.pressed = ImGui::InvisibleButton(
      id, {end.x - start.x, end.y - start.y}, ImGuiButtonFlags_EnableNav);
  result.focused = ImGui::IsItemFocused() && ImGui::GetIO().NavVisible;
  result.hovered = ImGui::IsItemHovered();
  return result;
}

// Around the control that has the keyboard focus, whatever its state
void draw_focus(const painter &paint, const rectangle &area,
                const control &state) {
  if (state.focused) {
    paint.outline(
        {area.left - 3, area.top - 3, area.right + 3, area.bottom + 3},
        paint.colors().highlight);
  }
}

void draw_heading(const painter &paint, const float x, const float y,
                  const std::string_view title) {
  paint.text(x, y, title, NORMAL_TEXT, paint.colors().main, true, 0, true);
}

// A button with a switch like "OFF [##--]". The word, the position and the
// brightness all show the state, so it doesn't depend on seeing the color.
bool draw_toggle(const painter &paint, const char *id, const rectangle &area,
                 const std::string_view label, const bool on,
                 const std::string_view help_text, help_line &help,
                 const bool warn = false, const std::string_view note = {}) {
  const palette &colors = paint.colors();
  const control state = add_control(paint, id, area);
  help.offer(state, help_text);

  const ImU32 bright = warn ? colors.warning : colors.main;
  paint.fill(area,
             with_alpha(bright, (on ? 34U : 10U) + (state.hovered ? 20U : 0U)));
  paint.outline(area, on ? bright
                         : with_alpha(warn ? colors.warning : colors.dim,
                                      state.hovered ? 255 : 190));

  constexpr float PADDING = 12;
  const float middle = (area.top + area.bottom) / 2;
  const float label_y = note.empty() ? middle : middle - 8;
  const ImU32 label_color = on || warn ? bright : colors.option;
  paint.text(area.left + PADDING, label_y, label, NORMAL_TEXT, label_color);
  if (!note.empty()) {
    paint.text(area.left + PADDING, middle + 9, note, SMALL_TEXT, bright);
  }

  const std::string_view text = on ? "ON [--##]" : "OFF [##--]";
  paint.text(area.right - PADDING - paint.text_width(text, NORMAL_TEXT, on),
             label_y, text, NORMAL_TEXT, on ? bright : colors.dim, on, 0, on);
  draw_focus(paint, area, state);
  return state.pressed;
}

bool draw_choice(const painter &paint, const char *id, const rectangle &area,
                 const std::string_view label, const bool chosen) {
  const palette &colors = paint.colors();
  const control state = add_control(paint, id, area);
  if (chosen) {
    paint.fill(area, colors.main);
  } else {
    if (state.hovered) {
      paint.fill(area, with_alpha(colors.main, 30));
    }
    paint.outline(area, with_alpha(colors.dim, state.hovered ? 255 : 190));
  }
  const float width = paint.text_width(label, NORMAL_TEXT);
  paint.text((area.left + area.right - width) / 2, (area.top + area.bottom) / 2,
             label, NORMAL_TEXT, chosen ? colors.background : colors.option);
  draw_focus(paint, area, state);
  return state.pressed;
}

// Header

void draw_title(const painter &paint, float x, const float y, const float step,
                const float gap, const std::string_view title,
                const bool glowing) {
  for (const char character : title) {
    const letter art = find_letter(character);
    paint.pixels(x, y, art, {step, step}, gap, paint.colors().main, glowing);
    x += static_cast<float>(art[0].size() + 1) * step;
  }
}

int edit_name(ImGuiInputTextCallbackData *data) {
  if (data->EventFlag == ImGuiInputTextFlags_CallbackEdit) {
    const std::string_view text(data->Buf,
                                static_cast<size_t>(data->BufTextLen));
    const auto kept = static_cast<int32_t>(
        limit_characters(text, MAX_PLAYER_NAME_LENGTH).size());
    if (kept < data->BufTextLen) {
      data->DeleteChars(kept, data->BufTextLen - kept);
    }
  }
  static_cast<view_state *>(data->UserData)->name_cursor = data->CursorPos;
  return 0;
}

void draw_name_box(const painter &paint, view_state &state,
                   const fonts &fonts) {
  const palette &colors = paint.colors();
  const rectangle box{NAME_BOX.left, NAME_BOX.top + 20, NAME_BOX.right,
                      NAME_BOX.bottom};
  draw_heading(paint, box.left, NAME_BOX.top + 6, "PLAYER NAME");
  paint.fill(box, with_alpha(colors.main, 10));
  paint.outline(box, with_alpha(colors.dim, 150));

  constexpr float MIDDLE = (NAME_BOX.top + 20 + NAME_BOX.bottom) / 2;
  constexpr float TEXT_LEFT = NAME_BOX.left + 32;
  paint.text(NAME_BOX.left + 13, MIDDLE, ">", LARGE_TEXT, colors.main);

  // ImGui edits the text, but its thin cursor is hidden: the block below
  // replaces it
  ImGui::PushFont(fonts.regular, paint.pixel_size(LARGE_TEXT));
  ImGui::PushStyleColor(ImGuiCol_Text, colors.main);
  ImGui::PushStyleColor(ImGuiCol_InputTextCursor, 0);
  ImGui::PushStyleColor(ImGuiCol_FrameBg, 0);
  ImGui::PushStyleColor(ImGuiCol_NavCursor, 0);
  ImGui::PushStyleColor(ImGuiCol_TextSelectedBg, with_alpha(colors.main, 90));
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {0, 0});
  ImGui::SetCursorScreenPos(paint.at(TEXT_LEFT, MIDDLE - (LARGE_TEXT / 2)));
  ImGui::SetNextItemWidth((NAME_BOX.right - TEXT_LEFT - 8) * paint.scale());
  if (state.focus_name) {
    ImGui::SetKeyboardFocusHere();
    state.focus_name = false;
  }
  ImGui::InputText("##name", state.player_name.data(), state.player_name.size(),
                   ImGuiInputTextFlags_CallbackEdit |
                       ImGuiInputTextFlags_CallbackAlways |
                       ImGuiInputTextFlags_NoHorizontalScroll,
                   edit_name, &state);
  const bool active = ImGui::IsItemActive();
  const bool focused =
      active || (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible);
  ImGui::PopStyleVar();
  ImGui::PopStyleColor(5);
  ImGui::PopFont();

  const std::string_view name(state.player_name.data());
  const size_t cursor =
      active ? std::min(static_cast<size_t>(std::max(state.name_cursor, 0)),
                        name.size())
             : name.size();
  const float x =
      TEXT_LEFT + paint.text_width(name.substr(0, cursor), LARGE_TEXT);
  // Like in a terminal: solid while typing goes here, otherwise hollow
  const rectangle block{x, MIDDLE - 9, x + BLOCK_CURSOR_WIDTH, MIDDLE + 8};
  if (active) {
    paint.fill(block,
               with_alpha(colors.main, cursor < name.size() ? 110 : 255));
  } else {
    paint.outline(block, colors.dim);
  }
  if (focused) {
    paint.outline({box.left - 3, box.top - 3, box.right + 3, box.bottom + 3},
                  colors.highlight);
  }
}

void draw_title_buttons(const painter &paint, view_result &result) {
  const palette &colors = paint.colors();
  const control minimize = add_control(paint, "minimize", MINIMIZE_BUTTON);
  const ImU32 minimize_color = minimize.hovered ? colors.main : colors.dim;
  paint.fill({1034, 36, 1041, 37}, minimize_color);
  draw_focus(paint, MINIMIZE_BUTTON, minimize);
  result.minimize = minimize.pressed;

  const control close = add_control(paint, "close", CLOSE_BUTTON);
  const ImU32 close_color = close.hovered ? colors.main : colors.dim;
  for (const float direction : {-1.0F, 1.0F}) {
    paint.list()->AddLine(paint.at(1058.5F - (3 * direction), 29),
                          paint.at(1058.5F + (3 * direction), 35), close_color,
                          paint.line());
  }
  draw_focus(paint, CLOSE_BUTTON, close);
  result.exit |= close.pressed;
}

void draw_header(const painter &paint, const std::string_view version) {
  const float right = paint.text_width("BOIII Free Audited ", SMALL_TEXT);
  paint.text(34, 32, "BOIII Free Audited", SMALL_TEXT, paint.colors().dim);
  paint.text(34 + right, 32, version, SMALL_TEXT, paint.colors().dim);
  draw_title(paint, 34, 51, 3, 0, "CALL OF DUTY", false);
  draw_title(paint, 34, 80, 8, 1, "BLACK OPS III", true);
}

// Launch options

constexpr rectangle LEFT_COLUMN{34, 158, 334, 654};

// Returns where the next group starts
template <size_t Count>
float draw_options(const painter &paint, view_state &state,
                   const std::string_view title,
                   const option_row (&rows)[Count], float y, help_line &help) {
  constexpr float HEADING = 34;
  constexpr float ROW = 29;
  constexpr float ROW_WITH_NOTE = 44;
  constexpr float GAP = 5;
  constexpr float GROUP_GAP = 5;
  draw_heading(paint, LEFT_COLUMN.left, y + 12, title);
  y += HEADING;
  for (const option_row &row : rows) {
    const bool on = has_option(state.options, row.id);
    const bool warn = row.id == option::cheats;
    const float height = warn ? ROW_WITH_NOTE : ROW;
    ImGui::PushID(static_cast<int32_t>(row.id));
    if (draw_toggle(paint, "option",
                    {LEFT_COLUMN.left, y, LEFT_COLUMN.right, y + height},
                    row.label, on, row.help, help, warn,
                    warn ? CHEATS_NOTE : "")) {
      set_option(state.options, row.id, !on);
    }
    ImGui::PopID();
    y += height + GAP;
  }
  return y + GROUP_GAP;
}

void draw_option_groups(const painter &paint, view_state &state,
                        help_line &help) {
  float y = LEFT_COLUMN.top;
  y = draw_options(paint, state, "STARTUP", STARTUP_ROWS, y, help);
  y = draw_options(paint, state, "COMPATIBILITY", COMPATIBILITY_ROWS, y, help);
  draw_options(paint, state, "ADVANCED", ADVANCED_ROWS, y, help);
}

// Installed maps and mods

constexpr rectangle GRID{352, 190, 1066, 656};
constexpr float CARD_HEIGHT = 108;
constexpr float CARD_GAP = 10;
constexpr size_t CARD_COLUMNS = 2;
constexpr float SCROLLBAR_WIDTH = 7;

void draw_preview(const painter &paint, const rectangle &area,
                  const preview &image) {
  const palette &colors = paint.colors();
  if (image.state == preview_state::ready && image.size.width > 0 &&
      image.size.height > 0) {
    const crop part = crop_to_fill(image.size, area.right - area.left,
                                   area.bottom - area.top);
    // The texture is grey, so this gives it the theme's color
    paint.list()->AddImage(image.texture, paint.at(area.left, area.top),
                           paint.at(area.right, area.bottom),
                           {part.left, part.top}, {part.right, part.bottom},
                           colors.main);
    return;
  }
  paint.fill(area, with_alpha(colors.main, 14));
  if (image.state == preview_state::missing) {
    constexpr std::string_view MESSAGE = "[ NO SIGNAL ]";
    const float width = paint.text_width(MESSAGE, SMALL_TEXT);
    paint.text((area.left + area.right - width) / 2,
               (area.top + area.bottom) / 2, MESSAGE, SMALL_TEXT, colors.dim);
  }
}

std::string_view source_name(const item_source source) {
  switch (source) {
  case item_source::official:
    return "Base game or DLC";
  case item_source::steam:
    return "Steam";
  default:
    return "Game folder";
  }
}

std::string_view empty_list_text(const view_state &state) {
  if (state.filter == item_filter::mods) {
    return "No mods in the game folder or from Steam.";
  }
  if (state.added_only) {
    return state.filter == item_filter::maps
               ? "No added maps in the game folder or from Steam."
               : "No added maps or mods in the game folder or from Steam.";
  }
  return "Nothing in the game folder or from Steam.";
}

void draw_card(const painter &paint, const rectangle &area,
               const installed_item &item, const preview &image,
               const bool focused) {
  const palette &colors = paint.colors();
  const float divider = area.left + PREVIEW_AREA.x;
  paint.fill(area, with_alpha(colors.background, 200));
  draw_preview(
      paint,
      {area.left + 1, area.top + 1, divider, area.top + 1 + PREVIEW_AREA.y - 1},
      image);
  const rectangle tag{area.left + 6, area.top + 6, area.left + 36,
                      area.top + 19};
  const std::string_view type = item.is_map ? "MAP" : "MOD";
  // The dark edge keeps it readable on a bright picture
  paint.fill({tag.left - 1, tag.top - 1, tag.right + 1, tag.bottom + 1},
             colors.background);
  paint.fill(tag, colors.main);
  paint.text(
      (tag.left + tag.right - paint.text_width(type, SMALL_TEXT, true)) / 2,
      (tag.top + tag.bottom) / 2, type, SMALL_TEXT, colors.background, true);

  // Long names continue on the next line, and anything past the third is cut
  const float left = divider + 11;
  const float width = area.right - left - 8;
  const float name_top = area.top + 9;
  constexpr float NAME_SIZE = NORMAL_TEXT;
  const float name_height = std::min(
      paint.text_height(item.name, NAME_SIZE, true, width), NAME_SIZE * 3);
  const auto clipped = [&](const float top, const float height,
                           const auto &draw) {
    paint.list()->PushClipRect(paint.at(left - 3, top - 3),
                               paint.at(area.right - 4, top + height), true);
    draw();
    paint.list()->PopClipRect();
  };
  clipped(name_top, name_height, [&] {
    paint.text(left, name_top, item.name, NAME_SIZE, colors.main, true, width);
  });
  const float source_top = name_top + name_height + 6;
  clipped(source_top, area.bottom - source_top - 4, [&] {
    paint.text(left, source_top, source_name(item.source), SMALL_TEXT,
               colors.dim, false, width);
    paint.text(left, source_top + 16, item.folder, SMALL_TEXT, colors.dim,
               false, width);
  });

  paint.outline(area,
                focused ? colors.highlight : with_alpha(colors.border, 200));
  if (focused) {
    paint.outline(
        {area.left + 2, area.top + 2, area.right - 2, area.bottom - 2},
        colors.highlight);
  }
}

void draw_cards(painter paint, view_state &state,
                const std::function<preview(size_t)> &get_preview) {
  paint.set_list(ImGui::GetWindowDrawList());
  const float scale = paint.scale();
  const float origin = ImGui::GetCursorScreenPos().y / scale;
  const float row_height = CARD_HEIGHT + CARD_GAP;
  const size_t count = state.shown_items.size();
  const size_t rows = (count + CARD_COLUMNS - 1) / CARD_COLUMNS;
  const bool scrolls = (static_cast<float>(rows) * row_height) - CARD_GAP >
                       GRID.bottom - GRID.top;
  const float card_width = (GRID.right - GRID.left - CARD_GAP -
                            (scrolls ? SCROLLBAR_WIDTH + 5 : 0)) /
                           CARD_COLUMNS;

  // Tab stops at one card, so nobody has to press it 2000 times to get past
  // the list. The arrow keys move between cards.
  const float scroll = ImGui::GetScrollY() / scale;
  const auto first_row =
      static_cast<size_t>(std::ceil(scroll / row_height - 0.01F));
  const size_t focused_row = state.focused_card / CARD_COLUMNS;
  const bool focus_visible = state.focused_card < count &&
                             focused_row >= first_row &&
                             static_cast<float>(focused_row) * row_height <
                                 scroll + GRID.bottom - GRID.top - CARD_HEIGHT;
  const size_t tab_stop =
      focus_visible ? state.focused_card : first_row * CARD_COLUMNS;

  // The gap after the last row doesn't count, or a full page would scroll
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, CARD_GAP * scale});
  ImGuiListClipper clipper;
  clipper.Begin(static_cast<int32_t>(rows), row_height * scale);
  while (clipper.Step()) {
    for (int32_t row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
      const float top = origin + (static_cast<float>(row) * row_height) + 2;
      for (size_t column = 0; column < CARD_COLUMNS; ++column) {
        const size_t position =
            (static_cast<size_t>(row) * CARD_COLUMNS) + column;
        if (position >= count) {
          break;
        }
        const float left =
            GRID.left + (static_cast<float>(column) * (card_width + CARD_GAP));
        const rectangle area{left, top, left + card_width, top + CARD_HEIGHT};
        // The ID is a position in the list, never the item's name
        ImGui::PushID(static_cast<int32_t>(position));
        ImGui::PushItemFlag(ImGuiItemFlags_NoTabStop, position != tab_stop);
        const control card = add_control(paint, "card", area);
        ImGui::PopItemFlag();
        ImGui::PopID();
        if (ImGui::IsItemFocused()) {
          state.focused_card = position;
        }
        if (ImGui::IsItemVisible()) {
          const size_t item = state.shown_items[position];
          draw_card(paint, area, state.items[item], get_preview(item),
                    card.focused);
        }
      }
    }
  }
  ImGui::PopStyleVar();
}

void draw_library(const painter &paint, view_state &state,
                  const std::function<preview(size_t)> &get_preview) {
  const palette &colors = paint.colors();
  constexpr float TOP = LEFT_COLUMN.top;
  constexpr float BUTTON_HEIGHT = 24;
  constexpr float BUTTON_GAP = 6;
  draw_heading(paint, GRID.left, TOP + 12, "INSTALLED MAPS AND MODS");

  struct filter_button {
    item_filter filter;
    const char *id;
    std::string label;
    float width;
  };
  const auto make_button = [&](const item_filter filter, const char *name) {
    const size_t count =
        filter_items(state.items, filter, state.added_only).size();
    std::string label = name + (" " + std::to_string(count));
    const float width = std::ceil(paint.text_width(label, NORMAL_TEXT)) + 20;
    return filter_button{filter, name, std::move(label), width};
  };
  const std::array buttons{make_button(item_filter::all, "ALL"),
                           make_button(item_filter::maps, "MAPS"),
                           make_button(item_filter::mods, "MODS")};
  float x = GRID.right + BUTTON_GAP;
  for (const filter_button &button : buttons) {
    x -= button.width + BUTTON_GAP;
  }
  bool filter_changed = false;
  // Works together with the other three, which count what it leaves
  constexpr std::string_view ADDED_LABEL = "ADDED ONLY";
  // Fixed, so it stays under the mouse when the counts change. Leaves room for
  // counts of four digits.
  constexpr float ADDED_RIGHT = 760;
  const float added_width =
      std::ceil(paint.text_width(ADDED_LABEL, NORMAL_TEXT)) + 20;
  if (draw_choice(
          paint, "added",
          {ADDED_RIGHT - added_width, TOP, ADDED_RIGHT, TOP + BUTTON_HEIGHT},
          ADDED_LABEL, state.added_only)) {
    state.added_only = !state.added_only;
    filter_changed = true;
  }
  for (const filter_button &button : buttons) {
    if (draw_choice(paint, button.id,
                    {x, TOP, x + button.width, TOP + BUTTON_HEIGHT},
                    button.label, state.filter == button.filter) &&
        state.filter != button.filter) {
      state.filter = button.filter;
      filter_changed = true;
    }
    x += button.width + BUTTON_GAP;
  }
  if (filter_changed || state.first_frame) {
    state.shown_items =
        filter_items(state.items, state.filter, state.added_only);
    state.focused_card = 0;
  }

  const ImVec2 start = paint.at(GRID.left, GRID.top);
  const ImVec2 end = paint.at(GRID.right, GRID.bottom);
  ImGui::SetCursorScreenPos(start);
  // NavFlattened lets the arrow keys move in and out of the list
  if (ImGui::BeginChild("cards", {end.x - start.x, end.y - start.y},
                        ImGuiChildFlags_NavFlattened,
                        ImGuiWindowFlags_NoBackground)) {
    if (filter_changed) {
      ImGui::SetScrollY(0);
    }
    if (!state.shown_items.empty()) {
      draw_cards(paint, state, get_preview);
    }
  }
  ImGui::EndChild();
  if (state.shown_items.empty()) {
    paint.text(GRID.left, GRID.top + 14, empty_list_text(state), NORMAL_TEXT,
               colors.dim);
  }
}

// Footer

void draw_footer(const painter &paint, view_state &state, view_result &result,
                 help_line &help) {
  const palette &colors = paint.colors();
  constexpr float MIDDLE = 697;
  constexpr float TOP = MIDDLE - 15;
  constexpr float BOTTOM = MIDDLE + 15;
  paint.double_line(34, 1066, 665, colors.border);

  const bool keep_open = has_option(state.options, option::keep_launcher);
  if (draw_toggle(
          paint, "keep", {LEFT_COLUMN.left, TOP, LEFT_COLUMN.right, BOTTOM},
          "Keep launcher open", keep_open,
          "Leaves this window open after the game has started.", help)) {
    set_option(state.options, option::keep_launcher, !keep_open);
  }
  if (draw_toggle(paint, "effects", {352, TOP, 602, BOTTOM}, "Screen effects",
                  state.look.effects, "Scanlines, glow and darker edges.",
                  help)) {
    state.look.effects = !state.look.effects;
    result.look_changed = true;
  }

  const auto choose = [&](const theme value, const char *label,
                          const rectangle &area) {
    if (draw_choice(paint, label, area, label, state.look.colors == value) &&
        state.look.colors != value) {
      state.look.colors = value;
      result.look_changed = true;
    }
  };
  choose(theme::green, "GREEN", {612, TOP, 670, BOTTOM});
  choose(theme::amber, "AMBER", {676, TOP, 734, BOTTOM});

  constexpr rectangle EXIT_AREA{744, MIDDLE - 20, 829, MIDDLE + 20};
  const control exit = add_control(paint, "exit", EXIT_AREA);
  if (exit.hovered) {
    paint.fill(EXIT_AREA, with_alpha(colors.main, 30));
  }
  paint.outline(EXIT_AREA, colors.dim);
  constexpr std::string_view EXIT_LABEL = "EXIT";
  paint.text((EXIT_AREA.left + EXIT_AREA.right -
              paint.text_width(EXIT_LABEL, LARGE_TEXT - 1)) /
                 2,
             MIDDLE, EXIT_LABEL, LARGE_TEXT - 1, colors.main);
  draw_focus(paint, EXIT_AREA, exit);
  result.exit |= exit.pressed;

  constexpr rectangle LAUNCH_AREA{NAME_BOX.left, MIDDLE - 20, 1066,
                                  MIDDLE + 20};
  const control launch = add_control(paint, "launch", LAUNCH_AREA);
  if (state.first_frame) {
    ImGui::SetItemDefaultFocus();
  }
  paint.glow(LAUNCH_AREA, colors.main);
  paint.fill(LAUNCH_AREA, launch.hovered ? colors.highlight : colors.main);
  constexpr std::string_view LABEL = "LAUNCH";
  constexpr float LABEL_SIZE = 21;
  constexpr float LABEL_SPACING = 2;
  // No space after the last letter, or the word would sit left of the middle
  const float width =
      paint.text_width(LABEL, LABEL_SIZE, true, LABEL_SPACING) - LABEL_SPACING;
  paint.spaced_text((LAUNCH_AREA.left + LAUNCH_AREA.right - width) / 2, MIDDLE,
                    LABEL, LABEL_SIZE, colors.background, LABEL_SPACING, true);
  draw_focus(paint, LAUNCH_AREA, launch);
  result.launch |= launch.pressed;

  if (help.text.empty()) {
    help.text = "Enter: launch   Esc: exit   Tab, arrows: move   Space: change";
  }
  paint.text(34, 733, help.text, SMALL_TEXT, colors.dim);
}

// Background and effects

void draw_background(const painter &paint) {
  const palette &colors = paint.colors();
  constexpr rectangle SCREEN{0, 0, WINDOW_WIDTH, WINDOW_HEIGHT};
  paint.fill(SCREEN, colors.background);
  constexpr float MIDDLE_X = WINDOW_WIDTH / 2.0F;
  constexpr float MIDDLE_Y = WINDOW_HEIGHT / 2.0F;
  const ImU32 center = colors.background_center;
  const ImU32 edge = colors.background;
  const auto quarter = [&](const ImVec2 start, const ImVec2 end,
                           const std::array<ImU32, 4> &corners) {
    paint.list()->AddRectFilledMultiColor(start, end, corners[0], corners[1],
                                          corners[2], corners[3]);
  };
  // Lighter in the middle, darker towards the corners
  quarter(paint.at(0, 0), paint.at(MIDDLE_X, MIDDLE_Y),
          {edge, edge, center, edge});
  quarter(paint.at(MIDDLE_X, 0), paint.at(WINDOW_WIDTH, MIDDLE_Y),
          {edge, edge, edge, center});
  quarter(paint.at(0, MIDDLE_Y), paint.at(MIDDLE_X, WINDOW_HEIGHT),
          {edge, center, edge, edge});
  quarter(paint.at(MIDDLE_X, MIDDLE_Y), paint.at(WINDOW_WIDTH, WINDOW_HEIGHT),
          {center, edge, edge, edge});

  paint.list()->AddRect(paint.at(10.5F, 10.5F), paint.at(1089.5F, 749.5F),
                        with_alpha(colors.border, 110), 30 * paint.scale(), 0,
                        1.5F * paint.scale());
}

// On top of everything: dark lines like on a CRT, and darker edges. Nothing
// here changes over time, so it can't flicker.
void draw_effects(painter paint) {
  paint.set_list(ImGui::GetForegroundDrawList());
  const ImVec2 size = paint.at(WINDOW_WIDTH, WINDOW_HEIGHT);
  const float step = std::max(2.0F, std::round(3 * paint.scale()));
  const float thickness = std::max(1.0F, std::floor(step / 3));
  for (float y = 0; y < size.y; y += step) {
    paint.list()->AddRectFilled({0, y}, {size.x, y + thickness},
                                IM_COL32(0, 0, 0, 60));
  }

  constexpr ImU32 DARK = IM_COL32(0, 0, 0, 90);
  constexpr ImU32 CLEAR = IM_COL32(0, 0, 0, 0);
  const ImVec2 edge = paint.at(120, 90);
  ImDrawList *list = paint.list();
  list->AddRectFilledMultiColor({0, 0}, {edge.x, size.y}, DARK, CLEAR, CLEAR,
                                DARK);
  list->AddRectFilledMultiColor({size.x - edge.x, 0}, size, CLEAR, DARK, DARK,
                                CLEAR);
  list->AddRectFilledMultiColor({0, 0}, {size.x, edge.y}, DARK, DARK, CLEAR,
                                CLEAR);
  list->AddRectFilledMultiColor({0, size.y - edge.y}, size, CLEAR, CLEAR, DARK,
                                DARK);
}
} // namespace

void configure_imgui() {
  ImGuiIO &io = ImGui::GetIO();
  // Never read or write files next to the game
  io.IniFilename = nullptr;
  io.LogFilename = nullptr;
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  io.ConfigInputTextCursorBlink = false;
}

view_result draw_view(view_state &state, const fonts &fonts, const float scale,
                      const std::function<preview(size_t item)> &get_preview) {
  view_result result;
  // The colors for this frame, even if a button changes them during it
  const appearance look = state.look;

  ImGui::SetNextWindowPos({0, 0});
  ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
  ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, SCROLLBAR_WIDTH * scale);
  ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarRounding, 0);
  // Each control draws its own frame when it has the focus
  ImGui::PushStyleColor(ImGuiCol_NavCursor, 0);
  ImGui::Begin("launcher", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                   ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoBackground |
                   ImGuiWindowFlags_NoBringToFrontOnFocus);
  {
    const painter paint(fonts, scale, look);
    const palette &colors = paint.colors();
    ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, 0);
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, colors.border);
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, colors.dim);
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, colors.main);

    // The order here is the order of the Tab key
    draw_background(paint);
    draw_header(paint, state.version);
    draw_name_box(paint, state, fonts);
    paint.double_line(34, 1066, 148, colors.border);
    help_line help;
    draw_option_groups(paint, state, help);
    draw_library(paint, state, get_preview);
    draw_footer(paint, state, result, help);
    draw_title_buttons(paint, result);
    result.launch |= ImGui::IsKeyPressed(LAUNCH_KEY, false);
    if (look.effects) {
      draw_effects(paint);
    }
    ImGui::PopStyleColor(4);
  }
  ImGui::End();
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(5);

  if (state.first_frame) {
    ImGui::SetNavCursorVisible(true);
    state.first_frame = false;
  }
  return result;
}
} // namespace launcher
