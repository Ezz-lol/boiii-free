#pragma once
#include <utils/info_string.hpp>

#include <game/game.hpp>

namespace party {

extern game::EngineDependentDvarMut cl_connected_to_dedi;

using query_callback =
    std::function<void(bool success, const game::net::netadr_t &host,
                       const utils::info_string &info, uint32_t ping)>;

// Connect directly without passing through the console/browser route hook.
void connect(const game::net::netadr_t &target);

// A failed Arena lobby join may resume the search. Probation is terminal.
void connect(const game::net::netadr_t &target, const utils::info_string &info,
             std::function<void()> retry);

void query_server(const game::net::netadr_t &host, query_callback callback);

game::net::netadr_t get_connected_server(
    game::LocalClientNum_t localClientNum = game::LOCAL_CLIENT_0);

bool is_host(const game::net::netadr_t &addr);

void join_session(const game::net::netadr_t &addr, const std::string &hostname,
                  uint64_t xuid, game::eModes mode);

uint16_t get_local_port();

std::string get_server_hostname();
int get_server_max_clients();
void clear_server_info();

game::net::netadr_t get_connect_host();
bool is_direct_connect();
void follow_arena_host(const game::net::netadr_t &addr);
bool is_arena_waiting_room(const game::net::netadr_t &addr);
bool in_arena_waiting_room_session();
bool is_dedi_server(const game::net::netadr_t &addr);
} // namespace party
