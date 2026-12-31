#include <std_include.hpp>

#include <cstdarg>
#include <cstdint>
#include <loader/component_loader.hpp>

#include "command.hpp"
#include "network.hpp"

#include <game/utils.hpp>

#include <utils/concurrency.hpp>
#include <utils/hook.hpp>
#include <utils/io.hpp>
#include <utils/string.hpp>

namespace game_log {
namespace {
utils::concurrency::container<std::unordered_set<game::net::netadr_t>>
    recipients;

void edit_recipients(const command::params &params, const bool add) {
  const auto address = network::address_from_string(params[1]);
  if (params.size() != 2 || !network::is_ip_address(address) ||
      address.addr == 0 || !std::strchr(params[1], ':')) {
    game::println("Usage: {} <ip:port>", params[0]);
    return;
  }

  recipients.access([&](auto &list) {
    if (add) {
      list.insert(address);
    } else {
      list.erase(address);
    }
  });
}

void list_recipients() {
  recipients.access([](const auto &list) {
    game::println("The game log is sent to {} address(es)", list.size());
    for (const auto &address : list) {
      game::println("  {}", network::address_to_string(address));
    }
  });
}

void g_scr_log_print() {
  char string[1024]{};
  std::size_t i_string_len = 0;

  const auto i_num_parms =
      game::scr::Scr_GetNumParam(game::scr::scriptInstance_t::SERVER);
  for (std::uint32_t i = 0; i < i_num_parms; ++i) {
    const auto *psz_token =
        game::scr::Scr_GetString(game::scr::scriptInstance_t::SERVER, i);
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

inline const char *get_g_log_val() {
  if (*game::g_log) {
    return game::g_log->get_cstring();
  }

  return nullptr;
}

void g_log_printf_stub(const char *fmt, ...) {
  char va_buffer[0x400] = {0};

  va_list ap;
  va_start(ap, fmt);
  vsnprintf_s(va_buffer, _TRUNCATE, fmt, ap);
  va_end(ap);

  const char *g_log_val = get_g_log_val();
  const char *file = g_log_val ? g_log_val : "games_mp.log";
  const int32_t time = *game::level::level_time / 1000;

  const std::string line = utils::string::va(
      "%3i:%i%i %s", time / 60, time % 60 / 10, time % 60 % 10, va_buffer);

  utils::io::write_file(file, line, true);
  recipients.access([&](const auto &list) {
    for (const auto &address : list) {
      network::send_data(address, line);
    }
  });
}

game::EngineDependentDvar register_g_log_stub() {
  return game::register_dvar_string("g_log", "games_mp.log",
                                    game::dvarFlags_e::NONE, "Log file path");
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

    command::add("g_log_add", [](const command::params &params) {
      edit_recipients(params, true);
    });
    command::add("g_log_del", [](const command::params &params) {
      edit_recipients(params, false);
    });
    command::add("g_log_list", list_recipients);
  }
};
} // namespace game_log

REGISTER_COMPONENT(game_log::component)
