#pragma once

#include <game/game.hpp>

#include <functional>
#include <string>
#include <vector>

namespace nat {
std::string joinable_lobby();
void join_match_lobby(const game::net::netadr_t &host,
                      std::function<void()> fallback);
bool is_lobby_peer(const game::net::netadr_t &address);
std::vector<game::net::netadr_t> get_lobby_peers();
bool has_party_lobby();
bool in_game_lobby_of(const game::net::netadr_t &host);
void join_server_lobby(const game::net::netadr_t &server);
void leave_server_lobby();
bool has_party_members();
void send_party_to_server(const game::net::netadr_t &server);
} // namespace nat
