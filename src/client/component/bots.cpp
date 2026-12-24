#include <std_include.hpp>

#include <game/utils.hpp>

#include <component/command.hpp>
#include <component/getinfo.hpp>
#include <component/scheduler.hpp>
#include <loader/component_loader.hpp>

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

struct BotName {
  game::playerName_t name;
  game::clanAbbrev_t clan_abbrev;
};

std::vector<BotName> load_bots_names() {
  constexpr const BotName DEFAULT_BOT_NAMES[] = {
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

        BotName name;
        strscpy(name.name, entry);
        strscpy(name.clan_abbrev, clan_abbrev);

        bot_names.emplace_back(name);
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

  current.store((current.load(std::memory_order_acquire) + 1) % names.size(),
                std::memory_order_release);
  const char *result = names.at(current).name;
  game::trace(
      "[Bot][get_bot_name] returning result \"{}\" for current bot index {}",
      result, current.load(std::memory_order_acquire));
  return result;
}
const char *find_clan_name(const std::string &needle) {
  for (const BotName &entry : get_bot_names()) {
    if (entry.name == needle) {
      return entry.clan_abbrev;
    }
  }

  return DEFAULT_BOT_CLAN_ABBREV;
}

int format_bot_string(char *buffer, [[maybe_unused]] const char *format,
                      const char *name, const char *xuid, const char *xnaddr,
                      int protocol, int net_field_chk, const char *session_mode,
                      int qport) {

  game::trace("[Bot][format_bot_string] Called with name: \"{}\", xuid: "
              "\"{}\", xnaddr: \"{}\", protocol: {}, net_field_chk: {}, "
              "session_mode: \"{}\", qport: {}",
              name, xuid, xnaddr, protocol, net_field_chk, session_mode, qport);
  return sprintf_s(buffer, 0x400, BOT_CONNECT_PACKET_INFOSTRING_FMT, name,
                   find_clan_name(name), xuid, xnaddr, protocol, net_field_chk,
                   session_mode, qport);
}
} // namespace

struct component final : generic_component {
  DEFINE_COMPONENT_NAME("bots");

  void post_unpack() override {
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
