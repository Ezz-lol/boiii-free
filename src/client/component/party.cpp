#include <std_include.hpp>

#include <game/utils.hpp>
#include <loader/component_loader.hpp>

#include "auth.hpp"
#include "command.hpp"
#include "error_help.hpp"
#include "friends.hpp"
#include "game/impl/ugc/ugc.hpp"
#include "mod_stack.hpp"
#include "nat.hpp"
#include "network.hpp"
#include "network_password.hpp"
#include "party.hpp"
#include "profile_infos.hpp"
#include "scheduler.hpp"
#include "toast.hpp"
#include "weapon_kits.hpp"
#include "workshop/workshop.hpp"

#include <utils/concurrency.hpp>
#include <utils/cryptography.hpp>
#include <utils/hook.hpp>
#include <utils/info_string.hpp>
#include <utils/string.hpp>

#include <game/impl/cl/cl.hpp>
#include <game/symbols/lobby/client/core.hpp>
#include <game/ui_scripting/execution.hpp>

#include <frozen/string.h>
#include <frozen/unordered_map.h>

namespace party {
game::EngineDependentDvarMut cl_connected_to_dedi;
namespace {
constexpr uint16_t DEFAULT_SERVER_PORT = 27017;

std::atomic_bool is_connecting_to_dedi{false};
std::atomic_uint64_t connect_request{0};
game::net::netadr_t connect_host{{}, {}, game::net::netadrtype_t::BAD, {}};

std::mutex hostname_mutex;
std::string cached_server_hostname;
int cached_server_max_clients = 0;
std::optional<float> cached_server_xp_scale;
std::optional<float> cached_server_gun_xp_scale;

utils::hook::detour live_get_xp_scale_hook;
utils::hook::detour live_get_gun_xp_scale_hook;

std::string normalize_connect_address(std::string address) {
  utils::string::trim(address);

  const size_t separator = address.find(':');
  const std::string host = address.substr(0, separator);
  if (utils::string::to_lower(host) == "localhost") {
    address.replace(0, host.size(), "127.0.0.1");
  }

  if (separator == std::string::npos) {
    address.append(":" + std::to_string(DEFAULT_SERVER_PORT));
  }

  return address;
}

std::optional<game::net::netadr_t> dedi_server;

void update_dedi_dvar(bool on_dedi) {
  cl_connected_to_dedi.set(on_dedi);
  dedi_server = on_dedi ? std::optional(connect_host) : std::nullopt;
}

// Keep the lobby title on the main thread. The match cache is cleared by
// Discord when the game ends, even if we return to the same lobby.
struct lobby_server {
  game::net::netadr_t address;
  std::string name;
};
std::optional<lobby_server> dedicated_lobby;

// Servers from before the XP scale was sent leave it out
std::optional<float> parse_scale(const std::string &value) {
  if (value.empty()) {
    return std::nullopt;
  }
  return std::strtof(value.c_str(), nullptr);
}

bool direct_connect = false;
std::optional<game::net::netadr_t> arena_waiting_room;

struct server_query {
  bool sent{false};
  game::net::netadr_t host{};
  std::string challenge;
  query_callback callback;
  std::chrono::high_resolution_clock::time_point query_time;
};

utils::concurrency::container<std::vector<server_query>> &get_server_queries() {
  static utils::concurrency::container<std::vector<server_query>>
      server_queries;
  return server_queries;
}

void connect_to_lobby(const game::ControllerIndex_t controllerIndex,
                      const game::net::netadr_t &addr,
                      const std::string_view &mapname,
                      const std::string_view &gamemode,
                      const std::string_view &usermap_id,
                      const std::string_view &mod_id) {

  auth::clear_stored_guids();
  auth::clear_stored_challenge();
  workshop::setup_same_mod_as_host(
      game::com::Com_ControllerIndex_GetLocalClientNum(controllerIndex),
      usermap_id, mod_id, true);

  game::net::XSESSION_INFO info{};

  int32_t public_slots = 0;
  for (game::LocalClientNum_t local_client_idx = game::LOCAL_CLIENT_0;
       local_client_idx < game::LOCAL_CLIENT_COUNT; ++local_client_idx) {
    if (game::com::Com_LocalClient_IsBeingUsed(local_client_idx)) {
      ++public_slots;
    }
  }

  // publicSlots is entirely unused within CL_ConnectFromLobby, but just
  // for the sake of completeness, we will pass the correct value.
  direct_connect = true;
  game::cl::CL_ConnectFromLobby(controllerIndex, &info, &addr, public_slots, 0,
                                mapname.data(), gamemode.data(),
                                usermap_id.data());
  direct_connect = false;
}

void launch_mode(const game::eModes mode) {
  scheduler::once(
      [=] {
        game::com::Com_SwitchMode(game::LOCAL_CLIENT_0,
                                  game::com::Com_SessionMode_GetMode(), mode,
                                  6);
      },
      scheduler::pipeline::main);
}

struct GameModeConfiguration {
  game::eModes mode = game::eModes::INVALID;
  game::name_t name = {NULL};
  game::name_t gametype = {NULL};

