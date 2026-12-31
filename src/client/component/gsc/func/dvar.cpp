#include <std_include.hpp>

#include "command.hpp"
#include "func.hpp"

#include <game/impl/scr/scr.hpp>
#include <game/impl/sv/sv.hpp>
#include <game/utils.hpp>

#include <component/auth.hpp>
#include <component/client_command.hpp>
#include <component/game_event.hpp>
#include <component/scheduler.hpp>
#include <component/sv.hpp>
#include <loader/component_loader.hpp>

#include <utils/hook.hpp>
#include <utils/string.hpp>

using namespace game;
using namespace game::scr;

namespace gsc {
namespace func {
namespace dvar {
constexpr uint32_t PROTECTED_DVAR_FLAGS = static_cast<uint32_t>(
    dvarFlags_e::USERINFO | dvarFlags_e::LATCH | dvarFlags_e::ROM |
    dvarFlags_e::INIT | dvarFlags_e::CHEAT);

constexpr uint32_t ARCHIVE_FLAG = static_cast<uint32_t>(dvarFlags_e::ARCHIVE);

struct server_dvar_original {
  std::string value;
  bool archived;
};

std::unordered_map<std::string, server_dvar_original> server_dvar_originals;

std::string trim_copy(const std::string_view value) {
  const size_t start = value.find_first_not_of(" \t");
  if (start == std::string_view::npos) {
    return {};
  }
  const size_t end = value.find_last_not_of(" \t");
  return std::string(value.substr(start, end - start + 1));
}

std::optional<std::pair<std::string, std::string>>
parse_dvar_command(const std::string_view command) {
  std::string rest = trim_copy(command);
  size_t split = rest.find_first_of(" \t");
  const std::string first = rest.substr(0, split);
  const std::string lowered = gsc::func::command::normalize_command_name(first);
  if (lowered == "set" || lowered == "seta" || lowered == "sets") {
    rest = split == std::string::npos ? "" : trim_copy(rest.substr(split));
    split = rest.find_first_of(" \t");
  }

  std::string name = rest.substr(0, split);
  std::string value =
      split == std::string::npos ? "" : trim_copy(rest.substr(split));
  if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
    value = value.substr(1, value.size() - 2);
  }
  if (name.empty() || value.find('"') != std::string::npos) {
    return std::nullopt;
  }
  return std::make_pair(std::move(name), std::move(value));
}

void restore_server_dvars() {
  for (const auto &[name, original] : server_dvar_originals) {
    Dvar_SetFromStringByName(name.c_str(), original.value.c_str(), false);
    if (EngineDependentDvarMut dvar = Dvar_FindVar(name.c_str());
        dvar && original.archived) {
      dvar.flags()._raw |= ARCHIVE_FLAG;
    }
  }
  server_dvar_originals.clear();
}

constexpr const char *SHARED_CLIENT_DVARS[] = {"cg_fov",       "cg_fov_default",
                                               "com_maxfps",   "r_mode",
                                               "loc_language", "developer"};
constexpr char WATCH_PREFIX = '?';

bool is_shared_dvar(const std::string_view name) {
  return std::ranges::any_of(SHARED_CLIENT_DVARS,
                             [&](const char *dvar) { return name == dvar; });
}

std::unordered_map<std::string, std::string> watched_dvars;
std::array<std::unordered_map<std::string, std::string>, CLIENT_INDEX_COUNT>
    client_dvars;

void send_watched_dvars() {
  if (!com::Com_IsInGame()) {
    watched_dvars.clear();
    return;
  }
  for (auto &[name, sent] : watched_dvars) {
    const EngineDependentDvarMut dvar = Dvar_FindVar(name.c_str());
    if (!dvar) {
      continue;
    }
    const std::string value = dvar.to_string();
    if (value != sent) {
      cl::CL_AddReliableCommand(LOCAL_CLIENT_0,
                                utils::string::va("clientdvar %s \"%s\"",
                                                  name.c_str(), value.c_str()));
      sent = value;
    }
  }
}

void handle_unknown_server_command() {
  const CmdArgs *args = sys::Cmd_Argv();
  const int32_t nesting = args->nesting;
  const char *command = args->argv[nesting][0];
  if (args->argc[nesting] != 3 ||
      command[0] !=
          static_cast<char>(
              game::sv::ReliableCommand::RESERVED_UNUSED_UNDERSCORE) ||
      command[1] != '\0') {
    return;
  }

  const char *name = args->argv[nesting][1];
  const char *value = args->argv[nesting][2];
  if (name[0] == WATCH_PREFIX) {
    if (is_shared_dvar(name + 1)) {
      watched_dvars.try_emplace(name + 1);
    }
    return;
  }
  EngineDependentDvarMut dvar = Dvar_FindVar(name);
  if (!dvar || (dvar.flags()._raw & PROTECTED_DVAR_FLAGS)) {
    return;
  }
  const bool archived = dvar.flags()._raw & ARCHIVE_FLAG;
  if (server_dvar_originals
          .try_emplace(
              utils::string::to_lower(name),
              server_dvar_original{Dvar_DisplayableValue(dvar), archived})
          .second) {
    dvar.flags()._raw &= ~ARCHIVE_FLAG;
  }
  Dvar_SetFromStringByName(name, value, false);
}

namespace gscr_setclientdvar {
void set(scriptInstance_t inst, game::ClientNum_t client_num,
         uint32_t command_index) {
  const char *dvar_cmd = game::scr::Scr_GetString(inst, command_index);
  const std::optional<std::pair<std::string, std::string>> dvar =
      dvar_cmd ? parse_dvar_command(dvar_cmd) : std::nullopt;
  if (!game::validate(client_num) || !dvar) {
    Scr_ParamError(inst, command_index,
                   "^1[setclientdvar] Invalid arguments\n");
    return;
  }

  game::sv::SV_GameSendServerCommand(
      client_num, game::net::svscmd_type::CAN_IGNORE,
      utils::string::va("%c %s \"%s\"",
                        game::sv::ReliableCommand::RESERVED_UNUSED_UNDERSCORE,
                        dvar->first.c_str(), dvar->second.c_str()));
}

void method(game::scr::scriptInstance_t inst, scr_entref_t *entref) {
  // player setclientdvar("cg_fov 120");
  set(inst, static_cast<game::ClientNum_t>(entref->u.entnum), 0);
}

void func(scriptInstance_t inst) {
  // setclientdvar(client_num, "cg_fov 120");
  set(inst, static_cast<game::ClientNum_t>(Scr_GetInt(inst, 0)), 1);
}
} // namespace gscr_setclientdvar

void gscr_getclientdvar(scriptInstance_t inst, scr_entref_t *entref) {
  const auto client_num = static_cast<ClientNum_t>(entref->u.entnum);
  const std::string name = utils::string::to_lower(Scr_GetString(inst, 0));
  if (game::validate(client_num) && name == "boiii_version") {
    const std::string version = auth::get_client_version(client_num);
    if (version.empty()) {
      Scr_AddUndefined(inst);
    } else {
      push_string(inst, version.c_str());
    }
    return;
  }
  if (!game::validate(client_num) || !is_shared_dvar(name)) {
    Scr_ParamError(inst, 0, "'%s' can't be read from a client", name.c_str());
    return;
  }
  const auto [it, added] = client_dvars[client_num].try_emplace(name);
  if (added) {
    game::sv::SV_GameSendServerCommand(
        client_num, game::net::svscmd_type::RELIABLE,
        utils::string::va("%c %c%s \"\"",
                          game::sv::ReliableCommand::RESERVED_UNUSED_UNDERSCORE,
                          WATCH_PREFIX, name.c_str()));
  }
  if (it->second.empty()) {
    Scr_AddUndefined(inst);
  } else {
    push_string(inst, it->second.c_str());
  }
}

void receive_client_dvar(level::gentity_s *ent,
                         const ::command::params_sv &params) {
  const auto client_num = static_cast<ClientNum_t>(ent->s.number);
  if (params.size() != 3 || !game::validate(client_num)) {
    return;
  }
  auto &dvars = client_dvars[client_num];
  const auto it = dvars.find(params[1]);
  const std::string value = params[2];
  if (it == dvars.end() || value.size() > 64 || it->second == value) {
    return;
  }
  it->second = value;
  Scr_AddString(scriptInstance_t::SERVER, value.c_str());
  Scr_AddString(scriptInstance_t::SERVER, it->first.c_str());
  Scr_Notify_Canon(ent, builtin::fnv1a("client_dvar_changed"), 2);
}

struct component final : generic_component {
  DEFINE_COMPONENT_NAME("gsc/func/dvar");

