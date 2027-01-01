#include <std_include.hpp>

#include "game/impl/ugc/ugc.hpp"
#include "loader/component_loader.hpp"

#include "game/utils.hpp"

#include "auth.hpp"
#include "firewall.hpp"
#include "friends.hpp"
#include "getinfo.hpp"
#include "mod_stack.hpp"
#include "nat.hpp"
#include "network.hpp"
#include "party.hpp"
#include "profile_infos.hpp"
#include "scheduler.hpp"
#include "server_list.hpp"
#include "toast.hpp"
#include "upnp.hpp"
#include "weapon_kits.hpp"
#include "workshop/workshop.hpp"

#include <utils/hook.hpp>
#include <utils/string.hpp>

#include <random>
#include <sstream>

namespace nat {
namespace {
constexpr std::chrono::seconds REGISTER_INTERVAL = 5s;
constexpr std::chrono::seconds JOIN_TIMEOUT = 12s;
constexpr size_t MAX_CANDIDATES = 16;
constexpr const char *FRIEND_REJOIN_ROUTE = "192.0.2.254:40000";

bool open_to_friends{};
bool registration_confirmed{};
bool identity_warning_shown{};
std::string hosting_token;
std::string reflected_endpoint;

struct join_attempt {
  bool active{};
  bool retried{};
  bool master_answered{};
  bool rejected{};
  uint64_t friend_id{};
  std::string token;
  std::string fallback;
  std::vector<game::net::netadr_t> candidates;
  std::chrono::steady_clock::time_point expires;
  std::chrono::steady_clock::time_point next_rendezvous;
};

struct host_probe {
  std::string token;
  game::net::netadr_t candidate{};
  std::chrono::steady_clock::time_point expires;
};

join_attempt joining;
std::vector<host_probe> host_probes;

struct joined_match {
  std::string token;
  game::net::netadr_t host{};
};

std::optional<joined_match> joined;

struct lobby_request {
  bool active{};
  bool punched{};
  std::string token;
  game::net::netadr_t host{};
  std::chrono::steady_clock::time_point expires;
  std::function<void()> fallback;
};

lobby_request lobby_joining;
std::function<void()> game_join_fallback;
std::optional<game::net::netadr_t> server_lobby;
std::optional<std::pair<game::net::netadr_t, game::XUID>> game_lobby_host;
std::mutex peers_mutex;
typedef std::unordered_map<std::string, game::net::netadr_t> lobbyPeerMap_t;
lobbyPeerMap_t lobby_peers;
struct arena_route {
  game::net::netadr_t server;
  game::XUID xuid;
  game::XUID leader;
  game::net::XNADDR address;
  std::chrono::steady_clock::time_point expires;
  std::function<void()> on_ready;
};
std::optional<arena_route> pending_arena;
utils::hook::detour dw_common_addr_to_netadr_hook;
utils::hook::detour dw_get_connection_status_hook;
utils::hook::detour send_join_response_hook;

struct lookup_state {
  std::unordered_set<uint64_t> pending;
  std::vector<friend_presence> results;
  lookup_callback done;
};

std::mutex lookup_mutex;
typedef std::unordered_map<std::string, lookup_state> lookupMap_t;
static lookupMap_t lookup_requests;

void finish_lookup(const std::string &request) {
  lookup_callback done;
  std::vector<friend_presence> results;
  {
    std::scoped_lock lock(lookup_mutex);
    const lookupMap_t::iterator found = lookup_requests.find(request);
    if (found == lookup_requests.end())
      return;
    results = std::move(found->second.results);
    done = std::move(found->second.done);
    lookup_requests.erase(found);
  }
  if (done)
    done(std::move(results));
}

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

bool valid_token(const std::string &token) {
  if (token.size() < 8 || token.size() > 64)
    return false;

  return std::all_of(token.begin(), token.end(), [](const unsigned char c) {
    return std::isalnum(c) || c == '-' || c == '_';
  });
}

std::string new_token() {
  static constexpr char alphabet[] = "0123456789abcdef";
  std::random_device entropy;
  std::mt19937 generator(entropy());
  std::uniform_int_distribution<unsigned int> pick(0, 15);
  std::string result(16, '0');
  for (auto &character : result)
    character = alphabet[pick(generator)];
  return result;
}

uint16_t local_port() {
  const uint16_t port = party::get_local_port();
  return port >= 1024 ? port : 3074;
}

std::string local_endpoint() {
  static const std::string local_ip = [] {
    const SOCKET socket_handle = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (socket_handle == INVALID_SOCKET)
      return std::string{};

    sockaddr_in route{};
    route.sin_family = AF_INET;
    route.sin_port = htons(53);
    inet_pton(AF_INET, "1.1.1.1", &route.sin_addr);

    std::string result;
    if (connect(socket_handle, reinterpret_cast<sockaddr *>(&route),
                sizeof(route)) == 0) {
      sockaddr_in local{};
      int size = sizeof(local);
      if (getsockname(socket_handle, reinterpret_cast<sockaddr *>(&local),
                      &size) == 0) {
        char ip[INET_ADDRSTRLEN]{};
        if (inet_ntop(AF_INET, &local.sin_addr, ip, sizeof(ip)))
          result = ip;
      }
    }
    closesocket(socket_handle);
    return result;
  }();

  return local_ip.empty()
             ? std::string{}
             : utils::string::va("%s:%hu", local_ip.c_str(), local_port());
}

void send_rendezvous(const std::string &command, const std::string &token) {
  const std::vector<game::net::netadr_t> &masters =
      server_list::get_master_servers();
  if (masters.empty())
    return;

  std::string message = token;
  if (const std::string local = local_endpoint(); !local.empty())
    message.append(" ").append(local);
  for (const game::net::netadr_t &master : masters)
    network::send(master, command, message);
}

void send_friend_publish() {
  const game::XUID friend_code = auth::get_guid();
  if (!friend_code) {
    if (!identity_warning_shown) {
      identity_warning_shown = true;
      toast::error("Friends unavailable",
                   "BOIII Friend Code could not be generated.");
    }
    return;
  }
  if (hosting_token.empty())
    return;
  const char *payload =
      utils::string::va("1 %llu %s", friend_code, hosting_token.c_str());
  send_rendezvous("friendPublish", payload);
}

void add_join_candidate(const std::string &text) {
  if (joining.candidates.size() >= MAX_CANDIDATES)
    return;

  const game::net::netadr_t candidate = network::address_from_string(text);
  if (!network::is_connectable_address(candidate))
    return;

  const bool duplicate =
      std::any_of(joining.candidates.begin(), joining.candidates.end(),
                  [&candidate](const game::net::netadr_t &existing) {
                    return network::are_addresses_equal(existing, candidate);
                  });
  if (!duplicate)
    joining.candidates.push_back(candidate);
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
    lobby_peers.insert_or_assign(peer_key(address), endpoint);
  }
  profile_infos::distribute_profile_infos_to_user(endpoint);
}

bool get_local_address(game::net::XNADDR &local) {
  game::dw::net::bdCommonAddr *own = game::dw::net::dwGetLocalCommonAddr();
  if (!own)
    return false;
  own->serialize(local);
  if (own->remove_ref() == 0)
    own->release(1);
  return true;
}

bool is_own_address(const game::net::XNADDR &address) {
  game::net::XNADDR local{};
  return get_local_address(local) && peer_key(local) == peer_key(address);
}

std::optional<game::net::netadr_t> find_peer(const game::net::XNADDR &address) {
  constexpr size_t ENDPOINT_SIZE = 6;
  const bool own = is_own_address(address);
  std::scoped_lock lock(peers_mutex);
  if (const lobbyPeerMap_t::iterator peer = lobby_peers.find(peer_key(address));
      peer != lobby_peers.end())
    return peer->second;
  if (own)
    return std::nullopt;

  std::optional<game::net::netadr_t> match;
  for (const auto &[key, endpoint] : lobby_peers) {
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

std::optional<game::net::netadr_t> dedicated_server() {
  if (hosting_match() || !game::com::Com_IsInGame() ||
      !party::cl_connected_to_dedi.get_bool())
    return std::nullopt;
  const game::net::netadr_t server = party::get_connected_server();
  if (server != party::get_connect_host() ||
      !network::is_connectable_address(server))
    return std::nullopt;
  return server;
}

std::optional<std::string> joined_match_token() {
  if (!joined || hosting_match() || !game::com::Com_IsInGame() ||
      !network::are_addresses_equal(party::get_connected_server(),
                                    joined->host))
    return std::nullopt;
  return joined->token;
}

bool can_host() {
  return hosting_match() || lobby_host_info() ||
         lobby_host_info(game::lobby::LobbyType::GAME) || dedicated_server();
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

void request_lobby(const game::net::netadr_t &host, const std::string &token,
                   std::function<void()> fallback = {},
                   const bool punched = false) {
  const game::net::HostInfo *own = lobby_host_info();
  if (!own) {
    if (fallback) {
      fallback();
      return;
    }
    show_error("Open the Multiplayer or Zombies menu first, then join your "
               "friend again.");
    return;
  }
  lobby_joining = {true,
                   punched,
                   token,
                   host,
                   std::chrono::steady_clock::now() + 4s,
                   std::move(fallback)};
  network::send(host, "lobbyJoin",
                token + " " +
                    to_hex(own->serializedAdr.addrBuff,
                           sizeof(own->serializedAdr.addrBuff)));
}

void complete_join(const game::net::netadr_t &endpoint) {
  if (joining.active) {
    joining.active = false;
    joined = joined_match{joining.token, endpoint};
    request_lobby(endpoint, joining.token, {}, true);
  }
}

enum class join_failure { no_master, closed, no_route, no_answer };

constexpr const char *FIREWALL_BLOCK_HELP =
    "Windows Firewall on this PC has a rule blocking BOIII. Windows creates "
    "it when its firewall prompt is closed with Cancel. Open \"Allow an app "
    "through Windows Firewall\", find boiii and tick Private and Public, or "
    "remove the block rule in Windows Defender Firewall's Inbound Rules.";

void show_join_failure(const join_failure reason, const uint16_t port,
                       const size_t tried = 0) {
  if ((reason == join_failure::no_master || reason == join_failure::no_route) &&
      firewall::blocks_this_game()) {
    game::println("[Friends] Windows Firewall is blocking BOIII on this PC");
    show_error(std::string("Could not join your friend.\n\n") +
               FIREWALL_BLOCK_HELP + " Then try again.");
    return;
  }
  std::string message;
  switch (reason) {
  case join_failure::no_master:
    message =
        "Could not reach the BOIII master server, so your friend's game "
        "could not be found.\n\nThis is on your side: check your internet "
        "connection and allow BOIII through Windows Firewall, then try again.";
    break;
  case join_failure::closed:
    message = "Your friend's party is no longer open.\n\nAsk them to open "
              "it to friends, then try again.";
    break;
  case join_failure::no_route:
    message = std::format(
        "Found your friend's game, but no connection got through between "
        "your PCs{}.\n\nThis is usually the host's router: the host can "
        "enable UPnP or forward UDP port {} to their PC. Both of you should "
        "allow BOIII through Windows Firewall. If one of you uses a VPN "
        "(Tailscale, Radmin, ...), turn it off and try again. Swapping who "
        "hosts might work as well.",
        tried ? std::format(" ({} addresses tried)", tried) : std::string{},
        port ? port : local_port());
    break;
  case join_failure::no_answer:
    message =
        "Reached your friend's PC, but their game did not answer the join "
        "request.\n\nThis is on the host's side: ask your friend to stay in "
        "the lobby instead of loading into a match, or restart their game, "
        "then try again.";
    break;
  }
  show_error("Could not join your friend.\n\n" + message);
}

void lobby_join_complete(int32_t, game::lobby::join::JoinResult result) {
  using game::lobby::join::JoinResult;
  if (const JoinResult reason = game::lobby::join::s_join->joinResult;
      result == JoinResult::INVALID && reason != JoinResult::SUCCESS) {
    result = reason;
  }
  const std::function<void()> fallback = std::exchange(game_join_fallback, {});
  if (result == JoinResult::IN_ARENA_PROBATION) {
    // An explicit Arena denial isn't a connection failure to retry.
    game::println("Connect failed: Arena probation.");
    show_error(
        game::seh::SEH_SafeTranslateString("MENU_JOIN_DENIED_ARENA_PROBATION"));
    return;
  }
  if (result == JoinResult::INVALID_PASSWORD) {
    show_error("Your friend's lobby has a password. Ask them to clear it in "
               "Zombies > Custom Games > Server Settings, then join again.");
    return;
  }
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
    message = "Your friend's lobby is full.";
    break;
  case JoinResult::NOT_JOINABLE_NOT_IDLE:
  case JoinResult::MIGRATE_IN_PROGRESS:
    message = "Your friend's lobby is busy starting or changing a match. Try "
              "again in a few seconds.";
    break;
  case JoinResult::JOIN_DISABLED:
  case JoinResult::NOT_JOINABLE_NOT_HOSTING:
  case JoinResult::NOT_JOINABLE_CLOSED:
  case JoinResult::NOT_JOINABLE_INVITE_ONLY:
  case JoinResult::NOT_JOINABLE_FRIENDS_ONLY:
    message = "Your friend's party is closed. Ask them to open it to friends.";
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
    message = "Your game doesn't match your friend's. Both of you should "
              "update BOIII to the same version.";
    break;
  case JoinResult::JOIN_ALREADY_IN_PROGRESS:
    message = "Already joining a lobby. Please wait.";
    break;
  case JoinResult::CHUNK_MP_REQUIRED:
  case JoinResult::CHUNK_ZM_REQUIRED:
  case JoinResult::CHUNK_CP_REQUIRED:
    message = "Your game is missing files for the mode your friend is "
              "playing. Install that mode in Steam (Black Ops III > "
              "Properties > DLC), then verify the game files.";
    break;
  case JoinResult::CHUNK_MP_REQUIRED_HOST:
  case JoinResult::CHUNK_ZM_REQUIRED_HOST:
  case JoinResult::CHUNK_CP_REQUIRED_HOST:
    message = "Your friend's game is missing files for one of the game modes. "
              "They need to update BOIII, or install that mode in Steam "
              "(Black Ops III > Properties > DLC).";
    break;
  case JoinResult::INVALID:
    message = "Your friend's lobby refused the join. Try again in a few "
              "seconds.";
    break;
  case JoinResult::NO_JOIN_IN_PROGRESS:
  case JoinResult::NOT_JOINABLE_SOLO_MODE:
    message = "Your friend is in a match that can't be joined right now. Try "
              "again when it ends.";
    break;
  case JoinResult::CONNECT_TO_HOST_FAILURE:
  case JoinResult::PROBE_SEND_FAILURE:
  case JoinResult::PROBE_TIMEOUT:
  case JoinResult::SEND_AGREEMENT_REQUEST_FAILED:
  case JoinResult::HANDSHAKE_WINDOW_EXPIRED:
  case JoinResult::AGREEMENT_WINDOW_EXPIRED:
    message = std::format(
        "Your friend's lobby stopped responding while joining (code {}). Try "
        "again. If it keeps failing, a firewall is blocking UDP traffic: "
        "allow BOIII through Windows Firewall on both PCs.",
        static_cast<uint32_t>(result));
    break;
  default:
    message = std::format("Your friend's lobby refused the join (code {}).",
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
  std::vector<std::string> content{"", "", "", ""};
  size_t name_index = 6;
  if (parts[6].starts_with("c:")) {
    content = utils::string::split(parts[6].substr(2), ':');
    weapon_kits::set_server_support(content.size() >= 5 && content[4] == "1");
    content.resize(4);
    name_index = 7;
  } else {
    weapon_kits::set_server_support(false);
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
    fail("Leave your current match to join your friend's lobby.");
    return;
  }

  const std::string &mod = content[0];
  const std::string &map = content[1];
  const std::string &usermap = content[2];
  const std::string host_mod =
      mod.empty() && !usermap.empty() ? std::string{"usermaps"} : mod;
  const std::string loaded_mod = game::ugc::UGC_ActiveMod_PublisherId();
  mod_stack::set(content[3]);
  const bool same_mod = (loaded_mod == host_mod ||
                         (host_mod.empty() && loaded_mod == "usermaps")) &&
                        mod_stack::is_loaded();
  const bool needs_usermaps = host_mod == "usermaps" && loaded_mod.empty();
  if (needs_usermaps) {
    game_join_fallback = {};
  } else if (game_join_fallback && !same_mod) {
    fail({});
    return;
  }

  if (!workshop::check_valid_mod_id(mod, {}) ||
      !workshop::check_valid_mod_stack(content[3]) ||
      (target == game::lobby::LobbyType::GAME && !map.empty() &&
       !workshop::check_valid_usermap_id(map, usermap, usermap, {}))) {
    game_join_fallback = {};
    if (joining.friend_id) {
      friends::remember_browser_route(joining.friend_id, FRIEND_REJOIN_ROUTE);
      workshop::set_pending_download_reconnect(FRIEND_REJOIN_ROUTE);
    }
    return;
  }

  if (!same_mod) {
    if (needs_usermaps && !usermap.empty()) {
      game::ugc::UGC_LoadModByPublisherId_Impl(game::LOCAL_CLIENT_0, "usermaps",
                                               true);
      const auto deadline = std::chrono::steady_clock::now() + 60s;
      scheduler::schedule(
          [host, token = parts[0], deadline] {
            if (game::ugc::active_mod->loadState ==
                    game::ugc::ModLoadState::IDLE &&
                game::ugc::UGC_ActiveMod_PublisherId() == "usermaps"sv &&
                !game::ugc::UGC_ModLoad_XZoneLoading() &&
                mod_stack::is_loaded() && lobby_host_info()) {
              request_lobby(host, token, {}, true);
              return scheduler::COND_END;
            }
            if (std::chrono::steady_clock::now() >= deadline) {
              show_error(
                  "Custom Maps did not finish loading. Try joining again.");
              return scheduler::COND_END;
            }
            return scheduler::COND_CONTINUE;
          },
          scheduler::pipeline::main, 250ms);
      return;
    }

    workshop::setup_same_mod_as_host(game::LOCAL_CLIENT_0, usermap, host_mod);
    scheduler::once(
        [friend_id = joining.friend_id] {
          friends::connect_to_friend(friend_id);
        },
        scheduler::pipeline::main, 3s);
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

void finish_arena_join(const arena_route &route) {
  using namespace game::lobby;
  const auto *party_session =
      client::LobbyClient_GetSession(LobbyType::PRIVATE);
  if (!party_session ||
      party_session->active != session::SessionActive::ACTIVE ||
      party_session->host.info.xuid != route.leader || has_party_lobby())
    return;

  // Only install a confirmed route. If the probe timed out, continue with
  // the original join agreement and let the game resolve the host.
  if (std::chrono::steady_clock::now() < route.expires) {
    add_peer(route.address, route.server);
    game_lobby_host = {route.server, route.xuid};
    party::follow_arena_host(route.server);
  }
  route.on_ready();
}

void update_punching() {
  const std::chrono::steady_clock::time_point now =
      std::chrono::steady_clock::now();

  if (joining.active) {
    if (now >= joining.expires && !joining.retried) {
      game::println("[Friends] Could not reach your friend yet, retrying");
      joining.retried = true;
      joining.candidates.clear();
      joining.expires = now + JOIN_TIMEOUT;
      joining.next_rendezvous = now;
    } else if (now >= joining.expires) {
      const game::net::netadr_t fallback =
          network::address_from_string(joining.fallback);
      joining.active = false;
      if (joining.rejected)
        game::println("[Friends] The master server says your friend's party "
                      "is closed");
      else if (!joining.master_answered)
        game::println("[Friends] The master server did not answer");
      else
        game::println("[Friends] Could not reach your friend directly ({} "
                      "addresses tried)",
                      joining.candidates.size());
      if (joining.rejected)
        show_join_failure(join_failure::closed, fallback.port);
      else if (network::is_connectable_address(fallback))
        request_lobby(fallback, joining.token);
      else if (!joining.master_answered)
        show_join_failure(join_failure::no_master, fallback.port);
      else
        show_join_failure(join_failure::no_route, fallback.port,
                          joining.candidates.size());
    } else {
      if (joining.candidates.empty() && now >= joining.next_rendezvous) {
        send_rendezvous("privJoin", joining.token);
        joining.next_rendezvous = now + 1s;
      }
      for (const game::net::netadr_t &candidate : joining.candidates)
        network::send(candidate, "punch", joining.token);
    }
  }

  if (lobby_joining.active && now >= lobby_joining.expires) {
    lobby_joining.active = false;
    if (const std::function<void()> fallback =
            std::exchange(lobby_joining.fallback, {})) {
      fallback();
    } else {
      game::println("[Friends] Your friend's game did not answer");
      show_join_failure(lobby_joining.punched ? join_failure::no_answer
                                              : join_failure::no_route,
                        lobby_joining.host.port);
    }
  }

  std::optional<arena_route> expired;
  {
    std::scoped_lock lock(peers_mutex);
    if (pending_arena && now >= pending_arena->expires)
      expired = std::exchange(pending_arena, std::nullopt);
  }
  if (expired)
    finish_arena_join(*expired);

  std::erase_if(host_probes, [now](const host_probe &probe) {
    return now >= probe.expires;
  });
  for (const host_probe &probe : host_probes)
    network::send(probe.candidate, "punch", probe.token);
}

void refresh_lobby_buttons() {
  if (const uint16_t global = game::ui::UI_Model_GetGlobalModel()) {
    if (const uint16_t model = game::ui::UI_Model_CreateModelFromPath(
            global, "lobbyRoot.lobbyButtonUpdate"))
      game::ui::UI_Model_ForceNotify(model);
  }
}

void set_open(const bool enabled) {
  open_to_friends = enabled;
  game::Dvar_SetFromStringByName("nat_open", enabled ? "1" : "0", true);
  game::Dvar_SetFromStringByName("friends_open", enabled ? "1" : "0", true);
  refresh_lobby_buttons();
  game::Dvar_SetFromStringByName("com_pauseSupported", enabled ? "0" : "1",
                                 true);
  if (enabled) {
    upnp::open_port(local_port());
    scheduler::once(
        [] {
          if (firewall::blocks_this_game()) {
            game::println(
                "[Friends] Windows Firewall is blocking BOIII on this PC");
            toast::error("Friends can't join you", FIREWALL_BLOCK_HELP);
          }
        },
        scheduler::pipeline::async);
  } else {
    upnp::close_port();
  }
  if (!enabled) {
    registration_confirmed = false;
    identity_warning_shown = false;
    hosting_token.clear();
    reflected_endpoint.clear();
    host_probes.clear();
  }
}

void update_hosting() {
  if (!open_to_friends) {
    if (const game::XUID friend_code = auth::get_guid())
      send_rendezvous("friendPublish",
                      utils::string::va("1 %llu -", friend_code));
    return;
  }
  if (!can_host())
    return;

  if (hosting_token.empty()) {
    hosting_token = new_token();
    registration_confirmed = false;
    identity_warning_shown = false;
  }
  send_rendezvous("privRegister", hosting_token);
  send_friend_publish();
}

void receive_lobby_join(const game::net::netadr_t &sender,
                        const network::data_view &data,
                        game::LocalClientNum_t) {
  const std::vector<std::string> parts = fields(payload_string(data));
  if (parts.size() != 2 ||
      (parts[0] == "match"
           ? joinable_lobby().empty()
           : hosting_token.empty() || parts[0] != hosting_token) ||
      !is_lobby_address(sender))
    return;

  if (hosting_match() && !lobby_host_info(game::lobby::LobbyType::GAME)) {
    network::send(sender, "lobbyGame", hosting_token);
    return;
  }

  if (const std::optional<game::net::netadr_t> server = dedicated_server()) {
    network::send(sender, "lobbyGame",
                  parts[0] + " " + network::address_to_string(*server));
    return;
  }

  if (const std::optional<std::string> token = joined_match_token()) {
    network::send(sender, "lobbyGame", parts[0] + " " + *token);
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
  network::send(sender, "lobbyHost",
                std::format("{} {:x} {} {} {} {} c:{}:{}:{}:{}:{} {}", parts[0],
                            host->xuid,
                            to_hex(host->serializedAdr.addrBuff,
                                   sizeof(host->serializedAdr.addrBuff)),
                            to_hex(&host->secId, sizeof(host->secId)),
                            to_hex(&host->secKey, sizeof(host->secKey)),
                            game_lobby ? "game" : "party",
                            mod == "usermaps" ? std::string{} : mod, map,
                            usermap_id, mod_stack::serialize(),
                            weapon_kits::full_in_game() ? 1 : 0, host->name));
}

bool from_lobby_request(const game::net::netadr_t &sender,
                        const std::string &token) {
  if (!lobby_joining.active || token != lobby_joining.token ||
      !is_lobby_address(sender))
    return false;
  lobby_joining.active = false;
  game_join_fallback = std::exchange(lobby_joining.fallback, {});
  return true;
}

void receive_lobby_host(const game::net::netadr_t &sender,
                        const network::data_view &data,
                        game::LocalClientNum_t) {
  const std::vector<std::string> parts = fields(payload_string(data));
  if (parts.size() >= 7 && parts[0] == "match" && parts[5] == "game") {
    std::scoped_lock lock(peers_mutex);
    if (pending_arena &&
        network::are_addresses_equal(sender, pending_arena->server) &&
        std::chrono::steady_clock::now() < pending_arena->expires &&
        parts[1] == std::format("{:x}", pending_arena->xuid) &&
        parts[2] == to_hex(pending_arena->address.addrBuff,
                           sizeof(pending_arena->address))) {
      scheduler::once(
          [route = std::move(*pending_arena)] { finish_arena_join(route); },
          scheduler::pipeline::main);
      pending_arena.reset();
      return;
    }
  }
  if (parts.size() >= 7 && from_lobby_request(sender, parts[0]))
    scheduler::once([sender, parts] { join_lobby(sender, parts); },
                    scheduler::pipeline::main);
}

void receive_lobby_follow(const game::net::netadr_t &sender,
                          const network::data_view &data,
                          game::LocalClientNum_t) {
  // Hosting an empty party of our own doesn't make us a leader, so only one
  // with members stays behind
  if (has_party_members() || game::com::Com_IsInGame() ||
      !is_lobby_peer(sender))
    return;
  const game::net::netadr_t server =
      network::address_from_string(payload_string(data));
  if (!network::is_connectable_address(server))
    return;
  {
    std::scoped_lock lock(peers_mutex);
    std::erase_if(lobby_peers, [&](const lobbyPeerMap_t::value_type &peer) {
      return network::are_addresses_equal(peer.second, sender);
    });
  }
  scheduler::once([server] { party::connect(server); },
                  scheduler::pipeline::main);
}

void receive_lobby_game(const game::net::netadr_t &sender,
                        const network::data_view &data,
                        game::LocalClientNum_t) {
  const std::vector<std::string> parts = fields(payload_string(data));
  if (parts.empty() || !from_lobby_request(sender, parts[0]))
    return;

  const std::function<void()> fallback = std::exchange(game_join_fallback, {});
  if (parts.size() > 1) {
    const game::net::netadr_t server = network::address_from_string(parts[1]);
    if (network::is_connectable_address(server)) {
      scheduler::once([server] { connect_to(server); },
                      scheduler::pipeline::main);
      return;
    }
    if (valid_token(parts[1])) {
      scheduler::once([token = parts[1]] { begin_join(token, {}, 0); },
                      scheduler::pipeline::main);
      return;
    }
  }
  scheduler::once(
      fallback ? fallback : [sender] { connect_to(sender); },
      scheduler::pipeline::main);
}

void receive_register_ack(const game::net::netadr_t &sender,
                          const network::data_view &data,
                          game::LocalClientNum_t) {
  if (!is_rendezvous(sender) || hosting_token.empty())
    return;

  const game::net::netadr_t endpoint =
      network::address_from_string(payload_string(data));
  if (network::is_connectable_address(endpoint)) {
    reflected_endpoint = network::address_to_string(endpoint);
    registration_confirmed = true;
  }
}

void receive_peer(const game::net::netadr_t &sender,
                  const network::data_view &data, game::LocalClientNum_t) {
  if (!is_rendezvous(sender))
    return;

  const std::vector<std::string> parts = fields(payload_string(data));
  if (parts.size() < 2 || !valid_token(parts.front()))
    return;

  const std::basic_string<char> &token = parts.front();
  if (joining.active && token == joining.token) {
    joining.master_answered = true;
    for (size_t i = 1; i < parts.size(); ++i)
      add_join_candidate(parts[i]);
    return;
  }

  if (token != hosting_token)
    return;

  for (size_t i = 1; i < parts.size() && host_probes.size() < MAX_CANDIDATES;
       ++i) {
    const game::net::netadr_t candidate =
        network::address_from_string(parts[i]);
    if (!network::is_connectable_address(candidate))
      continue;
    const bool duplicate = std::ranges::any_of(
        host_probes.begin(), host_probes.end(),
        [&candidate](const host_probe &probe) {
          return network::are_addresses_equal(probe.candidate, candidate);
        });
    if (!duplicate) {
      host_probes.push_back(
          {.token = token,
           .candidate = candidate,
           .expires = std::chrono::steady_clock::now() + 10s});
    }
  }
}

void receive_rejection(const game::net::netadr_t &sender,
                       const network::data_view &, game::LocalClientNum_t) {
  if (!is_rendezvous(sender) || !joining.active) {
    return;
  }
  game::println(
      "[Friends] Your friend's party is no longer open on the master server");
  joining.master_answered = true;
  joining.rejected = true;
  joining.retried = true;
  joining.expires = std::chrono::steady_clock::now();
}

void receive_punch(const game::net::netadr_t &sender,
                   const network::data_view &data, game::LocalClientNum_t) {
  const std::string token = payload_string(data);
  const bool valid_join = joining.active && token == joining.token;
  const bool valid_host = !hosting_token.empty() && token == hosting_token;
  if ((!valid_join && !valid_host) || !network::is_connectable_address(sender))
    return;

  network::send(sender, "punchAck", token);
  if (valid_join)
    complete_join(sender);
}

void receive_punch_ack(const game::net::netadr_t &sender,
                       const network::data_view &data, game::LocalClientNum_t) {
  const std::string token = payload_string(data);
  if (joining.active && token == joining.token &&
      network::is_connectable_address(sender))
    complete_join(sender);
}

void receive_friend_presence(const game::net::netadr_t &sender,
                             const network::data_view &data,
                             game::LocalClientNum_t) {
  if (!is_rendezvous(sender))
    return;
  const std::vector<std::string> parts = fields(payload_string(data));
  if (parts.size() != 5 || parts[0] != "1" || !valid_token(parts[3]))
    return;
  const game::XUID steam_id = std::strtoull(parts[2].c_str(), nullptr, 10);
  const game::net::netadr_t endpoint = network::address_from_string(parts[4]);
  bool complete{};
  {
    std::scoped_lock lock(lookup_mutex);
    const lookupMap_t::iterator request = lookup_requests.find(parts[1]);
    if (request == lookup_requests.end() ||
        !request->second.pending.erase(steam_id)) {
      return;
    }
    request->second.results.push_back(
        {steam_id, parts[3],
         network::is_connectable_address(endpoint)
             ? network::address_to_string(endpoint)
             : std::string{}});
    complete = request->second.pending.empty();
  }
  if (complete) {
    scheduler::once([request = parts[1]] { finish_lookup(request); },
                    scheduler::pipeline::main);
  }
}

void receive_friend_status(const game::net::netadr_t &sender,
                           const network::data_view &data, const bool online) {
  if (!is_rendezvous(sender))
    return;
  const std::vector<std::string> parts = fields(payload_string(data));
  if (parts.size() != 3 || parts[0] != "1")
    return;
  const game::XUID steam_id = std::strtoull(parts[2].c_str(), nullptr, 10);
  bool complete{};
  {
    std::scoped_lock lock(lookup_mutex);
    const lookupMap_t::iterator request = lookup_requests.find(parts[1]);
    if (request == lookup_requests.end() ||
        !request->second.pending.erase(steam_id)) {
      return;
    }
    if (online)
      request->second.results.push_back({steam_id, {}, {}});
    complete = request->second.pending.empty();
  }
  if (complete) {
    scheduler::once([request = parts[1]] { finish_lookup(request); },
                    scheduler::pipeline::main);
  }
}

void receive_friend_offline(const game::net::netadr_t &sender,
                            const network::data_view &data,
                            game::LocalClientNum_t) {
  receive_friend_status(sender, data, false);
}

void receive_friend_online(const game::net::netadr_t &sender,
                           const network::data_view &data,
                           game::LocalClientNum_t) {
  receive_friend_status(sender, data, true);
}
} // namespace

std::string get_host_token() {
  return registration_confirmed ? hosting_token : std::string{};
}

std::string get_host_endpoint() {
  if (const std::string mapped = upnp::external_endpoint(); !mapped.empty())
    return mapped;
  if (hosting_token.empty() || !registration_confirmed)
    return {};
  if (!reflected_endpoint.empty())
    return reflected_endpoint;
  return local_endpoint();
}

void begin_join(const std::string &token, const std::string &fallback_address,
                const uint64_t friend_id) {
  if (!valid_token(token)) {
    show_error(
        "Your friend's party is closed. Ask them to open it to friends.");
    return;
  }

  if (joining.active && joining.token == token)
    return;

  joining = {};
  joining.active = true;
  joining.friend_id = friend_id;
  joining.token = token;
  const game::net::netadr_t fallback =
      network::address_from_string(fallback_address);
  if (network::is_connectable_address(fallback))
    joining.fallback = network::address_to_string(fallback);
  joining.expires = std::chrono::steady_clock::now() + JOIN_TIMEOUT;
  joining.next_rendezvous = std::chrono::steady_clock::now() + 1s;
  send_rendezvous("privJoin", token);
  toast::show("Friends", "Joining your friend...", "t7_icon_connect_overlays");
}

std::string joinable_lobby() {
  if (hosting_match() || game::is_server()) {
    return lobby_host_info(game::lobby::LobbyType::GAME) ? "game" : "";
  }
  return open_to_friends && lobby_host_info() ? "party" : "";
}

void join_match_lobby(const game::net::netadr_t &host,
                      std::function<void()> fallback) {
  const auto deadline = std::chrono::steady_clock::now() + 20s;
  scheduler::schedule(
      [=] {
        if (!lobby_host_info() && std::chrono::steady_clock::now() < deadline) {
          return scheduler::COND_CONTINUE;
        }
        request_lobby(host, "match", fallback);
        return scheduler::COND_END;
      },
      scheduler::pipeline::main, 250ms);
}

bool has_party_lobby() {
  return lobby_host_info() && game::lobby::LobbyHost_GetClientCount(
                                  game::lobby::LobbyType::PRIVATE,
                                  game::lobby::LobbyClientType::LOCAL) > 0;
}

// Party members use the native agreement, so they never request the game
// lobby themselves. Exchange routes without starting a second lobby join.
bool prepare_arena_join(const game::net::netadr_t &leader, game::XUID leader_id,
                        const game::net::netadr_t &server, game::XUID server_id,
                        const game::net::XNADDR &address,
                        std::function<void()> on_ready) {
  using namespace game::lobby;
  const auto *party = client::LobbyClient_GetSession(LobbyType::PRIVATE);
  if (!party || party->active != session::SessionActive::ACTIVE ||
      party->host.info.xuid != leader_id ||
      !network::are_addresses_equal(party->host.info.netAdr, leader) ||
      !is_lobby_peer(leader) || !server_id || !is_lobby_address(server) ||
      server.port < 1024 || (server.ipv4.a == 127 && leader.ipv4.a != 127))
    return false;

  game::net::XNADDR local{};
  if (!get_local_address(local))
    return false;
  {
    std::scoped_lock lock(peers_mutex);
    pending_arena = {server,
                     server_id,
                     leader_id,
                     address,
                     std::chrono::steady_clock::now() + 2s,
                     std::move(on_ready)};
  }
  network::send(server, "lobbyJoin",
                "match " + to_hex(local.addrBuff, sizeof(local.addrBuff)));
  return true;
}

bool has_party_members() {
  return lobby_host_info() && game::lobby::LobbyHost_GetClientCount(
                                  game::lobby::LobbyType::PRIVATE,
                                  game::lobby::LobbyClientType::REMOTE) > 0;
}

void send_party_to_server(const game::net::netadr_t &server) {
  // In the Zombies menus friends join our game lobby instead of our party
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
    for (const auto &[key, endpoint] : lobby_peers) {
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

// Find Match, our own matches and a party leader's lobby also count as a game
// lobby, so check it's the one this host told us about
bool in_game_lobby_of(const game::net::netadr_t &host) {
  const game::lobby::session::LobbySession *session =
      game::lobby::client::LobbyClient_GetSession(game::lobby::LobbyType::GAME);
  return session &&
         session->active != game::lobby::session::SessionActive::INACTIVE &&
         game_lobby_host &&
         network::are_addresses_equal(game_lobby_host->first, host) &&
         session->host.info.xuid == game_lobby_host->second;
}

void join_server_lobby(const game::net::netadr_t &server) {
  server_lobby = server;
  request_lobby(server, "match", [] {});
}

void leave_server_lobby() {
  if (!server_lobby) {
    return;
  }
  std::scoped_lock lock(peers_mutex);
  std::erase_if(lobby_peers, [](const lobbyPeerMap_t::value_type &peer) {
    return network::are_addresses_equal(peer.second, *server_lobby);
  });
  server_lobby.reset();
}

bool is_lobby_peer(const game::net::netadr_t &address) {
  std::scoped_lock lock(peers_mutex);
  return std::ranges::any_of(
      lobby_peers, [&address](lobbyPeerMap_t::value_type &peer) {
        return network::are_addresses_equal(peer.second, address);
      });
}

std::vector<game::net::netadr_t> get_lobby_peers() {
  std::scoped_lock lock(peers_mutex);
  std::vector<game::net::netadr_t> peers;
  for (const auto &[key, endpoint] : lobby_peers) {
    peers.push_back(endpoint);
  }
  return peers;
}

bool is_rendezvous(const game::net::netadr_t &sender) {
  const std::vector<game::net::netadr_t> &masters =
      server_list::get_master_servers();
  return std::ranges::any_of(
      masters, [&sender](const game::net::netadr_t &master) {
        return sender.addr == master.addr && sender.port == master.port;
      });
}

void send_invite(const uint64_t steam_id, const std::string &sender_name) {
  const game::XUID friend_code = auth::get_guid();
  if (!friend_code || !steam_id)
    return;
  const std::string payload =
      std::format("1 {} {} {}", steam_id, friend_code, sender_name);
  for (const game::net::netadr_t &master : server_list::get_master_servers())
    network::send(master, "friendInvite", payload);
}

bool set_open_to_friends(const bool enabled) {
  if (enabled && !can_host())
    return false;
  set_open(enabled);
  update_hosting();
  return true;
}

void refresh_friends(const std::vector<game::XUID> &steam_ids,
                     lookup_callback callback) {
  std::unordered_set<game::XUID> pending;
  for (const game::XUID steam_id : steam_ids) {
    if (steam_id)
      pending.insert(steam_id);
  }
  if (pending.empty()) {
    scheduler::once(
        [done = std::move(callback)]() mutable {
          if (done)
            done(std::vector<friend_presence>{});
        },
        scheduler::pipeline::main);
    return;
  }

  std::string request;
  {
    std::scoped_lock lock(lookup_mutex);
    do {
      request = new_token();
    } while (lookup_requests.contains(request));
    lookup_requests.emplace(request, lookup_state{.pending = pending,
                                                  .results = {},
                                                  .done = std::move(callback)});
  }
  for (const game::XUID steam_id : pending)
    send_rendezvous("friendLookup",
                    utils::string::va("1 %s %llu", request.c_str(), steam_id));

  scheduler::once([request] { finish_lookup(request); },
                  scheduler::pipeline::main, 2s);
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
          game::register_dvar_bool("nat_open", false, game::dvarFlags_e::NONE,
                                   "Allow friends to join this match");
        },
        scheduler::pipeline::main);

    network::on("privRegisterAck", receive_register_ack);
    network::on("privPeer", receive_peer);
    network::on("privReject", receive_rejection);
    network::on("punch", receive_punch);
    network::on("punchAck", receive_punch_ack);
    network::on("friendPresence", receive_friend_presence);
    network::on("friendOffline", receive_friend_offline);
    network::on("friendOnline", receive_friend_online);
    network::on("lobbyHost", receive_lobby_host);
    network::on("lobbyGame", receive_lobby_game);
    network::on("lobbyFollow", receive_lobby_follow);

    scheduler::loop(update_punching, scheduler::pipeline::main, 250ms);
    scheduler::loop(update_hosting, scheduler::pipeline::main,
                    REGISTER_INTERVAL);
  }

  void pre_destroy() override {
    std::scoped_lock lock(lookup_mutex);
    lookup_requests.clear();
  }
};
} // namespace nat

REGISTER_COMPONENT(nat::component)