  alwaysinline constexpr GameModeConfiguration() noexcept = default;

  alwaysinline constexpr GameModeConfiguration(const game::eModes mode) noexcept
      : mode(mode) {}

  alwaysinline constexpr GameModeConfiguration(
      const game::eModes mode, const std::string_view &name_val) noexcept
      : mode(mode) {
    strscpy(name, name_val);
  }

  alwaysinline constexpr GameModeConfiguration(
      const game::eModes mode, const std::string_view &name_val,
      const std::string_view &gametype_val) noexcept
      : mode(mode) {
    strscpy(name, name_val);
    strscpy(gametype, gametype_val);
  }
};

constexpr GameModeConfiguration
    DEFAULT_GAMEMODE_CONFIGURATION_ARRAY[+game::eModes::COUNT] = {
        // Zombies
        GameModeConfiguration(game::eModes::ZOMBIES, "zm", "zclassic"),
        // Multiplayer
        GameModeConfiguration(game::eModes::MULTIPLAYER, "mp", "tdm"),
        // Campaign
        GameModeConfiguration(game::eModes::CAMPAIGN, "cp", "coop")};

constexpr frozen::unordered_map<frozen::string, GameModeConfiguration,
                                +game::eModes::COUNT>
    DEFAULT_GAMEMODE_CONFIGURATIONS = frozen::make_unordered_map(map_array(
        DEFAULT_GAMEMODE_CONFIGURATION_ARRAY,
        [](const GameModeConfiguration &config) constexpr {
          return std::pair<frozen::string, GameModeConfiguration>(
              frozen::string(config.name,
                             std::char_traits<char>::length(config.name)),
              config);
        }));

constexpr std::optional<GameModeConfiguration>
get_default_gamemode_config_for_map(const std::string_view &map) {
  const size_t prefix_idx = map.find('_');
  if (prefix_idx != std::string_view::npos) {
    const std::string_view prefix = map.substr(0, prefix_idx);
    if (DEFAULT_GAMEMODE_CONFIGURATIONS.contains(prefix)) {
      return DEFAULT_GAMEMODE_CONFIGURATIONS.at(prefix);
    }
  }

  return std::nullopt;
}

bool is_frontend_ready() {
  return game::com::Com_IsRunningUILevel() && !workshop::are_xzones_loading() &&
         game::live::Live_IsDemonwareFetchingDone(game::CONTROLLER_INDEX_FIRST);
}

const char *lobby_main_mode(const game::eModes mode) {
  switch (mode) {
  case game::eModes::ZOMBIES:
    return "LOBBY_MAINMODE_ZM";
  case game::eModes::MULTIPLAYER:
    return "LOBBY_MAINMODE_MP";
  default:
    return "LOBBY_MAINMODE_CP";
  }
}

ui_scripting::table lua_globals() {
  return ui_scripting::table{(*game::lua::hks::primary_luaVM)->globals.v.table};
}

void launch_from_frontend(const GameModeConfiguration mode,
                          const std::string &mapname) {
  bool mod_ready = false;

  scheduler::schedule(
      [=]() mutable {
        if (!is_frontend_ready()) {
          return scheduler::COND_CONTINUE;
        }

        const ui_scripting::state_lock lock{};
        try {
          const ui_scripting::table globals = lua_globals();
          if (!globals["Engine"]["IsLobbyActive"](
                   globals["Enum"]["LobbyType"]["LOBBY_TYPE_PRIVATE"]
                       .as<int32_t>())[0]
                   .as<bool>()) {
            return scheduler::COND_CONTINUE;
          }

          if (!mod_ready) {
            mod_ready = true;
            if (!globals["CoD"]["mapsTable"][mapname]
                     .is<ui_scripting::table>() &&
                !globals["LuaUtils"]["Mods_IsUsingMods"]()[0].as<bool>()) {
              globals["LuaUtils"]["Mods_LoadMod"]("usermaps");
              return scheduler::COND_CONTINUE;
            }
          }

          const std::string_view gametype =
              game::com::Com_SessionMode_IsMode(mode.mode)
                  ? game::get_dvar_string("ui_gametype").value_or("")
                  : "";
          game::Dvar_SetFromStringByName("ui_mapname", mapname.c_str(), true);
          if (gametype.empty() || gametype == "frontend") {
            game::Dvar_SetFromStringByName("ui_gametype", mode.gametype, true);
          }

          ui_scripting::table params{};
          params.set("controller", 0);
          params.set(
              "mainMode",
              globals["Enum"]["LobbyMainMode"][lobby_main_mode(mode.mode)]
                  .as<int32_t>());
          globals["Engine"]["LobbyVM_CallFunc"]("StartMap", params);
        } catch (const std::exception &e) {
          game::println("[Map] Could not start {}: {}", mapname, e.what());
        }
        return scheduler::COND_END;
      },
      scheduler::pipeline::main, 250ms);
}

utils::hook::detour sv_map_hook;
utils::hook::detour sv_devmap_hook;

bool needs_usermaps_mod(const std::string_view &mapname) {
  return std::string_view(game::ugc::UGC_ActiveMod_PublisherId()).empty() &&
         game::ugc::UGC_GetUsermapByInternalName(mapname).has_value();
}

template <utils::hook::detour *Hook> void sv_map_in_mode_stub() {
  std::optional<GameModeConfiguration> mode;
  std::string mapname;
  bool leave_match = false;
  {
    const command::params_sv params{};
    if (params.size() > 1 && game::is_client() &&
        error_help::refuse_missing_mode(params[1])) {
      return;
    }
    if (params.size() > 1 && game::is_client()) {
      leave_match = game::com::Com_IsInGame() && needs_usermaps_mod(params[1]);
      if (!game::com::Com_IsInGame() || leave_match) {
        mode = get_default_gamemode_config_for_map(params[1]);
        mapname = params[1];
      }
    }
  }

  if (!mode) {
    Hook->invoke<void>();
    return;
  }

  if (leave_match) {
    game::cbuf::Cbuf_AddText(game::LOCAL_CLIENT_0, "disconnect\n");
  }
  launch_from_frontend(*mode, mapname);
}

bool ensure_networkmode_online() {
  using namespace game;
  using namespace game::lobby;
  switch (com::Com_SessionMode_GetNetworkMode()) {
  case eNetworkModes::ONLINE:
  case eNetworkModes::SYSTEMLINK:
    switch (base::LobbyBase_GetNetworkMode()) {
    case LobbyNetworkMode::LAN:
    case LobbyNetworkMode::LIVE:
      return true;
    default:
      break;
    }
  default:
    break;
  }

  base::LobbyBase_SetNetworkMode(LobbyNetworkMode::LIVE);
  return false;
}

void call_lobby_vm(const char *function) {
  const ui_scripting::state_lock lock{};
  try {
    lua_globals()["Engine"]["LobbyVM_CallFunc"](function,
                                                ui_scripting::table{});
  } catch (const std::exception &e) {
    game::println("LobbyVM {} failed: {}", function, e.what());
  }
}

void with_party_lobby(const std::function<void()> &callback) {
  if (nat::has_party_lobby()) {
    callback();
    return;
  }
  const auto deadline = std::chrono::steady_clock::now() + 10s;
  scheduler::schedule(
      [=] {
        if (!nat::has_party_lobby() &&
            std::chrono::steady_clock::now() < deadline) {
          call_lobby_vm("StartPartyLobby");
          return scheduler::COND_CONTINUE;
        }
        callback();
        return scheduler::COND_END;
      },
      scheduler::pipeline::main, 100ms);
}

// A map restart or rotation keeps players connected, so the XP scales they got
// when joining can be out of date
void refresh_server_xp_scales(const game::net::netadr_t &server) {
  query_server(server, [](const bool success, const game::net::netadr_t &,
                          const utils::info_string &info, uint32_t) {
    if (!success) {
      return;
    }
    std::scoped_lock lock(hostname_mutex);
    cached_server_xp_scale = parse_scale(info.get("xpscale"));
    cached_server_gun_xp_scale = parse_scale(info.get("gunxpscale"));
  });
}

// A party member skips the leader's connect query. Ask the actual game host
// for its advertised name once we are in its Arena lobby.
void query_arena_name() {
  using namespace game::lobby;
  const auto *session = client::LobbyClient_GetSession(LobbyType::GAME);
  if (!session || session->active != session::SessionActive::ACTIVE ||
      session->mode != LobbyMode::ARENA || nat::has_party_lobby()) {
    return;
  }
  const auto server = session->host.info.netAdr;
  if (!nat::in_game_lobby_of(server)) {
    return;
  }
  static auto next_query = std::chrono::steady_clock::time_point{};
  const auto now = std::chrono::steady_clock::now();
  if (now < next_query) {
    return;
  }
  next_query = now + 3s;
  query_server(server, [](bool success, const game::net::netadr_t &host,
                          const utils::info_string &info, uint32_t) {
    if (success && info.get("dedicated") == "1") {
      scheduler::once(
          [host, name = info.get("hostname")] {
            if (nat::in_game_lobby_of(host) && !nat::has_party_lobby()) {
              dedicated_lobby = lobby_server{host, name};
            }
          },
          scheduler::pipeline::main);
    }
  });
}

void update_lobby_server_name() {
  const auto root = game::ui::UI_Model_GetGlobalModel();
  if (!root) {
    return;
  }
  const auto model = game::ui::UI_Model_GetModelFromPath(
      root, "lobbyRoot.dedicatedServerName");
  if (!model) {
    return;
  }

  // getInfo supplies live_steam_server_name before the join has succeeded.
  // Only publish it once the active lobby matches the responding server.
  const bool joined =
      dedicated_lobby && nat::in_game_lobby_of(dedicated_lobby->address);
  if (!joined) {
    query_arena_name();
  }
  game::ui::UI_Model_SetString(model,
                               joined ? dedicated_lobby->name.c_str() : "");
}

void update_server_lobby() {
  if (game::com::Com_IsRunningUILevel()) {
    update_lobby_server_name();
  }

  static bool requested = false;
  static bool party_sent = false;
  static bool xp_scales_refreshed = false;
  const game::connstate_t state =
      game::cg::clientUIActives->actives[0].connectionState;
  if (state != game::connstate_t::ACTIVE || !game::com::Com_IsInGame()) {
    requested = false;
    party_sent = false;
    xp_scales_refreshed = false;
    nat::leave_server_lobby();
    return;
  }
  const bool on_dedi = is_dedi_server(get_connected_server());
  if (cl_connected_to_dedi.get_bool() != on_dedi) {
    cl_connected_to_dedi.set(on_dedi);
  }
  if (on_dedi && !xp_scales_refreshed) {
    xp_scales_refreshed = true;
    refresh_server_xp_scales(get_connected_server());
  }
  if (!on_dedi || game::server_running() || !nat::has_party_lobby()) {
    return;
  }
  const game::net::netadr_t server = get_connected_server(game::LOCAL_CLIENT_0);
  if (nat::has_party_members()) {
    if (!party_sent) {
      party_sent = true;
      nat::send_party_to_server(server);
    }
  } else if (!requested) {
    requested = true;
    // Usually already joined before connecting
    if (!nat::in_game_lobby_of(server)) {
      nat::join_server_lobby(server);
    }
  }
}

// The loading screen lists the players in our lobby, so joining the server's
// lobby before connecting shows who is already in the match
void join_server_lobby_then_connect(const game::net::netadr_t &addr,
                                    const std::function<void()> &connect) {
  const auto connected = std::make_shared<bool>(false);
  const auto connect_once = [=] {
    if (!std::exchange(*connected, true)) {
      connect();
    }
  };
  nat::join_match_lobby(addr, connect_once);
  const auto deadline = std::chrono::steady_clock::now() + 5s;
  scheduler::schedule(
      [=] {
        if (!*connected && !nat::in_game_lobby_of(addr) &&
            std::chrono::steady_clock::now() < deadline) {
          return scheduler::COND_CONTINUE;
        }
        connect_once();
        return scheduler::COND_END;
      },
      scheduler::pipeline::main, 100ms);
}

void connect_through_server_lobby(const game::net::netadr_t &addr,
                                  const std::function<void()> &connect) {
  // Joining with members still in our party would pull them into the server's
  // lobby without connecting them, so they follow on their own and leave first
  nat::send_party_to_server(addr);
  const auto deadline = std::chrono::steady_clock::now() + 5s;
  scheduler::schedule(
      [=] {
        if (!nat::has_party_members()) {
          join_server_lobby_then_connect(addr, connect);
          return scheduler::COND_END;
        }
        if (std::chrono::steady_clock::now() < deadline) {
          return scheduler::COND_CONTINUE;
        }
        connect();
        return scheduler::COND_END;
      },
      scheduler::pipeline::main, 100ms);
}

void connect_in_mode(const game::net::netadr_t &addr, const game::eModes mode,
                     const std::string_view &mapname,
                     const std::string_view &gametype,
                     const std::string_view &usermap_id,
                     const std::string_view &mod_id,
                     const std::string_view &lobby_view,
                     const game::eGameModes game_mode,
                     const std::function<void()> &retry) {
  // The lambdas below run later, so they need their own copies
  const std::string map{mapname};
  const std::string type{gametype};
  const std::string usermap{usermap_id};
  const std::string mod{mod_id};
  const std::string lobby{lobby_view};
  const auto connect = [=] {
    game::com::Com_SessionMode_SetGameMode(game_mode);
    const auto connect_direct = [=] {
      connect_to_lobby(
          game::com::Com_LocalClient_GetControllerIndex(game::LOCAL_CLIENT_0),
          addr, map, type, usermap, mod);
    };
    with_party_lobby([=] {
      // After rotation an idle Arena lobby can still advertise the previous
      // map. A failed lobby join must not fall back to connecting to that map.
      if (map.empty() ||
          (game_mode == game::eGameModes::LEAGUE && lobby == "game")) {
        if (game_mode == game::eGameModes::LEAGUE) {
          arena_waiting_room = addr;
        }
        if (game_mode == game::eGameModes::LEAGUE && !type.empty()) {
          game::Dvar_SetFromStringByName("ui_gametype", type.c_str(), true);
        }
        if (retry) {
          nat::join_match_lobby(addr, retry);
          return;
        }
        nat::join_match_lobby(addr, [] {
          game::println("Connect failed: Could not join the dedicated lobby.");
          toast::show("Connect failed", "Could not join the dedicated lobby.",
                      "t7_icon_connect_overlays");
        });
        return;
      }
      if (lobby.empty()) {
        if (is_connecting_to_dedi) {
          connect_through_server_lobby(addr, connect_direct);
        } else {
          connect_direct();
        }
        return;
      }
      nat::join_match_lobby(addr, lobby == "party" ? [] {
        game::println("Connect failed: Could not join their party.");
        toast::show("Connect failed", "Could not join their party",
                    "t7_icon_connect_overlays");
      } : std::function<void()>(connect_direct));
    });
  };

  if (ensure_networkmode_online() && game::com::Com_SessionMode_IsMode(mode)) {
    connect();
    return;
  }

  launch_mode(mode);
  const std::chrono::steady_clock::time_point deadline =
      std::chrono::steady_clock::now() + 15s;
  scheduler::schedule(
      [=] {
        if (ensure_networkmode_online() &&
            game::com::Com_SessionMode_IsMode(mode)) {
          connect();
          return scheduler::COND_END;
        }
        if (std::chrono::steady_clock::now() < deadline) {
          return scheduler::COND_CONTINUE;
        }
        if (retry) {
          retry();
          return scheduler::COND_END;
        }
        game::println(
            "Connect failed: Could not switch to the server's game mode.");
        toast::show("Connect failed", "Could not switch to the server's mode",
                    "t7_icon_connect_overlays");
        return scheduler::COND_END;
      },
      scheduler::pipeline::main, 250ms);
}

bool handle_connect_query_response(const bool success,
                                   const game::net::netadr_t &target,
                                   const utils::info_string &info,
                                   const std::function<void()> &retry) {
  if (!success) {
    const std::string msg = utils::string::va(
        "No response from server %u.%u.%u.%u:%hu", target.ipv4.a, target.ipv4.b,
        target.ipv4.c, target.ipv4.d, target.port);
    game::println("Connect failed: {}", msg);
    toast::show("Connect failed",
                utils::string::va("No response. The match may have ended, or "
                                  "a firewall is blocking UDP port %hu.",
                                  target.port),
                "t7_icon_connect_overlays");
    return false;
  }

  const bool dedicated = info.get("dedicated") == "1";
  is_connecting_to_dedi = dedicated;
  weapon_kits::set_server_support(info.get("weaponkits") == "1");
  update_dedi_dvar(dedicated);
  const std::string hostname = info.get("hostname");

  {
    std::scoped_lock lock(hostname_mutex);
    cached_server_hostname = hostname;
    const std::string max_clients_str = info.get("sv_maxclients");
    cached_server_max_clients =
        max_clients_str.empty() ? 0 : atoi(max_clients_str.data());
    cached_server_xp_scale = parse_scale(info.get("xpscale"));
    cached_server_gun_xp_scale = parse_scale(info.get("gunxpscale"));
  }

  if (atoi(info.get("protocol").data()) != PROTOCOL) {
    const char *msg = "Invalid protocol.";
    game::println("Connect failed: {}", msg);
    toast::show("Connect failed", msg, "t7_icon_connect_overlays");
    return false;
  }

  const int32_t sub_protocol = atoi(info.get("sub_protocol").data());
  if (sub_protocol != SUB_PROTOCOL && sub_protocol != (SUB_PROTOCOL - 1)) {
    const char *msg = "Invalid sub-protocol.";
    game::println("Connect failed: {}", msg);
    toast::show("Connect failed", msg, "t7_icon_connect_overlays");
    return false;
  }

  const std::string gamename = info.get("gamename");
  if (gamename != "T7"s) {
    const char *msg = "Invalid gamename.";
    game::println("Connect failed: {}", msg);
    toast::show("Connect failed", msg, "t7_icon_connect_overlays");
    return false;
  }

  // Verify network password
  const std::string server_net_hash = info.get("net_password_hash");
  if (!server_net_hash.empty() && server_net_hash != "0") {
    if (!network_password::is_password_set()) {
      const char *msg = "Server requires a network password.";
      game::println("Connect failed: {}", msg);
      toast::show("Connect failed", msg, "t7_icon_connect_overlays");
      return false;
    }

    const std::string client_hash =
        network_password::get_password_hash_string();
    if (client_hash != server_net_hash) {
      const char *msg = "Network password mismatch.";
      game::println("Connect failed: {}", msg);
      toast::show("Connect failed", msg, "t7_icon_connect_overlays");
      return false;
    }
  } else if (network_password::is_password_set()) {
    game::println("Client has network password set but server does not. "
                  "Allowing connection.");
  }

  const std::string mapname = info.get("mapname");
  const std::string lobby =
      is_connecting_to_dedi && info.get("sv_running") == "1"
          ? std::string{}
          : info.get("lobby");
  if (mapname == "core_frontend" && lobby.empty()) {
    game::println("Connect failed: The host is in the menus, not in a match.");
    toast::show("Friend in menus",
                "They are not in a match. Ask them to open their party, then "
                "join from your friends list.",
                "t7_icon_connect_overlays");
    return false;
  }
  // A dedicated host can advertise its game lobby before loading a map.
  const bool waiting_for_map = mapname.empty() && is_connecting_to_dedi &&
                               info.get("sv_running") == "0" && lobby == "game";
  if (mapname.empty() && !waiting_for_map) {
    const char *msg = "Invalid map.";
    game::println("Connect failed: {}", msg);
    toast::show("Connect failed", msg, "t7_icon_connect_overlays");
    return false;
  }

  const std::string gametype = info.get("gametype");
  if (gametype.empty() && !waiting_for_map) {
    const char *msg = "Invalid gametype.";
    game::println("Connect failed: {}", msg);
    toast::show("Connect failed", msg, "t7_icon_connect_overlays");
    return false;
  }

  if (error_help::refuse_missing_mode(mapname)) {
    return false;
  }

  const std::string mod_id = info.get("modId");
  const std::string mod_stack_list = info.get("modStack");
  const workshop::content_info server_mod{
      info.get("modHash"),
      std::strtoull(info.get("modBuilt").data(), nullptr, 10)};
  const workshop::content_info server_map{
      info.get("usermapHash"),
      std::strtoull(info.get("usermapBuilt").data(), nullptr, 10)};

  const std::string workshop_id = info.get("workshop_id").empty()
                                      ? info.get("usermapId")
                                      : info.get("workshop_id");
  const std::string base_uri = info.get("sv_wwwBaseURL").empty()
                                   ? info.get("sv_wwwBaseUrl")
                                   : info.get("sv_wwwBaseURL");

  const std::string playmode = info.get("playmode");
  const game::eModes mode =
      static_cast<game::eModes>(std::atoi(playmode.data()));
  // const game::XUID xuid = strtoull(info.get("xuid").data(), nullptr, 16);

  const bool arena =
      is_connecting_to_dedi && mode == game::eModes::MULTIPLAYER &&
      (info.get("arena") == "1" ||
       info.get("gamemode") ==
           std::to_string(static_cast<int>(game::eGameModes::LEAGUE)));
  const auto game_mode =
      arena ? game::eGameModes::LEAGUE : game::eGameModes::MATCHMAKING_PLAYLIST;

  // Stock maps have no usermap entry, so the id stays empty
  const game::ugc::OptionalUGCItemRef usermap_item =
      waiting_for_map ? game::ugc::OptionalUGCItemRef{}
                      : game::ugc::UGC_GetUsermapByInternalName(mapname);
  const std::string usermap_id =
      usermap_item.has_value() ? usermap_item->get().publisherId : "";
  const std::string addr_str = target.toString();
  scheduler::once(
      [=] {
        // Always save latest address for mod reconnect (mod unload/reload)
        workshop::set_pending_mod_reconnect(addr_str);

        if (mapname == "core_frontend" ||
            ((waiting_for_map ||
              workshop::check_valid_usermap_id(mapname, usermap_id, workshop_id,
                                               base_uri)) &&
             workshop::check_valid_mod_id(mod_id, {}, base_uri) &&
             workshop::check_valid_mod_stack(mod_stack_list) &&
             workshop::check_matching_content(
                 mod_id, server_mod, mapname, workshop_id,
                 waiting_for_map ? workshop::content_info{} : server_map,
                 base_uri))) {
          mod_stack::set(mod_stack_list);
          dedicated_lobby = dedicated
                                ? std::optional(lobby_server{target, hostname})
                                : std::nullopt;
          connect_in_mode(target, mode, mapname, gametype, usermap_id, mod_id,
                          lobby, game_mode, retry);
        } else {
          const char *msg = utils::string::va(
              "Missing or invalid workshop/map dependencies for server %s.",
              addr_str.c_str());
          game::println("Connect failed: {}", msg);
          toast::show("Connect failed", "Missing workshop/map dependencies",
                      "t7_icon_connect_overlays");
          // Let Workshop handle reconnects without a competing Arena retry.
          workshop::set_pending_download_reconnect(addr_str);
        }
      },
      scheduler::pipeline::main);
  return true;
}

void prepare_connect(const game::net::netadr_t &target) {
  arena_waiting_room.reset();
  connect_host = target;

  profile_infos::clear_profile_infos();
}

void connect_finish(const game::net::netadr_t &target) {
  prepare_connect(target);
  const auto request = ++connect_request;
  query_server(connect_host,
               [request](bool success, const game::net::netadr_t &host,
                         const utils::info_string &info, uint32_t) {
                 if (request == connect_request)
                   handle_connect_query_response(success, host, info, {});
               });
}

void connect_stub(const char *address) {
  if (address != nullptr) {
    const std::string address_copy = normalize_connect_address(address);

    const auto friend_unavailable = [](const char *reason) {
      game::println("Connect failed: {}", reason);
      toast::show("Friend unavailable", reason, "t7_icon_connect_overlays");
    };

    const bool is_loopback = address_copy.starts_with("127.");
    if (const auto friend_id =
            is_loopback ? 0 : friends::find_browser_route(address_copy)) {
      if (!friends::connect_to_friend(friend_id)) {
        friend_unavailable("No joinable match was found");
      }
      return;
    }

    if (address_copy == "0.0.0.0" || address_copy.starts_with("0.0.0.0:")) {
      friend_unavailable("Friend is offline or their party is closed");
      return;
    }

    toast::show("Connecting", address_copy, "t7_icon_connect_overlays");

    const network::resolvedAddrCallback_t resolve_cb =
        [address_copy](game::net::netadr_t target) -> void {
      scheduler::once(
          [address_copy, target] {
            if (target.type == game::net::netadrtype_t::BAD) {
              game::println("Connect failed: invalid address \"{}\"",
                            address_copy);
              toast::show("Connect failed", "Invalid address",
                          "t7_icon_connect_overlays");
              return;
            }

            if (network::is_ip_address(target) &&
                (target.addr == 0 || target.port == 0)) {
              game::println(
                  "Connect failed: Friend is offline or their party is closed");
              toast::show("Friend unavailable",
                          "Friend is offline or their party is closed",
                          "t7_icon_connect_overlays");
              return;
            }

            connect_finish(target);
          },
          scheduler::pipeline::main);
    };
    // Resolve the address on a background thread.
    network::address_from_string_async(address_copy, resolve_cb);
  } else {
    connect_finish(connect_host);
  }
}

void send_server_query(server_query &query) {
  query.sent = true;
  query.query_time = std::chrono::high_resolution_clock::now();
  query.challenge = utils::cryptography::random::get_challenge();

  network::send(query.host, "getInfo", query.challenge);
}

void handle_info_response(const game::net::netadr_t &target,
                          const network::data_view &data,
                          game::LocalClientNum_t clientNum) {

  bool found_query = false;
  server_query query{};

  const utils::info_string info{data};

  get_server_queries().access([&](std::vector<server_query> &server_queries) {
    for (std::vector<server_query>::iterator i = server_queries.begin();
         i != server_queries.end(); ++i) {
      const bool broadcast =
          i->host.addr == INADDR_BROADCAST && i->host.port == target.port;
      if ((broadcast || network::are_addresses_equal(i->host, target)) &&
          i->challenge == info.get("challenge")) {
        found_query = true;
        if (broadcast) {
          query = *i;
          query.host = target;
        } else {
          query = std::move(*i);
          i = server_queries.erase(i);
        }
        break;
      }
    }
  });

  if (found_query) {
    const std::chrono::nanoseconds ping =
        std::chrono::high_resolution_clock::now() - query.query_time;
    const std::chrono::milliseconds::rep ping_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(ping).count();

    query.callback(true, query.host, info, static_cast<uint32_t>(ping_ms));
  }
}

void cleanup_queried_servers() {
  std::vector<server_query> removed_queries{};

  if (game::com::Com_IsRunningUILevel()) {
    get_server_queries().access([&](std::vector<server_query> &server_queries) {
      size_t sent_queries = 0;

      const std::chrono::high_resolution_clock::time_point now =
          std::chrono::high_resolution_clock::now();
      for (std::vector<server_query>::iterator i = server_queries.begin();
           i != server_queries.end();) {
        if (!i->sent) {
          if (++sent_queries < 40) {
            send_server_query(*i);
          }

          ++i;
          continue;
        }

        if ((now - i->query_time) < 1s) {
          ++i;
          continue;
        }

        removed_queries.emplace_back(std::move(*i));
        i = server_queries.erase(i);
      }
    });

    const utils::info_string empty{};
    for (const server_query &query : removed_queries) {
      query.callback(false, query.host, empty, 0);
    }
  }
}
} // namespace

void connect(const game::net::netadr_t &target) { connect_finish(target); }

void connect(const game::net::netadr_t &target, const utils::info_string &info,
             std::function<void()> retry) {
  prepare_connect(target);
  if (!handle_connect_query_response(true, target, info, retry)) {
    retry();
  }
}

void query_server(const game::net::netadr_t &host, query_callback callback) {
  server_query query{};
  query.sent = false;
  query.host = host;
  query.callback = std::move(callback);

  get_server_queries().access([&](std::vector<server_query> &server_queries) {
    server_queries.emplace_back(std::move(query));
  });
}

game::net::netadr_t
get_connected_server(game::LocalClientNum_t localClientNum) {
  return game::cl::CL_GetLocalClientConnection(localClientNum)->serverAddress;
}

game::net::netadr_t get_connect_host() { return connect_host; }

bool is_direct_connect() { return direct_connect; }

// Set the same lobby context as the leader before the first game lobby
// update. Otherwise the member can reload the frontend to switch base mods.
void follow_arena_host(const game::net::netadr_t &addr) {
  ++connect_request;
  connect_host = addr;
  arena_waiting_room = addr;
  update_dedi_dvar(true);
  game::com::Com_SessionMode_SetGameMode(game::eGameModes::LEAGUE);
}

bool is_arena_waiting_room(const game::net::netadr_t &addr) {
  return arena_waiting_room && is_dedi_server(addr) &&
         network::are_addresses_equal(*arena_waiting_room, addr);
}

bool in_arena_waiting_room_session() {
  if (!arena_waiting_room || !is_dedi_server(*arena_waiting_room) ||
      !nat::in_game_lobby_of(*arena_waiting_room)) {
    return false;
  }
  const auto *session =
      game::lobby::client::LobbyClient_GetSession(game::lobby::LobbyType::GAME);
  return session && session->mode == game::lobby::LobbyMode::ARENA;
}

bool is_dedi_server(const game::net::netadr_t &addr) {
  return dedi_server && network::are_addresses_equal(*dedi_server, addr);
}

bool is_host(const game::net::netadr_t &addr) {
  return network::are_addresses_equal(get_connected_server(), addr) ||
         network::are_addresses_equal(connect_host, addr);
}

uint16_t get_local_port() {
  const uint16_t port = network::get_bound_port();
  return port == 0 ? game::port() : port;
}

std::string get_server_hostname() {
  std::scoped_lock lock(hostname_mutex);
  return cached_server_hostname;
}

int get_server_max_clients() {
  std::scoped_lock lock(hostname_mutex);
  return cached_server_max_clients;
}

void clear_server_info() {
  std::scoped_lock lock(hostname_mutex);
  cached_server_hostname.clear();
  cached_server_max_clients = 0;
  cached_server_xp_scale.reset();
  cached_server_gun_xp_scale.reset();
}

namespace {
std::optional<float> dedicated_server_scale(const std::optional<float> &scale) {
  if (game::server_running() || !is_dedi_server(get_connected_server())) {
    return std::nullopt;
  }
  std::scoped_lock lock(hostname_mutex);
  return scale;
}

// The HUD's 2XP badges check the player's own XP scale dvars, not the scale the
// dedicated server gives out. A hosted match gives out the scale dvars no
// matter which double XP groups the game puts the player in (none while a mod
// is loaded).
float live_get_xp_scale_stub(const game::ControllerIndex_t controller_index) {
  if (const std::optional<float> scale =
          dedicated_server_scale(cached_server_xp_scale)) {
    return *scale;
  }
  if (game::server_running()) {
    return game::xp_scale();
  }
  return live_get_xp_scale_hook.invoke<float>(controller_index);
}

float live_get_gun_xp_scale_stub(
    const game::ControllerIndex_t controller_index) {
  if (const std::optional<float> scale =
          dedicated_server_scale(cached_server_gun_xp_scale)) {
    return *scale;
  }
  if (game::server_running()) {
    return game::gun_xp_scale();
  }
  return live_get_gun_xp_scale_hook.invoke<float>(controller_index);
}
} // namespace

struct component final : client_component {
  DEFINE_COMPONENT_NAME("party");

