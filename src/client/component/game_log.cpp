#include <std_include.hpp>

#include <cstdarg>
#include <cstdint>
#include <loader/component_loader.hpp>

#include <game/utils.hpp>

#include <utils/hook.hpp>
#include <utils/io.hpp>
#include <utils/string.hpp>

namespace game_log {
namespace {
void g_scr_log_print() {
  char string[1024]{};
  std::size_t i_string_len = 0;

  const auto i_num_parms =
      game::scr::Scr_GetNumParam(game::scr::SCRIPTINSTANCE_SERVER);
  for (std::uint32_t i = 0; i < i_num_parms; ++i) {
    const auto *psz_token =
        game::scr::Scr_GetString(game::scr::SCRIPTINSTANCE_SERVER, i);
    const auto i_token_len = std::strlen(psz_token);

    i_string_len += i_token_len;
    if (i_string_len >= sizeof(string)) {
      // Do not overflow the buffer
      break;
    }

    strncat_s(string, psz_token, _TRUNCATE);
  }

  // Only print if string length > 0
  if (i_string_len > 0) {
    game::G_LogPrintf("%s", string);
  }
}

// Scripts can set g_log and choose what is logged, so it may only name a .log
// file inside the game folder. Empty means that no log is written.
std::string get_log_path() {
  const char *value = *game::g_log ? game::g_log->get_cstring() : nullptr;
  const std::string_view name = value ? value : "games_mp.log";
  if (name.empty()) {
    return {};
  }
  if (name.ends_with(".log") && !name.contains(':') && !name.contains("..") &&
      !name.starts_with('/') && !name.starts_with('\\')) {
    return std::string(name);
  }
  return "games_mp.log";
}

void g_log_printf_stub(const char *fmt, ...) {
  char va_buffer[0x400] = {0};

  va_list ap;
  va_start(ap, fmt);
  vsnprintf_s(va_buffer, _TRUNCATE, fmt, ap);
  va_end(ap);

  const int32_t time = *game::level::level_time / 1000;

  const std::string file = get_log_path();
  if (file.empty()) {
    return;
  }
  utils::io::write_file(file,
                        utils::string::va("%3i:%i%i %s", time / 60,
                                          time % 60 / 10, time % 60 % 10,
                                          va_buffer),
                        true);
}

game::EngineDependentDvar register_g_log_stub() {
  return game::register_dvar_string(
      "g_log", "games_mp.log", game::dvarFlags_e::NONE,
      "Log file path, a .log file in the game folder");
}
} // namespace

class component final : public server_component {
  DEFINE_COMPONENT_NAME("game_log");

public:
  void post_unpack() override {
    // Fix format string vulnerability & make it work
    utils::hook::jump(0x1402D9300_g, g_scr_log_print);
    utils::hook::jump(0x1402A7BB0_g, g_log_printf_stub);

    utils::hook::call(0x1402A82D6_g, register_g_log_stub);

    // G_InitGame: because we changed the dvar g_log from a bool dvar to a
    // string dvar we need to skip a bunch of related code to force it
    utils::hook::jump(0x1402AC00E_g, 0x1402AC061_g, true);
  }
};
} // namespace game_log

REGISTER_COMPONENT(game_log::component)
