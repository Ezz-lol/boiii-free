#include <std_include.hpp>

#include "launcher.hpp"
#include "launcher_window.hpp"

#include <utils/flags.hpp>
#include <utils/nt.hpp>
#include <utils/properties.hpp>

// In case of clangd compilation
#if __has_include(<version.h>)
#include "version.h"
#else
#ifndef SHORTVERSION
#define SHORTVERSION "0"
#endif
#endif

#include <format>

namespace launcher {
namespace {
std::wstring to_wide(const std::string_view text) {
  if (text.empty()) {
    return {};
  }
  const int32_t length = static_cast<int32_t>(text.size());
  std::wstring result(
      MultiByteToWideChar(CP_UTF8, 0, text.data(), length, nullptr, 0), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), length, result.data(),
                      static_cast<int32_t>(result.size()));
  return result;
}

void show_message(const HWND window, const std::string_view message) {
  MessageBoxW(window, to_wide(message).c_str(), L"BOIII", MB_OK | MB_ICONERROR);
}

// Launching

option_set get_active_options() {
  option_set result;
  for (const option_info &info : LAUNCH_OPTIONS) {
    set_option(result, info.id, utils::flags::has_flag(info.name));
  }
  return result;
}

std::vector<std::wstring> get_process_arguments() {
  std::vector<std::wstring> result;
  int32_t count = 0;
  LPWSTR *const arguments = CommandLineToArgvW(GetCommandLineW(), &count);
  if (arguments != nullptr) {
    result.assign(arguments + std::min(count, 1), arguments + count);
    LocalFree(arguments);
  }
  return result;
}

// Starts this same exe again, since most options are read before the game loads
bool start_process(const option_set &options) {
  const std::wstring exe = utils::nt::library::get_by_address(start_process)
                               .get_path()
                               .make_preferred()
                               .wstring();
  std::wstring command_line =
      build_command_line(exe, get_process_arguments(), options);
  std::wstring title = to_wide("BOIII Free Audited V" SHORTVERSION);

  STARTUPINFOW startup_info{};
  startup_info.cb = sizeof(startup_info);
  startup_info.lpTitle = title.data();
  PROCESS_INFORMATION process_info{};
  if (!CreateProcessW(
          exe.c_str(), command_line.data(), nullptr, nullptr, FALSE,
          has_option(options, option::noconsole) ? 0 : CREATE_NEW_CONSOLE,
          nullptr, game::get_game_path().c_str(), &startup_info,
          &process_info)) {
    return false;
  }
  CloseHandle(process_info.hThread);
  CloseHandle(process_info.hProcess);
  return true;
}

launch_result launch(const HWND window, view_state &state,
                     const option_set &active_options) {
  const std::optional<std::string> name =
      validate_player_name(state.player_name.data());
  if (!name) {
    show_message(window,
                 "Player name must be 1 to 16 characters: unaccented letters, "
                 "digits, spaces and common punctuation.");
    state.focus_name = true;
    return launch_result::stay_open;
  }
  const option_set options = state.options;
  utils::properties::store("playerName", *name);
  utils::properties::store("launchOptions", format_options(options));

  const bool keep_open = has_option(options, option::keep_launcher);
  if (!keep_open && options == active_options) {
    return launch_result::start_game;
  }
  if (!start_process(options)) {
    show_message(window, std::format("Could not start BOIII (error {}).",
                                     GetLastError()));
    return launch_result::stay_open;
  }
  return keep_open ? launch_result::stay_open : launch_result::close;
}

std::string load_player_name() {
  std::string name =
      sanitize_player_name(utils::properties::load("playerName").value_or(""));
  if (name.empty()) {
    name = sanitize_player_name(utils::nt::get_user_name());
  }
  if (name.empty()) {
    name = "Unknown Soldier";
  }
  return name;
}

void store_appearance(const appearance &look) {
  utils::properties::store("launcherTheme", theme_name(look.colors));
  utils::properties::store("launcherEffects", effects_name(look.effects));
}
} // namespace

bool run() {
  view_state state{};
  state.version = SHORTVERSION;
  // At most MAX_PLAYER_NAME_LENGTH bytes, and the rest stays zero
  std::ranges::copy(load_player_name(), state.player_name.begin());

  const option_set active_options = get_active_options();
  state.options =
      parse_options(utils::properties::load("launchOptions").value_or("")) |
      active_options;
  state.look = parse_appearance(utils::properties::load("launcherTheme"),
                                utils::properties::load("launcherEffects"));

  // Items subscribed to in Steam are next to the game in the same library
  const std::filesystem::path &game_path = game::get_game_path();
  state.items =
      list_installed_items(game_path / "usermaps", game_path / "mods",
                           game_path.parent_path().parent_path() / "workshop" /
                               "content" / game::APP_ID_STR,
                           game_path / "zone");

  return show_window(state, {
                                [&](const HWND window) {
                                  return launch(window, state, active_options);
                                },
                                [&] { store_appearance(state.look); },
                            });
}
} // namespace launcher
