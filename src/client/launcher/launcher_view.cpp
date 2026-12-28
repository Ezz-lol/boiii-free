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

constexpr pixel_art<7> LETTER_B{"####.", "#...#", "#...#", "####.",
                                "#...#", "#...#", "####."};
constexpr pixel_art<7> LETTER_O{".###.", "#...#", "#...#", "#...#",
                                "#...#", "#...#", ".###."};
constexpr pixel_art<7> LETTER_I{"###", ".#.", ".#.", ".#.",
                                ".#.", ".#.", "###"};

using icon = pixel_art<9>;
constexpr icon ICON_PLAY{"##.......", "####.....", "######...",
                         "########.", "#########", "########.",
                         "######...", "####.....", "##......."};
constexpr icon ICON_GEAR{"...#.#...", ".#######.", ".##...##.",
                         "##.....##", ".#.....#.", "##.....##",
                         ".##...##.", ".#######.", "...#.#..."};
constexpr icon ICON_CHIP{".#.#.#.#.", "#########", ".#.....#.",
                         "##.....##", ".#.....#.", "##.....##",
                         ".#.....#.", "#########", ".#.#.#.#."};
constexpr icon ICON_BOX{"##.....##", "#..###..#", "#.#...#.#",
                        "#.#.#.#.#", "#.#.#.#.#", "#.#.#.#.#",
                        "#.#...#.#", "#..###..#", "##.....##"};
constexpr icon ICON_PERSON{"...###...", "..#####..", "..#####..",
                           "...###...", "....#....", "..#####..",
                           ".#######.", "#########", "#########"};
constexpr icon ICON_WARNING{"....#....", "...#.#...", "...#.#...",
                            "..#.#.#..", "..#.#.#..", ".#.....#.",
                            ".#..#..#.", "#.......#", "#########"};
constexpr icon ICON_POWER{"....#....", ".#..#..#.", "#...#...#",
                          "#...#...#", "#.......#", "#.......#",
                          "#.......#", ".#.....#.", "..#####.."};

// Contents

struct option_row {
  option id;
  const char *label;
};

constexpr option_row STARTUP_ROWS[] = {
    {option::nointro, "Skip intro videos"},
    {option::nocinematics, "Skip all cinematics"},
    {option::noforestcinematic, "Skip forest video"},
    {option::ultrawide, "Ultrawide menus"},
};
constexpr option_row COMPATIBILITY_ROWS[] = {
    {option::nouiscripts, "Game's own menus"},
    {option::safe, "Safe mode"},
    {option::nosteam, "Bypass Steam"},
};
constexpr option_row ADVANCED_ROWS[] = {
    {option::noconsole, "No console window"},
    {option::console, "Developer console"},
    {option::fulllogs, "Unlimited console log"},
    {option::cheats, "Allow cheats"},
};

// Every option but "keep window open", which has its own place below
static_assert(std::size(STARTUP_ROWS) + std::size(COMPATIBILITY_ROWS) +
                  std::size(ADVANCED_ROWS) + 1 ==
              LAUNCH_OPTIONS.size());

// Font sizes
constexpr float SMALL_TEXT = 12;
constexpr float NORMAL_TEXT = 14.5F;
constexpr float LARGE_TEXT = 18;

constexpr float BLOCK_CURSOR_WIDTH = 9;

