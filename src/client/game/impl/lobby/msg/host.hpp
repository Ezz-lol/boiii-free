#pragma once

#include "game/game.hpp"

namespace game {
namespace lobby {
namespace msg {
namespace host {

// Keep the stock agreement intact. Older leaders omit the Arena endpoint.
struct JoinAgreement : Msg_JoinAgreementRequest {
  uint32_t arenaIp{};
  uint16_t arenaPort{};

  bool package(LobbyMsg &message) {
    if (!Msg_JoinAgreementRequest::package(message)) {
      return false;
    }
    if (message.packageType == PackageType::WRITE
            ? !arenaPort
            : message.msg.readcount >= message.msg.cursize) {
      return true;
    }
    return message.package_uint("arenaip", &arenaIp) &&
           message.package_ushort("arenaport", &arenaPort);
  }
};

bool LobbyHostMsg_SendAgreementRequest_Impl(ControllerIndex_t controllerIndex,
                                            net::HostInfo *hostInfo,
                                            uint64_t reservationKey, int nonce,
                                            LobbyType srcLobbyType,
                                            LobbyType targetLobbyType,
                                            LobbyParams params);

} // namespace host
} // namespace msg
} // namespace lobby
} // namespace game
