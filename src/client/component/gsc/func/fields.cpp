#include <std_include.hpp>

#include "func.hpp"

#include <component/script.hpp>
#include <loader/component_loader.hpp>

#include <utils/string.hpp>

using namespace game;
using namespace game::scr;

namespace gsc {
namespace func {
namespace fields {
namespace {
volatile ScrVar_t *variable(const scriptInstance_t inst,
                            const ScrVarIndex_t id) {
  return valid_scrvar_index(inst, id)
             ? &vm::gScrVarGlob->instance[+inst].scriptVariables[id]
             : nullptr;
}

std::string key_name(const scriptInstance_t inst, volatile ScrVar_t *child) {
  const uint32_t name = static_cast<uint32_t>(child->nameIndex);
  switch (child->nameType) {
  case ScrVarNameType_t::INTEGER:
    return std::to_string(static_cast<int32_t>(name));
  case ScrVarNameType_t::CONST_STRING: {
    const char *key = sl::SL_ConvertToString(name);
    return key == nullptr ? std::string{} : key;
  }
  case ScrVarNameType_t::OBJECT:
  case ScrVarNameType_t::WEAPON:
    return {};
  default: {
    std::string key = script::resolve_hash(name);
    return key.empty() ? utils::string::va("#%08x", name) : key;
  }
  }
}

template <typename Fn>
void for_each_child(const scriptInstance_t inst, const ScrVarIndex_t parent,
                    Fn &&fn) {
  volatile ScrVar_t *object = variable(inst, parent);
  if (object == nullptr) {
    return;
  }
  for (ScrVarIndex_t id = object->value.u.firstChild; id != 0;) {
    volatile ScrVar_t *child = variable(inst, id);
    if (child == nullptr || fn(id, child)) {
      return;
    }
    id = child->nextSibling;
  }
}

ScrVarIndex_t find_child(const scriptInstance_t inst,
                         const ScrVarIndex_t parent, const std::string &key) {
  const std::string lower = utils::string::to_lower(key);
  ScrVarIndex_t found = 0;
  for_each_child(inst, parent, [&](ScrVarIndex_t id, volatile ScrVar_t *child) {
    if (utils::string::to_lower(key_name(inst, child)) == lower) {
      found = id;
      return true;
    }
    return false;
  });
  return found;
}

ScrVarIndex_t object_arg(const scriptInstance_t inst, const uint32_t index) {
  if (Scr_GetType(inst, index) != var::ScrVarType::POINTER) {
    Scr_ParamError(inst, index, "expected a struct, array or entity");
    return 0;
  }
  return Scr_GetObject(inst, index);
}

ScrVarIndex_t self_object(const scriptInstance_t inst,
                          const scr_entref_t *entref) {
  return var::ScrVar_FindEntityId(inst, entref->u, entref->classnum,
                                  entref->client);
}

void push_keys(const scriptInstance_t inst, const ScrVarIndex_t parent) {
  Scr_MakeArray(inst);
  for_each_child(inst, parent, [&](ScrVarIndex_t, volatile ScrVar_t *child) {
    const std::string key = key_name(inst, child);
    if (!key.empty()) {
      Scr_AddString(inst, key.c_str());
      Scr_AddArray(inst);
    }
    return false;
  });
}

void push_field(const scriptInstance_t inst, const ScrVarIndex_t parent,
                const uint32_t key_index) {
  const ScrVarIndex_t id =
      parent == 0 ? 0
                  : find_child(inst, parent, Scr_GetString(inst, key_index));
  if (id == 0) {
    Scr_AddUndefined(inst);
    return;
  }
  Scr_AddValue(inst, const_cast<ScrVarValue_t *>(&variable(inst, id)->value));
}

void set_field(const scriptInstance_t inst, const ScrVarIndex_t parent,
               const uint32_t key_index) {
  if (parent == 0) {
    return;
  }
  const std::string key = Scr_GetString(inst, key_index);
  if (Scr_GetType(inst, key_index + 1) == var::ScrVarType::UNDEFINED) {
    if (const ScrVarIndex_t id = find_child(inst, parent, key)) {
      var::ScrVar_RemoveVariable(inst, id);
    }
    return;
  }
  ScrVarIndex_t id = find_child(inst, parent, key);
  if (id == 0) {
    id = var::ScrVar_GetVariableByCanonicalString(
        inst, parent, builtin::fnv1a(utils::string::to_lower(key)));
  }
  alignas(ScrVarValue_t) std::byte storage[sizeof(ScrVarValue_t)];
  auto &value = *reinterpret_cast<ScrVarValue_t *>(storage);
  std::memcpy(&value,
              const_cast<ScrVarValue_t *>(Scr_GetValue(inst, key_index + 1)),
              sizeof(value));
  var::ScrVar_AddRefValue(inst, &value);
  var::ScrVar_SetValue(inst, id, &value);
}

void gscr_getstructkeys(scriptInstance_t inst) {
  push_keys(inst, object_arg(inst, 0));
}
void gscr_structget(scriptInstance_t inst) {
  push_field(inst, object_arg(inst, 0), 1);
}
void gscr_structset(scriptInstance_t inst) {
  set_field(inst, object_arg(inst, 0), 1);
}
void gscr_structremove(scriptInstance_t inst) {
  const ScrVarIndex_t parent = object_arg(inst, 0);
  if (const ScrVarIndex_t id =
          parent == 0 ? 0 : find_child(inst, parent, Scr_GetString(inst, 1))) {
    var::ScrVar_RemoveVariable(inst, id);
  }
}

void gscr_getfieldkeys(scriptInstance_t inst, scr_entref_t *entref) {
  push_keys(inst, self_object(inst, entref));
}
void gscr_getfield(scriptInstance_t inst, scr_entref_t *entref) {
  push_field(inst, self_object(inst, entref), 0);
}
void gscr_setfield(scriptInstance_t inst, scr_entref_t *entref) {
  set_field(inst, self_object(inst, entref), 0);
}

void gscr_getcallstack(scriptInstance_t inst) {
  std::string text;
  for (const script::script_frame &frame : script::get_script_frames(inst)) {
    if (frame.file.empty()) {
      continue;
    }
    text += frame.function.empty() ? frame.file : frame.function;
    if (frame.line >= 0) {
      text += std::format(" ({}:{})", frame.file, frame.line);
    }
    text += '\n';
  }
  Scr_AddString(inst, text.c_str());
}
} // namespace

struct component final : generic_component {
  DEFINE_COMPONENT_NAME("gsc/func/fields");

  void post_unpack() override {
    register_builtin("getstructkeys", gscr_getstructkeys, 1);
    register_builtin("structget", gscr_structget, 2);
    register_builtin("structset", gscr_structset, 3);
    register_builtin("structremove", gscr_structremove, 2);
    register_builtin("getfieldkeys", gscr_getfieldkeys, 0);
    register_builtin("getfield", gscr_getfield, 1);
    register_builtin("setfield", gscr_setfield, 2);
    register_builtin("getcallstack", gscr_getcallstack, 0);
  }
};
} // namespace fields
} // namespace func
} // namespace gsc

REGISTER_COMPONENT(gsc::func::fields::component)
