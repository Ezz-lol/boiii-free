#include <std_include.hpp>

#include "game.hpp"
#include "log.hpp"

#include <utils/flags.hpp>
#include <utils/io.hpp>
#include <utils/properties.hpp>

#include <combaseapi.h>

namespace game {
void show_error(const std::string &text, const std::string &title) {
  if (quiet_crash()) {
    game::println(game::PrintOutput::STDERR, "{}\n{}", title, text);
    trace("[Error]{}\n{}\n", title, text);
  } else if (is_headless()) {
    puts(text.data());
  } else {
    MessageBoxA(nullptr, text.data(), title.data(),
                MB_ICONERROR | MB_SETFOREGROUND | MB_TOPMOST);
  }
}

const std::filesystem::path &get_appdata_path() {
  static const std::filesystem::path appdata_path =
      []() -> std::filesystem::path {
    PWSTR path = nullptr;
    if (FAILED(
            SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &path))) {
      throw std::runtime_error("Failed to read APPDATA path!");
    }

    auto _ = gsl_lite::finally([&path] { CoTaskMemFree(path); });

    // Ensure proper handling of wide character paths
    return std::filesystem::path(path) / L"boiii";
  }();

  return appdata_path;
}

bool is_beta() {
  static const bool beta = [] {
    const bool dedicated =
        utils::flags::has_flag("dedicated") ||
        (!utils::io::file_exists("BlackOps3.exe") &&
         utils::io::file_exists("BlackOps3_UnrankedDedicatedServer.exe"));
    if (dedicated) {
      return utils::flags::has_flag("beta");
    }
    const std::optional<std::string> selected =
        utils::properties::load("selectedVersion");
    return selected && *selected == "beta";
  }();
  return beta;
}

const std::filesystem::path &get_data_path() {
  static const std::filesystem::path data_path =
      get_appdata_path() / (is_beta() ? "beta_data" : "data");
  return data_path;
}

namespace {
std::filesystem::path &game_path_storage() {
  static std::filesystem::path path = std::filesystem::current_path();
  return path;
}

std::filesystem::path &boiii_dir_storage() {
  static std::filesystem::path path = game_path_storage() / "boiii";
  return path;
}
} // namespace

const std::filesystem::path &get_game_path() { return game_path_storage(); }

const std::filesystem::path &get_boiii_dir_path() {
  return boiii_dir_storage();
}

bool set_game_path(const std::filesystem::path &path) {
  std::error_code ec;
  std::filesystem::current_path(path, ec);
  if (ec) {
    return false;
  }
  game_path_storage() = std::filesystem::current_path(ec);
  boiii_dir_storage() = game_path_storage() / "boiii";
  return true;
}
} // namespace game
