#pragma once

#include <game/game.hpp>
#include <string>

namespace bots {
void on_bot_connected(game::ClientNum_t client_num);
void clear_remote_scoreboard();
void on_remote_client_xuid_changed(game::ClientNum_t client_num);
std::string get_scoreboard_name(game::ClientNum_t client_num);
std::string get_scoreboard_tag(game::ClientNum_t client_num);
} // namespace bots
