#include <std_include.hpp>

#include <loader/component_loader.hpp>

#include "nat.hpp"
#include "network.hpp"
#include "party.hpp"
#include "profile_infos.hpp"
#include "scheduler.hpp"

#include <utils/concurrency.hpp>
#include <utils/hook.hpp>
#include <utils/properties.hpp>

#include <steam/steam.hpp>
#include <utils/io.hpp>

#include <game/fragment_handler.hpp>
#include <game/utils.hpp>

namespace profile_infos {
namespace {
using profile_map = std::unordered_map<game::XUID, profile_info>;
utils::concurrency::container<profile_map, std::recursive_mutex>
    profile_mapping{};

std::optional<profile_info> load_profile_info() {
  std::string data{};
  if (!utils::io::read_file("boiii_players/user/profile_info", &data)) {
    return {};
  }

  profile_info info{};
  constexpr size_t version_size = sizeof(info.version);

  if (data.size() < sizeof(version_size)) {
    return {};
  }

  memcpy(&info.version, data.data(), version_size);
  info.ddl.assign(data.begin() + version_size, data.end());

  return {std::move(info)};
}

void send_profile_info(const game::net::netadr_t &address,
                       const std::string &data) {
  game::fragment_handler::fragment_data(
      data.data(), data.size(), [&address](const utils::byte_buffer &buffer) {
        network::send(address, "profileInfo", buffer.get_buffer());
      });
}

void distribute_profile_info(const game::XUID xuid, const profile_info &info) {
  if (xuid == steam::SteamUser()->GetSteamID().bits) {
    return;
  }

  utils::byte_buffer buffer{};
  buffer.write(xuid);
  info.serialize(buffer);

  const std::string data = buffer.move_buffer();

  game::foreach_connected_client([&](const game::sv::client_s &client) {
    send_profile_info(client.address, data);
  });
}

typedef std::unordered_set<game::XUID> xuidSet_t;

xuidSet_t get_connected_client_xuids() {
  xuidSet_t connected_clients{};
  connected_clients.reserve(game::get_max_client_count());

  game::foreach_connected_client([&](const game::sv::client_s &client) {
    connected_clients.emplace(client.get_xuid());
  });

  return connected_clients;
}

void clean_cached_profile_infos() {
  if (!game::server_running()) {
    return;
  }

  profile_mapping.access([](profile_map &profiles) {
    const xuidSet_t xuids = get_connected_client_xuids();

    for (profile_map::iterator i = profiles.begin(); i != profiles.end();) {
      if (xuids.contains(i->first)) {
        ++i;
      } else {
#ifndef NDEBUG
        game::trace("[profile_info] Erasing profile info: %llX\n", i->first);
#endif

        i = profiles.erase(i);
      }
    }
  });
}

// The game asks for a player's profile once and keeps a miss until it's 15
// minutes old, showing their emblem as loading all match. Like the game does
// when a lobby member's profile changes, have it fetched again now.
void refresh_cached_profile(const game::XUID xuid) {
  scheduler::once(
      [xuid] {
        using namespace game::live::pcache;

        const game::sys::ScopedCriticalSection lock(
            game::sys::CriticalSection::PCACHE,
            game::sys::ScopedCriticalSection::ScopedCriticalSectionType::
                NORMAL);

        PCacheComponent *profile = game::pcache::PCache_GetComponent(
            game::CONTROLLER_INDEX_FIRST, xuid,
            pcacheComponent_t::PUBLIC_PROFILE);
        if (profile) {
          profile->state |= PCacheComponentState::STATE_STALE;
        }
        game::pcache::PCache_InvalidatePlayerEmblem(
            game::CONTROLLER_INDEX_FIRST, xuid);
      },
      scheduler::pipeline::main);
}

// A profile can arrive while the game's own request for it is still out. That
// request's miss then lands after our refresh and the emblem stays loading, so
// fetch again any player the game has no data for whose profile we now have.
void refresh_missed_profiles() {
  scheduler::once(
      [] {
        std::vector<game::XUID> xuids{};
        profile_mapping.access([&xuids](const profile_map &profiles) {
          for (const auto &[xuid, _] : profiles) {
            xuids.push_back(xuid);
          }
        });

        using namespace game::live::pcache;

        const game::sys::ScopedCriticalSection lock(
            game::sys::CriticalSection::PCACHE,
            game::sys::ScopedCriticalSection::ScopedCriticalSectionType::
                NORMAL);

        for (const game::XUID xuid : xuids) {
          PCacheComponent *profile = game::pcache::PCache_GetComponent(
              game::CONTROLLER_INDEX_FIRST, xuid,
              pcacheComponent_t::PUBLIC_PROFILE);
          // The game never clears NO_DATA, even after a later fetch finds the
          // profile, so leaving it would refetch them after every fetch
          if (profile &&
              +(profile->state & PCacheComponentState::STATE_NO_DATA) &&
              !+(profile->state & PCacheComponentState::STATE_STALE)) {
            profile->state =
                (profile->state & ~PCacheComponentState::STATE_NO_DATA) |
                PCacheComponentState::STATE_STALE;
            game::pcache::PCache_InvalidatePlayerEmblem(
                game::CONTROLLER_INDEX_FIRST, xuid);
          }
        }
      },
      scheduler::pipeline::main);
}

utils::hook::detour PCache_GetPublicProfilesSuccess_hook;
bool PCache_GetPublicProfilesSuccess_RefreshMissing(
    game::dw::TaskRecord *task) {
  const bool result = PCache_GetPublicProfilesSuccess_hook.invoke<bool>(task);
  refresh_missed_profiles();
  return result;
}

utils::hook::detour PCache_GetPublicProfilesFailure_hook;
bool PCache_GetPublicProfilesFailure_RefreshMissing(
    game::dw::TaskRecord *task) {
  const bool result = PCache_GetPublicProfilesFailure_hook.invoke<bool>(task);
  refresh_missed_profiles();
  return result;
}

// In a match the game only fetches public profiles while a menu locks input, so
// a player who joins mid-match would have no emblem or calling card until the
// map changed
utils::hook::detour PCache_Update_hook;
void PCache_Update_AlwaysInMatch(const game::ControllerIndex_t controllerIndex,
                                 [[maybe_unused]] const bool inMatch) {
  PCache_Update_hook.invoke<void>(controllerIndex, false);
}

bool is_connected_client(const game::net::netadr_t &address) {
  bool connected = false;
  game::foreach_connected_client([&](const game::sv::client_s &client) {
    connected |= client.address == address;
  });
  return connected;
}
} // namespace

profile_info::profile_info(utils::byte_buffer &buffer)
    : version(buffer.read<int32_t>()), ddl(buffer.read_string()) {}

void profile_info::serialize(utils::byte_buffer &buffer) const {
  buffer.write(this->version);
  buffer.write_string(this->ddl);
}

void add_profile_info(const game::XUID xuid, const profile_info &info) {
  if (xuid == steam::SteamUser()->GetSteamID().bits) {
    return;
  }

#ifndef NDEBUG
  game::trace("[profile_info] Adding profile info: {:X}", xuid);
#endif

  profile_mapping.access([&](profile_map &profiles) { profiles[xuid] = info; });

  if (game::is_client()) {
    refresh_cached_profile(xuid);
  }
}

void request_profile_infos(std::vector<game::XUID> &xuids) {
  const game::XUID own_xuid = steam::SteamUser()->GetSteamID().bits;
  std::erase(xuids, own_xuid);
  if (!xuids.empty() && game::is_client()) {
    // Each profile is sent once when its player joins, so one lost on the way
    // never arrives. Ask the server again for the ones the game is missing.
    scheduler::once(
        [xuids = std::move(xuids)] {
          const game::net::netadr_t server = party::get_connected_server();
          if (game::server_running() || !network::is_ip_address(server)) {
            return;
          }

          utils::byte_buffer buffer{};
          buffer.write_vector(xuids);
          network::send(server, "profileInfoRequest", buffer.get_buffer());
        },
        scheduler::pipeline::main);
  }
}

void distribute_profile_info_to_user(const game::net::netadr_t &addr,
                                     const game::XUID xuid,
                                     const profile_info &info) {
  utils::byte_buffer buffer{};
  buffer.write(xuid);
  info.serialize(buffer);

  send_profile_info(addr, buffer.get_buffer());
}

void distribute_profile_infos_to_user(const game::net::netadr_t &addr) {
  profile_mapping.access([&](const profile_map &profiles) {
    for (const profile_map::value_type &entry : profiles) {
      distribute_profile_info_to_user(addr, entry.first, entry.second);
    }
  });

  if (!game::is_server()) {
    const std::optional<profile_info> info = get_profile_info();
    if (info) {
      distribute_profile_info_to_user(
          addr, steam::SteamUser()->GetSteamID().bits, *info);
    }
  }
}

void add_and_distribute_profile_info(const game::net::netadr_t &addr,
                                     const game::XUID xuid,
                                     const profile_info &info) {
  distribute_profile_infos_to_user(addr);

  add_profile_info(xuid, info);
  distribute_profile_info(xuid, info);
}

void clear_profile_infos() {
  profile_mapping.access([&](profile_map &profiles) { profiles = {}; });
}

std::unique_lock<std::recursive_mutex> acquire_profile_lock() {
  return profile_mapping.acquire_lock();
}

std::optional<profile_info> get_profile_info() { return load_profile_info(); }

std::optional<profile_info> get_profile_info(const game::XUID xuid) {
  if (xuid == steam::SteamUser()->GetSteamID().bits) {
    return get_profile_info();
  }

  return profile_mapping.access<std::optional<profile_info>>(
      [xuid](const profile_map &profiles) {
        std::optional<profile_info> result{};

        const profile_map::const_iterator profile_entry = profiles.find(xuid);
        if (profile_entry != profiles.end()) {
          result = profile_entry->second;

#ifndef NDEBUG
          game::trace("[profile_info] Requesting profile info: %llX - good\n",
                      xuid);
#endif
        }
#ifndef NDEBUG
        else {
          game::trace("[profile_info] Requesting profile info: %llX - bad\n",
                      xuid);
        }
#endif

        return result;
      });
}

bool update_profile_info(const profile_info &info) {
  std::string data{};
  data.reserve(4 + info.ddl.size());

  data.append(reinterpret_cast<const char *>(&info.version),
              sizeof(info.version));
  data.append(info.ddl);

  return utils::io::write_file("boiii_players/user/profile_info", data);
}

struct component final : generic_component {
  DEFINE_COMPONENT_NAME("profile_infos");