  void post_unpack() override {
    cl_connected_to_dedi = game::register_dvar_bool(
        "cl_connected_to_dedi", false, game::dvarFlags_e::NONE,
        "True when connected to a dedicated server");

    live_get_xp_scale_hook.create(game::live::Live_GetXPScale.get(),
                                  live_get_xp_scale_stub);
    live_get_gun_xp_scale_hook.create(game::live::Live_GetGunXPScale.get(),
                                      live_get_gun_xp_scale_stub);

    utils::hook::jump(game::select(0x141ED9670, 0x0), &connect_stub);

    command::add("boiii_reconnect", [] {
      if (connect_host.type == game::net::netadrtype_t::BAD) {
        toast::show("Reconnect", "No previous server",
                    "t7_icon_connect_overlays");
        return;
      }
      connect_finish(connect_host);
    });

    network::on("infoResponse", handle_info_response);

    scheduler::loop(cleanup_queried_servers, scheduler::pipeline::main, 100ms);
    scheduler::loop(update_server_lobby, scheduler::pipeline::main, 500ms);

    sv_map_hook.create(game::sv::SV_Map_f.get(),
                       sv_map_in_mode_stub<&sv_map_hook>);
    sv_devmap_hook.create(game::sv::SV_DevMap_f.get(),
                          sv_map_in_mode_stub<&sv_devmap_hook>);
  }

  void pre_destroy() override {
    get_server_queries().access([](std::vector<server_query> &s) { s = {}; });
  }
};
} // namespace party

REGISTER_COMPONENT(party::component)
