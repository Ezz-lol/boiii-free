#include <std_include.hpp>

#include <game/utils.hpp>

#include "auth.hpp"
#include "bots.hpp"
#include "network.hpp"
#include "party.hpp"
#include "sv.hpp"

#include <component/command.hpp>
#include <component/getinfo.hpp>
#include <component/scheduler.hpp>
#include <loader/component_loader.hpp>

#include <utils/byte_buffer.hpp>
#include <utils/hook.hpp>
#include <utils/io.hpp>
#include <utils/nt.hpp>
#include <utils/string.hpp>

#include <str.hpp>

namespace bots {
namespace {
constexpr const char BOT_CONNECT_PACKET_INFOSTRING_FMT[] =
    "connect "
    "\"\\invited\\1\\cg_predictItems\\1"
    "\\cl_anonymous\\0\\color\\4\\head\\default"
    "\\model\\multi\\snaps\\20\\rate\\5000\\name\\%s"
    "\\clanAbbrev\\%s\\xuid\\%s\\xnaddr\\%s\\natType\\2\\protocol"
    "\\%d\\netfieldchk\\%d\\sessionmode\\%s\\qport\\%d\"";
constexpr char DEFAULT_BOT_CLAN_ABBREV[] = "3arc";

// Only the plain identity is passed through the engine's connect packet.
// Keep the full display strings outside the engine's fixed-size buffers.
constexpr size_t MAX_VISIBLE_BOT_NAME = sizeof(game::playerName_t) - 1;
constexpr size_t MAX_VISIBLE_BOT_TAG = 16;
constexpr size_t ENGINE_BOT_TAG_LENGTH = 4;

struct BotName {
  game::playerName_t name{};
  game::clanAbbrev_t clan_abbrev{};
  std::string display_name{};
  std::string display_tag{};
};

struct ColorText {
  std::string plain;
  std::string display;
};

ColorText parse_color_text(std::string_view input, size_t max_visible) {
  ColorText result;
  char pending_color = '\0';
  char active_color = '\0';
  for (size_t i = 0; i < input.size() && result.plain.size() < max_visible;
       ++i) {
    const char c = input[i];
    if ((c == '^' || c == '`') && i + 1 < input.size() && input[i + 1] >= '0' &&
        input[i + 1] <= '9') {
      pending_color = input[++i];
      continue;
    }
    if (pending_color && pending_color != active_color) {
      result.display += '^';
      result.display += pending_color;
      active_color = pending_color;
    }
    pending_color = '\0';
    result.plain += c;
    result.display += c;
  }
  return result;
}

// The engine's userinfo uses backslashes and quotes as delimiters; the UI
// also reserves the pipe. Reject control characters and these delimiters.
bool valid_identity_text(const std::string &text) {
  return std::ranges::none_of(text, [](unsigned char c) {
    return c < 32 || c == 127 || c == '\\' || c == '"' || c == '|' || c == ';';
  });
}

// Full display strings belong to the scoreboard, not CL_GetClientName or
// the server's ordinary name overrides. Keep server and remote state separate.
constexpr char SCOREBOARD_PACKET[] = "botscoreboard";
constexpr size_t MAX_DISPLAY_NAME = 3 * MAX_VISIBLE_BOT_NAME + 2;
constexpr size_t MAX_DISPLAY_TAG = 3 * MAX_VISIBLE_BOT_TAG;

struct ScoreboardIdentity {
  std::string name;
  std::string tag;
  bool operator==(const ScoreboardIdentity &) const = default;
};

using ScoreboardIdentities =
    std::array<ScoreboardIdentity, game::CLIENT_INDEX_COUNT>;
std::mutex scoreboard_mutex;
ScoreboardIdentities server_identities{};
ScoreboardIdentities remote_identities{};

bool store_identity(ScoreboardIdentities &identities,
                    game::ClientNum_t client_num,
                    const ScoreboardIdentity &identity) {
  if (!game::validate(client_num))
    return false;
  std::scoped_lock lock(scoreboard_mutex);
  auto &entry = identities[static_cast<size_t>(client_num)];
  if (entry == identity)
    return false;
  entry = identity;
  return true;
}

void notify_scoreboard() {
  if (!game::is_client())
    return;
  for (const auto delay : {0ms, 500ms}) {
    scheduler::once(
        [] {
          if (const auto global = game::ui::UI_Model_GetGlobalModel()) {
            if (const auto model = game::ui::UI_Model_CreateModelFromPath(
                    global, "boiiiNames.update"))
              game::ui::UI_Model_ForceNotify(model);
          }
        },
        scheduler::pipeline::main, delay);
  }
}

bool can_sync(const game::net::netadr_t &address) {
  return address.type != game::net::netadrtype_t::BAD &&
         address.type != game::net::netadrtype_t::BOT;
}

void send_identity(const game::net::netadr_t &target,
                   game::ClientNum_t client_num,
                   const ScoreboardIdentity &identity) {
  if (!can_sync(target))
    return;
  utils::byte_buffer buffer{};
  buffer.write(static_cast<int32_t>(client_num));
  buffer.write_string(identity.name);
  buffer.write_string(identity.tag);
  network::send(target, SCOREBOARD_PACKET, buffer.get_buffer());
}

void set_scoreboard_identity(game::ClientNum_t client_num,
                             const ScoreboardIdentity &identity) {
  if (!store_identity(server_identities, client_num, identity))
    return;
  game::foreach_connected_client([&](game::sv::client_s &cl) {
    send_identity(cl.address, client_num, identity);
  });
  notify_scoreboard();
}

void receive_identity(const game::net::netadr_t &server,
                      const network::data_view &data, game::LocalClientNum_t) {
  if (game::server_running() || !party::is_host(server) ||
      data.size() > sizeof(int32_t) + 2 * sizeof(uint32_t) + MAX_DISPLAY_NAME +
                        MAX_DISPLAY_TAG)
    return;

  try {
    utils::byte_buffer buffer(data);
    const auto client_num =
        static_cast<game::ClientNum_t>(buffer.read<int32_t>());
    ScoreboardIdentity identity{buffer.read_string(), buffer.read_string()};
    if (buffer.get_remaining_size() != 0 ||
        identity.name.size() > MAX_DISPLAY_NAME ||
        identity.tag.size() > MAX_DISPLAY_TAG ||
        (identity.name.empty() && !identity.tag.empty()) ||
        !valid_identity_text(identity.name) ||
        !valid_identity_text(identity.tag))
      return;
    if (store_identity(remote_identities, client_num, identity))
      notify_scoreboard();
  } catch (...) {
  }
}

void on_enter_world(game::sv::client_s *cl, game::user::usercmd_t *) {
  if (!can_sync(cl->address))
    return;
  // Human clients must not inherit a previous bot's display identity.
  set_scoreboard_identity(sv::get_client_num(cl), {});

  ScoreboardIdentities snapshot;
  {
    std::scoped_lock lock(scoreboard_mutex);
    snapshot = server_identities;
  }
  // Send one small packet per slot (including empty slots). A snapshot cannot
  // exceed the datagram size limit, and no separate reset packet is needed.
  for (size_t i = 0; i < snapshot.size(); ++i)
    send_identity(cl->address, static_cast<game::ClientNum_t>(i), snapshot[i]);
}

void on_remove_client(game::sv::client_s *cl, const char *) {
  set_scoreboard_identity(sv::get_client_num(cl), {});
}

void clear_remote_on_disconnect() {
  if (game::server_running() ||
      game::cg::clientUIActives->actives[0].connectionState !=
          game::connstate_t::DISCONNECTED)
    return;
  clear_remote_scoreboard();
}

std::string get_scoreboard_field(game::ClientNum_t client_num, bool tag) {
  if (!game::validate(client_num))
    return {};

  // Bot XUIDs use the reserved 0xFFFFFFFFFFFFFFxx range. Never apply a
  // cached display identity to an unknown or human client.
  const auto xuid = auth::get_guid(client_num);
  if ((xuid & 0xFFFFFFFFFFFFFF00ULL) != 0xFFFFFFFFFFFFFF00ULL)
    return {};

  std::scoped_lock lock(scoreboard_mutex);
  const auto &identities =
      game::server_running() ? server_identities : remote_identities;
  const auto &entry = identities[static_cast<size_t>(client_num)];
  return tag ? entry.tag : entry.name;
}

thread_local const BotName *selected_bot = nullptr;
thread_local const BotName *pending_bot = nullptr;

std::vector<BotName> load_bots_names() {
  const BotName DEFAULT_BOT_NAMES[] = {
      {.name = "Skwll", .clan_abbrev = "DEV"},
      {.name = "amkillam", .clan_abbrev = "DEV"},
      {.name = "Frozedy", .clan_abbrev = "DEV"},
      {.name = "Level", .clan_abbrev = "DEV"},

      {.name = "Ava", .clan_abbrev = "WIFE"},

      {.name = "Solar", .clan_abbrev = "Ezz"},
      {.name = "Catsby", .clan_abbrev = "Ezz"},
      {.name = "Hellcat", .clan_abbrev = "Ezz"},
      {.name = "Zyrow", .clan_abbrev = "Ezz"},
      {.name = "ZACK", .clan_abbrev = "Ezz"},
      {.name = "Aranella", .clan_abbrev = "Ezz"},
      {.name = "Clyde", .clan_abbrev = "Ezz"},
      {.name = "Misty", .clan_abbrev = "Ezz"},
      {.name = "TheBot", .clan_abbrev = "Ezz"},
      {.name = "Alenski", .clan_abbrev = "Ezz"},
      {.name = "Boiii", .clan_abbrev = "Ezz"},
      {.name = "Sabino", .clan_abbrev = "Ezz"},
      {.name = "KST", .clan_abbrev = "Ezz"},
      {.name = "Faisal", .clan_abbrev = "Ezz"},

      {.name = "Richtofen", .clan_abbrev = "ZMB"},
      {.name = "Dempsy", .clan_abbrev = "ZMB"},
      {.name = "Samantha", .clan_abbrev = "ZMB"},
      {.name = "Takeo", .clan_abbrev = "ZMB"},
      {.name = "ShadowMan", .clan_abbrev = "ZMB"},

      {.name = "Aimbot.exe", .clan_abbrev = "EXE"},
      {.name = "Wallhack.exe", .clan_abbrev = "EXE"},
      {.name = "NotAScammer.exe", .clan_abbrev = "EXE"},

      {.name = "ThunderCockKiller12", .clan_abbrev = "TF"},

      {.name = "1stPlaceBtw", .clan_abbrev = "YUH"},

      {.name = "NoIamFirstPlace", .clan_abbrev = "FR"},

      {.name = "IDied", .clan_abbrev = "LOL"},

      {.name = "TheLegend27", .clan_abbrev = "GOW"}};

  std::string buffer;
  std::vector<BotName> bot_names;
  if (utils::io::read_file(game::get_game_path() / "boiii/bots.txt", &buffer) &&
      !buffer.empty()) {
    std::vector<std::string> data = utils::string::split(buffer, '\n');
    for (std::string &entry : data) {
      utils::string::replace(entry, "\r", "");
      utils::string::trim(entry);

      if (!entry.empty()) {
        std::string clan_abbrev;
        // Check if there is a clan tag
        const size_t pos = entry.find(',');
        if (pos != std::string::npos) {
          // Only start copying over from non-null characters (otherwise it can
          // be
          // "<=")
          if ((pos + 1) < entry.size()) {
            clan_abbrev = entry.substr(pos + 1);
          }

          entry = entry.substr(0, pos);
        }

        utils::string::trim(entry);
        utils::string::trim(clan_abbrev);
        if (!valid_identity_text(entry) || !valid_identity_text(clan_abbrev))
          continue;

        const auto parsed_name = parse_color_text(entry, MAX_VISIBLE_BOT_NAME);
        const auto parsed_tag =
            parse_color_text(clan_abbrev, MAX_VISIBLE_BOT_TAG);
        if (parsed_name.plain.empty())
          continue;

        BotName name;
        strscpy(name.name, parsed_name.plain);
        strscpy(name.clan_abbrev,
                parsed_tag.plain.substr(0, ENGINE_BOT_TAG_LENGTH));

        if (parsed_name.display != parsed_name.plain ||
            parsed_tag.display != parsed_tag.plain ||
            parsed_tag.plain.size() > ENGINE_BOT_TAG_LENGTH) {
          name.display_name = parsed_name.display;
          if (parsed_name.display != parsed_name.plain)
            name.display_name += "^7";
          name.display_tag = parsed_tag.display;
        }
        bot_names.emplace_back(std::move(name));
      }
    }
  }

  return bot_names.empty() ? std::vector(std::begin(DEFAULT_BOT_NAMES),
                                         std::end(DEFAULT_BOT_NAMES))
                           : bot_names;
}

const std::vector<BotName> &get_bot_names() {
  static const std::vector<BotName> bot_names = [] {
    std::vector<BotName> names = load_bots_names();

    std::random_device rd;
    std::mt19937 gen(rd());
    std::ranges::shuffle(names, gen);
    return names;
  }();

  return bot_names;
}

const char *get_bot_name() {
  static std::atomic<size_t> current = 0;
  const std::vector<BotName> &names = get_bot_names();

  // The engine can request another name while connecting a bot.
  // Such lookups must not consume the next configured identity.
  if (pending_bot) {
    const size_t index =
        (current.load(std::memory_order_relaxed) + 1) % names.size();
    const auto &next = names.at(index);

    return next.name;
  }

  const size_t index =
      (current.fetch_add(1, std::memory_order_relaxed) + 1) % names.size();
  selected_bot = &names.at(index);
  const char *result = selected_bot->name;

  game::trace(
      "[Bot][get_bot_name] returning result \"{}\" for current bot index {}",
      result, index);
  return result;
}
const BotName *find_bot(const std::string &needle, const char *name_ptr) {
  const auto *selected = std::exchange(selected_bot, nullptr);
  // Prefer the actual returned buffer, then the selected entry when the
  // engine has copied it. This preserves duplicate names with different tags.
  for (const BotName &entry : get_bot_names()) {
    if (entry.name == name_ptr)
      return &entry;
  }
  if (selected && selected->name == needle)
    return selected;
  for (const BotName &entry : get_bot_names()) {
    if (entry.name == needle)
      return &entry;
  }
  return nullptr;
}

int format_bot_string(char *buffer, [[maybe_unused]] const char *format,
                      const char *name, const char *xuid, const char *xnaddr,
                      int protocol, int net_field_chk, const char *session_mode,
                      int qport) {

  game::trace("[Bot][format_bot_string] Called with name: \"{}\", xuid: "
              "\"{}\", xnaddr: \"{}\", protocol: {}, net_field_chk: {}, "
              "session_mode: \"{}\", qport: {}",
              name, xuid, xnaddr, protocol, net_field_chk, session_mode, qport);
  pending_bot = nullptr;
  const auto *identity = find_bot(name, name);

  const int result =
      sprintf_s(buffer, 0x400, BOT_CONNECT_PACKET_INFOSTRING_FMT, name,
                identity ? identity->clan_abbrev : DEFAULT_BOT_CLAN_ABBREV,
                xuid, xnaddr, protocol, net_field_chk, session_mode, qport);
  if (result > 0)
    pending_bot = identity;
  return result;
}
} // namespace

void on_bot_connected(game::ClientNum_t client_num) {
  const auto *identity = std::exchange(pending_bot, nullptr);

  if (!game::validate(client_num))
    return;

  if (identity && !identity->display_name.empty()) {
    set_scoreboard_identity(client_num,
                            {identity->display_name, identity->display_tag});
  } else {
    set_scoreboard_identity(client_num, {});
  }
}

void clear_remote_scoreboard() {
  bool changed;
  {
    std::scoped_lock lock(scoreboard_mutex);
    changed = std::ranges::any_of(remote_identities, [](const auto &entry) {
      return !entry.name.empty();
    });
    remote_identities = {};
  }
  if (changed)
    notify_scoreboard();
}

void on_remote_client_xuid_changed(game::ClientNum_t client_num) {
  if (!game::validate(client_num))
    return;

  bool has_identity;
  {
    std::scoped_lock lock(scoreboard_mutex);
    has_identity =
        !remote_identities[static_cast<size_t>(client_num)].name.empty();
  }
  // The identity and XUID packets may arrive in either order. Refresh the
  // row once a previously received identity can be checked against its XUID.
  if (has_identity)
    notify_scoreboard();
}

std::string get_scoreboard_name(game::ClientNum_t client_num) {
  return get_scoreboard_field(client_num, false);
}

std::string get_scoreboard_tag(game::ClientNum_t client_num) {
  return get_scoreboard_field(client_num, true);
}

struct component final : generic_component {
  DEFINE_COMPONENT_NAME("bots");

