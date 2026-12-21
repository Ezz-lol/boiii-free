#include <std_include.hpp>

#include "bdProfiles.hpp"

#include "component/profile_infos.hpp"

namespace demonware {
bdProfiles::bdProfiles() : service(8, "bdProfiles") {
  this->register_task(1, &bdProfiles::getPublicInfos);
  this->register_task(2, &bdProfiles::getPrivateInfo);
  this->register_task(3, &bdProfiles::setPublicInfo);
  this->register_task(4, &bdProfiles::setPrivateInfo);
  this->register_task(5, &bdProfiles::deleteProfile);
  this->register_task(6, &bdProfiles::setPrivateInfoByUserID);
  this->register_task(7, &bdProfiles::getPrivateInfoByUserID);
  this->register_task(8, &bdProfiles::setPublicInfoByUserID);
}

void bdProfiles::getPublicInfos(service_server *server,
                                byte_buffer *buffer) const {
  std::vector<std::pair<uint64_t, profile_infos::profile_info>> profile_infos{};
  std::vector<game::XUID> missing{};

  uint64_t entity_id = 0;
  while (buffer->read_uint64(&entity_id)) {
    std::optional<profile_infos::profile_info> profile =
        profile_infos::get_profile_info(entity_id);
    if (profile) {
      profile_infos.emplace_back(entity_id, std::move(*profile));
    } else {
      missing.push_back(entity_id);
    }
  }

  profile_infos::request_profile_infos(missing);

  service_reply reply = server->create_reply(
      this->task_id(), profile_infos.empty()
                           ? game::dw::bdLobbyErrorCode::NO_PROFILE_INFO_EXISTS
                           : game::dw::bdLobbyErrorCode::BD_NO_ERROR);

  for (std::pair<uint64_t, profile_infos::profile_info> &info : profile_infos) {
    std::unique_ptr<bdPublicProfileInfo> result =
        std::make_unique<bdPublicProfileInfo>();
    result->m_entityID = info.first;
    result->m_VERSION = info.second.version;
    result->m_ddl = std::move(info.second.ddl);

    reply.add(result);
  }

  reply.send();
}

void bdProfiles::setPublicInfo(service_server *server,
                               byte_buffer *buffer) const {
  profile_infos::profile_info info{};

  buffer->read_int32(&info.version);
  buffer->read_blob(&info.ddl);

  if (!profile_infos::update_profile_info(info)) {
    game::println("[DW][bdProfiles] Failed to save public profile to "
                  "'boiii_players/user/profile_info'");
    server
        ->create_reply(this->task_id(),
                       game::dw::bdLobbyErrorCode::HANDLE_TASK_FAILED)
        .send();
    return;
  }

  service_reply reply = server->create_reply(this->task_id());
  reply.send();
}

void bdProfiles::getPrivateInfo(service_server *server,
                                byte_buffer * /*buffer*/) const {
  // TODO:
  service_reply reply = server->create_reply(this->task_id());
  reply.send();
}

void bdProfiles::setPrivateInfo(service_server *server,
                                byte_buffer * /*buffer*/) const {
  // TODO:
  service_reply reply = server->create_reply(this->task_id());
  reply.send();
}

void bdProfiles::deleteProfile(service_server *server,
                               byte_buffer * /*buffer*/) const {
  // TODO:
  service_reply reply = server->create_reply(this->task_id());
  reply.send();
}

void bdProfiles::setPrivateInfoByUserID(service_server *server,
                                        byte_buffer * /*buffer*/) const {
  // TODO:
  service_reply reply = server->create_reply(this->task_id());
  reply.send();
}

void bdProfiles::getPrivateInfoByUserID(service_server *server,
                                        byte_buffer * /*buffer*/) const {
  // TODO:
  service_reply reply = server->create_reply(this->task_id());
  reply.send();
}

void bdProfiles::setPublicInfoByUserID(service_server *server,
                                       byte_buffer * /*buffer*/) const {
  // TODO:
  service_reply reply = server->create_reply(this->task_id());
  reply.send();
}
} // namespace demonware
