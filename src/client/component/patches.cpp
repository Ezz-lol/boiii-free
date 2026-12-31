#include <std_include.hpp>

#include "component/command.hpp"
#include "component/error_help.hpp"
#include "component/exception.hpp"
#include "component/game_event.hpp"
#include "component/path.hpp"
#include "component/scheduler.hpp"

#include <loader/component_loader.hpp>

#include <game/utils.hpp>

#include <game/impl/game/game.hpp>
#include <string>
#include <utils/hook.hpp>

#ifndef NDEBUG
#include <game/impl/snd/snd.hpp>
#endif

namespace patches {
game::EngineDependentDvar lobby_min_players;
utils::hook::detour com_error_hook;

utils::hook::detour Sys_Error_hook;
void Sys_Error_LogCaller(const char *fmt, ...) {
  void *callerAddr = _ReturnAddress();
  va_list ap;
  va_start(ap, fmt);
  int32_t len = vsnprintf(nullptr, 0, fmt, ap);
  va_end(ap);
  va_start(ap, fmt);
  std::vector<char> infoBuf(len + 1);
  vsnprintf(infoBuf.data(), infoBuf.size(), fmt, ap);
  va_end(ap);
  const char *msg = infoBuf.data();
  if (msg == nullptr || msg[0] == '\0') {
    msg = "No message provided!";
  }
  game::println(game::PrintOutput::STDERR,
                "[Sys_Error] Called from 0x{:p} with message: \"{}\"",
                game::derelocate(callerAddr), msg);
  game::trace("[Sys_Error] Called from {:p} with message: \"{}\"",
              game::derelocate(callerAddr), msg);
  game::com::Com_Printf(game::consoleChannel_e::CHANNEL_DONT_FILTER,
                        game::consoleLabel_e::DEFAULT,
                        "[Sys_Error] Called from 0x%p with message: \"%s\"\n",
                        game::derelocate(callerAddr), msg);
  if (!game::is_server()) {
    exception::show_fatal_error(msg);
  }
  Sys_Error_hook.invoke("%s", error_help::strip_colors(msg).c_str());
}

#define MS 1ms
#define SECOND 1000 * MS
#define MINUTE 60 * SECOND
#define HOUR 60 * MINUTE

void vertex_type_error_stub(const char *, int32_t, int32_t, const char *fmt,
                            ...) {
  static std::atomic_bool reported;
  if (reported.exchange(true)) {
    return;
  }
  char buffer[0x400];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf_s(buffer, _TRUNCATE, fmt, ap);
  va_end(ap);
  game::println("Skipped surface: {}", buffer);
}

void *character_item_stub(const uint32_t character, const uint32_t type,
                          const uint32_t index, const game::eModes mode) {
  static uint8_t empty[0xA8]{};
  void *item =
      game::bg::BG_GetCharacterCustomizationItem(character, type, index, mode);
  return item ? item : empty;
}

void com_error_stub(const char *file, int32_t line, game::errorParm code,
                    const char *fmt, ...) {
  void *callerAddr = _ReturnAddress();

  char buffer[0x1000];
  {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf_s(buffer, _TRUNCATE, fmt, ap);
    va_end(ap);
  }
#ifndef NDEBUG
  if (code != game::errorParm::SOFTRESTART &&
      code != game::errorParm::SOFTRESTART_KEEPDW &&
      code != game::errorParm::SOFTRESTART_SILENT) {
#endif

    const char *log = utils::string::va(
        "[Com][Error] Called from 0x%p with message: \"%s\", code: %d\n",
        game::derelocate(callerAddr),
        buffer[0] != NULL ? buffer : "No message provided!",
        static_cast<int32_t>(code));
    game::println(game::PrintOutput::STDERR, "{}\n", log);

    if (!game::is_server() && code == game::errorParm::FATAL) {
      exception::show_fatal_error(buffer);
    }
#ifndef NDEBUG
  }
#endif

  // Removing this skips internal engine error handling,
  // which is preferable to execute if the error is not fatal.
  com_error_hook.invoke<void>(file, line, code, "%s", buffer);
}

void scr_get_num_expected_players() {
  int32_t expected_players = game::lobby::LobbyHost_GetClientCount(
      game::lobby::LobbyType::GAME, game::lobby::LobbyClientType::ALL);

  const game::eModes mode = game::com::Com_SessionMode_GetMode();
  if ((mode == game::eModes::ZOMBIES || mode == game::eModes::CAMPAIGN)) {
    const int32_t min_players = lobby_min_players.get_int();
    if (min_players > 0) {
      int32_t playing = 0;
      game::foreach_client([&](const game::sv::client_s &client) {
        const game::level::gentity_t *ent = client.get_gentity();
        if (client.state == game::net::clientState_t::ACTIVE && ent &&
            ent->client &&
            ent->client->sess.sessionState ==
                game::level::sessionState_t::PLAYING) {
          ++playing;
        }
      });
      expected_players = std::max(min_players, playing);
    }
  }

  const int32_t num_expected_players = std::max(1, expected_players);
  game::scr::Scr_AddInt(game::scr::scriptInstance_t::SERVER,
                        num_expected_players);
}

void sv_execute_client_messages_stub(game::sv::client_s *client,
                                     game::net::msg::msg_t *msg) {
  if ((client->reliableSequence - client->reliableAcknowledge) < 0) {
    client->reliableAcknowledge = client->reliableSequence;
    game::sv::SV_DropClient(client, "EXE_LOSTRELIABLECOMMANDS", true, true);
    return;
  }

  game::sv::SV_ExecuteClientMessage(client, msg);
}

thread_local const uint32_t *client_stats = nullptr;
utils::hook::detour active_network_mode_hook;
utils::hook::detour to_active_network_mode_hook;
utils::hook::detour read_client_stats_hook;

std::optional<game::eNetworkModes> client_stats_network_mode() {
  if (!client_stats) {
    return std::nullopt;
  }
  using game::StorageFileType;
  bool sent_online = false;
  bool sent_offline = false;
  for (uint32_t slot = 0; slot < 32; ++slot) {
    const game::live::storage::StorageFileDesc &file =
        (*game::live::storage::s_storageFileDescs)[slot];
    if ((client_stats[0] & (1u << slot)) &&
        file.fileType >= StorageFileType::CP_STATS_ONLINE &&
        file.fileType <= StorageFileType::FR_STATS_OFFLINE) {
      (file.isOnline ? sent_online : sent_offline) = true;
    }
  }
  if (sent_online == sent_offline) {
    return std::nullopt;
  }
  return sent_online ? game::eNetworkModes::ONLINE
                     : game::eNetworkModes::OFFLINE;
}

game::eNetworkModes active_network_mode_stub() {
  return client_stats_network_mode().value_or(
      active_network_mode_hook.invoke<game::eNetworkModes>());
}

game::eNetworkModes
to_active_network_mode_stub(const game::eNetworkModes network_mode) {
  return client_stats_network_mode().value_or(
      to_active_network_mode_hook.invoke<game::eNetworkModes>(network_mode));
}

bool read_client_stats_stub(const game::ClientNum_t client, uint32_t *buffer,
                            const int32_t key, const int32_t max_size,
                            void *state, void *context) {
  client_stats = buffer;
  const bool result = read_client_stats_hook.invoke<bool>(
      client, buffer, key, max_size, state, context);
  client_stats = nullptr;
  return result;
}

struct sent_configstrings {
  int32_t reliable_sequence{};
  std::unordered_map<std::string, std::string> values;
};

std::mutex sent_configstrings_mutex;
std::unordered_map<const game::sv::client_s *, sent_configstrings>
    sent_configstrings_by_client;
utils::hook::detour add_server_command_hook;

bool is_repeated_configstring(const game::sv::client_s *client,
                              const std::string_view command) {
  const size_t space = command.find(' ', 2);
  if (!command.starts_with("2 ") || space == std::string_view::npos) {
    return false;
  }

  std::scoped_lock lock(sent_configstrings_mutex);
  sent_configstrings &sent = sent_configstrings_by_client[client];
  if (client->reliableSequence < sent.reliable_sequence) {
    sent.values.clear();
  }
  sent.reliable_sequence = client->reliableSequence;

  const std::string value(command.substr(space + 1));
  const auto [entry, added] =
      sent.values.try_emplace(std::string(command.substr(2, space - 2)), value);
  if (!added && entry->second == value) {
    return true;
  }
  entry->second = value;
  return false;
}

void add_server_command_stub(game::sv::client_s *client,
                             const game::net::svscmd_type type,
                             const char *command) {
  if (client && command && is_repeated_configstring(client, command)) {
    return;
  }
  add_server_command_hook.invoke<void>(client, type, command);
}

void clear_sent_configstrings() {
  std::scoped_lock lock(sent_configstrings_mutex);
  sent_configstrings_by_client.clear();
}

void hkVisualDebugger_serve_stub(
    game::hk::hkVisualDebugger * /*visualDebugger*/, int32_t /*listenPort*/) {}

// The demo keeps the XAnims used during a match in a fixed list and never
// checks its size. Custom maps can use more, which overwrites the list after it
// and crashes the host the next time the demo writes the list out
utils::hook::detour UI_DrawRoot_hook;
void UI_DrawRoot_stub(const game::LocalClientNum_t localClientNum,
                      const char *rootName, game::lua::hks::lua_State *luaVM) {
  if (!game::lua::lui::LUI_GetRootElement(rootName, luaVM)) {
    return;
  }
  UI_DrawRoot_hook.invoke<void>(localClientNum, rootName, luaVM);
}

utils::hook::detour Demo_AddXAnim_hook;
void Demo_AddXAnim_stub(const game::scr::ScrString_t name, const int32_t type) {
  if (*game::demo::demo_xanimCount < game::demo::DEMO_MAX_XANIMS) {
    Demo_AddXAnim_hook.invoke<void>(name, type);
  }
}

utils::hook::detour Sys_WaitForSingleObject_Safe_hook;
void Sys_WaitForSingleObject_Safe(HANDLE *event) {
  if (event != nullptr) {
    Sys_WaitForSingleObject_Safe_hook.invoke(event);
  }
}

#ifndef NDEBUG
utils::hook::detour PhysPrint_hook;
void PhysPrint_AllOutputs(const char *fmt, ...) {
  void *callerAddr = _ReturnAddress();
  va_list ap;
  va_start(ap, fmt);
  int32_t len = vsnprintf(nullptr, 0, fmt, ap);
  va_end(ap);
  va_start(ap, fmt);
  std::vector<char> infoBuf(len + 1);
  vsnprintf(infoBuf.data(), infoBuf.size(), fmt, ap);
  va_end(ap);
  const char *msg = infoBuf.data();
  if (msg == nullptr) {
    msg = "";
  }

  const char *formatted_msg =
      utils::string::va("[Phys][Print(0x%p)]%s%s", game::derelocate(callerAddr),
                        msg[0] != NULL ? " " : "", msg);
  game::println(game::PrintOutput::STDOUT, "{}", formatted_msg);
  game::com::Com_Printf(game::consoleChannel_e::CHANNEL_DONT_FILTER,
                        game::consoleLabel_e::DEFAULT, "%s\n", formatted_msg);
  game::trace("{}", formatted_msg);
}

utils::hook::detour AddRow_hook;
void AddRow_Trace(game::lobby::debug::DebugSystem system, const char *str) {
  const void *returnAddr = _ReturnAddress();
  if (str != nullptr && str[0] != NULL) {
    game::trace("[Lobby][Debug][{}][@{:p}] {}",
                game::lobby::debug::serialize(system), returnAddr, str);
  }

  return AddRow_hook.invoke(system, str);
}
#endif

utils::hook::detour G_RegisterSoundWait_hook;
#ifndef NDEBUG
utils::hook::detour SND_HashName_hook;
#endif

utils::hook::detour tlAtomicMutex_Lock_hook;

utils::hook::detour fsopen_hook;
FILE *fsopen_adjustpath(const char *FileName, const char *Mode,
                        int32_t ShFlag) {
  if (!FileName) {
    return nullptr;
  }
  std::filesystem::path path = FileName;
  path = path::normalize(path);
  const std::string path_str = path.generic_string();
  return fsopen_hook.invoke<FILE *>(path_str.c_str(), Mode, ShFlag);
}

utils::hook::detour wfsopen_hook;
FILE *wfsopen_adjustpath(const wchar_t *FileName, const wchar_t *Mode,
                         int32_t ShFlag) {
  if (!FileName) {
    return nullptr;
  }
  std::filesystem::path path = FileName;
  path = path::normalize(path);
  const std::wstring path_str = path.native();
  return wfsopen_hook.invoke<FILE *>(path_str.data(), Mode, ShFlag);
}

utils::hook::detour mkdir_hook;
int64_t mkdir_adjustpath(const wchar_t *path) {
  if (path) {
    const std::filesystem::path adjusted =
        path::normalize(std::filesystem::path(path));
    const std::wstring adjusted_str = adjusted.native();
    return mkdir_hook.invoke<int64_t>(adjusted_str.c_str());
  }

  return mkdir_hook.invoke<int64_t>(path);
}

utils::hook::detour stat64_hook;
int32_t stat64_adjustpath(const char *fileName, struct _stat64 *stat) {
  if (fileName) {
    const std::filesystem::path adjusted = path::normalize(fileName);
    const std::string adjusted_str = adjusted.generic_string();
    return stat64_hook.invoke<int32_t>(adjusted_str.c_str(), stat);
  }

  return stat64_hook.invoke<int32_t>(fileName, stat);
}

utils::hook::detour stat64i32_hook;
int32_t stat64i32_adjustpath(const char *fileName, struct _stat64i32 *stat) {
  if (fileName) {
    const std::filesystem::path adjusted = path::normalize(fileName);
    const std::string adjusted_str = adjusted.generic_string();
    return stat64i32_hook.invoke<int32_t>(adjusted_str.c_str(), stat);
  }

  return stat64i32_hook.invoke<int32_t>(fileName, stat);
}

inline void patch_os_fs_apis() {
  fsopen_hook.create(game::fs::fsopen, fsopen_adjustpath);
  wfsopen_hook.create(game::fs::wfsopen, wfsopen_adjustpath);
  mkdir_hook.create(game::fs::__mkdir, mkdir_adjustpath);
  stat64_hook.create(game::fs::stat64, stat64_adjustpath);
  stat64i32_hook.create(game::fs::stat64i32, stat64i32_adjustpath);
}

constexpr size_t PATH_BUFFER_LEN = 0x100;
utils::hook::detour FS_BuildOSPath_hook;
void FS_BuildOSPath_adjustpath(const char *base, const char *game,
                               const char *qpath, char *ospath) {
  FS_BuildOSPath_hook.invoke(base, game, qpath, ospath);

  if (ospath) {
    const std::filesystem::path adjusted = path::normalize(ospath);
    const std::string adjusted_str = adjusted.generic_string();
    strscpy(ospath, adjusted_str.c_str(), PATH_BUFFER_LEN);
  }
}

inline void patch_sys_path_builders() {
  FS_BuildOSPath_hook.create(game::fs::FS_BuildOSPath,
                             FS_BuildOSPath_adjustpath);
}

inline void patch_fs_functions() {
  patch_os_fs_apis();
  patch_sys_path_builders();
}

utils::hook::detour Phys_SolverPrioritySort_hook;
void Phys_SolverPrioritySort_stub(void *system, void *allocator) {
  constexpr int32_t BLOCK_ENTRIES = (0x6000 - 0x18) / sizeof(void *);
  const int32_t count =
      *reinterpret_cast<int32_t *>(static_cast<uint8_t *>(system) + 0x218);
  if (count <= BLOCK_ENTRIES) {
    Phys_SolverPrioritySort_hook.invoke<void>(system, allocator);
    return;
  }

  std::vector<void *> entries(count);
  struct {
    void *blocks = nullptr;
    void **current;
    void **end;
    uint64_t total = 0;
    uint64_t lock = 0;
    void *pool = nullptr;
  } large_allocator{.current = entries.data(), .end = entries.data() + count};
  Phys_SolverPrioritySort_hook.invoke<void>(system, &large_allocator);
}

struct component final : generic_component {
  DEFINE_COMPONENT_NAME("patches");

