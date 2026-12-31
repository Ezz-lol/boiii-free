#include <std_include.hpp>

#include <loader/component_loader.hpp>

#include <game/impl/scr/var.hpp>
#include <game/utils.hpp>
#include <utils/hook.hpp>

#include <mmsystem.h>

namespace scrvar {

using namespace game;
using namespace game::scr;
using namespace game::scr::var;
using namespace scr::mt;

utils::hook::detour ScrVar_AddRefValue_hook;
void ScrVar_AddRefValue_Safe(scriptInstance_t inst,
                             volatile ScrVarValue_t *value) {
  if (valid_scrvarvalue_ptr(inst, value)) {
    ScrVar_AddRefValue_hook.invoke<void>(inst, value);
  }
}

utils::hook::detour ScrVar_ReleaseVariable_hook;
uint32_t ScrVar_ReleaseVariable_Safe(scriptInstance_t inst, ScrVarIndex_t id) {
  if (valid_scrvar_index(inst, id)) {
    return ScrVar_ReleaseVariable_hook.invoke<uint32_t>(inst, id);
  }

  // Return 0 refcount for non-existent ScrVar
  return 0;
}

inline constexpr bool valid_scrvarvalue(volatile ScrVarValue_t *value) {
  switch (value->type) {
  case ScrVarType::VECTOR: {
    return valid_val_allocation_ptr(
        reinterpret_cast<uintptr_t>(value->u.vectorValue) - 1);
  }
  case ScrVarType::LOCALIZED_STRING:
  case ScrVarType::STRING:
    return sl::valid_refstring_index(value->u.string);
  default:
    return true;
  }
}

utils::hook::detour ScrVar_ReleaseValue_hook;
void ScrVar_ReleaseValue_Safe(scriptInstance_t inst,
                              volatile ScrVarValue_t *value) {
  if (valid_scrvarvalue_ptr(inst, value)) {
    if (valid_scrvarvalue(value)) {
      ScrVar_ReleaseValue_hook.invoke(inst, value);
    } else {
      value->type = ScrVarType::UNDEFINED;
      value->u.pointerValue = 0;
    }
  }
}

utils::hook::detour ScrVar_EvalVariable_hook;
volatile ScrVarValue_t *ScrVar_EvalVariable_Safe(volatile ScrVarValue_t *retstr,
                                                 scriptInstance_t inst,
                                                 ScrVarIndex_t id) {
  if (id == 0 /* entity field */ ||
      valid_scrvar_index(inst,
                         id) /* index of variable to return as reference */) {
    return ScrVar_EvalVariable_hook.invoke<ScrVarValue_t *>(retstr, inst, id);
  }

  return retstr;
}

utils::hook::detour ScrVar_EvalArray_hook;
void ScrVar_EvalArray_DefaultUndefined(scriptInstance_t inst,
                                       volatile ScrVarValue_t *value,
                                       volatile ScrVarValue_t *index) {
  if (valid_scrvarvalue_ptr(inst, value) &&
      valid_scrvarvalue_ptr(inst, index)) {
    if (value->array_like(inst) && value->valid_index(inst, index)) {

      return ScrVar_EvalArray_hook.invoke<void>(inst, value, index);
    } else {
      ScrVar_ReleaseValue(inst, value);
      ScrVar_ReleaseValue(inst, index);
      index->u.pointerValue = 0;
      index->type = ScrVarType::UNDEFINED;
    }
  }
}

/*
  The engine attempts to free compile-time constant, bytecode-allocated
  vectors upon release, under the erroneous assumption that all script vectors
  were allocated by the script memory tree.

  This is a bug. Compile-time constant vectors can also be embedded directly
  into the script bytecode when using the `GetVector` opcode. Attempt to free a
  vector embedded into the script bytecode as though it were allocated in the
  MemoryTree node pool results in a memory access exception.

  Treyarch circumvents this issue by never emitting the `GetVector` opcode
  in their GSC compiler. Upon attempting to use this opcode in our GSC compiler,
  this bug was encountered.

  We _could_ circumvent this bug the same way Treyarch does - by always
  using MemoryTree-allocated vectors via the `Vector` opcode, even where
  the vector is a compile-time constant - but this would be less performant at
  runtime.

  Thus, the below hook is used to ensure that a given pointer is
  only used for an attempted free if it is a valid pointer to a node in
  gScrMemTreeGlob's node pool. Usage of an invalid node pointer - such as a
  pointer to a vector embedded in a script's bytecode - will result in an
  immediate return, without an attempted free.
*/
utils::hook::detour MT_Free_hook;
void MT_Free_IfValid(volatile void *ptr, int32_t numBytes) {
  if (gScrMemTreeGlob->nodePool && gScrMemTreeGlob->nodePool->contains(ptr)) {
    MT_Free_hook.invoke(ptr, numBytes);
  }
}

utils::hook::detour ScrVar_CastBool_NonInteger_hook;
utils::hook::detour Scr_IsTrue_hook;

inline void handle_invalid_scrvars() {
  ScrVar_ReleaseVariable_hook.create(ScrVar_ReleaseVariable.get(),
                                     ScrVar_ReleaseVariable_Safe);
  ScrVar_ReleaseValue_hook.create(ScrVar_ReleaseValue.get(),
                                  ScrVar_ReleaseValue_Safe);
  ScrVar_AddRefValue_hook.create(ScrVar_AddRefValue.get(),
                                 ScrVar_AddRefValue_Safe);
  ScrVar_EvalVariable_hook.create(ScrVar_EvalVariable.get(),
                                  ScrVar_EvalVariable_Safe);
  ScrVar_EvalArray_hook.create(ScrVar_EvalArray.get(),
                               ScrVar_EvalArray_DefaultUndefined);
  // Fix common "cannot cast undefined to bool" error in flagsys.gsc on
  // launching usermap in private match
  ScrVar_CastBool_NonInteger_hook.create(
      game::scr::var::ScrVar_CastBool_NonInteger.get(),
      game::scr::var::ScrVar_CastBool_NonInteger_Impl);
  Scr_IsTrue_hook.create(game::scr::var::Scr_IsTrue.get(),
                         game::scr::var::Scr_IsTrue_Impl);
  utils::hook::call(game::scr::var::VM_OP_JumpOnTrue_IsTrueCall.get(),
                    game::scr::var::Scr_IsTrue_JumpOnTrue_Impl);
}

inline void handle_invalid_mt_allocs() {
  MT_Free_hook.create(MT_Free, MT_Free_IfValid);
}

/*
  Using a weapon as an array key (array[weapon] = xxx) leaks a reference to the
  weapon script variable on every write, so long running servers slowly fill
  the variable pool. Store weapon keys as object keys instead, and push them
  back as objects in GetArrayKeys, which otherwise skips object keys
*/
// Replaces the ScrVar_GetVariableByWeapon call: finds or creates the array
// entry with the weapon as an object key, then releases the stack's reference
// to it
ScrVarIndex_t ScrVar_GetVariableByWeapon_ObjectKey(const scriptInstance_t inst,
                                                   const ScrVarIndex_t parentId,
                                                   const ScrVarIndex_t id) {
  ScrVarIndex_t entry = ScrVar_FindVariable(inst, parentId, id);
  if (entry == 0u) {
    entry = ScrVar_NewVariableById(inst, parentId, id);
  }
  ScrVar_ReleaseVariable(inst, id);
  return entry;
}

// Same as the engine's ScrVar_AddArrayKeys, but pushes object keys instead of
// skipping them
void ScrVar_AddArrayKeys_ObjectKeys(const scriptInstance_t inst,
                                    const ScrVarIndex_t parentId) {
  Scr_MakeArray(inst);

  volatile ScrVar_t *vars = vm::gScrVarGlob->instance[+inst].scriptVariables;
  const ScrVarType type = vars[parentId].value.type;
  if (type < ScrVarType::THREAD || type > ScrVarType::REMOVED_THREAD) {
    return;
  }

  // The engine walks from the last child to the first
  for (ScrVarIndex_t id = vars[parentId].value.u.lastChild; id != 0u;
       id = vars[id].prevSibling) {
    const ScrVarNameIndex_t key = vars[id].nameIndex;

    switch (vars[id].nameType) {
    case ScrVarNameType_t::INTEGER:
    case ScrVarNameType_t::UNKNOWN_INTEGER_LIKE:
      Scr_AddInt(inst, static_cast<int32_t>(key));
      break;
    case game::scr::var::ScrVarNameType_t::CONST_STRING:
      Scr_AddConstString(inst, static_cast<ScrString_t>(key));
      break;
    case ScrVarNameType_t::OBJECT:
      Scr_AddObject(inst, static_cast<ScrVarIndex_t>(key));
      break;
    case ScrVarNameType_t::WEAPON: {
      weapon::Weapon weapon{};
      weapon.weaponData = vars[key].o.object_o;
      Scr_AddWeapon(inst, weapon, *cl::primaryLocalClientNum);
      break;
    }
    default:
      // Nothing was pushed, so adding to the array would pop the array itself
      continue;
    }

    Scr_AddArray(inst);
  }
}

inline void refcount_scrvar_object_keys() {
  utils::hook::call(vm::op::VM_OP_EvalArrayRef_Handler.offset(
                        game::select_value(0x276, 0x2D7)),
                    ScrVar_GetVariableByWeapon_ObjectKey);
  utils::hook::jump(ScrVar_AddArrayKeys, ScrVar_AddArrayKeys_ObjectKeys);
}

void enlarge_server_variable_pool() {
  constexpr uintptr_t client_sites[] = {
      0x1412D3685, 0x1412D3708, 0x1412D3E24, 0x1412D4713, 0x1412D5355,
      0x1412D5F7A, 0x1412DAACA, 0x1412DAC02, 0x1412DB81C, 0x1412DBAB2,
      0x1412DF251, 0x1412DF403, 0x1412EA0F8, 0x1412EC557, 0x1412ED6FC,
      0x1412ED7ED, 0x1412EDA95, 0x1412EEAB7, 0x1412EEB80};
  constexpr uintptr_t server_sites[] = {
      0x14015F7C5, 0x14015F848, 0x14015FF96, 0x14016089C, 0x140161475,
      0x1401620E6, 0x140166F2A, 0x140167062, 0x140167C7E, 0x140167EB2,
      0x14016B910, 0x14016BB63, 0x14016F9C8, 0x140171F07, 0x140172F5C,
      0x14017304D, 0x140173335, 0x1401743B7, 0x140174480};
  for (const uintptr_t site :
       game::is_server() ? std::span(server_sites) : std::span(client_sites)) {
    utils::hook::set<uint32_t>(game::relocate(site),
                               SCRIPTVARIABLE_POOL_SIZE.server);
  }
}

class component final : public generic_component {
  DEFINE_COMPONENT_NAME("scrvar");

public:
  void post_unpack() override {
    enlarge_server_variable_pool();
    handle_invalid_scrvars();
    handle_invalid_mt_allocs();

    refcount_scrvar_object_keys();
  }
};
} // namespace scrvar
REGISTER_COMPONENT(scrvar::component);
