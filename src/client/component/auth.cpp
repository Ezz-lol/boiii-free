#include <std_include.hpp>

#include <loader/component_loader.hpp>

#include "auth.hpp"
#include "bots.hpp"
#include "command.hpp"
#include "network.hpp"
#include "party.hpp"
#include "profile_infos.hpp"
#include "scheduler.hpp"
#include "steam_account.hpp"
#include "weapon_kits.hpp"

#include <game/utils.hpp>

#include <utils/byte_buffer.hpp>
#include <utils/cryptography.hpp>
#include <utils/flags.hpp>
#include <utils/hook.hpp>
#include <utils/info_string.hpp>
#include <utils/io.hpp>
#include <utils/named_mutex.hpp>
#include <utils/properties.hpp>
#include <utils/smbios.hpp>
#include <utils/string.hpp>

#include <game/fragment_handler.hpp>

#include <version.hpp>
#include "../release_version.hpp"

namespace auth {
game::EngineDependentDvar password;
game::lobby::LobbyClientPool<game::XUID> client_xuids{};
std::mutex client_xuids_mutex;
std::unordered_map<game::XUID, std::string> client_versions;

std::optional<int32_t> try_parse_int(const std::string_view &str) {
  int32_t value = 0;

  const char *first = str.data();
  const char *last = str.data() + str.size();

  auto [ptr, ec] = std::from_chars(first, last, value);

  return ec == std::errc{} && ptr == last ? std::optional(value) : std::nullopt;
}

std::string get_hdd_serial() {
  DWORD serial{};
  if (GetVolumeInformationA("C:\\", nullptr, 0, &serial, nullptr, nullptr,
                            nullptr, 0) == 0) {
    return {};
  }

  return utils::string::va("%08X", serial);
}

std::string get_hw_profile_guid() {
  HW_PROFILE_INFO info{};
  if (GetCurrentHwProfileA(&info) == 0) {
    return {};
  }

  return info.szHwProfileGuid;
}

std::string get_machine_guid() {
  char guid[256]{};
  DWORD size = sizeof(guid);
  const LSTATUS result = RegGetValueA(
      HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Cryptography", "MachineGuid",
      RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, guid, &size);
  if (result != ERROR_SUCCESS || size <= 1) {
    return {};
  }

  return std::string{guid, size - 1};
}

std::string get_key_entropy(game::ControllerIndex_t controllerIndex) {
  std::string entropy = utils::smbios::get_uuid();

  entropy.append(utils::smbios::get_uuid());
  entropy.append(get_machine_guid());
  entropy.append(get_hw_profile_guid());
  entropy.append(get_hdd_serial());

  if (entropy.empty()) {
    entropy.resize(32);
    utils::cryptography::random::get_data(entropy.data(), entropy.size());
  } else {
    entropy.append(game::alias() ? "ezz-boiii-auth-alias-v2"
                                 : "ezz-boiii-auth-v2");
  }

  if (controllerIndex != game::ControllerIndex_t::CONTROLLER_INDEX_0) {
    uint32_t index_raw = static_cast<uint32_t>(controllerIndex);
    std::string index_str = utils::string::va("%X", index_raw);
    entropy.append(index_str);
  }

  return entropy;
}

static utils::named_mutex key_file_mutex{"ezz-boiii-auth-key-lock"};

std::filesystem::path key_file_path(game::ControllerIndex_t controllerIndex,
                                    bool isPublic = false) {
  std::string prefix = isPublic ? "ezz-public" : "ezz-private";
  if (game::alias()) {
    prefix += "-alias";
  }
  if (controllerIndex != game::CONTROLLER_INDEX_0) {
    prefix += "-" + std::to_string(static_cast<uint32_t>(controllerIndex));
  }
  std::string key_filename = prefix + ".key";
  return utils::properties::get_key_path() / key_filename;
}

bool load_key(const std::filesystem::path &key_path,
              utils::cryptography::ecc::key &key) {
  std::string data{};
  if (!utils::io::read_file(key_path, &data)) {
    return false;
  }

  key.deserialize(data);
  return key.is_valid();
}

bool write_key(const std::filesystem::path &key_path,
               const utils::cryptography::ecc::key &key) {
  std::filesystem::path temp_path = key_path;
  temp_path += ".new";

  const std::string serialized = key.serialize();
  if (serialized.empty() || !utils::io::write_file(temp_path, serialized)) {
    utils::io::remove_file(temp_path);
    return false;
  }

  utils::cryptography::ecc::key written_key{};
  if (!load_key(temp_path, written_key) ||
      written_key.get_hash() != key.get_hash()) {
    utils::io::remove_file(temp_path);
    return false;
  }

  if (MoveFileExW(temp_path.wstring().c_str(), key_path.wstring().c_str(),
                  MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) == 0) {
    utils::io::remove_file(temp_path);
    return false;
  }

  return true;
}

constexpr const char *CLOUD_KEY_NAME = "ezz_identity.key";

bool uses_cloud_identity(const game::ControllerIndex_t controllerIndex) {
  return controllerIndex == game::CONTROLLER_INDEX_0 && !game::alias() &&
         steam_account::is_enabled();
}

std::optional<utils::cryptography::ecc::key> read_cloud_key() {
  const std::optional<std::string> data =
      steam_account::cloud_read(CLOUD_KEY_NAME);
  if (!data)
    return std::nullopt;

  utils::cryptography::ecc::key key{};
  key.deserialize(*data);
  if (!key.is_valid())
    return std::nullopt;
  return key;
}

void upload_key_if_missing(const utils::cryptography::ecc::key &key) {
  static std::atomic_bool started{};
  if (started.exchange(true))
    return;

  std::thread([serialized = key.serialize()] {
    if (!steam_account::owns_game())
      return;
    if (!steam_account::cloud_read(CLOUD_KEY_NAME))
      steam_account::cloud_write(CLOUD_KEY_NAME, serialized);
  }).detach();
}

utils::cryptography::ecc::key
load_or_generate_key(game::ControllerIndex_t controllerIndex) {
  const std::unique_lock lock(key_file_mutex);
  const std::filesystem::path key_path = key_file_path(controllerIndex);
  std::filesystem::path backup_path = key_path;
  backup_path += ".bak";

  utils::cryptography::ecc::key key{};
  if (load_key(key_path, key)) {
    utils::cryptography::ecc::key backup_key{};
    if (!load_key(backup_path, backup_key) ||
        backup_key.get_hash() != key.get_hash()) {
      if (!write_key(backup_path, key)) {
        game::println("Failed to back up cryptographic key!");
      }
    }

    return key;
  }

  if (load_key(backup_path, key)) {
    game::println("Restoring cryptographic key from backup.");
    if (!write_key(key_path, key)) {
      game::println("Failed to restore cryptographic key!");
    }

    return key;
  }

  if (uses_cloud_identity(controllerIndex)) {
    if (const std::optional<utils::cryptography::ecc::key> cloud_key =
            read_cloud_key()) {
      game::println("Restoring cryptographic key from Steam Cloud.");
      if (!write_key(key_path, *cloud_key) ||
          !write_key(backup_path, *cloud_key)) {
        game::println("Failed to write cryptographic key!");
      }
      return *cloud_key;
    }
  }

  key = utils::cryptography::ecc::generate_key(
      512, get_key_entropy(controllerIndex));
  if (!key.is_valid()) {
    throw std::runtime_error("Failed to generate cryptographic key!");
  }

  if (!write_key(key_path, key)) {
    game::println("Failed to write cryptographic key!");
  } else if (!write_key(backup_path, key)) {
    game::println("Failed to back up cryptographic key!");
  }

  return key;
}

utils::cryptography::ecc::key
get_key_internal(game::ControllerIndex_t controllerIndex) {
  const utils::cryptography::ecc::key key =
      load_or_generate_key(controllerIndex);

  std::filesystem::path key_path = key_file_path(controllerIndex, true);
  if (!utils::io::write_file(key_path.generic_string(), key.get_public_key())) {
    game::println("Failed to write public key!");
  }

  return key;
}

utils::cryptography::ecc::key get_key(game::ControllerIndex_t controllerIndex) {
  utils::cryptography::ecc::key key = get_key_internal(controllerIndex);
  if (uses_cloud_identity(controllerIndex))
    upload_key_if_missing(key);
  return key;
}

inline constexpr size_t CHALLENGE_LENGTH = 32;
static std::mutex latest_challenge_mutex;
typedef array<uint8_t, CHALLENGE_LENGTH> challenge_t;
static challenge_t latest_challenge = {0};

void set_challenge(const game::net::netadr_t &target,
                   const network::data_view &data,
                   game::LocalClientNum_t client_num) {

  {
    std::scoped_lock lock(latest_challenge_mutex);

    // We probably do not need to bother zeroing the latest_challenge bytes
    // first, as if an incomplete challenge has been received, this will cause
    // an error either way, cleanly handling this exceptional case for us.
    memcpy(latest_challenge, data.data(),

           std::min<size_t>(std::size(latest_challenge), data.size()));
  }

  for (game::LocalClientNum_t local_client_idx = game::LOCAL_CLIENT_0;
       local_client_idx < game::LOCAL_CLIENT_COUNT; local_client_idx++) {

    if (game::com::Com_LocalClient_IsBeingUsed(local_client_idx)) {
      game::connstate_t *client_connection_state =
          &game::cg::clientUIActives->actives[local_client_idx].connectionState;
      if (*client_connection_state == game::connstate_t::CHALLENGING) {
        *client_connection_state = game::connstate_t::CONNECTING;
      }
    }
  }
}

std::string serialize_connect_data(game::ControllerIndex_t controllerIndex,
                                   const char *data, const int length) {

  std::string challenge;

  {
    std::scoped_lock lock(latest_challenge_mutex);
    challenge = std::string(
        const_cast<const char *>(reinterpret_cast<char *>(latest_challenge)),
        CHALLENGE_LENGTH);
  }

  utils::byte_buffer buffer{};
  buffer.write_string(get_key(controllerIndex).serialize(PK_PUBLIC));
  std::string signature = utils::cryptography::ecc::sign_message(
      get_key(controllerIndex), challenge);

  buffer.write_string(signature);

  profile_infos::get_profile_info()
      .value_or(profile_infos::profile_info{})
      .serialize(buffer);

  std::string connect_string(data);
  const size_t info_end = connect_string.rfind('"');
  if (info_end != std::string::npos && info_end > connect_string.find('"')) {
    connect_string.insert(info_end, "\\weaponkits\\1\\boiii_version\\" VERSION);
  }
  buffer.write_string(connect_string);

  return buffer.move_buffer();
}

bool send_fragmented_connect_packet(game::ControllerIndex_t controllerIndex,
                                    const game::net::netsrc_t sock,
                                    const game::net::netadr_t *adr,
                                    const char *data, const int length) {

  const std::string connect_data =
      serialize_connect_data(controllerIndex, data, length);
  game::fragment_handler::fragment_data(
      connect_data.data(), connect_data.size(),
      [&](const utils::byte_buffer &buffer) {
        utils::byte_buffer packet_buffer{};
        packet_buffer.write("connect ");
        packet_buffer.write(buffer);

        const std::string &fragment_packet = packet_buffer.get_buffer();

        game::net::NET_OutOfBandData(sock, adr, fragment_packet.data(),
                                     static_cast<int>(fragment_packet.size()));
      });
  return true;
}

void distribute_player_xuid(const game::net::netadr_t &target,
                            const game::ClientNum_t player_index,
                            const game::XUID xuid) {
  if (game::validate(player_index)) {
    utils::byte_buffer buffer{};
    buffer.write(player_index);
    buffer.write(xuid);

    const game::XUID local_xuid1 = get_guid(game::CONTROLLER_INDEX_0);
    const game::XUID local_xuid2 = get_guid(game::CONTROLLER_INDEX_1);

    game::foreach_connected_client(
        [&](const game::sv::client_s &client, const game::ClientNum_t index) {
          const game::XUID client_xuid = client.get_xuid();
          if (client_xuid != local_xuid1 && client_xuid != local_xuid2) {
            if (client.address.type != game::net::netadrtype_t::BOT) {
              network::send(client.address, "playerXuid", buffer.get_buffer());
            }

            if (index != player_index &&
                target.type != game::net::netadrtype_t::BOT) {
              utils::byte_buffer current_buffer{};
              current_buffer.write(static_cast<uint32_t>(index));
              current_buffer.write(client_xuid);

              network::send(target, "playerXuid", current_buffer.get_buffer());
            }
          }
        });
  }
}

// The game draws a bot's default emblem from its XUID and keeps it per XUID,
// and every bot that takes a slot gets that slot's XUID. Redraw it, or a bot
// can keep the unfinished emblem of the one that left and show it as loading.
void refresh_bot_emblem(const game::XUID xuid) {
  if ((xuid & 0xFFFFFFFFFFFFFF00) != 0xFFFFFFFFFFFFFF00) {
    return;
  }

  scheduler::once(
      [xuid] {
        const game::sys::ScopedCriticalSection lock(
            game::sys::CriticalSection::PCACHE,
            game::sys::ScopedCriticalSection::ScopedCriticalSectionType::
                NORMAL);
        game::pcache::PCache_InvalidatePlayerEmblem(
            game::CONTROLLER_INDEX_FIRST, xuid);
      },
      scheduler::pipeline::main);
}

game::ClientNum_t handle_new_player(const game::net::netadr_t &target) {
  const command::params_sv params{};

  if (params.size() > 1) {
    const utils::info_string info_string(params[1]);
    game::XUID xuid = strtoull(info_string.get("xuid").data(), nullptr, 16);

    game::ClientNum_t player_index = game::CLIENT_INDEX_COUNT;
    game::first_connected_client([&player_index, &target,
                                  &xuid](game::sv::client_s &client,
                                         const game::ClientNum_t index) {
      // SV_UserinfoChanged has already set a player's XUID from their
      // userinfo. Bots share one XUID, so only take a bot that has none yet
      const game::XUID client_xuid = client.get_xuid();
      if (network::are_addresses_equal(client.address, target) &&
          (client_xuid == 0 || (target.type != game::net::netadrtype_t::BOT &&
                                client_xuid == xuid))) {
        // Every bot connects with the same XUID. Clients read its low byte
        // as the bot's slot to pick its default emblem and calling card,
        // which the engine only adds in its session info
        if (client.address.type == game::net::netadrtype_t::BOT) {
          xuid |= static_cast<game::XUID>(index);
        }
        client.set_xuid(xuid);
        if (game::is_client()) {
          refresh_bot_emblem(xuid);
        }
        game::level::gentity_t *ent = client.get_gentity();
        if (game::valid_engine_ptr(ent) && ent->client) {
          ent->client->sess.cs.xuid = xuid;
        }
        player_index = index;
        return true;
      }
      return false;
    });

    distribute_player_xuid(target, player_index, xuid);
    return player_index;
  }
  return game::CLIENT_INDEX_COUNT;
}

inline bool is_invalid_char(const int c) {
  return c == '%' || c == '~' || c < 32 || c > 126;
}

static constexpr uint64_t CHALLENGE_EVICT_MS =
    std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::minutes(10))
        .count();