  void post_unpack() override {
    Phys_SolverPrioritySort_hook.create(
        game::phys::Phys_SolverPrioritySort.get(),
        Phys_SolverPrioritySort_stub);

    command::add("uptime", [started = GetTickCount64()] {
      const uint64_t seconds = (GetTickCount64() - started) / 1000;
      game::println("Running for {}d {}h {}m {}s", seconds / 86400,
                    seconds / 3600 % 24, seconds / 60 % 60, seconds % 60);
    });

    command::add("defer", [](const command::params &params) {
      if (params.size() < 2) {
        game::println("Usage: defer <command>");
        return;
      }
      scheduler::schedule(
          [cmd = params.join(1) + "\n"] {
            if (!game::com::Com_IsInGame() &&
                !game::com::Com_IsRunningUILevel()) {
              return scheduler::COND_CONTINUE;
            }
            game::cbuf::Cbuf_AddText(game::LOCAL_CLIENT_0, cmd.c_str());
            return scheduler::COND_END;
          },
          scheduler::pipeline::main, 1s);
    });

    G_RegisterSoundWait_hook.create(game::G_RegisterSoundWait.get(),
                                    game::G_RegisterSoundWait_Impl);
#ifndef NDEBUG
    SND_HashName_hook.create(game::snd::SND_HashName.get(),
                             game::snd::SND_HashName_Impl);
#endif
    // Clientfield Mismatch -> recoverable ERR_DROP
    com_error_hook.create(game::com::Com_Error_, com_error_stub);
    if (game::is_client()) {
      utils::hook::call(game::gfx::draw::RB_CheckVertexType.offset(0xB9),
                        vertex_type_error_stub);
      utils::hook::call(
          game::live::stats::LiveStats_ValidateCharacterItems.offset(0x32A),
          character_item_stub);
    }
    utils::hook::nop(game::com::Com_Error_PrintErrorCall.get(), 5);
    utils::hook::nop(game::com::Com_ErrorCleanup_PrintErrorCall.get(), 5);
    utils::hook::nop(game::com::Com_ErrorCleanup_PrintDisconnectCall.get(), 5);
    if (game::is_client()) {
      active_network_mode_hook.create(
          game::com::Com_SessionMode_GetActiveNetworkMode,
          active_network_mode_stub);
      to_active_network_mode_hook.create(
          game::com::Com_SessionMode_ToActiveNetworkMode,
          to_active_network_mode_stub);
      read_client_stats_hook.create(
          game::live::stats::LiveStats_ReadClientStats, read_client_stats_stub);
      add_server_command_hook.create(game::sv::SV_AddServerCommand,
                                     add_server_command_stub);
      UI_DrawRoot_hook.create(game::lua::lui::UI_DrawRoot.get(),
                              UI_DrawRoot_stub);
      game_event::on_any(clear_sent_configstrings);
    }
    Sys_Error_hook.create(game::sys::Sys_Error, Sys_Error_LogCaller);

    // Havok AI starts its Visual Debugger with every local or dedicated server.
    // It listens on port 25001, and anything connecting to it crashes the game
    utils::hook::jump(game::hk::hkVisualDebugger_serve.get(),
                      hkVisualDebugger_serve_stub);
    Demo_AddXAnim_hook.create(game::demo::Demo_AddXAnim.get(),
                              Demo_AddXAnim_stub);

    tlAtomicMutex_Lock_hook.create(game::tlAtomicMutex::syms::Lock.get(),
                                   game::tlAtomicMutex::Lock);

    /*
       Fix memory access exception in Sys_WaitForSingleObject during mapswitch.
       Root cause is difficult to narrow down due to a callstack obfuscated by
       arxan. We circumvent this by ensuring the passed handle pointer is
       non-null before calling the function.
    */
    Sys_WaitForSingleObject_Safe_hook.create(
        game::sys::Sys_WaitForSingleObject.get(), Sys_WaitForSingleObject_Safe);

    // print hexadecimal xuids in chat game log command
    utils::hook::set<char>(game::select(0x142F5A332, 0x140E16FA2), 'x');

    // change 4 character min name limit to 3 characters
    utils::hook::set<uint8_t>(game::select(0x1421f0f23, 0x140531143), 3);
    utils::hook::set<uint8_t>(game::select(0x1421f1084, 0x1405312A8), 3);
    utils::hook::set<uint8_t>(game::select(0x1421f145c, 0x1405316DC), 3);

    // make sure reliableAck is not negative or too big
    utils::hook::call(game::select(0x1421F7D6C, 0x140537C4C),
                      sv_execute_client_messages_stub);

    lobby_min_players = game::register_dvar_int("lobby_min_players", 0, 0, 8,
                                                game::dvarFlags_e::NONE, "");

    utils::hook::jump(game::select(0x141A6F920, 0x1402CB900),
                      scr_get_num_expected_players, true);

    patch_fs_functions();

#ifndef NDEBUG
    PhysPrint_hook.create(game::phys::PhysPrint, PhysPrint_AllOutputs);
    AddRow_hook.create(game::lobby::debug::AddRow, AddRow_Trace);
#endif
  }
};
} // namespace patches

REGISTER_COMPONENT(patches::component)
