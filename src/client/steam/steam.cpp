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

std::filesystem::path get_steam_install_path() {
  static std::mutex mutex;
  static std::filesystem::path install_path;
  const std::scoped_lock lock(mutex);
  if (!install_path.empty()) {
    return install_path;
  }

  const std::tuple<HKEY, const wchar_t *, const wchar_t *> keys[] = {
      {HKEY_LOCAL_MACHINE, L"Software\\WOW6432Node\\Valve\\Steam",
       L"InstallPath"},
      {HKEY_LOCAL_MACHINE, L"Software\\Valve\\Steam", L"InstallPath"},
      {HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath"},
  };
  for (const auto &[root, key, value] : keys) {
    wchar_t buffer[MAX_PATH]{};
    DWORD size = sizeof(buffer);
    if (RegGetValueW(root, key, value, RRF_RT_REG_SZ, nullptr, buffer, &size) !=
            ERROR_SUCCESS ||
        !*buffer) {
      continue;
    }
    std::filesystem::path path(buffer);
    std::error_code ec;
    if (std::filesystem::is_regular_file(path / "steam.exe", ec)) {
      install_path = std::move(path.make_preferred());
      break;
    }
  }
  return install_path;
}

const char *SteamAPI_GetSteamInstallPath() {
  static std::string install_path;
  install_path = get_steam_install_path().string();
  return install_path.data();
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
