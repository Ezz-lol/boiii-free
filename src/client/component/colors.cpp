#include <std_include.hpp>

#include <loader/component_loader.hpp>

#include "name.hpp"

#include <game/symbols/ui/core.hpp>
#include <game/utils.hpp>

#include "auth.hpp"

#include <utils/hook.hpp>
#include <utils/string.hpp>

namespace colors {
namespace {
utils::hook::detour cl_get_client_name_hook;
utils::hook::detour ui_read_char_hook;

constexpr uint8_t ui_palette[10][3] = {
    {0, 0, 0},      {255, 48, 48},  {50, 230, 50},  {255, 224, 0},
    {66, 133, 255}, {0, 217, 255},  {255, 69, 215}, {255, 255, 255},
    {255, 128, 26}, {160, 160, 160}};

bool ui_read_char_stub(const game::LocalClientNum_t local_client,
                       const char **text_ptr, uint32_t *letter,
                       const game::vec4_t *original_color,
                       game::gfx::GfxColor *color, char **button_name,
                       game::gfx::GfxImage **icon_image, uint32_t *cursor) {
  const char *before = text_ptr ? *text_ptr : nullptr;
  const bool result = ui_read_char_hook.invoke<bool>(
      local_client, text_ptr, letter, original_color, color, button_name,
      icon_image, cursor);
  if (!before || !text_ptr || !*text_ptr || !color) {
    return result;
  }
  const auto start = reinterpret_cast<uintptr_t>(before);
  const auto end = reinterpret_cast<uintptr_t>(*text_ptr);
  if (end <= start || end - start > 4096) {
    return result;
  }
  int index = -1;
  for (size_t i = 0; i + 1 < end - start && before[i]; ++i) {
    if (before[i] != '^') {
      continue;
    }
    const char next = before[i + 1];
    if (next == '^') {
      ++i;
    } else if (next >= '0' && next <= '9') {
      index = next - '0';
      ++i;
    }
  }
  if (index >= 0 && index != 7) {
    color->r = ui_palette[index][0];
    color->g = ui_palette[index][1];
    color->b = ui_palette[index][2];
  }
  return result;
}

std::string decode_backtick_colors(const std::string &text) {
  bool has_backtick = false;
  std::string decoded;
  decoded.reserve(text.size() + 2);

  for (size_t i = 0; i < text.size(); ++i) {
    if (i + 1 < text.size() && text[i] == '`' && text[i + 1] >= '0' &&
        text[i + 1] <= '9') {
      decoded += '^';
      decoded += text[i + 1];
      ++i;
      has_backtick = true;
    } else {
      decoded += text[i];
    }
  }

  if (has_backtick) {
    decoded += "^7";
  }

  return decoded;
}

std::optional<int> get_color_for_xuid(const uint64_t xuid) {
  if (xuid == 0xCD02AF6448291209 || xuid == 0x10F0C433E08E1357 ||
      xuid == 0x60E0FEFE42341715 || xuid == 0x1A19A7041188BC2A) {
    return 2;
  }

  return {};
}

std::optional<int> get_color_for_client(const game::ClientNum_t client_num) {
  const game::XUID xuid = auth::get_guid(client_num);
  return get_color_for_xuid(xuid);
}

bool cl_get_client_name_stub(const game::LocalClientNum_t localClientNum,
                             const game::ClientNum_t clientNum, char *buf,
                             const int size, const bool add_clan_name) {
  if (buf == nullptr || size <= 0) {
    return cl_get_client_name_hook.invoke<bool>(localClientNum, clientNum, buf,
                                                size, add_clan_name);
  }

  const bool res = cl_get_client_name_hook.invoke<bool>(
      localClientNum, clientNum, buf, size, add_clan_name);

  std::string packed_name(buf);
  const std::optional<std::string> override_name =
      name::get_name_override(clientNum);
  const std::optional<std::string> override_tag =
      name::get_clan_abbrev_override(clientNum);

  std::string name_part = packed_name;
  std::string tag_part;
  const size_t pipe = packed_name.find('|');
  if (pipe != std::string::npos) {
    name_part = packed_name.substr(0, pipe);
    tag_part = packed_name.substr(pipe + 1);
  }

  if (override_name.has_value()) {
    name_part = *override_name;
  }

  if (override_tag.has_value()) {
    tag_part = *override_tag;
  }

  std::string effective_name = name_part;
  if (!tag_part.empty() && add_clan_name) {
    effective_name += '|';
    effective_name += tag_part;
  }

  const std::string decoded = decode_backtick_colors(effective_name);
  utils::string::copy(buf, size, decoded.c_str());

  if (_ReturnAddress() ==
      reinterpret_cast<void *>(game::select(0x1406A7B56, 0x0))) {
    return res;
  }

  const std::optional<int32_t> color = get_color_for_client(clientNum);
  if (!color) {
    return res;
  }

  const char *val = utils::string::va("^%d%s", *color, buf);
  utils::string::copy(buf, size, val);

  return res;
}
} // namespace

struct component final : client_component {
  DEFINE_COMPONENT_NAME("colors");

  void post_unpack() override {
    ui_read_char_hook.create(game::ui::UI_CoD_ReadCharFromString,
                             ui_read_char_stub);
    cl_get_client_name_hook.create(game::cl::CL_GetClientName,
                                   cl_get_client_name_stub);
  }
};
} // namespace colors

REGISTER_COMPONENT(colors::component)