struct IssuedChallenge {
  uint64_t time;
  challenge_t challenge;
  bool initialized;

  [[nodiscard]] bool valid() const noexcept {
    if (initialized) {
      const uint64_t now_ms =
          std::chrono::duration_cast<std::chrono::milliseconds>(
              std::chrono::system_clock::now().time_since_epoch())
              .count();
      return now_ms - time < CHALLENGE_EVICT_MS;
    }
    return true;
  }

  [[nodiscard]] bool stale() const noexcept { return !valid(); }

  void refresh() noexcept {
    if (stale()) {
      utils::cryptography::random::get_data(reinterpret_cast<void *>(challenge),
                                            std::size(challenge));
      time = static_cast<uint64_t>(
          std::chrono::duration_cast<std::chrono::milliseconds>(
              std::chrono::system_clock::now().time_since_epoch())
              .count());
      initialized = true;
    }
  }

  static IssuedChallenge generate() noexcept {
    IssuedChallenge result;
    result.refresh();

    return result;
  }
};

typedef concurrent_hash_map<game::net::netadr_t, IssuedChallenge>
    challengeMap_t;
static challengeMap_t issued_challenges = {};

thread_local challenge_t challenge_buf = {0};
const challenge_t &get_challenge(const game::net::netadr_t &target) {
  while (issued_challenges.try_emplace_l(
      target, [](concurrent_hash_map<game::net::netadr_t,
                                     IssuedChallenge>::value_type &v) {
        v.second.refresh();
        memcpy(challenge_buf, &v.second.challenge, std::size(challenge_buf));
      })) {
  }
  return challenge_buf;
}