struct control {
  bool pressed = false;
  bool focused = false;
  bool hovered = false;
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
            ->CalcTextSizeA(size * scale_, FLT_MAX, 0, text.data(),
                            text.data() + text.size())
            .x /
        scale_;
    return width + (spacing * static_cast<float>(text.size()));
  }

  [[nodiscard]] float text_height(const std::string_view text, const float size,
                                  const bool bold, const float width) const {
    return font(bold)
               ->CalcTextSizeA(size * scale_, FLT_MAX, width * scale_,
                               text.data(), text.data() + text.size())
               .y /
           scale_;
  }

  // Vertically centered on `y`. With `wrap_width`, `y` is the top instead.
  void text(const float x, const float y, const std::string_view text,
            const float size, const ImU32 color, const bool bold = false,
            const float wrap_width = 0, const bool glowing = true) const {
    const ImVec2 position = at(x, wrap_width > 0 ? y : y - (size / 2));
    const auto add = [&](const ImVec2 offset, const ImU32 text_color) {
      list_->AddText(font(bold), size * scale_,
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
                   const bool bold = false, const bool glowing = true) const {
    for (size_t i = 0; i < text.size(); ++i) {
      const std::string_view character = text.substr(i, 1);
      this->text(x, y, character, size, color, bold, 0, glowing);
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

  // Centered on `y`
  void draw_icon(const float x, const float y, const icon &art,
                 const ImU32 color) const {
    constexpr float STEP = 1.5F;
    pixels(x, y - (STEP * static_cast<float>(art.size()) / 2), art,
           {STEP, STEP}, 0, color);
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

void draw_box(const painter &paint, const rectangle &area, const icon &art,
              const std::string_view title) {
  const palette &colors = paint.colors();
  constexpr float TITLE_START = 11;
  constexpr float TEXT_START = 37;
  const float gap_end = area.left + TEXT_START +
                        paint.text_width(title, SMALL_TEXT + 1, true) + 6;
  paint.fill(area, with_alpha(colors.main, 9));
  // The top border leaves room for the title
  paint.fill({area.left, area.top, area.left + 1, area.bottom}, colors.border);
  paint.fill({area.right - 1, area.top, area.right, area.bottom},
             colors.border);
  paint.fill({area.left, area.bottom - 1, area.right, area.bottom},
             colors.border);
  paint.fill({area.left, area.top, area.left + TITLE_START, area.top + 1},
             colors.border);
  paint.fill({gap_end, area.top, area.right, area.top + 1}, colors.border);

  paint.draw_icon(area.left + TITLE_START + 5, area.top, art, colors.main);
  paint.text(area.left + TEXT_START, area.top, title, SMALL_TEXT + 1,
             colors.main, true);
}

// "[ ] label", drawn inverted when it is on
bool draw_checkbox(const painter &paint, const char *id, const rectangle &area,
                   const std::string_view label, const bool checked,
                   const ImU32 color, const ImU32 selected_color) {
  const control state = add_control(paint, id, area);
  const ImU32 text_color = checked ? paint.colors().background : color;
  if (checked) {
    paint.fill(area, selected_color);
  } else if (state.hovered) {
    paint.fill(area, with_alpha(color, 30));
  }

  const float middle = (area.top + area.bottom) / 2;
  const float bracket = paint.text_width("[", NORMAL_TEXT);
  const float box = area.left + 8;
  paint.text(box, middle, "[", NORMAL_TEXT, text_color, true, 0, !checked);
  paint.text(box + bracket + 6, middle, "]", NORMAL_TEXT, text_color, true, 0,
             !checked);
  if (checked) {
    const float center = box + bracket + 3;
    paint.fill({center - 4, middle - 4, center + 4, middle + 4}, text_color);
  }
  paint.text(area.left + 36, middle, label, NORMAL_TEXT, text_color, false, 0,
             !checked);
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
    paint.outline(area, colors.border);
  }
  const float width = paint.text_width(label, NORMAL_TEXT);
  paint.text((area.left + area.right - width) / 2, (area.top + area.bottom) / 2,
             label, NORMAL_TEXT, chosen ? colors.background : colors.main,
             false, 0, !chosen);
  draw_focus(paint, area, state);
  return state.pressed;
}

// Header

void draw_logo(const painter &paint) {
  constexpr ImVec2 STEP{10.7F, 11};
  constexpr float GAP = 1.2F;
  constexpr float LETTER_SPACE = 15;
  constexpr float TOP = 55.5F;
  float x = 34;
  const auto letter = [&](const pixel_art<7> &art) {
    paint.pixels(x, TOP, art, STEP, GAP, paint.colors().main, true);
    x += (static_cast<float>(art[0].size()) * STEP.x) + LETTER_SPACE;
  };
  letter(LETTER_B);
  letter(LETTER_O);
  letter(LETTER_I);
  letter(LETTER_I);
  letter(LETTER_I);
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
  draw_box(paint,
           {NAME_BOX.left, NAME_BOX.top + 9, NAME_BOX.right, NAME_BOX.bottom},
           ICON_PERSON, "PLAYER NAME");

  constexpr float MIDDLE = 95;
  constexpr float TEXT_LEFT = NAME_BOX.left + 32;
  paint.text(NAME_BOX.left + 13, MIDDLE, ">", LARGE_TEXT, colors.main);

  // ImGui edits the text, but its thin cursor is hidden: the block below
  // replaces it
  ImGui::PushFont(fonts.regular, LARGE_TEXT * paint.scale());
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
  paint.fill({x, MIDDLE - 9, x + BLOCK_CURSOR_WIDTH, MIDDLE + 8},
             with_alpha(colors.main, cursor < name.size() ? 110 : 255));
  if (focused) {
    paint.outline({NAME_BOX.left + 4, NAME_BOX.top + 18, NAME_BOX.right - 4,
                   NAME_BOX.bottom - 4},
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

void draw_header(const painter &paint) {
  const palette &colors = paint.colors();
  paint.text(34, 32, "BOIII FREE AUDITED :: LAUNCHER", SMALL_TEXT + 0.5F,
             colors.dim);
  draw_logo(paint);
  paint.spaced_text(331, 82, "FREE AUDITED", NORMAL_TEXT, colors.main, 2.5F);
  paint.spaced_text(331, 103, "> OFFLINE AND LAN", NORMAL_TEXT, colors.dim,
                    2.5F);
}

// Launch options

template <size_t Count>
void draw_options(const painter &paint, view_state &state,
                  const option_row (&rows)[Count], const float top) {
  constexpr float ROW_HEIGHT = 21;
  const palette &colors = paint.colors();
  for (size_t i = 0; i < Count; ++i) {
    const float y = top + (static_cast<float>(i) * ROW_HEIGHT);
    const bool checked = has_option(state.options, rows[i].id);
    const bool warn = rows[i].id == option::cheats;
    ImGui::PushID(static_cast<int32_t>(rows[i].id));
    if (draw_checkbox(paint, "option", {43, y, 325, y + ROW_HEIGHT},
                      rows[i].label, checked,
                      warn ? colors.warning : colors.option,
                      warn ? colors.warning : colors.main)) {
      set_option(state.options, rows[i].id, !checked);
    }
    ImGui::PopID();
  }
}

void draw_option_groups(const painter &paint, view_state &state) {
  const palette &colors = paint.colors();
  draw_box(paint, {34, 167, 334, 272}, ICON_PLAY, "STARTUP");
  draw_options(paint, state, STARTUP_ROWS, 180.5F);
  draw_box(paint, {34, 290, 334, 374}, ICON_GEAR, "COMPATIBILITY");
  draw_options(paint, state, COMPATIBILITY_ROWS, 303.5F);
  draw_box(paint, {34, 392, 334, 514}, ICON_CHIP, "ADVANCED");
  draw_options(paint, state, ADVANCED_ROWS, 405.5F);
  paint.draw_icon(49, 499, ICON_WARNING, colors.warning);
  paint.text(69, 499, "also affects players you host", SMALL_TEXT,
             colors.warning);
}

// Installed maps and mods

constexpr rectangle GRID{365, 220, 1066, 656};
constexpr float CARD_WIDTH = 339;
constexpr float CARD_HEIGHT = 134;
constexpr float CARD_GAP = 10;
constexpr size_t CARD_COLUMNS = 2;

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
  } else if (image.state == preview_state::missing) {
    constexpr std::string_view MESSAGE = "[ NO SIGNAL ]";
    const float width = paint.text_width(MESSAGE, SMALL_TEXT);
    paint.text((area.left + area.right - width) / 2,
               (area.top + area.bottom) / 2, MESSAGE, SMALL_TEXT, colors.main);
  }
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
  for (float y = area.top + 2; y < area.bottom - 2; y += 4) {
    paint.fill({divider, y, divider + 1, y + 2}, colors.border);
  }

  const rectangle tag{area.left + 6, area.top + 6, area.left + 36,
                      area.top + 19};
  const std::string_view type = item.is_map ? "MAP" : "MOD";
  // The dark edge keeps it readable on a bright picture
  paint.fill({tag.left - 1, tag.top - 1, tag.right + 1, tag.bottom + 1},
             colors.background);
  paint.fill(tag, colors.main);
  paint.text((tag.left + tag.right - paint.text_width(type, SMALL_TEXT, true)) /
                 2,
             (tag.top + tag.bottom) / 2, type, SMALL_TEXT, colors.background,
             true, 0, false);

  // Long names continue on the next line, and anything past the third is cut
  const float left = divider + 11;
  const float width = area.right - left - 8;
  const float name_top = area.top + 13;
  constexpr float NAME_SIZE = NORMAL_TEXT + 1;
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
  const float source_top = name_top + name_height + 9;
  clipped(source_top, area.bottom - source_top - 4, [&] {
    paint.text(left, source_top, item.from_steam ? "Steam" : "Game folder",
               SMALL_TEXT, colors.dim, false, width);
    paint.text(left, source_top + 16, item.folder, SMALL_TEXT, colors.dim,
               false, width);
  });

  paint.outline(area,
                focused ? colors.highlight : with_alpha(colors.border, 170));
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
            GRID.left + (static_cast<float>(column) * (CARD_WIDTH + CARD_GAP));
        const rectangle area{left, top, left + CARD_WIDTH, top + CARD_HEIGHT};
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
  ImGui::SetCursorScreenPos(
      {ImGui::GetCursorScreenPos().x,
       (origin + (static_cast<float>(rows) * row_height)) * scale});
  ImGui::Dummy({0, 0});
}

void draw_library(const painter &paint, view_state &state,
                  const std::function<preview(size_t)> &get_preview) {
  const palette &colors = paint.colors();
  draw_box(paint, {352, 167, 1066, 661}, ICON_BOX, "INSTALLED MAPS AND MODS");

  struct filter_button {
    item_filter filter;
    const char *label;
    rectangle area;
  };
  constexpr filter_button FILTERS[] = {
      {item_filter::all, "ALL", {365, 184, 417, 210}},
      {item_filter::maps, "MAPS", {425, 184, 484, 210}},
      {item_filter::mods, "MODS", {492, 184, 551, 210}},
  };
  bool filter_changed = false;
  for (const filter_button &button : FILTERS) {
    if (draw_choice(paint, button.label, button.area, button.label,
                    state.filter == button.filter) &&
        state.filter != button.filter) {
      state.filter = button.filter;
      filter_changed = true;
    }
  }
  if (filter_changed || state.first_frame) {
    state.shown_items = filter_items(state.items, state.filter);
    state.focused_card = 0;
  }

  const ImVec2 start = paint.at(GRID.left, GRID.top);
  const ImVec2 end = paint.at(GRID.right - 4, GRID.bottom);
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
    paint.text(GRID.left, GRID.top + 14, "None found in the game or Steam.",
               NORMAL_TEXT, colors.dim);
  }
}

// Footer

void draw_footer(const painter &paint, view_state &state, view_result &result) {
  const palette &colors = paint.colors();
  paint.double_line(34, 1066, 673, colors.border);

  const bool keep_open = has_option(state.options, option::keep_launcher);
  if (draw_checkbox(paint, "keep", {34, 684, 232, 705}, "Keep this window open",
                    keep_open, colors.option, colors.main)) {
    set_option(state.options, option::keep_launcher, !keep_open);
  }
  if (draw_checkbox(paint, "effects", {34, 707, 232, 728}, "Screen effects",
                    state.look.effects, colors.option, colors.main)) {
    state.look.effects = !state.look.effects;
    result.look_changed = true;
  }

  paint.text(509, 706, "COLOR", NORMAL_TEXT, colors.dim);
  const auto choose = [&](const theme value, const char *label,
                          const rectangle &area) {
    if (draw_choice(paint, label, area, label, state.look.colors == value) &&
        state.look.colors != value) {
      state.look.colors = value;
      result.look_changed = true;
    }
  };
  choose(theme::green, "GREEN", {553, 691, 615, 721});
  choose(theme::amber, "AMBER", {623, 691, 685, 721});

  constexpr rectangle EXIT_AREA{719, 684, 825, 728};
  const control exit = add_control(paint, "exit", EXIT_AREA);
  if (exit.hovered) {
    paint.fill(EXIT_AREA, with_alpha(colors.main, 30));
  }
  paint.outline(EXIT_AREA, colors.border);
  paint.draw_icon(743, 706, ICON_POWER, colors.main);
  paint.text(766, 706, "EXIT", LARGE_TEXT - 1, colors.main);
  draw_focus(paint, EXIT_AREA, exit);
  result.exit |= exit.pressed;

  constexpr rectangle LAUNCH_AREA{839, 684, 1066, 728};
  const control launch = add_control(paint, "launch", LAUNCH_AREA);
  if (state.first_frame) {
    ImGui::SetItemDefaultFocus();
  }
  paint.glow(LAUNCH_AREA, colors.main);
  paint.fill(LAUNCH_AREA, launch.hovered ? colors.highlight : colors.main);
  constexpr std::string_view LABEL = "LAUNCH";
  constexpr float LABEL_SIZE = 21;
  constexpr float LABEL_SPACING = 4;
  constexpr float ICON_SPACE = 24;
  const float width =
      ICON_SPACE + paint.text_width(LABEL, LABEL_SIZE, true, LABEL_SPACING);
  const float left = (LAUNCH_AREA.left + LAUNCH_AREA.right - width) / 2;
  paint.draw_icon(left, 706, ICON_PLAY, colors.background);
  paint.spaced_text(left + ICON_SPACE, 706, LABEL, LABEL_SIZE,
                    colors.background, LABEL_SPACING, true, false);
  draw_focus(paint, LAUNCH_AREA, launch);
  result.launch |= launch.pressed;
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
                                IM_COL32(0, 0, 0, 70));
  }

  constexpr ImU32 DARK = IM_COL32(0, 0, 0, 130);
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
  ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 7 * scale);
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
    draw_header(paint);
    draw_name_box(paint, state, fonts);
    paint.double_line(34, 1066, 148, colors.border);
    draw_option_groups(paint, state);
    draw_library(paint, state, get_preview);
    draw_footer(paint, state, result);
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
