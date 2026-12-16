#include <std_include.hpp>

#include "steam_account.hpp"

#include <game/game.hpp>
#include <steam/interface.hpp>
#include <steam/steam.hpp>

#include <TlHelp32.h>

#include <utils/flags.hpp>
#include <utils/nt.hpp>
#include <utils/properties.hpp>
#include <utils/string.hpp>

namespace steam_account {
namespace {
constexpr int32_t MAX_CLOUD_FILE_SIZE = 64 * 1024;
constexpr auto RETRY_INTERVAL = 10s;

struct session_state {
  utils::nt::library client_module{static_cast<HMODULE>(nullptr)};
  steam::client *client{};
  steam::HSteamPipe pipe{};
  steam::HSteamUser user{};
  void *apps{};
  void *storage{};
  void *user_iface{};
  void *friends{};
  std::optional<bool> owns{};
  std::chrono::steady_clock::time_point next_attempt{};
};

std::recursive_mutex session_mutex;
session_state session{};

void **vtable(void *iface) { return *static_cast<void ***>(iface); }

__declspec(noinline) bool seh_bool_u32(void *iface, const size_t index,
                                       const uint32_t value, bool *out) {
  __try {
    *out = reinterpret_cast<bool (*)(void *, uint32_t)>(vtable(iface)[index])(
        iface, value);
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

__declspec(noinline) bool seh_bool(void *iface, const size_t index, bool *out) {
  __try {
    *out = reinterpret_cast<bool (*)(void *)>(vtable(iface)[index])(iface);
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

__declspec(noinline) bool seh_steam_id(void *iface, const size_t index,
                                       uint64_t *out) {
  __try {
    reinterpret_cast<uint64_t *(*)(void *, uint64_t *)>(vtable(iface)[index])(
        iface, out);
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

__declspec(noinline) bool seh_string(void *iface, const size_t index,
                                     const char **out) {
  __try {
    *out =
        reinterpret_cast<const char *(*)(void *)>(vtable(iface)[index])(iface);
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

__declspec(noinline) bool seh_file_write(void *iface, const char *name,
                                         const void *data, const int32_t size,
                                         bool *out) {
  __try {
    *out =
        reinterpret_cast<bool (*)(void *, const char *, const void *, int32_t)>(
            vtable(iface)[0])(iface, name, data, size);
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

__declspec(noinline) bool seh_file_read(void *iface, const char *name,
                                        void *buffer, const int32_t size,
                                        int32_t *out) {
  __try {
    *out = reinterpret_cast<int32_t (*)(void *, const char *, void *, int32_t)>(
        vtable(iface)[1])(iface, name, buffer, size);
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

__declspec(noinline) bool seh_file_exists(void *iface, const char *name,
                                          bool *out) {
  __try {
    *out = reinterpret_cast<bool (*)(void *, const char *)>(vtable(iface)[13])(
        iface, name);
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

__declspec(noinline) bool seh_file_size(void *iface, const char *name,
                                        int32_t *out) {
  __try {
    *out = reinterpret_cast<int32_t (*)(void *, const char *)>(
        vtable(iface)[15])(iface, name);
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

void *load_client_engine(const utils::nt::library &module) {
  for (int i = 1; i <= 999; ++i) {
    const std::string name =
        utils::string::va("CLIENTENGINE_INTERFACE_VERSION%03i", i);
    void *const engine =
        module.invoke<void *>("CreateInterface", name.data(), nullptr);
    if (engine)
      return engine;
  }
  return nullptr;
}

void bind_pipe_to_game(const utils::nt::library &module,
                       const steam::HSteamPipe pipe) {
  try {
    steam::interface engine = load_client_engine(module);
    if (!engine)
      return;
    steam::interface client_utils = engine.invoke<void *>(14, pipe);
    if (client_utils)
      client_utils.invoke<void>("SetAppIDForCurrentPipe", game::APP_ID, false);
  } catch (...) {
  }
}

void close_session() {
  if (session.client && session.pipe) {
    if (session.user)
      session.client->ReleaseUser(session.pipe, session.user);
    session.client->BReleaseSteamPipe(session.pipe);
  }
  session.client = nullptr;
  session.pipe = 0;
  session.user = 0;
  session.apps = nullptr;
  session.storage = nullptr;
  session.user_iface = nullptr;
  session.friends = nullptr;
}

std::filesystem::path steam_folder() {
  wchar_t buffer[MAX_PATH]{};
  DWORD size = sizeof(buffer);
  std::error_code ec;
  if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam\\ActiveProcess",
                   L"SteamClientDll64", RRF_RT_REG_SZ, nullptr, buffer,
                   &size) == ERROR_SUCCESS &&
      *buffer && std::filesystem::exists(buffer, ec)) {
    return std::filesystem::path(buffer).parent_path();
  }
  const char *install_path = steam::SteamAPI_GetSteamInstallPath();
  if (!install_path || !*install_path)
    return {};
  return install_path;
}

bool open_session() {
  if (session.client && session.user)
    return true;
  if (!is_enabled())
    return false;

  const auto now = std::chrono::steady_clock::now();
  if (now < session.next_attempt)
    return false;
  session.next_attempt = now + RETRY_INTERVAL;

  const std::filesystem::path steam_path = steam_folder();
  if (steam_path.empty())
    return false;

  if (!session.client_module) {
    utils::nt::library::load(steam_path / "tier0_s64.dll");
    utils::nt::library::load(steam_path / "vstdlib_s64.dll");
    session.client_module =
        utils::nt::library::load(steam_path / "steamclient64.dll");
    if (!session.client_module)
      return false;
  }

  SetEnvironmentVariableA("SteamAppId", game::APP_ID_STR.data());
  SetEnvironmentVariableA("SteamGameId", game::APP_ID_STR.data());

  session.client = session.client_module.invoke<steam::client *>(
      "CreateInterface", "SteamClient017", nullptr);
  if (!session.client)
    return false;

  session.pipe = session.client->CreateSteamPipe();
  if (!session.pipe) {
    session.client = nullptr;
    return false;
  }

  session.user = session.client->ConnectToGlobalUser(session.pipe);
  if (!session.user) {
    close_session();
    return false;
  }

  bind_pipe_to_game(session.client_module, session.pipe);

  session.apps = session.client->GetISteamApps(
      session.user, session.pipe, "STEAMAPPS_INTERFACE_VERSION008");
  session.storage = session.client->GetISteamRemoteStorage(
      session.user, session.pipe, "STEAMREMOTESTORAGE_INTERFACE_VERSION014");
  session.user_iface =
      session.client->GetISteamUser(session.user, session.pipe, "SteamUser021");
  session.friends = session.client->GetISteamFriends(session.user, session.pipe,
                                                     "SteamFriends015");
  return true;
}

std::filesystem::path steam_executable() {
  wchar_t buffer[MAX_PATH]{};
  DWORD size = sizeof(buffer);
  std::error_code ec;
  if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamExe",
                   RRF_RT_REG_SZ, nullptr, buffer, &size) == ERROR_SUCCESS &&
      *buffer && std::filesystem::exists(buffer, ec)) {
    return buffer;
  }
  const char *install_path = steam::SteamAPI_GetSteamInstallPath();
  if (!install_path || !*install_path)
    return {};
  return std::filesystem::path(install_path) / "steam.exe";
}

bool is_process_elevated(HANDLE process) {
  HANDLE token{};
  if (!OpenProcessToken(process, TOKEN_QUERY, &token))
    return GetLastError() == ERROR_ACCESS_DENIED;
  TOKEN_ELEVATION elevation{};
  DWORD size{};
  const bool elevated = GetTokenInformation(token, TokenElevation, &elevation,
                                            sizeof(elevation), &size) &&
                        elevation.TokenIsElevated;
  CloseHandle(token);
  return elevated;
}

std::optional<bool> steam_process_elevated() {
  HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snapshot == INVALID_HANDLE_VALUE)
    return std::nullopt;

  std::optional<bool> result;
  PROCESSENTRY32W entry{.dwSize = sizeof(PROCESSENTRY32W)};
  for (BOOL more = Process32FirstW(snapshot, &entry); more && !result;
       more = Process32NextW(snapshot, &entry)) {
    if (_wcsicmp(entry.szExeFile, L"steam.exe"))
      continue;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
                                 entry.th32ProcessID);
    result = process ? is_process_elevated(process) : true;
    if (process)
      CloseHandle(process);
  }
  CloseHandle(snapshot);
  return result;
}

bool cloud_ready() {
  if (!owns_game() || !session.storage)
    return false;

  bool account_enabled{};
  bool app_enabled{};
  return seh_bool(session.storage, 21, &account_enabled) && account_enabled &&
         seh_bool(session.storage, 22, &app_enabled) && app_enabled;
}
} // namespace

bool is_enabled() {
  return utils::properties::load("steamIntegration").value_or("0") == "1";
}

void set_enabled(const bool enabled) {
  utils::properties::store("steamIntegration", enabled ? "1" : "0");
  std::scoped_lock lock(session_mutex);
  session.next_attempt = {};
  if (!enabled) {
    close_session();
    session.owns.reset();
  }
}

bool is_available() {
  std::scoped_lock lock(session_mutex);
  return open_session();
}

client_state get_client_state() {
  std::scoped_lock lock(session_mutex);
  if (session.client && session.user)
    return client_state::ready;

  if (!utils::nt::is_wine()) {
    const std::filesystem::path exe = steam_executable();
    std::error_code ec;
    if (exe.empty() || !std::filesystem::exists(exe, ec))
      return client_state::not_installed;

    const std::optional<bool> elevated = steam_process_elevated();
    if (!elevated)
      return client_state::not_running;
    if (*elevated && !is_process_elevated(GetCurrentProcess()))
      return client_state::elevated;
  }

  session.next_attempt = {};
  if (open_session())
    return client_state::ready;
  return utils::nt::is_wine() ? client_state::failed : client_state::signed_out;
}

bool launch_client() {
  if (utils::nt::is_wine())
    return false;
  const std::filesystem::path exe = steam_executable();
  std::error_code ec;
  if (exe.empty() || !std::filesystem::exists(exe, ec))
    return false;
  return reinterpret_cast<intptr_t>(
             ShellExecuteW(nullptr, L"open", exe.c_str(), L"-silent",
                           exe.parent_path().c_str(), SW_SHOWMINNOACTIVE)) > 32;
}

uint64_t get_steam_id() {
  std::scoped_lock lock(session_mutex);
  if (!open_session() || !session.user_iface)
    return 0;
  uint64_t id{};
  if (!seh_steam_id(session.user_iface, 2, &id) || (id >> 56) != 1)
    return 0;
  return id;
}

std::string get_persona_name() {
  std::scoped_lock lock(session_mutex);
  if (!open_session() || !session.friends)
    return {};
  const char *name{};
  if (!seh_string(session.friends, 0, &name) || !name)
    return {};
  return name;
}

bool owns_game() {
  std::scoped_lock lock(session_mutex);
  if (session.owns.has_value())
    return *session.owns;
  if (!open_session() || !session.apps)
    return false;

  bool owned{};
  if (!seh_bool_u32(session.apps, 6, game::APP_ID, &owned))
    return false;

  session.owns = owned;
  return owned;
}

std::optional<std::string> cloud_read(const std::string &name) {
  std::scoped_lock lock(session_mutex);
  if (!cloud_ready())
    return std::nullopt;

  bool exists{};
  if (!seh_file_exists(session.storage, name.c_str(), &exists) || !exists)
    return std::nullopt;

  int32_t size{};
  if (!seh_file_size(session.storage, name.c_str(), &size) || size <= 0 ||
      size > MAX_CLOUD_FILE_SIZE)
    return std::nullopt;

  std::string data(static_cast<size_t>(size), '\0');
  int32_t read{};
  if (!seh_file_read(session.storage, name.c_str(), data.data(), size, &read) ||
      read != size)
    return std::nullopt;

  return data;
}

bool cloud_write(const std::string &name, const std::string &data) {
  if (data.empty() || data.size() > MAX_CLOUD_FILE_SIZE)
    return false;

  std::scoped_lock lock(session_mutex);
  if (!cloud_ready())
    return false;

  bool written{};
  return seh_file_write(session.storage, name.c_str(), data.data(),
                        static_cast<int32_t>(data.size()), &written) &&
         written;
}
} // namespace steam_account
