#include <std_include.hpp>

#include <loader/component_loader.hpp>

#include "command.hpp"
#include <game/utils.hpp>
#include <utils/hook.hpp>
#include <utils/memory.hpp>
#include <utils/string.hpp>

#include <mutex>

namespace command {
namespace {
thread_local bool remote_console_active{};

constexpr const char *COMPATIBILITY_COMMANDS[] = {
    "ffotdversion",     "bbdisable", "bbenable",
    "bitfieldBBPrints", "bbstart",   "setliveevent"};

std::mutex &get_command_map_mutex() {
  static std::mutex mutex;
  return mutex;
}

using command_map = std::unordered_map<std::string, command_param_function>;
using sv_command_map =
    std::unordered_map<std::string, sv_command_param_function>;

command_map &get_command_map() {
  static command_map command_map{};
  return command_map;
}

sv_command_map &get_sv_command_map() {
  static sv_command_map command_map{};
  return command_map;
}

void execute_custom_command() {
  const params params{};
  const std::string command = utils::string::to_lower(params[0]);

  command_map &map = get_command_map();

  if (map.contains(command)) {
    try {
      map[command](params);
    } catch (const std::exception &ex) {
      game::println(game::PrintOutput::STDERR, "Command '{}' failed: {}",
                    command, ex.what());
    }
  }
}

void execute_custom_sv_command() {
  const params_sv params{};
  const std::string command = utils::string::to_lower(params[0]);

  sv_command_map &map = get_sv_command_map();

  if (map.contains(command)) {
    try {
      map[command](params);
    } catch (const std::exception &ex) {
      game::println(game::PrintOutput::STDERR, "Command '{}' failed: {}",
                    command, ex.what());
    }
  }
}

game::CmdArgs *get_cmd_args() { return game::sys::Sys_GetTLS()->cmdArgs; }

void update_whitelist_stub() {
  game::cmd::cmd_function_s *current_function = *game::cmd::cmd_functions;
  while (current_function != nullptr) {
    current_function->autoComplete = 1;
    current_function = current_function->next;
  }
}

void register_client_compatibility_commands() {
  for (const char *command_name : COMPATIBILITY_COMMANDS) {
    add(command_name, [](const params &) {});
  }
}
} // namespace

remote_console_scope::remote_console_scope() noexcept
    : previous(remote_console_active) {
  remote_console_active = true;
}

remote_console_scope::~remote_console_scope() {
  remote_console_active = previous;
}

params::params() : nesting(get_cmd_args()->nesting) {
  assert(this->nesting < game::cmd::CMD_MAX_NESTING);
}

params::params(const std::string &text) : needs_end(true) {
  game::CmdArgs *cmd_args = get_cmd_args();
  game::cmd::Cmd_TokenizeStringKernel(
      0, game::CONTROLLER_INDEX_FIRST, text.data(),
      512 - cmd_args->totalUsedArgvPool, false, cmd_args);

  this->nesting = cmd_args->nesting;
}

params::~params() {
  if (this->needs_end) {
    game::cmd::Cmd_EndTokenizedString();
  }
}

int params::size() const { return get_cmd_args()->argc[this->nesting]; }

params_sv::params_sv() : nesting(game::sv::sv_cmd_args->nesting) {
  assert(this->nesting < game::cmd::CMD_MAX_NESTING);
}

params_sv::params_sv(const std::string &text) : needs_end(true) {
  game::sv::SV_Cmd_TokenizeString(text.data());
  this->nesting = game::sv::sv_cmd_args->nesting;
}

params_sv::~params_sv() {
  if (this->needs_end) {
    game::sv::SV_Cmd_EndTokenizedString();
  }
}

int params_sv::size() const {
  return game::sv::sv_cmd_args->argc[this->nesting];
}

const char *params_sv::get(const int index) const {
  if (index >= this->size()) {
    return "";
  }

  return game::sv::sv_cmd_args->argv[this->nesting][index];
}

std::string params_sv::join(const int index) const {
  std::string result;

  for (auto i = index; i < this->size(); ++i) {
    if (i > index)
      result.append(" ");
    result.append(this->get(i));
  }

  return result;
}

const char *params::get(const int index) const {
  if (index >= this->size()) {
    return "";
  }

  return get_cmd_args()->argv[this->nesting][index];
}

std::string params::join(const int index) const {
  std::string result = {};

  for (auto i = index; i < this->size(); i++) {
    if (i > index)
      result.append(" ");
    result.append(this->get(i));
  }
  return result;
}

void add(const std::string &command, command_function function) {
  add(command, [f = std::move(function)](const params &) { f(); });
}

void add(const std::string &command, command_param_function function) {
  const std::string lower_command = utils::string::to_lower(command);

  bool is_registered = false;
  {
    std::scoped_lock lock(get_command_map_mutex());
    command_map &map = get_command_map();
    is_registered = map.contains(lower_command);
    map[lower_command] = std::move(function);
  }

  if (is_registered) {
    return;
  }

  utils::memory::allocator &allocator = *utils::memory::get_allocator();
  game::cmd::cmd_function_s *cmd_function =
      allocator.allocate<game::cmd::cmd_function_s>();
  const char *cmd_string = allocator.duplicate_string(command);

  if (lower_command == "vstr") {
    for (auto *existing = *game::cmd::cmd_functions; existing;
         existing = existing->next) {
      if (existing->name && _stricmp(existing->name, cmd_string) == 0) {
        existing->function = execute_custom_command;
        existing->autoComplete = 1;
        return;
      }
    }
  }

  game::cmd::Cmd_AddCommandInternal(cmd_string, execute_custom_command,
                                    cmd_function);
  cmd_function->autoComplete = 1;
}

void add_sv(const std::string &command, sv_command_param_function function) {
  const std::string lower_command = utils::string::to_lower(command);

  sv_command_map &map = get_sv_command_map();
  const bool is_registered = map.contains(lower_command);

  map[lower_command] = std::move(function);

  if (is_registered) {
    return;
  }

  utils::memory::allocator &allocator = *utils::memory::get_allocator();
  const char *cmd_string = allocator.duplicate_string(command);

  game::cmd::Cmd_AddCommandInternal(
      cmd_string, game::cmd::Stub,
      allocator.allocate<game::cmd::cmd_function_s>());
  game::cmd::Cmd_AddServerCommandInternal(
      cmd_string, execute_custom_sv_command,
      allocator.allocate<game::cmd::cmd_function_s>());
}

std::vector<std::string> get_registered_command_names() {
  std::scoped_lock lock(get_command_map_mutex());

  std::vector<std::string> names;
  command_map &map = get_command_map();
  names.reserve(map.size());
  for (const auto &entry : map) {
    names.push_back(entry.first);
  }
  return names;
}

size_t get_registered_command_count() {
  std::scoped_lock lock(get_command_map_mutex());
  return get_command_map().size();
}

namespace {
utils::hook::detour handle_missing_command_hook;

bool is_launch_flag(const char *name) {
  if (name == nullptr || name[0] != '-') {
    return false;
  }

  int32_t count = 0;
  LPWSTR *const argv = CommandLineToArgvW(GetCommandLineW(), &count);
  if (argv == nullptr) {
    return false;
  }

  bool found = false;
  for (int32_t i = 1; i < count && !found; ++i) {
    found = _stricmp(utils::string::convert(argv[i]).c_str(), name) == 0;
  }
  LocalFree(reinterpret_cast<void *>(argv));
  return found;
}

void handle_missing_command_stub(const char *name,
                                 const bool fromRemoteConsole) {
  if (!is_launch_flag(name)) {
    handle_missing_command_hook.invoke(name, fromRemoteConsole);
  }
}

void cmd_vstr_f(const params &params) {
  if (remote_console_active) {
    game::println("vstr is available only from the local console or config.");
    return;
  }
  if (params.size() != 2 || !*params[1]) {
    game::println("vstr <variablename> : execute a variable command");
    return;
  }

  const char *dvar_name = params[1];
  const game::EngineDependentDvarMut dvar = game::get_dvar(dvar_name);
  if (!dvar) {
    game::println("{} doesn't exist", dvar_name);
    return;
  }

  const game::EngineDependentDvarMut resolved = dvar.resolve();
  const game::dvarType_t type = resolved.type();
  if (type != game::dvarType_t::STRING && type != game::dvarType_t::ENUM) {
    game::println("{} is not a string-based dvar", dvar_name);
    return;
  }

  const game::CmdArgs *cmd_args = get_cmd_args();
  const int32_t nesting = cmd_args->nesting;

  if (nesting < 0 || nesting >= game::cmd::CMD_MAX_NESTING - 1) {
    game::println("vstr: {} exceeded max command nesting", dvar_name);
    return;
  }

  std::string text = resolved.to_string();
  if (text.find_first_not_of(" \t\r\n") == std::string::npos) {
    game::println("vstr: '{}' is empty", dvar_name);
    return;
  }
  if (text.size() > 2048) {
    game::println("vstr: '{}' exceeds the command length limit", dvar_name);
    return;
  }
  thread_local std::vector<std::string> active;
  const auto name = utils::string::to_lower(dvar_name);
  if (active.size() >= game::cmd::CMD_MAX_NESTING - 1 ||
      std::find(active.begin(), active.end(), name) != active.end()) {
    game::println("vstr: recursive expansion of '{}' blocked", dvar_name);
    return;
  }
  text += '\n';
  active.push_back(name);
  const auto unwind = gsl_lite::finally([&] { active.pop_back(); });

  game::cbuf::Cbuf_ExecuteBuffer(
      static_cast<game::LocalClientNum_t>(cmd_args->localClientNum[nesting]),
      static_cast<game::ControllerIndex_t>(cmd_args->controllerIndex[nesting]),
      text.c_str());
}
} // namespace

struct component final : generic_component {
  DEFINE_COMPONENT_NAME("command");

  void post_unpack() override {
    // Disable whitelist
    utils::hook::jump(game::select(0x1420E20E0, 0x1404F9CD0),
                      update_whitelist_stub);

    handle_missing_command_hook.create(
        game::cmd::Cmd_HandleMissingCommand.get(), handle_missing_command_stub);

    add("savegamerprofilestats", [] {});
    add("vstr", cmd_vstr_f);

    if (!game::is_server()) {
      register_client_compatibility_commands();
    }
  }
};
} // namespace command

REGISTER_COMPONENT(command::component)
