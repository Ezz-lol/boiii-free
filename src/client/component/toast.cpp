#include <std_include.hpp>

#include "console.hpp"
#include "scheduler.hpp"
#include "toast.hpp"

#include <game/ui_scripting/execution.hpp>
#include <loader/component_loader.hpp>

#include <utils/string.hpp>

namespace toast {
using namespace game::lua::hks;
namespace {

std::string escape_lua_string(const std::string &s) {
  std::string result;
  result.reserve(s.size() + 8);
  for (const auto c : s) {
    switch (c) {
    case '\\':
      result += "\\\\";
      break;
    case '"':
      result += "\\\"";
      break;
    case '\n':
      result += "\\n";
      break;
    case '\r':
      break;
    default:
      result += c;
      break;
    }
  }
  return result;
}

bool execute_lua(const std::string &code) {
  const ui_scripting::state_lock lock{};
  lua_State *state = *primary_luaVM;
  if (!state)
    return false;

  try {
    HashTable *globals = state->globals.v.table;
    const ui_scripting::table lua{globals};

    state->m_global->m_bytecodeSharingMode = HksBytecodeSharingMode::ON;
    const ui_scripting::arguments load_results = lua["pcall"](
        lua["loadstring"].as<ui_scripting::function>(), code, "toast");
    state->m_global->m_bytecodeSharingMode = HksBytecodeSharingMode::SECURE;

    if (load_results[1].is<ui_scripting::function>()) {
      const ui_scripting::arguments results = lua["pcall"](load_results[1]);
      if (!results[0].as<bool>()) {
        const std::string err = results[1].as<std::string>();
        game::println("[Toast] Lua error: {}", err);
        return false;
      }
      return true;
    } else if (load_results.back().is<std::string>()) {
      game::println("[Toast] Lua compile error: {}",
                    load_results.back().as<std::string>());
    }
  } catch (const std::exception &ex) {
    game::println("[Toast] Exception: {}", ex.what());
  }

  return false;
}

void show_as(const std::string &state, const std::string &title,
             const std::string &description, const std::string &icon) {
  if (!game::is_server()) {
    const auto escaped_state = escape_lua_string(state);
    const auto escaped_title =
        escape_lua_string(console::hide_addresses(title));
    const auto escaped_description =
        escape_lua_string(console::hide_addresses(description));
    const auto escaped_icon = escape_lua_string(icon);

    const std::string code = utils::string::va(
        "pcall(function()\n"
        "  if CoD and CoD.OverlayUtility and CoD.OverlayUtility.ShowToast "
        "then\n"
        "    CoD.OverlayUtility.ShowToast(\"%s\", \"%s\", \"%s\", \"%s\")\n"
        "  end\n"
        "end)\n",
        escaped_state.c_str(), escaped_title.c_str(),
        escaped_description.c_str(), escaped_icon.c_str());

    scheduler::once([code] { execute_lua(code); }, scheduler::pipeline::main);
  }
}

const char *zombie_toast_patch = R"lua(
if not CoD.isZombie then return end

local function ensureToast(hud)
	if hud == nil or hud.toastNotification ~= nil or CoD.ToastNotification == nil then
		return
	end
	local controller = hud.controller or Engine.GetPrimaryController()
	local toast = CoD.ToastNotification.new(hud, controller)
	toast:setState("DefaultState")
	toast:setPriority(9999)
	hud.toastNotification = toast
	local parent = hud:getParent()
	if parent then
		parent:addElement(toast)
	end
end

if HUD_FirstSnapshot_Zombie ~= nil and HUD_FirstSnapshot_Zombie ~= CoD.__boiiiToastFirstSnapshot then
	local oldZombieFirstSnapshot = HUD_FirstSnapshot_Zombie
	local patchedZombieFirstSnapshot = function(hud, event)
		oldZombieFirstSnapshot(hud, event)
		ensureToast(hud)
	end
	CoD.__boiiiToastFirstSnapshot = patchedZombieFirstSnapshot
	HUD_FirstSnapshot_Zombie = patchedZombieFirstSnapshot
end

if LUI ~= nil and LUI.roots ~= nil then
	for _, root in pairs(LUI.roots) do
		if type(root) == "table" and root.getFirstChild ~= nil then
			local child = root:getFirstChild()
			while child ~= nil do
				if child.id == "Menu.HUD" then
					ensureToast(child)
				end
				child = child:getNextSibling()
			end
		end
	end
end
)lua";

} // namespace

void patch_hud() { execute_lua(zombie_toast_patch); }

void precache_icon(const std::string &material) {
  const auto escaped = escape_lua_string(material);
  const std::string code =
      utils::string::va("pcall(function()\n"
                        "  if Engine.PrecacheImage then\n"
                        "    Engine.PrecacheImage(\"%s\")\n"
                        "  end\n"
                        "end)\n",
                        escaped.c_str());
  scheduler::once([code] { execute_lua(code); }, scheduler::pipeline::main);
}

void show(const std::string &title, const std::string &description,
          const std::string &icon) {
  show_as("Invite", title, description, icon);
}

void reward(const std::string &title, const std::string &description,
            const std::string &icon) {
  show_as("BlackMarketEquipped", title, description, icon);
}

void success(const std::string &title, const std::string &description) {
  show(title, description, "uie_t7_icon_menu_invite_sent");
}

void warn(const std::string &title, const std::string &description) {
  show(title, description, "uie_t7_icon_menu_invite_fail");
}

void error(const std::string &title, const std::string &description) {
  show(title, description, "uie_t7_icon_menu_invite_fail");
}

void info(const std::string &title, const std::string &description) {
  show(title, description, "uie_t7_icon_menu_invite_sent");
}

} // namespace toast