void send_challenge(const game::net::netadr_t &addr,
                    [[maybe_unused]] const network::data_view & /*unused*/,
                    [[maybe_unused]] game::LocalClientNum_t localClientNum) {

  constexpr char CHALLENGE_RESPONSE_COMMAND_PREFIX[] = {
      '\xFF', '\xFF', '\xFF', '\xFF', 'g', 'e', 't', 'C', 'h',
      'a',    'l',    'l',    'e',    'n', 'g', 'e', 'R', 'e',
      's',    'p',    'o',    'n',    's', 'e', ' '};
  constexpr size_t CHALLENGE_RESPONSE_BUF_LEN =
      std::size(CHALLENGE_RESPONSE_COMMAND_PREFIX) + sizeof(challenge_t);

  str<CHALLENGE_RESPONSE_BUF_LEN> challenge_response_buf;
  memcpy(challenge_response_buf, CHALLENGE_RESPONSE_COMMAND_PREFIX,
         std::size(CHALLENGE_RESPONSE_COMMAND_PREFIX));

  const challenge_t &challenge = get_challenge(addr);

#ifndef NDEBUG
  const std::string hex_challenge_resp = utils::string::hexdump(
      challenge_response_buf, std::size(challenge_response_buf));
  game::net::netadr_str_t addr_buf = {0};
  game::trace("[Auth][Challenge] sending challenge to {}: \"{}\"",
              addr.toString(addr_buf).buf, hex_challenge_resp.c_str());
#endif

  memcpy(&challenge_response_buf[std::size(CHALLENGE_RESPONSE_COMMAND_PREFIX)],
         challenge, std::size(challenge));

  network::send_data(addr, challenge_response_buf,
                     std::size(challenge_response_buf));
}

