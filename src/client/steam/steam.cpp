#include <std_include.hpp>

#include "steam.hpp"

#include <utils/flags.hpp>
#include <utils/nt.hpp>

#include "../component/steam_proxy.hpp"

namespace steam {
uint64_t callbacks::call_id_ = 0;
std::recursive_mutex callbacks::mutex_;
std::map<uint64_t, bool> callbacks::calls_;
std::map<uint64_t, callbacks::base *> callbacks::result_handlers_;
std::vector<callbacks::result> callbacks::results_;
std::vector<callbacks::base *> callbacks::callback_list_;

uint64_t callbacks::register_call() {
  std::scoped_lock<std::recursive_mutex> _(mutex_);
  calls_[++call_id_] = false;
  return call_id_;
}

void callbacks::register_callback(base *handler, const int32_t callback) {
  std::scoped_lock<std::recursive_mutex> _(mutex_);
  handler->set_i_callback(callback);
  callback_list_.push_back(handler);
}

void callbacks::unregister_callback(base *handler) {
  std::scoped_lock<std::recursive_mutex> _(mutex_);
  for (auto i = callback_list_.begin(); i != callback_list_.end();) {
    if (*i == handler) {
      i = callback_list_.erase(i);
    } else {
      ++i;
    }
  }
}

void callbacks::register_call_result(const uint64_t call, base *result) {
  std::scoped_lock<std::recursive_mutex> _(mutex_);
  result_handlers_[call] = result;
}

void callbacks::unregister_call_result(const uint64_t call, base * /*result*/) {
  std::scoped_lock<std::recursive_mutex> _(mutex_);
  const auto i = result_handlers_.find(call);
  if (i != result_handlers_.end()) {
    result_handlers_.erase(i);
  }
}

void callbacks::return_call(void *data, const int32_t size, const int32_t type,
                            const uint64_t call) {
  std::scoped_lock<std::recursive_mutex> _(mutex_);

  result result{};
  result.call = call;
  result.data = data;
  result.size = size;
  result.type = type;

  calls_[call] = true;

  results_.emplace_back(result);
}

void callbacks::run_callbacks() {
  std::scoped_lock<std::recursive_mutex> _(mutex_);

  for (const auto &result : results_) {
    if (result_handlers_.contains(result.call)) {
      result_handlers_[result.call]->run(result.data, false, result.call);
    }

    for (const auto &callback : callback_list_) {
      if (callback && callback->get_i_callback() == result.type) {
        callback->run(result.data, false, 0);
      }
    }

    if (result.data) {
      free(result.data);
    }
  }

  results_.clear();
}

bool SteamAPI_RestartAppIfNecessary() { return false; }

bool SteamAPI_Init() {
  const std::filesystem::path steam_path = get_steam_install_path();
  if (steam_path.empty())
    return true;

  ::utils::nt::library::load(steam_path / "tier0_s64.dll");
  ::utils::nt::library::load(steam_path / "vstdlib_s64.dll");
  ::utils::nt::library::load(steam_path / "gameoverlayrenderer64.dll");
  ::utils::nt::library::load(steam_path / "steamclient64.dll");

  steam_proxy::initialize();

  return true;
}

void SteamAPI_RegisterCallResult(callbacks::base *result, const uint64_t call) {
  callbacks::register_call_result(call, result);
}

void SteamAPI_RegisterCallback(callbacks::base *handler,
                               const int32_t callback) {
  callbacks::register_callback(handler, callback);
}

void SteamAPI_RunCallbacks() { callbacks::run_callbacks(); }

void SteamAPI_Shutdown() {}

void SteamAPI_UnregisterCallResult(callbacks::base *result,
                                   const uint64_t call) {
  callbacks::unregister_call_result(call, result);
}

void SteamAPI_UnregisterCallback(callbacks::base *handler) {
  callbacks::unregister_callback(handler);
}

namespace {
constexpr wchar_t steam_registry_key[] = L"Software\\Valve\\Steam";

std::filesystem::path read_steam_registry_path(HKEY root, const wchar_t *value,
                                               DWORD view, const char *source) {
  constexpr DWORD max_path_bytes = 32768 * sizeof(wchar_t);
  // REG_EXPAND_SZ is expanded to REG_SZ by RegGetValueW.
  const DWORD flags = view | RRF_RT_REG_SZ;
  DWORD size = 0;
  LSTATUS status = RegGetValueW(root, steam_registry_key, value, flags, nullptr,
                                nullptr, &size);
  if (status != ERROR_SUCCESS) {
    game::trace("[Steam] {}: registry query failed ({})", source, status);
    return {};
  }

  // The value may change between the size query and the actual read.
  for (int attempt = 0; attempt < 3; ++attempt) {
    if (size == 0 || size > max_path_bytes || size % sizeof(wchar_t) != 0) {
      game::trace("[Steam] {}: invalid registry value size", source);
      return {};
    }

    std::wstring buffer(size / sizeof(wchar_t), L'\0');
    DWORD length = size;
    status = RegGetValueW(root, steam_registry_key, value, flags, nullptr,
                          buffer.data(), &length);
    if (status == ERROR_MORE_DATA && length > size) {
      size = length;
      continue;
    }
    if (status != ERROR_SUCCESS) {
      game::trace("[Steam] {}: registry read failed ({})", source, status);
      return {};
    }
    if (length < sizeof(wchar_t) || length > size ||
        length % sizeof(wchar_t) != 0) {
      game::trace("[Steam] {}: invalid registry string size", source);
      return {};
    }

    buffer.resize(length / sizeof(wchar_t));
    const auto end = buffer.find(L'\0');
    if (end == std::wstring::npos || end == 0 ||
        buffer.find_first_not_of(L'\0', end) != std::wstring::npos) {
      game::trace("[Steam] {}: invalid registry string", source);
      return {};
    }
    buffer.resize(end);

    std::filesystem::path path(buffer);
    if (!path.is_absolute()) {
      game::trace("[Steam] {}: installation path is not absolute", source);
      return {};
    }
    path.make_preferred();
    return path;
  }

  game::trace("[Steam] {}: registry value changed during read", source);
  return {};
}

bool is_steam_executable(const std::filesystem::path &path) {
  std::error_code ec;
  return !path.empty() &&
         _wcsicmp(path.filename().c_str(), L"steam.exe") == 0 &&
         std::filesystem::is_regular_file(path, ec);
}

std::filesystem::path read_user_steam_executable() {
  auto path = read_steam_registry_path(HKEY_CURRENT_USER, L"SteamExe", 0,
                                       "HKCU SteamExe");
  if (is_steam_executable(path)) {
    return path;
  }
  if (!path.empty()) {
    game::trace("[Steam] HKCU SteamExe: executable is missing or invalid");
  }
  return {};
}
} // namespace

std::filesystem::path get_steam_install_path() {
  static std::mutex mutex;
  static std::filesystem::path install_path;
  const std::scoped_lock lock(mutex);
  if (!install_path.empty()) {
    return install_path;
  }

  const std::tuple<HKEY, const wchar_t *, DWORD, const char *> keys[] = {
      {HKEY_LOCAL_MACHINE, L"InstallPath", RRF_SUBKEY_WOW6432KEY,
       "HKLM 32-bit InstallPath"},
      {HKEY_LOCAL_MACHINE, L"InstallPath", RRF_SUBKEY_WOW6464KEY,
       "HKLM 64-bit InstallPath"},
      {HKEY_CURRENT_USER, L"SteamPath", 0, "HKCU SteamPath"},
  };
  for (const auto &[root, value, view, source] : keys) {
    auto path = read_steam_registry_path(root, value, view, source);
    if (path.empty()) {
      continue;
    }
    if (is_steam_executable(path / L"steam.exe")) {
      install_path = std::move(path);
      game::trace("[Steam] {}: installation detected", source);
      return install_path;
    }
    game::trace("[Steam] {}: steam.exe is missing or invalid", source);
  }

  const auto executable = read_user_steam_executable();
  if (!executable.empty()) {
    install_path = executable.parent_path();
    game::trace("[Steam] HKCU SteamExe: installation detected");
  } else {
    game::trace("[Steam] No valid Steam installation found");
  }
  return install_path;
}

std::filesystem::path get_steam_executable_path() {
  // Preserve the per-user executable preference when launching Steam.
  auto executable = read_user_steam_executable();
  if (!executable.empty()) {
    return executable;
  }
  const auto install_path = get_steam_install_path();
  if (install_path.empty()) {
    return {};
  }
  return install_path / L"steam.exe";
}

const char *SteamAPI_GetSteamInstallPath() {
  // Preserve the legacy ANSI export. Internal callers use the native path.
  static std::mutex mutex;
  static std::string install_path;
  const std::scoped_lock lock(mutex);
  if (!install_path.empty()) {
    return install_path.c_str();
  }

  const auto path = get_steam_install_path();
  if (path.empty()) {
    return "";
  }

  const UINT code_page = GetACP();
  const bool unicode_code_page = code_page == CP_UTF8 || code_page == 54936;
  const DWORD flags =
      unicode_code_page ? WC_ERR_INVALID_CHARS : WC_NO_BEST_FIT_CHARS;
  BOOL used_default = FALSE;
  BOOL *used_default_ptr = unicode_code_page ? nullptr : &used_default;
  const int length = WideCharToMultiByte(code_page, flags, path.c_str(), -1,
                                         nullptr, 0, nullptr, used_default_ptr);
  if (length <= 0 || used_default) {
    return "";
  }

  std::string buffer(static_cast<size_t>(length), '\0');
  used_default = FALSE;
  if (WideCharToMultiByte(code_page, flags, path.c_str(), -1, buffer.data(),
                          length, nullptr, used_default_ptr) != length ||
      used_default) {
    return "";
  }
  buffer.pop_back();
  install_path = std::move(buffer);
  return install_path.c_str();
}

void *SteamGameServer_GetHSteamPipe() { return reinterpret_cast<void *>(1); }

void *SteamGameServer_GetHSteamUser() { return reinterpret_cast<void *>(1); }

void *SteamAPI_GetHSteamUser() { return reinterpret_cast<void *>(1); }

void *SteamAPI_GetHSteamPipe() { return reinterpret_cast<void *>(1); }

void *SteamInternal_CreateInterface(const char *interfacename) {
  if (std::string(interfacename) == "SteamClient017") {
    static client c;
    return &c;
  }

  return nullptr;
}

bool SteamInternal_GameServer_Init() { return true; }

bool SteamGameServer_Init() { return true; }

void SteamGameServer_RunCallbacks() {}

void SteamGameServer_Shutdown() {}

friends *SteamFriends() {
  static friends friends;
  return &friends;
}

matchmaking *SteamMatchmaking() {
  static matchmaking matchmaking;
  return &matchmaking;
}

game_server *SteamGameServer() {
  static game_server game_server;
  return &game_server;
}

networking *SteamNetworking() {
  static networking networking;
  return &networking;
}

remote_storage *SteamRemoteStorage() {
  static remote_storage remote_storage;
  return &remote_storage;
}

user *SteamUser() {
  static user user;
  return &user;
}

utils *SteamUtils() {
  static utils utils;
  return &utils;
}

apps *SteamApps() {
  static apps apps;
  return &apps;
}

user_stats *SteamUserStats() {
  static user_stats user_stats;
  return &user_stats;
}
} // namespace steam
