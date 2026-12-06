#include <std_include.hpp>

#include <loader/component_loader.hpp>

#include "auth.hpp"
#include "command.hpp"
#include "join_links.hpp"
#include "nat.hpp"
#include "network.hpp"
#include "party.hpp"
#include "scheduler.hpp"
#include "steam_proxy.hpp"

#include <game/utils.hpp>

#include <utils/string.hpp>

namespace join_links {
namespace {
constexpr std::string_view SECRET_PREFIX = "ezz:1:";
constexpr std::string_view STEAM_CONNECT_PREFIX = "+ezz_join ";
constexpr size_t MAX_SECRET_LENGTH = 127;

std::mutex state_mutex;
std::string current_secret;
int current_party_size = 1;
std::optional<std::string> pending_secret;
std::string published_connect;

struct parsed_secret {
  std::string token;
  game::net::netadr_t address{};
  uint64_t host{};
};

std::optional<parsed_secret> parse(std::string secret) {
  utils::string::trim(secret);
  if (secret.starts_with(STEAM_CONNECT_PREFIX))
    secret = secret.substr(STEAM_CONNECT_PREFIX.size());
  utils::string::trim(secret);

  parsed_secret result{};
  if (!secret.starts_with(SECRET_PREFIX)) {
    result.token = "-";
    result.address = network::address_from_string(secret);
    if (!network::is_connectable_address(result.address))
      return std::nullopt;
    return result;
  }

  const std::string body = secret.substr(SECRET_PREFIX.size());
  const size_t token_end = body.find(':');
  const size_t host_start = body.rfind(':');
  if (token_end == std::string::npos || host_start == std::string::npos ||
      host_start <= token_end)
    return std::nullopt;

  result.token = body.substr(0, token_end);
  const std::string address =
      body.substr(token_end + 1, host_start - token_end - 1);
  result.host = std::strtoull(body.c_str() + host_start + 1, nullptr, 10);
  result.address = network::address_from_string(address);
  if (result.token.empty() || !network::is_connectable_address(result.address))
    return std::nullopt;
  return result;
}

std::string build_secret(int *party_size) {
  *party_size = 1;
  if (!game::com::Com_IsInGame() && !game::com::Com_IsRunningUILevel())
    return {};

  const std::string token = nat::get_host_token();
  const std::string endpoint = nat::get_host_endpoint();
  std::string token_field;
  std::string address;

  if (!token.empty() && !endpoint.empty()) {
    token_field = token;
    address = endpoint;
    *party_size = static_cast<int>(nat::get_lobby_peers().size()) + 1;
  } else if (game::com::Com_IsInGame() &&
             !party::get_server_hostname().empty()) {
    const game::net::netadr_t server = party::get_connected_server();
    if (!network::is_connectable_address(server))
      return {};
    token_field = "-";
    address = network::address_to_string(server);
  } else {
    return {};
  }

  const std::string secret = std::string(SECRET_PREFIX) + token_field + ":" +
                             address + ":" + std::to_string(auth::get_guid());
  return secret.size() <= MAX_SECRET_LENGTH ? secret : std::string{};
}

void publish_steam(const std::string &secret) {
  const std::string connect = secret.empty()
                                  ? std::string{}
                                  : std::string(STEAM_CONNECT_PREFIX) + secret;
  if (connect == published_connect)
    return;
  published_connect = connect;
  steam_proxy::set_rich_presence("connect", connect);
}

bool ready_to_join() {
  static std::optional<std::chrono::steady_clock::time_point> ready_since;
  const bool ready =
      game::com::Com_IsRunningUILevel() || game::com::Com_IsInGame();
  if (!ready) {
    ready_since.reset();
    return false;
  }
  const auto now = std::chrono::steady_clock::now();
  if (!ready_since)
    ready_since = now;
  return now - *ready_since >= 3s;
}

void route(const std::string &secret) {
  const std::optional<parsed_secret> parsed = parse(secret);
  if (!parsed) {
    game::println("[Join] Invalid join link");
    return;
  }

  if (parsed->host && parsed->host == auth::get_guid())
    return;

  if (parsed->token == "-") {
    party::connect(parsed->address);
    return;
  }

  nat::begin_join(parsed->token, network::address_to_string(parsed->address),
                  parsed->host);
}

void frame() {
  int party_size = 1;
  const std::string secret = build_secret(&party_size);
  {
    std::scoped_lock lock(state_mutex);
    current_secret = secret;
    current_party_size = party_size;
  }

  publish_steam(secret);

  const std::string steam_invite = steam_proxy::get_pending_game_invite();
  if (!steam_invite.empty())
    queue(steam_invite);

  if (!ready_to_join())
    return;

  std::optional<std::string> next;
  {
    std::scoped_lock lock(state_mutex);
    next = std::move(pending_secret);
    pending_secret.reset();
  }
  if (next)
    route(*next);
}
} // namespace

std::string get_secret() {
  std::scoped_lock lock(state_mutex);
  return current_secret;
}

int get_party_size() {
  std::scoped_lock lock(state_mutex);
  return current_party_size;
}

void queue(const std::string &secret) {
  if (!parse(secret))
    return;
  std::scoped_lock lock(state_mutex);
  pending_secret = secret;
}

struct component final : client_component {
  DEFINE_COMPONENT_NAME("join_links");

  void post_unpack() override {
    command::add("ezz_join", [](const command::params &params) {
      if (params.size() < 2)
        return;
      queue(params.join(1));
    });

    char pending[256]{};
    if (GetEnvironmentVariableA("EZZ_PENDING_JOIN", pending, sizeof(pending)) >
        0) {
      SetEnvironmentVariableA("EZZ_PENDING_JOIN", nullptr);
      queue(pending);
    }

    scheduler::loop(frame, scheduler::pipeline::main, 1s);
  }
};
} // namespace join_links

REGISTER_COMPONENT(join_links::component)