  void post_unpack() override {
    sv::on_cliententerworld(on_enter_world);
    sv::on_removeclient(on_remove_client);
    if (game::is_client()) {
      network::on(SCOREBOARD_PACKET, receive_identity);
      scheduler::loop(clear_remote_on_disconnect, scheduler::pipeline::main,
                      1s);
    }

    scheduler::once(
        [] {
          game::register_dvar_int("zm_bots", 0, 0, 17,
                                  game::dvarFlags_e::ARCHIVE,
                                  "Bots added to zombies games you host");
          game::register_dvar_int(
              "zm_bot_mode", 0, 0, 2, game::dvarFlags_e::ARCHIVE,
              "Zombies bot behaviour: 0 follow, 1 wander, 2 camp");
          game::register_dvar_int("zm_bot_difficulty", 1, 0, 3,
                                  game::dvarFlags_e::ARCHIVE,
                                  "Zombies bot difficulty: 0 recruit, 1 "
                                  "regular, 2 hardened, 3 veteran");
          game::register_dvar_int("zm_bots_solo", 0, 0, 1,
                                  game::dvarFlags_e::NONE,
                                  "Zombies solo game, no bots are added");
          game::register_dvar_int("zm_bot_debug", 0, 0, 1,
                                  game::dvarFlags_e::NONE,
                                  "Draw zombies bot goals and tasks");
          game::register_dvar_int("zm_bot_loadout", 0, 0, 1,
                                  game::dvarFlags_e::ARCHIVE,
                                  "Zombies bots use the host's weapon kits");
          for (const char *feature :
               {"zm_bot_revive", "zm_bot_doors", "zm_bot_box",
                "zm_bot_wallbuys", "zm_bot_perks", "zm_bot_pap",
                "zm_bot_windows", "zm_bot_powerups", "zm_bot_gums",
                "zm_bot_wunderfizz", "zm_bot_shield", "zm_bot_power",
                "zm_bot_grenades", "zm_bot_escape", "zm_bot_training"}) {
            game::register_dvar_int(feature, 1, 0, 1,
                                    game::dvarFlags_e::ARCHIVE,
                                    "Zombies bot feature toggle");
          }
        },
        scheduler::pipeline::main);

    utils::hook::jump(game::select(0x141653B90, 0x1402732E0), get_bot_name);
    utils::hook::call(game::select(0x1421EC547, 0x14052E53A),
                      format_bot_string);

    if (game::is_client()) {
      utils::hook::jump(game::select(0x1416542A0, 0x0),
                        get_bot_name); // SV_ZombieNameRandom
    } else {
      utils::hook::nop(game::relocate(0x1405304B1), 7);
    }

    command::add("spawnBot", [](const command::params &params) {
      game::trace("[Bot][spawnBot] called with argc: {}, getinfo::is_host: {}",
                  params.size(), getinfo::is_host() ? "true" : "false");
      if (getinfo::is_host()) {
        game::ClientNum_t count = game::ClientNum_t::CLIENT_INDEX_1;
        if (params.size() > 1) {
          if (params[1] == "all"s) {
            count = game::get_com_maxclients();
          } else {
            count = static_cast<game::ClientNum_t>(atoi(params[1]));
          }
        }

        count =
            std::min<game::ClientNum_t>(count, game::available_client_count());
        game::trace("[Bot] spawnBot command parsed argument count: {}. "
                    "available_client_count: {}",
                    game::serialize(count),
                    game::serialize(game::available_client_count()));

        if (count > game::lobby::MIN_PLAYERS &&
            count < game::lobby::MAX_PLAYERS) {
          scheduler::once(
              [count] {
                for (game::ClientNum_t i =
                         game::ClientNum_t::CLIENT_INDEX_FIRST;
                     i < count && game::sv::SV_AddTestClient(); ++i) {
                  game::trace("[Bot][spawnBot] Successfully spawned bot {}/{}.",
                              +i + 1, static_cast<size_t>(count));
                }
              },
              scheduler::pipeline::server);
        }
      }
    });
  }
};
} // namespace bots

REGISTER_COMPONENT(bots::component)