void evict_stale_challenges() {
  std::vector<game::net::netadr_t> evict_addresses;

  issued_challenges.for_each(
      [&evict_addresses](const challengeMap_t::value_type &v) {
        if (v.second.stale()) {
          evict_addresses.push_back(v.first);
        }
      });

  for (const game::net::netadr_t &addr : evict_addresses) {
    issued_challenges.erase_if(addr, [](const challengeMap_t::value_type &v) {
      // In case of modification in the interim
      return v.second.stale();
    });
  }
}

void dispatch_connect_packet(const game::net::netadr_t &target,
                             const std::string &data,
                             game::LocalClientNum_t client_num) {
  utils::byte_buffer buffer(data);

  utils::cryptography::ecc::key key{};
  std::string key_ser = buffer.read_string();
  std::string signature_serialized_str = buffer.read_string();
  key.deserialize(&key_ser);

  if (!utils::cryptography::ecc::verify_message<CHALLENGE_LENGTH>(
          key, get_challenge(target), signature_serialized_str)) {

    network::send(target, "error", "Bad signature");
    return;
  }

  const profile_infos::profile_info info(buffer);

  const std::string connect_data = buffer.read_string();
  const command::params_sv params(connect_data);

  if (params.size() < 2) {
    return;
  }

  const std::unique_lock<std::recursive_mutex> _ =
      profile_infos::acquire_profile_lock();

  const utils::info_string info_string(params[1]);
  const game::XUID xuid = strtoull(info_string.get("xuid").data(), nullptr, 16);
  if (xuid != key.get_hash()) {
    network::send(target, "error", "Bad XUID");
    return;
  }

  const std::string name = info_string.get("name");

  if (name.empty() || std::ranges::any_of(name, is_invalid_char)) {
    network::send(target, "error", "Bad name");
    return;
  }

  if (weapon_kits::full_in_game() && info_string.get("weaponkits") != "1") {
    network::send(target, "error",
                  "This game uses weapon kits. Update BOIII to join, or ask "
                  "the host to turn weapon kits off.",
                  '\n');
    return;
  }

  profile_infos::add_and_distribute_profile_info(target, xuid, info);

  client_versions[xuid] = info_string.get("boiii_version").substr(0, 32);
  game::sv::SV_DirectConnect(target);
  handle_new_player(target);
}

