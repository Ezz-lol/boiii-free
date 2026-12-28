#include <std_include.hpp>

#include "matchmaking_servers.hpp"

#include "component/network.hpp"
#include "component/party.hpp"
#include "component/server_list.hpp"

#include <utils/concurrency.hpp>
#include <utils/string.hpp>

namespace steam {
namespace {
struct server {
  bool handled{false};
  game::net::netadr_t address{};
  gameserveritem_t server_item{};
};

void *const internet_request = reinterpret_cast<void *>(1);
void *const favorites_request = reinterpret_cast<void *>(4);
void *const history_request = reinterpret_cast<void *>(5);

using servers = std::vector<server>;

::utils::concurrency::container<servers> internet_servers{};
::utils::concurrency::container<servers> favorites_servers{};
::utils::concurrency::container<servers> history_servers{};
std::atomic<matchmaking_server_list_response *> internet_response{};
std::atomic<matchmaking_server_list_response *> favorites_response{};
std::atomic<matchmaking_server_list_response *> history_response{};
std::atomic<bool> internet_refreshing{false};

template <typename T> void copy_safe(T &dest, const char *in) {
  ::utils::string::copy(dest, in);
  ::utils::string::strip_material(dest, dest, std::extent_v<T>);
}

gameserveritem_t create_server_item(const game::net::netadr_t &address,
                                    const ::utils::info_string &info,
                                    const uint32_t ping, const bool success) {
  const auto sub_protocol = atoi(info.get("sub_protocol").data());

  gameserveritem_t server{};
  server.m_NetAdr.m_usConnectionPort = address.port;
  server.m_NetAdr.m_usQueryPort = address.port;
  server.m_NetAdr.m_unIP = ntohl(address.addr);
  server.m_nPing = static_cast<int>(ping);
  server.m_bHadSuccessfulResponse = success;
  server.m_bDoNotRefresh = false;

  copy_safe(server.m_szGameDir, "");
  copy_safe(server.m_szMap, info.get("mapname").data());
  copy_safe(server.m_szGameDescription, info.get("description").data());

  server.m_nAppID =
      (sub_protocol == SUB_PROTOCOL || sub_protocol == (SUB_PROTOCOL - 1))
          ? 311210
          : 0;
  server.m_nPlayers = atoi(info.get("clients").data());
  server.m_nMaxPlayers = atoi(info.get("sv_maxclients").data());
  server.m_nBotPlayers = atoi(info.get("bots").data());
  server.m_bPassword = info.get("isPrivate") == "1";
  server.m_bSecure = true;
  server.m_ulTimeLastPlayed = 0;
  server.m_nServerVersion = 1000;

  copy_safe(server.m_szServerName, info.get("hostname").data());

  const auto playmode = info.get("playmode");
  const auto mode = playmode.empty()
                        ? std::optional<game::eModes>{}
                        : static_cast<game::eModes>(std::atoi(playmode.data()));

  const auto *tags = ::utils::string::va(
      R"(\gametype\%s\dedicated\%s\ranked\false\hardcore\%s\zombies\%s\campaign\%s\playerCount\%d\bots\%d\rounds\%d\modName\%s\)",
      info.get("gametype").data(),
      info.get("dedicated") == "1" ? "true" : "false",
      info.get("hc") == "1" ? "true" : "false",
      mode.has_value() && *mode == game::eModes::ZOMBIES ? "true" : "false",
      mode.has_value() && *mode == game::eModes::CAMPAIGN ? "true" : "false",
      server.m_nPlayers, atoi(info.get("bots").data()),
      atoi(info.get("rounds_played").data()), info.get("modName").data());

  copy_safe(server.m_szGameTags, tags);

  server.m_steamID.bits = strtoull(info.get("xuid").data(), nullptr, 16);

  return server;
}

void handle_server_respone(
    const bool success, const game::net::netadr_t &host,
    const ::utils::info_string &info, const uint32_t ping,
    ::utils::concurrency::container<servers> &server_list,
    std::atomic<matchmaking_server_list_response *> &response, void *request) {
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
    srv.server_item = create_server_item(host, info, ping, success);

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

  // Also when the list was closed meanwhile, or it would refresh for ever
  if (all_handled && request == internet_request) {
    internet_refreshing = false;
  }

  const auto res = response.load();
  if (!res) {
    return;
  }

  if (success) {
    res->ServerResponded(request, *index);
  } else {
    res->ServerFailedToRespond(request, *index);
  }

  if (all_handled) {
    res->RefreshComplete(request, eServerResponded);
  }
}

void handle_internet_server_response(const bool success,
                                     const game::net::netadr_t &host,
                                     const ::utils::info_string &info,
                                     const uint32_t ping) {
  handle_server_respone(success, host, info, ping, internet_servers,
                        internet_response, internet_request);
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

} // namespace

void *matchmaking_servers::RequestInternetServerList(
    unsigned int iApp, void **ppchFilters, unsigned int nFilters,
    matchmaking_server_list_response *pRequestServersResponse) {
  internet_response = pRequestServersResponse;

  // No server lists games outside this network, so this shows the ones the
  // player added with lan_add
  const server_list::server_list s = server_list::get_lan_servers();
  internet_refreshing = !s.empty();
  internet_servers.access([&s](servers &srvs) {
    srvs = {};
    srvs.reserve(s.size());

    for (auto &address : s) {
      server new_server{};
      new_server.address = address;
      new_server.server_item = create_server_item(address, {}, 0, false);

      srvs.push_back(new_server);
    }
  });

  if (s.empty() && pRequestServersResponse) {
    pRequestServersResponse->RefreshComplete(internet_request,
                                             eNoServersListedOnMasterServer);
  }

  for (auto &srv : s) {
    ping_server(srv, handle_internet_server_response);
  }

  return internet_request;
}

void *matchmaking_servers::RequestLANServerList(
    unsigned int iApp,
    matchmaking_server_list_response *pRequestServersResponse) {
  return reinterpret_cast<void *>(2);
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
  if (internet_request == hServerListRequest) {
    internet_response = nullptr;
    internet_refreshing = false;
  }
  if (favorites_request == hServerListRequest) {
    favorites_response = nullptr;
  }
  if (history_request == hServerListRequest) {
    history_response = nullptr;
  }
}

gameserveritem_t *matchmaking_servers::GetServerDetails(void *hRequest,
                                                        int iServer) {
  if (internet_request != hRequest && favorites_request != hRequest &&
      history_request != hRequest) {
    return nullptr;
  }

  auto &servers_list = hRequest == favorites_request ? favorites_servers
                       : hRequest == history_request ? history_servers
                                                     : internet_servers;

  thread_local gameserveritem_t server_item{};
  return servers_list.access<gameserveritem_t *>(
      [iServer](const servers &s) -> gameserveritem_t * {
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
  return hRequest == internet_request && internet_refreshing;
}

int matchmaking_servers::GetServerCount(void *hRequest) {
  if (internet_request != hRequest && favorites_request != hRequest &&
      history_request != hRequest) {
    return 0;
  }

  auto &servers_list = hRequest == favorites_request ? favorites_servers
                       : hRequest == history_request ? history_servers
                                                     : internet_servers;
  return servers_list.access<int>(
      [](const servers &s) { return static_cast<int>(s.size()); });
}

void matchmaking_servers::RefreshServer(void *hRequest, const int iServer) {
  if (internet_request != hRequest && favorites_request != hRequest &&
      history_request != hRequest) {
    return;
  }

  std::optional<game::net::netadr_t> address{};
  auto &servers_list = hRequest == favorites_request ? favorites_servers
                       : hRequest == history_request ? history_servers
                                                     : internet_servers;
  servers_list.access([&](const servers &s) {
    if (iServer < 0 || static_cast<size_t>(iServer) >= s.size()) {
      return;
    }

    address = s[iServer].address;
  });

  if (address) {
    auto callback =
        hRequest == favorites_request ? handle_favorites_server_response
        : hRequest == history_request ? handle_history_server_response
                                      : handle_internet_server_response;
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
        if (success) {
          auto server_item = create_server_item(host, info, ping, success);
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

bool is_server_list_refreshing() { return internet_refreshing; }

int get_raw_internet_server_count() {
  return internet_servers.access<int>(
      [](const servers &s) { return static_cast<int>(s.size()); });
}

gameserveritem_t *get_raw_internet_server_item(const int index) {
  thread_local gameserveritem_t item{};
  return internet_servers.access<gameserveritem_t *>(
      [index](const servers &s) -> gameserveritem_t * {
        if (index < 0 || static_cast<size_t>(index) >= s.size()) {
          return nullptr;
        }
        item = s[index].server_item;
        return &item;
      });
}
} // namespace steam
