#pragma once

#include <game/game.hpp>

namespace network {
typedef std::basic_string_view<uint8_t> data_view;
typedef std::function<void(const game::net::netadr_t &, const data_view &,
                           game::LocalClientNum_t)>
    callback;

void on(const std::string &command, const callback &callback);
void send(const game::net::netadr_t &address, const std::string &command,
          const std::string &data = {}, char separator = ' ');

// Sends to every PC on the local network. The only way to reach the broadcast
// address: every other send drops it, and it is never accepted as a sender
void send_broadcast(uint16_t port, const std::string &command,
                    const std::string &data = {});

void send_data(const game::net::netadr_t &address, const void *data,
               size_t length);
void send_data(const game::net::netadr_t &address, const std::string &data);

typedef std::function<void(game::net::netadr_t address)> resolvedAddrCallback_t;
game::net::netadr_t address_from_string(const std::string_view &address);
game::net::netadr_t address_from_ip(uint32_t ip, uint16_t port);

void address_from_string_async(std::string address, resolvedAddrCallback_t cb);

bool are_addresses_equal(const game::net::netadr_t &a,
                         const game::net::netadr_t &b);
bool is_ip_address(const game::net::netadr_t &addr);
// Whether this is an IP address on the local network or this PC
bool is_lan_address(const game::net::netadr_t &addr);
// Whether this is another PC on the local network that could be hosting
bool is_connectable_address(const game::net::netadr_t &addr);
std::string address_to_string(const game::net::netadr_t &addr);
uint16_t get_bound_port();
// The address and port of this PC that the peer reaches us at. Only asks
// Windows which network the peer is on, nothing is sent
std::optional<game::net::netadr_t>
get_local_address_for(const game::net::netadr_t &peer);
} // namespace network

namespace std {

template <> struct hash<game::net::netadr_t> {
  size_t operator()(const game::net::netadr_t &x) const noexcept {
    size_t result = hash<uint32_t>()(+x.type);

    if (x.ip_addr()) {
      result ^= hash<uint32_t>()(x.addr) ^ hash<uint16_t>()(x.port);
    }

    return result;
  }
};
} // namespace std