void handle_connect_packet_fragment(const game::net::netadr_t &target,
                                    const network::data_view &data,
                                    game::LocalClientNum_t client_num) {
  if (game::server_running()) {
    utils::byte_buffer buffer(data);

    std::string final_packet{};
    if (game::fragment_handler::handle(target, buffer, final_packet)) {
      scheduler::once(
          [t = target, p = std::move(final_packet), client_num = client_num] {
            dispatch_connect_packet(t, p, client_num);
          },
          scheduler::pipeline::server);
    }
  }
}

void handle_player_xuid_packet(const game::net::netadr_t &target,
                               const network::data_view &data,
                               game::LocalClientNum_t client_num) {
  if (!game::server_running() && party::is_host(target)) {
    utils::byte_buffer buffer(data);

    const game::ClientNum_t client_num = buffer.read<game::ClientNum_t>();
    const game::XUID xuid = buffer.read<game::XUID>();

    bool changed = false;
    {
      std::scoped_lock lock(client_xuids_mutex);
      if (game::validate(client_num)) {
        changed = client_xuids[client_num] != xuid;
        client_xuids[client_num] = xuid;
      }
    }

    if (changed)
      bots::on_remote_client_xuid_changed(client_num);
    refresh_bot_emblem(xuid);
  }
}

void direct_connect_bots_stub(const game::net::netadr_t address) {
  game::sv::SV_DirectConnect(address);
  bots::on_bot_connected(handle_new_player(address));
}

game::LocalClientPool<game::XUID> &client_guids() {
  static game::LocalClientPool<game::XUID> guids = {
      get_key(game::CONTROLLER_INDEX_0).get_hash(),
      get_key(game::CONTROLLER_INDEX_1).get_hash()};

  return guids;
}

alwaysinline const game::LocalClientPool<game::XUID> &server_guids() {
  static const game::XUID id =
      0x110000100000000 |
      (::utils::cryptography::random::get_integer() & ~0x80000000);
  static const game::LocalClientPool<game::XUID> guids = {id, id};

  return guids;
}

template <int32_t index> game::XUID extra_client_guid() {
  static const game::XUID guid =
      get_key(static_cast<game::ControllerIndex_t>(index)).get_hash();
  return guid;
}

