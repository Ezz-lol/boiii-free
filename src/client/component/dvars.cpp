#include <std_include.hpp>

#include <loader/component_loader.hpp>

#include "command.hpp"
#include "dvars.hpp"
#include "scheduler.hpp"
#include <game/utils.hpp>

#include <atomic>
#include <utils/hook.hpp>
#include <utils/io.hpp>
#include <utils/string.hpp>

namespace dvars {
namespace {
std::atomic_bool dvar_write_scheduled{false};
bool initial_config_read = false;
utils::hook::detour dvar_set_variant_hook;

void dvar_for_each_name_stub(void (*callback)(const char *debugName)) {
  game::EngineDependentDvarPool pool = game::dvar_pool();
  for (int i = 0; i < *game::g_dvarCount; ++i) {
    const game::EngineDependentDvarMut dvar = pool[i];

    if (dvar.debugName() && !dvar.flags().sessionmode &&
        (!game::com::Com_SessionMode_IsMode(game::eModes::COUNT) ||
         dvar.type() != game::dvarType_t::SESSIONMODE_BASE_DVAR)) {
      callback(dvar.debugName());
    }
  }
}

void dvar_for_each_name_client_num_stub(
    game::LocalClientNum_t localClientNum,
    void (*callback)(game::LocalClientNum_t localClientNum,
                     const char *debugName)) {
  game::EngineDependentDvarPool pool = game::dvar_pool();

  for (int i = 0; i < *game::g_dvarCount; ++i) {
    const game::EngineDependentDvarMut dvar = pool[i];

    if (dvar.debugName() && !dvar.flags().sessionmode &&
        (!game::com::Com_SessionMode_IsMode(game::eModes::COUNT) ||
         dvar.type() != game::dvarType_t::SESSIONMODE_BASE_DVAR)) {
      callback(localClientNum, dvar.debugName());
    }
  }
}

void read_dvar_name_hashes_data(
    std::unordered_map<std::uint32_t, std::string> &map) {
  const std::filesystem::path path =
      game::get_data_path() / "lookup_tables/dvar_list.txt";
  std::string data;

  if (!utils::io::read_file(path, &data)) {
    game::println("Failed to read Dvar lookup table");
    return;
  }

  const auto [beg, end] = std::ranges::remove(data, '\r');
  data.erase(beg, end);

  std::istringstream stream(data);
  std::string debug_name;

  while (std::getline(stream, debug_name, '\n')) {
    if (utils::string::starts_with(debug_name, "//")) {
      continue;
    }

    if (!debug_name.empty()) {
      map.emplace(game::Dvar_GenerateHash(debug_name.data()), debug_name);
    }
  }
}

void copy_dvar_names_to_pool() {
  std::unordered_map<std::uint32_t, std::string> dvar_hash_name_map;
  read_dvar_name_hashes_data(dvar_hash_name_map);

  game::EngineDependentDvarPool pool = game::dvar_pool();

  for (int i = 0; i < *game::g_dvarCount; ++i) {
    game::EngineDependentDvarMut dvar = pool[i];

    if (!dvar.debugName() && dvar_hash_name_map.contains(dvar.name())) {
      dvar.debugName() =
          game::sl::CopyString(dvar_hash_name_map[dvar.name()].data());
    }
  }
}

inline bool is_archive_dvar(const game::EngineDependentDvar dvar) {
  return dvar.debugName() && dvar.flags().archive && !dvar.flags().cheat;
}

void write_archive_dvars() {
  std::string config_buffer;
  game::EngineDependentDvarPool pool = game::dvar_pool();

  for (size_t i = 0;
       i < std::min<size_t>(*game::g_dvarCount, game::DVAR_POOL_LEN); ++i) {
    const game::EngineDependentDvarMut dvar = pool[i];
    if (dvar.nonnull() && is_archive_dvar(dvar)) {

      const char *name = dvar.debugName();
      const std::string value = dvar.to_string();

      config_buffer.append(
          utils::string::va("set %s \"%s\"\n", name, value.c_str()));
    }
  }

  if (!config_buffer.empty() &&
      !utils::io::write_file(CONFIG_FILE_PATH, config_buffer)) {
    game::println("[Dvars] Failed to save archived dvars to '{}'",
                  CONFIG_FILE_PATH);
  }
}

void schedule_dvar_write() {
  if (dvar_write_scheduled.exchange(true)) {
    return;
  }

  scheduler::once(
      [] {
        dvar_write_scheduled = false;
        write_archive_dvars();
      },
      scheduler::pipeline::main, 10s);
}

int32_t hosted_zombies_lobby_limit() {
  using namespace game::lobby;
  if (game::is_server() ||
      game::com::Com_SessionMode_GetMode() != game::eModes::ZOMBIES ||
      !client::LobbyClient_IsActive(LobbyType::GAME) ||
      !client::LobbyClient_IsHost(LobbyType::GAME)) {
    return 0;
  }
  const session::LobbySession *session =
      client::LobbyClientData_GetSession(LobbyType::GAME);
  if (!session || session->mode != LobbyMode::CUSTOM) {
    return 0;
  }
  return std::min(static_cast<int32_t>(session->host.maxClients), 18);
}

void dvar_set_variant_stub(game::EngineDependentDvar dvar,
                           game::DvarValue *value, game::DvarSetSource source) {
  int32_t raise_to = 0;
  if (dvar.type() == game::dvarType_t::INT && dvar.debugName() &&
      (std::string_view(dvar.debugName()) == "com_maxclients" ||
       std::string_view(dvar.debugName()) == "party_maxplayers")) {
    const int32_t limit = hosted_zombies_lobby_limit();
    if (value->integer() < limit) {
      raise_to = limit;
    }
  }

  if (dvar.type() == game::dvarType_t::INT && dvar.debugName() &&
      !dvar.domain().contains(value->integer()) &&
      (std::string_view(dvar.debugName()) == "sv_maxclients" ||
       std::string_view(dvar.debugName()) == "com_maxclients")) {
    return;
  }

  dvar_set_variant_hook.invoke(dvar, value, source);

  if (raise_to > 0) {
    game::Dvar_SetFromStringByName(dvar.debugName(),
                                   std::to_string(raise_to).c_str(), false);
  }

  if (initial_config_read && is_archive_dvar(dvar)) {
    schedule_dvar_write();
  }
}

void read_archive_dvars() {
  std::string filedata;
  const bool config_read = utils::io::read_file(CONFIG_FILE_PATH, &filedata);

  if (config_read) {
    game::cbuf::Cbuf_ExecuteBuffer(game::LOCAL_CLIENT_0,
                                   game::ControllerIndex_t::CONTROLLER_INDEX_0,
                                   filedata.c_str());
  }

  initial_config_read = true;

  // Complete dvar initialization even when no saved config is available.
  scheduler::execute(scheduler::pipeline::dvars_loaded);

  if (config_read) {
    schedule_dvar_write();
  }
}
} // namespace

class component final : public generic_component {
  DEFINE_COMPONENT_NAME("dvars");

public:
  void post_unpack() override {
    if (game::is_client()) {
      scheduler::once(read_archive_dvars,
                      scheduler::pipeline::dvars_flags_patched);
      dvar_set_variant_hook.create(game::Dvar_SetVariant.get(),
                                   dvar_set_variant_stub);
      scheduler::once(
          [] {
            game::register_dvar_string("more_players_chars", "",
                                       game::dvarFlags_e::NONE,
                                       "Zombies character of each player");
            game::register_dvar_bool(
                "zm_character_select_mods", false, game::dvarFlags_e::ARCHIVE,
                "Allow zombies character select while a mod is loaded");
          },
          scheduler::pipeline::main);

      command::add("savecfg", [](const command::params &) {
        write_archive_dvars();
        game::println("Saved settings to {}", CONFIG_FILE_PATH);
      });

      // Show all known dvars in console
      utils::hook::jump(game::Dvar_ForEachName.get(), dvar_for_each_name_stub);
      utils::hook::jump(game::Dvar_ForEachNameClientNum.get(),
                        dvar_for_each_name_client_num_stub);
    }

    scheduler::once(copy_dvar_names_to_pool, scheduler::pipeline::main);

    // All dvars are recognized as command
    utils::hook::nop(game::select(0x1420F945A, 0x14050949A), 2);
    // Show all dvars in dvarlist command
    utils::hook::nop(game::select(0x1420F9767, 0x140509797), 6);
    // Show all dvars in dvardump command
    utils::hook::nop(game::select(0x1420F9139, 0x140509179), 6);
    // Stops game from deleting debug names from archive dvars
    utils::hook::set<uint8_t>(game::select(0x1422692C0, 0x1405786D0), 0xC3);
  }
};
} // namespace dvars

REGISTER_COMPONENT(dvars::component)
