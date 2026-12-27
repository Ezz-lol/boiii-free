#include <std_include.hpp>

#include "game.hpp"
#include "log.hpp"

#include <combaseapi.h>

namespace game {
void show_error(const std::string &text, const std::string &title) {
  if (quiet_crash()) {
    fflush(stdout);
    fflush(stderr);

    fprintf(stderr, "%s\n%s\n", title.c_str(), text.c_str());

    fflush(stderr);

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

const std::filesystem::path &get_data_path() {
  static const std::filesystem::path data_path = get_appdata_path() / "data";
  return data_path;
}

const std::filesystem::path &get_game_path() {
  static const std::filesystem::path cwd = std::filesystem::current_path();
  return cwd;
}

const std::filesystem::path &get_boiii_dir_path() {
  static const std::filesystem::path result = get_game_path() / "boiii";
  return result;
}
} // namespace game