game::XUID get_client_guid(game::ControllerIndex_t controllerIndex) {
  switch (controllerIndex) {
  case game::ControllerIndex_t::CONTROLLER_INDEX_2:
    return extra_client_guid<game::ControllerIndex_t::CONTROLLER_INDEX_2>();
  case game::ControllerIndex_t::CONTROLLER_INDEX_3:
    return extra_client_guid<game::ControllerIndex_t::CONTROLLER_INDEX_3>();
  default:
    return client_guids()[game::validate(controllerIndex)
                              ? controllerIndex
                              : game::CONTROLLER_INDEX_0];
  }
}

std::string get_public_key() {
  return get_key(game::CONTROLLER_INDEX_0).get_public_key();
}

std::string sign_message(const std::string &message) {
  return utils::cryptography::ecc::sign_message(
      get_key(game::CONTROLLER_INDEX_0), message);
}

cloud_identity get_cloud_identity() {
  if (!steam_account::is_enabled())
    return cloud_identity::disabled;
  if (game::alias())
    return cloud_identity::unavailable;
  if (!steam_account::is_available())
    return cloud_identity::no_steam;
  if (!steam_account::owns_game())
    return cloud_identity::not_owned;

  const std::optional<utils::cryptography::ecc::key> cloud_key =
      read_cloud_key();
  if (!cloud_key)
    return cloud_identity::empty;
  return cloud_key->get_hash() == get_client_guid() ? cloud_identity::synced
                                                    : cloud_identity::different;
}

bool use_cloud_identity() {
  if (game::alias())
    return false;

  const std::optional<utils::cryptography::ecc::key> cloud_key =
      read_cloud_key();
  if (!cloud_key)
    return false;

  {
    const std::unique_lock lock(key_file_mutex);
    const std::filesystem::path key_path =
        key_file_path(game::CONTROLLER_INDEX_0);
    std::filesystem::path backup_path = key_path;
    backup_path += ".bak";

    utils::cryptography::ecc::key current{};
    if (load_key(key_path, current) &&
        current.get_hash() != cloud_key->get_hash()) {
      std::filesystem::path saved_path = key_path;
      saved_path += ".local";
      if (!write_key(saved_path, current))
        return false;
    }

    if (!write_key(key_path, *cloud_key) || !write_key(backup_path, *cloud_key))
      return false;
  }

  client_guids()[game::CONTROLLER_INDEX_0] = cloud_key->get_hash();
  return true;
}

bool has_local_identity() {
  if (game::alias())
    return false;
  std::filesystem::path saved_path = key_file_path(game::CONTROLLER_INDEX_0);
  saved_path += ".local";
  utils::cryptography::ecc::key saved{};
  return load_key(saved_path, saved) && saved.get_hash() != get_client_guid();
}

bool use_local_identity() {
  if (game::alias())
    return false;

  utils::cryptography::ecc::key saved{};
  {
    const std::unique_lock lock(key_file_mutex);
    const std::filesystem::path key_path =
        key_file_path(game::CONTROLLER_INDEX_0);
    std::filesystem::path backup_path = key_path;
    backup_path += ".bak";
    std::filesystem::path saved_path = key_path;
    saved_path += ".local";
    if (!load_key(saved_path, saved) || !write_key(key_path, saved) ||
        !write_key(backup_path, saved))
      return false;
  }

  client_guids()[game::CONTROLLER_INDEX_0] = saved.get_hash();
  return true;
}

bool upload_identity_to_cloud() {
  if (game::alias() || !steam_account::owns_game())
    return false;
  return steam_account::cloud_write(
      CLOUD_KEY_NAME, get_key(game::CONTROLLER_INDEX_0).serialize());
}

game::XUID get_guid(game::ControllerIndex_t controllerIndex) {
  return game::is_client() ? get_client_guid(controllerIndex)
                           : server_guids()[game::CONTROLLER_INDEX_0];
}

game::XUID get_guid(const game::ClientNum_t client_num) {
  if (game::validate(client_num)) {
    if (game::server_running()) {
      game::XUID xuid = 0;

      if (game::access_connected_client(
              client_num, [&xuid](const game::sv::client_s &client) {
                xuid = client.get_xuid();
              })) {
        return xuid;
      }
    } else {
      std::scoped_lock lock(client_xuids_mutex);
      return client_xuids[client_num];
    }
  }

  return 0;
}

std::string get_client_version(const game::ClientNum_t client_num) {
  const auto it = client_versions.find(get_guid(client_num));
  return it != client_versions.end() ? it->second : std::string{};
}

