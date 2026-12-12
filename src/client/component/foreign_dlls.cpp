#include <std_include.hpp>

#include "foreign_dlls.hpp"

#include <game/game.hpp>

#include <utils/io.hpp>
#include <utils/string.hpp>

#include <CommCtrl.h>
#include <rapidjson/document.h>

#define XXH_INLINE_ALL
#include <launcher/xxhash.h>

namespace foreign_dlls {
namespace {
constexpr std::string_view KEPT_LIST = "boiii_players/user/kept_dlls.txt";
constexpr std::string_view DISABLED_FOLDER = "boiii/disabled_dlls";

std::filesystem::path system_folder() {
  wchar_t buffer[MAX_PATH]{};
  const UINT length = GetSystemDirectoryW(buffer, MAX_PATH);
  return length && length < MAX_PATH ? std::filesystem::path(buffer)
                                     : std::filesystem::path{};
}

std::string fingerprint(const std::filesystem::path &file) {
  std::error_code error;
  const uintmax_t size = std::filesystem::file_size(file, error);
  return std::format("{}|{}", utils::string::to_lower(file.filename().string()),
                     error ? 0 : size);
}

std::unordered_map<std::string, std::string> game_dll_hashes() {
  std::unordered_map<std::string, std::string> hashes;
  std::string text;
  rapidjson::Document manifest;
  if (!utils::io::read_file(game::get_data_path() / "launcher" /
                                "verification.json",
                            &text) ||
      manifest.Parse(text.c_str()).HasParseError() || !manifest.IsObject() ||
      !manifest.HasMember("files") || !manifest["files"].IsArray()) {
    return hashes;
  }
  for (const rapidjson::Value &entry : manifest["files"].GetArray()) {
    if (!entry.IsArray() || entry.Size() < 3 || !entry[0].IsString() ||
        !entry[2].IsString()) {
      continue;
    }
    const std::string name = utils::string::to_lower(entry[0].GetString());
    if (name.ends_with(".dll") && name.find('/') == std::string::npos) {
      hashes[name] = entry[2].GetString();
    }
  }
  return hashes;
}

std::string file_hash(const std::string &data) {
  const XXH64_hash_t hash = XXH3_64bits(data.data(), data.size());
  const auto *bytes = reinterpret_cast<const uint8_t *>(&hash);
  std::string result;
  for (int i = 0; i < 8; ++i) {
    result += std::format("{:02X}", bytes[i]);
  }
  return result;
}

std::wstring known_patch(const std::filesystem::path &file) {
  std::vector<char> info(GetFileVersionInfoSizeW(file.c_str(), nullptr));
  if (info.empty() ||
      !GetFileVersionInfoW(file.c_str(), 0, static_cast<DWORD>(info.size()),
                           info.data())) {
    return {};
  }
  struct translation {
    WORD language;
    WORD code_page;
  } *translations = nullptr;
  UINT size = 0;
  if (!VerQueryValueW(info.data(), L"\\VarFileInfo\\Translation",
                      reinterpret_cast<void **>(&translations), &size) ||
      size < sizeof(translation)) {
    return {};
  }
  std::wstring text;
  for (const wchar_t *field : {L"ProductName", L"FileDescription"}) {
    wchar_t *value = nullptr;
    if (VerQueryValueW(info.data(),
                       std::format(L"\\StringFileInfo\\{:04x}{:04x}\\{}",
                                   translations->language,
                                   translations->code_page, field)
                           .c_str(),
                       reinterpret_cast<void **>(&value), &size) &&
        value) {
      text += value;
    }
  }
  std::erase(text, L' ');
  std::ranges::transform(text, text.begin(), ::towlower);
  if (text.contains(L"cleanops")) {
    return L"Clean Ops";
  }
  if (text.contains(L"t7patch")) {
    return L"T7Patch";
  }
  return {};
}

std::unordered_set<std::string> read_kept() {
  std::unordered_set<std::string> kept;
  std::string data;
  if (utils::io::read_file(KEPT_LIST, &data)) {
    for (std::string &line : utils::string::split(data, '\n')) {
      std::erase(line, '\r');
      if (!line.empty()) {
        kept.insert(line);
      }
    }
  }
  return kept;
}

void remember_kept(const std::string &entry) {
  utils::io::write_file(KEPT_LIST, entry + "\n", true);
}

struct found_dll {
  std::filesystem::path file;
  std::wstring patch;
};

bool ask_disable(const std::vector<found_dll> &files) {
  constexpr int DISABLE_BUTTON = 100;
  constexpr int KEEP_BUTTON = 101;
  const bool single = files.size() == 1;
  const TASKDIALOG_BUTTON buttons[] = {
      {.nButtonID = DISABLE_BUTTON,
       .pszButtonText =
           single ? L"Disable it\nMoves it to boiii\\disabled_dlls, so you can "
                    L"put it back later."
                  : L"Disable them\nMoves them to boiii\\disabled_dlls, so you "
                    L"can put them back later."},
      {.nButtonID = KEEP_BUTTON,
       .pszButtonText =
           single ? L"Keep using it\nYou will not be asked again for this file."
                  : L"Keep using them\nYou will not be asked again for these "
                    L"files."},
  };

  std::wstring names;
  bool has_patch = false;
  for (const found_dll &dll : files) {
    names += L"\n    " + dll.file.filename().wstring();
    if (!dll.patch.empty()) {
      names += L" (" + dll.patch + L")";
      has_patch = true;
    }
  }
  const found_dll &first = files.front();
  const std::wstring headline =
      single ? L"'" + first.file.filename().wstring() + L"' is " +
                   (first.patch.empty() ? L"not part of the game" : first.patch)
             : std::to_wstring(files.size()) +
                   L" files in the game folder are not part of the game";
  std::wstring content =
      std::wstring(single ? L"This file in the game folder is"
                          : L"These files in the game folder are") +
      L" not part of BOIII or Black Ops III:" + names +
      L"\n\nThe game loads DLL files from its folder automatically. Files like "
      L"this come from mod loaders, overlays, patches, pirated copies of the "
      L"game or malware, and they can stop the game from starting or make it "
      L"crash.";
  if (has_patch) {
    content += L"\n\nClean Ops and T7Patch are security patches for the Steam "
               L"version of the game. BOIII has its own protections, so they "
               L"are not needed, and outdated versions can stop BOIII from "
               L"starting.";
  }

  TASKDIALOGCONFIG config{};
  config.cbSize = sizeof(config);
  config.dwFlags = TDF_USE_COMMAND_LINKS | TDF_SIZE_TO_CONTENT;
  config.pszWindowTitle = L"BOIII";
  config.pszMainIcon = TD_WARNING_ICON;
  config.pszMainInstruction = headline.c_str();
  config.pszContent = content.c_str();
  config.pButtons = buttons;
  config.cButtons = static_cast<UINT>(std::size(buttons));
  config.nDefaultButton = DISABLE_BUTTON;

  int pressed = KEEP_BUTTON;
  return SUCCEEDED(TaskDialogIndirect(&config, &pressed, nullptr, nullptr)) &&
         pressed == DISABLE_BUTTON;
}

bool disable(const std::filesystem::path &file) {
  const std::filesystem::path folder = game::get_game_path() / DISABLED_FOLDER;
  std::error_code error;
  std::filesystem::create_directories(folder, error);
  std::filesystem::rename(file, folder / file.filename(), error);
  return !error;
}
} // namespace

void check() {
  if (game::is_headless()) {
    return;
  }
  const std::filesystem::path system = system_folder();
  if (system.empty()) {
    return;
  }

  const std::unordered_set<std::string> kept = read_kept();
  const std::unordered_map<std::string, std::string> game_dlls =
      game_dll_hashes();
  std::vector<found_dll> found;
  std::error_code error;
  for (const auto &entry :
       std::filesystem::directory_iterator(game::get_game_path(), error)) {
    const std::filesystem::path &file = entry.path();
    const std::u8string utf8 = file.filename().u8string();
    const std::string name =
        utils::string::to_lower(std::string(utf8.begin(), utf8.end()));
    std::string data;
    if (!name.ends_with(".dll") || !entry.is_regular_file(error) ||
        kept.contains(fingerprint(file)) ||
        !utils::io::read_file(file, &data)) {
      continue;
    }
    const auto game_dll = game_dlls.find(name);
    const bool is_game_file =
        game_dlls.empty() ? !utils::io::file_exists(system / file.filename())
                          : game_dll != game_dlls.end() &&
                                game_dll->second == file_hash(data);
    if (!is_game_file) {
      found.push_back({file, known_patch(file)});
    }
  }
  if (found.empty()) {
    return;
  }

  const bool disable_files = ask_disable(found);
  for (const found_dll &dll : found) {
    if (!disable_files || !disable(dll.file)) {
      remember_kept(fingerprint(dll.file));
    }
  }
}
} // namespace foreign_dlls
