#include <std_include.hpp>

#include "func.hpp"

#include <game/impl/scr/scr.hpp>
#include <game/impl/scr/var.hpp>
#include <game/impl/sv/sv.hpp>
#include <game/utils.hpp>

#include <component/command.hpp>
#include <component/game_event.hpp>
#include <component/name.hpp>
#include <component/script.hpp>
#include <component/toast.hpp>
#include <loader/component_loader.hpp>

#include <utils/hook.hpp>
#include <utils/io.hpp>

#include <rapidjson/writer.h>

using namespace game;
using namespace game::scr;

namespace gsc {
namespace func {
namespace replacefunc {

std::unordered_map<uintptr_t, uintptr_t> function_replacements;

std::atomic_bool detours_enabled = false;
std::unordered_set<uintptr_t> skip_once;

// replacefunc: redirect all calls to target_func to replacement_func
void gscr_replacefunc(scriptInstance_t inst) {
  const uintptr_t target_addr = game::scr::Scr_GetFunc(inst, 0);
  const uintptr_t replacement_addr = game::scr::Scr_GetFunc(inst, 1);

  if (target_addr && replacement_addr) {
    function_replacements[target_addr] = replacement_addr;
    detours_enabled.store(true, std::memory_order_release);
  }
}

// clearreplacefuncs: remove all active function replacements
void gscr_clearreplacefuncs([[maybe_unused]] scriptInstance_t inst) {
  function_replacements.clear();
  detours_enabled.store(false, std::memory_order_release);
}

void gscr_getfunction(scriptInstance_t inst) {
  const char *script_name = Scr_GetString(inst, 0);
  const char *func_name = Scr_GetString(inst, 1);
  if (script_name && func_name) {
    uint8_t *addr = script::find_export_address(script_name, func_name);
    push(inst, reinterpret_cast<int64_t>(addr));
  } else {
    push(inst, 0);
  }
}

void gscr_removedetour(scriptInstance_t inst) {
  function_replacements.erase(game::scr::Scr_GetFunc(inst, 0));
  detours_enabled.store(!function_replacements.empty(),
                        std::memory_order_release);
}

void gscr_getdetour(scriptInstance_t inst) {
  const auto it = function_replacements.find(game::scr::Scr_GetFunc(inst, 0));
  push(inst, it == function_replacements.end()
                 ? int64_t{0}
                 : static_cast<int64_t>(it->second));
}

void gscr_disabledetouronce(scriptInstance_t inst) {
  skip_once.insert(game::scr::Scr_GetFunc(inst, 0));
}

std::string name_at(const scriptInstance_t inst, const uintptr_t start) {
  return script::function_name(inst,
                               reinterpret_cast<const uint8_t *>(start) + 1);
}

void gscr_getfunctionname(scriptInstance_t inst) {
  push(inst, name_at(inst, game::scr::Scr_GetFunc(inst, 0)));
}

void gscr_builtinfunctionexists(scriptInstance_t inst) {
  push(inst, builtin(inst, Scr_GetString(inst, 0)));
}

void gscr_builtinmethodexists(scriptInstance_t inst) {
  push(inst, builtin_method(inst, Scr_GetString(inst, 0)));
}

void list_detours() {
  for (const auto &[target, replacement] : function_replacements) {
    game::println(game::PrintOutput::STDOUT, "{} -> {}",
                  name_at(scriptInstance_t::SERVER, target),
                  name_at(scriptInstance_t::SERVER, replacement));
  }
  game::println(game::PrintOutput::STDOUT, "{} script detours",
                function_replacements.size());
}

void reset() {
  function_replacements.clear();
  skip_once.clear();
  detours_enabled.store(false, std::memory_order_release);
}

struct component final : generic_component {
  DEFINE_COMPONENT_NAME("gsc/func/replacefunc");

  void post_unpack() override {
    register_builtin(scriptInstance_t::SERVER, "replacefunc", gscr_replacefunc,
                     2);
    register_builtin(scriptInstance_t::SERVER, "getfunction", gscr_getfunction,
                     2);
    register_builtin(scriptInstance_t::SERVER, "clearreplacefuncs",
                     gscr_clearreplacefuncs, 0);
    register_builtin(scriptInstance_t::SERVER, "removedetour",
                     gscr_removedetour, 1);
    register_builtin(scriptInstance_t::SERVER, "getdetour", gscr_getdetour, 1);
    register_builtin(scriptInstance_t::SERVER, "disabledetouronce",
                     gscr_disabledetouronce, 1);
    register_builtin(scriptInstance_t::SERVER, "getfunctionname",
                     gscr_getfunctionname, 1);
    register_builtin("builtinfunctionexists", gscr_builtinfunctionexists, 1);
    register_builtin("builtinmethodexists", gscr_builtinmethodexists, 1);
    command::add("listscriptdetours", list_detours);

    game_event::on_g_shutdown_game(reset);
    game_event::on_g_init_game(reset);
  }
};
} // namespace replacefunc
} // namespace func
} // namespace gsc

REGISTER_COMPONENT(gsc::func::replacefunc::component)