void clear_stored_guids() {
  {
    std::scoped_lock lock(client_xuids_mutex);
    for (game::XUID &xuid : client_xuids) {
      xuid = 0;
    }
  }
  bots::clear_remote_scoreboard();
}

void clear_stored_challenge() {
  std::scoped_lock lock(latest_challenge_mutex);
  if (game::cg::clientUIActives->actives[0].connectionState !=
      game::connstate_t::CHALLENGING) {
    memset(latest_challenge, 0, CHALLENGE_LENGTH);
  }
}

utils::hook::detour LiveUser_UserGetXuid_hook;
bool LiveUser_UserGetXuid_stub(int64_t controllerIndex, game::XUID *xuid) {
  *xuid = get_guid(static_cast<game::ControllerIndex_t>(controllerIndex));
  return true;
}

utils::hook::detour CL_DisconnectPacket_hook;
void CL_DisconnectPacket_ClearStoredChallenge(
    game::LocalClientNum_t localClientNum, game::net::netadr_t *from,
    const char *reason) {
  if (localClientNum == game::LOCAL_CLIENT_0) {
    clear_stored_challenge();
  }
  CL_DisconnectPacket_hook.invoke(localClientNum, from, reason);
}
utils::hook::detour CL_Disconnect_hook;
void CL_Disconnect_ClearStoredChallenge(game::LocalClientNum_t localClientNum,
                                        bool deactivateClient) {
  if (localClientNum == game::LOCAL_CLIENT_0) {
    clear_stored_challenge();
  }
  CL_Disconnect_hook.invoke(localClientNum, deactivateClient);
}

utils::hook::detour LiveUser_GetXuid_hook;

struct component final : generic_component {
  DEFINE_COMPONENT_NAME("auth");

