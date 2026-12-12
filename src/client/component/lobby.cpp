#include <std_include.hpp>

#include <game/utils.hpp>
#include <loader/component_loader.hpp>

#include "game_event.hpp"
#include "nat.hpp"
#include "network.hpp"
#include "party.hpp"

#include <utils/hook.hpp>

namespace lobby {
using namespace game;
using namespace game::lobby;
using namespace game::lobby::msg;
namespace {

template <const auto Val> decltype(Val) return_const() { return Val; }

utils::hook::detour build_route_list_hook;
void build_route_list_stub(ControllerIndex_t controllerIndex,
                           session::LobbySession *lobbySession,
                           session::SessionClient *outClient, XUID ourXuid,
                           int32_t *routeList) {
  if (party::cl_connected_to_dedi.get_bool()) {
    std::fill_n(routeList, MAX_PLAYERS, 0);
    return;
  }
  build_route_list_hook.invoke<void>(controllerIndex, lobbySession, outClient,
                                     ourXuid, routeList);
}

utils::hook::detour build_host_route_list_hook;
void build_host_route_list_stub(ControllerIndex_t controllerIndex,
                                session::LobbySession *lobbySession,
                                session::SessionClient *outClient, XUID ourXuid,
                                int32_t *routeList) {
  if (!party::cl_connected_to_dedi.get_bool() ||
      lobbySession->type != LobbyType::GAME) {
    build_host_route_list_hook.invoke<void>(controllerIndex, lobbySession,
                                            outClient, ourXuid, routeList);
    return;
  }
  for (int32_t i = 0; i < MAX_PLAYERS; ++i) {
    const session::SessionClient &client = lobbySession->client[i];
    if (client.activeClient && client.xuid != ourXuid) {
      *routeList |= 1 << i;
    }
  }
}

utils::hook::detour server_status_not_running_hook;
void server_status_not_running_stub(session::LobbyGameData *gameData) {
  if (!party::cl_connected_to_dedi.get_bool() ||
      party::in_arena_waiting_room_session()) {
    server_status_not_running_hook.invoke<void>(gameData);
  }
}

// A dedicated server's lobby keeps the gametype, map and playlist it started
// with, so like a lobby we host, leave them to the match we connect to.
// Applying them while loading in mismatches the clientfields
bool is_local_host_stub(const session::LobbySession *lobbySession) {
  return session::LobbySession_IsLocalHost(lobbySession) ||
         (party::cl_connected_to_dedi.get_bool() &&
          nat::in_game_lobby_of(party::get_connect_host()) &&
          !party::in_arena_waiting_room_session());
}

utils::hook::detour connect_from_lobby_hook;
void connect_from_lobby_stub(ControllerIndex_t controllerIndex,
                             net::XSESSION_INFO *hostInfo,
                             const net::netadr_t *addr, int numPublicSlots,
                             int numPrivateSlots, const char *mapname,
                             const char *gametype, const char *usermap) {
  if (!party::is_direct_connect() && party::is_dedi_server(*addr) &&
      !party::in_arena_waiting_room_session()) {
    return;
  }
  connect_from_lobby_hook.invoke<void>(controllerIndex, hostInfo, addr,
                                       numPublicSlots, numPrivateSlots, mapname,
                                       gametype, usermap);
}
utils::hook::detour add_client_at_position_hook;
session::SessionClient *add_client_at_position_stub(
    ControllerIndex_t controllerIndex, session::LobbySession *lobbySession,
    XUID xuid, const char *gamertag, bool isGuest,
    dw::net::bdCommonAddrRef commonAdr, LobbyID lobbyID, XUID probedXuid,
    int32_t qport, net::netsrc_t localNetID, ClientNum_t atPosition,
    uint8_t latencyBand, ContentFlags dlcBits, uint32_t joinOrder,
    const char *reason) {
  if (atPosition == INVALID_CLIENT_INDEX &&
      lobbySession == LobbyHostData_GetSession(LobbyType::GAME)) {
    foreach_connected_client([&](sv::client_s &client, ClientNum_t num) {
      if (client.get_xuid() == xuid && num < MAX_PLAYERS &&
          !lobbySession->client[num].xuid) {
        atPosition = num;
      }
    });
  }
  return add_client_at_position_hook.invoke<session::SessionClient *>(
      controllerIndex, lobbySession, xuid, gamertag, isGuest, commonAdr,
      lobbyID, probedXuid, qport, localNetID, atPosition, latencyBand, dlcBits,
      joinOrder, reason);
}

// Free-for-all gives every player a team of their own, which the server's lobby
// keeps and hands back as the assigned team in the next match. A team the new
// gametype doesn't have has no spawns, so the match aborts and rotates on
void clear_unused_lobby_teams() {
  session::LobbySession *lobbySession =
      LobbyHostData_GetSession(LobbyType::GAME);
  const auto team_count = static_cast<team_t>(
      com::gts::Com_GametypeSettings_GetUInt("teamCount", false));
  if (!lobbySession || team_count < team_t::TEAM_AXIS) {
    return;
  }
  for (int32_t i = 0; i < MAX_PLAYERS; ++i) {
    team_t &team = lobbySession->lobbyData.lobbyGame.client[i].team;
    if (team > team_count && team < team_t::TEAM_SPECTATOR) {
      team = team_t::TEAM_FREE;
    }
  }
}
} // namespace
class component final : public generic_component {
  DEFINE_COMPONENT_NAME("lobby");

public:
  void post_unpack() override {
    // Always return false for `Com_SessionMode_IsPublicOnlineGame` check in
    // `LobbyHost_IsPartyAllowed`, ensuring that players can always hot-join a
    // lobby and be allowed a slot during runtime
    utils::hook::call(host::party::LobbyHost_IsPartyAllowed.offset(0x9a),
                      return_const<false>);

    // Always return false for `Com_SessionMode_IsPublicOnlineGame` check in
    // `LobbyHost_CanFit`, ensuring that players can always hot-join a
    // lobby and be allowed a slot during runtime
    utils::hook::call(
        host::LobbyHost_CanFit.offset(game::select_value(0x6e, 0x69)),
        return_const<false>);

    if (game::is_server()) {
      add_client_at_position_hook.create(
          session::LobbySession_AddClientAtPosition.get(),
          add_client_at_position_stub);
      game_event::on_g_init_game(clear_unused_lobby_teams);
    }

    if (game::is_client()) {
      for (const size_t offset : {0xa4, 0x26d}) {
        utils::hook::call(host::LobbyHost_HandleJoinRequest.offset(offset),
                          return_const<LobbyNetworkMode::LIVE>);
      }
      build_route_list_hook.create(
          game::lobby::voice::LobbyVoice_BuildRouteList.get(),
          build_route_list_stub);
      build_host_route_list_hook.create(
          game::lobby::voice::LobbyVoice_BuildHostRouteList.get(),
          build_host_route_list_stub);
      server_status_not_running_hook.create(
          client::ServerStatusNotRunning.get(), server_status_not_running_stub);
      utils::hook::call(client::LobbyClient_UpdateGameServerData.offset(0x66),
                        is_local_host_stub);
      connect_from_lobby_hook.create(cl::CL_ConnectFromLobby.get(),
                                     connect_from_lobby_stub);
      utils::hook::set<uint32_t>(
          game::lobby::voice::TransmitQueuedVoiceData.offset(0x58), 40);
      utils::hook::set<uint8_t>(
          game::lobby::voice::TransmitQueuedVoiceData.offset(0x64), 2);
      utils::hook::set<uint32_t>(
          game::lobby::voice::LobbyVoice_Update.offset(0x101), 40);
      for (const size_t offset : {0xbc, 0x10d}) {
        utils::hook::set<uint8_t>(
            game::lobby::voice::LobbyVoice_Update.offset(offset), 2);
      }
    }
  }
};
} // namespace lobby

REGISTER_COMPONENT(lobby::component)
