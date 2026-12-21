#include <std_include.hpp>

#include "command.hpp"
#include "nat.hpp"
#include "network.hpp"
#include "party.hpp"
#include "scheduler.hpp"
#include "server_list.hpp"
#include "toast.hpp"

#include <game/symbols/lobby/ui.hpp>
#include <game/utils.hpp>
#include <loader/component_loader.hpp>

#include <utils/concurrency.hpp>
#include <utils/info_string.hpp>
#include <utils/string.hpp>

namespace quick_match {
namespace {
struct candidate {
  game::net::netadr_t address{};
  uint32_t ping{};
  int32_t players{};
};

struct filter {
  game::eModes mode{};
  std::string gametype;
  std::optional<bool> hardcore;
  bool arena{};
};

struct search {
  filter wanted;
  int32_t party_size{};
  size_t pending{};
  bool mode_found{};
  std::optional<candidate> best;
};

using batch = utils::concurrency::container<search>;

struct watch {
  filter wanted;
  std::chrono::steady_clock::time_point armed_at;
  std::chrono::steady_clock::time_point next_search;
  std::shared_ptr<batch> current;
  bool entered{};
  bool ready{};
  bool joining{};
  bool following{};
  bool notified{};
};

constexpr auto SEARCH_INTERVAL = 15s;
constexpr auto LOBBY_TIMEOUT = 30s;
// UI_MPLOBBYONLINEARENAGAME. The Arena menu itself is a different screen.
constexpr game::lobby::LobbyUIScreen ARENA_GAME_SCREEN = 351;

std::optional<watch> watching;
game::EngineDependentDvarMut quickmatch_active;

void stop() {
  watching.reset();
  quickmatch_active.set(false);
}

int32_t to_int(const std::string &value) { return std::atoi(value.c_str()); }

bool arena_lobby() {
  using namespace game::lobby;
  if (*ui::s_uiScreen != ARENA_GAME_SCREEN ||
      !game::com::Com_IsRunningUILevel() ||
      !LobbyHost_IsHost(LobbyType::GAME) ||
      party::in_arena_waiting_room_session()) {
    return false;
  }
  const auto *room = LobbyHostData_GetSession(LobbyType::GAME);
  return room && room->active == session::SessionActive::ACTIVE &&
         room->mode == LobbyMode::ARENA;
}

int32_t group_size(bool arena) {
  using namespace game::lobby;
  const auto count =
      LobbyHost_GetClientCount(LobbyType::PRIVATE, LobbyClientType::ALL);
  // A friend may have joined the game lobby directly.
  return std::max(
      {1, count,
       arena ? LobbyHost_GetClientCount(LobbyType::GAME, LobbyClientType::ALL)
             : 0});
}

bool matches(const filter &wanted, const utils::info_string &info) {
  if (info.get("dedicated") != "1" || info.get("isPrivate") == "1" ||
      to_int(info.get("protocol")) != PROTOCOL ||
      to_int(info.get("playmode")) != static_cast<int32_t>(wanted.mode)) {
    return false;
  }

  const bool arena =
      info.get("arena") == "1" ||
      info.get("gamemode") ==
          std::to_string(static_cast<int>(game::eGameModes::LEAGUE));
  if (wanted.arena != arena) {
    return false;
  }
  if (arena) {
    const auto sub = to_int(info.get("sub_protocol"));
    const auto password = info.get("net_password_hash");
    return info.get("gamename") == "T7" &&
           (sub == SUB_PROTOCOL || sub == SUB_PROTOCOL - 1) &&
           info.get("sv_running") == "0" && info.get("lobby") == "game" &&
           (password.empty() || password == "0");
  }
  return (wanted.gametype.empty() ||
          utils::string::to_lower(info.get("gametype")) == wanted.gametype) &&
         (!wanted.hardcore ||
          (to_int(info.get("hc")) != 0) == *wanted.hardcore);
}

std::optional<int32_t> occupancy(const filter &wanted,
                                 const utils::info_string &info, int32_t size) {
  // Arena reports remote lobby members. Public matches can drop bots.
  const int32_t clients = to_int(info.get("clients"));
  const int32_t limit = to_int(info.get("sv_maxclients"));
  if (wanted.arena &&
      (info.get("clients").empty() || clients < 0 ||
       limit > static_cast<int32_t>(game::lobby::MAX_PLAYERS))) {
    return std::nullopt;
  }
  const int32_t players =
      wanted.arena ? clients : clients - to_int(info.get("bots"));
  if (players < 0 || players > limit || limit - players < size) {
    return std::nullopt;
  }
  return players;
}

// Only the main thread owns the watch. Each round of queries gets a new
// batch, so late replies cannot join a server after Back or a new search.
bool active(const std::shared_ptr<batch> &request) {
  return watching && watching->ready && watching->current == request &&
         (!watching->wanted.arena || arena_lobby());
}

void retry_arena(const std::shared_ptr<batch> &request) {
  scheduler::once(
      [request] {
        if (!active(request)) {
          return;
        }
        watching->current.reset();
        watching->joining = false;
        watching->next_search =
            std::chrono::steady_clock::now() + SEARCH_INTERVAL;
        toast::show("Find Arena Match",
                    "Could not join, retrying in 15 seconds",
                    "t7_icon_connect_overlays");
      },
      scheduler::pipeline::main);
}

void join_arena(const std::shared_ptr<batch> &request,
                const game::net::netadr_t &address) {
  // A lobby can fill up or launch while the other servers are replying.
  party::query_server(
      address, [request](bool success, const game::net::netadr_t &host,
                         const utils::info_string &info, uint32_t) {
        if (!success) {
          return;
        }
        scheduler::once(
            [request, host, info] {
              if (!active(request) || !matches(watching->wanted, info) ||
                  !occupancy(watching->wanted, info, group_size(true))) {
                return;
              }
              // Keep a single join in flight. Only its failure callback can
              // resume the same search. A probation denial consumes it in NAT.
              watching->joining = true;
              party::connect(host, info, [request] { retry_arena(request); });
            },
            scheduler::pipeline::main);
      });
}

void finish(const std::shared_ptr<batch> &request) {
  scheduler::once(
      [request] {
        if (!active(request)) {
          return;
        }
        const auto result = request->copy();
        if (result.best) {
          if (result.wanted.arena) {
            join_arena(request, result.best->address);
          } else {
            stop();
            party::connect(result.best->address);
          }
          return;
        }
        if (!watching->notified) {
          watching->notified = true;
          toast::show(result.wanted.arena ? "Find Arena Match" : "Find Match",
                      result.mode_found
                          ? "All servers are full, waiting in the lobby"
                          : "No server found, waiting in the lobby",
                      "t7_icon_connect_overlays");
        }
      },
      scheduler::pipeline::main);
}

void handle_response(const std::shared_ptr<batch> &request, bool success,
                     const game::net::netadr_t &host,
                     const utils::info_string &info, uint32_t ping) {
  const bool done = request->access<bool>([&](search &s) {
    if (success && matches(s.wanted, info)) {
      s.mode_found = true;
      if (const auto players = occupancy(s.wanted, info, s.party_size)) {
        // Fill existing Arena rooms first, then prefer the lowest ping.
        if (!s.best || (s.wanted.arena && *players != s.best->players
                            ? *players > s.best->players
                            : ping < s.best->ping)) {
          s.best = candidate{host, ping, *players};
        }
      }
    }
    return --s.pending == 0;
  });
  if (done) {
    finish(request);
  }
}

void search_servers(const filter &wanted) {
  const auto request = std::make_shared<batch>();
  watching->current = request;
  request->access([&](search &s) {
    s.wanted = wanted;
    s.party_size = group_size(wanted.arena);
  });
  server_list::request_servers(
      [weak = std::weak_ptr{request}](
          const bool success,
          const std::unordered_set<game::net::netadr_t> &servers) {
        const auto pending = weak.lock();
        if (!pending) {
          return;
        }
        if (!success || servers.empty()) {
          finish(pending);
          return;
        }
        pending->access([&](search &s) { s.pending = servers.size(); });
        for (const game::net::netadr_t &server : servers) {
          party::query_server(
              server, [weak](bool ok, const game::net::netadr_t &host,
                             const utils::info_string &info, uint32_t ping) {
                if (const auto current = weak.lock()) {
                  handle_response(current, ok, host, info, ping);
                }
              });
        }
      });
}

const game::lobby::session::LobbySession *public_lobby() {
  const game::lobby::session::LobbySession *session =
      watching->following
          ? game::lobby::client::LobbyClient_GetSession(
                game::lobby::LobbyType::GAME)
          : game::lobby::LobbyHostData_GetSession(game::lobby::LobbyType::GAME);
  if (!session ||
      session->active == game::lobby::session::SessionActive::INACTIVE ||
      session->mode != game::lobby::LobbyMode::PUBLIC ||
      !game::com::Com_IsRunningUILevel()) {
    return nullptr;
  }
  return session;
}

bool everyone_ready(const game::lobby::session::LobbySession &session) {
  bool any = false;
  for (size_t i = 0; i < static_cast<size_t>(game::lobby::MAX_PLAYERS); ++i) {
    if (!session.client[i].activeClient) {
      continue;
    }
    if (!session.lobbyData.lobbyGame.client[i].readyUp) {
      return false;
    }
    any = true;
  }
  return any;
}

void update() {
  if (arena_lobby()) {
    if (!watching || !watching->wanted.arena) {
      if (watching) {
        stop();
      }
      watching.emplace();
      watching->wanted.mode = game::eModes::MULTIPLAYER;
      watching->wanted.arena = true;
    }
  } else if (watching && watching->wanted.arena) {
    stop();
  }
  if (!watching) {
    return;
  }
  const auto now = std::chrono::steady_clock::now();
  const bool arena = watching->wanted.arena;
  const game::lobby::session::LobbySession *session =
      arena ? nullptr : public_lobby();
  if (!arena && !session) {
    if (watching->entered || now - watching->armed_at > LOBBY_TIMEOUT) {
      stop();
    }
    return;
  }
  watching->entered = true;
  // The leader searches and brings its party along
  if (watching->following) {
    return;
  }

  const bool ready = arena || everyone_ready(*session);
  if (ready != watching->ready) {
    watching->ready = ready;
    watching->notified = false;
    if (ready) {
      watching->next_search = now;
      toast::show(arena ? "Find Arena Match" : "Find Match",
                  "Looking for a server...", "t7_icon_connect_overlays");
    } else {
      watching->current.reset();
    }
  }
  if (ready && !watching->joining && now >= watching->next_search) {
    watching->next_search = now + SEARCH_INTERVAL;
    search_servers(watching->wanted);
  }
}

// The gametype and hardcore come from the playlist picked for Find Match. "any"
// or leaving them out matches every server
void start(const command::params &params) {
  const game::eModes mode = game::com::Com_SessionMode_GetMode();
  if (mode != game::eModes::MULTIPLAYER && mode != game::eModes::ZOMBIES) {
    return;
  }

  watch w{};
  w.wanted.mode = mode;
  if (params.size() > 1 && params.get(1) != std::string_view("any")) {
    w.wanted.gametype = utils::string::to_lower(params.get(1));
  }
  if (params.size() > 2) {
    w.wanted.hardcore = to_int(params.get(2)) != 0;
  }
  w.armed_at = std::chrono::steady_clock::now();
  watching = std::move(w);
  quickmatch_active.set(true);

  // Party members follow us into the lobby without picking Find Match
  // themselves, so they need telling to get its ready up
  if (nat::has_party_members()) {
    for (const game::net::netadr_t &member : nat::get_lobby_peers()) {
      network::send(member, "quickMatch", "");
    }
  }

  toast::show("Find Match", "Ready up to look for a server",
              "t7_icon_connect_overlays");
}

void follow(const game::net::netadr_t &sender, const network::data_view &,
            game::LocalClientNum_t) {
  if (nat::has_party_members() || !nat::is_lobby_peer(sender)) {
    return;
  }
  scheduler::once(
      [] {
        watch w{};
        w.armed_at = std::chrono::steady_clock::now();
        w.following = true;
        watching = std::move(w);
        quickmatch_active.set(true);
      },
      scheduler::pipeline::main);
}
} // namespace

struct component final : client_component {
  DEFINE_COMPONENT_NAME("quick_match");

  void post_unpack() override {
    quickmatch_active = game::register_dvar_bool(
        "quickmatch_active", false, game::dvarFlags_e::NONE,
        "Find Match is waiting in the public lobby for a server");
    command::add("quickmatch",
                 [](const command::params &params) { start(params); });
    network::on("quickMatch", follow);
    scheduler::loop(update, scheduler::pipeline::main, 1s);
  }
};
} // namespace quick_match

REGISTER_COMPONENT(quick_match::component)
