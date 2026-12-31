#pragma once

#include <game/game.hpp>
namespace auth {
extern game::EngineDependentDvar password;

game::XUID
get_guid(game::ControllerIndex_t controllerIndex = game::CONTROLLER_INDEX_0);
game::XUID get_guid(game::ClientNum_t client_num);
std::string get_client_version(game::ClientNum_t client_num);
game::XUID get_client_guid(
    game::ControllerIndex_t controllerIndex = game::CONTROLLER_INDEX_0);
void clear_stored_guids();

enum class cloud_identity {
  disabled,
  unavailable,
  no_steam,
  not_owned,
  empty,
  synced,
  different,
};

std::string get_public_key();
std::string sign_message(const std::string &message);
cloud_identity get_cloud_identity();
bool use_cloud_identity();
bool has_local_identity();
bool use_local_identity();
bool upload_identity_to_cloud();
void clear_stored_challenge();
bool send_fragmented_connect_packet(game::ControllerIndex_t controllerIndex,
                                    game::net::netsrc_t sock,
                                    const game::net::netadr_t *adr,
                                    const char *data, int length);
} // namespace auth
