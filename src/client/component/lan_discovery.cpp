#include <std_include.hpp>

#include "lan_discovery.hpp"
#include <loader/component_loader.hpp>

#include <game/utils.hpp>

#include "getinfo.hpp"
#include "nat.hpp"
#include "network.hpp"

#include <utils/concurrency.hpp>
#include <utils/cryptography.hpp>

namespace lan_discovery {
namespace {
// A host takes the first free one of these, see create_ip_socket
constexpr uint16_t FIRST_PORT = 27017;
constexpr uint16_t PORT_COUNT = 10;

struct scan_state {
  utils::lan_discovery::scan scan;
  server_callback callback;
};

utils::concurrency::container<scan_state> current_scan{};
utils::concurrency::container<utils::lan_discovery::request_gate> requests{};
game::EngineDependentDvarMut sv_lanDiscoverable;

bool has_joinable_game() {
  return (getinfo::is_host() && !game::com::Com_IsRunningUILevel()) ||
         !nat::joinable_lobby().empty();
}

// The broadcast also reaches the PC that sent it
bool is_own_scan(const std::string_view challenge) {
  return current_scan.access<bool>([challenge](const scan_state &state) {
    return state.scan.challenge() == challenge;
  });
}
} // namespace

bool should_answer(const game::net::netadr_t &sender,
                   const std::string_view challenge) {
  if (!network::is_ip_address(sender)) {
    return false;
  }

  // PCs that only sit in the menus stay silent
  const bool answer_scans =
      utils::lan_discovery::is_scan_challenge(challenge) &&
      sv_lanDiscoverable && sv_lanDiscoverable.get_bool() &&
      !is_own_scan(challenge) && has_joinable_game();

  return requests.access<bool>([&](utils::lan_discovery::request_gate &gate) {
    return gate.may_answer(ntohl(sender.addr), challenge, answer_scans,
                           std::chrono::steady_clock::now());
  });
}

bool begin_scan(server_callback callback) {
  return current_scan.access<bool>([&callback](scan_state &state) {
    if (!state.scan.begin(std::chrono::steady_clock::now(),
                          utils::cryptography::random::get_data)) {
      return false;
    }
    state.callback = std::move(callback);
    return true;
  });
}

void send_scan() {
  const std::string challenge = current_scan.access<std::string>(
      [](const scan_state &state) { return state.scan.challenge(); });
  for (uint16_t i = 0; i < PORT_COUNT; ++i) {
    network::send_broadcast(FIRST_PORT + i, "getInfo", challenge);
  }
}

bool handle_reply(const game::net::netadr_t &sender,
                  const std::string_view reply) {
  if (!utils::lan_discovery::is_scan_challenge(
          utils::lan_discovery::field(reply, "challenge"))) {
    return false;
  }
  if (!network::is_ip_address(sender)) {
    return true;
  }

  std::optional<utils::lan_discovery::server> server{};
  server_callback callback{};
  std::chrono::milliseconds ping{};
  current_scan.access([&](scan_state &state) {
    const auto now = std::chrono::steady_clock::now();
    server = state.scan.accept(ntohl(sender.addr), sender.port, reply, now);
    if (server) {
      callback = state.callback;
      ping = state.scan.elapsed(now);
    }
  });

  if (server && callback) {
    callback(network::address_from_ip(sender.addr, sender.port), *server,
             static_cast<uint32_t>(ping.count()));
  }
  return true;
}

struct component final : generic_component {
  DEFINE_COMPONENT_NAME("lan_discovery");

  void post_unpack() override {
    sv_lanDiscoverable = game::register_dvar_bool(
        "sv_lanDiscoverable", true, game::dvarFlags_e::ARCHIVE,
        "Whether games you host show up in the server browser of other PCs on "
        "the local network. They can still be joined by IP address when off");
  }
};
} // namespace lan_discovery

REGISTER_COMPONENT(lan_discovery::component)
