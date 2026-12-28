#include <std_include.hpp>

#include "game/impl/ugc/ugc.hpp"
#include "loader/component_loader.hpp"

#include "game/utils.hpp"

#include "command.hpp"
#include "getinfo.hpp"
#include "imgui_overlay.hpp"
#include "nat.hpp"
#include "network.hpp"
#include "network_password.hpp"
#include "party.hpp"
#include "profile_infos.hpp"
#include "scheduler.hpp"
#include "toast.hpp"
#include "workshop/workshop.hpp"

#include <utils/follow_gate.hpp>
#include <utils/hook.hpp>
#include <utils/peer_table.hpp>
#include <utils/printable.hpp>
#include <utils/string.hpp>

#include <sstream>

namespace nat {
namespace {
// Joining needs no secret: a closed party answers nobody, and the network
// password decides who may join an open one or a match
constexpr const char *LOBBY_TOKEN = "match";

bool party_open{};

struct lobby_request {
  bool active{};
  game::net::netadr_t host{};
  std::chrono::steady_clock::time_point expires;
  std::function<void()> fallback;
};

lobby_request lobby_joining;
std::function<void()> game_join_fallback;
std::optional<game::net::netadr_t> server_lobby;

// Address and XUID of the host that let us into a lobby
typedef std::pair<game::net::netadr_t, game::XUID> joinedHost_t;
std::optional<joinedHost_t> party_lobby_host;
std::optional<joinedHost_t> game_lobby_host;
utils::follow_gate follow_requests;

std::mutex peers_mutex;
utils::peer_table<game::net::netadr_t, network::are_addresses_equal, 256, 4>
    lobby_peers;
utils::hook::detour dw_common_addr_to_netadr_hook;
utils::hook::detour dw_get_connection_status_hook;

std::string payload_string(const network::data_view &data) {
  return {reinterpret_cast<const char *>(data.data()), data.size()};
}

std::vector<std::string> fields(const std::string &value) {
  std::istringstream input(value);
  std::vector<std::string> result;
  for (std::string field; input >> field;)
    result.emplace_back(std::move(field));
  return result;
}

std::string to_hex(const void *data, const size_t size) {
  std::string result;
  for (size_t i = 0; i < size; ++i)
    result += std::format("{:02x}", static_cast<const uint8_t *>(data)[i]);
  return result;
}

bool from_hex(const std::string &text, void *out, const size_t size) {
  if (text.size() != size * 2)
    return false;
  uint8_t *bytes = static_cast<uint8_t *>(out);
  for (size_t i = 0; i < size; ++i) {
    if (std::from_chars(text.data() + i * 2, text.data() + i * 2 + 2, bytes[i],
                        16)
            .ec != std::errc{})
      return false;
  }
  return true;
}

std::string peer_key(const game::net::XNADDR &address) {
  return std::string(reinterpret_cast<const char *>(address.addrBuff),
                     sizeof(game::net::XNADDR));
}

void add_peer(const game::net::XNADDR &address,
              const game::net::netadr_t &endpoint) {
  {
    std::scoped_lock lock(peers_mutex);
    if (!lobby_peers.add(peer_key(address), endpoint)) {
      printf("Too many lobby peers, ignoring %s\n",
             network::address_to_string(endpoint).c_str());
      return;
    }
  }
  profile_infos::distribute_profile_infos_to_user(endpoint);
}

std::optional<game::net::netadr_t> find_peer(const game::net::XNADDR &address) {
  constexpr size_t ENDPOINT_SIZE = 6;
  std::scoped_lock lock(peers_mutex);
  const std::string wanted = peer_key(address);
  for (const auto &[key, endpoint] : lobby_peers.peers()) {
    if (key == wanted)
      return endpoint;
  }

  std::optional<game::net::netadr_t> match;
  for (const auto &[key, endpoint] : lobby_peers.peers()) {
    if (std::memcmp(key.data(), address, ENDPOINT_SIZE) == 0) {
      if (match)
        return std::nullopt;
      match = endpoint;
    }
  }
  return match;
}

bool dw_common_addr_to_netadr_stub(game::net::netadr_t *netadr,
                                   const game::net::XNADDR &common_addr,
                                   const game::net::bdSecurityID *sec_id) {
  if (const std::optional<game::net::netadr_t> peer = find_peer(common_addr)) {
    *netadr = *peer;
    return true;
  }
  return dw_common_addr_to_netadr_hook.invoke<bool>(netadr, common_addr,
                                                    sec_id);
}

int32_t dw_get_connection_status_stub(const game::net::netadr_t *netadr) {
  constexpr int32_t CONNECTED = 2;
  return is_lobby_peer(*netadr)
             ? CONNECTED
             : dw_get_connection_status_hook.invoke<int32_t>(netadr);
}

game::net::HostInfo *lobby_host_info(
    const game::lobby::LobbyType type = game::lobby::LobbyType::PRIVATE) {
  if (!game::lobby::LobbyHost_IsHost(type))
    return nullptr;
  game::lobby::session::LobbySession *session =
      game::lobby::LobbyHostData_GetSession(type);
  return session ? &session->host.info : nullptr;
}

bool is_lobby_address(const game::net::netadr_t &address) {
  return network::is_connectable_address(address) ||
         (network::is_ip_address(address) && address.ipv4.a == 127);
}

bool hosting_match() {
  return getinfo::is_host() && !game::com::Com_IsRunningUILevel();
}

// The match somebody else hosts that we play in
std::optional<game::net::netadr_t> joined_match() {
  if (hosting_match() || !game::com::Com_IsInGame())
    return std::nullopt;
  const game::net::netadr_t server = party::get_connected_server();
  if (!network::are_addresses_equal(server, party::get_connect_host()) ||
      !network::is_connectable_address(server))
    return std::nullopt;
  return server;
}

bool can_host() {
  return hosting_match() || lobby_host_info() ||
         lobby_host_info(game::lobby::LobbyType::GAME) || joined_match();
}

void show_error(const std::string &message) {
  game::ui::UI_OpenErrorPopupWithMessage(game::LOCAL_CLIENT_0,
                                         game::errorCode::UI, message.c_str());
}

void connect_to(const game::net::netadr_t &endpoint) {
  const std::string address = network::address_to_string(endpoint);
  if (!address.empty()) {
    party::connect(endpoint);
  }
}

void request_lobby(const game::net::netadr_t &host,
                   std::function<void()> fallback = {}) {
  const game::net::HostInfo *own = lobby_host_info();
  if (!own) {
    if (fallback) {
      fallback();
      return;
    }
    show_error("Open the Multiplayer or Zombies menu first, then connect "
               "again.");
    return;
  }
  lobby_joining = {true, host, std::chrono::steady_clock::now() + 4s,
                   std::move(fallback)};
  network::send(host, "lobbyJoin",
                std::string(LOBBY_TOKEN) + " " +
                    to_hex(own->serializedAdr.addrBuff,
                           sizeof(own->serializedAdr.addrBuff)));
}

void show_join_failure(const uint16_t port) {
  show_error(std::format(
      "The other game did not answer.\n\nBoth PCs must be on the same local "
      "network, and Windows Firewall has to allow BOIII on both (UDP port {} "
      "on the host). If it keeps failing, restart the host's game.",
      port));
}

void lobby_join_complete(int32_t, const game::lobby::join::JoinResult result) {
  using game::lobby::join::JoinResult;
  const std::function<void()> fallback = std::exchange(game_join_fallback, {});
  if (result != JoinResult::SUCCESS && fallback) {
    fallback();
    return;
  }
  std::string message;
  switch (result) {
  case JoinResult::SUCCESS:
    return;
  case JoinResult::LOBBY_FULL:
  case JoinResult::COULD_NOT_RESERVE:
    message = "The lobby is full.";
    break;
  case JoinResult::NOT_JOINABLE_NOT_IDLE:
  case JoinResult::MIGRATE_IN_PROGRESS:
    message = "The lobby is busy starting or changing a match. Try "
              "again in a few seconds.";
    break;
  case JoinResult::JOIN_DISABLED:
  case JoinResult::NOT_JOINABLE_NOT_HOSTING:
  case JoinResult::NOT_JOINABLE_CLOSED:
  case JoinResult::NOT_JOINABLE_INVITE_ONLY:
  case JoinResult::NOT_JOINABLE_FRIENDS_ONLY:
    message = "The party is closed. Ask its host to open it.";
    break;
  case JoinResult::NETWORK_MODE_MISMATCH:
    message = "One of you is in LAN or offline mode. Both of you need to be "
              "in online play.";
    break;
  case JoinResult::MISMATCH_PROTOCOL_VERSION:
  case JoinResult::MISMATCH_NETFIELD_CHECKSUM:
  case JoinResult::MISMATCH_FFOTD_VERSION_TO_NEW:
  case JoinResult::MISMATCH_FFOTD_VERSION_TO_OLD:
  case JoinResult::MISMATCH_PLAYLISTID:
  case JoinResult::MISMATCH_PLAYLIST_VERSION_TO_NEW:
  case JoinResult::MISMATCH_PLAYLIST_VERSION_TO_OLD:
    message = "Your game doesn't match the host's. Both of you should "
              "update BOIII to the same version.";
    break;
  case JoinResult::JOIN_ALREADY_IN_PROGRESS:
    message = "Already joining a lobby. Please wait.";
    break;
  case JoinResult::INVALID:
    message = "The lobby refused the join. Try again in a few seconds.";
    break;
  default:
    message = std::format(
        "The lobby stopped responding while joining (code {}). Try "
        "again. If it keeps failing, a firewall is blocking UDP traffic: "
        "allow BOIII through Windows Firewall on both PCs.",
        static_cast<uint32_t>(result));
    break;
  }
  show_error(message);
}

void join_lobby(const game::net::netadr_t &host,
                const std::vector<std::string> &parts) {
  game::net::HostInfo info{};
  info.xuid = std::strtoull(parts[1].c_str(), nullptr, 16);
  info.serializedAdr.valid = 1;
  if (!info.xuid ||
      !from_hex(parts[2], info.serializedAdr.addrBuff,
                sizeof(info.serializedAdr.addrBuff)) ||
      !from_hex(parts[3], &info.secId, sizeof(info.secId)) ||
      !from_hex(parts[4], &info.secKey, sizeof(info.secKey)))
    return;

  const game::lobby::LobbyType target = parts[5] == "game"
                                            ? game::lobby::LobbyType::GAME
                                            : game::lobby::LobbyType::PRIVATE;
  std::vector<std::string> content(5);
  size_t name_index = 6;
  if (parts[6].starts_with("c:")) {
    content = utils::string::split(parts[6].substr(2), ':');
    content.resize(5);
    name_index = 7;
  }
  std::string name;
  for (size_t i = name_index; i < parts.size(); ++i)
    name.append(name.empty() ? "" : " ").append(parts[i]);
  utils::string::copy(info.name, name.c_str());

  if (target == game::lobby::LobbyType::GAME) {
    game_lobby_host = {host, info.xuid};
    if (!game_join_fallback) {
      game_join_fallback = [host] { connect_to(host); };
    }
  } else {
    party_lobby_host = {host, info.xuid};
    game_join_fallback = {};
  }

  const auto fail = [](const std::string &message) {
    if (const std::function<void()> fallback =
            std::exchange(game_join_fallback, {})) {
      fallback();
    } else if (!message.empty()) {
      show_error(message);
    }
  };

  const bool on_server =
      server_lobby && network::are_addresses_equal(*server_lobby, host);
  if ((game::com::Com_IsInGame() && !on_server) || !lobby_host_info()) {
    fail("Leave your current match to join this lobby.");
    return;
  }

  const std::string &mod = content[0];
  const std::string &map = content[1];
  const std::string &usermap = content[2];
  const std::string host_mod =
      mod.empty() && !usermap.empty() ? std::string{"usermaps"} : mod;
  const std::string loaded_mod = game::ugc::UGC_ActiveMod_PublisherId();
  const bool same_mod =
      loaded_mod == host_mod || (host_mod.empty() && loaded_mod == "usermaps");
  const bool needs_usermaps = host_mod == "usermaps" && loaded_mod.empty();
  if (needs_usermaps) {
    game_join_fallback = {};
  } else if (game_join_fallback && !same_mod) {
    fail({});
    return;
  }

  if (!workshop::check_valid_mod_id(mod, {content[3]}) ||
      (target == game::lobby::LobbyType::GAME && !map.empty() &&
       !workshop::check_valid_usermap_id(map, usermap, {content[4]}))) {
    game_join_fallback = {};
    return;
  }

  if (!same_mod) {
    workshop::setup_same_mod_as_host(game::LOCAL_CLIENT_0, usermap, host_mod);
    if (!on_server)
      scheduler::once([host] { connect_to(host); }, scheduler::pipeline::main,
                      3s);
    return;
  }

  add_peer(info.serializedAdr.addrBuff, host);
  using game::lobby::LobbyType;
  if (!game::lobby::join::LobbyJoin_Begin(
          0,
          game::com::Com_LocalClient_GetControllerIndex(game::LOCAL_CLIENT_0),
          LobbyType::PRIVATE, target, lobby_join_complete)) {
    fail("Already joining a lobby. Please wait.");
    return;
  }
  game::lobby::join::LobbyJoin_Add(
      info.xuid, info.name, &info.secId, &info.secKey, &info.serializedAdr,
      target == LobbyType::GAME ? game::lobby::join::JoinType::PLAYLIST
                                : game::lobby::join::JoinType::FRIEND,
      0);
  game::lobby::join::LobbyJoin_Finalize();
}

void update_lobby_request() {
  if (!lobby_joining.active ||
      std::chrono::steady_clock::now() < lobby_joining.expires)
    return;

  lobby_joining.active = false;
  if (const std::function<void()> fallback =
          std::exchange(lobby_joining.fallback, {})) {
    fallback();
  } else {
    printf("Could not join the lobby: the host did not answer\n");
    show_join_failure(lobby_joining.host.port);
  }
}

void refresh_lobby_buttons() {
  if (const uint16_t global = game::ui::UI_Model_GetGlobalModel()) {
    if (const uint16_t model = game::ui::UI_Model_CreateModelFromPath(
            global, "lobbyRoot.lobbyButtonUpdate"))
      game::ui::UI_Model_ForceNotify(model);
  }
}

void set_open(const bool enabled) {
  party_open = enabled;
  game::Dvar_SetFromStringByName("party_open", enabled ? "1" : "0", true);
  refresh_lobby_buttons();
  game::Dvar_SetFromStringByName("com_pauseSupported", enabled ? "0" : "1",
                                 true);
}

void party_open_command(const command::params &params) {
  const bool enabled =
      params.size() > 1 ? std::atoi(params.get(1)) != 0 : !party_open;
  if (enabled && !can_host()) {
    toast::error("Party", "Only the host of a lobby can open it");
    return;
  }
  set_open(enabled);
  printf("Your party is %s\n", enabled ? "open" : "closed");
  if (enabled)
    toast::success("Party open", "Players on your network can join you by IP");
  else
    toast::info("Party closed", "Nobody new can join your party");
}

void receive_lobby_join(const game::net::netadr_t &sender,
                        const network::data_view &data,
                        game::LocalClientNum_t) {
  const std::vector<std::string> parts = fields(payload_string(data));
  if (parts.size() != 2 || parts[0] != LOBBY_TOKEN ||
      joinable_lobby().empty() || !is_lobby_address(sender) ||
      !network_password::may_join(sender))
    return;

  if (const std::optional<game::net::netadr_t> server = joined_match()) {
    network::send(sender, "lobbyGame",
                  parts[0] + " " + network::address_to_string(*server));
    return;
  }

  const game::net::HostInfo *game_lobby =
      lobby_host_info(game::lobby::LobbyType::GAME);
  const game::net::HostInfo *host = game_lobby ? game_lobby : lobby_host_info();
  game::net::XNADDR peer{};
  if (!host || !from_hex(parts[1], peer.addrBuff, sizeof(peer.addrBuff)))
    return;

  add_peer(peer, sender);
  const std::string mod = workshop::get_mod_publisher_id();
  const game::ugc::UGCItem &active_usermap = *game::ugc::active_usermap;
  const bool on_usermap = mod == "usermaps" && active_usermap.publisherId[0];
  std::string map =
      on_usermap
          ? std::string(active_usermap.internalName)
          : std::string(game::get_dvar_string("ui_mapname").value_or(""));

  const bool numeric_map = utils::string::is_numeric(map.data());
  const game::ugc::OptionalUGCItemRef usermap_item =
      numeric_map ? game::ugc::UGC_GetUsermapByPublisherId(map.c_str())
                  : game::ugc::UGC_GetUsermapByInternalName(map);
  const std::string usermap_id =
      usermap_item.has_value() ? std::string(usermap_item->get().publisherId)
      : on_usermap             ? std::string(active_usermap.publisherId)
      : numeric_map            ? map
                               : std::string{};
  if (usermap_item.has_value() && usermap_item->get().internalName[0]) {
    map = usermap_item->get().internalName;
  }
  const auto hash_of = [](const std::optional<workshop::content_info> &item) {
    return item ? item->hash : std::string{};
  };
  network::send(sender, "lobbyHost",
                std::format("{} {:x} {} {} {} {} c:{}:{}:{}:{}:{} {}", parts[0],
                            host->xuid,
                            to_hex(host->serializedAdr.addrBuff,
                                   sizeof(host->serializedAdr.addrBuff)),
                            to_hex(&host->secId, sizeof(host->secId)),
                            to_hex(&host->secKey, sizeof(host->secKey)),
                            game_lobby ? "game" : "party",
                            mod == "usermaps" ? std::string{} : mod, map,
                            usermap_id, hash_of(workshop::mod_content(mod)),
                            hash_of(workshop::usermap_content(map)),
                            host->name));
}

bool from_lobby_request(const game::net::netadr_t &sender,
                        const std::string &token) {
  if (!lobby_joining.active || token != LOBBY_TOKEN ||
      !network::are_addresses_equal(sender, lobby_joining.host))
    return false;
  lobby_joining.active = false;
  game_join_fallback = std::exchange(lobby_joining.fallback, {});
  return true;
}

void receive_lobby_host(const game::net::netadr_t &sender,
                        const network::data_view &data,
                        game::LocalClientNum_t) {
  const std::vector<std::string> parts = fields(payload_string(data));
  if (parts.size() >= 7 && from_lobby_request(sender, parts[0]))
    scheduler::once([sender, parts] { join_lobby(sender, parts); },
                    scheduler::pipeline::main);
}

// Find Match, our own matches and a party leader's lobby also count as joined
// lobbies, so check it's the one this host told us about
const game::lobby::session::LobbySession *
joined_lobby_of(const game::lobby::LobbyType type,
                const std::optional<joinedHost_t> &joined,
                const game::net::netadr_t &host) {
  const game::lobby::session::LobbySession *session =
      game::lobby::client::LobbyClient_GetSession(type);
  return session &&
                 session->active !=
                     game::lobby::session::SessionActive::INACTIVE &&
                 joined && network::are_addresses_equal(joined->first, host) &&
                 session->host.info.xuid == joined->second
             ? session
             : nullptr;
}

// The lobby a host may take us out of, if there is nothing we would lose
const game::lobby::session::LobbySession *
followable_lobby_of(const game::net::netadr_t &host) {
  // Hosting an empty party of our own doesn't make us a leader, so only one
  // with members stays behind
  if (has_party_members() || game::com::Com_IsInGame())
    return nullptr;
  const game::lobby::session::LobbySession *party =
      joined_lobby_of(game::lobby::LobbyType::PRIVATE, party_lobby_host, host);
  return party ? party
               : joined_lobby_of(game::lobby::LobbyType::GAME, game_lobby_host,
                                 host);
}

void follow_party_host(const game::net::netadr_t &host,
                       const game::net::netadr_t &server) {
  // The lobby may have closed while the question was open
  if (!followable_lobby_of(host)) {
    toast::info("Party", "You are no longer in that party");
    return;
  }
  {
    std::scoped_lock lock(peers_mutex);
    lobby_peers.remove_endpoint(host);
  }
  party::connect(server);
}

// Another PC asks for this, so the player decides
void receive_lobby_follow(const game::net::netadr_t &sender,
                          const network::data_view &data,
                          game::LocalClientNum_t) {
  const game::lobby::session::LobbySession *lobby = followable_lobby_of(sender);
  if (!lobby)
    return;
  const game::net::netadr_t server =
      network::address_from_string(payload_string(data));
  if (!network::is_connectable_address(server))
    return;

  const std::string host = network::address_to_string(sender);
  const std::chrono::steady_clock::time_point now =
      std::chrono::steady_clock::now();
  if (imgui_overlay::confirmation_active() ||
      !follow_requests.may_ask(host, now))
    return;
  follow_requests.asked(now);

  const game::net::HostInfo &info = lobby->host.info;
  std::string name = utils::printable::player_name(
      {info.name, strnlen(info.name, sizeof(info.name))}, 32);
  if (name.empty())
    name = "Your party host";

  // The answer comes from the render thread
  const auto answer = [sender, server, host](const bool accepted) {
    scheduler::once(
        [=] {
          follow_requests.answered(host, accepted,
                                   std::chrono::steady_clock::now());
          if (accepted)
            follow_party_host(sender, server);
        },
        scheduler::pipeline::main);
  };
  imgui_overlay::show_confirmation(
      "Follow your party?",
      std::format("{} ({}) is joining the server {} and asks you to come "
                  "along.\n\nJoin that server?",
                  name, host, network::address_to_string(server)),
      [answer] { answer(true); }, [answer] { answer(false); });
}

void receive_lobby_game(const game::net::netadr_t &sender,
                        const network::data_view &data,
                        game::LocalClientNum_t) {
  const std::vector<std::string> parts = fields(payload_string(data));
  if (parts.empty() || !from_lobby_request(sender, parts[0]))
    return;

  const std::function<void()> fallback = std::exchange(game_join_fallback, {});
  // The lobby we ask for in the background while on a server mustn't move us
  if (server_lobby && network::are_addresses_equal(*server_lobby, sender))
    return;
  if (parts.size() > 1) {
    const game::net::netadr_t server = network::address_from_string(parts[1]);
    if (network::is_connectable_address(server)) {
      scheduler::once([server] { connect_to(server); },
                      scheduler::pipeline::main);
      return;
    }
  }
  scheduler::once(
      fallback ? fallback : [sender] { connect_to(sender); },
      scheduler::pipeline::main);
}

} // namespace

std::string joinable_lobby() {
  if (hosting_match() || game::is_server()) {
    return lobby_host_info(game::lobby::LobbyType::GAME) ? "game" : "";
  }
  return party_open && lobby_host_info() ? "party" : "";
}

void join_match_lobby(const game::net::netadr_t &host,
                      std::function<void()> fallback) {
  const auto deadline = std::chrono::steady_clock::now() + 20s;
  scheduler::schedule(
      [=] {
        if (!lobby_host_info() && std::chrono::steady_clock::now() < deadline) {
          return scheduler::COND_CONTINUE;
        }
        request_lobby(host, fallback);
        return scheduler::COND_END;
      },
      scheduler::pipeline::main, 250ms);
}

bool has_party_lobby() {
  return lobby_host_info() && game::lobby::LobbyHost_GetClientCount(
                                  game::lobby::LobbyType::PRIVATE,
                                  game::lobby::LobbyClientType::LOCAL) > 0;
}

bool has_party_members() {
  return lobby_host_info() && game::lobby::LobbyHost_GetClientCount(
                                  game::lobby::LobbyType::PRIVATE,
                                  game::lobby::LobbyClientType::REMOTE) > 0;
}

void send_party_to_server(const game::net::netadr_t &server) {
  // In the Zombies menus players join our game lobby instead of our party
  const bool game_lobby_members =
      lobby_host_info(game::lobby::LobbyType::GAME) &&
      game::lobby::LobbyHost_GetClientCount(
          game::lobby::LobbyType::GAME, game::lobby::LobbyClientType::REMOTE) >
          0;
  if (!has_party_members() && !game_lobby_members)
    return;
  std::vector<game::net::netadr_t> members;
  {
    std::scoped_lock lock(peers_mutex);
    for (const auto &[key, endpoint] : lobby_peers.peers()) {
      if (!network::are_addresses_equal(endpoint, server) &&
          std::ranges::none_of(members, [&](const game::net::netadr_t &m) {
            return network::are_addresses_equal(m, endpoint);
          }))
        members.push_back(endpoint);
    }
  }
  for (const game::net::netadr_t &member : members)
    network::send(member, "lobbyFollow", network::address_to_string(server));
}

bool in_game_lobby_of(const game::net::netadr_t &host) {
  return joined_lobby_of(game::lobby::LobbyType::GAME, game_lobby_host, host);
}

void join_server_lobby(const game::net::netadr_t &server) {
  server_lobby = server;
  request_lobby(server, [] {});
}

void leave_server_lobby() {
  if (!server_lobby) {
    return;
  }
  std::scoped_lock lock(peers_mutex);
  lobby_peers.remove_endpoint(*server_lobby);
  server_lobby.reset();
}

bool is_lobby_peer(const game::net::netadr_t &address) {
  std::scoped_lock lock(peers_mutex);
  return std::ranges::any_of(lobby_peers.peers(), [&address](const auto &peer) {
    return network::are_addresses_equal(peer.second, address);
  });
}

std::vector<game::net::netadr_t> get_lobby_peers() {
  std::scoped_lock lock(peers_mutex);
  std::vector<game::net::netadr_t> peers;
  for (const auto &[key, endpoint] : lobby_peers.peers()) {
    peers.push_back(endpoint);
  }
  return peers;
}

class component final : public generic_component {
  DEFINE_COMPONENT_NAME("nat");

public:
  void post_unpack() override {
    dw_common_addr_to_netadr_hook.create(game::dw::dwCommonAddrToNetadr.get(),
                                         dw_common_addr_to_netadr_stub);
    dw_get_connection_status_hook.create(game::dw::dwGetConnectionStatus.get(),
                                         dw_get_connection_status_stub);
    network::on("lobbyJoin", receive_lobby_join);

    if (game::is_server()) {
      return;
    }

    scheduler::once(
        [] {
          game::register_dvar_bool("party_open", false, game::dvarFlags_e::NONE,
                                   "Whether players on the local network can "
                                   "join your party");
          command::add("party_open", party_open_command);
        },
        scheduler::pipeline::main);

    network::on("lobbyHost", receive_lobby_host);
    network::on("lobbyGame", receive_lobby_game);
    network::on("lobbyFollow", receive_lobby_follow);

    scheduler::loop(update_lobby_request, scheduler::pipeline::main, 250ms);
  }
};
} // namespace nat

REGISTER_COMPONENT(nat::component)