  void post_unpack() override {
    scheduler::loop(clean_cached_profile_infos, scheduler::pipeline::main, 5s);

    if (game::is_client()) {
      PCache_GetPublicProfilesSuccess_hook.create(
          game::pcache::PCache_GetPublicProfilesSuccess.get(),
          PCache_GetPublicProfilesSuccess_RefreshMissing);
      PCache_GetPublicProfilesFailure_hook.create(
          game::pcache::PCache_GetPublicProfilesFailure.get(),
          PCache_GetPublicProfilesFailure_RefreshMissing);
      PCache_Update_hook.create(game::pcache::PCache_Update.get(),
                                PCache_Update_AlwaysInMatch);
    }

    network::on("profileInfoRequest", [](const game::net::netadr_t &address,
                                         const network::data_view &data,
                                         game::LocalClientNum_t) {
      if (!game::server_running() || !is_connected_client(address)) {
        return;
      }

      utils::byte_buffer buffer(data);
      const std::vector<game::XUID> xuids = buffer.read_vector<game::XUID>();
      if (xuids.size() > static_cast<size_t>(game::get_max_client_count())) {
        return;
      }

      for (const game::XUID xuid : xuids) {
        const std::optional<profile_info> info = get_profile_info(xuid);
        if (info) {
          distribute_profile_info_to_user(address, xuid, *info);
        }
      }
    });

    if (game::is_client()) {
      network::on("profileInfo", [](const game::net::netadr_t &server,
                                    const network::data_view &data,
                                    game::LocalClientNum_t clientNum) {
        const bool from_lobby_peer = nat::is_lobby_peer(server);
        if (!from_lobby_peer && !party::is_host(server)) {
          return;
        }

        utils::byte_buffer buffer(data);

        std::string final_packet{};
        if (game::fragment_handler::handle(server, buffer, final_packet)) {
          buffer = utils::byte_buffer(final_packet);
          const game::XUID xuid = buffer.read<game::XUID>();
          const profile_info info(buffer);

          add_profile_info(xuid, info);
          if (from_lobby_peer) {
            for (const game::net::netadr_t &peer : nat::get_lobby_peers()) {
              if (!network::are_addresses_equal(peer, server)) {
                distribute_profile_info_to_user(peer, xuid, info);
              }
            }
          }
        }
      });
    }
  }
};
} // namespace profile_infos

REGISTER_COMPONENT(profile_infos::component)
