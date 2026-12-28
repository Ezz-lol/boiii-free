#include <std_include.hpp>

#include "matchmaking_servers.hpp"

#include "component/lan_discovery.hpp"
#include "component/network.hpp"
#include "component/party.hpp"
#include "component/scheduler.hpp"
#include "component/server_list.hpp"

#include <utils/concurrency.hpp>
#include <utils/lan_discovery.hpp>
#include <utils/string.hpp>

#include <algorithm>

namespace steam {
namespace {
struct server {
  bool handled{false};
  game::net::netadr_t address{};
  gameserveritem_t server_item{};
};

void *const internet_request = reinterpret_cast<void *>(1);
void *const lan_request = reinterpret_cast<void *>(2);
void *const favorites_request = reinterpret_cast<void *>(4);
void *const history_request = reinterpret_cast<void *>(5);

using servers = std::vector<server>;
using server_info = ::utils::lan_discovery::server;

// The games found on the local network and the servers added with lan_add.
// Nothing lists games outside this network, so the internet request shows this
// too
struct lan_list {
  servers entries{};
  // Of the request that is open, if any
  matchmaking_server_list_response *response{};
  void *request{};
  // Count up, so that a delayed task can tell whether it is outdated
  uint32_t request_id{};
  uint32_t scan_id{};
  bool refreshing{};
};

::utils::concurrency::container<lan_list> lan_servers{};
::utils::concurrency::container<servers> favorites_servers{};
::utils::concurrency::container<servers> history_servers{};
std::atomic<matchmaking_server_list_response *> favorites_response{};
std::atomic<matchmaking_server_list_response *> history_response{};

template <typename T> void copy_safe(T &dest, const char *in) {
  ::utils::string::copy(dest, in);
  ::utils::string::strip_material(dest, dest, std::extent_v<T>);
}

std::optional<server_info> read_server(const ::utils::info_string &info) {
  return ::utils::lan_discovery::read_server(
      [&info](const std::string_view key) { return info.get(key); });
}

gameserveritem_t create_server_item(const game::net::netadr_t &address,
                                    const server_info &info,
                                    const uint32_t ping, const bool success) {
  gameserveritem_t server{};
  server.m_NetAdr.m_usConnectionPort = address.port;
  server.m_NetAdr.m_usQueryPort = address.port;
  server.m_NetAdr.m_unIP = ntohl(address.addr);
  server.m_nPing = static_cast<int>(ping);
  server.m_bHadSuccessfulResponse = success;
  server.m_bDoNotRefresh = false;

  copy_safe(server.m_szGameDir, "");
  copy_safe(server.m_szMap, info.map.data());
  copy_safe(server.m_szGameDescription, info.description.data());

  server.m_nAppID = (info.sub_protocol == SUB_PROTOCOL ||
                     info.sub_protocol == (SUB_PROTOCOL - 1))
                        ? 311210
                        : 0;
  server.m_nPlayers = info.clients;
  server.m_nMaxPlayers = info.max_clients;
  server.m_nBotPlayers = info.bots;
  server.m_bPassword = info.password;
  server.m_bSecure = true;
  server.m_ulTimeLastPlayed = 0;
  server.m_nServerVersion = 1000;

  copy_safe(server.m_szServerName, info.name.data());

  const auto *tags = ::utils::string::va(
      R"(\gametype\%s\dedicated\%s\ranked\false\hardcore\%s\zombies\%s\campaign\%s\playerCount\%d\bots\%d\rounds\%d\modName\%s\)",
      info.game_type.data(), info.dedicated ? "true" : "false",
      info.hardcore ? "true" : "false",
      info.play_mode == static_cast<int>(game::eModes::ZOMBIES) ? "true"
                                                                : "false",
      info.play_mode == static_cast<int>(game::eModes::CAMPAIGN) ? "true"
                                                                 : "false",
      info.clients, info.bots, info.rounds, info.mod_name.data());

  copy_safe(server.m_szGameTags, tags);

  server.m_steamID.bits = info.xuid;

  return server;
}

void handle_server_respone(
    const bool success, const game::net::netadr_t &host,
    const ::utils::info_string &info, const uint32_t ping,
    ::utils::concurrency::container<servers> &server_list,
    std::atomic<matchmaking_server_list_response *> &response, void *request) {
  const std::optional<server_info> server =
      success ? read_server(info) : std::nullopt;
  bool all_handled = false;
  std::optional<int> index{};
  server_list.access([&](servers &srvs) {
    size_t i = 0;
    for (; i < srvs.size(); ++i) {
      if (network::are_addresses_equal(srvs[i].address, host)) {
        break;
      }
    }

    if (i >= srvs.size()) {
      return;
    }

    index = static_cast<int>(i);

    auto &srv = srvs[i];
    srv.handled = true;
    srv.server_item = create_server_item(host, server.value_or(server_info{}),
                                         ping, server.has_value());

    for (const auto &entry : srvs) {
      if (!entry.handled) {
        return;
      }
    }

    all_handled = true;
  });

  if (!index) {
    return;
  }

  const auto res = response.load();
  if (!res) {
    return;
  }

  if (server) {
    res->ServerResponded(request, *index);
  } else {
    res->ServerFailedToRespond(request, *index);
  }

  if (all_handled) {
    res->RefreshComplete(request, eServerResponded);
  }
}

void handle_favorites_server_response(const bool success,
                                      const game::net::netadr_t &host,
                                      const ::utils::info_string &info,
                                      const uint32_t ping) {
  handle_server_respone(success, host, info, ping, favorites_servers,
                        favorites_response, favorites_request);
}

void handle_history_server_response(const bool success,
                                    const game::net::netadr_t &host,
                                    const ::utils::info_string &info,
                                    const uint32_t ping) {
  handle_server_respone(success, host, info, ping, history_servers,
                        history_response, history_request);
}

void ping_server(const game::net::netadr_t &server,
                 party::query_callback callback) {
  party::query_server(server, callback);
}

// A server can be found and also be added with lan_add, so the first answer
// from an address counts
void add_lan_server(const game::net::netadr_t &host, const server_info &info,
                    const uint32_t ping) {
  matchmaking_server_list_response *response = nullptr;
  void *request = nullptr;
  int index = 0;
  lan_servers.access([&](lan_list &list) {
    const bool known = std::ranges::any_of(list.entries, [&](const server &s) {
      return network::are_addresses_equal(s.address, host);
    });
    if (known) {
      return;
    }

    index = static_cast<int>(list.entries.size());
    list.entries.push_back(
        {true, host, create_server_item(host, info, ping, true)});
    response = list.response;
    request = list.request;
  });

  if (response) {
    response->ServerResponded(request, index);
  }
}

void handle_added_server_response(const bool success,
                                  const game::net::netadr_t &host,
                                  const ::utils::info_string &info,
                                  const uint32_t ping) {
  const std::optional<server_info> server =
      success ? read_server(info) : std::nullopt;
  if (server) {
    add_lan_server(host, *server, ping);
  }
}

// For a single server that is already in the list
void handle_lan_server_refresh(const bool success,
                               const game::net::netadr_t &host,
                               const ::utils::info_string &info,
                               const uint32_t ping) {
  const std::optional<server_info> server =
      success ? read_server(info) : std::nullopt;
  matchmaking_server_list_response *response = nullptr;
  void *request = nullptr;
  int index = 0;
  lan_servers.access([&](lan_list &list) {
    for (size_t i = 0; i < list.entries.size(); ++i) {
      if (network::are_addresses_equal(list.entries[i].address, host)) {
        list.entries[i].server_item = create_server_item(
            host, server.value_or(server_info{}), ping, server.has_value());
        index = static_cast<int>(i);
        response = list.response;
        request = list.request;
        return;
      }
    }
  });

  if (!response) {
    return;
  }
  if (server) {
    response->ServerResponded(request, index);
  } else {
    response->ServerFailedToRespond(request, index);
  }
}

void complete_lan_refresh(const lan_list &list) {
  if (list.response) {
    list.response->RefreshComplete(
        list.request, list.entries.empty() ? eNoServersListedOnMasterServer
                                           : eServerResponded);
  }
}

void finish_lan_scan(const uint32_t scan_id) {
  const bool current = lan_servers.access<bool>([scan_id](lan_list &list) {
    if (list.scan_id != scan_id) {
      return false;
    }
    list.refreshing = false;
    return true;
  });
  if (current) {
    complete_lan_refresh(lan_servers.copy());
  }
}

// Shows what the last scan found so far. Later servers report themselves
void show_known_lan_servers(const uint32_t request_id, const size_t count) {
  const lan_list list = lan_servers.copy();
  if (list.request_id != request_id || !list.response) {
    return;
  }
  for (size_t i = 0; i < count; ++i) {
    list.response->ServerResponded(list.request, static_cast<int>(i));
  }
  if (!list.refreshing) {
    complete_lan_refresh(list);
  }
}

void *request_lan_servers(void *const request,
                          matchmaking_server_list_response *response) {
  const bool scanning = lan_discovery::begin_scan(add_lan_server);

  uint32_t request_id = 0;
  uint32_t scan_id = 0;
  size_t known = 0;
  lan_servers.access([&](lan_list &list) {
    if (scanning) {
      list.entries.clear();
      list.refreshing = true;
      ++list.scan_id;
    }
    list.response = response;
    list.request = request;
    request_id = ++list.request_id;
    scan_id = list.scan_id;
    known = list.entries.size();
  });

  if (!scanning) {
    // Too soon after the last scan, for example after switching tabs
    scheduler::once(
        [request_id, known] { show_known_lan_servers(request_id, known); },
        scheduler::pipeline::main);
    return request;
  }

  lan_discovery::send_scan();
  for (const game::net::netadr_t &address : server_list::get_lan_servers()) {
    ping_server(address, handle_added_server_response);
  }
  scheduler::once([scan_id] { finish_lan_scan(scan_id); },
                  scheduler::pipeline::main,
                  ::utils::lan_discovery::scan::WINDOW);
  return request;
}

// Calls `accessor` with the servers of a request, if it has any
template <typename R, typename F>
R access_servers(const void *const request, F &&accessor) {
  if (request == internet_request || request == lan_request) {
    return lan_servers.access<R>(
        [&accessor](const lan_list &list) { return accessor(list.entries); });
  }
  if (request == favorites_request) {
    return favorites_servers.access<R>(accessor);
  }
  if (request == history_request) {
    return history_servers.access<R>(accessor);
  }
  return R{};
}

} // namespace

void *matchmaking_servers::RequestInternetServerList(
    unsigned int iApp, void **ppchFilters, unsigned int nFilters,
    matchmaking_server_list_response *pRequestServersResponse) {
  return request_lan_servers(internet_request, pRequestServersResponse);
}

void *matchmaking_servers::RequestLANServerList(
    unsigned int iApp,
    matchmaking_server_list_response *pRequestServersResponse) {
  return request_lan_servers(lan_request, pRequestServersResponse);
}

void *matchmaking_servers::RequestFriendsServerList(
    unsigned int iApp, void **ppchFilters, unsigned int nFilters,
    matchmaking_server_list_response *pRequestServersResponse) {
  void *const request = reinterpret_cast<void *>(3);
  if (pRequestServersResponse) {
    pRequestServersResponse->RefreshComplete(request,
                                             eNoServersListedOnMasterServer);
  }
  return request;
}

void *matchmaking_servers::RequestFavoritesServerList(
    unsigned int iApp, void **ppchFilters, unsigned int nFilters,
    matchmaking_server_list_response *pRequestServersResponse) {
  favorites_response = pRequestServersResponse;

  auto &srvs = server_list::get_favorite_servers();
  srvs.access([&](std::unordered_set<game::net::netadr_t> s) {
    const auto res = favorites_response.load();
    if (!res) {
      return;
    }

    if (s.empty()) {
      res->RefreshComplete(favorites_request, eNoServersListedOnMasterServer);
      return;
    }

    favorites_servers.access([s](servers &srvs) {
      srvs = {};
      srvs.reserve(s.size());

      for (auto &address : s) {
        server new_server{};
        new_server.address = address;
        new_server.server_item = create_server_item(address, {}, 0, false);

        srvs.push_back(new_server);
      }
    });

    for (auto &srv : s) {
      ping_server(srv, handle_favorites_server_response);
    }
  });

  return favorites_request;
}

void *matchmaking_servers::RequestHistoryServerList(
    unsigned int iApp, void **ppchFilters, unsigned int nFilters,
    matchmaking_server_list_response *pRequestServersResponse) {
  history_response = pRequestServersResponse;

  auto &srvs = server_list::get_recent_servers();
  srvs.access([&](std::vector<game::net::netadr_t> s) {
    const auto res = history_response.load();
    if (!res) {
      return;
    }

    if (s.empty()) {
      res->RefreshComplete(history_request, eNoServersListedOnMasterServer);
      return;
    }

    history_servers.access([&s](servers &srvs) {
      srvs = {};
      srvs.reserve(s.size());

      for (auto &address : s) {
        server new_server{};
        new_server.address = address;
        new_server.server_item = create_server_item(address, {}, 0, false);

        srvs.push_back(new_server);
      }
    });

    for (auto &srv : s) {
      ping_server(srv, handle_history_server_response);
    }
  });

  return history_request;
}

void *matchmaking_servers::RequestSpectatorServerList(
    unsigned int iApp, void **ppchFilters, unsigned int nFilters,
    matchmaking_server_list_response *pRequestServersResponse) {
  return reinterpret_cast<void *>(6);
}

void matchmaking_servers::ReleaseRequest(void *hServerListRequest) {
  lan_servers.access([hServerListRequest](lan_list &list) {
    if (list.request == hServerListRequest) {
      list.response = nullptr;
    }
  });
  if (favorites_request == hServerListRequest) {
    favorites_response = nullptr;
  }
  if (history_request == hServerListRequest) {
    history_response = nullptr;
  }
}

gameserveritem_t *matchmaking_servers::GetServerDetails(void *hRequest,
                                                        int iServer) {
  thread_local gameserveritem_t server_item{};
  return access_servers<gameserveritem_t *>(
      hRequest, [iServer](const servers &s) -> gameserveritem_t * {
        if (iServer < 0 || static_cast<size_t>(iServer) >= s.size()) {
          return nullptr;
        }

        server_item = s[iServer].server_item;
        return &server_item;
      });
}

void matchmaking_servers::CancelQuery(void *hRequest) {}

void matchmaking_servers::RefreshQuery(void *hRequest) {}

bool matchmaking_servers::IsRefreshing(void *hRequest) {
  return (hRequest == internet_request || hRequest == lan_request) &&
         is_server_list_refreshing();
}

int matchmaking_servers::GetServerCount(void *hRequest) {
  return access_servers<int>(
      hRequest, [](const servers &s) { return static_cast<int>(s.size()); });
}

void matchmaking_servers::RefreshServer(void *hRequest, const int iServer) {
  const auto address = access_servers<std::optional<game::net::netadr_t>>(
      hRequest,
      [iServer](const servers &s) -> std::optional<game::net::netadr_t> {
        if (iServer < 0 || static_cast<size_t>(iServer) >= s.size()) {
          return std::nullopt;
        }

        return s[iServer].address;
      });

  if (address) {
    auto callback =
        hRequest == favorites_request ? handle_favorites_server_response
        : hRequest == history_request ? handle_history_server_response
                                      : handle_lan_server_refresh;
    ping_server(*address, callback);
  }
}

void *matchmaking_servers::PingServer(
    const unsigned int unIP, const unsigned short usPort,
    matchmaking_ping_response *pRequestServersResponse) {
  auto response = pRequestServersResponse;
  const auto addr = network::address_from_ip(htonl(unIP), usPort);

  party::query_server(
      addr, [response](const bool success, const game::net::netadr_t &host,
                       const ::utils::info_string &info, const uint32_t ping) {
        const std::optional<server_info> server =
            success ? read_server(info) : std::nullopt;
        if (server) {
          auto server_item = create_server_item(host, *server, ping, true);
          response->ServerResponded(server_item);
        } else {
          response->ServerFailedToRespond();
        }
      });

  return reinterpret_cast<void *>(static_cast<uint64_t>(7 + rand()));
}

int matchmaking_servers::PlayerDetails(unsigned int unIP, unsigned short usPort,
                                       void *pRequestServersResponse) {
  return 0;
}

int matchmaking_servers::ServerRules(unsigned int unIP, unsigned short usPort,
                                     void *pRequestServersResponse) {
  return 0;
}

void matchmaking_servers::CancelServerQuery(int hServerQuery) {}

bool is_server_list_refreshing() {
  return lan_servers.access<bool>(
      [](const lan_list &list) { return list.refreshing; });
}

int get_raw_internet_server_count() {
  return access_servers<int>(internet_request, [](const servers &s) {
    return static_cast<int>(s.size());
  });
}

gameserveritem_t *get_raw_internet_server_item(const int index) {
  thread_local gameserveritem_t item{};
  return access_servers<gameserveritem_t *>(
      internet_request, [index](const servers &s) -> gameserveritem_t * {
        if (index < 0 || static_cast<size_t>(index) >= s.size()) {
          return nullptr;
        }
        item = s[index].server_item;
        return &item;
      });
}
} // namespace steam
