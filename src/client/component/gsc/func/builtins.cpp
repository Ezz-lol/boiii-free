#include <std_include.hpp>

#include "func.hpp"

#include <component/exception.hpp>
#include <component/game_event.hpp>
#include <component/gsc/vm.hpp>
#include <component/script.hpp>
#include <game/flags.hpp>
#include <game/utils.hpp>
#include <loader/component_loader.hpp>

using namespace game;
using namespace game::scr;

namespace gsc {
namespace func {
namespace builtins {
namespace {
using vm::op::Opcode;

struct replaced_call {
  void **slot;
  void *original;
  const uint8_t *replacement;
};

std::unordered_map<void *, const uint8_t *> replacements;
replaced_call pending;

template <typename Fn>
Fn find(const scriptInstance_t inst, const char *name, int32_t &min_args,
        int32_t &max_args) {
  int32_t type = 0;
  const ScrVarCanonicalName_t hash = builtin::fnv1a(name);
  const bool server = inst == scriptInstance_t::SERVER;
  if constexpr (std::is_same_v<Fn, BuiltinFunction>) {
    return server ? builtin::Scr_GetFunction(hash, &type, &min_args, &max_args)
                  : builtin::cscr::CScr_GetFunction(hash, &type, &min_args,
                                                    &max_args);
  } else {
    return server ? builtin::Scr_GetMethod(hash, &type, &min_args, &max_args)
                  : builtin::cscr::CScr_GetMethod(hash, &type, &min_args,
                                                  &max_args);
  }
}

template <typename Fn, typename... Entref>
void invoke(const scriptInstance_t inst, Entref... entref) {
  int32_t min_args = 0;
  int32_t max_args = 0;
  const std::string name = Scr_GetString(inst, 0);
  const Fn target = find<Fn>(inst, name.c_str(), min_args, max_args);
  const int32_t args = static_cast<int32_t>(Scr_GetNumParam(inst)) - 1;
  if (!target) {
    Scr_ParamError(inst, 0, "unknown builtin '%s'", name.c_str());
    return;
  }
  if (args < min_args || args > max_args) {
    Scr_Error(inst,
              utils::string::va("%s takes %d to %d parameters, got %d",
                                name.c_str(), min_args, max_args, args),
              false);
    return;
  }

  volatile vm::scrVmPub_t &vm = vm::gScrVmPub->instance[+inst];
  var::ScrVar_ReleaseValue(inst, vm.top);
  vm.top = vm.top - 1;
  vm.outparamcount = vm.outparamcount - 1;
  target(inst, entref...);
}

void run_replacement(const scriptInstance_t inst, const ScrVarIndex_t self) {
  const replaced_call call = pending;
  *call.slot = call.original;

  volatile vm::scrVmPub_t &vm = vm::gScrVmPub->instance[+inst];
  const uint32_t args = vm.outparamcount;
  vm.outparamcount = 0;
  vm.inparamcount = args;

  alignas(ScrVarValue_t) std::byte storage[sizeof(ScrVarValue_t)]{};
  auto &result = *reinterpret_cast<ScrVarValue_t *>(storage);
  Scr_FreeThread(inst,
                 Scr_ExecThread(inst, call.replacement, args, &result, self));
  Scr_AddValue(inst, &result);
  var::ScrVar_ReleaseValue(inst, &result);
}

void run_function(const scriptInstance_t inst) { run_replacement(inst, 0); }

void run_method(const scriptInstance_t inst, scr_entref_t *entref) {
  run_replacement(inst, var::ScrVar_FindEntityId(
                            inst, entref->u, entref->classnum, entref->client));
}

template <const Opcode Op>
void call_handler(const scriptInstance_t inst,
                  volatile vm::function_stack_t *fs,
                  volatile vm::ScrVmContext_t *vmc, volatile bool *terminate) {
  if (inst == scriptInstance_t::SERVER) {
    void **slot = reinterpret_cast<void **>(
        (reinterpret_cast<uintptr_t>(fs->pos) + 8) & ~uintptr_t{7});
    if (const auto it = replacements.find(*slot); it != replacements.end()) {
      pending = {slot, *slot, it->second};
      *slot = Op == Opcode::CallBuiltin ? reinterpret_cast<void *>(run_function)
                                        : reinterpret_cast<void *>(run_method);
    }
  }
  gsc::vm::HOOKED_OPCODE_HANDLERS[+Op](inst, fs, vmc, terminate);
}

template <const Opcode Op> void hook_calls() {
  gsc::vm::hook_opcode(Op, call_handler<Op>,
                       &gsc::vm::HOOKED_OPCODE_HANDLERS[+Op]);
}

template <typename Fn> void replace(const scriptInstance_t inst) {
  int32_t min_args = 0;
  int32_t max_args = 0;
  const char *name = Scr_GetString(inst, 0);
  const Fn target = find<Fn>(inst, name, min_args, max_args);
  if (!target) {
    Scr_ParamError(inst, 0, "unknown builtin '%s'", name);
    return;
  }
  static const bool hooked = [] {
    hook_calls<Opcode::CallBuiltin>();
    hook_calls<Opcode::CallBuiltinMethod>();
    return true;
  }();
  (void)hooked;
  replacements[reinterpret_cast<void *>(target)] =
      reinterpret_cast<const uint8_t *>(Scr_GetFunc(inst, 1));
}

void gscr_invokebuiltin(const scriptInstance_t inst) {
  invoke<BuiltinFunction>(inst);
}

void gscr_invokebuiltin_method(const scriptInstance_t inst,
                               scr_entref_t *entref) {
  invoke<BuiltinMethod>(inst, entref);
}

void gscr_debugbox(const scriptInstance_t inst) {
  std::string text = Scr_GetString(inst, 0);
  text += "\n\n";
  text += script::callstack_text(inst);
  game::println(PrintOutput::STDERR, "{}", text);
  if (game::is_server() || game::is_headless()) {
    return;
  }
  exception::known_blocking_call.fetch_add(1, std::memory_order_acquire);
  MessageBoxA(nullptr, text.c_str(), "Script debug box",
              MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND | MB_TOPMOST);
  exception::known_blocking_call.fetch_sub(1, std::memory_order_acquire);
}

void reset() { replacements.clear(); }
} // namespace

struct component final : generic_component {
  DEFINE_COMPONENT_NAME("gsc/func/builtins");

  void post_unpack() override {
    register_variadic_builtin("invokebuiltin", gscr_invokebuiltin);
    register_variadic_builtin("invokebuiltin", gscr_invokebuiltin_method);
    register_builtin(scriptInstance_t::SERVER, "replacebuiltinfunction",
                     replace<BuiltinFunction>, 2);
    register_builtin(scriptInstance_t::SERVER, "replacebuiltinmethod",
                     replace<BuiltinMethod>, 2);
    register_builtin("debugbox", gscr_debugbox, 1);

    game_event::on_g_shutdown_game(reset);
    game_event::on_g_init_game(reset);
  }
};
} // namespace builtins
} // namespace func
} // namespace gsc

REGISTER_COMPONENT(gsc::func::builtins::component)
