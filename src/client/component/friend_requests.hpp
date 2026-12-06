#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace friend_requests {
struct request_entry {
  uint64_t id{};
  std::string name;
  int64_t time{};
};

struct friend_event {
  uint64_t event_id{};
  bool accepted{};
  uint64_t id{};
  std::string name;
};

struct snapshot {
  bool ok{};
  std::vector<request_entry> incoming;
  std::vector<request_entry> outgoing;
  std::vector<friend_event> events;
};

enum class presence_state {
  offline,
  online,
  joinable,
};

struct presence {
  uint64_t id{};
  presence_state state{};
  std::string secret;
};

using event_handler = std::function<void(const friend_event &)>;

snapshot sync(const std::string &own_name, const event_handler &apply);
std::string send_action(const std::string &action, uint64_t target,
                        const std::string &own_name);

struct profile {
  uint64_t id{};
  uint64_t steam_id{};
  bool online{};
  std::string name;
};

std::vector<presence> lookup_presence(const std::vector<uint64_t> &ids);
std::vector<profile> lookup_profiles(const std::vector<uint64_t> &ids);

void add_local_friend(uint64_t id, const std::string &name);
void remove_local_friend(uint64_t id);
} // namespace friend_requests
