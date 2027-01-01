#include <std_include.hpp>

#include <game/utils.hpp>
#include <loader/component_loader.hpp>

#if __has_include("version.hpp")
#include "version.hpp"
#else
#ifndef SHORTVERSION
#define SHORTVERSION "0"
#endif
#endif
#include "../../release_version.hpp"

#include <component/console.hpp>
#include <component/nat.hpp>
#include <component/scheduler.hpp>

#include <string>
#include <utils/string.hpp>

namespace dedicated {
namespace info {
namespace {
void set_server_info_in_console_title() {
  const bool sv_running = game::get_sv_running();
  std::string server_name =
      std::string(game::get_live_steam_server_name().value_or(""));
  const char *clean_server_name = game::I_CleanStr(server_name.data());

  if (!sv_running) {
    const char *state =
        nat::joinable_lobby() == "game" ? "Waiting room" : "not running";
    console::set_title(utils::string::va(
        "%s - BOIII V%s - %s", clean_server_name, SHORTVERSION, state));
    return;
  }

  const std::string_view mapname = game::get_mapname().value_or("");

  const std::string window_text = utils::string::va(
      "%s - BOIII V%s on %s [%d/%d] (%d)", clean_server_name, SHORTVERSION,
      mapname.data(), static_cast<int>(game::connected_client_count()),
      static_cast<int>(game::get_max_client_count()),
      static_cast<int>(game::test_client_count()));

  console::set_title(window_text);
}
} // namespace

class component final : public server_component {
  DEFINE_COMPONENT_NAME("info");

public:
  void post_unpack() override {
    scheduler::loop(set_server_info_in_console_title, scheduler::pipeline::main,
                    1s);
  }
};
} // namespace info
} // namespace dedicated
REGISTER_COMPONENT(dedicated::info::component)
