#include <std_include.hpp>

#include "server_list.hpp"
#include <loader/component_loader.hpp>

#include "command.hpp"

#include <utils/concurrency.hpp>
#include <utils/hook.hpp>
#include <utils/io.hpp>
#include <utils/string.hpp>

#include "network.hpp"
#include "scheduler.hpp"
#include "toast.hpp"

namespace server_list {
namespace {
utils::hook::detour lua_server_info_to_table_hook;

utils::concurrency::container<server_list> favorite_servers{};
utils::concurrency::container<std::vector<game::net::netadr_t>>
    recent_servers{};

void lua_server_info_to_table_stub(game::lua::hks::lua_State *state,
                                   game::lobby::ServerInfo server_info,
                                   int index) {
  lua_server_info_to_table_hook.invoke(state, server_info, index);

  if (state) {
    const int32_t bot_count =
        atoi(game::info::Info_ValueForKey(server_info.tags, "bots"));
    game::lua::Lua_SetTableInt("botCount", bot_count, state);

    const int32_t rounds =
        atoi(game::info::Info_ValueForKey(server_info.tags, "rounds"));
    game::lua::Lua_SetTableInt("rounds", rounds, state);

    const char *campaign_str =
        game::info::Info_ValueForKey(server_info.tags, "campaign");

    game::lua::Lua_SetTableInt(
        "campaign",
        qboolean::from(campaign_str && !std::strcmp(campaign_str, "true")),
        state);
  }
}

constexpr std::string_view FAVOURITE_SERVERS_PATH =
    "boiii_players/user/favorite_servers.txt";

constexpr std::string_view RECENT_SERVERS_PATH =
    "boiii_players/user/recent_servers.txt";

void write_favorite_servers() {
  favorite_servers.access(
      [](const std::unordered_set<game::net::netadr_t> &servers) {
        std::string servers_buffer{};
        for (const game::net::netadr_t &itr : servers) {
          servers_buffer.append(
              utils::string::va("%i.%i.%i.%i:%hu\n", itr.ipv4.a, itr.ipv4.b,
                                itr.ipv4.c, itr.ipv4.d, itr.port));
        }

        utils::io::write_file(FAVOURITE_SERVERS_PATH, servers_buffer);
      });
}

void read_favorite_servers() {
  if (utils::io::file_exists(FAVOURITE_SERVERS_PATH)) {
    favorite_servers.access(
        [](std::unordered_set<game::net::netadr_t> &servers) {
          servers.clear();

          std::string data;
          if (utils::io::read_file(FAVOURITE_SERVERS_PATH, &data)) {
            const std::vector<std::string_view> srv =
                utils::string::split(std::string_view(data), '\n');
            for (const std::string_view &server_address : srv) {
              game::net::netadr_t server =
                  network::address_from_string(server_address);
              servers.insert(server);
            }
          }
        });
  }
}

void write_recent_servers() {
  recent_servers.access([](const std::vector<game::net::netadr_t> &servers) {
    std::string servers_buffer{};
    for (const game::net::netadr_t &itr : servers) {
      servers_buffer.append(utils::string::va("%i.%i.%i.%i:%hu\n", itr.ipv4.a,
                                              itr.ipv4.b, itr.ipv4.c,
                                              itr.ipv4.d, itr.port));
    }
    utils::io::write_file(RECENT_SERVERS_PATH, servers_buffer);
  });
}

void read_recent_servers() {
  if (utils::io::file_exists(RECENT_SERVERS_PATH)) {
    recent_servers.access([](std::vector<game::net::netadr_t> &servers) {
      servers.clear();
      servers.reserve(64);

      std::string data;
      if (utils::io::read_file(RECENT_SERVERS_PATH, &data)) {
        const std::vector<std::string> srv = utils::string::split(data, '\n');
        for (const std::string &server_address : srv) {
          if (!server_address.empty()) {
            game::net::netadr_t server =
                network::address_from_string(server_address);
            if (server.type != game::net::netadrtype_t::BAD) {
              servers.emplace_back(server);
              if (servers.size() >= 50) {
                break;
              }
            }
          }
        }
      }
    });
  }
}

constexpr std::string_view LAN_SERVER_PATH =
    "boiii_players/user/lan_servers.txt";

constexpr size_t MAX_LAN_SERVERS = 64;

std::string normalize_lan_input(std::string in) {
  in.erase(std::remove(in.begin(), in.end(), '\r'), in.end());
  in.erase(std::remove(in.begin(), in.end(), '\n'), in.end());
  if (in.empty()) {
    return {};
  }

  if (in.find(':') == std::string::npos) {
    in.append(":27017");
  }

  return in;
}

bool add_lan_server_from_string(const std::string &in) {
  const std::string normalized = normalize_lan_input(in);
  if (normalized.empty() || !network::is_connectable_address(
                                network::address_from_string(normalized))) {
    return false;
  }

  std::string data;
  utils::io::read_file(LAN_SERVER_PATH, &data);

  std::string write;
  for (const std::string &line : utils::string::split(data, '\n')) {
    const std::string l = normalize_lan_input(line);
    if (l == normalized) {
      return true;
    }
    if (!l.empty()) {
      write.append(l);
      write.push_back('\n');
    }
  }
  write.append(normalized);
  write.push_back('\n');
  return utils::io::write_file(LAN_SERVER_PATH, write);
}
} // namespace

server_list get_lan_servers() {
  server_list servers{};
  std::string data;
  if (!utils::io::read_file(LAN_SERVER_PATH, &data)) {
    return servers;
  }

  for (const std::string &line : utils::string::split(data, '\n')) {
    const std::string address = normalize_lan_input(line);
    if (address.empty()) {
      continue;
    }

    const game::net::netadr_t server = network::address_from_string(address);
    if (network::is_connectable_address(server)) {
      servers.insert(server);
      if (servers.size() >= MAX_LAN_SERVERS) {
        break;
      }
    }
  }
  return servers;
}

void add_favorite_server(game::net::netadr_t addr) {
  favorite_servers.access(
      [&addr](std::unordered_set<game::net::netadr_t> &servers) {
        servers.insert(addr);
      });
  write_favorite_servers();
}

void remove_favorite_server(game::net::netadr_t addr) {
  favorite_servers.access(
      [&addr](std::unordered_set<game::net::netadr_t> &servers) {
        for (auto it = servers.begin(); it != servers.end(); ++it) {
          if (network::are_addresses_equal(*it, addr)) {
            servers.erase(it);
            break;
          }
        }
      });
  write_favorite_servers();
}

utils::concurrency::container<server_list> &get_favorite_servers() {
  return favorite_servers;
}

void add_recent_server(game::net::netadr_t addr) {
  recent_servers.access([&addr](std::vector<game::net::netadr_t> &servers) {
    for (std::vector<game::net::netadr_t>::iterator it = servers.begin();
         it != servers.end(); ++it) {
      if (network::are_addresses_equal(*it, addr)) {
        servers.erase(it);
        break;
      }
    }

    servers.insert(servers.begin(), addr);
    if (servers.size() > 50) {
      servers.resize(50);
    }
  });

  write_recent_servers();
}

void remove_recent_server(game::net::netadr_t addr) {
  recent_servers.access([&addr](std::vector<game::net::netadr_t> &servers) {
    for (std::vector<game::net::netadr_t>::iterator it = servers.begin();
         it != servers.end(); ++it) {
      if (network::are_addresses_equal(*it, addr)) {
        servers.erase(it);
        break;
      }
    }
  });

  write_recent_servers();
}

utils::concurrency::container<recent_list> &get_recent_servers() {
  return recent_servers;
}

struct component final : client_component {
  DEFINE_COMPONENT_NAME("server_list");

  void post_unpack() override {
    lua_server_info_to_table_hook.create(game::select(0x141F13590, 0x0),
                                         lua_server_info_to_table_stub);

    scheduler::once(
        [] {
          read_favorite_servers();
          read_recent_servers();
        },
        scheduler::pipeline::main);

    command::add("lan_add", [](const command::params &params) {
      if (params.size() > 1) {
        if (add_lan_server_from_string(params.get(1))) {
          toast::show("Server List",
                      utils::string::va("Added LAN server: %s", params.get(1)),
                      "t7_icon_connect_overlays");
        } else {
          toast::error("Server List", "Not an IP address on the local network");
        }
      }
    });
  }
};
} // namespace server_list

REGISTER_COMPONENT(server_list::component)