  void post_unpack() override {
    register_builtin(scriptInstance_t::SERVER, "setclientdvar",
                     gscr_setclientdvar::func, 2);
    register_builtin(scriptInstance_t::SERVER, "setclientdvar",
                     gscr_setclientdvar::method, 1);
    register_builtin(scriptInstance_t::SERVER, "getclientdvar",
                     gscr_getclientdvar, 1);
    client_command::register_handler("clientdvar", receive_client_dvar);
    game_event::on_g_init_game([] {
      for (auto &dvars : client_dvars) {
        dvars.clear();
      }
    });
    ::sv::on_removeclient([](game::sv::client_s *client, const char *) {
      const ClientNum_t client_num = ::sv::get_client_num(client);
      if (game::validate(client_num)) {
        client_dvars[client_num].clear();
      }
    });
    if (game::is_client()) {
      utils::hook::call(
          game::cg::CG_DeployServerCommand_UnknownCommandCall.get(),
          handle_unknown_server_command);
      scheduler::loop(
          [] {
            if (!server_dvar_originals.empty() && !game::com::Com_IsInGame()) {
              restore_server_dvars();
            }
          },
          scheduler::pipeline::main, 1s);
      scheduler::loop(send_watched_dvars, scheduler::pipeline::main, 1s);
    }
  }

  void pre_destroy() override { restore_server_dvars(); }
};
} // namespace dvar
} // namespace func
} // namespace gsc

REGISTER_COMPONENT(gsc::func::dvar::component)
