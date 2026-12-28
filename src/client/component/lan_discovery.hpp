#pragma once

#include <game/game.hpp>

#include <utils/lan_discovery.hpp>

#include <functional>
#include <string_view>

// Finds games on the local network, and lets others find this PC's. Anyone on
// the network can answer or listen, so what it finds is untrusted
namespace lan_discovery {
typedef std::function<void(const game::net::netadr_t &host,
                           const utils::lan_discovery::server &server,
                           uint32_t ping)>
    server_callback;

// Whether this PC should answer a getInfo request
bool should_answer(const game::net::netadr_t &sender,
                   std::string_view challenge);

// Prepares a scan, or returns false if the last one was too recent. Replies
// only arrive after send_scan
bool begin_scan(server_callback callback);
void send_scan();

// Returns whether an infoResponse answers a scan, and passes the server on if
// the reply counts
bool handle_reply(const game::net::netadr_t &sender, std::string_view reply);
} // namespace lan_discovery
