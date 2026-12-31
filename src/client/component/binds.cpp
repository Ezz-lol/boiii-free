#include <std_include.hpp>

#include <component/command.hpp>
#include <component/scheduler.hpp>
#include <component/toast.hpp>
#include <loader/component_loader.hpp>

#include <utils/hook.hpp>
#include <utils/io.hpp>
#include <utils/string.hpp>

namespace binds {
namespace {
enum class phase { init, loading, ready };
std::atomic<phase> current_phase{phase::init};

game::cmd::xcommand_t original_bind_fn{nullptr};
game::cmd::xcommand_t original_unbind_fn{nullptr};
game::cmd::xcommand_t original_unbindall_fn{nullptr};

std::mutex binds_mutex;
std::map<std::string, std::string> custom_binds;
std::atomic_bool save_scheduled{false};

struct pending_op {
  enum type_t { BIND, UNBIND, UNBINDALL } type;
  std::string key;
  std::string cmd;
};
std::mutex pending_mutex;
std::vector<pending_op> pending_ops;
std::atomic<int> pending_version{0};
constexpr int BATCH_THRESHOLD = 3;

static constexpr std::string_view BINDS_PATH = "boiii_players/user/binds.cfg";

std::string normalize_key(const std::string_view key) {
  if (key.size() == 1) {
    switch (key[0]) {
    case '+':
      return "KP_PLUS";
    case '-':
      return "KP_MINUS";
    case '*':
      return "KP_STAR";
    case '/':
      return "KP_SLASH";
    default:
      break;
    }
  }
  return std::string{key};
}

void save_binds() {
  std::scoped_lock lock(binds_mutex);
  std::string buffer;
  for (const auto &[key, cmd] : custom_binds) {
    buffer += utils::string::va("bind %s \"%s\"\n", key.c_str(), cmd.c_str());
  }
  if (!utils::io::write_file(BINDS_PATH, buffer)) {
    game::println("[Binds] Failed to save custom binds to '{}'", BINDS_PATH);
    toast::error("Bind Save Failed", "Check the console for details.");
    return;
  }
  game::println("[Binds] Saved {} custom bind(s)", custom_binds.size());
}

void schedule_save() {
  if (save_scheduled.exchange(true))
    return;
  scheduler::once(
      [] {
        save_scheduled = false;
        save_binds();
      },
      scheduler::pipeline::main, 3s);
}

void flush_pending() {
  std::vector<pending_op> ops;
  {
    std::scoped_lock lock(pending_mutex);
    ops = std::move(pending_ops);
    pending_ops.clear();
  }

  if (static_cast<int>(ops.size()) > BATCH_THRESHOLD) {
    return;
  }

  const bool show_toasts = static_cast<int>(ops.size()) <= BATCH_THRESHOLD;

  bool changed = false;
  std::scoped_lock lock(binds_mutex);
  for (const pending_op &op : ops) {
    switch (op.type) {
    case pending_op::BIND: {
      const std::map<std::string, std::string>::iterator it =
          custom_binds.find(op.key);
      if (it != custom_binds.end() && it->second != op.cmd) {
        game::println("[Binds] Rebind: {} -> {} (was: {})", op.key, op.cmd,
                      it->second);
        it->second = op.cmd;
        if (show_toasts)
          toast::show("Bind Updated", op.key + " -> " + op.cmd,
                      "t7_icon_options_overlays");
        changed = true;
      } else if (it == custom_binds.end()) {
        custom_binds[op.key] = op.cmd;
        changed = true;
        game::println("[Binds] Bind: {} -> {}", op.key, op.cmd);
        if (show_toasts)
          toast::show("Bind Added", op.key + " -> " + op.cmd,
                      "t7_icon_options_overlays");
      }
      break;
    }
    case pending_op::UNBIND:
      if (custom_binds.erase(op.key)) {
        game::println("[Binds] Unbind: {}", op.key);
        if (show_toasts)
          toast::info("Bind Removed", op.key);
        changed = true;
      }
      break;
    case pending_op::UNBINDALL:
      if (!custom_binds.empty()) {
        game::println("[Binds] Unbindall: cleared {} custom bind(s)",
                      custom_binds.size());
        custom_binds.clear();
        changed = true;
      }
      break;
    }
  }

  if (changed)
    schedule_save();
}

void queue_op(pending_op op) {
  {
    std::scoped_lock lock(pending_mutex);
    pending_ops.push_back(std::move(op));
  }
  const int ver = ++pending_version;
  scheduler::once(
      [ver] {
        if (ver != pending_version.load())
          return;
        flush_pending();
      },
      scheduler::pipeline::main, 100ms);
}

game::cmd::cmd_function_s *find_command(const char *name) {
  game::cmd::cmd_function_s *cmd = *game::cmd::cmd_functions;
  int safety = 0;
  while (cmd && safety < 2000) {
    safety++;
    if (!IsBadReadPtr(cmd, sizeof(game::cmd::cmd_function_s)) && cmd->name &&
        !IsBadReadPtr(cmd->name, 1) && _stricmp(cmd->name, name) == 0) {
      return cmd;
    }
    cmd = cmd->next;
  }
  return nullptr;
}

void bind_wrapper() {
  const command::params params{};
  std::string key;
  std::string cmd;
  if (params.size() > 2) {
    key = normalize_key(utils::string::to_lower(params[1]));
    cmd = params.join(2);
  }

  if (original_bind_fn)
    original_bind_fn();

  if (current_phase != phase::ready || key.empty() || cmd.empty())
    return;

  queue_op({pending_op::BIND, key, cmd});
}

void unbind_wrapper() {
  const command::params params{};
  std::string key;
  if (params.size() >= 2)
    key = normalize_key(utils::string::to_lower(params[1]));

  if (original_unbind_fn)
    original_unbind_fn();

  if (current_phase != phase::ready)
    return;
  if (key.empty())
    return;

  queue_op({pending_op::UNBIND, key, ""});
}

void unbindall_wrapper() {
  if (original_unbindall_fn)
    original_unbindall_fn();

  if (current_phase != phase::ready)
    return;

  queue_op({pending_op::UNBINDALL, "", ""});
}

bool patch_command(const char *name, game::cmd::xcommand_t wrapper,
                   game::cmd::xcommand_t *original_out) {
  game::cmd::cmd_function_s *cmd = find_command(name);
  if (!cmd || !cmd->function) {
    game::println("[Binds] WARNING: Could not find engine command '{}'", name);
    return false;
  }

  *original_out = cmd->function;
  cmd->function = wrapper;
  return true;
}

constexpr const char BIND_PREFIX[] = "bind ";
void parse_binds_file(const std::string &data) {
  std::scoped_lock lock(binds_mutex);
  custom_binds.clear();

  std::istringstream stream(data);
  std::string line;
  while (std::getline(stream, line)) {
    if (line.size() > std::size(BIND_PREFIX) && line.starts_with(BIND_PREFIX)) {
      const std::string rest = line.substr(5);
      const size_t space = rest.find(' ');
      if (space != std::string::npos) {
        const std::string key =
            normalize_key(utils::string::to_lower(rest.substr(0, space)));
        std::string cmd = rest.substr(space + 1);
        if (cmd.size() >= 2 && cmd.front() == '"' && cmd.back() == '"') {
          cmd = cmd.substr(1, cmd.size() - 2);
        }

        if (!key.empty() && !cmd.empty()) {
          custom_binds[key] = cmd;
        }
      }
    }
  }
}

void repair_engine_bindings() {
  constexpr std::string_view UNBIND_LINE = "\nunbindall\n";
  for (const std::string path :
       {"boiii_players/bindings_0.cfg", "boiii_players/bindings_1.cfg"}) {
    const std::string backup = path + ".bak";
    std::string data;
    if (!utils::io::read_file(path, &data)) {
      continue;
    }
    if (data.contains("\"+forward\"")) {
      utils::io::write_file(backup, data);
      continue;
    }
    if (utils::io::read_file(backup, &data)) {
      utils::io::write_file(path, data);
      continue;
    }

    const size_t unbind = data.find(UNBIND_LINE);
    if (unbind != std::string::npos) {
      data.erase(unbind, UNBIND_LINE.size() - 1);
      utils::io::write_file(path, data);
    }
  }
}

void init_hooks_and_load() {
  patch_command("bind", bind_wrapper, &original_bind_fn);
  patch_command("unbind", unbind_wrapper, &original_unbind_fn);
  patch_command("unbindall", unbindall_wrapper, &original_unbindall_fn);

  if (original_bind_fn == nullptr) {
    game::println(
        "[Binds] FATAL: Could not hook 'bind' command — custom binds disabled");
    current_phase = phase::ready;
    return;
  }

  std::string data;
  if (!utils::io::read_file(BINDS_PATH, &data) || data.empty()) {
    game::println("[Binds] No custom binds file found");
    current_phase = phase::ready;
    return;
  }

  parse_binds_file(data);
  game::println("[Binds] Loading {} custom bind(s)...", custom_binds.size());

  current_phase = phase::loading;
  game::cbuf::Cbuf_AddText(game::LOCAL_CLIENT_0, data.c_str());
  game::cbuf::Cbuf_AddText(game::LOCAL_CLIENT_0, "binds_loaded\n");
}
} // namespace

struct component final : client_component {
  DEFINE_COMPONENT_NAME("binds");

  void post_unpack() override {
    repair_engine_bindings();

    command::add("binds_loaded", [] {
      current_phase = phase::ready;
      std::scoped_lock lock(binds_mutex);
      game::println("[Binds] Ready ({} custom binds active)",
                    custom_binds.size());
    });

    // List current custom binds
    command::add("bindlist_custom", [](const command::params &params) {
      std::scoped_lock lock(binds_mutex);
      if (custom_binds.empty()) {
        game::println("[Binds] No custom binds active.");
        return;
      }
      game::println("--- Custom Binds ({}) ---", custom_binds.size());
      for (const auto &[key, cmd] : custom_binds) {
        game::println("  {} -> {}", key, cmd);
      }
      game::println("--- End ---");
    });

    scheduler::once(
        [] {
          init_hooks_and_load();
          if (!original_bind_fn) {
            scheduler::once(init_hooks_and_load, scheduler::pipeline::main, 3s);
          }
        },
        scheduler::pipeline::dvars_loaded);
  }
};
} // namespace binds

REGISTER_COMPONENT(binds::component)