  void post_unpack() override {
    scheduler::loop(evict_stale_challenges, scheduler::pipeline::async, 5min);

    // Skip connect handler
    utils::hook::set<uint8_t>(game::select(0x1421F73CA, 0x14053714A), 0xEB);
    network::on("connect", handle_connect_packet_fragment);
    network::on("playerXuid", handle_player_xuid_packet);
    network::on("getChallengeResponse", set_challenge);
    network::on("getchallenge", send_challenge);

    // Intercept SV_DirectConnect in SV_AddTestClient
    utils::hook::call(game::select(0x1421EC58C, 0x14052E582),
                      direct_connect_bots_stub);

    scheduler::once(
        [] {
          password = game::register_dvar_string(
              "password", "", game::dvarFlags_e::USERINFO, "password");
          game::register_dvar_string("boiii_version", VERSION,
                                     game::dvarFlags_e::ROM, "BOIII version");
        },
        scheduler::pipeline::main);

    // Patch steam id bit check
    std::vector<std::pair<uintptr_t, uintptr_t>> patches{};
    const auto p = [&patches](const uintptr_t a, const uintptr_t b) {
      patches.emplace_back(a, b);
    };

    if (game::is_server()) {
      p(0x1404747C6_g, 0x140474806_g);
      p(0x140474A24_g, 0x140474A68_g);
      p(0x140474A85_g, 0x140474AC6_g);
      p(0x140457ED0_g, 0x140457F26_g);
      p(0x140473DD8_g, 0x140473E19_g);
      p(0x1404743D5_g, 0x140474423_g);
      p(0x1404744FD_g, 0x140474553_g);
      p(0x14047462D_g, 0x140474677_g);
      p(0x140475057_g, 0x14047509F_g); // ?
      p(0x140475672_g, 0x1404756B5_g);
      p(0x140477322_g, 0x140477365_g); // ?

      // Dedicated servers leave this name empty, so every server hashed it
      // into the same XUID and lobby joins collided when switching servers
      utils::string::copy(*game::live::user::s_serverXuidName,
                          utils::string::va("%llX", get_guid()));
    } else {
      p(game::live::metplayer::LiveMetPlayer_AddRecent.offset(0xFD),
        game::live::metplayer::LiveMetPlayer_AddRecent.offset(0x14B));
      p(game::live::steam::lobby::LiveSteam_Lobby_RequestJoin.offset(0x16),
        game::live::steam::lobby::LiveSteam_Lobby_RequestJoin.offset(0x56));
      p(game::live::steam::lobby::LiveSteamLobby_Pump.offset(0x7D),
        game::live::steam::lobby::LiveSteamLobby_Pump.offset(0xC2));
      p(game::live::steam::lobby::LiveSteamLobby_GameLobbyJoinRequested_Handle
            .offset(0x85),
        game::live::steam::lobby::LiveSteamLobby_GameLobbyJoinRequested_Handle
            .offset(0xC6));
      // XUID_Valid
      p(game::XUID_Valid.offset(0x0), game::XUID_Valid.offset(0x56));
      p(game::live::steam::friends::LiveSteam_Friend_AddByID.offset(0x28),
        game::live::steam::friends::LiveSteam_Friend_AddByID.offset(0x69));
      p(game::live::steam::friends::overlay::
            LiveSteam_Friend_Overlay_ShowFriendByID.offset(0x28),
        game::live::steam::friends::overlay::
            LiveSteam_Friend_Overlay_ShowFriendByID.offset(0x69));
      p(game::live::steam::lobby::LiveSteamLobby_GetLobbyData_WithCallback
            .offset(0x65),
        game::live::steam::lobby::LiveSteamLobby_GetLobbyData_WithCallback
            .offset(0xB3));
      p(game::live::steam::lobby::
            LiveSteamLobby_GetLobbyDataByIndex_WithCallback.offset(0x6D),
        game::live::steam::lobby::
            LiveSteamLobby_GetLobbyDataByIndex_WithCallback.offset(0xC3));
      p(game::live::steam::lobby::LiveSteamLobby_GetLobbyDataCount_WithCallback
            .offset(0x5D),
        game::live::steam::lobby::LiveSteamLobby_GetLobbyDataCount_WithCallback
            .offset(0xA7));

      p(game::live::steam::auth::LiveSteamAuth_Pump.offset(0x2A),
        game::live::steam::auth::LiveSteamAuth_Pump.offset(0x3A));
      p(game::live::steam::auth::LiveSteamAuth_Pump.offset(0x41),
        game::live::steam::auth::LiveSteamAuth_Pump.offset(0x73));

      p(game::live::steam::lobby::LiveSteamLobby_GetAndValidateID.offset(0x27),
        game::live::steam::lobby::LiveSteamLobby_GetAndValidateID.offset(0x37));
      p(game::live::steam::lobby::LiveSteamLobby_GetAndValidateID.offset(0x3E),
        game::live::steam::lobby::LiveSteamLobby_GetAndValidateID.offset(0x6F));

      p(game::live::steam::server::LiveSteamServer_GetAuthDataById.offset(0x37),
        game::live::steam::server::LiveSteamServer_GetAuthDataById.offset(
            0x7F));
      p(game::live::steam::server::LiveSteamServer_EndAllClientAuthSessions
            .offset(0x42),
        game::live::steam::server::LiveSteamServer_EndAllClientAuthSessions
            .offset(0x85));
      p(game::live::steam::server::
            LiveSteamServer_SteamServersDisconnected_Handle.offset(0x42),
        game::live::steam::server::
            LiveSteamServer_SteamServersDisconnected_Handle.offset(0x85));

      LiveUser_UserGetXuid_hook.create(
          game::live::user::LiveUser_UserGetXuid.get(),
          LiveUser_UserGetXuid_stub);
      LiveUser_GetXuid_hook.create(game::live::user::LiveUser_GetXuid.get(),
                                   get_guid);
      CL_DisconnectPacket_hook.create(game::cl::CL_DisconnectPacket.get(),
                                      CL_DisconnectPacket_ClearStoredChallenge);
      CL_Disconnect_hook.create(game::cl::CL_Disconnect.get(),
                                CL_Disconnect_ClearStoredChallenge);
    }

    for (const std::pair<uintptr_t, uintptr_t> &patch : patches) {
      utils::hook::jump(patch.first, patch.second);
    }

    command::add("localXuid", [](const command::params &params) {
      game::ControllerIndex_t controller_index =
          game::ControllerIndex_t::CONTROLLER_INDEX_0;
      if (params.size() > 1) {
        const std::optional<int32_t> parse_result = try_parse_int(params[1]);
        if (parse_result.has_value()) {
          const game::ControllerIndex_t parsed =
              static_cast<game::ControllerIndex_t>(parse_result.value());
          if (game::validate(parsed)) {
            controller_index = parsed;
          }
        }
      }

      game::com::Com_Printf(game::consoleChannel_e::CHANNEL_DONT_FILTER,
                            game::consoleLabel_e::DEFAULT, "%016X\n",
                            get_guid(controller_index));
    });

    command::add("lobbyXuids", []() {
      for (game::ClientNum_t i = game::ClientNum_t::CLIENT_INDEX_FIRST;
           i < game::CLIENT_INDEX_COUNT; ++i) {
        const game::XUID xuid = get_guid(i);
        if (xuid != 0) {
          game::com::Com_Printf(game::consoleChannel_e::CHANNEL_DONT_FILTER,
                                game::consoleLabel_e::DEFAULT, "%llu. %016X\n",
                                i, xuid);
        }
      }
    });
  }
};
} // namespace auth

REGISTER_COMPONENT(auth::component)
