#include <std_include.hpp>

#include <loader/component_loader.hpp>

#include "name.hpp"

#include <game/settings.hpp>
#include <game/utils.hpp>

#include "auth.hpp"
#include "scheduler.hpp"

#include <utils/hook.hpp>
#include <utils/string.hpp>

namespace colors {
namespace {
utils::hook::detour cl_get_client_name_hook;

using palette = std::array<game::vec4<uint8_t>, 6>;

constexpr int32_t BOIII_PALETTE = 1;
constexpr std::array<palette, 3> PALETTES{{{{{255, 51, 51, 255},
                                             {0, 255, 0, 255},
                                             {255, 255, 128, 255},
                                             {0, 0, 255, 255},
                                             {0, 255, 255, 255},
                                             {255, 92, 255, 255}}},
                                           {{{255, 49, 49, 255},
                                             {134, 192, 0, 255},
                                             {255, 173, 34, 255},
                                             {0, 135, 193, 255},
                                             {32, 197, 255, 255},
                                             {151, 80, 221, 255}}},
                                           {{{255, 48, 48, 255},
                                             {50, 230, 50, 255},
                                             {255, 224, 0, 255},
                                             {66, 133, 255, 255},
                                             {0, 217, 255, 255},
                                             {255, 69, 215, 255}}}}};

void apply_palette(game::EngineDependentDvarMut dvar) {
  const palette &colors = PALETTES[dvar.get_int()];
  for (size_t i = 0; i < colors.size(); ++i) {
    const auto &color = colors[i];
    utils::hook::set(&(*game::cl::color_table_bytes)[i + 1], color);
    utils::hook::set(&(*game::cl::color_table)[i + 1],
                     game::vec4_t{color.r / 255.0f, color.g / 255.0f,
                                  color.b / 255.0f, 1.0f});
  }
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
    static game::EngineDependentDvarMut dvar;
    dvar = game::register_dvar_int(
        game::TEXT_PALETTE_DVAR, BOIII_PALETTE, 0, PALETTES.size() - 1,
        game::dvarFlags_e::ARCHIVE,
        "Text colors: 0 = Black Ops III, 1 = BOIII, 2 = Vivid");
    scheduler::once(
        [] {
          apply_palette(dvar);
          game::Dvar_SetModifiedCallback(dvar, apply_palette);
        },
        scheduler::pipeline::dvars_loaded);
    cl_get_client_name_hook.create(game::cl::CL_GetClientName,
                                   cl_get_client_name_stub);
  }
};
} // namespace colors

REGISTER_COMPONENT(colors::component)
